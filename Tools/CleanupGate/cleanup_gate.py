"""The cleanup gate: the patterns the coding style replaces with an engine piece may not become more.

Scans the production sources (gate_common.scope_files: the files git tracks) with the rules of the eleven classes (rule_*.py). A
rule's REPORTED patterns are counted and printed, never compared; a rule's inventory_lines(sites), when it has one, prints the
counted sites grouped for a sweep to pick from. The sites of a boundary that must stay raw are counted apart, against
allowlist.txt: one `path:pattern:count  # boundary` per file and pattern. Every other site is counted against baseline.json (class,
pattern, file, count).

The gate fails when:
- a pattern has more sites than its baseline: each file above its own baseline is named with every site of the pattern in it and
  the engine piece to use;
- a file has more sites of an allowlisted pattern than its entry allows: the sites are named;
- the baseline names a pattern no rule has;
- an allowlist line is malformed, listed twice or names a pattern no rule has.

A pattern with fewer sites than its baseline, and a file with fewer sites of an allowlisted pattern than its entry, pass with a
NOTE line each; a change does not edit baseline.json or allowlist.txt to lower a count. The NOTE of a pattern whose total did not
rise names each file whose count differs from its own baseline, the files that gained sites included. The last line gives the number of patterns
below their baseline and the sum of their falls.

--update-baseline is run by a maintainer, on main, as a step of its own: it writes the current counts to baseline.json and lowers
or deletes the allowlist entries that fell; it refuses when any count rose, in the baseline or in the allowlist. A line whose count
did not change keeps its text.

Run: python -I Tools/CleanupGate/cleanup_gate.py [--root <source root>] [--baseline <file>] [--allowlist <file>] [--update-baseline]
"""
import argparse
import json
import os
import re
import sys
import time
from collections import defaultdict, namedtuple
from concurrent.futures import ProcessPoolExecutor

sys.dont_write_bytecode = True
kGateFolder = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, kGateFolder)

import gate_common  # noqa: E402
import rule_comments  # noqa: E402
import rule_containers  # noqa: E402
import rule_files_organization  # noqa: E402
import rule_load_steps  # noqa: E402
import rule_log_memory_time  # noqa: E402
import rule_math_helpers  # noqa: E402
import rule_math_types  # noqa: E402
import rule_rendering  # noqa: E402
import rule_shaders  # noqa: E402
import rule_strings  # noqa: E402
import rule_threads  # noqa: E402
import rule_ui_controls  # noqa: E402

kRuleModules = [rule_math_types, rule_strings, rule_containers, rule_files_organization, rule_ui_controls, rule_threads,
                rule_log_memory_time, rule_rendering, rule_math_helpers, rule_comments, rule_load_steps]
kTightenedOnMain = "A maintainer tightens the numbers on main in one step of its own; this change must not edit baseline.json or allowlist.txt."

# One allowlist line: the entry's file, pattern and allowed count with the boundary that keeps it raw, and the line's text. A
# comment or a blank line has file None.
AllowlistLine = namedtuple("AllowlistLine", "file pattern count boundary text")

# A baseline.json line that opens an object (`"key": {`), and a line that holds the count of one file (`"path": 3,`).
kJsonObjectLine = re.compile(r'^\s*"((?:[^"\\]|\\.)*)": \{\s*$')
kJsonCountLine = re.compile(r'^\s*"((?:[^"\\]|\\.)*)": (\d+)(,?)\s*$')


def pattern_classes():
    """Returns {pattern: class id}; a pattern name belongs to one class."""
    owners = {}
    for module in kRuleModules:
        for pattern in module.PATTERNS:
            if pattern in owners:
                raise SystemExit(f"cleanup gate: pattern {pattern} is defined by {owners[pattern]} and {module.CLASS_ID}")
            owners[pattern] = module.CLASS_ID
    return owners


def scan_class(root, files, index):
    """Returns the sites of one class over every file; runs in a worker process, one per class."""
    rule = kRuleModules[index].Rule(files)
    sites = []
    for path in files:
        sites.extend(rule.scan_file(gate_common.load_source(root, path)))
    sites.extend(rule.finish())
    return sites


def scan(root):
    files = gate_common.scope_files(root)
    classes = len(kRuleModules)
    with ProcessPoolExecutor(max_workers=classes) as pool:
        per_class = pool.map(scan_class, [root] * classes, [files] * classes, range(classes))
        sites = [site for class_sites in per_class for site in class_sites]
    return files, sites


