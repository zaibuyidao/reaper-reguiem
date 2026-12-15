"""Run with a Python environment containing NumPy. No network or model required."""
import pathlib
import runpy
import shutil
import tempfile
import unittest
from unittest.mock import patch

import numpy as np


class FakeModel:
    def __init__(self):
        self.calls = []

    def encode(self, path, *bounds):
        self.calls.append(path)
        vector = np.zeros(512, np.float32)
        vector[:2] = np.frombuffer(pathlib.Path(path).read_bytes()[:2], dtype=np.uint8)
        return vector / np.linalg.norm(vector)


class Tests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = pathlib.Path(temp.name)
        self.job = self.root/"job"
        self.job.mkdir()
        worker = pathlib.Path(__file__).resolve().parents[1]/"src/modules/media_explorer/similarity/worker.py"
        shutil.copy(worker, self.job)
        self.api = runpy.run_path(str(self.job/"worker.py"))
        self.db = self.api["open_index"]()
        self.addCleanup(self.db.close)
        self.model = FakeModel()
        self.api["model"].__globals__["encoder"] = self.model
        self.source = self.root/"test.ReaperFileList"
        self.other = self.root/"other.ReaperFileList"
        for name, values in [("a", [1, 0]), ("b", [0, 1]), ("both", [1, 1]), ("冒険 1", [3, 1])]:
            (self.root/name).write_bytes(bytes(values))

    def index(self, source, names, mode="query"):
        source.write_text(f'PATH "{self.root}"\n'+"".join(
            f'FILE "{name}" 2 0 1 0\nDATA m:12 "t:Track 1" "b:Album m:42"\n'
            for name in names), encoding="utf-8")
        return self.api["update"](self.db, source, False, mode)

    def rank(self, sources, refs, match_all=False):
        return self.api["ranking"](self.db, sources,
                                   [(str(self.root/n), "0", "0") for n in refs], 100, match_all, False)

    def test_supported_python(self):
        for minor in (10, 11, 12):
            with patch("sys.version_info", (3, minor, 5)), patch("sys.maxsize", 2**63-1):
                self.assertEqual(self.api["run"]("version"), f"version\tPython 3.{minor}.5 (64-bit)")
        for minor, bits in ((9, 64), (13, 64), (12, 32)):
            with patch("sys.version_info", (3, minor, 0)), patch("sys.maxsize", 2**(bits-1)-1):
                with self.assertRaisesRegex(RuntimeError, "64-bit Python 3.10, 3.11 or 3.12"):
                    self.api["run"]("setup\t0\t0\tany")
        self.assertFalse((self.root/"python").exists())

    def test_private_pip_before_pytorch_on_install_and_repair(self):
        setup = self.api["setup"]
        runtime = self.api["runtime"]
        runtime.parent.mkdir(parents=True)

        def record(stage, args):
            steps.append(args)
            if "torch" in args:
                raise InterruptedError("stop after torch")

        with patch.dict(setup.__globals__, install_step=record), patch("sys.platform", "win32"):
            for repair in (False, True):
                if repair:
                    runtime.touch()  # Interrupted installation without a ready marker.
                for gpu in (False, True):
                    steps = []
                    with self.subTest(repair=repair, gpu=gpu):
                        with self.assertRaisesRegex(InterruptedError, "stop after torch"):
                            setup(gpu)
                        self.assertEqual(len(steps), 2 if repair else 3)
                        if not repair:
                            self.assertIn("venv", steps[0])
                        bootstrap, torch = steps[-2:]
                        for command in (bootstrap, torch):
                            self.assertEqual(command[:5], [str(runtime), "-I", "-m", "pip", "--isolated"])
                        self.assertIn("pip>=24.2", bootstrap)
                        self.assertNotIn("--index-url", bootstrap)
                        self.assertIn("--only-binary=typing-extensions", torch)
                        channel = "cu128" if gpu else "cpu"
                        self.assertIn("https://download.pytorch.org/whl/" + channel, torch)

    def test_multi_reference_and_metadata(self):
        self.index(self.source, ["a", "b", "both", "冒険 1"])
        self.index(self.other, ["both", "冒険 1"])
        self.assertEqual(len(self.model.calls), 4)
        any_matches = self.rank([self.source, self.other], ["a", "b"])
        self.assertEqual([pathlib.Path(r[2]).name for r in any_matches], ["冒険 1", "both"])
        all_matches = self.rank([self.source], ["a", "b"], True)
        self.assertEqual([pathlib.Path(r[2]).name for r in all_matches], ["both", "冒険 1"])
        self.assertEqual(len(self.model.calls), 4)
        source = self.source.read_bytes()
        self.api["write_results"](self.db, all_matches)
        self.assertEqual(self.source.read_bytes(), source)
        output = (self.job/"result").read_text(encoding="utf-8")
        self.assertIn('"b:Album m:42"', output)
        self.assertIn("DATA m:0001", output)
        self.assertIn("70.7%\t12", (self.job/"scores").read_text(encoding="utf-8"))

    def test_incremental_and_shared(self):
        self.index(self.source, ["a", "b", "both"])
        self.index(self.other, ["b"])
        self.assertEqual(self.index(self.source, ["a", "冒険 1", "missing"]), 1)
        self.assertEqual(len(self.model.calls), 4)
        self.assertEqual(self.db.execute("SELECT count(*) FROM audio").fetchone()[0], 3)
        self.assertEqual(len(self.rank([self.other], ["a"])), 1)
        (self.root/"a").write_bytes(bytes([1, 1, 1]))
        self.index(self.source, ["a", "冒険 1"], "update")
        self.assertEqual(len(self.model.calls), 5)
        self.index(self.source, ["a", "冒険 1"], "rebuild")
        self.assertEqual(len(self.model.calls), 7)

    def test_scope_labels_are_only_for_display(self):
        first, second = (self.root/(name+".ReaperFileList") for name in ("05", "03"))
        first.write_text(f'FILE "{self.root/"a"}" 2 0 1 0\n', encoding="utf-8")
        second.write_text(f'FILE "{self.root/"b"}" 2 0 1 0\n', encoding="utf-8")
        title = "DB: 音效 & Music"
        request = f"update\t0\t100\tany\nD\t{first}\t{title}\nD\t{second}\t{title}\n"
        with patch("importlib.util.find_spec", return_value=True):
            self.assertEqual(self.api["run"](request), "Index ready")
        self.assertIn(title, (self.job/"progress").read_text(encoding="utf-8"))
        self.assertEqual(self.rank([first], ["a"]), [])
        self.assertEqual(self.rank([second], ["a"])[0][2], str(self.root/"b"))

    def test_text_search_uses_stored_audio_vectors(self):
        self.index(self.source, ["a", "both"])
        self.index(self.other, ["both", "b"])
        original = self.source.read_bytes()
        vectors = self.db.execute("SELECT path,vector FROM audio ORDER BY path").fetchall()
        text = "Metal bells ringing"
        request = f"query\t0\t1\ttext\nD\t{self.source}\nT\t{text}\n"
        self.model.calls.clear()
        self.model.encode = lambda *args: self.fail("re-encoded existing audio")
        class TextModel:
            def encode(self, phrase):
                if phrase != text:
                    raise AssertionError(phrase)
                return np.eye(1, 512, 1, dtype=np.float32)[0]
        state = self.api["run"].__globals__
        with patch("importlib.util.find_spec", return_value=True), \
                patch.dict(state, text_ready=lambda: True, text_encoder=TextModel()):
            self.assertEqual(self.api["run"](request), "results\t1 matches")
            result = self.job/"result"
            self.assertIn(str(self.root/"both"), result.read_text(encoding="utf-8"))
            all_dbs = request.replace("query", "indexed") + f"D\t{self.other}\n"
            self.assertEqual(self.api["run"](all_dbs), "results\t1 matches")
            self.assertIn(f'"{self.root/"b"}"', result.read_text(encoding="utf-8"))
            self.assertIn("100.0%\t12", (self.job/"scores").read_text(encoding="utf-8"))
            with self.assertRaisesRegex(ValueError, "description"):
                self.api["run"](request.replace(text, "  "))
        self.assertEqual(self.source.read_bytes(), original)
        self.assertEqual(self.db.execute("SELECT path,vector FROM audio ORDER BY path").fetchall(), vectors)

    def test_combined_search_scores_and_selection(self):
        self.index(self.source, ["a", "b", "both", "冒険 1"])
        self.model.calls.clear()
        refs = [(str(self.root/n), "0", "0") for n in ("a", "b")]
        text = np.eye(1, 512, 1, dtype=np.float32)[0]
        rank = self.api["ranking"]
        with patch.dict(rank.__globals__, describe=lambda *_: text):
            def scores(weight, count=1, match_all=False):
                rows = rank(self.db, [self.source], refs[:count], 100, match_all, False, "bell", weight)
                return {pathlib.Path(path).name: score for score, _, path in rows}
            blend = scores(30)
            self.assertNotIn("a", blend)
            self.assertAlmostEqual(blend["both"], 2**-.5, places=6)
            self.assertAlmostEqual(blend["b"], .3, places=6)
            self.assertEqual(next(iter(scores(0))), "冒険 1")
            self.assertEqual(next(iter(scores(100))), "b")
            self.assertNotIn("a", scores(100))
            for match_all in (False, True):
                mixed = scores(30, 2, match_all)
                self.assertEqual(set(mixed), {"both", "冒険 1"})
                audio = (1 if match_all else 3) / 10**.5
                self.assertAlmostEqual(mixed["冒険 1"], .7*audio + .3/10**.5, places=6)
            for invalid in (-1, 101):
                with self.assertRaises(ValueError):
                    scores(invalid)
            with self.assertRaises(ValueError):
                scores(30, 0)
        self.assertEqual(self.model.calls, [])

    def test_combined_query_reuses_indexes_and_requires_text(self):
        self.index(self.source, ["a", "b"])
        self.index(self.other, ["both", "a"])
        request = (f"indexed\t0\t1\tany\nD\t{self.source}\nD\t{self.other}\n"
                   f"R\t{self.root/'a'}\t0\t0\nT\tmetal bells\nW\t30\n")
        run = self.api["run"]
        text = np.eye(1, 512, 1, dtype=np.float32)[0]
        with patch("importlib.util.find_spec", return_value=True), \
                patch.dict(run.__globals__, text_ready=lambda: True, describe=lambda *_: text):
            self.assertEqual(run(request), "results\t1 matches")
            self.assertIn(str(self.root/"both"), (self.job/"result").read_text(encoding="utf-8"))
            self.assertEqual(run(request.replace("W\t30", "W\t90")), "results\t1 matches")
            self.assertIn(f'"{self.root/"b"}"', (self.job/"result").read_text(encoding="utf-8"))
            self.assertIn("90.0%", (self.job/"scores").read_text(encoding="utf-8"))
            with self.assertRaisesRegex(ValueError, "description"):
                run(request.replace("metal bells", " "))

    def test_text_upgrade_only_on_request(self):
        self.index(self.source, ["a", "b"])
        runtime = self.api["runtime"]
        runtime.parent.mkdir(parents=True)
        runtime.touch()
        (self.root/"ready").write_text("CPU")
        base = f"query\t0\t10\t"
        with patch("importlib.util.find_spec", return_value=True):
            self.assertEqual(self.api["run"](base+f"text\nD\t{self.source}\nT\tA bell\n"), "setup_text")
            mixed = base+f"any\nD\t{self.source}\nR\t{self.root/'a'}\t0\t0\nT\tA bell\nW\t30\n"
            self.assertEqual(self.api["run"](mixed), "setup_text")
            self.assertEqual(self.api["run"](base+f"any\nD\t{self.source}\nR\t{self.root/'a'}\t0\t0\n"),
                             "results\t1 matches")
        self.assertIsNone(self.api["run"].__globals__["text_encoder"])

    def test_cancel_preserves_membership(self):
        self.index(self.source, ["a", "b"])
        cancel = self.job/"cancel"
        cancel.touch()
        with self.assertRaises(InterruptedError):
            self.index(self.source, ["both"])
        cancel.unlink()
        self.assertEqual(len(self.rank([self.source], ["a"])), 1)
        self.index(self.source, ["both"])
        self.assertEqual(len(self.rank([self.source], ["both"])), 0)


if __name__ == "__main__":
    unittest.main()
