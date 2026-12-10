"""Compile and run the SHT40/ENS160 protocol checks on the host."""

import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
INCLUDE = ROOT / "components" / "xiao_env" / "include"
SOURCES = [
    str(ROOT / "components" / "xiao_env" / "env_decode.c"),
    str(ROOT / "tests" / "native" / "env_decode_check.c"),
]


def _compiler():
    for cc in ("cc", "gcc", "clang"):
        path = shutil.which(cc)
        if path:
            return path
    return None


class EnvDecodeSelfTest(unittest.TestCase):
    def test_decode_and_invalid_paths(self):
        cc = _compiler()
        if cc is None:
            self.skipTest("no host C compiler found")
        with tempfile.TemporaryDirectory() as tmp:
            exe = str(pathlib.Path(tmp) / "env_decode_check")
            build = subprocess.run(
                [cc, "-std=c99", "-Wall", "-Wextra", "-Werror",
                 f"-I{INCLUDE}", *SOURCES, "-lm", "-o", exe],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("self-test OK", run.stdout)


if __name__ == "__main__":
    unittest.main()
