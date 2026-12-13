#!/usr/bin/env python3
"""Checks that an OpenEngine import kept the Lucia changes (docs/development/openengine-imports.mdx).

    python3 Tools/Scripts/check-openengine-import.py watch [ref]
    python3 Tools/Scripts/check-openengine-import.py losses <lucia-before> <merged> [base]

`watch` reads Tools/Scripts/openengine-import-watch-list.txt and reports each entry whose text is not in
its file at `ref` (default HEAD). `losses` reads each Lucia commit in base..lucia-before and reports the
commits whose added lines were in `lucia-before` and are not in `merged`. The default base is the merge
base of `lucia-before` and the second parent of `merged`. Each mode exits with 1 when it reports something.
"""

import argparse
import collections
import subprocess
import sys
from pathlib import Path

WATCH_LIST = Path(__file__).with_name("openengine-import-watch-list.txt")
# A shorter line is too common to identify a change (a brace, a return, an include).
MIN_LINE_CHARS = 28
# A file counts as lost when it lost this many of the commit's lines and this share of them.
MIN_LOST_LINES = 4
MIN_LOST_SHARE = 0.4
COMMENT_PREFIXES = ("//", "#", "*", "/*")
SKIPPED_PREFIXES = (".claude/", "docs/")
SKIPPED_SUFFIXES = (".md", ".mdx", ".json", ".lock", ".png", ".svg")


def git(*arguments):
    result = subprocess.run(["git", *arguments], capture_output=True, check=False)
    return result.returncode, result.stdout.decode("utf-8", "replace")


def file_text(ref, path):
    code, text = git("show", f"{ref}:{path}")
    return None if code else text


def check_watch_list(ref):
    missing = 0
    for number, raw in enumerate(WATCH_LIST.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        fields = [field.strip() for field in line.split("|")]
        if len(fields) != 3:
            sys.exit(f"{WATCH_LIST.name}:{number}: expected 'path | text | what it keeps'")
        path, needle, purpose = fields
        text = file_text(ref, path)
        if text is None:
            print(f"MISSING FILE  {path}\n              keeps: {purpose}")
            missing += 1
        elif needle not in text:
            print(f"MISSING TEXT  {path}: {needle}\n              keeps: {purpose}")
            missing += 1
    print(f"{missing} watch list entries are not in {ref}." if missing else f"Each watch list entry is in {ref}.")
    return 1 if missing else 0


def added_lines_by_file(commit):
    _, diff = git("show", "--format=", "--unified=0", "--no-renames", commit)
    added = collections.defaultdict(list)
    path = None
    for line in diff.splitlines():
        if line.startswith("+++ "):
            path = line[6:] if line.startswith("+++ b/") else None
        elif path and line.startswith("+"):
            text = line[1:].strip()
            if len(text) >= MIN_LINE_CHARS and not text.startswith(COMMENT_PREFIXES):
                added[path].append(text)
    return added


def report_losses(before, merged, base):
    if base is None:
        code, base = git("merge-base", before, f"{merged}^2")
        if code:
            sys.exit(f"'{merged}' has no second parent: pass the OpenEngine base as the third argument.")
        base = base.strip()
    line_sets = {}

    def lines_at(ref, path):
        key = (ref, path)
        if key not in line_sets:
            text = file_text(ref, path)
            line_sets[key] = None if text is None else {line.strip() for line in text.splitlines()}
        return line_sets[key]

    _, listing = git("rev-list", "--no-merges", "--reverse", f"{base}..{before}")
    commits = listing.split()
    reported = 0
    for commit in commits:
        lost_files = []
        for path, added in added_lines_by_file(commit).items():
            if path.startswith(SKIPPED_PREFIXES) or path.endswith(SKIPPED_SUFFIXES):
                continue
            before_lines = lines_at(before, path)
            if before_lines is None:
                continue
            live = [line for line in added if line in before_lines]
            merged_lines = lines_at(merged, path)
            lost = [line for line in live if merged_lines is None or line not in merged_lines]
            if len(lost) >= MIN_LOST_LINES and len(lost) >= MIN_LOST_SHARE * len(live):
                lost_files.append((path, len(lost), len(live), merged_lines is None, lost[0]))
        if not lost_files:
            continue
        reported += 1
        _, subject = git("log", "-1", "--format=%h %s", commit)
        print(subject.strip())
        for path, lost_count, live_count, gone, sample in lost_files:
            state = "file gone" if gone else f"{lost_count} of {live_count} lines gone"
            print(f"    {path}: {state}\n        e.g. {sample[:110]}")
    print(f"{reported} of {len(commits)} Lucia commits lost lines between {before} and {merged}. "
          "Read both versions of each: a line can move, or the import can replace it on purpose.")
    return 1 if reported else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    modes = parser.add_subparsers(dest="mode", required=True)
    watch = modes.add_parser("watch")
    watch.add_argument("ref", nargs="?", default="HEAD")
    losses = modes.add_parser("losses")
    losses.add_argument("before")
    losses.add_argument("merged")
    losses.add_argument("base", nargs="?")
    arguments = parser.parse_args()
    if arguments.mode == "watch":
        sys.exit(check_watch_list(arguments.ref))
    sys.exit(report_losses(arguments.before, arguments.merged, arguments.base))


if __name__ == "__main__":
    main()
