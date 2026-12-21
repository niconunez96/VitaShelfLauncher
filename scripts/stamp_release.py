"""Publish the version inside the VPK and hash the final bytes for Vita clients."""
import hashlib
from pathlib import Path
import re
import sys
import zipfile


def stamp(tag: str, assets: Path, notes: Path) -> None:
    if not re.fullmatch(r'v[0-9]{1,8}(?:\.[0-9]{1,8}){2}', tag):
        raise ValueError('Expected a stable release tag')
    package = assets / f'VitaShelfLauncher-{tag}.vpk'
    with zipfile.ZipFile(package, 'a') as archive:
        if 'release.txt' in archive.namelist() or archive.testzip():
            raise ValueError('Already stamped or corrupt VPK')
        archive.writestr('release.txt', tag)
        expanded = sum(entry.file_size for entry in archive.infolist())
    digest = hashlib.sha256(package.read_bytes()).hexdigest()
    lines = []
    for line in notes.read_text(encoding='utf-8').splitlines():
        if line.startswith('**Full Changelog**'):
            break
        line = line.split(' in https://github.com/')[0].strip()
        if line and line != "## What's Changed":
            lines.append(line)
    header = f'{tag}\n{package.stat().st_size}\n{expanded}\n{digest}\n'
    (assets / 'update.txt').write_text(header + '\n'.join(lines)[:4096], encoding='utf-8')


if __name__ == '__main__':
    stamp(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]))
