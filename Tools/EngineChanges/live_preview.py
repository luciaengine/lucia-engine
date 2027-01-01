"""Reversible Play previews. The original process always owns its live world."""

import hashlib
import math
import re
import time
import uuid
from pathlib import Path

from prepare_engine_change import require


def wait_for(read, accept, message, seconds=10):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        try:
            result = read()
            if accept(result):
                return result
        except ConnectionRefusedError:
            pass
        time.sleep(0.15)
    raise TimeoutError(message)


def state(editor):
    return editor.rpc("get_editor_state")


def matches_build(stamp, receipt):
    # WriteBuildCommit.cmake marks tracked edits. The worker verifies the
    # exact checkout digest and executable separately from this short ID.
    parts = re.fullmatch(r"([0-9a-f]{7,40})(-dirty)?", stamp or "")
    base = receipt["baseSha"]
    if not parts or not base.startswith(parts[1]):
        return False
    if not parts[2]:
        return True
    digest = receipt.get("sourceDigest", "")
    return bool(re.fullmatch(r"[0-9a-f]{64}", digest)) and digest != hashlib.sha256(base.encode()).hexdigest()


def session(editor):
    return editor.rpc("creator_session_status")


def ready_frame(editor):
    def settled(current):
        return (current["sceneLoad"]["readyToShow"] and not current.get("pendingMaterialTextureBinds")
                and not current.get("pendingMaterialTextures"))

    return wait_for(lambda: state(editor), settled, "Waiting on the scene, shaders or materials.", 45)


def lens(editor):
    data = editor.rpc("creator_list_tuning_keys", category="camera")
    keys = [key for key in data["keys"] if key["keyId"] == "game.camera.fovY"]
    require(len(keys) <= 1, "Choose one active camera in Game View.")
    return data, keys[0] if keys else None


def binding(data, key):
    return dict(keyId=key["keyId"], bindingId=key["bindingId"], projectSessionEpoch=data["projectSessionEpoch"])


def apply_lens(editor, source):
    def read():
        data, key = wait_for(lambda: lens(editor), lambda pair: pair[1],
                             "The preview needs an active Game View with the same camera.")
        require(source.get("sceneEntityId") and key.get("sceneEntityId") == source["sceneEntityId"]
                and key["componentName"] == "Camera" and key["propertyPath"] == "FovY",
                "The saved camera does not match the live camera.")
        return data, key

    data, key = read()
    if source["editorCustomized"]:
        editor.rpc("creator_customize_editor", action="preview", label=source["label"],
                   step=source["step"], **binding(data, key))
        data, key = read()
        require(key["editorCustomized"] and key["label"] == source["label"] and key["step"] == source["step"],
                "The candidate cannot reproduce these camera controls.")

    # Bindings, runtime entities and document revisions are local to each editor.
    angle = source["effectiveValue"]
    changed = angle != key["effectiveValue"]
    if changed:
        reply = editor.rpc("creator_apply_edit_command", operationId="preview-" + uuid.uuid4().hex,
                           targetEntityId=key["targetEntityId"], componentName="Camera", typedPatch={"FovY": angle},
                           expectedDocumentRevision=data["expectedDocumentRevision"], **binding(data, key))
        require(reply["liveApplied"] and reply["effectiveValue"] == angle, "Preview changed the requested angle.")

    def confirmed(view):
        return (view.get("sceneEntityId") == key["sceneEntityId"]
                and (not changed or (view.get("declarationConfirmed") and view.get("bindingId") == key["bindingId"]))
                and math.isclose(view.get("declaredVerticalDegrees") or 0, angle, abs_tol=.001))

    wait_for(lambda: session(editor).get("gameView") or {}, confirmed, "Preview camera was not confirmed.")


def scene_digest(path):
    digest = hashlib.sha256()
    with path.open("rb") as scene:
        for chunk in iter(lambda: scene.read(256 * 1024), b""):
            digest.update(chunk)
    return digest.digest()


