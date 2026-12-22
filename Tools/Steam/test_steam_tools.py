#!/usr/bin/env python3
"""Unit tests for Tools/Steam/prepare_dotnet_runtime.py and stage_steam_depots.py."""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import prepare_dotnet_runtime
import stage_steam_depots


def _touch(path: Path, content: str = "x") -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")


def _make_fake_dotnet(root: Path, platform_key: str) -> None:
    hostfxr, coreclr = prepare_dotnet_runtime.PLATFORM_BINARIES[platform_key]
    _touch(root / "host" / "fxr" / "10.0.15" / hostfxr, "fxr")
    _touch(root / "shared" / "Microsoft.NETCore.App" / "10.0.15" / coreclr, "clr")
    _touch(root / "sdk" / "10.0.100" / "Roslyn" / "csc.dll", "should-not-copy")
    _touch(root / "LICENSE.txt", "MIT")


def _make_fake_package(root: Path, platform_key: str, with_dotnet: bool = True) -> None:
    _touch(root / "LICENSE", "MIT")
    _touch(root / "THIRD_PARTY_NOTICES.md", "Notices")
    if platform_key == "windows-x64":
        _touch(root / "Apps" / "Editor" / "Editor.exe", "MZ")
        _touch(root / "Apps" / "Editor" / "Editor.pdb", "PDB")
        _touch(root / "Apps" / "Editor" / "Assets" / "Shaders" / "stub.spv", "spv")
        _touch(root / "Apps" / "Player" / "Player.exe", "MZ")
        _touch(root / "Apps" / "Player" / "Assets" / "Shaders" / "stub.spv", "spv")
        _touch(root / "Apps" / "Editor" / "default.profraw", "prof")
        if with_dotnet:
            _make_fake_dotnet(root / "Apps" / "Editor" / "Dotnet", "win-x64")
    elif platform_key.startswith("macos-"):
        _touch(root / "Editor.app" / "Contents" / "MacOS" / "Editor", "macho")
        _touch(root / "Editor.app" / "Contents" / "Info.plist", "<plist><dict><key>CFBundleName</key><string>Lucia</string></dict></plist>")
        _touch(root / "Editor.app" / "Contents" / "Resources" / "Assets" / "Shaders" / "stub.metallib", "mtl")
        _touch(root / "Player.app" / "Contents" / "MacOS" / "Player", "macho")
        _touch(root / "Player.app" / "Contents" / "Resources" / "Assets" / "Shaders" / "stub.metallib", "mtl")
        _touch(root / ".DS_Store", "ds")
        if with_dotnet:
            _make_fake_dotnet(root / "Editor.app" / "Contents" / "Resources" / "Dotnet", "osx-arm64")
    elif platform_key == "linux-x64":
        _touch(root / "Apps" / "Editor" / "Editor", "#!/bin/sh\n")
        _touch(root / "Apps" / "Editor" / "Editor.bin", "elf")
        _touch(root / "Apps" / "Editor" / "Assets" / "Shaders" / "stub.spv", "spv")
        _touch(root / "Apps" / "Player" / "Player", "elf")
        _touch(root / "Apps" / "Player" / "Assets" / "Shaders" / "stub.spv", "spv")
        if with_dotnet:
            _make_fake_dotnet(root / "Apps" / "Editor" / "Dotnet", "linux-x64")


