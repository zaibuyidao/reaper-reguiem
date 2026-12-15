"""Offline CLAP worker. Only setup makes network requests."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import contextlib
import sqlite3
import subprocess
import sys
import time
import traceback
import types

job = Path(__file__).resolve().parent
root = job.parent
venv = root / "python"
runtime = venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
checkpoint = "630k-audioset-best.pt"
digest = "8053c9775516af2f4902e1e8281e356cc1bf7a85e8b761908170767b77c3f037"
os.environ.update(OMP_NUM_THREADS="2", MKL_NUM_THREADS="2", OPENBLAS_NUM_THREADS="2",
                  NUMBA_CACHE_DIR=str(root / "cache"), HF_HUB_OFFLINE="1")
encoder = None
text_encoder = None
tokenizer_source = "https://huggingface.co/FacebookAI/roberta-base/resolve/e2da8e2f811d1448a5b465c236feacd80ffbac7b/"
tokenizer_files = {
    "vocab.json": "9e7f63c2d15d666b52e21d250d2e513b87c9b713cfa6987a82ed89e5e6e50655",
    "merges.txt": "1ce1664773c50f3e0cc8842619a93edc4624525b728b188a9e0be33b7726adc5",
}
references = {}
last_status = 0


def publish(name, text):
    path = job / name
    tmp = path.with_suffix(".tmp")
    tmp.write_text(text, encoding="utf-8")
    for attempt in range(20):
        try:
            tmp.replace(path)
            return
        except PermissionError:
            time.sleep(.02)
    tmp.replace(path)


def status(text, force=False):
    global last_status
    if (job/"stop").exists():
        raise SystemExit()
    if (job/"cancel").exists():
        raise InterruptedError("Cancelled")
    if force or time.monotonic() - last_status > .3:
        publish("progress", text)
        last_status = time.monotonic()


def verified(path, expected=digest):
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(4 << 20):
            h.update(chunk)
    return h.hexdigest() == expected


def install_step(stage, args):
    status(stage + "…", True)
    with (root/"similarity.log").open("a", encoding="utf-8") as log:
        with subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT) as child:
            try:
                while child.poll() is None:
                    time.sleep(.25)
                    if (job/"stop").exists() or (job/"cancel").exists():
                        raise InterruptedError("Cancelled")
            except BaseException:
                child.terminate()
                raise
            if child.returncode:
                raise RuntimeError(f"{stage} failed (exit code {child.returncode}). Run Install or repair CLAP.")


def python_version():
    major, minor, patch = sys.version_info[:3]
    bits = 64 if sys.maxsize > 2**32 else 32
    version = f"Python {major}.{minor}.{patch} ({bits}-bit)"
    if major != 3 or minor not in (10, 11, 12) or bits != 64:
        raise RuntimeError(f"{version} is unsupported. Choose 64-bit Python 3.10, 3.11 or 3.12.")
    return version


def text_ready():
    return (importlib.util.find_spec("transformers") is not None and
            all((root/name).is_file() for name in tokenizer_files))


def install_text(pip):
    import urllib.request
    install_step("Installing text search", pip + ["transformers==4.57.6"])
    for name, expected in tokenizer_files.items():
        target = root/name
        if target.is_file() and verified(target, expected):
            continue
        status("Downloading " + name, True)
        tmp = job/"tokenizer.part"
        with urllib.request.urlopen(tokenizer_source + name, timeout=60) as response:
            tmp.write_bytes(response.read(2 << 20))
        if not verified(tmp, expected):
            raise RuntimeError("Tokenizer checksum mismatch. Retry setup.")
        tmp.replace(target)
    install_step("Checking text search", [str(runtime), "-I", "-B", str(Path(__file__).resolve()), "check_text"])


def setup(gpu, text_only=False):
    status("Preparing private Python environment…", True)
    pip = [str(runtime), "-I", "-m", "pip", "--isolated", "install", "--disable-pip-version-check"]
    if text_only:
        if not runtime.is_file() or not (root/"ready").is_file():
            raise RuntimeError("Run Install or repair CLAP first.")
        install_text(pip)
        return
    previous = (root/"ready").read_text() if (root/"ready").exists() else ""
    (root/"ready").unlink(missing_ok=True)
    if not runtime.exists():
        install_step("Creating private Python environment", [sys.executable, "-I", "-m", "venv", str(venv)])
    # Older pip rejects typing_extensions wheels on the PyTorch index and
    # falls back to a source build whose dependencies are missing there.
    install_step("Checking private pip", pip + ["--only-binary=:all:", "pip>=24.2"])
    channel = [] if sys.platform == "darwin" else ["--index-url", "https://download.pytorch.org/whl/" + ("cu128" if gpu else "cpu")]
    reinstall = ["--force-reinstall"] if previous and gpu != (previous == "GPU") else []
    install_step("Installing PyTorch", pip + channel + ["--upgrade", "--only-binary=typing-extensions"]
                 + reinstall + ["torch", "torchvision"])
    install_step("Installing CLAP and audio decoders", pip + ["numpy>=1.25,<2", "torchlibrosa", "soundfile>=0.12", "soxr", "h5py", "tqdm", "av"])
    # Use the inference dependencies only.
    install_step("Installing CLAP", pip + ["--no-deps", "laion-clap==1.1.7"])
    weights = root / checkpoint
    if not weights.exists() or not verified(weights):
        import urllib.request
        tmp = job / "model.part"
        with urllib.request.urlopen("https://huggingface.co/lukewys/laion_clap/resolve/main/" + checkpoint, timeout=90) as f, tmp.open("wb") as out:
            while data := f.read(1 << 20):
                out.write(data)
                status(f"{out.tell() >> 20} / 1777 MB · CLAP")
        if not verified(tmp):
            raise RuntimeError("Model checksum mismatch. Retry setup.")
        tmp.replace(weights)
    (root/"audio-v1.pt").unlink(missing_ok=True)
    install_step("Checking audio model", [str(runtime), "-I", "-B", str(Path(__file__).resolve()), "check", str(int(gpu))])
    install_text(pip)
    publish("ready", (job/"device").read_text(encoding="utf-8"))
    (job/"ready").replace(root/"ready")


def load_branch(torch, branch):
    # Both encoders live in the same verified CLAP checkpoint. Extract each
    # independently so audio-only sessions never load the language model.
    weights = root/(branch + "-v1.pt")
    if weights.exists():
        return torch.load(weights, map_location="cpu", weights_only=True, mmap=True)
    source = root / checkpoint
    if not source.exists():
        source = Path(importlib.util.find_spec("laion_clap").origin).parent / checkpoint
    if not source.exists() or not verified(source):
        raise RuntimeError("Missing or invalid CLAP weights. Run setup.")
    original = torch.load(source, map_location="cpu", weights_only=False, mmap=True)["state_dict"]
    prefixes = (branch + "_branch.", branch + "_projection.")
    state = {k.removeprefix("module."): v for k, v in original.items()
             if k.removeprefix("module.").startswith(prefixes)}
    tmp = job/(branch + ".part")
    torch.save(state, tmp)
    tmp.replace(weights)
    return state


def device_for(torch, gpu):
    torch.set_num_threads(max(1, min(4, (os.cpu_count() or 2)//2)))
    if gpu:
        if torch.cuda.is_available():
            return "cuda"
        if torch.backends.mps.is_available():
            return "mps"
        status("GPU unavailable · using CPU", True)
    return "cpu"


class TextEncoder:
    """LAION-CLAP's RoBERTa pooler and projection, with local weights only."""
    def __init__(self, gpu):
        import torch
        from transformers import RobertaConfig, RobertaModel, RobertaTokenizer
        self.torch = torch
        self.device = device_for(torch, gpu)
        self.tokenizer = RobertaTokenizer(vocab_file=str(root/"vocab.json"), merges_file=str(root/"merges.txt"))
        cfg = RobertaConfig(vocab_size=50265, max_position_embeddings=514, type_vocab_size=1, layer_norm_eps=1e-5)
        self.model = torch.nn.Module()
        self.model.text_branch = RobertaModel(cfg)
        self.model.text_projection = torch.nn.Sequential(torch.nn.Linear(768, 512), torch.nn.ReLU(), torch.nn.Linear(512, 512))
        state = load_branch(torch, "text")
        # Modern transformers derives this buffer from the input length.
        state.pop("text_branch.embeddings.position_ids", None)
        self.model.load_state_dict(state)
        self.model.to(self.device).eval()

    def encode(self, prompt):
        tokens = self.tokenizer(prompt, padding="max_length", truncation=True, max_length=77, return_tensors="pt")
        with self.torch.inference_mode():
            features = self.model.text_branch(**tokens.to(self.device)).pooler_output
            vector = self.torch.nn.functional.normalize(self.model.text_projection(features), dim=-1)
            if not self.torch.isfinite(vector).all():
                raise RuntimeError("Invalid text embedding")
            return vector[0].cpu().numpy()


