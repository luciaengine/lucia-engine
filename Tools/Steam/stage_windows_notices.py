"""Bundle the text notices referenced by the Windows depot's Markdown index."""

import argparse
from pathlib import Path
import re
import shutil
from urllib.parse import quote, unquote


def stage(source: Path, depot: Path) -> None:
    source = source.resolve()
    depot = depot.resolve()
    depot.mkdir(parents=True, exist_ok=True)
    index = (source / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")

    def local_link(match: re.Match) -> str:
        title, link = match.groups()
        path = Path(unquote(link))
        if path.is_absolute() or ".." in path.parts or not (source / path).resolve().is_relative_to(source):
            raise ValueError(f"Notice link outside the source tree: {link}")
        # Keep model and build script references as source paths in the notice index.
        if path.suffix in (".rdnn", ".cmake"):
            return f"{title} (source file `{link}`)"
        if path.suffix not in (".txt", ".md") and path.name not in ("LICENSE", "LICENSE-MIT", "NOTICE", "REVISION"):
            raise ValueError(f"Review the new notice format before packaging: {link}")
        relative = path if path.parts[0] == "Licenses" else Path("Licenses") / path
        destination = depot / relative
        if not destination.resolve().is_relative_to(depot):
            raise ValueError(f"Notice destination outside the depot: {relative}")
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source / path, destination)
        return f"[{title}]({quote(relative.as_posix(), safe='/')})"

    rendered = re.sub(r"\[([^\]\n]+)\]\(([^):\n]+)\)", local_link, index)
    (depot / "THIRD_PARTY_NOTICES.md").write_text(rendered, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("depot", type=Path)
    stage(Path(__file__).resolve().parents[2], parser.parse_args().depot)