def read_allowlist(path, owners):
    """Returns the allowlist's lines in order; fails on a malformed line, a duplicate or a pattern no rule has."""
    lines = []
    seen = set()
    with open(path, "r", encoding="utf-8") as file:
        for number, text in enumerate(file, 1):
            entry, _, boundary = text.partition("#")
            entry = entry.strip()
            if not entry:
                lines.append(AllowlistLine(None, None, 0, "", text.rstrip("\n")))
                continue
            parts = entry.rsplit(":", 2)
            if len(parts) != 3 or not parts[0] or not parts[2].isdigit() or not boundary.strip():
                raise SystemExit(f"cleanup gate: {path}:{number}: expected `path:pattern:count  # boundary`, found `{text.strip()}`")
            file_path, pattern, allowed = parts
            if pattern not in owners:
                raise SystemExit(f"cleanup gate: {path}:{number}: no rule has the pattern `{pattern}`")
            if (file_path, pattern) in seen:
                raise SystemExit(f"cleanup gate: {path}:{number}: `{file_path}:{pattern}` is listed twice")
            seen.add((file_path, pattern))
            lines.append(AllowlistLine(file_path, pattern, int(allowed), boundary.strip(), text.rstrip("\n")))
    return lines


def write_allowlist(path, lines, allowlisted):
    """Writes the allowlist with each entry's count lowered to its sites today; an entry with no site left is dropped.

    Every other line keeps its text, and a lowered entry keeps the column of its `#`."""
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        for line in lines:
            if line.file is None:
                file.write(line.text + "\n")
                continue
            sites = allowlisted.get((line.file, line.pattern))
            if not sites:
                continue
            old_entry = f"{line.file}:{line.pattern}:{line.count}"
            new_entry = f"{line.file}:{line.pattern}:{sites}"
            file.write(line.text.replace(old_entry, new_entry.ljust(len(old_entry)), 1) + "\n")


def json_count_keys(lines):
    """Returns, for each line of a baseline.json text, (keys, count, comma) for a count line and None for any other line.

    `keys` holds the key of each object that holds the line, then the line's own key."""
    found = []
    keys = []
    for text in lines:
        opened = kJsonObjectLine.match(text)
        counted = kJsonCountLine.match(text)
        found.append((tuple(keys) + (counted.group(1),), counted.group(2), counted.group(3)) if counted else None)
        if opened:
            keys.append(opened.group(1))
        elif text.strip().startswith("}") and keys:
            keys.pop()
    return found


def write_baseline(path, counts):
    """Writes the counts to baseline.json in key order; a count line whose count and comma did not change keeps its text."""
    with open(path, "r", encoding="utf-8") as file:
        old_lines = file.read().split("\n")
    old_text = {entry[0]: (entry[1:], text) for text, entry in zip(old_lines, json_count_keys(old_lines)) if entry}
    new_lines = json.dumps(counts, indent=1, sort_keys=True).split("\n")
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        for text, entry in zip(new_lines, json_count_keys(new_lines)):
            old = old_text.get(entry[0]) if entry else None
            file.write((old[1] if old and old[0] == entry[1:] else text) + "\n")


def count(sites, owners):
    """Returns {class: {pattern: {file: count}}} with every pattern of every class present."""
    counts = {}
    for pattern, class_id in owners.items():
        counts.setdefault(class_id, {})[pattern] = {}
    for site in sites:
        per_file = counts[owners[site.pattern]][site.pattern]
        per_file[site.file] = per_file.get(site.file, 0) + 1
    return counts


def total(per_file):
    return sum(per_file.values())


def find_rises(counts, baseline, sites_by_key):
    """Returns the failure lines for every pattern whose count rose, naming the files above their own baseline."""
    lines = []
    for class_id, patterns in counts.items():
        for pattern, per_file in patterns.items():
            base = baseline.get(class_id, {}).get(pattern, {})
            if total(per_file) <= total(base):
                continue
            lines.append(f"FAIL {class_id} {pattern}: {total(per_file)} sites, baseline {total(base)}. The sites in the files above their baseline:")
            for path in sorted(per_file):
                if per_file[path] <= base.get(path, 0):
                    continue
                for site in sites_by_key[(path, pattern)]:
                    lines.append(f"  {path}:{site.line} ({per_file[path]} in the file, baseline {base.get(path, 0)}): use {site.piece}")
    return lines


