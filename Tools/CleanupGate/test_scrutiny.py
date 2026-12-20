"""Exercise the author and reviewer scopes against a local feature branch."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class ScrutinyTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        self.source = self.root / "sample file.cpp"
        self.original = "int tmp = 0;\n"
        self.source.write_text(self.original)
        self.git("add", ".")
        self.git("commit", "-qm", "base")
        self.git("branch", "feature-base")

    def git(self, *args):
        subprocess.run(["git", *args], cwd=self.root, check=True)

    def scan(self, *args):
        return subprocess.check_output(
            [sys.executable, "-I", Path(__file__).with_name("scrutiny.py"), "feature-base", *args],
            cwd=self.root, text=True)

    def test_scopes_and_line_numbers(self):
        self.source.write_text(self.original + "#include <thread>\nstd::thread worker;\n")
        self.git("commit", "-qam", "branch")
        self.source.write_text(self.source.read_text() + "float values[3];\n")
        self.git("add", ".")
        self.source.write_text(self.source.read_text() + "auto value = [&] {};\n")
        (self.root / "new file.py").write_text("# TODO previously\nidx = 0\n")
        committed = self.scan("--committed")
        self.assertIn("sample file.cpp:2: include", committed)
        self.assertIn("sample file.cpp:3: thread", committed)
        self.assertNotIn("sample file.cpp:4:", committed)
        self.assertNotIn("new file.py", committed)
        staged = self.scan("--staged")
        self.assertIn("sample file.cpp:4: array", staged)
        self.assertNotIn("sample file.cpp:5:", staged)
        working = self.scan()
        self.assertNotIn("sample file.cpp:1:", working)
        self.assertIn("sample file.cpp:5: capture", working)
        self.assertIn("new file.py:1: todo", working)
        self.assertIn("new file.py:1: history", working)
        self.assertIn("new file.py:2: name", working)

    def test_target_only_changes_are_excluded(self):
        self.git("checkout", "-qb", "topic")
        self.git("checkout", "-q", "feature-base")
        self.source.write_text("")
        self.git("commit", "-qam", "target advances")
        self.git("checkout", "-q", "topic")
        self.assertIn("0 candidates", self.scan("--committed"))

    def test_deletion_and_empty_diff(self):
        self.assertIn("0 candidates", self.scan())
        self.source.unlink()
        self.assertIn("0 candidates", self.scan())
