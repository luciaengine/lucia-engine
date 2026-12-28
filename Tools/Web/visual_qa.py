#!/usr/bin/env python3
"""Stdlib-only visual/temporal QA and compatibility audit bundle generator.

Provides:
- Pure-stdlib 8-bit RGB/RGBA PNG reader (filters 0..4) and writer.
- Single-frame luminance, clipping, contrast, and border-seam checks.
- Multi-frame temporal flash and alternating-sign flicker detection.
- Reference-vs-test PSNR, mean absolute luminance diff, mean luminance ratio,
  and false-color coverage heatmap PNG generation.
- Self-contained compatibility.html + compatibility.json + coverage.png output.

Clean-room MIT utility using Python 3.9+ standard library only.
"""

from __future__ import annotations

import argparse
import html
import json
import math
import struct
import sys
import zlib
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

ImageBuffer = Tuple[int, int, int, bytearray]  # (width, height, channels=3|4, data)


def _png_chunk(chunk_type: bytes, payload: bytes) -> bytes:
    crc = zlib.crc32(chunk_type)
    crc = zlib.crc32(payload, crc) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + chunk_type + payload + struct.pack(">I", crc)


def _paeth_predictor(left: int, up: int, up_left: int) -> int:
    pred = left + up - up_left
    dist_left = abs(pred - left)
    dist_up = abs(pred - up)
    dist_up_left = abs(pred - up_left)
    if dist_left <= dist_up and dist_left <= dist_up_left:
        return left
    if dist_up <= dist_up_left:
        return up
    return up_left


def ReadPngRgb(path: Path) -> ImageBuffer:
    """Reads an 8-bit non-interlaced RGB or RGBA PNG into a packed RGB bytearray."""
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: invalid PNG signature")

    pos = 8
    idat = bytearray()
    width = 0
    height = 0
    bit_depth = 0
    color_type = 0
    while pos + 8 <= len(data):
        length, chunk_type = struct.unpack(">I4s", data[pos : pos + 8])
        chunk = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if chunk_type == b"IHDR":
            width, height, bit_depth, color_type, comp, flt, interlace = struct.unpack(">IIBBBBB", chunk)
            if bit_depth != 8 or comp != 0 or flt != 0 or interlace != 0:
                raise ValueError(
                    f"{path}: unsupported PNG format (bit_depth={bit_depth}, comp={comp}, flt={flt}, interlace={interlace})"
                )
        elif chunk_type == b"IDAT":
            idat.extend(chunk)
        elif chunk_type == b"IEND":
            break

    if color_type == 6:
        bpp = 4
    elif color_type == 2:
        bpp = 3
    else:
        raise ValueError(f"{path}: unsupported PNG color_type={color_type} (expected RGB=2 or RGBA=6)")

    raw = zlib.decompress(bytes(idat))
    stride = width * bpp
    expected = height * (stride + 1)
    if len(raw) < expected:
        raise ValueError(f"{path}: truncated PNG scanline buffer ({len(raw)} < {expected})")

    rgb = bytearray(width * height * 3)
    prev = bytearray(stride)
    idx = 0
    for row_index in range(height):
        filter_type = raw[idx]
        idx += 1
        row = bytearray(raw[idx : idx + stride])
        idx += stride
        if filter_type == 1:
            for col in range(bpp, stride):
                row[col] = (row[col] + row[col - bpp]) & 0xFF
        elif filter_type == 2:
            for col in range(stride):
                row[col] = (row[col] + prev[col]) & 0xFF
        elif filter_type == 3:
            for col in range(stride):
                left = row[col - bpp] if col >= bpp else 0
                row[col] = (row[col] + ((left + prev[col]) >> 1)) & 0xFF
        elif filter_type == 4:
            for col in range(stride):
                left = row[col - bpp] if col >= bpp else 0
                up = prev[col]
                up_left = prev[col - bpp] if col >= bpp else 0
                row[col] = (row[col] + _paeth_predictor(left, up, up_left)) & 0xFF
        elif filter_type != 0:
            raise ValueError(f"{path}: unsupported PNG filter_type={filter_type}")

        prev = row
        dst_base = row_index * width * 3
        if bpp == 3:
            rgb[dst_base : dst_base + width * 3] = row
        else:
            for x in range(width):
                src = x * 4
                dst = dst_base + x * 3
                rgb[dst] = row[src]
                rgb[dst + 1] = row[src + 1]
                rgb[dst + 2] = row[src + 2]

    return width, height, 3, rgb