class SteamToolsTests(unittest.TestCase):
    def test_prepare_dotnet_runtime_copies_minimal_tree_and_excludes_sdk(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / "dotnet-sdk"
            out = tmp_path / "private-dotnet"
            _make_fake_dotnet(src, "win-x64")

            info = prepare_dotnet_runtime.prepare_dotnet_runtime(src, out, "win-x64")
            self.assertEqual(info["runtime_version"], "10.0.15")
            self.assertTrue((out / "host" / "fxr" / "10.0.15" / "hostfxr.dll").is_file())
            self.assertTrue((out / "shared" / "Microsoft.NETCore.App" / "10.0.15" / "coreclr.dll").is_file())
            self.assertTrue((out / "LICENSE.txt").is_file())
            self.assertFalse((out / "sdk").exists())

    def test_prepare_dotnet_runtime_rejects_wrong_platform_binary(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / "dotnet-sdk"
            _make_fake_dotnet(src, "linux-x64")
            with self.assertRaises(FileNotFoundError):
                prepare_dotnet_runtime.prepare_dotnet_runtime(src, tmp_path / "out", "win-x64")

    def test_stage_all_four_platforms_generates_vdfs_and_strips_noise(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            inputs = {}
            for key in ("windows-x64", "macos-arm64", "macos-x64", "linux-x64"):
                pkg = tmp_path / f"pkg-{key}"
                _make_fake_package(pkg, key, with_dotnet=True)
                inputs[key] = pkg

            out = tmp_path / "steampipe"
            manifest = stage_steam_depots.stage_depots(
                output_dir=out,
                inputs=inputs,
                depot_ids={"windows-x64": 1001, "macos-arm64": 1002, "macos-x64": 1003, "linux-x64": 1004},
                app_id=123456,
                desc="Test Steam build",
                set_live="staging",
                require_bundled_dotnet=True,
                keep_pdb=False,
            )

            self.assertEqual(manifest["app_id"], 123456)
            self.assertEqual(set(manifest["depots"].keys()), {"windows-x64", "macos-arm64", "macos-x64", "linux-x64"})
            self.assertFalse((out / "content" / "windows-x64" / "Apps" / "Editor" / "Editor.pdb").exists())
            self.assertFalse((out / "content" / "windows-x64" / "Apps" / "Editor" / "default.profraw").exists())
            self.assertFalse((out / "content" / "macos-arm64" / ".DS_Store").exists())

            app_vdf = (out / "scripts" / "app_build.vdf").read_text(encoding="utf-8")
            self.assertIn('"appid" "123456"', app_vdf)
            self.assertIn('"setlive" "staging"', app_vdf)
            self.assertIn('"1001" "depot_windows-x64.vdf"', app_vdf)
            self.assertIn('"1004" "depot_linux-x64.vdf"', app_vdf)

            linux_vdf = (out / "scripts" / "depot_linux-x64.vdf").read_text(encoding="utf-8")
            self.assertIn('"Attributes" "executable"', linux_vdf)

            for mac_key in ("macos-arm64", "macos-x64"):
                mac_vdf = (out / "scripts" / f"depot_{mac_key}.vdf").read_text(encoding="utf-8")
                self.assertIn('"LocalPath" "Editor.app/Contents/MacOS/Editor"', mac_vdf)
                self.assertIn('"LocalPath" "Player.app/Contents/MacOS/Player"', mac_vdf)
                self.assertIn('"Attributes" "executable"', mac_vdf)

            loaded_manifest = json.loads((out / "steam-manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(loaded_manifest["depots"]["macos-arm64"]["depot_id"], 1002)

    def test_stage_rejects_sparkle_and_missing_dotnet(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            mac_pkg = tmp_path / "mac"
            _make_fake_package(mac_pkg, "macos-arm64", with_dotnet=True)
            # Nested workspace hosts carry upstream Sparkle frameworks but suppress their own updates.
            _touch(
                mac_pkg / "Editor.app" / "Contents" / "MacOS" / "Packages" / "compositor" / "Host" / "Compositor.app" / "Contents" / "Frameworks" / "Sparkle.framework" / "Sparkle",
                "nested",
            )
            nested_out = stage_steam_depots.stage_depots(
                output_dir=tmp_path / "out-nested-ok",
                inputs={"macos-arm64": mac_pkg},
                depot_ids={"macos-arm64": 2},
                app_id=0,
                desc="Nested workspace test",
                set_live="",
                require_bundled_dotnet=True,
                keep_pdb=False,
            )
            self.assertIn("macos-arm64", nested_out["depots"])

            _touch(mac_pkg / "Editor.app" / "Contents" / "Frameworks" / "Sparkle.framework" / "Sparkle", "sp")

            with self.assertRaisesRegex(RuntimeError, "external updater"):
                stage_steam_depots.stage_depots(
                    output_dir=tmp_path / "out-sparkle",
                    inputs={"macos-arm64": mac_pkg},
                    depot_ids={"macos-arm64": 2},
                    app_id=0,
                    desc="Sparkle test",
                    set_live="",
                    require_bundled_dotnet=True,
                    keep_pdb=False,
                )

            mac_plist_pkg = tmp_path / "mac-plist"
            _make_fake_package(mac_plist_pkg, "macos-arm64", with_dotnet=True)
            _touch(
                mac_plist_pkg / "Editor.app" / "Contents" / "Info.plist",
                "<plist><dict><key>SUFeedURL</key><string>https://example.com/appcast.xml</string></dict></plist>",
            )
            with self.assertRaisesRegex(RuntimeError, "Sparkle keys"):
                stage_steam_depots.stage_depots(
                    output_dir=tmp_path / "out-plist",
                    inputs={"macos-arm64": mac_plist_pkg},
                    depot_ids={"macos-arm64": 2},
                    app_id=0,
                    desc="Plist Sparkle test",
                    set_live="",
                    require_bundled_dotnet=True,
                    keep_pdb=False,
                )

            win_pkg = tmp_path / "win"
            _make_fake_package(win_pkg, "windows-x64", with_dotnet=False)
            with self.assertRaises(FileNotFoundError):
                stage_steam_depots.stage_depots(
                    output_dir=tmp_path / "out-nodotnet",
                    inputs={"windows-x64": win_pkg},
                    depot_ids={"windows-x64": 1},
                    app_id=0,
                    desc="Missing dotnet test",
                    set_live="",
                    require_bundled_dotnet=True,
                    keep_pdb=False,
                )


if __name__ == "__main__":
    unittest.main()
