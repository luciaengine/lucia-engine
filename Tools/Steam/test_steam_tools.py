#!/usr/bin/env python3
"""Unit tests for Steam packaging and the exported game smoke check."""

from __future__ import annotations

import base64
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))

import prepare_dotnet_runtime
import smoke_packaged_editor
import stage_steam_depots
import stage_windows_notices


def _touch(path: Path, content: str = "x") -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")


def _write_x64(path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"MZ".ljust(60, b"\0") + b"\x40\0\0\0PE\0\0\x64\x86")


def _make_fake_dotnet(root: Path, platform_key: str) -> None:
    hostfxr, coreclr = prepare_dotnet_runtime.PLATFORM_BINARIES[platform_key]
    _touch(root / "host" / "fxr" / "11.0.1" / hostfxr, "fxr")
    _touch(root / "shared" / "Microsoft.NETCore.App" / "11.0.1" / coreclr, "clr")
    _touch(root / "LICENSE.txt", "MIT")


def _make_fake_package(root: Path, platform_key: str, with_dotnet: bool = True) -> None:
    _touch(root / "LICENSE", "MIT")
    _touch(root / "THIRD_PARTY_NOTICES.md", "Notices")
    if platform_key == "windows-x64":
        _touch(root / "Apps" / "Editor" / "Editor.pdb", "PDB")
        _touch(root / "Apps" / "Editor" / "Assets" / "Shaders" / "stub.spv", "spv")
        _touch(root / "Apps" / "Player" / "Assets" / "Shaders" / "stub.spv", "spv")
        _touch(root / "Apps" / "Editor" / "default.profraw", "prof")
        for app in ("Editor", "Player"):
            exe = root / "Apps" / app / (app + ".exe")
            _write_x64(exe.parent / "Engine.dll")
            _write_x64(exe.parent / "GameEngine.Native.dll")
            _write_x64(exe)
        _touch(root / "Apps/Editor/SDK/nativescripting/manifest.txt",
               "config=Release\ncmake=D:/build/cmake.exe\ndotnet=D:/build/dotnet.exe\n")
        _touch(root / "Apps/Editor/SDK/templates/Player/GeneratedCMakeLists.txt.in")
        _write_x64(root / "Tools/MaterialVariantCook.exe")
        _write_x64(root / "Tools/Engine.dll")
        _write_x64(root / "Apps/Editor/EditorSDK.dll")
        _write_x64(root / "Apps/Editor/nethost.dll")
        _touch(root / "Apps/Editor/SDK/templates/Player/DesktopSources.txt", "# Player\nmain.cpp\n")
        _touch(root / "Apps/Editor/SDK/templates/Player/main.cpp")
        _touch(root / "Apps/Editor/SDK/lib/Release/Engine.lib")
        _touch(root / "Apps/Editor/SDK/cmake/GameEngineConfig.cmake")
        _touch(root / "Apps/Editor/ProjectTemplates/Blank/Assets/Scenes/Main.scene")
        if with_dotnet:
            _make_fake_dotnet(root / "Apps" / "Editor" / "Dotnet", "win-x64")
            for library in (root / "Apps/Editor/Dotnet").rglob("*.dll"):
                _write_x64(library)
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
    def test_windows_package_retains_asset_metadata_without_private_dotfiles(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "raw"
            _make_fake_package(source, "windows-x64")
            package = Path("Packages/Example")
            for app in ("Editor", "Player"):
                directory = source / "Apps" / app / package
                _touch(directory / ".assetignore", "Core/")
                _touch(directory / "Assets/.assetmanifest", "data")
                _touch(directory / ".env")
                _touch(directory / ".local/notes.txt")
                _touch(directory.parent / "EnginePackageAuthoringRoot.txt", "D:/build/Packages")
            stage_steam_depots.stage_depots(
                output_dir=root / "stage", inputs={"windows-x64": source}, depot_ids={}, app_id=0,
                desc="Windows", set_live="", require_bundled_dotnet=True, keep_pdb=False)
            for app in ("Editor", "Player"):
                staged = root / "stage/content/windows-x64/Apps" / app / package
                self.assertEqual((staged / ".assetignore").read_text(), "Core/")
                self.assertEqual((staged / "Assets/.assetmanifest").read_text(), "data")
                self.assertFalse((staged / ".env").exists())
                self.assertFalse((staged / ".local").exists())
                self.assertFalse((staged.parent / "EnginePackageAuthoringRoot.txt").exists())

    def test_windows_smoke_releases_compiler_files_before_cleanup(self):
        with mock.patch.dict("os.environ", {"MSBUILDDISABLENODEREUSE": "0", "DOTNET_CLI_USE_MSBUILD_SERVER": "1"}):
            env = smoke_packaged_editor.smoke_environment(Path("profile"))
        self.assertEqual(env["MSBUILDDISABLENODEREUSE"], "1")
        self.assertEqual(env["DOTNET_CLI_USE_MSBUILD_SERVER"], "0")

    def test_windows_notice_links_survive_extraction(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, depot = root / "repository", root / "Windows x64"
            _touch(source / "Packages/demo/Licenses/NOTICE.txt", "notice\n")
            _touch(source / "Examples/Film Stocks/Licenses/SPEKTRAFILM_LICENSE.txt", "film\n")
            _touch(
                source / "THIRD_PARTY_NOTICES.md",
                "[Notice](Packages/demo/Licenses/NOTICE.txt) "
                "[Film](Examples/Film%20Stocks/Licenses/SPEKTRAFILM_LICENSE.txt) "
                "[Source](https://example.org/a)\n",
            )
            stage_windows_notices.stage(source, depot)
            self.assertEqual((depot / "Licenses/Packages/demo/Licenses/NOTICE.txt").read_bytes(),
                             (source / "Packages/demo/Licenses/NOTICE.txt").read_bytes())
            self.assertEqual(
                (depot / "Licenses/Examples/Film Stocks/Licenses/SPEKTRAFILM_LICENSE.txt").read_bytes(),
                (source / "Examples/Film Stocks/Licenses/SPEKTRAFILM_LICENSE.txt").read_bytes(),
            )
            self.assertIn(
                "[Notice](Licenses/Packages/demo/Licenses/NOTICE.txt) "
                "[Film](Licenses/Examples/Film%20Stocks/Licenses/SPEKTRAFILM_LICENSE.txt) "
                "[Source](https://example.org/a)",
                (depot / "THIRD_PARTY_NOTICES.md").read_text(),
            )
            _touch(source / "THIRD_PARTY_NOTICES.md", "[Missing](Packages/demo/LICENSE.txt)")
            with self.assertRaises(FileNotFoundError):
                stage_windows_notices.stage(source, depot)
            _touch(source / "THIRD_PARTY_NOTICES.md", "[Outside](../private.txt)")
            with self.assertRaises(ValueError):
                stage_windows_notices.stage(source, depot)

    @mock.patch("smoke_packaged_editor.subprocess.run")
    def test_game_smoke_requires_packaged_layout_and_blank_startup_scene(self, launch):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            output = root / "Blank Project"
            _touch(output / "Blank Project.exe")
            config = output / "game.config"
            _touch(config, '{"startupScene": "Scenes/Main.scene"}')
            with self.assertRaisesRegex(RuntimeError, "assetmanifest"):
                smoke_packaged_editor.run_game(output, root, {}, mac=False)
            _touch(output / "Assets/.assetmanifest")
            for scene in ("", "Scenes/Other.scene"):
                _touch(config, json.dumps({"startupScene": scene}))
                with self.assertRaisesRegex(RuntimeError, "Scenes/Main.scene"):
                    smoke_packaged_editor.run_game(output, root, {}, mac=False)
            launch.assert_not_called()

    @mock.patch("smoke_packaged_editor.subprocess.run")
    def test_game_smoke_requires_a_frame_after_startup(self, launch):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            output = root / "Blank Project"
            _touch(output / "Blank Project.exe")
            _touch(output / "game.config", '{"startupScene": "Scenes/Main.scene", "gameName": "Blank Project"}')
            _write_x64(output / "GameEngine.Scripts.native.dll")
            _touch(output / "Assets/.assetmanifest")
            with self.assertRaisesRegex(RuntimeError, "PNG"):
                smoke_packaged_editor.run_game(output, root, {}, mac=False)

            def capture(command, **kwargs):
                self.assertTrue(kwargs["check"])
                self.assertEqual(kwargs["env"]["GE_SCREENSHOT_WARMUP_FRAMES"], "90")
                path = Path(command[command.index("--screenshot") + 1])
                path.write_bytes(base64.b64decode(
                    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk"
                    "+A8AAQUBAScY42YAAAAASUVORK5CYII="))

            launch.side_effect = capture
            smoke_packaged_editor.run_game(output, root, {}, mac=False)

    def test_windows_only_stages_relocatable_export(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "raw"
            _make_fake_package(source, "windows-x64")
            output = root / "stage"
            result = stage_steam_depots.stage_depots(
                output_dir=output, inputs={"windows-x64": source}, depot_ids={}, app_id=0,
                desc="Windows dry run", set_live="", require_bundled_dotnet=True, keep_pdb=False)
            self.assertEqual(list(result["depots"]), ["windows-x64"])
            app = (output / "scripts/app_build.vdf").read_text()
            self.assertIn('"setlive" ""', app)
            self.assertEqual(app.count("depot_"), 1)
            manifest = Path("Apps/Editor/SDK/nativescripting/manifest.txt")
            self.assertEqual((output / "content/windows-x64" / manifest).read_text(), "config=Release\n")
            self.assertIn("D:/build", (source / manifest).read_text())

    def test_windows_only_rejects_wrong_architecture_and_missing_export_sdk(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            _make_fake_package(root, "windows-x64")
            spec = stage_steam_depots.PLATFORMS["windows-x64"]
            for exe in [*root.rglob("*.exe"), *root.rglob("*.dll")]:
                good = exe.read_bytes()
                exe.write_bytes(good[:-2] + b"\x64\xaa")
                with self.assertRaisesRegex(ValueError, "x64", msg=str(exe)):
                    stage_steam_depots.validate_depot(root, spec, True)
                exe.write_bytes(good)
            for dependency in ("Apps/Editor/EditorSDK.dll", "Apps/Editor/nethost.dll", "Tools/Engine.dll"):
                (root / dependency).unlink()
                with self.assertRaises(FileNotFoundError):
                    stage_steam_depots.validate_depot(root, spec, True)
                _write_x64(root / dependency)
            runtime = root / "Apps/Editor/Engine.dll"
            runtime.unlink()
            with self.assertRaisesRegex(FileNotFoundError, "Engine.dll"):
                stage_steam_depots.validate_depot(root, spec, True)
            _write_x64(runtime)
            (root / "Apps/Editor/SDK/nativescripting/manifest.txt").unlink()
            with self.assertRaisesRegex(FileNotFoundError, "manifest"):
                stage_steam_depots.validate_depot(root, spec, True)

    def test_windows_checks_every_desktop_player_template(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            _make_fake_package(root, "windows-x64")
            spec = stage_steam_depots.PLATFORMS["windows-x64"]
            manifest = root / "Apps/Editor/SDK/templates/Player/DesktopSources.txt"
            for data in ("# empty\n", "../other.cpp", "main.cpp\nmissing.h"):
                manifest.write_text(data, encoding="utf-8")
                with self.assertRaises((ValueError, FileNotFoundError)):
                    stage_steam_depots.validate_depot(root, spec, True)
            manifest.unlink()
            with self.assertRaises(FileNotFoundError):
                stage_steam_depots.validate_depot(root, spec, True)

    def test_prepare_dotnet_runtime_copies_minimal_tree_and_excludes_sdk(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / "dotnet-sdk"
            out = tmp_path / "private-dotnet"
            _make_fake_dotnet(src, "win-x64")
            _touch(src / "sdk" / "11.0.101" / "Roslyn" / "csc.dll", "should-not-copy")

            info = prepare_dotnet_runtime.prepare_dotnet_runtime(src, out, "win-x64")
            self.assertEqual(info["runtime_version"], "11.0.1")
            self.assertTrue((out / "host" / "fxr" / "11.0.1" / "hostfxr.dll").is_file())
            self.assertTrue((out / "shared" / "Microsoft.NETCore.App" / "11.0.1" / "coreclr.dll").is_file())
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
                mac_pkg / "Editor.app" / "Contents" / "Resources" / "Packages" / "compositor" / "Host" / "Compositor.app" / "Contents" / "Frameworks" / "Sparkle.framework" / "Sparkle",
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

    def test_steam_release_workflow_stages_macos_before_signing(self) -> None:
        workflow_path = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "steam-release.yml"
        workflow = workflow_path.read_text(encoding="utf-8")
        macos_start = workflow.index("\n  macos:\n")
        publish_start = workflow.index("\n  publish-steam:\n", macos_start)
        macos_job = workflow[macos_start:publish_start]

        stage_pos = macos_job.index("Tools/Steam/stage_steam_depots.py")
        sign_pos = macos_job.index("Tools/Release/sign_macos_artifacts.py sign", stage_pos)
        notarize_pos = macos_job.index("Tools/Release/sign_macos_artifacts.py notarize")
        archive_pos = macos_job.index("COPYFILE_DISABLE=1 tar -czf")
        verify_after_archive_pos = macos_job.find("Tools/Release/sign_macos_artifacts.py verify", archive_pos)

        self.assertLess(stage_pos, sign_pos)
        self.assertGreater(archive_pos, notarize_pos)
        self.assertGreater(verify_after_archive_pos, archive_pos)

    def test_macos_restaging_after_signing_is_idempotent(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            source = tmp_path / "raw"
            _make_fake_package(source, "macos-arm64", with_dotnet=True)
            _touch(source / "Editor.app" / "Contents" / "Resources" / "Packages" / "demo" / "Tests" / "sample.txt", "t")
            _touch(source / "Player.app" / "Contents" / "Resources" / "Packages" / "demo" / "Tests" / "sample.txt", "t")
            _touch(source / "Editor.app" / "Contents" / "Resources" / ".DS_Store", "ds")

            stage1 = tmp_path / "stage1"
            stage_steam_depots.stage_depots(
                output_dir=stage1,
                inputs={"macos-arm64": source},
                depot_ids={"macos-arm64": 2},
                app_id=0,
                desc="Pass 1",
                set_live="",
                require_bundled_dotnet=True,
                keep_pdb=False,
            )
            depot1 = stage1 / "content" / "macos-arm64"
            self.assertFalse((depot1 / "Editor.app" / "Contents" / "Resources" / "Packages" / "demo" / "Tests").exists())
            self.assertFalse((depot1 / "Player.app" / "Contents" / "Resources" / "Packages" / "demo" / "Tests").exists())
            self.assertFalse((depot1 / "Editor.app" / "Contents" / "Resources" / ".DS_Store").exists())

            for app_name in ("Editor.app", "Player.app"):
                _touch(depot1 / app_name / "Contents" / "_CodeSignature" / "CodeResources", "seal")

            expected = {
                app_name: sorted(
                    p.relative_to(depot1 / app_name).as_posix()
                    for p in (depot1 / app_name).rglob("*")
                    if p.is_file() or p.is_symlink()
                )
                for app_name in ("Editor.app", "Player.app")
            }

            stage2 = tmp_path / "stage2"
            stage_steam_depots.stage_depots(
                output_dir=stage2,
                inputs={"macos-arm64": depot1},
                depot_ids={"macos-arm64": 2},
                app_id=0,
                desc="Pass 2",
                set_live="",
                require_bundled_dotnet=True,
                keep_pdb=False,
            )
            depot2 = stage2 / "content" / "macos-arm64"
            actual = {
                app_name: sorted(
                    p.relative_to(depot2 / app_name).as_posix()
                    for p in (depot2 / app_name).rglob("*")
                    if p.is_file() or p.is_symlink()
                )
                for app_name in ("Editor.app", "Player.app")
            }
            self.assertEqual(actual, expected)

    def test_steam_release_workflow_ships_apple_silicon_only_on_macos(self) -> None:
        workflow_path = Path(__file__).resolve().parents[2] / ".github" / "workflows" / "steam-release.yml"
        workflow = workflow_path.read_text(encoding="utf-8")
        self.assertIn("macos-arm64", workflow)
        self.assertIn("xcode-27", workflow)
        self.assertNotIn("macos-26-intel", workflow)
        self.assertNotIn("steam-depot-macos-x64", workflow)
        self.assertNotIn("STEAM_DEPOT_MACOS_X64", workflow)


if __name__ == "__main__":
    unittest.main()