def WritePngRgb(path: Path, width: int, height: int, rgb: bytes | bytearray) -> None:
    """Writes a packed 8-bit RGB buffer as a standard PNG file."""
    if len(rgb) != width * height * 3:
        raise ValueError(f"Expected {width * height * 3} RGB bytes, got {len(rgb)}")
    stride = width * 3
    raw = bytearray(height * (stride + 1))
    for row_index in range(height):
        src_start = row_index * stride
        dst_start = row_index * (stride + 1)
        raw[dst_start] = 0
        raw[dst_start + 1 : dst_start + 1 + stride] = rgb[src_start : src_start + stride]

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    compressed = zlib.compress(bytes(raw), level=6)
    png_bytes = (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", compressed)
        + _png_chunk(b"IEND", b"")
    )
    out = Path(path)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(png_bytes)


def _luma(r: int, g: int, b: int) -> float:
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def ComputeFrameMetrics(png_path: Path) -> Dict[str, Any]:
    """Computes luminance, clipping, contrast, and border-seam metrics for one PNG."""
    width, height, _, rgb = ReadPngRgb(Path(png_path))
    pixel_count = width * height
    if pixel_count == 0:
        raise ValueError(f"{png_path}: empty image")

    min_luma = 255.0
    max_luma = 0.0
    sum_luma = 0.0
    sum_luma_sq = 0.0
    clipped_black = 0
    clipped_white = 0

    for idx in range(0, len(rgb), 3):
        r, g, b = rgb[idx], rgb[idx + 1], rgb[idx + 2]
        lum = _luma(r, g, b)
        if lum < min_luma:
            min_luma = lum
        if lum > max_luma:
            max_luma = lum
        sum_luma += lum
        sum_luma_sq += lum * lum
        if r == 0 and g == 0 and b == 0:
            clipped_black += 1
        elif r == 255 and g == 255 and b == 255:
            clipped_white += 1

    mean_luma = sum_luma / pixel_count
    variance = max(0.0, (sum_luma_sq / pixel_count) - (mean_luma * mean_luma))
    std_luma = math.sqrt(variance)

    # Border-seam delta compares outermost ring against the adjacent interior ring.
    seam_deltas: List[float] = []
    if width >= 4 and height >= 4:
        def px_luma(x: int, y: int) -> float:
            off = (y * width + x) * 3
            return _luma(rgb[off], rgb[off + 1], rgb[off + 2])

        top_diff = sum(abs(px_luma(x, 0) - px_luma(x, 1)) for x in range(width)) / width
        bot_diff = sum(abs(px_luma(x, height - 1) - px_luma(x, height - 2)) for x in range(width)) / width
        left_diff = sum(abs(px_luma(0, y) - px_luma(1, y)) for y in range(height)) / height
        right_diff = sum(abs(px_luma(width - 1, y) - px_luma(width - 2, y)) for y in range(height)) / height
        seam_deltas = [top_diff, bot_diff, left_diff, right_diff]

    return {
        "path": str(png_path),
        "width": width,
        "height": height,
        "minLuma": round(min_luma, 3),
        "maxLuma": round(max_luma, 3),
        "meanLuma": round(mean_luma, 3),
        "stdLuma": round(std_luma, 3),
        "clippedBlackRatio": round(clipped_black / pixel_count, 5),
        "clippedWhiteRatio": round(clipped_white / pixel_count, 5),
        "borderSeamDelta": round(max(seam_deltas) if seam_deltas else 0.0, 3),
    }


def _finding(code: str, severity: str, message: str, fix: str) -> Dict[str, str]:
    return {
        "code": code,
        "stage": "visual-qa",
        "severity": severity,
        "message": message,
        "fix": fix,
    }


