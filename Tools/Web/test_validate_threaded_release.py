import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class ThreadedReleaseTests(unittest.TestCase):
    def test_unsupported_python_stops_before_touching_artifacts_or_building(self):
        script = Path(__file__).with_name("validate_threaded_release.sh").resolve()
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            marker = root / "artifacts" / "revision.txt"
            marker.parent.mkdir()
            marker.write_text("previous successful revision\n")
            for command, code in (("python3", 1), ("cmake", 99)):
                stub = root / command
                stub.write_text(f"#!/bin/sh\nexit {code}\n")
                stub.chmod(0o755)
            result = subprocess.run(["bash", str(script), str(root)], capture_output=True, text=True,
                                    env={**os.environ, "PATH": f"{root}:{os.environ['PATH']}"})
            self.assertEqual(result.returncode, 2)
            self.assertIn("Python 3.10", result.stderr)
            self.assertEqual(marker.read_text(), "previous successful revision\n")


if __name__ == "__main__":
    unittest.main()
