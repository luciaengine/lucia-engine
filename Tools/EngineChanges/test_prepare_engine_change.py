"""Integration tests with temporary Git checkouts and creator journals."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


WORKER = Path(__file__).with_name("prepare_engine_change.py")


def git(path, *args):
    return subprocess.check_output(["git", "-C", str(path), *args], text=True).strip()


class EngineChangeTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.engine = self.root / "Engine source"
        self.engine.mkdir()
        git(self.engine, "init", "-q")
        self.source = self.engine / "panel.css"
        self.source.write_text("before\n")
        git(self.engine, "add", "panel.css")
        git(self.engine, "-c", "user.name=Test", "-c", "user.email=test@example.invalid",
            "-c", "commit.gpgsign=false", "commit", "-qm", "base")
        self.base = git(self.engine, "rev-parse", "HEAD")
        self.source.write_text("unsaved\n")
        self.project = self.root / "My game"
        self.journal = self.project / ".lucia/creator-session/session.jsonl"
        self.journal.parent.mkdir(parents=True)
        self.workspace = self.root / "Requests"
        self.patch = self.root / "ui.diff"
        self.patch.write_text("--- a/panel.css\n+++ b/panel.css\n@@ -1 +1 @@\n-before\n+after\n")
        self.intent = dict(intentId="request1", kind="editor_ui", summary="Change panel spacing",
                           acceptanceCriteria=["Keep the slider visible"], active=True,
                           decision="accepted", createdAtRevision=2)

    def append(self, **changes):
        with self.journal.open("a", encoding="utf-8") as file:
            file.write(json.dumps(dict(type="intent", intent=dict(self.intent, **changes))) + "\n")

    def invoke(self, *args, fail=False):
        result = subprocess.run([sys.executable, "-B", str(WORKER), "--engine", str(self.engine),
                                 "--project", str(self.project), "--intent-id", "request1",
                                 "--workspace", str(self.workspace), *map(str, args)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 2 if fail else 0, result.stderr)
        payload = json.loads(result.stderr if fail else result.stdout)
        if fail:
            self.assertTrue(payload["error"])
        return payload

    def tearDown(self):
        self.assertEqual(self.source.read_text(), "unsaved\n")
        self.assertEqual(git(self.engine, "rev-parse", "HEAD"), self.base)
        self.assertEqual(git(self.engine, "status", "--porcelain"), "M panel.css")

    def test_isolated_patch_and_replay(self):
        self.append(decision="proposed", active=False)
        self.append(checkout=str(self.engine), patch=str(self.patch), branch="main")
        self.append(intentId="other", decision="rejected", active=False)
        first = self.invoke()
        target = Path(first["checkout"])
        self.assertEqual(first["baseSha"], self.base)
        self.assertEqual(first["acceptanceCriteria"], self.intent["acceptanceCriteria"])
        self.assertEqual(git(target, "branch", "--show-current"), first["branch"])
        self.assertEqual((target / "panel.css").read_text(), "before\n")
        self.assertEqual(self.invoke("--patch", self.patch)["patchStatus"], "applied")
        self.assertEqual(self.invoke("--patch", self.patch)["patchStatus"], "already_applied")
        self.assertEqual((target / "panel.css").read_text(), "after\n")
        self.patch.write_text(self.patch.read_text().replace("+after", "+other"))
        self.invoke("--patch", self.patch, fail=True)
        self.assertEqual((target / "panel.css").read_text(), "after\n")
        self.append(decision="rejected", active=False)
        self.invoke(fail=True)

    def test_missing_rejected_or_incomplete_approval_creates_no_branch(self):
        before = git(self.engine, "branch", "--list")
        self.invoke(fail=True)
        for change in (dict(kind="goal"), dict(active=False), dict(decision="proposed", active=False),
                       dict(decision="rejected", active=False), dict(summary=" "), dict(acceptanceCriteria=[1])):
            self.journal.write_text("")
            self.append()
            self.append(**change)
            self.invoke(fail=True)
        self.journal.write_text("")
        self.append()
        with self.journal.open("a") as file:
            file.write('{"type":"intent","intent":')
        self.invoke(fail=True)
        self.assertEqual(git(self.engine, "branch", "--list"), before)

    def test_changed_request_or_patch_cannot_overwrite_work(self):
        self.append(kind="engine_feature")
        target = Path(self.invoke()["checkout"])
        self.patch.write_text(self.patch.read_text().replace("-before", "-different"))
        self.invoke("--patch", self.patch, fail=True)
        self.assertEqual((target / "panel.css").read_text(), "before\n")
        self.patch.write_text(self.patch.read_text().replace("-different", "-before"))
        (target / "notes").write_text("private work")
        self.invoke("--patch", self.patch, fail=True)
        self.append(kind="engine_feature", summary="A different request")
        self.invoke(fail=True)
        self.assertEqual((target / "notes").read_text(), "private work")
        self.assertEqual((target / "panel.css").read_text(), "before\n")

    def test_foreign_branch_or_workspace_refused(self):
        self.append()
        self.invoke("--workspace", self.engine, fail=True)
        target = Path(self.invoke()["checkout"])
        git(target, "switch", "-qc", "another-user")
        self.invoke("--patch", self.patch, fail=True)
        self.assertEqual((target / "panel.css").read_text(), "before\n")

    def test_workspace_inside_another_checkout_is_refused(self):
        self.append()
        other = self.root / "other"
        git(self.root, "init", "-q", str(other))
        self.invoke("--workspace", other / "nested", fail=True)
        self.assertFalse((other / "nested").exists())

    def test_replaced_checkout_cannot_receive_a_patch(self):
        self.append()
        prepared = self.invoke()
        target = Path(prepared["checkout"])
        target.rename(target.with_name("original"))
        git(self.root, "clone", "-q", "--local", "--branch", prepared["branch"], str(self.engine), str(target))
        self.invoke("--patch", self.patch, fail=True)
        self.assertEqual((target / "panel.css").read_text(), "before\n")