def AuditFrame(
    metrics: Dict[str, Any],
    black_mean_threshold: float = 2.0,
    white_clip_ratio_threshold: float = 0.25,
    low_contrast_std_threshold: float = 1.5,
    border_seam_threshold: float = 40.0,
) -> List[Dict[str, str]]:
    """Checks single-frame visual QA invariants and returns structured findings."""
    findings: List[Dict[str, str]] = []
    mean_luma = float(metrics["meanLuma"])
    std_luma = float(metrics["stdLuma"])
    white_ratio = float(metrics["clippedWhiteRatio"])
    seam_delta = float(metrics["borderSeamDelta"])

    if mean_luma <= black_mean_threshold and std_luma <= 1.0:
        findings.append(
            _finding(
                "LUCIA-QA-BLACK-FRAME",
                "error",
                f"Frame appears black or unrendered (meanLuma={mean_luma:.2f}, stdLuma={std_luma:.2f}).",
                "Verify camera placement, lighting intensity, shader compilation, and swapchain clear state.",
            )
        )
    if white_ratio >= white_clip_ratio_threshold:
        findings.append(
            _finding(
                "LUCIA-QA-OVEREXPOSED",
                "warning",
                f"Clipped white ratio is {white_ratio * 100.0:.1f}% (threshold {white_clip_ratio_threshold * 100.0:.1f}%).",
                "Lower exposure, light intensity, or bloom threshold to recover highlight detail.",
            )
        )
    if std_luma < low_contrast_std_threshold and mean_luma > black_mean_threshold:
        findings.append(
            _finding(
                "LUCIA-QA-LOW-CONTRAST",
                "warning",
                f"Frame luminance standard deviation is {std_luma:.2f} (threshold {low_contrast_std_threshold:.2f}).",
                "Confirm scene geometry is inside the camera frustum and not hidden behind fog or a flat clear color.",
            )
        )
    if seam_delta >= border_seam_threshold:
        findings.append(
            _finding(
                "LUCIA-QA-BORDER-SEAM",
                "warning",
                f"Outer border edge jumps by {seam_delta:.2f} luma relative to the interior ring.",
                "Inspect viewport scissor bounds, clamp-to-edge sampling, and post-process kernel padding.",
            )
        )
    return findings


def AuditTemporalSequence(
    png_paths: Sequence[Path],
    flash_luma_delta: float = 45.0,
    flicker_luma_delta: float = 12.0,
) -> Tuple[List[Dict[str, Any]], List[Dict[str, str]]]:
    """Computes per-frame metrics and flags temporal flashes and alternating flicker."""
    metrics_list = [ComputeFrameMetrics(Path(path)) for path in png_paths]
    findings: List[Dict[str, str]] = []
    if len(metrics_list) < 2:
        return metrics_list, findings

    deltas: List[float] = []
    for idx in range(1, len(metrics_list)):
        delta = float(metrics_list[idx]["meanLuma"]) - float(metrics_list[idx - 1]["meanLuma"])
        deltas.append(delta)
        if abs(delta) >= flash_luma_delta:
            findings.append(
                _finding(
                    "LUCIA-QA-TEMPORAL-FLASH",
                    "warning",
                    f"Sudden luminance jump of {delta:+.2f} between frame {idx - 1} and {idx}.",
                    "Check exposure adaptation resets, shadow cascade invalidation, or one-frame clear mismatches.",
                )
            )

    if len(deltas) >= 3:
        reversals = 0
        for idx in range(1, len(deltas)):
            prev_d, cur_d = deltas[idx - 1], deltas[idx]
            if (
                abs(prev_d) >= flicker_luma_delta
                and abs(cur_d) >= flicker_luma_delta
                and (prev_d * cur_d) < 0.0
            ):
                reversals += 1
        if reversals >= 2:
            findings.append(
                _finding(
                    "LUCIA-QA-TEMPORAL-FLICKER",
                    "warning",
                    f"Detected {reversals} alternating luminance reversals exceeding {flicker_luma_delta:.1f} luma.",
                    "Inspect temporal history rejection, z-fighting planes, or async pipeline toggles.",
                )
            )

    return metrics_list, findings


