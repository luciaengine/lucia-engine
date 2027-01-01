"""Use the managed Web Editor's own staging fixture without invoking its compiler."""

import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, call, patch

import web_build

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Web"))
from test_stage_web_editor import WriteBuild, kRevision


class WebBuildTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        lane = Path(temp.name).resolve()
        root = lane / "checkout"
        self.output = root / "build" / "wasm-release"
        WriteBuild(self.output / "bin")
        self.request = dict(checkout=str(root), baseSha=kRevision, intentId="editor-ui")
        self.worker = SimpleNamespace(folder=lane, root=root, request=self.request, args=SimpleNamespace(jobs=2),
                                      run=Mock(), record=Mock(), check_source=Mock())
        self.cache = self.output / "CMakeCache.txt"
        self.settings = f"""CMAKE_HOME_DIRECTORY:INTERNAL={root}
CMAKE_CACHEFILE_DIR:INTERNAL={self.output}
CMAKE_GENERATOR:INTERNAL=Ninja
CMAKE_BUILD_TYPE:STRING=Release
VCPKG_TARGET_TRIPLET:STRING=wasm32-emscripten
GE_WASM:BOOL=ON
GE_WASM_SINGLE_THREAD:BOOL=OFF
GE_WEB_MANAGED_EDITOR:BOOL=ON
"""
        self.cache.write_text(self.settings)
        (self.output / "build.ninja").write_text("build WebEditor: phony bin/WebEditor.html\n")
        self.digest = "a" * 64

    def publish(self):
        web_build.build(self.worker, self.digest)
        self.worker.run.assert_called_once_with("building", ["cmake", "--build", str(self.output),
                                                             "--target", "WebEditor", "-j", "2"])
        status = self.worker.record.call_args
        self.assertEqual(status.args, ("ready",))
        self.version = status.kwargs["version"]
        site = self.worker.folder / "versions" / self.version / "site"
        self.assertEqual(status.kwargs["target"], "web")
        self.assertEqual(status.kwargs["webRoot"], str(site))
        self.assertEqual(web_build.verify(self.request, self.version, self.digest), status.kwargs)
        return site

    def test_weekly_editor_output_takes_precedence_over_player_preset(self):
        preset = self.output
        self.output = preset.with_name("web-editor")
        preset.rename(self.output)
        (self.output / "CMakeCache.txt").write_text(self.settings.replace(str(preset), str(self.output)))
        preset.mkdir()
        self.cache.write_text(self.settings.replace("GE_WEB_MANAGED_EDITOR:BOOL=ON", "GE_WEB_MANAGED_EDITOR:BOOL=OFF"))
        self.publish()

    def test_reject_linked_weekly_editor_output_instead_of_building_another_target(self):
        self.output.with_name("web-editor").symlink_to(self.output, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, "Unexpected link"):
            web_build.build(self.worker, self.digest)
        self.worker.run.assert_not_called()

    def test_stage_hashes_each_asset_once_and_verification_rereads_it(self):
        with patch.object(web_build.stage, "FileDigest", wraps=web_build.stage.FileDigest) as hashed:
            web_build.build(self.worker, self.digest)
            status = self.worker.record.call_args.kwargs
            site = Path(status["webRoot"])
            count = sum(path.is_file() for path in site.rglob("*"))
            self.assertEqual(hashed.call_count, count)
            self.assertEqual(web_build.verify(self.request, status["version"], self.digest), status)
            self.assertEqual(hashed.call_count, count * 2)

    def test_refuse_same_size_replacement_after_fingerprinting(self):
        stage = web_build.stage.Stage

        def replace(binary, site, base, **kwargs):
            folder = stage(binary, site, base, **kwargs)
            target = site / folder / "_framework/App.abc.wasm"
            replacement = target.with_name("swap")
            replacement.write_bytes(b"oops")
            replacement.replace(target)
            return folder

        with patch.object(web_build.stage, "Stage", side_effect=replace):
            with self.assertRaisesRegex(ValueError, "changed during staging"):
                web_build.build(self.worker, self.digest)
        self.assertFalse((self.worker.folder / "versions").exists())

    def test_copy_fallback_preserves_the_bundle_and_omits_empty_directories(self):
        binary = self.output / "bin"
        fast = self.worker.folder / "first"
        copy = self.worker.folder / "second"
        expected = web_build._stage(binary, fast, kRevision)
        (binary / "_framework/empty").mkdir()
        with patch.object(web_build, "clone_bundle") as clone:
            self.assertEqual(web_build._stage(binary, copy, kRevision), expected)
            clone.assert_not_called()
        self.assertEqual(web_build._digest(copy), expected)
        (binary / "_framework/App.abc.wasm").write_bytes(b"other")
        self.assertEqual(web_build._digest(fast), expected)

    def test_real_stage_and_verify_every_file(self):
        site = self.publish()
        self.assertEqual((site / "revision.txt").read_text(), kRevision + "\n")
        self.assertIn("managed-", (site / "index.html").read_text())
        for item in site.rglob("*"):
            if item.is_file():
                original = item.read_bytes()
                item.write_bytes(original + b"!")
                with self.assertRaises(ValueError, msg=item.name):
                    web_build.verify(self.request, self.version, self.digest)
                item.write_bytes(original)
        (site / "extra").write_text("unexpected")
        with self.assertRaises(ValueError):
            web_build.verify(self.request, self.version, self.digest)

    def test_stale_digest_receipt_and_links(self):
        site = self.publish()
        for version, digest in [(self.version, "stale"), ("../checkout", self.digest)]:
            with self.assertRaises(ValueError):
                web_build.verify(self.request, version, digest)
        page = site / "index.html"
        external = self.worker.folder / "external"
        page.rename(external)
        page.symlink_to(external)
        with self.assertRaises(ValueError):
            web_build.verify(self.request, self.version, self.digest)
        page.unlink()
        external.rename(page)
        record = site.parent / "version.json"
        record.write_text(json.dumps(dict(json.loads(record.read_text()), webRoot=str(self.output))))
        with self.assertRaises(ValueError):
            web_build.verify(self.request, self.version, self.digest)

    def test_refuse_missing_foreign_or_unthreaded_cache_before_build(self):
        self.cache.unlink()
        with self.assertRaises(ValueError):
            web_build.build(self.worker, self.digest)
        for setting in self.settings.splitlines():
            self.cache.write_text(self.settings.replace(setting, setting + "-wrong"))
            with self.assertRaises(ValueError, msg=setting):
                web_build.build(self.worker, self.digest)
        self.worker.run.assert_not_called()

    def test_linked_inputs_and_external_boot_paths_are_not_published(self):
        framework = self.output / "bin/_framework"
        wasm = framework / "App.abc.wasm"
        external = self.worker.folder / "outside"
        wasm.rename(external)
        wasm.symlink_to(external)
        with self.assertRaises(ValueError):
            web_build.build(self.worker, self.digest)
        wasm.unlink()
        loader = framework / "dotnet.js"
        loader.write_text(loader.read_text().replace("App.abc.wasm", str(external)))
        with self.assertRaisesRegex(ValueError, "boot paths"):
            web_build.build(self.worker, self.digest)
        self.assertFalse((self.worker.folder / "versions").exists())

    def test_stale_during_stage_and_incomplete_framework_leave_no_version(self):
        self.worker.check_source.side_effect = [None, ValueError("stale")]
        with self.assertRaisesRegex(ValueError, "stale"):
            web_build.build(self.worker, self.digest)
        self.assertEqual(self.worker.check_source.call_args_list, [call(self.digest), call(self.digest)])
        self.worker.check_source.side_effect = None
        (self.output / "bin/_framework/App.abc.wasm").unlink()
        with self.assertRaisesRegex(ValueError, "App.abc.wasm"):
            web_build.build(self.worker, self.digest)
        self.assertEqual(list(self.worker.folder.iterdir()), [self.worker.root])
        self.assertNotIn("ready", [entry.args[0] for entry in self.worker.record.call_args_list])
