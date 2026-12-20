"""List style review candidates on added lines. Run from the repository root."""
import argparse
import ast
import os
from pathlib import Path
import re
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from rule_comments import history_pattern

kSources = ["*.cpp", "*.h", "*.hpp", "*.inl", "*.py", "*.cs"]
kChecks = {
    "name": re.compile(r"\b(?:ln|rel|m|n|rx|idx|tmp|cnt|mgr|ptr|buf|str|val|res|ctx|obj|elem|i|j|k)\b\s*[=;,)]"),
    "array": re.compile(r"\bfloat\s+\w+\s*\[\s*(?:3|4|9|16)\s*\]|std::array<\s*float,\s*(?:3|4|9|16)\s*>"),
    "include": re.compile(r"^\s*#\s*include\b"),
    "thread": re.compile(r"\b(?:std::thread|std::async|std::jthread|CreateThread|_beginthread)\b"),
    "capture": re.compile(r"\[\s*&\s*\]"),
    "todo": re.compile(r"\b(?:TODO|FIXME)\b"),
}


def git(*args):
    return subprocess.check_output(["git", "-c", "core.quotePath=false", *args])


def added_lines(base, staged):
    options = ["--cached"] if staged else []
    patch = git("diff", "--no-color", "--no-ext-diff", "--no-textconv", "--no-renames",
                "--dst-prefix=b/", "-U0", "--inter-hunk-context=0", *options, base, "--", *kSources)
    number = None
    for raw in patch.split(b"\n"):
        line = raw.decode("utf-8", errors="replace")
        if line.startswith("diff --git "):
            number = None
        elif number is None and line.startswith("+++ "):
            path = line[4:].rstrip("\t")
            if path.startswith('"'):
                path = ast.literal_eval(path)
            path = path[2:]
        elif line.startswith("@@ "):
            number = int(line.split(" ")[2][1:].split(",")[0])
        elif number is not None and line.startswith("+"):
            yield path, number, line[1:]
            number += 1
        elif number is not None and line.startswith(" "):
            number += 1


def untracked_lines():
    for name in git("ls-files", "-z", "--others", "--exclude-standard", "--", *kSources).split(b"\0"):
        if not name:
            continue
        path = Path(os.fsdecode(name))
        if path.is_symlink() or not path.is_file():
            continue
        with path.open(encoding="utf-8", errors="replace") as source:
            for number, line in enumerate(source, 1):
                yield path.as_posix(), number, line.rstrip("\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", help="Target ref, for example origin/main")
    scope = parser.add_mutually_exclusive_group()
    scope.add_argument("--committed", action="store_true", help="Review HEAD only")
    scope.add_argument("--staged", action="store_true", help="Review the index")
    args = parser.parse_args()
    if git("rev-parse", "--show-prefix").strip():
        parser.error("Run from the repository root")
    base = git("merge-base", args.base, "HEAD").decode().strip()
    target = git("rev-parse", "HEAD").decode().strip() if args.committed else None
    print("Merge base", base, "through", target or ("index" if args.staged else "working tree"))
    history = history_pattern()
    count = 0
    revision = f"{base}..{target}" if target else base
    sources = [added_lines(revision, args.staged)]
    if not target and not args.staged:
        sources.append(untracked_lines())
    for source in sources:
        for path, number, line in source:
            checks = [name for name, pattern in kChecks.items() if pattern.search(line)]
            if line.lstrip().startswith(("//", "*", "#", "/*")) and history.search(line):
                checks.append("history")
            for check in checks:
                print(f"{path}:{number}: {check}  {line.strip()}")
                count += 1
    print(f"{count} candidates")


if __name__ == "__main__":
    main()
