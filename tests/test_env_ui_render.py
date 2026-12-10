"""Host checks for the LUMEN widgets used by the environment screen.

The layout has no room to spare on a 128x64 panel, so a wider font, a longer
AQI word or a moved row fails here instead of on the board; the menu widget is
driven through its page ops so option cycling stays total.
"""

import concurrent.futures
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
INCLUDES = [
    ROOT / "tests" / "native" / "stubs",
    ROOT / "src",
    ROOT / "components" / "xiao_env" / "include",
    ROOT / "components" / "lumen" / "core",
    ROOT / "components" / "lumen" / "widget",
    ROOT / "components" / "lumen" / "fonts",
    ROOT / "components" / "lumen" / "third_party" / "u8g2" / "csrc",
]
LUMEN = sorted(
    list((ROOT / "components" / "lumen" / "core").glob("*.c"))
    + list((ROOT / "components" / "lumen" / "widget").glob("*.c"))
    + [ROOT / "components" / "lumen" / "fonts" / "u8g2_fonts_subset.c"]
    + list((ROOT / "components" / "lumen" / "third_party" / "u8g2" / "csrc").glob("*.c"))
)
ENV_CHECK = ROOT / "tests" / "native" / "env_ui_render_check.c"
MENU_CHECK = ROOT / "tests" / "native" / "lm_menu_check.c"


def _compiler():
    for cc in ("cc", "gcc", "clang"):
        path = shutil.which(cc)
        if path:
            return path
    return None


class EnvScreenTest(unittest.TestCase):
    def test_env_screen_and_menu_widgets(self):
        cc = _compiler()
        if cc is None:
            self.skipTest("no host C compiler found")
        flags = [f"-I{inc}" for inc in INCLUDES]
        with tempfile.TemporaryDirectory() as tmp:
            tmp = pathlib.Path(tmp)
            # LUMEN predates -Werror clean; the checks stay strict.
            def build(source):
                obj = tmp / (source.stem + ".o")
                run = subprocess.run(
                    [cc, "-std=c99", "-w", "-D", "XIAO_ESP32S3=1", *flags,
                     "-c", str(source), "-o", str(obj)],
                    capture_output=True, text=True,
                )
                return source, obj, run

            # 43 small files: compiling them one after another is the slowest
            # part of the suite, and they are independent.
            with concurrent.futures.ThreadPoolExecutor() as pool:
                built = list(pool.map(build, LUMEN))
            for source, _, run in built:
                self.assertEqual(run.returncode, 0, f"{source}: {run.stdout}{run.stderr}")
            objects = [str(obj) for _, obj, _ in built]

            exe = self._build(cc, flags, tmp, ENV_CHECK, objects, "env_ui_render_check")
            frames = tmp / "frames"
            frames.mkdir()
            run = subprocess.run([exe, str(frames)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("env ui layout OK", run.stdout)

            for name in ("normal", "warmup", "offline"):
                data = (frames / f"{name}.pbm").read_bytes()
                header, _, _ = data.split(b"\n", 2)
                self.assertEqual(header, b"P4")
                self.assertEqual((frames / f"{name}.pbm").read_bytes().split(b"\n")[1], b"128 64")

            exe = self._build(cc, flags, tmp, MENU_CHECK, objects, "lm_menu_check")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("lm menu OK", run.stdout)

    def _build(self, cc, flags, tmp, check, objects, name):
        obj = tmp / (check.stem + ".o")
        build = subprocess.run(
            [cc, "-std=c99", "-Wall", "-Wextra", "-Werror", "-D", "XIAO_ESP32S3=1",
             *flags, "-c", str(check), "-o", str(obj)],
            capture_output=True, text=True,
        )
        self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
        exe = tmp / name
        build = subprocess.run(
            [cc, str(obj), *objects, "-lm", "-o", str(exe)],
            capture_output=True, text=True,
        )
        self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
        return str(exe)


if __name__ == "__main__":
    unittest.main()
