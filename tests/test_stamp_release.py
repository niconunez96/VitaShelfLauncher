import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    path = root / 'VitaShelfLauncher-v1.2.3.vpk'
    with zipfile.ZipFile(path, 'w') as archive:
        archive.writestr('eboot.bin', b'game')
    notes = root / 'notes.md'
    notes.write_text("## What's Changed\n* Fix in https://github.com/a/b/pull/1\n")
    subprocess.run([sys.executable, 'scripts/stamp_release.py', 'v1.2.3', root, notes], check=True)
    with zipfile.ZipFile(path) as archive:
        assert archive.read('release.txt') == b'v1.2.3'
        assert archive.read('eboot.bin') == b'game'
    assert (root / 'update.txt').read_text().splitlines() == [
        'v1.2.3', str(path.stat().st_size), '10', hashlib.sha256(path.read_bytes()).hexdigest(), '* Fix']
