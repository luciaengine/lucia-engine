#!/usr/bin/env python3
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import visual_qa  # noqa: E402


def MakeSolidRgb(width: int, height: int, r: int, g: int, b: int) -> bytearray:
    buf = bytearray(width * height * 3)
    for off in range(0, len(buf), 3):
        buf[off] = r
        buf[off + 1] = g
        buf[off + 2] = b
    return buf


class VisualQaTests(unittest.TestCase):
    def test_png_roundtrip_and_metrics(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "gradient.png"
            w, h = 8, 8
            rgb = bytearray(w * h * 3)
            for y in range(h):
                for x in range(w):
                    off = (y * w + x) * 3
                    rgb[off : off + 3] = bytes([x * 32, y * 32, (x + y) * 16])
            visual_qa.WritePngRgb(path, w, h, rgb)
            rw, rh, ch, decoded = visual_qa.ReadPngRgb(path)
            self.assertEqual((rw, rh, ch), (w, h, 3))
            self.assertEqual(bytes(decoded), bytes(rgb))

            metrics = visual_qa.ComputeFrameMetrics(path)
            self.assertEqual(metrics["width"], 8)
            self.assertEqual(metrics["height"], 8)
            self.assertGreater(metrics["stdLuma"], 40.0)
            self.assertEqual(visual_qa.AuditFrame(metrics), [])

    def test_single_frame_qa_flags(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            black_path = root / "black.png"
            visual_qa.WritePngRgb(black_path, 8, 8, MakeSolidRgb(8, 8, 0, 0, 0))
            black_codes = {f["code"] for f in visual_qa.AuditFrame(visual_qa.ComputeFrameMetrics(black_path))}
            self.assertIn("LUCIA-QA-BLACK-FRAME", black_codes)

            white_path = root / "white.png"
            visual_qa.WritePngRgb(white_path, 8, 8, MakeSolidRgb(8, 8, 255, 255, 255))
            white_codes = {f["code"] for f in visual_qa.AuditFrame(visual_qa.ComputeFrameMetrics(white_path))}
            self.assertIn("LUCIA-QA-OVEREXPOSED", white_codes)
            self.assertIn("LUCIA-QA-LOW-CONTRAST", white_codes)

            seam_path = root / "seam.png"
            rgb = MakeSolidRgb(8, 8, 120, 120, 120)
            for x in range(8):
                off = x * 3
                rgb[off : off + 3] = bytes([0, 0, 0])
            visual_qa.WritePngRgb(seam_path, 8, 8, rgb)
            seam_codes = {f["code"] for f in visual_qa.AuditFrame(visual_qa.ComputeFrameMetrics(seam_path))}
            self.assertIn("LUCIA-QA-BORDER-SEAM", seam_codes)

    def test_temporal_flash_and_flicker(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            lumas = [40, 120, 40, 120, 40]
            paths = []
            for idx, val in enumerate(lumas):
                path = root / f"f{idx}.png"
                visual_qa.WritePngRgb(path, 8, 8, MakeSolidRgb(8, 8, val, val, val))
                paths.append(path)
            _, findings = visual_qa.AuditTemporalSequence(paths)
            codes = {f["code"] for f in findings}
            self.assertIn("LUCIA-QA-TEMPORAL-FLASH", codes)
            self.assertIn("LUCIA-QA-TEMPORAL-FLICKER", codes)

    def test_compare_frames_and_bundle_output(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            ref = root / "ref.png"
            same = root / "same.png"
            diff = root / "diff.png"
            cov = root / "cov.png"
            visual_qa.WritePngRgb(ref, 8, 8, MakeSolidRgb(8, 8, 100, 100, 100))
            visual_qa.WritePngRgb(same, 8, 8, MakeSolidRgb(8, 8, 100, 100, 100))
            visual_qa.WritePngRgb(diff, 8, 8, MakeSolidRgb(8, 8, 200, 200, 200))

            eq_res = visual_qa.CompareFrames(ref, same)
            self.assertAlmostEqual(eq_res["meanLumaRatio"], 1.0, places=4)
            self.assertAlmostEqual(eq_res["meanAbsLumaDiff"], 0.0, places=4)
            self.assertGreater(eq_res["psnrDb"], 90.0)

            df_res = visual_qa.CompareFrames(ref, diff, coverage_png_out=cov)
            self.assertAlmostEqual(df_res["meanLumaRatio"], 2.0, places=3)
            self.assertAlmostEqual(df_res["meanAbsLumaDiff"], 100.0, places=2)
            self.assertTrue(cov.is_file())
            self.assertEqual(visual_qa.ReadPngRgb(cov)[:2], (8, 8))

            bundle_dir = root / "bundle"
            compat = {
                "schemaVersion": 1,
                "findings": [
                    {
                        "code": "LUCIA-THREE-MAT-FALLBACK",
                        "stage": "material-sync",
                        "severity": "warning",
                        "message": "ShaderMaterial fallback",
                        "fix": "Use MeshStandardMaterial.",
                    }
                ],
            }
            bundle = visual_qa.WriteCompatAuditBundle(bundle_dir, compat, [ref, diff], ref_png=ref)
            self.assertEqual(bundle["counts"]["warning"], 4)  # 1 compat + 2 low-contrast + 1 flash
            self.assertTrue((bundle_dir / "compatibility.json").is_file())
            self.assertTrue((bundle_dir / "compatibility.html").is_file())
            self.assertTrue((bundle_dir / "coverage.png").is_file())
            parsed = json.loads((bundle_dir / "compatibility.json").read_text(encoding="utf-8"))
            self.assertEqual(parsed["comparison"]["meanAbsLumaDiff"], 100.0)


if __name__ == "__main__":
    unittest.main()
