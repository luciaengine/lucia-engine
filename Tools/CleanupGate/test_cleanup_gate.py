"""Tests the cleanup gate: the files it writes with --update-baseline, missing-file checks, and its verdict over a scratch git
tree with a scratch baseline and allowlist (a rise fails and names the file, a fall passes with a NOTE line, and --update-baseline
refuses on a rise and writes on a fall)."""
import json
import os
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
kGateFolder = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, kGateFolder)

import cleanup_gate  # noqa: E402

kGate = os.path.join(kGateFolder, "cleanup_gate.py")

kThreadFile = "Engine/Source/Jobs/Spawner.cpp"
kFutureFile = "Engine/Source/Jobs/Result.cpp"
kWaitFile = "Engine/Source/Jobs/Waiter.cpp"
kNewThreadFile = "Engine/Source/Jobs/Launcher.cpp"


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


def class_source(name, member_type, members):
    """Returns a class with `members` data members of `member_type`: one site per member, and no free function."""
    lines = "".join(f"    {member_type} m_Member{index};\n" for index in range(members))
    return f"class {name}\n{{\n{lines}}};\n"


def write_tree(folder, threads, futures, waits, new_threads):
    """Writes a git tree with `threads` std_thread sites, `futures` future_promise sites, `waits` allowlisted
    condition_variable sites and `new_threads` std_thread sites in a file the baseline does not name; returns its root."""
    tree = os.path.join(folder, "tree")
    files = [(kThreadFile, "Spawner", "std::thread", threads),
             (kFutureFile, "Result", "std::future<int>", futures),
             (kWaitFile, "Waiter", "std::condition_variable", waits)]
    if new_threads:
        files.append((kNewThreadFile, "Launcher", "std::thread", new_threads))
    for path, name, member_type, members in files:
        os.makedirs(os.path.dirname(os.path.join(tree, path)), exist_ok=True)
        with open(os.path.join(tree, path), "w", encoding="utf-8", newline="\n") as file:
            file.write(class_source(name, member_type, members))
    subprocess.run(["git", "init", "-q", tree], check=True, capture_output=True)
    subprocess.run(["git", "-C", tree, "add", "Engine"], check=True, capture_output=True)
    return tree


def write_counts(folder, threads, futures, waits, unknown_pattern):
    """Writes baseline.json and allowlist.txt beside the tree with the given recorded counts; with `unknown_pattern`, the
    baseline also names a pattern that no rule has."""
    baseline = {"06_threading": {"std_thread": {kThreadFile: threads}, "future_promise": {kFutureFile: futures}}}
    if unknown_pattern:
        baseline["06_threading"]["no_such_pattern"] = {kThreadFile: 1}
    with open(os.path.join(folder, "baseline.json"), "w", encoding="utf-8", newline="\n") as file:
        json.dump(baseline, file)
    with open(os.path.join(folder, "allowlist.txt"), "w", encoding="utf-8", newline="\n") as file:
        file.write(f"{kWaitFile}:condition_variable:{waits}  # a scratch boundary\n")


def run_gate(folder, tree, *switches):
    """Runs the gate over the tree with the scratch files of the folder; returns (exit code, output lines)."""
    result = subprocess.run([sys.executable, "-I", "-X", "utf8", kGate, "--root", tree,
                             "--baseline", os.path.join(folder, "baseline.json"),
                             "--allowlist", os.path.join(folder, "allowlist.txt"), *switches],
                            capture_output=True, text=True, encoding="utf-8", stdin=subprocess.DEVNULL)
    return result.returncode, result.stdout.splitlines()


def gate(tree_counts, recorded_counts, *switches, new_threads=0, unknown_pattern=False):
    """Runs the gate on a tree with (threads, futures, waits) sites against the recorded (threads, futures, waits)."""
    with tempfile.TemporaryDirectory() as folder:
        tree = write_tree(folder, *tree_counts, new_threads)
        write_counts(folder, *recorded_counts, unknown_pattern)
        code, lines = run_gate(folder, tree, *switches)
        with open(os.path.join(folder, "baseline.json"), "r", encoding="utf-8") as file:
            baseline = json.load(file)
        with open(os.path.join(folder, "allowlist.txt"), "r", encoding="utf-8") as file:
            allowlist = file.read()
    return code, lines, baseline, allowlist


def lines_starting(lines, prefix):
    return [line for line in lines if line.startswith(prefix)]