def transfer_gameplay(source, target):
    # No state is written to the project, panel, worker receipt or agent logs.
    # A refused restore invalidates the entire disposable child.
    snapshot = source.gameplay("capture")
    require(snapshot.get("schema") == 1 and isinstance(snapshot.get("entities"), dict),
            "This gameplay format is incompatible.")
    rows = snapshot["entities"]
    scripts = snapshot["scripts"]
    result = target.gameplay("restore", snapshot=snapshot)
    require(result.get("tick") == snapshot["tick"] and result.get("entities") == len(rows),
            "The preview did not confirm the same simulation tick and scene.")
    return dict(tick=snapshot["tick"], entities=len(rows), untagged=snapshot["untagged"],
                spawned=len(snapshot.get("spawns", {})), contacts=len(snapshot.get("contacts", [])),
                bodies=sum("body" in row for row in rows.values()),
                characters=sum("character" in row for row in rows.values()),
                clips=sum(bool(row.get("clip", {}).get("incoming")) for row in rows.values()),
                tagSets=sum(bool(row.get("gameplayTags")) for row in rows.values()),
                disabledComponents=sum(value is False for row in rows.values()
                                       for value in row.get("switches", {}).values()),
                scripts=len(scripts["systems"]), skipped=scripts["skipped"], managed=scripts["available"])


class Slot:
    """One editor instance, pinned to its initial project, scene and creator session."""

    def __init__(self, editor, version=None):
        self.editor = editor
        self.version = version
        self.image = None
        self.epoch = session(editor)["epoch"]
        initial = state(editor)
        self.build = initial["buildCommit"]
        self.scene = Path(initial["scenePath"]).relative_to(editor.project)
        self.game = initial.get("previewGameplay")
        self.digest = scene_digest(editor.project / self.scene) if self.game else None
        self.mode = self.check()

    def gameplay(self, action, **params):
        return self.editor.rpc("preview_gameplay", action=action, scenePath=str(self.editor.project / self.scene),
                               world=self.game["world"], epoch=self.game["epoch"], **params)

    def check(self, current=None):
        current = current or state(self.editor)
        status = session(self.editor)
        require(not self.game or current.get("previewGameplay") == self.game,
                "The Play world changed. Reconnect to preview this session.")
        require(current["pid"] == self.editor.pid and current["buildCommit"] == self.build
                and Path(status["boundProjectRoot"]).resolve() == self.editor.project
                and status["epoch"] == self.epoch and Path(current["scenePath"]) == self.editor.project / self.scene,
                "The editor project, scene or session changed.")
        require(current["playMode"] in ("paused", "playing") and not current["modal"]["open"]
                and not current.get("sceneDegraded") and not current.get("sceneLoadError"),
                "Close any dialog and keep Play running in the saved scene.")
        return current["playMode"]

    def set_mode(self, mode, current=None):
        if (current or self.check()) != mode:
            result = self.editor.rpc("set_play_mode", action="pause" if mode == "paused" else "resume")
            if result.get("playMode") != mode:
                wait_for(lambda: state(self.editor), lambda s: s["playMode"] == mode, "Play did not switch modes.")

    def capture(self):
        self.check(ready_frame(self.editor))
        shot = self.editor.rpc("take_screenshot", target="panel", panelId="GameView")
        png = shot.get("pngBase64", "")
        require(shot.get("method") == "rendergraph" and not shot.get("pendingMaterialTextureBinds")
                and png.startswith("iVBORw0KGgo") and len(png) <= 24 << 20,
                "Show Game View to capture it using the renderer.")
        self.image = "data:image/png;base64," + png

    def summary(self):
        return dict(buildCommit=self.build, version=self.version, image=self.image)


