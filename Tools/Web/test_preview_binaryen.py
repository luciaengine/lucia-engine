import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import preview_binaryen as cache


class PreviewBinaryenTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.wasm = self.root / "dotnet.native.wasm"
        self.tool = self.root / "wasm-opt"
        self.library = self.root / "libbinaryen.dylib"
        self.tool.write_bytes(b"tool")
        self.library.write_bytes(b"library")
        self.args = ["--asyncify", "--pass-arg=asyncify-imports@env.invoke_*,*.emwgpuWaitAny",
                     "--optimize-level=2", str(self.wasm), "-o", str(self.wasm), "--enable-threads"]
        self.cache = self.root / "cache"

    def test_only_in_place_sdk_transform_is_eligible(self):
        self.assertEqual(self.wasm, cache.module_path(self.args))
        for extra in ("--output-source-map=map", "--pass-arg=asyncify-addlist@list", "@rsp", "-g"):
            self.assertIsNone(cache.module_path(self.args + [extra]))
        self.args[5] = "other.wasm"
        self.assertIsNone(cache.module_path(self.args))
        self.assertIsNone(cache.module_path(["--version"]))

    def test_hit_revert_corruption_changed_inputs_and_eviction(self):
        def run(command):
            self.wasm.write_bytes(self.wasm.read_bytes() + b"-optimized")
            return 0

        def link(data, calls):
            self.wasm.write_bytes(data)
            with patch.object(cache.subprocess, "call", side_effect=run) as invoke:
                self.assertEqual(0, cache.optimize([str(self.tool), *self.args], self.wasm, self.library, self.cache))
                self.assertEqual(calls, invoke.call_count)
                self.assertEqual(data + b"-optimized", self.wasm.read_bytes())

        link(b"one", 1)
        next(self.cache.glob("*.wasm")).write_bytes(b"bad")
        link(b"one", 1)
        link(b"two", 1)
        link(b"one", 0)
        self.args[-1] = "--enable-simd"
        link(b"one", 1)
        self.tool.write_bytes(b"Tool")
        link(b"one", 1)
        self.library.write_bytes(b"Library")
        link(b"one", 1)
        self.assertEqual(3, len(list(self.cache.glob("*.wasm"))))

    def test_tool_error_is_returned_and_never_saved(self):
        self.wasm.write_bytes(b"module")
        with patch.object(cache.subprocess, "call", return_value=31):
            self.assertEqual(31, cache.optimize([str(self.tool), *self.args], self.wasm, self.library, self.cache))
        self.assertFalse(list(self.cache.iterdir()))

    def test_respect_user_override_and_opt_out(self):
        for env in ({"EM_BINARYEN_ROOT": "custom"}, {"LUCIA_PREVIEW_BINARYEN_CACHE": "0"}):
            before = env.copy()
            cache.configure(env, self.root)
            self.assertEqual(env, before)

    @unittest.skipUnless(os.name == "posix", "macOS shell launcher")
    def test_other_invocations_forward_to_sdk(self):
        sdk = self.root / "sdk tools"
        (sdk / "bin").mkdir(parents=True)
        tool = sdk / "bin/wasm-opt"
        tool.write_text('#!/bin/sh\necho "$@"\n')
        tool.chmod(0o700)
        env = dict(os.environ, DOTNET_EMSCRIPTEN_BINARYEN_ROOT=str(sdk))
        env.pop("EM_BINARYEN_ROOT", None)
        env.pop("LUCIA_PREVIEW_BINARYEN_CACHE", None)
        with patch.object(cache.sys, "platform", "darwin"):
            cache.configure(env, self.root)
        wrapper = Path(env["EM_BINARYEN_ROOT"]) / "bin/wasm-opt"
        self.assertEqual(b"--version\n", cache.subprocess.check_output([wrapper, "--version"], env=env))
