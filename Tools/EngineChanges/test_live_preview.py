"""Two independent editor lifetimes with stale binding and rollback checks."""

import copy
import unittest
from pathlib import Path

from live_preview import LivePreview


class Editor:
    def __init__(self, path, pid, mode):
        self.pid = pid
        self.revision = pid
        self.project = Path(path)
        self.mode = mode
        self.epoch = 2
        self.dead = False
        self.pending_frames = 0
        self.calls = []
        self.key = dict(keyId="game.camera.fovY", bindingId=str(pid), sceneEntityId="e_1",
                        targetEntityId=str(pid) + ":1", componentName="Camera", propertyPath="FovY",
                        effectiveValue=60, editorCustomized=False, label="Vertical", step=1)

    def rpc(self, method, **params):
        self.calls.append((method, params))
        if self.dead:
            raise OSError("Preview exited.")
        if method == "get_editor_state":
            ready = not self.pending_frames
            if self.pending_frames:
                self.pending_frames -= 1
            return dict(pid=self.pid, buildCommit="abcdef123", playMode=self.mode,
                        sceneLoad=dict(readyToShow=ready),
                        scenePath=str(self.project / "start.scene"), modal={"open": False})
        if method == "set_play_mode":
            self.mode = dict(enter="playing", pause="paused", resume="playing")[params["action"]]
            return {}
        if method == "creator_session_status":
            view = dict(sceneEntityId=self.key["sceneEntityId"], bindingId=self.key["bindingId"],
                        declaredVerticalDegrees=self.key["effectiveValue"], declarationConfirmed=True)
            return dict(boundProjectRoot=str(self.project), epoch=self.epoch,
                        pointers={"documentRevision": self.revision}, gameView=view)
        if method == "creator_list_tuning_keys":
            return dict(expectedDocumentRevision=self.revision, projectSessionEpoch=self.epoch, keys=[dict(self.key)])
        if method == "creator_customize_editor":
            self.key.update(label=params["label"], editorCustomized=True, step=params["step"], bindingId="fresh")
            return dict(self.key)
        if method == "creator_apply_edit_command":
            self.key.update(effectiveValue=params["typedPatch"]["FovY"])
            return dict(effectiveValue=self.key["effectiveValue"], liveApplied=True)
        if method == "take_screenshot":
            return dict(method="rendergraph", pngBase64="iVBORw0KGgo=")
        raise AssertionError(method)

    def exited(self):
        return self.dead

    def close(self):
        self.dead = True

    def actions(self):
        return [v["action"] for k, v in self.calls if k == "set_play_mode"]