def find_falls(counts, baseline):
    """Returns (lines, patterns, sites): the note lines for every pattern whose total did not rise and whose files differ from
    their own baseline, naming each such file, then the number of patterns below their baseline and the sum of their falls."""
    lines = []
    patterns_below = 0
    sites_below = 0
    for class_id, patterns in counts.items():
        for pattern, per_file in patterns.items():
            base = baseline.get(class_id, {}).get(pattern, {})
            changed = sorted(path for path in set(base) | set(per_file) if per_file.get(path, 0) != base.get(path, 0))
            if total(per_file) > total(base) or not changed:
                continue
            if total(per_file) < total(base):
                patterns_below += 1
                sites_below += total(base) - total(per_file)
            lines.append(f"NOTE {class_id} {pattern}: {total(per_file)} sites, baseline {total(base)}. {kTightenedOnMain} The files whose count changed:")
            for path in changed:
                gained = " (new sites)" if per_file.get(path, 0) > base.get(path, 0) else ""
                lines.append(f"  {path}: {per_file.get(path, 0)} in the file, baseline {base.get(path, 0)}{gained}")
    return lines, patterns_below, sites_below


def find_unknown_patterns(counts, baseline):
    """Returns the failure lines for every pattern of the baseline that no rule has."""
    lines = []
    for class_id, patterns in baseline.items():
        for pattern in patterns:
            if pattern not in counts.get(class_id, {}):
                lines.append(f"FAIL {class_id} {pattern}: the baseline names a pattern no rule has: rename it to the rule's pattern or delete it")
    return lines


def find_missing_files(baseline, root):
    """Returns the failure lines for every file the baseline names that does not exist under the root."""
    lines = []
    for class_id, patterns in baseline.items():
        for pattern, per_file in patterns.items():
            for path in sorted(per_file):
                if not os.path.isfile(os.path.join(root, path)):
                    lines.append(f"FAIL {class_id} {pattern}: the baseline names {path} ({per_file[path]} sites), which does not exist: delete the line, or move it to the file's new path")
    return lines