class CleanupGateVerdictTests(unittest.TestCase):
    def test_a_lower_count_passes_with_a_note_that_names_the_file(self):
        code, lines, _, _ = gate((1, 1, 1), (2, 1, 1))
        self.assertEqual(code, 0, lines)
        self.assertEqual(len(lines_starting(lines, "NOTE 06_threading std_thread: 1 sites, baseline 2.")), 1, lines)
        self.assertIn(f"  {kThreadFile}: 1 in the file, baseline 2", lines)
        self.assertEqual(lines_starting(lines, "FAIL"), [])
        self.assertEqual(lines[-1], "cleanup gate: 1 patterns below their baseline, by 1 sites in total")

    def test_an_equal_count_passes_with_no_note(self):
        code, lines, _, _ = gate((1, 1, 1), (1, 1, 1))
        self.assertEqual(code, 0, lines)
        self.assertEqual(lines_starting(lines, "NOTE"), [])
        self.assertIn("cleanup gate: passed", lines)
        self.assertEqual(lines[-1], "cleanup gate: 0 patterns below their baseline, by 0 sites in total")

    def test_a_file_that_gains_sites_inside_a_lower_total_passes_and_the_note_names_it(self):
        code, lines, _, _ = gate((1, 1, 1), (3, 1, 1), new_threads=1)
        self.assertEqual(code, 0, lines)
        self.assertEqual(len(lines_starting(lines, "NOTE 06_threading std_thread: 2 sites, baseline 3.")), 1, lines)
        self.assertIn(f"  {kThreadFile}: 1 in the file, baseline 3", lines)
        self.assertIn(f"  {kNewThreadFile}: 1 in the file, baseline 0 (new sites)", lines)

    def test_sites_that_move_between_files_at_an_equal_total_pass_and_a_note_names_both_files(self):
        code, lines, _, _ = gate((1, 1, 1), (2, 1, 1), new_threads=1)
        self.assertEqual(code, 0, lines)
        self.assertEqual(len(lines_starting(lines, "NOTE 06_threading std_thread: 2 sites, baseline 2.")), 1, lines)
        self.assertIn(f"  {kThreadFile}: 1 in the file, baseline 2", lines)
        self.assertIn(f"  {kNewThreadFile}: 1 in the file, baseline 0 (new sites)", lines)
        self.assertEqual(lines[-1], "cleanup gate: 0 patterns below their baseline, by 0 sites in total")

    def test_a_baseline_pattern_that_no_rule_has_fails(self):
        code, lines, _, _ = gate((1, 1, 1), (1, 1, 1), unknown_pattern=True)
        self.assertEqual(code, 1, lines)
        self.assertEqual(len(lines_starting(lines, "FAIL 06_threading no_such_pattern: the baseline names a pattern no rule has")), 1, lines)

    def test_a_count_that_rose_fails_and_names_the_file(self):
        code, lines, _, _ = gate((1, 2, 1), (1, 1, 1))
        self.assertEqual(code, 1, lines)
        self.assertEqual(len(lines_starting(lines, "FAIL 06_threading future_promise: 2 sites, baseline 1.")), 1, lines)
        self.assertEqual(len(lines_starting(lines, f"  {kFutureFile}:")), 2, lines)

    def test_a_rise_in_one_pattern_fails_beside_a_fall_in_another_and_both_print(self):
        code, lines, _, _ = gate((1, 2, 1), (2, 1, 1))
        self.assertEqual(code, 1, lines)
        self.assertEqual(len(lines_starting(lines, "FAIL 06_threading future_promise:")), 1, lines)
        self.assertEqual(len(lines_starting(lines, "NOTE 06_threading std_thread:")), 1, lines)

    def test_a_file_below_its_allowlist_entry_passes_with_a_note(self):
        code, lines, _, _ = gate((1, 1, 1), (1, 1, 2))
        self.assertEqual(code, 0, lines)
        self.assertEqual(len(lines_starting(lines, f"NOTE allowlist {kWaitFile}:condition_variable: 1 sites, the entry allows 2.")), 1, lines)
        self.assertEqual(lines_starting(lines, "FAIL"), [])

    def test_a_file_above_its_allowlist_entry_fails_and_names_the_sites(self):
        code, lines, _, _ = gate((1, 1, 2), (1, 1, 1))
        self.assertEqual(code, 1, lines)
        self.assertEqual(len(lines_starting(lines, f"FAIL allowlist {kWaitFile}:condition_variable: 2 sites, the entry allows 1")), 1, lines)
        self.assertEqual(len(lines_starting(lines, f"  {kWaitFile}:")), 2, lines)

    def test_update_baseline_refuses_on_a_rise_and_writes_nothing(self):
        code, lines, baseline, allowlist = gate((1, 2, 1), (2, 1, 2), "--update-baseline")
        self.assertEqual(code, 1, lines)
        self.assertEqual(len(lines_starting(lines, "cleanup gate: nothing is raised;")), 1, lines)
        self.assertEqual(baseline["06_threading"]["std_thread"], {kThreadFile: 2})
        self.assertEqual(allowlist, f"{kWaitFile}:condition_variable:2  # a scratch boundary\n")

    def test_update_baseline_writes_the_lower_counts(self):
        code, lines, baseline, allowlist = gate((1, 1, 1), (2, 1, 2), "--update-baseline")
        self.assertEqual(code, 0, lines)
        self.assertEqual(len(lines_starting(lines, "cleanup gate: wrote ")), 1, lines)
        self.assertEqual(baseline["06_threading"]["std_thread"], {kThreadFile: 1})
        self.assertEqual(allowlist, f"{kWaitFile}:condition_variable:1  # a scratch boundary\n")


if __name__ == "__main__":
    unittest.main()
