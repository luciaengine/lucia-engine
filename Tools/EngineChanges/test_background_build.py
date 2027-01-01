"""Exercise the detached worker with tiny Git worktrees and a stand-in for CMake."""

import ctypes
import errno
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

import background_build as worker
import test_prepare_engine_change as fixture

WORKER = Path(__file__).with_name("background_build.py")

CMAKE = """#!/bin/sh
set -eu
echo "$@"
[ "$1" = "--build" ] || exit 0
echo '[1/2] Compiling Editor'
cat panel.css > ../input
while test -e ../hold; do sleep 0.1; done
if test -e ../fail; then exit 6; fi
out=build/macos-arm64-ninja/bin/DebugFast/Apps/Editor/Editor.app/Contents/MacOS
mkdir -p "$out"
cp ../input "$out/Editor"
chmod +x "$out/Editor"
echo '[2/2] Linking Editor'
"""


class BundleCloneTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name).resolve()
        self.app, self.copy = root / "Prior.app", root / "Editor.app"
        self.app.mkdir()
        (self.app / "resource").write_text("first")

    @unittest.skipUnless(platform.system() == "Darwin", "Local macOS clone support")
    def test_native_snapshot_preserves_relative_links_and_isolates_writes(self):
        (self.app / "alias").symlink_to("resource")
        if not worker.clone_bundle(self.app, self.copy):
            self.skipTest("Volume lacks native directory clones")
        self.assertEqual(os.readlink(self.copy / "alias"), "resource")
        self.assertFalse((self.app / "resource").samefile(self.copy / "resource"))
        (self.copy / "resource").write_text("second")
        self.assertEqual((self.app / "alias").read_text(), "first")
        self.assertEqual((self.copy / "alias").read_text(), "second")

    def test_publication_falls_back_to_copy_and_rechecks_sources(self):
        binary = self.app / worker.EXECUTABLE
        binary.parent.mkdir(parents=True)
        binary.write_bytes(b"editor")
        binary.chmod(0o755)
        job = Mock(folder=self.app.parent, request={})

        def copy(state, command):
            self.assertEqual(state, "packaging")
            self.assertEqual(command[:3], ["/bin/cp", "-cR", str(self.app)])
            shutil.copytree(self.app, command[-1])

        job.run.side_effect = copy
        with patch("editor_process._clonefile", None):
            receipt = worker.Worker.publish(job, "example", self.app)
        job.run.assert_called_once()
        job.check_source.assert_called_once_with("example")
        self.assertEqual((Path(receipt["editorApp"]) / "resource").read_text(), "first")

    def test_stop_during_snapshot_discards_the_candidate(self):
        job = Mock(folder=self.app.parent, request={})
        job.check_stop.side_effect = [None, worker.Stopped]
        with patch("background_build.clone_bundle", side_effect=shutil.copytree) as copy:
            with self.assertRaises(worker.Stopped):
                worker.Worker.publish(job, "example", self.app)
        self.assertFalse(copy.call_args.args[1].exists())
        self.assertEqual(list((job.folder / "versions").iterdir()), [])
        job.check_source.assert_not_called()

    def test_copy_fallback_requires_an_unsupported_clone_and_clean_destination(self):
        def error(*args):
            ctypes.set_errno(errno.EXDEV)
            return -1

        with patch("editor_process._clonefile", side_effect=error):
            self.assertFalse(worker.clone_bundle(self.app, self.copy))
            self.copy.touch()
            with self.assertRaises(OSError):
                worker.clone_bundle(self.app, self.copy)
        self.copy.unlink()
        with patch("editor_process._clonefile", return_value=-1):
            ctypes.set_errno(errno.EIO)
            with self.assertRaises(OSError):
                worker.clone_bundle(self.app, self.copy)
        with patch("editor_process._clonefile", None):
            self.assertFalse(worker.clone_bundle(self.app, self.copy))


