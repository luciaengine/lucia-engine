"""Use stand-ins for the macOS editor, process table, listener and debug socket."""

import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from editor_process import EditorProcess


class EditorProcessTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.workspace = self.root / "Preview copies"
        self.app = self.root / "Original Editor.app"
        self.exe = self.app / "Contents/MacOS/Editor"
        self.exe.parent.mkdir(parents=True)
        self.exe.write_text("editor")
        self.project = self.root / "Sample game"
        self.scene = "Assets/Scenes/Beach.scene"
        asset = self.project / self.scene
        asset.parent.mkdir(parents=True)
        asset.write_text("saved")
        self.command = f"{self.exe} --project {self.project} --debug-port 50001"
        self.started = "Thu Dec 31 12:00:00 2026"
        self.listeners = "p312\nf5\nn127.0.0.1:50001\n"
        self.reply = b'{"ok":true,"id":"1","result":{"playMode":"playing"}}\n'
        self.calls = []
        self.verify = self.mock("_verify_bundle")
        self.mock("subprocess.run", side_effect=self.tools)
        self.spawn = self.mock("subprocess.Popen", side_effect=self.start)
        self.child = self.spawn.return_value
        self.child.pid = 415
        self.child.poll.return_value = None
        self.connect = self.mock("socket.create_connection")
        self.client = self.connect.return_value.__enter__.return_value
        self.client.makefile.side_effect = lambda _: io.BytesIO(self.reply)
        self.port = self.mock("socket.socket").return_value.__enter__.return_value
        self.port.getsockname.return_value = ("127.0.0.1", 50002)

    def mock(self, name, **options):
        stub = patch("editor_process." + name, **options)
        self.addCleanup(stub.stop)
        return stub.start()

    def tools(self, args, **options):
        self.calls.append(args)
        if args[0] == "/bin/ps":
            return subprocess.CompletedProcess(args, 0, f"{os.getuid()}  {self.started} {self.command}\n", "")
        if args[0] == "/usr/sbin/lsof":
            self.assertIn("-nP", args)
            self.assertIn("-a", args)
            self.assertIn("-p", args)
            self.assertIn(str(415 if "--start-unfocused" in self.command else 312), args)
            self.assertIn("-sTCP:LISTEN", args)
            return subprocess.CompletedProcess(args, 0 if self.listeners else 1, self.listeners, "")
        self.assertEqual(args[:2], ["/bin/cp", "-cR"])
        shutil.copytree(args[-2], args[-1], symlinks=True)
        return subprocess.CompletedProcess(args, 0)

    def start(self, args, **options):
        self.command = " ".join(args)
        self.listeners = "p415\nf6\nn127.0.0.1:50002\n"
        return self.child

    def attach(self):
        return EditorProcess(self.app, self.project, 312, 50001)

    def launch(self, **args):
        return EditorProcess.launch(self.app, self.project, self.scene, self.workspace, **args)

    def test_attachment_checks_each_request_and_never_owns_original(self):
        original = self.attach()
        self.assertFalse(original.exited())
        for _ in range(2):
            self.assertEqual(original.rpc("get_editor_state"), {"playMode": "playing"})
        self.assertEqual([x[0] for x in self.calls].count("/bin/ps"), 3)
        self.assertEqual([x[0] for x in self.calls].count("/usr/sbin/lsof"), 2)
        self.connect.assert_called_with(("127.0.0.1", 50001), timeout=55)
        self.assertEqual(json.loads(self.client.sendall.call_args.args[0])["method"], "get_editor_state")
        self.started = "Thu Dec 31 12:00:05 2026"
        with self.assertRaises(RuntimeError):
            original.rpc("get_editor_state")
        original.close()
        self.assertEqual(self.connect.call_count, 2)
        self.assertTrue(self.exe.is_file())

    def test_no_listener_is_retryable_but_ambiguous_or_foreign_is_not(self):
        original = self.attach()
        self.listeners = ""
        with self.assertRaises(ConnectionRefusedError):
            original.rpc("creator_session_status")
        for self.listeners in ("p313\nn127.0.0.1:50001", "p312\nn*:50001", "p312\nn127.0.0.1:50002",
                               "p312\nn127.0.0.1:50001\np313\nn[::1]:50001"):
            with self.assertRaises(RuntimeError):
                original.rpc("get_camera")
        self.connect.assert_not_called()

    def test_no_other_targets_or_lifecycle_commands(self):
        for port in (9998, 9999, -1, 0, 65536):
            with self.assertRaises(ValueError):
                EditorProcess(self.app, self.project, 312, port)
        original = self.attach()
        for method, params in (("shutdown", {}), ("launch_editor", {}), ("undo", {}),
                               ("preview_gameplay", dict(action="restore", snapshot={})),
                               ("set_play_mode", dict(action="enter", activateGameView=True)),
                               ("take_screenshot", dict(target="panel", panelId="Inspector")),
                               ("take_screenshot", dict(target="window", filePath="/other"))):
            with self.assertRaises(ValueError):
                original.rpc(method, **params)
        self.connect.assert_not_called()
        for target in (dict(target="panel", panelId="GameView"), dict(target="window"), dict(target="game")):
            original.rpc("take_screenshot", **target)
        self.assertEqual(self.connect.call_count, 3)

    def test_pid_command_must_match_executable_and_project(self):
        original = self.command
        for self.command in (original.replace("Sample game", "Sample game copy"), "other " + original,
                             original + " --project /other", original.replace("--project", "--root")):
            with self.assertRaises(RuntimeError):
                self.attach()
        self.connect.assert_not_called()

    def test_refused_or_incomplete_reply(self):
        process = self.attach()
        for self.reply in (b'{"id":"1","error":"blocked"}\n', b'{"id":"1","ok":false}\n',
                           b'{"id":"9","result":{}}\n', b'{"id":"1","result":{}}'):
            with self.assertRaises(RuntimeError):
                process.rpc("creator_list_tuning_keys")

    def test_clone_is_isolated_and_shutdown_cleans_only_its_directory(self):
        layout = self.root / "layout.json"
        dock = {"layout": {"kind": "leaf", "tabs": ["GameView"], "active": "GameView"}}
        layout.write_text(json.dumps({"schemaVersion": 1, "ui.workingLayout": dict(dock, password="hidden"),
                                      "endpoint": "https://example.invalid", "password": "hidden"}))
        for filename in ("AssetDatabase.assetdb", ".Editor/ProjectSettings.json", "Assets/.cache/foo",
                         "Assets/Scenes/Beach.autosave.scene", "build/old", ".lucia/creator-session/session.jsonl"):
            path = self.project / filename
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("data")
        self.workspace.mkdir()
        sentinel = self.workspace / "unrelated"
        sentinel.write_text("keep")
        process = self.launch(layout=layout)
        self.assertFalse(process.exited())
        self.assertEqual(process.pid, 415)
        self.assertEqual(process.port, 50002)
        self.assertTrue(process.root.is_relative_to(self.workspace))
        self.assertTrue((process.project / "AssetDatabase.assetdb").is_file())
        self.assertTrue((process.project / ".Editor/ProjectSettings.json").is_file())
        for name in ("Assets/.cache", "Assets/Scenes/Beach.autosave.scene", "build", ".lucia"):
            self.assertFalse((process.project / name).exists())
        (process.project / self.scene).write_text("different")
        self.assertEqual((self.project / self.scene).read_text(), "saved")
        env = self.spawn.call_args.kwargs["env"]
        home = process.root / "Home"
        self.assertEqual(env["HOME"], str(home))
        self.assertEqual(env["CFFIXED_USER_HOME"], str(home))
        key = hashlib.sha1(str(process.project).encode()).hexdigest()[:16]
        settings = home / "Library/Application Support/GameEngine/Editor/Projects" / key / "UserSettings.json"
        self.assertEqual(json.loads(settings.read_text()), {"schemaVersion": 1, "ui.workingLayout": dock})
        self.assertIn("--start-unfocused", self.command)
        self.assertEqual(env["GE_AUDIO_OUTPUT"], "silent")
        self.assertEqual(env["GE_EDITOR_PREVIEW_RECEIVER"], "1")
        self.assertIn("--refuse-pointer-lock", self.command)
        process.close()
        process.close()
        self.assertTrue(process.exited())
        self.assertEqual(json.loads(self.client.sendall.call_args.args[0])["method"], "shutdown")
        self.assertEqual(self.client.sendall.call_count, 1)
        self.assertFalse(process.root.exists())
        self.assertEqual(sentinel.read_text(), "keep")
        self.assertTrue(self.exe.exists())

    def test_unreachable_preview_is_terminated_via_owned_process_handle(self):
        process = self.launch()
        self.listeners = ""
        process.close()
        self.connect.assert_not_called()
        self.child.terminate.assert_called_once()
        self.assertFalse(process.root.exists())

    def test_default_preview_has_game_view_and_preserves_authored_folder_names(self):
        source = self.project / "Assets/Build/Warning.png"
        source.parent.mkdir()
        source.write_bytes(b"fixture")
        process = self.launch()
        self.addCleanup(process.close)
        copy = process.project / "Assets/Build/Warning.png"
        self.assertEqual(copy.read_bytes(), b"fixture")
        copy.write_bytes(b"preview only")
        self.assertEqual(source.read_bytes(), b"fixture")
        settings, = (process.root / "Home").rglob("UserSettings.json")
        layout = json.loads(settings.read_text())["ui.workingLayout"]
        self.assertIn('"active": "GameView"', json.dumps(layout))

    def test_fast_preview_and_copy_fallback_both_verify_the_private_app(self):
        def snapshot(app, clone):
            shutil.copytree(app, clone, symlinks=True)
            return True

        for supported in (True, False):
            with self.subTest(supported=supported):
                self.calls.clear()
                self.verify.reset_mock()
                with patch("editor_process.clone_bundle", side_effect=snapshot if supported else None,
                           return_value=False) as clone:
                    process = self.launch()
                try:
                    clone.assert_called_once_with(self.app, process.app)
                    self.verify.assert_called_once_with(process.app)
                    self.assertEqual(any(args[0] == "/bin/cp" for args in self.calls), not supported)
                finally:
                    process.close()

    def test_reject_modified_app_before_it_can_run(self):
        (self.app / "Contents/Info.plist").write_bytes(b"fixture")
        with patch("editor_process._verify_bundle", side_effect=ValueError("Invalid bundle")):
            with self.assertRaisesRegex(ValueError, "Invalid bundle"):
                self.launch()
        self.spawn.assert_not_called()

    def test_exited_child_never_receives_shutdown(self):
        process = self.launch()
        self.child.poll.return_value = 19
        self.assertTrue(process.exited())
        process.close()
        self.child.terminate.assert_not_called()
        self.connect.assert_not_called()
        self.assertFalse(process.root.exists())

    def test_reject_unsafe_paths_and_launch_failures(self):
        for scene in ("../Assets/test.scene", "/Assets/test.scene", "Assets/missing.scene", "Assets/file.txt"):
            with self.assertRaises(ValueError):
                EditorProcess.launch(self.app, self.project, scene, self.workspace)
        with self.assertRaises(ValueError):
            EditorProcess.launch(self.app, self.project, self.scene, self.project / "preview")
        for link in (self.project / "Assets/redirect", self.project / ".Editor", self.exe.parent / "redirect"):
            link.symlink_to(self.project)
            with self.assertRaises(ValueError):
                self.launch()
            link.unlink()
        self.spawn.assert_not_called()
        self.spawn.side_effect = OSError("launch failed")
        with self.assertRaises(OSError):
            self.launch()
        self.assertEqual(list(self.workspace.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
