"""Stage the route game in a copy of the built macOS Player."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess


def stage(source, fixture, output, config):
    app = output / "Player.app"
    output.mkdir(parents=True, exist_ok=True)
    subprocess.run(["ditto", source, app], check=True)
    content = app / "Contents/Resources"
    (content / "Assets/Scenes").mkdir(exist_ok=True)
    shutil.copy2(fixture / "Assets/Materials/RouteMarker.material", content / "Assets/Materials")
    shutil.copytree(fixture / "Assets/Prefabs", content / "Assets/Prefabs", dirs_exist_ok=True)
    shutil.copy2(fixture / "game.config", content)
    shutil.copy2(fixture / "Assets/Scenes/Route.scene", content / "Assets/Scenes")
    shutil.copy2(fixture / "bin" / config / "net10.0/GameEngine.Scripts.dll", content / "Managed")
    records = [json.loads(line) for line in (fixture / "AssetDatabase.assetdb").read_text().splitlines()]
    records[0]["format"] = "assetmanifest"
    records.append({"guid": "8cd54fdf-7661-4f66-9527-f756a255c23b",
                    "path": "RenderPipelines/ForwardPlus.rendergraph", "type": "RenderPipeline"})
    (content / "Assets/.assetmanifest").write_text("".join(json.dumps(r)+"\n" for r in records))
    subprocess.run(["codesign", "--force", "--sign", "-", app], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("configuration")
    args = parser.parse_args()
    stage(args.player, args.fixture, args.output, args.configuration)