class PreviewTests(unittest.TestCase):
    def setUp(self):
        self.source = Editor("/saved", 42, "playing")
        self.source.key.update(effectiveValue=75.25, editorCustomized=True, label="Shot width", step=.25)
        self.target = Editor("/preview", 81, "editing")
        self.receipt = dict(version="v1", baseSha="abcdef1234", editorApp="/version/Editor.app")
        self.live = LivePreview(self.source, lambda: self.receipt.copy(), lambda receipt, scene: self.target)
        self.addCleanup(self.live.close)

    def test_change_rebinds_then_parks_and_returns_both_sessions(self):
        before = copy.deepcopy(self.source.key)
        self.live.preview("v1")
        self.assertEqual(self.live.active, "preview")
        self.assertEqual(self.target.key["effectiveValue"], 75.25)
        self.assertEqual(self.target.key["label"], "Shot width")
        edit = next(params for method, params in self.target.calls if method == "creator_apply_edit_command")
        self.assertEqual((edit["bindingId"], edit["targetEntityId"], edit["expectedDocumentRevision"]),
                         ("fresh", "81:1", 81))
        self.live.switch("original")
        self.live.switch("preview")
        self.live.switch("original")
        self.assertEqual(self.source.actions(), ["pause", "resume"] * 2)
        self.assertEqual(self.target.actions(), ["enter", "pause", "resume", "pause"])
        self.assertEqual(self.source.key, before)
        self.assertFalse(self.target.dead)
        self.live.discard()
        self.assertTrue(self.target.dead)

    def test_wrong_version_or_changed_request_never_pauses_original(self):
        with self.assertRaises(ValueError):
            self.live.preview("v2")
        self.live.ready = iter([self.receipt, dict(self.receipt, version="v3")]).__next__
        with self.assertRaises(ValueError):
            self.live.preview("v1")
        self.assertTrue(self.target.dead)
        self.assertEqual(self.source.actions(), [])

    def test_different_camera_keeps_source_playing(self):
        self.target.key["sceneEntityId"] = "e_7"
        with self.assertRaises(ValueError):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), [])
        self.assertTrue(self.target.dead)

    def test_build_info_dirty_suffix_only_for_a_verified_changed_checkout(self):
        send = self.target.rpc
        def dirty(method, **params):
            data = send(method, **params)
            if method == "get_editor_state":
                data["buildCommit"] = "abcdef123-dirty"
            return data
        self.target.rpc = dirty
        self.receipt.update(sourceDigest="f" * 64)
        self.live.preview("v1")
        self.assertEqual(self.live.candidate.build, "abcdef123-dirty")

    def test_unrelated_build_or_unknown_suffix_never_enters_play(self):
        send = self.target.rpc
        for build in ("def987654-dirty", "abcdef123-dirty-dirty", "a", "abcdef123-dirty"):
            self.target.dead = False
            def stamp(method, **params):
                result = send(method, **params)
                if method == "get_editor_state":
                    result["buildCommit"] = build
                return result
            self.target.rpc = stamp
            with self.assertRaises(ValueError):
                self.live.preview("v1")
            self.assertEqual(self.target.actions(), [])

    def test_crash_recovery_restores_original_and_never_closes_it(self):
        self.live.preview("v1")
        self.target.dead = True
        self.live.recover()
        self.live.close()
        self.assertEqual(self.source.actions(), ["pause", "resume"])
        self.assertFalse(self.source.dead)
        self.assertEqual(self.live.active, "original")
        self.assertIsNone(self.live.candidate)

    def test_original_already_paused_stays_paused_through_close(self):
        self.source.mode = "paused"
        self.live.preview("v1")
        self.live.close()
        self.assertEqual(self.source.actions(), [])
        self.assertEqual(self.source.mode, "paused")

    def test_capture_waits_for_the_scene_and_renderer_to_be_ready(self):
        self.source.pending_frames = 3
        self.live.capture()
        self.assertEqual(self.source.pending_frames, 0)
        self.assertEqual(sum(m == "take_screenshot" for m, _ in self.source.calls), 1)

    def test_edit_while_copying_refuses_stale_preview(self):
        old = self.live.launch
        def launch(receipt, scene):
            self.source.revision += 1
            return old(receipt, scene)
        self.live.launch = launch
        with self.assertRaisesRegex(ValueError, "document changed"):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), [])
        self.assertTrue(self.target.dead)

    def test_do_not_resume_an_unrelated_session(self):
        self.live.preview("v1")
        self.source.epoch += 1
        with self.assertRaises(ValueError):
            self.live.switch("original")
        self.assertEqual(self.source.actions(), ["pause"])
        self.assertEqual(self.target.mode, "playing")
        self.source.epoch -= 1

    def test_failure_after_pause_returns_to_original(self):
        send = self.source.rpc

        def interrupted(method, **params):
            result = send(method, **params)
            if method == "set_play_mode" and params["action"] == "pause":
                self.target.dead = True
            return result

        self.source.rpc = interrupted
        with self.assertRaises((OSError, ValueError)):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), ["pause", "resume"])
        self.assertEqual(self.live.active, "original")

    def test_active_preview_cannot_be_discarded(self):
        self.live.preview("v1")
        with self.assertRaises(ValueError):
            self.live.discard()
        self.assertFalse(self.target.dead)

    def test_return_when_preview_left_play_does_not_restart_or_block(self):
        self.live.preview("v1")
        self.target.mode = "editing"
        self.live.switch("original")
        self.assertEqual(self.source.mode, "playing")
        self.assertEqual(self.target.mode, "editing")
        self.assertIn("preview", self.live.warning)

    def test_close_when_preview_changed_scene_leaves_original_playing(self):
        self.live.preview("v1")
        self.target.epoch += 1
        self.live.close()
        self.assertEqual(self.source.mode, "playing")
        self.assertTrue(self.target.dead)

    def test_preview_race_during_pause_is_not_promoted(self):
        send = self.source.rpc
        def change(method, **params):
            reply = send(method, **params)
            if method == "set_play_mode" and params["action"] == "pause":
                self.source.key.update(effectiveValue=91)
            return reply
        self.source.rpc = change
        with self.assertRaises(ValueError):
            self.live.preview("v1")
        self.assertEqual(self.source.mode, "playing")
        self.assertTrue(self.target.dead)


