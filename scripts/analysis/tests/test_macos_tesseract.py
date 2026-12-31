import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
import macos_tesseract


class TesseractTests(unittest.TestCase):
    def setUp(self):
        output = patch("macos_tesseract.subprocess.check_output")
        self.output = output.start()
        self.addCleanup(output.stop)
        run = patch("macos_tesseract.subprocess.run")
        self.run = run.start()
        self.addCleanup(run.stop)

    def test_compatible_bottle(self):
        for minimum, target in [("27.0", "27.0.0"), ("27.9", "27.10"), ("27.2", "27.2")]:
            self.output.side_effect = ["/opt/tesseract", f"    minos {minimum}\n"]
            macos_tesseract.ensure_compatible(target)
        self.run.assert_not_called()

    def test_newer_bottle(self):
        self.output.side_effect = ["/opt/tesseract", "  minos 27.2\n    sdk 27.3",
                                   "/opt/tesseract", "  minos 27.0"]
        macos_tesseract.ensure_compatible("27.0.1")
        self.run.assert_called_once()
        self.assertEqual(self.run.call_args.args[0], ["brew", "reinstall", "--build-from-source", "tesseract"])
        self.assertEqual(self.output.call_count, 4)

    def test_still_too_new(self):
        self.output.side_effect = ["/opt/tesseract", "minos 27.2"] * 2
        with self.assertRaises(RuntimeError):
            macos_tesseract.ensure_compatible("27.0.1")
        self.run.assert_called_once()

    def test_missing_minimum(self):
        self.output.side_effect = ["/opt/tesseract", "sdk 27.2"]
        with self.assertRaises(ValueError):
            macos_tesseract.ensure_compatible("27.0.1")
        self.run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
