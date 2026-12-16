"""S1/S4: native test fixtures must honor the caller-owned TMPDIR."""
import os
import importlib.util
import io
from unittest import mock
from pathlib import Path
import subprocess
import tempfile
import unittest

GUARD = r'''#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char *checked_mkdtemp(char *path) {
    const char *root=getenv("TMPDIR");
    size_t n=root?strlen(root):0;
    if (!n || strncmp(path,root,n) || path[n]!='/') {
        fprintf(stderr,"native fixture ignored TMPDIR: %%s\n",path);
        exit(91);
    }
    return mkdtemp(path);
}
#define mkdtemp checked_mkdtemp
#include "%s"
'''

class NativeSaveScratchTest(unittest.TestCase):
    def test_native_fixtures_stay_inside_tmpdir(self):
        project = Path(os.environ.get("VP_VERIFY_ROOT", Path(__file__).resolve().parents[1]))
        scratch = Path(tempfile.mkdtemp(prefix="native-isolation-"))
        print(f"scratch: {scratch}", flush=True)
        (scratch / "home").mkdir()
        env = dict(os.environ, HOME=str(scratch / "home"), TMPDIR=str(scratch))
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "libzip"],
                                        env=env, text=True).split()
        for fixture in ("test_native_save_store.c", "test_native_save_archive.c"):
            with self.subTest(fixture=fixture):
                wrapper = scratch / fixture
                wrapper.write_text(GUARD % str(project / "tests" / fixture))
                binary = scratch / fixture.removesuffix(".c")
                command = ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                           "-Iinclude", "-Isrc/vita", "src/core/vitashelflauncher.c",
                           "src/core/savestates.c", "src/vita/savestate_store.c",
                           "src/vita/native_save_store.c", "src/vita/native_save_archive.c",
                           str(wrapper), *flags, "-pthread", "-o", str(binary)]
                compiled = subprocess.run(command, cwd=project, env=env, capture_output=True, text=True)
                self.assertEqual((compiled.returncode, compiled.stderr), (0, ""))
                result = subprocess.run([str(binary)], cwd=scratch, env=env, capture_output=True, text=True)
                self.assertEqual((result.returncode, result.stderr), (0, ""))

    def test_python_fixtures_stay_inside_tmpdir(self):
        project = Path(os.environ.get("VP_VERIFY_ROOT", Path(__file__).resolve().parents[1]))
        scratch = Path(tempfile.mkdtemp(prefix="python-isolation-"))
        print(f"scratch: {scratch}", flush=True)
        original = tempfile.mkdtemp
        owned = Path(os.environ.get("TMPDIR", tempfile.gettempdir()))
        def checked(suffix=None, prefix=None, dir=None):
            chosen = Path(dir) if dir is not None else scratch
            if chosen != owned and owned not in chosen.parents:
                raise RuntimeError(f"test fixture ignored TMPDIR: {chosen}")
            return original(suffix=suffix, prefix=prefix, dir=chosen)
        for fixture in ("test_savestate_publication.py", "test_savestate_retry.py"):
            with self.subTest(fixture=fixture):
                spec = importlib.util.spec_from_file_location("isolated_probe", project / "tests" / fixture)
                module = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(module)
                suite = unittest.defaultTestLoader.loadTestsFromModule(module)
                output = io.StringIO()
                with mock.patch("tempfile.mkdtemp", checked):
                    result = unittest.TextTestRunner(stream=output).run(suite)
                self.assertTrue(result.wasSuccessful(), output.getvalue())

if __name__ == "__main__":
    unittest.main()
