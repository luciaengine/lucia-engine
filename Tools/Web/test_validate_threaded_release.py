import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class ThreadedReleaseTests(unittest.TestCase):
    def test_unsupported_python_stops_before_touching_artifacts_or_building(self):
        script = Path(__file__).with_name("validate_threaded_release.sh").resolve()
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            marker = root / "artifacts" / "revision.txt"
            marker.parent.mkdir()
            marker.write_text("previous successful revision\n")
            for command, code in (("python3", 1), ("cmake", 99)):
                stub = root / command
                stub.write_text(f"#!/bin/sh\nexit {code}\n")
                stub.chmod(0o755)
            result = subprocess.run(["bash", str(script), str(root)], capture_output=True, text=True,
                                    env={**os.environ, "PATH": f"{root}:{os.environ['PATH']}"})
            self.assertEqual(result.returncode, 2)
            self.assertIn("Python 3.10", result.stderr)
            self.assertEqual(marker.read_text(), "previous successful revision\n")


class ArtifactRefreshTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.repo = root / "candidate"
        script = Path(__file__).with_name("validate_threaded_release.sh")
        self.script = self.repo / "Tools/Web" / script.name
        self.script.parent.mkdir(parents=True)
        shutil.copyfile(script, self.script)
        setup = self.repo / "Tools/emsdk/setup.sh"
        setup.parent.mkdir()
        setup.write_text("_ge_emsdk_status=0\n")
        source = self.repo / "Apps/WebLibrary/ts/dist/src"
        source.mkdir(parents=True)
        (source / "current.js").write_text("current")
        subprocess.run(["git", "init", "-q", str(self.repo)], check=True)
        subprocess.run(["git", "add", "."], cwd=self.repo, check=True)
        subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.invalid",
                        "commit", "-qm", "fixture"], cwd=self.repo, check=True)

        # Only the compiler and suite commands are stand-ins. The runner stages real files
        # and verifies its candidate with Git exactly as it does for a full build.
        tools = root / "tools"
        tools.mkdir()
        for name in ("cmake", "python3", "node", "glslc", "spirv-opt"):
            stub = tools / name
            stub.write_text("#!/bin/sh\nexit 0\n")
            stub.chmod(0o755)
        self.env = {**os.environ, "PATH": f"{tools}:{os.environ['PATH']}"}
        self.output = root / "build"
        wasm = self.output / "wasm/bin"
        wasm.mkdir(parents=True)
        for name in ("opengine-core-binding.js", "opengine-core.mt.js", "opengine-core.mt.wasm"):
            (wasm / name).touch()
        self.facade = self.output / "artifacts/facade"
        self.facade.mkdir(parents=True)
        (self.facade / "retired.js").touch()
        self.marker = self.facade.parent / "revision.txt"
        self.marker.write_text("previous revision\n")

    def run_gate(self):
        return subprocess.run(["bash", str(self.script), str(self.output)], env=self.env,
                              capture_output=True, text=True)

    def test_refused_candidate_keeps_previous_artifact_revision(self):
        with self.script.open("a") as script:
            script.write("\n# local edit\n")
        result = self.run_gate()
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("clean candidate", result.stderr)
        self.assertEqual(self.marker.read_text(), "previous revision\n")

    def test_reused_output_contains_only_current_facade_files(self):
        result = self.run_gate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual({p.name for p in self.facade.iterdir()}, {"current.js"})
        self.assertEqual((self.facade / "current.js").read_text(), "current")
        head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=self.repo, text=True)
        self.assertEqual(self.marker.read_text(), head)


if __name__ == "__main__":
    unittest.main()