def describe(prompt, gpu):
    global text_encoder
    if text_encoder is None:
        status("Loading text model…", True)
        text_encoder = TextEncoder(gpu)
    status("Analyzing description…", True)
    return text_encoder.encode(prompt)


class Encoder:
    def __init__(self, gpu):
        import torch
        import numpy as np
        self.device = device_for(torch, gpu)
        base = Path(importlib.util.find_spec("laion_clap").origin).parent
        # Import HTSAT directly to avoid loading tokenizers or text weights.
        module = types.ModuleType("_requiem_clap")
        module.__path__ = [str(base/"clap_module")]
        sys.modules[module.__name__] = module
        from _requiem_clap.htsat import create_htsat_model
        cfg = json.loads((base/"clap_module/model_configs/HTSAT-tiny.json").read_text())["audio_cfg"]
        self.model = torch.nn.Module()
        self.model.audio_branch = create_htsat_model(types.SimpleNamespace(**cfg))
        self.model.audio_projection = torch.nn.Sequential(torch.nn.Linear(768, 512), torch.nn.ReLU(), torch.nn.Linear(512, 512))
        self.model.load_state_dict(load_branch(torch, "audio"))
        self.model.to(self.device).eval()
        self.torch, self.np = torch, np
        print("Device:", self.device, flush=True)

    def samples(self, path, start, end):
        import soundfile as sf
        import soxr
        np = self.np
        try:
            with sf.SoundFile(path) as f:
                rate = f.samplerate
                a = max(0, int(rate*start))
                b = min(len(f), int(end*rate)) if end > start else len(f)
                if b <= a:
                    raise ValueError("Empty sound")
                # Deterministic windows across long recordings, bounded decoding.
                for offset in np.linspace(a, max(a, b-rate*10), min(3, (b-a-1)//(rate*10)+1), dtype=int):
                    f.seek(int(offset))
                    data = f.read(min(rate*10, b-int(offset)), dtype="float32", always_2d=True).mean(axis=1)
                    yield soxr.resample(data, rate, 48000) if rate != 48000 else data
        except sf.SoundFileError:
            import av
            with av.open(path) as file:
                resample = av.AudioResampler(format="flt", layout="mono", rate=48000)
                parts, length = [], 0
                if start:
                    file.seek(int(start*av.time_base))
                for frame in file.decode(audio=0):
                    t = frame.time or 0
                    for chunk in resample.resample(frame):
                        data = chunk.to_ndarray().flatten()[max(0, int((start-t)*48000)):]
                        parts.append(data)
                        length += len(data)
                    if length >= 480000:
                        break
                yield np.concatenate(parts)[:min(480000, int((end-start)*48000)) if end > start else 480000]

    def embed(self, audio):
        np, torch = self.np, self.torch
        batch = []
        for data in audio:
            x = np.clip(data[:480000], -1, 1)
            if not len(x):
                raise ValueError("No samples")
            x = (x*32767).astype(np.int16).astype(np.float32)/32767
            x = np.tile(x, 480000//len(x))
            batch.append(np.pad(x, (0, 480000-len(x))))
        with torch.inference_mode():
            features = self.model.audio_branch({"waveform": torch.from_numpy(np.stack(batch))}, device=self.device)
            y = self.model.audio_projection(features["embedding"])
            vectors = torch.nn.functional.normalize(y, dim=-1).cpu().numpy()
        if not np.all(np.isfinite(vectors)):
            raise ValueError("Invalid embedding")
        return vectors

    def encode(self, path, start=0., end=0.):
        y = self.embed(self.samples(path, start, end)).mean(0)
        return y/max(1e-9, self.np.linalg.norm(y))


def model(gpu):
    global encoder
    if encoder is None:
        status("Loading CLAP…", True)
        encoder = Encoder(gpu)
    return encoder


def stamp(file):
    st = os.stat(file)
    return f"{st.st_size}/{st.st_mtime_ns}"


def open_index():
    db = sqlite3.connect(root/"index-v1.sqlite3", timeout=10)
    db.executescript("""
        PRAGMA journal_mode=WAL;
        PRAGMA synchronous=NORMAL;
        CREATE TABLE IF NOT EXISTS audio(id INTEGER PRIMARY KEY, path TEXT UNIQUE, version TEXT, disk TEXT, vector BLOB);
        CREATE TABLE IF NOT EXISTS sources(name TEXT PRIMARY KEY, version TEXT);
        CREATE TABLE IF NOT EXISTS member(db TEXT, id INTEGER, offset INTEGER, PRIMARY KEY(db,id)) WITHOUT ROWID;
        CREATE INDEX IF NOT EXISTS by_audio ON member(id);
    """)
    return db


# Media Explorer uses one of three quoting characters. Preserve original
# metadata records by storing offsets instead of duplicating the database.
token = re.compile(r"""\"([^\"]*)\"|'([^']*)'|\x60([^\x60]*)\x60|(\S+)""")


def fields(line):
    for match in token.finditer(line):
        yield match[0], match[match.lastindex]


def records(source):
    base = None
    with source.open("rb") as f:
        while True:
            offset = f.tell()
            line = f.readline()
            if not line:
                break
            if offset == 0:
                line = line.removeprefix(b"\xef\xbb\xbf")
            if line.startswith((b"PATH ", b"FILE ")):
                values = fields(line[5:].decode("utf-8", "replace"))
                first = next(values, None)
                if not first or not first[1]:
                    continue
                if line.startswith(b"PATH "):
                    base = Path(first[1])
                else:
                    if not os.path.isabs(first[1]) and not (base and base.is_absolute()):
                        continue
                    path = os.path.normpath(os.path.join(base or "", first[1]))
                    yield path, offset, line[5+len(first[0].encode()):].strip().decode("utf-8", "replace")


def update(db, source, gpu, op, title=""):
    name, revision = str(source), stamp(source)
    previous = db.execute("SELECT version FROM sources WHERE name=?", (name,)).fetchone()
    if op == "query" and previous == (revision,):
        return 0
    title = title or source.stem
    status("Reading " + title, True)
    db.execute("DROP TABLE IF EXISTS temp.pending")
    db.execute("CREATE TEMP TABLE pending(path TEXT PRIMARY KEY, offset INTEGER, version TEXT) WITHOUT ROWID")
    with db:
        for i, row in enumerate(records(source)):
            if i % 2048 == 0:
                status(f"Reading {title} · {i:,}")
            db.execute("INSERT OR IGNORE INTO pending VALUES(?,?,?)", row)
    total = db.execute("SELECT count(*) FROM pending").fetchone()[0]
    failures = 0
    changes = []
    failed = []
    # Small commits let a cancelled first build resume without losing its
    # completed embeddings. Publish membership only after a complete scan.
    cursor = db.execute("""SELECT p.path, p.version, a.version, a.disk FROM pending p
                           LEFT JOIN audio a USING(path) ORDER BY p.path""")
    for i, (path, version, saved, disk) in enumerate(cursor, 1):
        if saved == version and op == "query" and disk:
            if i % 1024 == 0:
                status(f"Checking {title} · {i:,}/{total:,}")
            continue
        status(f"{i:,}/{total:,} · {title}")
        try:
            actual = stamp(path)
        except OSError:
            failures += 1
            failed.append((path,))
            continue
        if op != "rebuild" and disk == actual:
            if saved != version:
                db.execute("UPDATE audio SET version=? WHERE path=?", (version, path))
            continue
        enc = model(gpu)
        try:
            vector = enc.encode(path)
        except (OSError, ValueError) as exc:
            failed.append((path,))
            print("Skipped", path, exc, flush=True)
            failures += 1
            continue
        changes.append((path, version, actual, vector.tobytes()))
        if len(changes) >= 16 or i == total:
            save(db, changes)
    save(db, changes)
    db.executemany("DELETE FROM pending WHERE path=?", failed)
    if stamp(source) != revision:
        raise RuntimeError("Database changed. Please retry.")
    with db:
        db.execute("DROP TABLE IF EXISTS temp.retired")
        db.execute("CREATE TEMP TABLE retired AS SELECT id FROM member WHERE db=?", (name,))
        db.execute("DELETE FROM member WHERE db=?", (name,))
        db.execute("""INSERT INTO member SELECT ?, a.id, p.offset FROM pending p
                      JOIN audio a USING(path) WHERE a.version=p.version""", (name,))
        db.execute("INSERT OR REPLACE INTO sources VALUES(?,?)", (name, revision))
        db.execute("DELETE FROM audio WHERE id IN (SELECT id FROM retired) AND NOT EXISTS (SELECT 1 FROM member WHERE member.id=audio.id)")
    return failures


def save(db, changes):
    with db:
        db.executemany("""INSERT INTO audio(path,version,disk,vector) VALUES(?,?,?,?)
                          ON CONFLICT(path) DO UPDATE SET version=excluded.version, disk=excluded.disk, vector=excluded.vector""", changes)
    changes.clear()


def ranking(db, sources, refs, limit, match_all, gpu, prompt="", text_weight=None):
    import heapq
    import numpy as np
    if text_weight is not None:
        if not refs or not prompt or not 0 <= text_weight <= 100:
            raise ValueError("Select reference audio and enter a description with a valid weight.")
    elif bool(prompt) == bool(refs):
        raise ValueError("Enter a description or select reference audio.")
    vectors, exclude = [], set()
    for path, start, end in refs:
        status("Analyzing " + Path(path).name, True)
        exclude.add(os.path.normcase(os.path.normpath(path)))
        key = (path, stamp(path), start, end)
        if float(start) == 0 and float(end) == 0:
            cached = db.execute("SELECT vector FROM audio WHERE path=? AND disk=?", (path, key[1])).fetchone()
            if cached:
                vectors.append(np.frombuffer(cached[0], np.float32))
                continue
        if key not in references:
            if len(references) >= 128:
                references.pop(next(iter(references)))
            references[key] = model(gpu).encode(path, float(start), float(end))
        vectors.append(references[key])
    if text_weight is not None:
        # Blend each reference once. Without renormalizing, each dot product
        # equals the weighted audio and text scores, even with max/min below.
        weight = text_weight / 100
        text = describe(prompt, gpu)
        vectors = [(1 - weight) * vector + weight * text for vector in vectors]
    elif prompt:
        vectors.append(describe(prompt, gpu))
    query = np.stack(vectors).T
    status("Finding similar sounds…", True)
    db.execute("DROP TABLE IF EXISTS temp.scope")
    db.execute("CREATE TEMP TABLE scope(name TEXT PRIMARY KEY)")
    db.executemany("INSERT OR IGNORE INTO scope VALUES(?)", [(str(x),) for x in sources])
    cursor = db.execute("""SELECT id,vector,path FROM audio WHERE id IN
                           (SELECT id FROM member JOIN scope ON db=name)""")
    best = []
    while rows := cursor.fetchmany(2048):
        status("Finding similar sounds…")
        batch = np.frombuffer(b"".join(row[1] for row in rows), np.float32).reshape(-1, 512)
        scores = batch @ query
        scores = (np.min if match_all else np.max)(scores, axis=1)
        n = min(len(rows), limit+len(exclude))
        for i in np.argpartition(scores, -n)[-n:]:
            candidate = float(scores[i]), rows[i][0], rows[i][2]
            if len(best) == limit and candidate <= best[0]:
                continue
            if os.path.normcase(os.path.normpath(candidate[2])) not in exclude:
                heapq.heappush(best, candidate)
                if len(best) > limit:
                    heapq.heappop(best)
    return sorted(best, reverse=True)


def write_results(db, best):
    # Only the transient view has a sort key. Source files and databases
    # are opened read-only. Return actual track numbers to the display layer.
    with contextlib.ExitStack() as stack:
        out = stack.enter_context((job/"result").open("w", encoding="utf-8"))
        scores = stack.enter_context((job/"scores").open("w", encoding="utf-8"))
        files = {}
        for rank, (score, identifier, path) in enumerate(best, 1):
            name, offset = db.execute("""SELECT db,offset FROM member JOIN scope ON db=name
                                         WHERE id=? LIMIT 1""", (identifier,)).fetchone()
            if name not in files:
                if stamp(name) != db.execute("SELECT version FROM sources WHERE name=?", (name,)).fetchone()[0]:
                    raise RuntimeError("Database changed. Please retry.")
                files[name] = stack.enter_context(open(name, "rb"))
            f = files[name]
            f.seek(offset)
            header = f.readline().decode("utf-8-sig").strip()
            quote = next(c for c in ('"', "'", chr(96)) if c not in path)
            extra = " ".join(raw for raw, _ in list(fields(header))[2:])
            out.write(f"FILE {quote}{path}{quote} {extra}\n")
            track = ""
            for line in f:
                if not line.startswith((b"DATA ", b"USER ")):
                    break
                keep = []
                for raw, value in fields(line.decode("utf-8", "replace")):
                    if value.startswith("m:") and line.startswith(b"DATA "):
                        track = value[2:].replace("\t", " ")
                    else:
                        keep.append(raw)
                if len(keep) > 1:
                    out.write(" ".join(keep)+"\n")
            out.write(f"DATA m:{rank:04d}\n")
            scores.write(f"{min(1,score)*100:.1f}%\t{track}\n")


def run(request):
    version = python_version()
    if request == "version":
        return "version\t"+version
    lines = [line.split("\t") for line in request.rstrip("\n").split("\n")]
    op, gpu, limit, mode = lines[0]
    gpu = gpu == "1"
    if op == "setup_text":
        setup(gpu, text_only=True)
        return "Text search ready"
    if op == "setup":
        setup(gpu)
        return "CLAP ready · "+(root/"ready").read_text(encoding="utf-8")
    if (Path(sys.prefix) == venv and not (root/"ready").exists()) or not importlib.util.find_spec("laion_clap"):
        return "setup"
    prompt = next((line[1].strip() for line in lines[1:] if line[0] == "T" and len(line) == 2), "")
    text_weight = next((int(line[1]) for line in lines if line[0] == "W" and len(line) == 2), None)
    if mode == "text" or text_weight is not None:
        if not prompt:
            raise ValueError("Enter a sound description.")
        if not text_ready():
            return "setup_text" if runtime.is_file() and (root/"ready").is_file() else "setup"
    db = open_index()
    try:
        titles = {Path(line[1]): line[2] if len(line)>2 else "" for line in lines[1:] if line[0] == "D"}
        sources = list(titles)
        if op == "query" and any(not db.execute("SELECT 1 FROM sources WHERE name=?", (str(p),)).fetchone() for p in sources):
            return "confirm"
        if op == "confirmed":
            op = "query"
        if op == "indexed":
            sources = [p for p in sources if db.execute("SELECT 1 FROM sources WHERE name=?", (str(p),)).fetchone() and p.is_file()]
            op = "query"
        if not sources:
            raise RuntimeError("No indexed databases. Choose Setup > Update all indexes.")
        skipped = 0
        active = []
        for source in sources:
            if not source.is_file() and len(sources) > 1:
                print("Unavailable database:", source)
                skipped += 1
                continue
            skipped += update(db, source, gpu, op, titles[source])
            active.append(source)
        suffix = f" · {skipped} skipped" if skipped else ""
        if op == "query":
            refs = [line[1:] for line in lines if line[0] == "R"]
            best = ranking(db, active, refs, int(limit), mode == "all", gpu, prompt, text_weight)
            write_results(db, best)
            return f"results\t{len(best)} matches" + suffix
        return "Index ready" + suffix
    finally:
        db.close()


def serve():
    until = time.monotonic()+180
    request = job/"request"
    while time.monotonic() < until and not (job/"stop").exists():
        if not request.exists():
            time.sleep(.08)
            continue
        text = ""
        try:
            text = request.read_text(encoding="utf-8")
            request.unlink()
            result = run(text)
        except InterruptedError:
            result = "Cancelled"
        except Exception as exc:
            traceback.print_exc()
            result = "error\t"+str(exc).split("\n")[0][:220]
        publish("done", result)
        if text == "version" or text.startswith(("setup\t", "setup_text\t")) or result in ("setup", "setup_text"):
            break
        until = time.monotonic()+180


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "check_text":
        (root/"text-v1.pt").unlink(missing_ok=True)
        describe("A bell ringing", False)
    elif len(sys.argv) > 1 and sys.argv[1] == "check":
        enc = model(sys.argv[2] == "1")
        enc.embed([enc.np.zeros(480000, dtype=enc.np.float32)])
        publish("device", "CPU" if enc.device == "cpu" else "GPU")
    else:
        with (root/"similarity.log").open("a", encoding="utf-8", buffering=1) as log:
            sys.stdout = sys.stderr = log
            try:
                serve()
            finally:
                # Only this worker owns these files. Leave a completed
                # response in place until the plugin acknowledges it.
                for _ in range(200):
                    if (job/"stop").exists() or not (job/"done").exists():
                        break
                    time.sleep(.05)
                if job.name.startswith("session-") and not (job/"request").exists():
                    for item in ("model.part", "audio.part", "text.part", "tokenizer.part", "device", "result", "scores", "cancel", "progress",
                                 "stop", "done", "worker.py"):
                        with contextlib.suppress(OSError):
                            (job/item).unlink(missing_ok=True)
                    with contextlib.suppress(OSError):
                        job.rmdir()
