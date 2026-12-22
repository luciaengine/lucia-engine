#!/usr/bin/env python3
"""Train and export packed FP16 weights for Lucia's NeuralLookNode.

Architecture (matches Engine/Modules/Rendering/Shaders/neural_look.comp):
  Layer 1: Conv2d(16 -> 16, kernel_size=3, padding=1) + SiLU
  Layer 2: Conv2d(16 -> 16, kernel_size=1)
  Output channels 0..2: tone residual, 3..5: structure residual, 6: confidence logit.

Weight binary layout (2592 float16 values = 5184 bytes, little-endian):
  - L1 weights: [9, 16, 16] = (tap = dy*3+dx, in_ch, out_ch) -> 2304 halfs
  - L1 bias:    [16]                                         ->   16 halfs
  - L2 weights: [16, 16]    = (in_ch, out_ch)                ->  256 halfs
  - L2 bias:    [16]                                         ->   16 halfs

Load the exported file at runtime with:
  GE_NEURAL_LOOK_WEIGHTS=/path/to/neural_look_weights.bin
"""
import argparse
from pathlib import Path
import struct
import sys

import numpy as np


def export_weights(l1_w: np.ndarray, l1_b: np.ndarray, l2_w: np.ndarray, l2_b: np.ndarray, out_path: Path) -> None:
    """Pack float32/float16 arrays into the exact 5184-byte binary layout expected by NeuralLookNode.

    l1_w: shape (16, 16, 3, 3) PyTorch Conv2d layout [out_ch, in_ch, ky, kx]
    l1_b: shape (16,)
    l2_w: shape (16, 16, 1, 1) or (16, 16) [out_ch, in_ch, ...]
    l2_b: shape (16,)
    """
    assert l1_w.shape == (16, 16, 3, 3), f"Expected (16,16,3,3), got {l1_w.shape}"
    assert l1_b.shape == (16,), f"Expected (16,), got {l1_b.shape}"
    l2_2d = l2_w.reshape(16, 16)
    assert l2_b.shape == (16,), f"Expected (16,), got {l2_b.shape}"

    # Reorder L1 from [out, in, ky, kx] -> [tap=ky*3+kx, in, out]
    l1_reordered = np.transpose(l1_w, (2, 3, 1, 0)).reshape(9, 16, 16)
    # Reorder L2 from [out, in] -> [in, out]
    l2_reordered = np.transpose(l2_2d, (1, 0))

    packed = np.concatenate([
        l1_reordered.astype(np.float16).ravel(),
        l1_b.astype(np.float16).ravel(),
        l2_reordered.astype(np.float16).ravel(),
        l2_b.astype(np.float16).ravel(),
    ])
    assert packed.size == 2592 and packed.nbytes == 5184
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(packed.tobytes())
    print(f"Wrote {packed.nbytes} bytes to {out_path}")


