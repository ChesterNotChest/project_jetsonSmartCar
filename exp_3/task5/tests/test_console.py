import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("build_ls", Path(__file__).resolve().parents[1] / "build_ls.py")
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


class ConsolePatchTest(unittest.TestCase):
    def test_output_keeps_interrupts_enabled_and_accepts_empty_string(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "dprintf.c"
            path.write_text("unsigned int intSave = 0;\nvoid dputs() {\n    intSave = LOS_IntLock();\n    send();\n    LOS_IntRestore(intSave);\n}\nif(len > 0) print();")
            digest = build.prepare_console(path)
            self.assertIn("send();", path.read_text())
            self.assertNotIn("LOS_Int", path.read_text())
            self.assertIn("if(len >= 0)", path.read_text())
            self.assertEqual(digest, build.prepare_console(path))

    def test_unexpected_layout_does_not_write(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "dprintf.c"
            path.write_text("    intSave = LOS_IntLock();")
            before = path.read_bytes()
            with self.assertRaises(ValueError):
                build.prepare_console(path)
            self.assertEqual(before, path.read_bytes())


if __name__ == "__main__":
    unittest.main()
