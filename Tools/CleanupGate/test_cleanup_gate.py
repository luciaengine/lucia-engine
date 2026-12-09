"""Tests the files the cleanup gate writes with --update-baseline, and its check of the files the baseline names."""
import json
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
kGateFolder = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, kGateFolder)

import cleanup_gate  # noqa: E402


def write_text(folder, name, text):
    path = os.path.join(folder, name)
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    return path


def read_text(path):
    with open(path, "r", encoding="utf-8") as file:
        return file.read()


class UpdateBaselineTests(unittest.TestCase):
    def test_allowlist_update_changes_only_the_lowered_line(self):
        text = ("# Boundaries that stay raw.\n"
                "\n"
                "A.cpp:std_thread:2                # a watchdog\n"
                "LongerName.cpp:sleep_poll:1  # a socket thread\n"
                "B.cpp:atomic_spin:1   # a modal\n")
        with tempfile.TemporaryDirectory() as folder:
            path = write_text(folder, "allowlist.txt", text)
            lines = cleanup_gate.read_allowlist(path, cleanup_gate.pattern_classes())
            allowlisted = {("A.cpp", "std_thread"): 1, ("LongerName.cpp", "sleep_poll"): 1, ("B.cpp", "atomic_spin"): 0}
            cleanup_gate.write_allowlist(path, lines, allowlisted)
            self.assertEqual(read_text(path), text.replace("A.cpp:std_thread:2", "A.cpp:std_thread:1").replace("B.cpp:atomic_spin:1   # a modal\n", ""))

    def test_baseline_update_changes_only_the_lines_whose_counts_changed(self):
        counts = {"01_a": {"p": {"A.cpp": 2, "B.cpp": 1, "C.cpp": 4}, "q": {}}, "02_b": {"r": {"D.cpp": 1}}}
        text = json.dumps(counts, indent=1, sort_keys=True) + "\n"
        text = text.replace('   "B.cpp": 1,', '    "B.cpp": 1,')
        with tempfile.TemporaryDirectory() as folder:
            path = write_text(folder, "baseline.json", text)
            counts["01_a"]["p"]["C.cpp"] = 3
            cleanup_gate.write_baseline(path, counts)
            self.assertEqual(read_text(path), text.replace('"C.cpp": 4', '"C.cpp": 3'))


class MissingFileTests(unittest.TestCase):
    def test_a_baseline_entry_for_a_missing_file_is_a_failure_naming_the_file(self):
        with tempfile.TemporaryDirectory() as root:
            write_text(root, "Present.cpp", "")
            baseline = {"01_a": {"p": {"Present.cpp": 1, "Moved.h": 2}}}
            failures = cleanup_gate.find_missing_files(baseline, root)
            self.assertEqual(len(failures), 1)
            self.assertIn("Moved.h", failures[0])
            self.assertIn("delete the line, or move it to the file's new path", failures[0])


if __name__ == "__main__":
    unittest.main()