def train(pairs_dir: Path, out_path: Path, epochs: int, lr: float) -> None:
    import torch
    import torch.nn as nn
    from PIL import Image

    class NeuralLookNet(nn.Module):
        def __init__(self):
            super().__init__()
            self.conv1 = nn.Conv2d(16, 16, kernel_size=3, padding=1)
            self.conv2 = nn.Conv2d(16, 16, kernel_size=1)

        def forward(self, feat: torch.Tensor, base_log_rgb: torch.Tensor) -> torch.Tensor:
            h = torch.nn.functional.silu(self.conv1(feat))
            out = self.conv2(h)
            tone = torch.clamp(out[:, 0:3], -0.65, 0.65)
            structure = torch.clamp(out[:, 3:6], -0.45, 0.45)
            conf = 0.5 + 0.5 * torch.tanh(out[:, 6:7])
            return torch.clamp(base_log_rgb + (tone + structure) * conf, min=0.0)

    def load_image(path: Path) -> np.ndarray:
        arr = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32) / 255.0
        # Approximate sRGB -> linear
        return np.power(np.clip(arr, 0.0, 1.0), 2.2)

    inputs = sorted((pairs_dir / "input").glob("*.png"))
    if not inputs:
        raise SystemExit(f"No PNG pairs found under {pairs_dir / 'input'}")

    samples = []
    for inp_path in inputs:
        tgt_path = pairs_dir / "target" / inp_path.name
        if not tgt_path.is_file():
            continue
        x_lin = load_image(inp_path)
        y_lin = load_image(tgt_path)
        x_log = np.log2(1.0 + x_lin)
        y_log = np.log2(1.0 + y_lin)
        lum = 0.2126 * x_log[..., 0:1] + 0.7152 * x_log[..., 1:2] + 0.0722 * x_log[..., 2:3]
        h, w, _ = x_log.shape
        # Approximate quarter-res wide context blur for sssBleed when G-buffer context is absent.
        x_t = torch.from_numpy(x_log.transpose(2, 0, 1)).unsqueeze(0)
        q = torch.nn.functional.avg_pool2d(x_t, kernel_size=4, stride=4, ceil_mode=True)
        q = torch.nn.functional.avg_pool2d(q, kernel_size=5, stride=1, padding=2)
        wide = torch.nn.functional.interpolate(q, size=(h, w), mode="bilinear", align_corners=False)
        wide_np = wide.squeeze(0).numpy().transpose(1, 2, 0)
        sss_bleed = np.clip(wide_np - x_log, 0.0, 2.0)

        # Skin indicator matching neural_look.comp
        tm = x_lin / (1.0 + x_lin)
        s = np.maximum(tm.sum(axis=-1, keepdims=True), 1e-4)
        n = tm / s
        def smoothstep(e0, e1, v):
            t = np.clip((v - e0) / (e1 - e0), 0.0, 1.0)
            return t * t * (3.0 - 2.0 * t)
        skin = (smoothstep(0.35, 0.44, n[..., 0]) * (1.0 - smoothstep(0.56, 0.68, n[..., 0])) *
                smoothstep(0.24, 0.30, n[..., 1]) * (1.0 - smoothstep(0.37, 0.44, n[..., 1])) *
                (1.0 - smoothstep(0.26, 0.34, n[..., 2])))

        feat = np.zeros((h, w, 16), dtype=np.float32)
        feat[..., 0:3] = x_log
        feat[..., 3:4] = lum
        feat[..., 6] = 1.0  # default normal Z
        feat[..., 7] = 0.5  # default roughness
        feat[..., 9] = skin
        feat[..., 10:13] = sss_bleed
        feat[..., 15] = 1.0
        samples.append((
            torch.from_numpy(feat.transpose(2, 0, 1)).unsqueeze(0),
            torch.from_numpy(x_log.transpose(2, 0, 1)).unsqueeze(0),
            torch.from_numpy(y_log.transpose(2, 0, 1)).unsqueeze(0),
        ))

    if not samples:
        raise SystemExit(f"No matching target PNGs found under {pairs_dir / 'target'}")

    device = torch.device("cuda" if torch.cuda.is_available() else ("mps" if torch.backends.mps.is_available() else "cpu"))
    net = NeuralLookNet().to(device)
    opt = torch.optim.Adam(net.parameters(), lr=lr)

    for epoch in range(1, epochs + 1):
        total_loss = 0.0
        for feat, base_log, tgt_log in samples:
            feat, base_log, tgt_log = feat.to(device), base_log.to(device), tgt_log.to(device)
            opt.zero_grad()
            pred = net(feat, base_log)
            loss = torch.nn.functional.l1_loss(pred, tgt_log)
            loss.backward()
            opt.step()
            total_loss += float(loss.item())
        if epoch == 1 or epoch % max(1, epochs // 10) == 0 or epoch == epochs:
            print(f"epoch {epoch:4d}/{epochs}: l1_loss={total_loss / len(samples):.6f}")

    export_weights(
        net.conv1.weight.detach().cpu().numpy(),
        net.conv1.bias.detach().cpu().numpy(),
        net.conv2.weight.detach().cpu().numpy(),
        net.conv2.bias.detach().cpu().numpy(),
        out_path,
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pairs", type=Path, required=True, help="Directory with input/*.png and target/*.png")
    parser.add_argument("--out", type=Path, required=True, help="Output 5184-byte FP16 weight binary")
    parser.add_argument("--epochs", type=int, default=200)
    parser.add_argument("--lr", type=float, default=2e-3)
    args = parser.parse_args()
    train(args.pairs, args.out, args.epochs, args.lr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