def CompareFrames(
    ref_png: Path,
    test_png: Path,
    coverage_png_out: Optional[Path] = None,
    warn_diff: float = 8.0,
    error_diff: float = 32.0,
) -> Dict[str, Any]:
    """Compares two same-size PNGs and optionally writes a false-color coverage heatmap."""
    wa, ha, _, ref_rgb = ReadPngRgb(Path(ref_png))
    wb, hb, _, test_rgb = ReadPngRgb(Path(test_png))
    if (wa, ha) != (wb, hb):
        raise ValueError(f"Frame dimensions differ: {wa}x{ha} vs {wb}x{hb}")

    pixel_count = wa * ha
    sse = 0.0
    sum_luma_ref = 0.0
    sum_luma_test = 0.0
    sum_abs_luma = 0.0
    max_abs = 0
    heatmap = bytearray(pixel_count * 3) if coverage_png_out is not None else None

    for pixel_idx in range(pixel_count):
        off = pixel_idx * 3
        dr = abs(test_rgb[off] - ref_rgb[off])
        dg = abs(test_rgb[off + 1] - ref_rgb[off + 1])
        db = abs(test_rgb[off + 2] - ref_rgb[off + 2])
        sse += dr * dr + dg * dg + db * db
        if dr > max_abs:
            max_abs = dr
        if dg > max_abs:
            max_abs = dg
        if db > max_abs:
            max_abs = db

        la = _luma(ref_rgb[off], ref_rgb[off + 1], ref_rgb[off + 2])
        lb = _luma(test_rgb[off], test_rgb[off + 1], test_rgb[off + 2])
        luma_diff = abs(lb - la)
        sum_luma_ref += la
        sum_luma_test += lb
        sum_abs_luma += luma_diff

        if heatmap is not None:
            if luma_diff >= error_diff:
                heatmap[off], heatmap[off + 1], heatmap[off + 2] = 220, 48, 48
            elif luma_diff >= warn_diff:
                heatmap[off], heatmap[off + 1], heatmap[off + 2] = 235, 178, 36
            else:
                shade = int(min(255, max(0, lb * 0.45)))
                heatmap[off], heatmap[off + 1], heatmap[off + 2] = shade // 3, min(255, shade + 72), shade // 3

    mse = sse / max(1.0, 3.0 * pixel_count)
    psnr_db = 99.99 if mse == 0.0 else 10.0 * math.log10((255.0 * 255.0) / mse)
    mean_luma_ref = sum_luma_ref / max(1, pixel_count)
    mean_luma_test = sum_luma_test / max(1, pixel_count)

    if heatmap is not None and coverage_png_out is not None:
        WritePngRgb(Path(coverage_png_out), wa, ha, heatmap)

    return {
        "width": wa,
        "height": ha,
        "psnrDb": round(psnr_db, 3),
        "meanAbsLumaDiff": round(sum_abs_luma / max(1, pixel_count), 3),
        "meanLumaRef": round(mean_luma_ref, 3),
        "meanLumaTest": round(mean_luma_test, 3),
        "meanLumaRatio": round(mean_luma_test / max(mean_luma_ref, 1e-6), 5),
        "maxAbsDiff": max_abs,
    }


def _write_luma_coverage_png(src_png: Path, out_png: Path) -> None:
    width, height, _, rgb = ReadPngRgb(Path(src_png))
    out = bytearray(width * height * 3)
    for off in range(0, len(rgb), 3):
        r, g, b = rgb[off], rgb[off + 1], rgb[off + 2]
        if r == 255 and g == 255 and b == 255:
            out[off], out[off + 1], out[off + 2] = 235, 56, 56
        elif r == 0 and g == 0 and b == 0:
            out[off], out[off + 1], out[off + 2] = 48, 86, 220
        else:
            val = int(min(255, max(0, _luma(r, g, b))))
            out[off], out[off + 1], out[off + 2] = val // 2, val, val // 2
    WritePngRgb(Path(out_png), width, height, out)