class LivePreview:
    def __init__(self, original, ready, launch):
        self.original = Slot(original)
        self.ready = ready
        self.launch = launch
        self.candidate = None
        self.active = "original"
        self.warning = None
        self.transfer = None

    def summary(self):
        return dict(active=self.active, original=self.original.summary(),
                    supportsGameplay=bool(self.original.game), transfer=self.transfer,
                    preview=self.candidate.summary() if self.candidate else None)

    def capture(self):
        (self.original if self.active == "original" else self.candidate).capture()

    def preview(self, version):
        require(not self.candidate, "Return and discard the parked preview before trying another build.")
        receipt = self.ready()
        require(receipt["version"] == version, "A newer build is available. Review it first.")
        self.original.check()
        source = self.original.editor
        revision = session(source)["pointers"]["documentRevision"]
        editor = self.launch(receipt, str(self.original.scene))
        try:
            initial = wait_for(lambda: state(editor), lambda s: s.get("scenePath") and s["playMode"] == "editing",
                               "The new editor did not open the saved scene.", 100)
            require(matches_build(initial["buildCommit"], receipt)
                    and Path(initial["scenePath"]) == editor.project / self.original.scene
                    and not initial.get("sceneDegraded") and not initial.get("sceneLoadError"),
                    "Preview build or scene mismatch.")
            editor.rpc("set_play_mode", action="enter", preservePending=True)
            wait_for(lambda: state(editor), lambda s: s["playMode"] == "playing", "Preview could not enter Play.", 60)
            target = Slot(editor, version)
            if self.original.game:
                require(self.original.game.get("schema") == 1 and target.game and target.game.get("schema") == 1
                        and set(self.original.game.get("extensions", ())) <= set(target.game.get("extensions", ())),
                        "Use a preview build that supports this gameplay format.")
                require(self.original.digest == target.digest == scene_digest(source.project / self.original.scene),
                        "The saved scene changed. Reopen it before transferring gameplay.")
            before = lens(source)
            require(before[0]["expectedDocumentRevision"] == revision, "The document changed during startup.")
            require(not (session(source).get("gameView") or {}).get("previewActive"),
                    "Finish the camera gesture before switching.")
            if before[1]:
                apply_lens(editor, before[1])
            target.check(ready_frame(editor))

            # Expensive work finishes before the original pauses. Capture failure
            # (for example a hidden Game View) need not prevent a reversible switch.
            for slot in ((self.original,) if self.original.game else (self.original, target)):
                try:
                    slot.capture()
                except (OSError, RuntimeError, ValueError):
                    slot.image = None
            require(self.ready() == receipt, "The request or build changed while the preview loaded.")
            data, key = lens(source)
            require(before[1] == key and before[0]["expectedDocumentRevision"] == data["expectedDocumentRevision"]
                    and not (session(source).get("gameView") or {}).get("previewActive"),
                    "Camera or document changed during preview. Try again.")
            self.candidate = target
            self.switch("preview", expected=before)
        except Exception:
            self.candidate = None
            editor.close()
            raise
        # The preview must show the restored scene rather than its warmup frame.
        if self.transfer:
            try:
                target.capture()
            except (OSError, RuntimeError, ValueError):
                target.image = None

    def switch(self, destination, expected=None):
        require(self.candidate and destination in ("original", "preview") and destination != self.active,
                "That version cannot be resumed.")
        self.warning = None
        if destination == "original":
            # Never make recovery depend on a working preview. Its Play mode
            # may have ended, or its scene or editor may no longer exist.
            self.original.set_mode(self.original.mode)
            self.active = "original"
            if not self.candidate.editor.exited():
                try:
                    self.candidate.mode = self.candidate.check()
                    self.candidate.set_mode("paused", self.candidate.mode)
                except Exception:
                    self.warning = "Original restored. Check the preview window before discarding it."
            return

        fresh = expected is not None and self.original.game
        mode = self.candidate.check()
        if fresh:
            self.candidate.set_mode("paused", mode)
        self.original.mode = self.original.check()
        try:
            self.original.set_mode("paused", self.original.mode)
            if expected:
                data, key = lens(self.original.editor)
                require(expected[1] == key and expected[0]["expectedDocumentRevision"] == data["expectedDocumentRevision"],
                        "A new edit arrived while pausing. Try again.")
            if fresh:
                self.transfer = transfer_gameplay(self.original, self.candidate)
                self.candidate.mode = self.original.mode
            self.candidate.set_mode(self.candidate.mode)
        except Exception:
            if fresh:
                self.transfer = None
            self.original.set_mode(self.original.mode)
            raise
        self.active = "preview"

    def recover(self):
        if self.candidate and self.candidate.editor.exited():
            if self.active == "preview":
                self.switch("original")
            self.discard()
            return True
        return False

    def discard(self):
        require(self.active == "original" and self.candidate is not None, "Return to the original first.")
        self.candidate.editor.close()
        self.candidate = None
        self.transfer = None

    def close(self):
        if self.active == "preview":
            self.switch("original")
        if self.candidate:
            self.discard()