def compare_allowlist(lines, allowlisted, sites_by_key):
    """Returns (rises, falls): the failure lines for the entries whose file has more sites than allowed, and the note lines for
    those with fewer."""
    rises, falls = [], []
    for line in lines:
        if line.file is None:
            continue
        sites = allowlisted.get((line.file, line.pattern), 0)
        if sites > line.count:
            rises.append(f"FAIL allowlist {line.file}:{line.pattern}: {sites} sites, the entry allows {line.count} ({line.boundary}). The sites:")
            for site in sites_by_key[(line.file, line.pattern)]:
                rises.append(f"  {line.file}:{site.line}: use {site.piece}, or raise the entry if this site is the same boundary")
        elif sites < line.count:
            falls.append(f"NOTE allowlist {line.file}:{line.pattern}: {sites} sites, the entry allows {line.count}. {kTightenedOnMain}")
    return rises, falls


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=os.path.dirname(os.path.dirname(kGateFolder)), help="the source root (default: the tree holding this script)")
    parser.add_argument("--baseline", default=os.path.join(kGateFolder, "baseline.json"))
    parser.add_argument("--allowlist", default=os.path.join(kGateFolder, "allowlist.txt"))
    parser.add_argument("--update-baseline", action="store_true", help="a maintainer's step on main: write the current counts; refused when a count rose")
    parser.add_argument("--shaders", action="store_true", help="scan tracked shaders under Engine/Modules/Rendering/Shaders/ against shader_baseline.json")
    parser.add_argument("--shader-baseline", default=os.path.join(kGateFolder, "shader_baseline.json"))
    parser.add_argument("--update-shader-baseline", action="store_true", help="write current shader hygiene counts to shader_baseline.json")
    arguments = parser.parse_args()

    if arguments.shaders or arguments.update_shader_baseline:
        start = time.monotonic()
        owners = {pattern: rule_shaders.CLASS_ID for pattern in rule_shaders.PATTERNS}
        files = rule_shaders.shader_scope_files(arguments.root)
        rule = rule_shaders.Rule(files)
        sites = []
        for path in files:
            sites.extend(rule.scan_file(rule_shaders.load_shader_source(arguments.root, path)))
        sites.extend(rule.finish())
        sites_by_key = defaultdict(list)
        for site in sites:
            sites_by_key[(site.file, site.pattern)].append(site)
        counts = count(sites, owners)
        print(f"cleanup gate (shaders): {len(files)} files under {arguments.root}; {time.monotonic() - start:.1f} s")
        for pattern, per_file in counts[rule_shaders.CLASS_ID].items():
            print(f"{rule_shaders.CLASS_ID} {pattern}: {total(per_file)} sites")
        if arguments.update_shader_baseline:
            if os.path.isfile(arguments.shader_baseline):
                with open(arguments.shader_baseline, "r", encoding="utf-8") as file:
                    existing = json.load(file)
                rises = find_rises(counts, existing, sites_by_key)
                if rises:
                    print("\n".join(rises))
                    return 1
                write_baseline(arguments.shader_baseline, counts)
            else:
                with open(arguments.shader_baseline, "w", encoding="utf-8", newline="\n") as file:
                    file.write(json.dumps(counts, indent=1, sort_keys=True) + "\n")
            print(f"cleanup gate (shaders): wrote {arguments.shader_baseline}")
            return 0
        with open(arguments.shader_baseline, "r", encoding="utf-8") as file:
            baseline = json.load(file)
        rises = find_rises(counts, baseline, sites_by_key)
        falls, patterns_below, sites_below = find_falls(counts, baseline)
        failures = rises + find_unknown_patterns(counts, baseline)
        if falls:
            print("\n".join(falls))
        if failures:
            print("\n".join(failures))
            return 1
        print(f"cleanup gate (shaders): passed ({patterns_below} patterns below baseline by {sites_below} sites)")
        return 0

    start = time.monotonic()
    owners = pattern_classes()
    allowlist_lines = read_allowlist(arguments.allowlist, owners)
    allowlist_keys = {(line.file, line.pattern) for line in allowlist_lines if line.file is not None}
    files, sites = scan(arguments.root)
    reported_patterns = {pattern for module in kRuleModules for pattern in getattr(module, "REPORTED", [])}
    reported = defaultdict(int)
    for site in sites:
        if site.pattern in reported_patterns:
            reported[site.pattern] += 1
    sites = [site for site in sites if site.pattern not in reported_patterns]
    sites_by_key = defaultdict(list)
    for site in sites:
        sites_by_key[(site.file, site.pattern)].append(site)
    allowlisted = {key: len(sites_by_key[key]) for key in allowlist_keys}
    counted = [site for site in sites if (site.file, site.pattern) not in allowlist_keys]
    counts = count(counted, owners)
    with open(arguments.baseline, "r", encoding="utf-8") as file:
        baseline = json.load(file)

    print(f"cleanup gate: {len(files)} files under {arguments.root}; {sum(allowlisted.values())} allowlisted sites in {len(allowlist_keys)} entries; {time.monotonic() - start:.1f} s")
    for class_id, patterns in counts.items():
        current = sum(total(per_file) for per_file in patterns.values())
        base = sum(total(per_file) for per_file in baseline.get(class_id, {}).values())
        print(f"{class_id}: {current} sites, baseline {base}")
    for pattern in sorted(reported_patterns):
        print(f"reported, not gated: {pattern} {reported[pattern]}")
    for module in kRuleModules:
        if hasattr(module, "inventory_lines"):
            for line in module.inventory_lines(counted):
                print(f"inventory: {line}")

    rises = find_rises(counts, baseline, sites_by_key)
    allowlist_rises, allowlist_falls = compare_allowlist(allowlist_lines, allowlisted, sites_by_key)
    if arguments.update_baseline:
        if rises or allowlist_rises:
            print("\n".join(rises + allowlist_rises))
            print("cleanup gate: nothing is raised; move the new sites to the engine piece, or allowlist a boundary that must stay raw")
            return 1
        write_baseline(arguments.baseline, counts)
        write_allowlist(arguments.allowlist, allowlist_lines, allowlisted)
        print(f"cleanup gate: wrote {arguments.baseline} and {arguments.allowlist}")
        return 0

    falls, patterns_below, sites_below = find_falls(counts, baseline)
    notes = falls + allowlist_falls
    failures = rises + allowlist_rises + find_unknown_patterns(counts, baseline)
    if notes:
        print("\n".join(notes))
    if failures:
        print("\n".join(failures))
    else:
        print("cleanup gate: passed")
    print(f"cleanup gate: {patterns_below} patterns below their baseline, by {sites_below} sites in total")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