def WriteCompatAuditBundle(
    out_dir: Path,
    compat_report: Optional[Dict[str, Any]],
    frame_pngs: Sequence[Path],
    ref_png: Optional[Path] = None,
) -> Dict[str, Any]:
    """Writes compatibility.json, compatibility.html, and coverage.png into out_dir."""
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)

    frame_metrics, temporal_findings = AuditTemporalSequence(frame_pngs)
    qa_findings: List[Dict[str, str]] = []
    for metrics in frame_metrics:
        qa_findings.extend(AuditFrame(metrics))
    qa_findings.extend(temporal_findings)

    comparison: Optional[Dict[str, Any]] = None
    coverage_path = out / "coverage.png"
    if ref_png is not None and frame_pngs:
        comparison = CompareFrames(Path(ref_png), Path(frame_pngs[-1]), coverage_png_out=coverage_path)
    elif frame_pngs:
        _write_luma_coverage_png(Path(frame_pngs[-1]), coverage_path)

    compat_findings = list((compat_report or {}).get("findings") or [])
    all_findings = compat_findings + qa_findings
    counts = {"info": 0, "warning": 0, "error": 0}
    for finding in all_findings:
        sev = finding.get("severity", "info")
        counts[sev if sev in counts else "info"] += 1

    bundle: Dict[str, Any] = {
        "schemaVersion": 1,
        "compat": compat_report,
        "frames": frame_metrics,
        "comparison": comparison,
        "qaFindings": qa_findings,
        "counts": counts,
        "coveragePng": str(coverage_path) if coverage_path.is_file() else None,
    }
    (out / "compatibility.json").write_text(json.dumps(bundle, indent=2) + "\n", encoding="utf-8")

    rows = []
    for finding in all_findings:
        rows.append(
            "<tr>"
            f"<td>{html.escape(str(finding.get('severity', 'info')))}</td>"
            f"<td><code>{html.escape(str(finding.get('code', '')))}</code></td>"
            f"<td>{html.escape(str(finding.get('stage', '')))}</td>"
            f"<td>{html.escape(str(finding.get('message', '')))}</td>"
            f"<td>{html.escape(str(finding.get('fix', '')))}</td>"
            "</tr>"
        )
    table_body = "\n".join(rows) if rows else '<tr><td colspan="5">No findings.</td></tr>'
    comparison_html = ""
    if comparison is not None:
        comparison_html = (
            f"<p><strong>PSNR:</strong> {comparison['psnrDb']:.2f} dB &nbsp; "
            f"<strong>Mean abs luma diff:</strong> {comparison['meanAbsLumaDiff']:.2f}/255 &nbsp; "
            f"<strong>Mean luma ratio:</strong> {comparison['meanLumaRatio']:.4f}x</p>"
        )
    coverage_html = '<img src="coverage.png" alt="Coverage heatmap" style="max-width:100%;border:1px solid #334;">' if coverage_path.is_file() else ""
    doc = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Lucia Compatibility and Visual QA Report</title>
<style>
body {{ font-family: system-ui, sans-serif; margin: 24px; background: #10141c; color: #e8eef6; }}
table {{ width: 100%; border-collapse: collapse; margin-top: 16px; }}
th, td {{ border: 1px solid #2b3545; padding: 8px 10px; text-align: left; vertical-align: top; }}
th {{ background: #192130; }}
code {{ color: #9cd1ff; }}
</style>
</head>
<body>
<h1>Lucia Compatibility and Visual QA Report</h1>
<p><strong>Errors:</strong> {counts['error']} &nbsp; <strong>Warnings:</strong> {counts['warning']} &nbsp; <strong>Info:</strong> {counts['info']} &nbsp; <strong>Frames:</strong> {len(frame_metrics)}</p>
{comparison_html}
{coverage_html}
<table>
<thead><tr><th>Severity</th><th>Code</th><th>Stage</th><th>Message</th><th>Fix</th></tr></thead>
<tbody>{table_body}</tbody>
</table>
</body>
</html>
"""
    (out / "compatibility.html").write_text(doc, encoding="utf-8")
    return bundle


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Run visual/temporal QA and emit a compatibility audit bundle.")
    parser.add_argument("--frames", nargs="*", default=[], help="Frame PNG paths in chronological order.")
    parser.add_argument("--ref", type=Path, default=None, help="Optional reference PNG for comparison against the last frame.")
    parser.add_argument("--compat-json", type=Path, default=None, help="Optional JSON report exported from CompatAuditor.")
    parser.add_argument("--out-dir", type=Path, required=True, help="Output directory for compatibility.html/json and coverage.png.")
    parser.add_argument("--fail-on-error", action="store_true", help="Exit 1 when any error-severity finding is reported.")
    args = parser.parse_args(argv)

    compat_report: Optional[Dict[str, Any]] = None
    if args.compat_json is not None:
        compat_report = json.loads(args.compat_json.read_text(encoding="utf-8"))

    bundle = WriteCompatAuditBundle(args.out_dir, compat_report, [Path(p) for p in args.frames], ref_png=args.ref)
    if args.fail_on_error and bundle["counts"]["error"] > 0:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