@unittest.skipUnless(platform.system() == "Darwin" and platform.machine() == "arm64", "Apple Silicon only")
class BuildTests(unittest.TestCase):
    def setUp(self):
        self.case = fixture.EngineChangeTests()
        self.case.setUp()
        self.addCleanup(self.case.doCleanups)
        self.addCleanup(self.case.tearDown)
        self.case.append()
        self.checkout = Path(self.case.invoke()["checkout"])
        self.lane = self.checkout.parent
        self.source = self.checkout / "panel.css"
        fake = self.case.root / "cmake"
        fake.write_text(CMAKE)
        fake.chmod(0o755)
        self.env = dict(os.environ, PATH=str(self.case.root) + os.pathsep + os.environ["PATH"])
        self.command = [sys.executable, "-B", str(WORKER), "--project", str(self.case.project),
                        "--engine", str(self.case.engine), "--workspace", str(self.case.workspace),
                        "--intent-id", "request1"]

    def invoke(self, *args, fail=False):
        result = subprocess.run(self.command + list(args), capture_output=True, env=self.env, text=True, timeout=10)
        self.assertEqual(result.returncode, 2 if fail else 0, result.stderr)
        return json.loads(result.stderr if fail else result.stdout)

    def wait(self, state, previous=None):
        deadline = time.monotonic() + 35
        while time.monotonic() < deadline:
            status = self.invoke("status")
            if state not in ("failed", "stopped") and status["state"] == "failed":
                self.fail(f"Build failed: {status}, {self.invoke('log')['tail']}")
            if state == "building" and not status.get("progress"):
                time.sleep(0.1)
                continue
            if status["state"] == state and (not previous or previous != status.get("version")):
                return status
            time.sleep(0.1)
        self.fail(f"Expected {state}, got {status}")

    def stop(self):
        self.invoke("stop")
        self.wait("stopped")

    def test_watch_keeps_published_apps_separate_and_coalesces_edits(self):
        self.assertEqual(self.invoke("status")["state"], "idle")
        self.invoke("start", "--watch")
        self.addCleanup(self.stop)
        first = self.wait("ready")
        app = Path(first["editorApp"])
        self.assertEqual(app, self.lane / "versions" / first["version"] / "Editor.app")
        self.assertTrue((app.parent / "version.json").is_file())
        self.assertIn("-j 2" if first["lowPriority"] else "-j 1", self.invoke("log")["tail"])
        self.source.write_text("changed")
        self.source.write_text("again")
        second = self.wait("ready", first["version"])
        self.assertNotEqual(first["buildId"], second["buildId"])
        self.assertGreater(second["buildSeconds"], 0)
        self.assertEqual((app / "Contents/MacOS/Editor").read_text(), "before\n")
        self.assertEqual((Path(second["editorApp"]) / "Contents/MacOS/Editor").read_text(), "again")
        (self.lane / "fail").touch()
        self.source.write_text("broken")
        self.assertIn("6", self.wait("failed")["error"])
        self.assertEqual(len(list((self.lane / "versions").iterdir())), 2)

    def test_stop_running_job_and_block_competing_writer(self):
        (self.lane / "hold").touch()
        self.invoke("start", "--jobs", "1")
        self.addCleanup(self.stop)
        self.assertEqual(self.wait("building")["progress"], {"done": 1, "total": 2})
        self.assertIn("running", self.invoke("start", fail=True)["error"])
        self.assertEqual(self.invoke("status", "--target", "web")["state"], "busy")
        self.invoke("stop", "--target", "web", fail=True)
        self.assertEqual(self.invoke("status")["state"], "building")
        self.stop()
        self.assertFalse((self.lane / "versions").exists())

    @unittest.skipUnless(shutil.which("node"), "Node is optional for filesystem notifications")
    def test_idle_watcher_does_not_scan_repository_or_lose_ready_build_on_stop(self):
        scans = self.lane / "scans"
        git = self.case.root / "git"
        git.write_text("#!/bin/sh\ncase \" $* \" in *' status '*) echo scan >> '" +
                       str(scans) + "';; esac\nexec /usr/bin/git \"$@\"\n")
        git.chmod(0o755)
        self.invoke("start", "--watch")
        self.addCleanup(self.invoke, "stop")
        first = self.wait("ready")
        count = scans.read_bytes()
        (self.checkout / "build" / "output").write_text("ignore")
        time.sleep(2)
        self.assertEqual(count, scans.read_bytes())
        self.invoke("stop")
        for _ in range(50):
            current = self.invoke("status")
            if not current["running"]:
                break
            time.sleep(.1)
        self.assertFalse(current["running"])
        self.assertEqual(current["version"], first["version"])
        self.assertEqual(current["state"], "ready")
        self.assertIsNone(self.invoke("status", "--target", "web")["version"])
        self.invoke("start", "--watch")
        self.assertEqual(self.wait("ready")["version"], first["version"])
        self.assertEqual(len(list((self.lane / "versions").iterdir())), 1)
        self.invoke("stop")
        for _ in range(50):
            if not self.invoke("status")["running"]:
                break
            time.sleep(.1)

    def test_edit_during_build_does_not_publish_stale_app(self):
        hold = self.lane / "hold"
        hold.touch()
        self.invoke("start")
        self.wait("building")
        self.source.write_text("newer")
        hold.unlink()
        self.wait("stale")
        self.assertFalse((self.lane / "versions").exists())

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "CMake and Ninja required")
    def test_warm_native_bundle_and_handoff_checks(self):
        self.env = os.environ.copy()
        self.env.pop("VCPKG_ROOT", None)
        args = SimpleNamespace(engine=self.case.engine, project=self.case.project, workspace=self.case.workspace,
                               intent_id="request1")
        preset = dict(name=worker.PRESET, generator="Ninja", binaryDir="build/" + worker.PRESET,
                      cacheVariables=dict(CMAKE_BUILD_TYPE="DebugFast"))
        (self.checkout / "CMakePresets.json").write_text(json.dumps(dict(version=3, configurePresets=[preset],
            buildPresets=[dict(name=worker.PRESET, configurePreset=worker.PRESET)])))
        (self.checkout / "CMakeLists.txt").write_text("""cmake_minimum_required(VERSION 3.25)
project(Tiny C)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/DebugFast/Apps/Editor")
add_executable(Editor MACOSX_BUNDLE tiny.c)
""")
        source = self.checkout / "tiny.c"
        source.write_text("int main(void) { return 0; }")
        self.invoke("start")
        first = self.wait("ready")
        self.assertEqual(worker.ready_version(args)["version"], first["version"])
        source.write_text("int main(void) { return 1; }")
        with self.assertRaises(ValueError):
            worker.ready_version(args)
        self.invoke("start")
        second = self.wait("ready", first["version"])
        self.assertNotEqual(first["editorSha256"], second["editorSha256"])
        app = Path(second["editorApp"])
        (app / worker.EXECUTABLE).write_bytes(b"changed")
        with self.assertRaises(ValueError):
            worker.ready_version(args)
        self.case.append(decision="rejected", active=False)
        self.assertEqual(self.invoke("status")["state"], "stale")

    def test_refuse_redirected_output_and_tampered_receipt_or_approval(self):
        out = self.checkout / "build"
        out.symlink_to(self.case.engine, target_is_directory=True)
        self.invoke("start", fail=True)
        out.unlink()
        receipt = self.lane / "request.json"
        original = receipt.read_bytes()
        receipt.write_text(json.dumps(dict(json.loads(original), checkout=str(self.case.engine))))
        self.invoke("start", fail=True)
        receipt.write_bytes(original)
        self.case.append(active=False, decision="rejected")
        self.invoke("start", fail=True)
        self.assertFalse((self.lane / "input").exists())
