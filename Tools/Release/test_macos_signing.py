#!/usr/bin/env python3
"""Unit and contract tests for Tools/Release/sign_macos_artifacts.py."""

from __future__ import annotations

import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import sign_macos_artifacts as sma


def _write_info_plist(plist_path: Path, executable: str, bundle_id: str, package_type: str = "APPL") -> None:
    plist_path.parent.mkdir(parents=True, exist_ok=True)
    with plist_path.open("wb") as handle:
        plistlib.dump(
            {
                "CFBundleExecutable": executable,
                "CFBundleIdentifier": bundle_id,
                "CFBundlePackageType": package_type,
            },
            handle,
        )


def _copy_macho(dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile("/usr/bin/true", dest)
    os.chmod(dest, 0o755)


def _make_app(bundle: Path, executable: str, bundle_id: str) -> None:
    _copy_macho(bundle / "Contents" / "MacOS" / executable)
    _write_info_plist(bundle / "Contents" / "Info.plist", executable, bundle_id, "APPL")


def _make_mock_release_tree(root: Path) -> None:
    editor = root / "Editor.app"
    _make_app(editor, "Editor", "org.luciaengine.editor")

    # Nested Player template.
    nested_player = editor / "Contents" / "Resources" / "SDK" / "templates" / "Player.app"
    _make_app(nested_player, "Player", "org.luciaengine.player")

    # Nested workspace host app with helper executable and Sparkle.framework layout.
    editroom = editor / "Contents" / "Resources" / "Packages" / "editroom" / "Host" / "Editroom.app"
    _make_app(editroom, "Editroom", "org.example.editroom")
    _copy_macho(editroom / "Contents" / "MacOS" / "EditroomAgent")

    sparkle = editroom / "Contents" / "Frameworks" / "Sparkle.framework"
    version_b = sparkle / "Versions" / "B"
    _copy_macho(version_b / "Sparkle")
    _copy_macho(version_b / "Autoupdate")
    _write_info_plist(version_b / "Resources" / "Info.plist", "Sparkle", "org.sparkle-project.Sparkle", "FMWK")

    updater = version_b / "Updater.app"
    _make_app(updater, "Updater", "org.sparkle-project.Updater")

    downloader = version_b / "XPCServices" / "Downloader.xpc"
    _make_app(downloader, "Downloader", "org.sparkle-project.Downloader")
    _write_info_plist(downloader / "Contents" / "Info.plist", "Downloader", "org.sparkle-project.Downloader", "XPC!")

    # Framework symlinks that discovery must skip.
    os.symlink("B", sparkle / "Versions" / "Current")
    os.symlink("Versions/Current/Sparkle", sparkle / "Sparkle")
    os.symlink("Versions/Current/Updater.app", sparkle / "Updater.app")
    os.symlink("Versions/Current/Resources", sparkle / "Resources")

    # Non-code file inside Contents/Resources/ mirroring staged SDK/Packages metadata.
    upstream_md = editor / "Contents" / "Resources" / "Packages" / "demo" / "UPSTREAM.md"
    upstream_md.parent.mkdir(parents=True, exist_ok=True)
    upstream_md.write_text("upstream notice\n", encoding="utf-8")

    # Standalone Mach-O binaries inside Contents/Resources and top-level Tools/.
    _copy_macho(editor / "Contents" / "Resources" / "Assets" / "Tools" / "glslc")
    _copy_macho(
        editor / "Contents" / "Resources" / "Managed" / "CompileServerHost" / "GameEngine.CompileServerHost"
    )
    _copy_macho(root / "Tools" / "ShaderReflect")

    # Non-Mach-O file and symlink to ignore.
    readme = root / "README.txt"
    readme.write_text("not a binary\n", encoding="utf-8")
    os.symlink(root / "Tools" / "ShaderReflect", root / "Tools" / "ShaderReflectLink")


class MacosSigningTests(unittest.TestCase):
    def test_is_macho_file(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            text_file = root / "hello.txt"
            text_file.write_text("hello world\n", encoding="utf-8")
            macho = root / "bin"
            _copy_macho(macho)
            link = root / "bin-link"
            os.symlink(macho, link)

            self.assertTrue(sma.is_macho_file(macho))
            self.assertFalse(sma.is_macho_file(text_file))
            self.assertFalse(sma.is_macho_file(link))

    def test_inside_out_order_and_no_double_sign(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _make_mock_release_tree(root)

            items, top_level_apps = sma.discover_signing_targets(root)
            self.assertEqual([p.name for p in top_level_apps], ["Editor.app"])

            rel_items = [(kind, p.relative_to(root).as_posix()) for kind, p in items]
            rel_paths = [path for _, path in rel_items]

            # Depths strictly non-increasing (deepest first).
            depths = [len(Path(path).parts) for path in rel_paths]
            self.assertEqual(depths, sorted(depths, reverse=True))

            # Main bundle executables must NOT appear separately.
            for main_exe in (
                "Editor.app/Contents/MacOS/Editor",
                "Editor.app/Contents/Resources/SDK/templates/Player.app/Contents/MacOS/Player",
                "Editor.app/Contents/Resources/Packages/editroom/Host/Editroom.app/Contents/MacOS/Editroom",
                "Editor.app/Contents/Resources/Packages/editroom/Host/Editroom.app/Contents/Frameworks/Sparkle.framework/Versions/B/Sparkle",
                "Editor.app/Contents/Resources/Packages/editroom/Host/Editroom.app/Contents/Frameworks/Sparkle.framework/Versions/B/Updater.app/Contents/MacOS/Updater",
                "Editor.app/Contents/Resources/Packages/editroom/Host/Editroom.app/Contents/Frameworks/Sparkle.framework/Versions/B/XPCServices/Downloader.xpc/Contents/MacOS/Downloader",
            ):
                self.assertNotIn(main_exe, rel_paths)

            # Nested helpers and bundles precede parents.
            idx = {path: i for i, path in enumerate(rel_paths)}
            sparkle_path = "Editor.app/Contents/Resources/Packages/editroom/Host/Editroom.app/Contents/Frameworks/Sparkle.framework"
            editroom_path = "Editor.app/Contents/Resources/Packages/editroom/Host/Editroom.app"
            self.assertLess(idx[f"{sparkle_path}/Versions/B/Autoupdate"], idx[sparkle_path])
            self.assertLess(idx[f"{sparkle_path}/Versions/B/Updater.app"], idx[sparkle_path])
            self.assertLess(idx[f"{sparkle_path}/Versions/B/XPCServices/Downloader.xpc"], idx[sparkle_path])
            self.assertLess(idx[sparkle_path], idx[editroom_path])
            self.assertLess(idx[f"{editroom_path}/Contents/MacOS/EditroomAgent"], idx[editroom_path])
            self.assertLess(idx[editroom_path], idx["Editor.app"])
            self.assertLess(idx["Editor.app/Contents/Resources/SDK/templates/Player.app"], idx["Editor.app"])
            self.assertLess(idx["Editor.app/Contents/Resources/Assets/Tools/glslc"], idx["Editor.app"])
            self.assertLess(
                idx["Editor.app/Contents/Resources/Managed/CompileServerHost/GameEngine.CompileServerHost"],
                idx["Editor.app"],
            )
            self.assertIn("Tools/ShaderReflect", rel_paths)
            self.assertNotIn("Tools/ShaderReflectLink", rel_paths)

    @unittest.skipUnless(sys.platform == "darwin", "requires macOS codesign")
    def test_adhoc_sign_and_verify_and_reject_missing_developer_id(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _make_mock_release_tree(root)

            rc = sma.main(["sign", "--root", str(root), "--identity", "-"])
            self.assertEqual(rc, 0)

            rc = sma.main(["verify", "--root", str(root)])
            self.assertEqual(rc, 0)

            for target in (
                root / "Editor.app",
                root / "Editor.app" / "Contents" / "Resources" / "SDK" / "templates" / "Player.app",
                root / "Editor.app" / "Contents" / "Resources" / "Managed" / "CompileServerHost" / "GameEngine.CompileServerHost",
            ):
                ent_proc = subprocess.run(
                    ["codesign", "-d", "--entitlements", "-", "--xml", str(target)],
                    check=True,
                    capture_output=True,
                )
                entitlements = plistlib.loads(ent_proc.stdout)
                self.assertTrue(entitlements.get("com.apple.security.cs.allow-jit"), f"missing allow-jit on {target}")
                self.assertTrue(
                    entitlements.get("com.apple.security.cs.disable-library-validation"),
                    f"missing disable-library-validation on {target}",
                )

            # Red-first check: ad-hoc bundles must fail --require-developer-id.
            with mock.patch("sys.stderr"):
                rc = sma.main(["verify", "--root", str(root), "--require-developer-id"])
            self.assertNotEqual(rc, 0)

    def test_sign_rejects_app_missing_main_executable(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            editor = root / "Editor.app"
            _write_info_plist(editor / "Contents" / "Info.plist", "Editor", "org.luciaengine.editor", "APPL")
            (editor / "Contents" / "MacOS").mkdir(parents=True, exist_ok=True)
            with mock.patch("sys.stderr"):
                rc = sma.main(["sign", "--root", str(root), "--identity", "-"])
            self.assertNotEqual(rc, 0)

    def test_notarize_accepted_calls_submit_staple_validate(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            _make_app(root / "Editor.app", "Editor", "org.luciaengine.editor")
            _make_app(root / "Player.app", "Player", "org.luciaengine.player")
            key_file = root / "AuthKey.p8"
            key_file.write_text("dummy", encoding="utf-8")

            calls: list[list[str]] = []

            def fake_run(cmd: list[str], *, capture: bool = False, check: bool = True) -> subprocess.CompletedProcess[str]:
                calls.append(cmd)
                if cmd[:3] == ["xcrun", "notarytool", "submit"]:
                    return subprocess.CompletedProcess(
                        cmd,
                        0,
                        stdout=json.dumps({"id": "sub-123", "status": "Accepted"}),
                        stderr="",
                    )
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with mock.patch.object(sma, "_run", side_effect=fake_run):
                rc = sma.main(
                    [
                        "notarize",
                        "--root",
                        str(root),
                        "--api-key-path",
                        str(key_file),
                        "--api-key-id",
                        "ABC123",
                        "--api-issuer",
                        "00000000-0000-0000-0000-000000000000",
                    ]
                )
            self.assertEqual(rc, 0)
            self.assertTrue(any(c[:3] == ["xcrun", "notarytool", "submit"] for c in calls))
            self.assertTrue(any(c[:4] == ["xcrun", "stapler", "staple", str(root / "Editor.app")] for c in calls))
            self.assertTrue(any(c[:4] == ["xcrun", "stapler", "validate", str(root / "Editor.app")] for c in calls))
            self.assertTrue(any(c[:4] == ["xcrun", "stapler", "staple", str(root / "Player.app")] for c in calls))
            self.assertTrue(any(c[:4] == ["xcrun", "stapler", "validate", str(root / "Player.app")] for c in calls))

    def test_notarize_invalid_fetches_log_and_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _make_app(root / "Editor.app", "Editor", "org.luciaengine.editor")
            key_file = root / "AuthKey.p8"
            key_file.write_text("dummy", encoding="utf-8")

            calls: list[list[str]] = []

            def fake_run(cmd: list[str], *, capture: bool = False, check: bool = True) -> subprocess.CompletedProcess[str]:
                calls.append(cmd)
                if cmd[:3] == ["xcrun", "notarytool", "submit"]:
                    return subprocess.CompletedProcess(
                        cmd,
                        0,
                        stdout=json.dumps({"id": "sub-bad", "status": "Invalid"}),
                        stderr="",
                    )
                if cmd[:3] == ["xcrun", "notarytool", "log"]:
                    return subprocess.CompletedProcess(cmd, 0, stdout='{"issues":[{"message":"unsigned dylib"}]}', stderr="")
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with mock.patch.object(sma, "_run", side_effect=fake_run):
                with self.assertRaises(RuntimeError) as ctx:
                    sma.cmd_notarize(
                        sma.build_parser().parse_args(
                            [
                                "notarize",
                                "--root",
                                str(root),
                                "--api-key-path",
                                str(key_file),
                                "--api-key-id",
                                "ABC123",
                                "--api-issuer",
                                "00000000-0000-0000-0000-000000000000",
                            ]
                        )
                    )
            self.assertIn("unsigned dylib", str(ctx.exception))
            self.assertTrue(any(c[:4] == ["xcrun", "notarytool", "log", "sub-bad"] for c in calls))

    def test_inside_out_signing_never_uses_deep_and_survives_tar_without_xattrs(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            _make_mock_release_tree(root)
            entitlements = root / "CoreClr.entitlements"
            entitlements.write_text("<plist/>", encoding="utf-8")

            calls: list[list[str]] = []

            def fake_run(cmd: list[str], *, capture: bool = False, check: bool = True) -> subprocess.CompletedProcess[str]:
                calls.append(cmd)
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with (
                mock.patch.object(sma, "_run", side_effect=fake_run),
                mock.patch.object(sma, "_export_existing_entitlements", return_value=None),
            ):
                rc = sma.main(
                    [
                        "sign",
                        "--root",
                        str(root),
                        "--identity",
                        "Developer ID Application: Test (TEAMID)",
                        "--entitlements",
                        str(entitlements),
                    ]
                )

            self.assertEqual(rc, 0)
            cs_calls = [c for c in calls if c[0] == "codesign" and "--verify" not in c]
            self.assertGreaterEqual(len(cs_calls), 3)

            editor_app = str(root / "Editor.app")
            for cmd in cs_calls:
                self.assertNotIn("--deep", cmd)
                self.assertIn("--options", cmd)
                self.assertIn("runtime", cmd)
                self.assertIn("--timestamp", cmd)
                self.assertNotIn("--timestamp=none", cmd)

            # Final command re-seals Editor.app with CoreCLR entitlements.
            last = cs_calls[-1]
            self.assertEqual(last[-1], editor_app)
            self.assertIn("--entitlements", last)
            self.assertIn(str(entitlements), last)

            # Non-Mach-O file in Contents/MacOS/ must be refused before signing.
            bad_file = root / "Editor.app" / "Contents" / "MacOS" / "Packages" / "bad.txt"
            bad_file.parent.mkdir(parents=True, exist_ok=True)
            bad_file.write_text("not macho\n", encoding="utf-8")
            with mock.patch("sys.stderr"):
                rc_bad = sma.main(["sign", "--root", str(root), "--identity", "-"])
            self.assertNotEqual(rc_bad, 0)
            bad_file.unlink()
            bad_file.parent.rmdir()

            # Ad-hoc signed bundle must pass strict deep verification after tar strips xattrs.
            if sys.platform == "darwin":
                self.assertEqual(sma.main(["sign", "--root", str(root), "--identity", "-"]), 0)
                archive = root / "depot.tar.gz"
                extracted = root / "extracted"
                extracted.mkdir()
                env = os.environ.copy()
                env["COPYFILE_DISABLE"] = "1"
                subprocess.run(["tar", "-czf", str(archive), "-C", str(root), "Editor.app"], check=True, env=env)
                subprocess.run(["tar", "-xzpf", str(archive), "-C", str(extracted)], check=True)
                self.assertEqual(sma.main(["verify", "--root", str(extracted)]), 0)

    def test_codesign_retry_handles_transient_and_fatal_errors(self) -> None:
        target = Path("/tmp/mock.dylib")
        cmd = ["codesign", "--force", "--sign", "Developer ID Application: Test", str(target)]

        # Transient error retried until success.
        transient = subprocess.CompletedProcess(
            cmd,
            1,
            stdout="",
            stderr="The timestamp service is not available.",
        )
        ok = subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")
        with (
            mock.patch.object(sma, "_run", side_effect=[transient, transient, ok]) as mock_run,
            mock.patch.object(sma.time, "sleep") as mock_sleep,
        ):
            sma._run_codesign_with_retry(cmd, target, retry_delays=(1, 2, 3))
        self.assertEqual(mock_run.call_count, 3)
        self.assertEqual([c.args[0] for c in mock_sleep.call_args_list], [1, 2])

        # Non-transient error fails immediately without sleeping.
        fatal = subprocess.CompletedProcess(cmd, 1, stdout="", stderr="errSecInternalComponent")
        with (
            mock.patch.object(sma, "_run", return_value=fatal) as mock_run,
            mock.patch.object(sma.time, "sleep") as mock_sleep,
        ):
            with self.assertRaises(RuntimeError) as ctx:
                sma._run_codesign_with_retry(cmd, target, retry_delays=(1, 2, 3))
        self.assertIn("errSecInternalComponent", str(ctx.exception))
        self.assertEqual(mock_run.call_count, 1)
        mock_sleep.assert_not_called()


if __name__ == "__main__":
    unittest.main()