class GameplayTransferTests(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.source = Editor("/saved", 42, "playing")
        self.target = Editor("/preview", 81, "editing")
        self.saved = dict(schema=1, tick=1037, entities={"hero": {"body": {}}, "ball": {}}, untagged=2,
                          scripts=dict(available=True, systems=[{"data": "secret-state"}], skipped=3))
        self.writes = []
        self.reject = False
        for editor in (self.source, self.target):
            folder = tempfile.TemporaryDirectory()
            self.addCleanup(folder.cleanup)
            editor.project = Path(folder.name).resolve()
            (editor.project / "start.scene").write_bytes(b"same scene")
            editor.capability = dict(schema=1, world=editor.pid, epoch=9)
            editor.rpc = self.bridge(editor, editor.rpc)

    def attach(self):
        self.live = LivePreview(self.source, lambda: dict(version="v1", baseSha="abcdef1234"),
                                lambda *args: self.target)
        self.addCleanup(self.live.close)

    def bridge(self, editor, send):
        def rpc(method, **params):
            if method == "preview_gameplay":
                self.assertEqual(self.source.mode, "paused")
                self.assertEqual(self.target.mode, "paused")
                self.assertEqual(params["world"], editor.pid)
                self.assertEqual(params["epoch"], 9)
                self.assertEqual(params["scenePath"], str(editor.project / "start.scene"))
                if params["action"] == "capture":
                    self.assertIs(editor, self.source)
                    return copy.deepcopy(self.saved)
                self.assertIs(editor, self.target)
                self.writes.append(params["snapshot"])
                if self.reject:
                    raise RuntimeError("Script declined this version.")
                return dict(tick=self.saved["tick"], entities=2)
            result = send(method, **params)
            if method == "get_editor_state" and editor.mode != "editing":
                result["previewGameplay"] = editor.capability
            return result
        return rpc

    def test_reports_clip_switch_and_tag_counts_without_exposing_gameplay(self):
        self.saved.update(spawns={"ball": {"name": "secret spawn"}},
                          contacts=[{"a": "secret pair", "b": "ball"}])
        self.saved["entities"]["hero"].update(switches={"Collider": False, "Body": True},
                                             gameplayTags="secret-tag", clip={"incoming": {"guid": "secret-clip"}})
        self.saved["entities"]["ball"].update(switches={"Collider": False}, clip={"incoming": None})
        self.attach()
        self.live.preview("v1")
        transfer = self.live.summary()["transfer"]
        self.assertEqual((transfer["spawned"], transfer["contacts"]), (1, 1))
        self.assertEqual((transfer["clips"], transfer["tagSets"], transfer["disabledComponents"]), (1, 1, 2))
        self.assertNotIn("secret", repr(self.live.summary()))
        self.assertEqual(self.writes, [self.saved])

    def test_only_the_new_build_receives_state_once_and_panel_omits_contents(self):
        self.attach()
        self.live.preview("v1")
        self.live.switch("original")
        self.live.switch("preview")
        self.assertEqual(self.writes, [self.saved])
        details = self.live.summary()
        self.assertEqual(details["transfer"]["tick"], 1037)
        self.assertEqual(details["transfer"]["scripts"], 1)
        self.assertEqual(details["transfer"]["bodies"], 1)
        self.assertNotIn("secret-state", repr(details))
        self.live.switch("original")
        self.live.discard()
        self.assertIsNone(self.live.summary()["transfer"])

    def test_rejected_script_never_promotes_or_restarts_original(self):
        self.attach()
        self.reject = True
        with self.assertRaises(RuntimeError):
            self.live.preview("v1")
        self.assertTrue(self.target.dead)
        self.assertEqual(self.source.actions(), ["pause", "resume"])
        self.assertEqual(self.live.active, "original")
        self.assertIsNone(self.live.summary()["transfer"])

    def test_paused_original_results_in_paused_preview(self):
        self.source.mode = "paused"
        self.attach()
        self.live.preview("v1")
        self.assertEqual(self.target.mode, "paused")
        self.live.switch("original")
        self.assertEqual(self.source.actions(), [])

    def test_changed_scene_fails_before_pausing(self):
        self.attach()
        (self.target.project / "start.scene").write_bytes(b"other scene")
        with self.assertRaises(ValueError):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), [])

    def test_reentering_play_in_the_same_scene_invalidates_old_slot(self):
        self.attach()
        self.source.capability = dict(self.source.capability, epoch=10)
        with self.assertRaisesRegex(ValueError, "Play world changed"):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), [])
        self.assertEqual(self.writes, [])

    def test_worker_does_not_send_newer_state_to_a_legacy_reader(self):
        self.source.capability["extensions"] = ["platform", "disabled"]
        self.attach()
        with self.assertRaisesRegex(ValueError, "gameplay format"):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), [])

    def test_new_source_cannot_silently_downgrade(self):
        self.target.capability = None
        self.attach()
        with self.assertRaises(ValueError):
            self.live.preview("v1")
        self.assertEqual(self.source.actions(), [])
