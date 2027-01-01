"""Exercise UI rebuilds in a detached watcher with real native bundles and signatures."""

import json
import platform
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace

import background_build as worker
from prepare_engine_change import git, prepare
from ui_build import bundle_target, replacements

STYLE = "Apps/Editor/Assets/UI/panels/Game.css"
SHARED = "Engine/Modules/UI/Assets/UI/controls/Field.uxml"
PACKAGE = "Packages/ai-assistant/Assets/Editor/UI/Inspector.uxml"
STAGED = "Contents/Resources/Assets/UI/panels/Game.css"
UI_FILES = {
    STYLE: STAGED,
    SHARED: "Contents/Resources/Assets/UI/controls/Field.uxml",
    PACKAGE: "Contents/Resources/" + PACKAGE,
}


class UiSelectionTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.sheet = self.root / STYLE
        self.sheet.parent.mkdir(parents=True)
        self.sheet.write_text("changed")
        self.entry = (" M", self.sheet.stat().st_mode, worker.file_hash(self.sheet))

    def test_package_destination_uses_the_verified_bundle_layout(self):
        path = Path(PACKAGE)
        with self.assertRaises(ValueError):
            bundle_target(self.root, path)
        (self.root / "Contents/MacOS/Packages").mkdir(parents=True)
        self.assertEqual(bundle_target(self.root, path), Path("Contents/MacOS") / path)
        (self.root / "Contents/Resources/Packages").mkdir(parents=True)
        with self.assertRaises(ValueError):
            bundle_target(self.root, path)

    def test_only_tracked_edits_can_reuse_a_native_binary(self):
        self.assertEqual(replacements(self.root, {}, {STYLE: self.entry}), {Path(STAGED): b"changed"})
        for status in ("??", " D", "A ", "AM", "R ", " T", "UU"):
            with self.subTest(status=status):
                self.assertFalse(replacements(self.root, {}, {STYLE: (status, *self.entry[1:])}))
        self.assertFalse(replacements(self.root, {STYLE: self.entry}, {}))
        self.sheet.write_text("edited again")
        self.assertFalse(replacements(self.root, {}, {STYLE: self.entry}))

    def test_ambiguous_mirror_and_linked_resources_use_the_standard_build(self):
        other = self.root / "Engine/Modules/UI/Assets/UI/panels/Game.css"
        other.parent.mkdir(parents=True)
        other.write_text("changed")
        self.assertFalse(replacements(self.root, {}, {STYLE: self.entry}))
        dest = self.root / "outside"
        other.rename(dest)
        self.sheet.unlink()
        self.sheet.symlink_to(dest)
        self.assertFalse(replacements(self.root, {}, {STYLE: self.entry}))

    def test_only_the_delta_since_the_verified_app_needs_to_be_ui(self):
        baseline = {"Apps/Editor/main.cpp": self.entry}
        changed = {**baseline, STYLE: self.entry}
        self.assertEqual(replacements(self.root, baseline, changed), {Path(STAGED): b"changed"})
        self.assertFalse(replacements(self.root, {}, changed))
        self.assertFalse(replacements(self.root, baseline, {STYLE: self.entry}))


@unittest.skipUnless(platform.system() == "Darwin" and platform.machine() == "arm64"
                     and shutil.which("cmake") and shutil.which("ninja"), "Apple Silicon with CMake and Ninja")
class SignedUiBuildTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        base = Path(temp.name).resolve()
        source, project = base / "Engine", base / "Game"
        source.mkdir()
        git(source, "init", "-q")
        (source / "tiny.c").write_text("int main(void) {return 0;}")
        (source / ".gitignore").write_text("/build/\n")
        preset = dict(name=worker.PRESET, generator="Ninja", cacheVariables=dict(CMAKE_BUILD_TYPE="DebugFast"))
        (source / "CMakePresets.json").write_text(json.dumps(dict(version=3, configurePresets=[preset])))
        stage = []
        for name, target in UI_FILES.items():
            path = source / name
            path.parent.mkdir(parents=True)
            path.write_text("before")
            stage.append('COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:Editor>/' +
                         str(Path(target).parent) + '"')
            stage.append('COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/' + name +
                         '" "$<TARGET_BUNDLE_DIR:Editor>/' + target + '"')
        inputs = ";".join("${CMAKE_SOURCE_DIR}/" + name for name in UI_FILES)
        template = """cmake_minimum_required(VERSION 3.25)
project(Editor C)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/DebugFast/Apps/Editor")
add_executable(Editor MACOSX_BUNDLE tiny.c)
set_target_properties(Editor PROPERTIES MACOSX_BUNDLE_GUI_IDENTIFIER com.luciaengine.editor
    LINK_DEPENDS "@INPUTS@")
add_custom_command(TARGET Editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_BINARY_DIR}/staged"
    @STAGE@
    COMMAND /usr/bin/codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:Editor>"
    VERBATIM)
"""
        script = template.replace("@INPUTS@", inputs).replace("@STAGE@", "\n    ".join(stage))
        (source / "CMakeLists.txt").write_text(script)
        git(source, "add", ".")
        git(source, "-c", "user.name=Test", "-c", "user.email=test@example.invalid",
            "-c", "commit.gpgsign=false", "commit", "-qm", "base")
        journal = project / ".lucia/creator-session/session.jsonl"
        journal.parent.mkdir(parents=True)
        intent = dict(intentId="layout", decision="accepted", active=True, kind="editor_ui", summary="Edit the panel",
                      acceptanceCriteria=["Keep Play active"], createdAtRevision=2)
        journal.write_text(json.dumps(dict(type="intent", intent=intent)) + "\n")
        self.args = SimpleNamespace(engine=source, workspace=base / "Requests", project=project,
                                    intent_id="layout", patch=None, target="native")
        self.root = Path(prepare(self.args)["checkout"])
        self.marker = self.root / "build" / worker.PRESET / "staged"
        self.command = [sys.executable, "-B", worker.__file__, "--project", str(project), "--engine", str(source),
                        "--workspace", str(self.args.workspace), "--intent-id", self.args.intent_id]
        subprocess.run(self.command + ["start", "--watch"], stdout=subprocess.DEVNULL, check=True)
        self.addCleanup(self.stop)

    def stop(self):
        subprocess.run(self.command + ["stop"], stdout=subprocess.DEVNULL, check=True)
        for _ in range(120):
            if not worker.status(self.args)["running"]:
                return
            time.sleep(.05)
        self.fail("Watcher still running")

    def ready(self, prior=None, building=None):
        for _ in range(400):
            value = worker.status(self.args)
            if building is not None and value["state"] in ("building", "packaging"):
                building.add(value["buildId"])
            if value["state"] == "failed":
                self.fail(str(value) + worker.tail(self.root.parent / "build.log"))
            if value["state"] == "ready" and (not prior or value["version"] != prior["version"]):
                self.assertEqual(worker.ready_version(self.args)["version"], value["version"])
                subprocess.run(["/usr/bin/codesign", "--verify", "--strict", value["editorApp"]], check=True)
                return value
            time.sleep(.1)
        self.fail("Timed out waiting for a published version")

    def test_watcher_stages_only_edited_ui_in_a_new_signed_app(self):
        first = self.ready()
        original = Path(first["editorApp"])
        self.marker.unlink()
        for name in UI_FILES:
            (self.root / name).write_text("after")
        updated = self.ready(first)
        self.assertFalse(self.marker.exists(), "A UI-only edit invoked CMake")
        self.assertEqual(updated["buildKind"], "ui")
        self.assertGreater(updated["buildSeconds"], 0)
        self.assertNotEqual(first["buildId"], updated["buildId"])
        for target in UI_FILES.values():
            self.assertEqual((Path(updated["editorApp"]) / target).read_text(), "after")
            self.assertEqual((original / target).read_text(), "before")
        # A restarted watcher may use a verified receipt when the sources still match.
        self.stop()
        subprocess.run(self.command + ["start", "--watch"], stdout=subprocess.DEVNULL, check=True)
        self.assertEqual(self.ready()["version"], updated["version"])
        (self.root / STYLE).write_text("before")
        restored = self.ready(updated)
        self.assertEqual(restored["buildKind"], "ui")
        self.assertEqual((Path(restored["editorApp"]) / STAGED).read_text(), "before")
        self.assertEqual((Path(updated["editorApp"]) / STAGED).read_text(), "after")
        self.assertFalse(self.marker.exists())
        (self.root / "tiny.c").write_text("int main(void) {return 1;}")
        (self.root / STYLE).write_text("mixed")
        mixed = self.ready(restored)
        self.assertEqual(mixed["buildKind"], "native")
        self.assertTrue(self.marker.exists())
        self.assertEqual((Path(mixed["editorApp"]) / STAGED).read_text(), "mixed")

    def test_tampering_with_a_prior_version_forces_a_normal_build(self):
        first = self.ready()
        self.marker.unlink()
        (Path(first["editorApp"]) / STAGED).write_text("unexpected content")
        (self.root / SHARED).write_text("change")
        ids = set()
        next_build = self.ready(first, ids)
        self.assertEqual(ids, {next_build["buildId"]}, "The native fallback must keep the original timer")
        self.assertTrue(self.marker.exists())
        self.assertEqual(next_build["buildKind"], "native")
        self.assertEqual((Path(next_build["editorApp"]) / STAGED).read_text(), "before")
