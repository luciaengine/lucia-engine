"""Run RayDenoiser net8rq on a Lucia HDR crop as a single-frame CPU experiment."""
# Adapted from RayEngine Conv3x3.hlsl, Frame.hlsl and RayDenoiserFile.cpp.
# Copyright 2026 Tyler Ray and RayEngine contributors, Apache-2.0 (Licenses/RayEngine).
# Changed to NumPy float32 inference with neutral guides and no temporal history.
import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct

import numpy as np

from score import decode


MODEL_SHA256 = "aa4056238461e7699507176c2f633d442759af4239ce2801c59ea50ac7949835"
A, B, C, D = 1412.83765, 1.64593172, .431384981, -.00294139609
E, F, G = .192653254, .00626026094, .998620152
NORM = E * np.log(65504 + F) + G


def encode_light(light):
    y = np.clip(light, 0, 59873.1417)
    return np.where(y <= 1.5794576e-6, A * y,
                    np.where(y <= .0322087631, B * y ** C + D, E * np.log(y + F) + G)) / NORM


def decode_light(encoded):
    x = np.clip(encoded, 0, 1) * NORM
    return np.where(x <= .00223151711, x / A,
                    np.where(x <= .370974749, ((x - D) / B) ** (1 / C), np.exp((x - G) / E) - F))


def source(planes, part):
    plane = planes[part["from"]]
    h, w, c = plane.shape
    if part["mode"] == "pool":
        return plane.reshape(h // 2, 2, w // 2, 2, c).max(axis=(1, 3))
    if part["mode"] == "up":
        return plane.repeat(2, axis=0).repeat(2, axis=1)
    return plane


def infer(model, rgb):
    if hashlib.sha256(model).hexdigest() != MODEL_SHA256:
        raise ValueError("Expected the pinned RayEngine net8rq weights")
    size = struct.unpack_from("<I", model, 8)[0]
    header = json.loads(model[12:12 + size])
    data = memoryview(model)[(12 + size + 255) // 256 * 256:]

    def tensor(region):
        start, length = region
        return np.frombuffer(data[start:start + length], "<f2").astype(np.float32)

    h, w, _ = rgb.shape
    # Mean-gray exposure. Treat the captured RGB as lighting on a white diffuse surface.
    scale = .18 / max(1e-6, rgb.mean())
    inputs = np.zeros(((h + 15) // 16 * 16, (w + 15) // 16 * 16, 32), np.float32)
    inputs[:h, :w, :3] = encode_light(rgb * scale)
    inputs[:h, :w, 3:6] = 1
    inputs[:h, :w, 6:9] = .04
    inputs[:h, :w, 9:12] = (.5, .5, 1)
    planes = {"input": inputs}
    for layer in header["layers"]:
        joined = np.concatenate([source(planes, part) for part in layer["parts"]], axis=2)
        height, width, channels = joined.shape
        padded = np.pad(joined, ((1, 1), (1, 1), (0, 0)))
        kernels = tensor(layer["weights"]).reshape(3, 3, channels, layer["out_padded"])
        bias = tensor(layer["biases"])
        result = np.broadcast_to(bias, (height, width, bias.size)).copy()
        for y in range(3):
            for x in range(3):
                result += padded[y:y + height, x:x + width] @ kernels[y, x]
        if layer["relu"]:
            np.maximum(result, 0, out=result)
        planes[layer["name"]] = result
    return decode_light(planes["dec_conv0"][:h, :w, :3]) / scale


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("weights", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    model = args.weights.read_bytes()
    paths = sorted(args.candidate.glob("*.json"))
    if not paths:
        parser.error("Expected HDR capture frames")
    args.output.mkdir(parents=True, exist_ok=False)
    for path in paths:
        frame = json.loads(path.read_text())
        result = infer(model, decode(frame))
        rgba = np.ones((*result.shape[:2], 4), dtype="<f4")
        rgba[:, :, :3] = result
        frame.update(rawBase64=base64.b64encode(rgba).decode(), format="R32G32B32A32_FLOAT",
                     preExposed=False, preExposure=1., bytesPerPixel=16, byteCount=rgba.nbytes,
                     model=MODEL_SHA256)
        (args.output / path.name).write_text(json.dumps(frame))


if __name__ == "__main__":
    main()
