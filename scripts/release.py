"""Validate five standalone extension files. Publishing requires an explicit flag."""
import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('directory', type=Path)
parser.add_argument('--publish', action='store_true')
args = parser.parse_args()
version = re.search(r'project\s*\(\s*Requiem\s+VERSION\s+(\d+\.\d+\.\d+)\s+LANGUAGES',
                    (root / 'CMakeLists.txt').read_text()).group(1)
tag = 'v' + version


def version_notes(filename):
    text = (root / filename).read_text(encoding='utf-8')
    sections = re.findall(rf'^## {re.escape(version)}[ \t]*\n(.*?)(?=^## |\Z)',
                          text, flags=re.MULTILINE | re.DOTALL)
    if len(sections) != 1 or not sections[0].strip():
        raise SystemExit(f'Expected one non-empty "## {version}" section in {filename}')
    return sections[0].strip()


notes = (f"## English\n\n{version_notes('release-notes.md')}\n\n"
         f"## 简体中文\n\n{version_notes('release-notes.zh-CN.md')}\n")
targets = {'aarch64.so': 183, 'x86_64.so': 62, 'arm64.dylib': 0x100000c,
           'x86_64.dylib': 0x1000007, 'x64.dll': 0x8664}
assets = []
for suffix, arch in targets.items():
    path = args.directory / ('reaper_requiem-' + suffix)
    data = path.read_bytes()
    if suffix.endswith('.so'):
        valid = data[:6] == b'\x7fELF\x02\x01' and int.from_bytes(data[18:20], 'little') == arch
    elif suffix.endswith('.dll'):
        offset = int.from_bytes(data[60:64], 'little')
        valid = data[:2] == b'MZ' and data[offset:offset+6] == b'PE\0\0\x64\x86'
    else:
        valid = data[:4] == b'\xcf\xfa\xed\xfe' and int.from_bytes(data[4:8], 'little') == arch
    if not valid or b'ReaperPluginEntry' not in data:
        raise SystemExit('Wrong architecture or missing entry point in ' + path.name)
    assets.append(path)
    print(hashlib.sha256(data).hexdigest(), path.name)
print('Requiem', tag)
print(notes)
if args.publish:
    import os
    sha = os.environ['GITHUB_SHA']
    releases = json.loads(subprocess.check_output(
        ['gh', 'release', 'list', '--limit', '1000', '--json', 'tagName,isDraft']))
    if any(r['tagName'] == tag for r in releases):
        print('Existing release preserved. Bump the CMake version to publish a new build.')
    else:
        subprocess.run(['gh', 'release', 'create', tag, '--target', sha, '--draft',
                        '--title', 'Requiem ' + version, '--notes-file', '-', *assets],
                       input=notes, encoding='utf-8', check=True)
        subprocess.run(['gh', 'release', 'edit', tag, '--draft=false'], check=True)
