import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import cleanup_gate  # noqa: E402
import gate_common  # noqa: E402
import rule_shaders  # noqa: E402


def scan_text(path, text):
    source = gate_common.Source(path, "Shaders", list(gate_common.code_lines(text.split("\n"))))
    return rule_shaders.Rule().scan_file(source)


class TestRuleShaders(unittest.TestCase):
    def test_detects_all_four_patterns(self):
        shader = "\n".join([
            "#define PI 3.14159265",
            "float s = t * t * (3.0 - 2.0 * t);",
            "float h = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);",
            "float l = dot(col, vec3(0.2126, 0.7152, 0.0722));",
        ])
        sites = scan_text("Engine/Modules/Rendering/Shaders/Test.frag", shader)
        patterns = [s.pattern for s in sites]
        self.assertIn("shader_duplicate_pi", patterns)
        self.assertIn("shader_inline_smoothstep", patterns)
        self.assertIn("shader_duplicate_float_hash", patterns)
        self.assertIn("shader_duplicate_luminance", patterns)

    def test_ignores_comments_and_includes_folder(self):
        commented = "\n".join([
            "// const float PI = 3.14159265;",
            "/* float s = t * t * (3.0 - 2.0 * t); */",
            "// vec3(0.2126, 0.7152, 0.0722)",
        ])
        self.assertEqual(scan_text("Engine/Modules/Rendering/Shaders/Test.frag", commented), [])
        included = "const float PI = 3.14159265;\n"
        self.assertEqual(scan_text("Engine/Modules/Rendering/Shaders/Includes/Math.glsl", included), [])

    def test_respects_inline_and_preceding_opt_out(self):
        shader = "\n".join([
            "const float PI = 3.14159265; // cleanup-ok: standalone demo shader",
            "// cleanup-ok: reference hash for unit fixture",
            "float h = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);",
        ])
        self.assertEqual(scan_text("Engine/Modules/Rendering/Shaders/Test.frag", shader), [])

    def test_baseline_detects_rise(self):
        owners = {p: rule_shaders.CLASS_ID for p in rule_shaders.PATTERNS}
        sites = scan_text("Engine/Modules/Rendering/Shaders/New.frag", "#define PI 3.1415926\n")
        counts = cleanup_gate.count(sites, owners)
        baseline = {rule_shaders.CLASS_ID: {p: {} for p in rule_shaders.PATTERNS}}
        by_key = {(s.file, s.pattern): [s] for s in sites}
        rises = cleanup_gate.find_rises(counts, baseline, by_key)
        self.assertTrue(any("shader_duplicate_pi" in line for line in rises))


if __name__ == "__main__":
    unittest.main()
