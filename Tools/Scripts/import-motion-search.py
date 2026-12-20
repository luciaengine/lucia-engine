"""Reproduce the MIT motion search subset from a local upstream checkout, without running upstream code."""
import argparse
import pathlib
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
DEST = ROOT / "ThirdParty" / "MotionMatching"
SOURCE = "https://github.com/GuilhermeGSousa/godot-motion-matching"


def section(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))].strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=pathlib.Path)
    parser.add_argument("--revision", default=(DEST / "REVISION").read_text().strip())
    parser.add_argument("--check", action="store_true", help="Compare without writing")
    args = parser.parse_args()

    def git(*args_list):
        return subprocess.check_output(["git", "-C", str(args.checkout), *args_list]).decode()

    rev = git("rev-parse", "--verify", "--end-of-options", args.revision + "^{commit}").strip()
    if git("show", rev + ":LICENSE.md").strip() != (DEST / "LICENSE.md").read_text().strip():
        raise SystemExit("Upstream license changed. Review before importing.")
    header, cpp = [git("show", rev + ":src/algo/kd_tree." + ext) for ext in ("h", "cpp")]
    # Exclude packed-array serialization and the unimplemented k-nearest search.
    header = (section(header, "class KDTree", "KDTree(int point_count)") + "\n    " +
              section(header, "~KDTree()", "std::vector<int> search_knn") + "\n\n" +
              section(header, "private:", "void _get_node_indices_recursive") + "\n    " +
              header[header.index("const int _point_dim ="):].strip())
    cpp = (section(cpp, "KDTree::KDTree(", "KDTree::KDTree(int") + "\n\n" +
           section(cpp, "KDTree::~KDTree", "std::vector<int> KDTree::search_knn") + "\n\n" +
           section(cpp, "void KDTree::_build_tree(", "void KDTree::_get_node_indices_recursive"))
    # Remove an unused expression that fails warnings-as-errors.
    cpp = cpp.replace("    data[indices[mid_index] * _point_dim + axis];\n", "")
    cpp = cpp.replace("void KDTree::_build_tree(const float* data, int point_dimension,",
                      "void KDTree::_build_tree(const float* data, int,")
    files = {"REVISION": rev + "\n"}
    for name, prefix, code in [
        ("kd_tree.h", "#pragma once\n#include <memory>\n#include <vector>", header),
        ("kd_tree.cpp", '#include "kd_tree.h"\n#include <algorithm>\n#include <limits>\n#include <numeric>', cpp),
    ]:
        files[name] = (f"// Adapted from {SOURCE} (MIT, Copyright 2024 Guilherme Sousa). See REVISION and LICENSE.md.\n"
                       f"{prefix}\n\nnamespace GameEngine::Animation::MotionSearch\n{{\n{code}\n}}\n")
    for name, text in files.items():
        path = DEST / name
        if args.check:
            if path.read_text() != text:
                raise SystemExit(f"Upstream differs in {path}")
        else:
            path.write_text(text)


if __name__ == "__main__":
    main()
