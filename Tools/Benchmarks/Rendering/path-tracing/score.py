"""Score matching, zero-padded JSON frames from capture_resource(raw=true) in linear RGB."""
# Adapted from RayEngine tools/capture/score.py, Copyright 2026 Tyler Ray, Apache-2.0.
# Changed for Lucia raw HDR, exposure correction and frame validation. See Licenses/RayEngine.
import argparse
import base64
import csv
import json
from pathlib import Path
import sys

import numpy as np


def decode(frame):
    formats = {"R16G16B16A16_FLOAT": "<f2", "R32G32B32A32_FLOAT": "<f4"}
    scale = frame["preExposure"] if frame["preExposed"] else 1.
    if not frame["writtenThisFrame"] or not np.isfinite(scale) or scale <= 0:
        raise ValueError("Stale capture or invalid pre-exposure")
    if frame["format"] not in formats or min(frame["height"], frame["width"]) <= 0:
        raise ValueError("Expected RGBA16F or RGBA32F")
    raw = base64.b64decode(frame["rawBase64"], validate=True)
    pixels = np.frombuffer(raw, formats[frame["format"]]).reshape(frame["height"], frame["width"], 4)
    rgb = pixels[:, :, :3].astype(np.float64) / scale
    if not np.isfinite(rgb).all():
        raise ValueError("Nonfinite radiance")
    return rgb


def metrics(output, target, previous_error):
    if output.shape != target.shape or (previous_error is not None and previous_error.shape != output.shape):
        raise ValueError("Resolution mismatch")
    error = output - target
    mean = max(1e-8, target.mean())
    flicker = None if previous_error is None else np.abs(error - previous_error).mean() / mean
    return (error ** 2 / (target ** 2 + 0.01)).mean(), output.mean() / mean, flicker


def read(path):
    frame = json.loads(path.read_text())
    frame = frame.get("result", frame)
    return decode(frame), tuple(frame.get(k) for k in ("camera", "x", "y", "mip", "layer"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("reference", type=Path)
    args = parser.parse_args()
    frames = sorted(p.name for p in args.reference.glob("*.json"))
    if not frames or frames != sorted(p.name for p in args.candidate.glob("*.json")):
        parser.error("Both folders must contain matching frame names")
    writer = csv.writer(sys.stdout)
    writer.writerow(["frame", "relative_mse", "brightness_ratio", "flicker"])
    previous = None
    for name in frames:
        output, pose = read(args.candidate / name)
        target, reference_pose = read(args.reference / name)
        if pose != reference_pose:
            parser.error(f"{name} has a different camera or crop")
        writer.writerow([name, *metrics(output, target, previous)])
        previous = output - target


if __name__ == "__main__":
    main()
