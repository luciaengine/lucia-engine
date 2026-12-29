#!/usr/bin/env python3
"""AF-NTC Joint 5-Channel PBR Neural Texture Compression Codec & Generalized Patch Upscaler.

Designed for 100% mathematical isomorphism with Three.js 0.187.0 TSL/WGSL
(`src/afntc/AFNTCNodeMaterial.ts` + `src/afntc/AFNTCLoader.ts`):
  - Exact periodic-wrapped hardware-equivalent trilinear/mip sampling
  - Exact quantized uint8-grid feature pyramid (RGBA8Unorm compatible)
  - Supports all autoresearch mutations:
      * Single or dual (split fine/semantic) multi-scale feature pyramids
      * Tap count along major axis: 2, 3, 4
      * Tap weighting: uniform, gauss_legendre, gaussian
      * Minor-axis level blending: analytical (trilinear) vs learned blend gate
      * Footprint conditioning: raw3, trig4, jacobian4
      * Feature aggregation: mean vs mean_spread (Toksvig variance cue)
      * Decoder MLP: 32x3, 48x2, 64x2, 80x2, skip connections, FiLM conditioning
      * Activations: relu, silu, relu2, gelu, sin (SIREN)
      * Normal encoding: xy_direct vs octahedral
      * Quantization-aware training (8-bit, 7-bit, 6-bit, 5-bit) + tight bit-packing + zlib
      * Shared cross-material base decoder + per-material pyramid
      * Zero-per-asset Generalized Patch Upscaler (arXiv:2611.07289v2)
"""

from __future__ import annotations

import json
import math
import struct
import zlib
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

AFNTC_MAGIC = b"AFNC"
AFNTC_VERSION = 1


# ---------------------------------------------------------------------------
# Configuration Dataclass (Every Autoresearch Trial is a Pure Config)
# ---------------------------------------------------------------------------
@dataclass
class AFNTCConfig:
    gen_id: str = "gen00_baseline"
    description: str = "Gen-0 vanilla AF-NTC baseline"
    base_res: int = 1024

    # Feature pyramid geometry
    pyr_res: int = 512           # Primary pyramid base resolution (512 -> 20% VRAM uncompressed)
    pyr_channels: int = 4        # 4 = RGBA8Unorm
    aux_res: int = 0             # Optional secondary fine/semantic pyramid (e.g. 1024 with aux_channels=1 or 2)
    aux_channels: int = 0        # 0 (disabled), 1 (R8Unorm), or 2 (RG8Unorm)
    learnable_mips: bool = False # Legacy flag: True -> independent learnable mips
    mip_mode: str = "box"        # "box", "independent", or "residual" (box + learned delta!)
    quant_bits: int = 8          # 8, 7, 6, 5, 4 bits per primary pyramid channel
    aux_quant_bits: int = 0      # 0 = same as quant_bits; else independent bits for aux pyramid
    pyr_channel_bits: Optional[List[int]] = None  # Optional per-channel bit depths (e.g. [6, 5, 5, 4])
    aux_channel_bits: Optional[List[int]] = None  # Optional per-channel bit depths for aux pyramid
    mip_u8_full: bool = False    # Keep reconstructed base_only box mips (levels 1..L-1) at full 8-bit u8!
    entropy_mode: str = "bitpack"  # "bitpack", "planar_avg", or "planar_med" (LOCO-I MED predictor)
    mip_storage: str = "all"     # "all" or "base_only" (deterministic box mip rebuild on load)

    # Anisotropic tap line
    tap_count: int = 2           # Primary pyramid taps along major axis (2..6)
    aux_tap_count: int = 0       # 0 = legacy min(2, tap_count); else explicit aux taps (total <= 6)
    tap_scheme: str = "uniform"  # "uniform", "gauss_legendre", "gaussian"
    learn_taps: bool = False     # Per-material learnable symmetric tap offsets/weights, span & lod bias!
    span_scale: float = 0.85     # Major-axis tap span multiplier
    aux_span_scale: float = 0.0  # 0.0 = same as span_scale; else explicit aux span scale
    span_mode: str = "linear"    # "linear", "excess_sqrt" (Heckbert sqrt(a^2-1)), "excess_blend"
    lod_bias_shift: float = 0.0  # Additive LOD shift for mip sharpness tuning (e.g. -0.25)
    level_blend: str = "trilinear"  # "trilinear" or "learned_2lvl" (requires tap_count <= 3 -> <= 6 taps)
    agg_mode: str = "mean"       # "mean" or "mean_spread" (weighted mean + sub-footprint spread)

    # Conditioning & Decoder MLP
    cond_mode: str = "raw3"      # "raw3", "trig4", "jacobian4", "trig6"
    mlp_hidden: int = 32         # 32, 48, 64, 68, 72, 80 (multiple of 4 for WGSL mat4 SIMD)
    mlp_layers: int = 3          # number of hidden layers (2 or 3)
    activation: str = "relu"     # "relu", "silu", "relu2", "gelu", "sin"
    use_skip: bool = False       # Residual skip between hidden layers
    use_film: bool = False       # FiLM LOD+aspect modulation on hidden layers
    direct_skip: bool = False    # Direct linear shortcut from sampled features -> 8 PBR outputs
    normal_mode: str = "xy_direct"  # "xy_direct" or "oct"

    # Training & Sharing strategy
    loss_mode: str = "mse"       # "mse", "pbr_weighted", "pbr_oklab", "composite_aligned", "log_mse"
    normal_loss_weight: float = 1.0   # Extra channel MSE multiplier on (nx, ny) for composite_aligned
    angular_loss_weight: float = 0.0  # Smooth angular error weight (2*(1-cos)) for composite_aligned
    grazing_loss_weight: float = 0.0  # Extra grazing weight factor for composite_aligned
    frontal_loss_weight: float = 0.0  # Extra frontal (aspect<1.15) weight factor
    entropy_reg: float = 0.0          # Spatial-TV rate proxy on latent pyramid (encourages compressibility!)
    shared_decoder: bool = False # Pre-train shared decoder across 8 train materials
    freeze_shared_decoder: bool = False
    is_patch_upscaler: bool = False  # arXiv:2611.07289v2 zero-per-asset mode
    upscaler_downscale: int = 4  # 4x downscale input (256x256 -> 1024x1024)

    # Optimization hyperparameters
    steps: int = 750
    batch_size: int = 8192
    lr_pyr: float = 0.03
    lr_mlp: float = 0.008
    weight_quant: str = "fp16"   # "fp16" or "int8"
    pool_refreshes: int = 2      # Number of fresh GPU EWA sample pools during training
    pool_size: int = 163840      # Samples per GPU EWA pool
    ewa_taps_maj: int = 8        # Major-axis quadrature taps for on-the-fly EWA training pool
    ewa_taps_min: int = 3        # Minor-axis quadrature taps for on-the-fly EWA training pool
    train_dist: str = "default"  # "default", "balanced", "eval_matched"
    init_mode: str = "legacy"    # "legacy", "normal_aux", "pca"
    post_qat_dec_steps: int = 0  # Decoder-only fine-tuning steps on exact frozen quantized pyramid
    qat_start_frac: float = 0.35 # Fraction of steps before enabling STE QAT
    qat_noise_frac: float = 0.0  # Optional progressive uniform quantization noise start fraction
    warmup_frac: float = 0.0     # Optional linear LR warmup fraction
    weight_decay: float = 0.0

    def effective_mip_mode(self) -> str:
        if self.mip_mode != "box":
            return self.mip_mode
        return "independent" if self.learnable_mips else "box"

    def effective_aux_bits(self) -> int:
        return int(self.aux_quant_bits) if int(self.aux_quant_bits) > 0 else int(self.quant_bits)

    def effective_pyr_channel_bits(self) -> List[int]:
        if self.pyr_channel_bits and len(self.pyr_channel_bits) == self.pyr_channels:
            return [int(b) for b in self.pyr_channel_bits]
        return [int(self.quant_bits)] * int(self.pyr_channels)

    def effective_aux_channel_bits(self) -> List[int]:
        if self.aux_channels <= 0:
            return []
        if self.aux_channel_bits and len(self.aux_channel_bits) == self.aux_channels:
            return [int(b) for b in self.aux_channel_bits]
        return [self.effective_aux_bits()] * int(self.aux_channels)

    def effective_aux_taps(self) -> int:
        if not (self.aux_res > 0 and self.aux_channels > 0):
            return 0
        return int(self.aux_tap_count) if int(self.aux_tap_count) > 0 else min(2, int(self.tap_count))

    def effective_aux_span(self) -> float:
        return float(self.aux_span_scale) if float(self.aux_span_scale) > 0.0 else float(self.span_scale)

    def to_dict(self) -> Dict[str, Any]:
        return asdict(self)


# ---------------------------------------------------------------------------
# Tap Offsets & Weights (Deterministic, Shared Between PyTorch & WGSL)
# ---------------------------------------------------------------------------
def get_tap_offsets_and_weights(tap_count: int, scheme: str) -> Tuple[List[float], List[float]]:
    if tap_count == 1:
        return [0.0], [1.0]
    if scheme == "gauss_legendre":
        pts, wts = np.polynomial.legendre.leggauss(tap_count)
        # Map [-1, 1] -> [-0.5, 0.5]
        offsets = [float(p * 0.5) for p in pts]
        weights = [float(w / np.sum(wts)) for w in wts]
        return offsets, weights
    if scheme == "gaussian":
        pts = np.linspace(-0.5, 0.5, tap_count)
        # Sigma = 0.35 in normalized [-0.5, 0.5] span
        w = np.exp(-0.5 * (pts / 0.35) ** 2)
        w = w / np.sum(w)
        return [float(p) for p in pts], [float(x) for x in w]
    # Default: uniform
    pts = np.linspace(-0.5, 0.5, tap_count) * (1.0 - 1.0 / max(tap_count, 2))
    w = [1.0 / tap_count] * tap_count
    return [float(p) for p in pts], w


# ---------------------------------------------------------------------------
# Exact WGSL Cost Accounting (Matches judge.py)
# ---------------------------------------------------------------------------
def compute_wgsl_cost(cfg: AFNTCConfig) -> Tuple[int, int]:
    """Return exact (macs_per_pixel, texture_taps_per_pixel) for WGSL fragment shader."""
    if cfg.is_patch_upscaler:
        # 5-tap cross on 3 packed PBR textures (albedo, normal, orm) -> wait:
        # Pack into 2 RGBA8 low-res textures (tex0: albedo.rgb+rough, tex1: nx,ny,ao,metal) -> 3 taps each = 6 taps!
        taps = 6
        in_dim = 24 + 4  # 3 anisotropic taps x 8 PBR channels + 4 footprint coords
        dims = [in_dim] + [cfg.mlp_hidden] * cfg.mlp_layers + [8]
        macs = sum(dims[i] * dims[i + 1] for i in range(len(dims) - 1))
        return macs, taps

    # Texture taps
    if cfg.level_blend == "learned_2lvl":
        taps_primary = cfg.tap_count * 2
    else:
        taps_primary = cfg.tap_count
    taps_aux = cfg.effective_aux_taps()
    total_taps = taps_primary + taps_aux

    # Input feature dim
    feat_dim = cfg.pyr_channels * (2 if cfg.agg_mode == "mean_spread" else 1)
    if cfg.aux_res > 0 and cfg.aux_channels > 0:
        feat_dim += cfg.aux_channels * (2 if cfg.agg_mode == "mean_spread" else 1)
    if cfg.cond_mode == "raw3":
        cond_dim = 3
    elif cfg.cond_mode == "trig6":
        cond_dim = 6
    else:
        cond_dim = 4
    in_dim = feat_dim + cond_dim

    dims = [in_dim] + [cfg.mlp_hidden] * cfg.mlp_layers + [8]
    macs = sum(dims[i] * dims[i + 1] for i in range(len(dims) - 1))
    if cfg.use_film:
        # Linear layer from cond_dim -> 2 * mlp_hidden per modulated hidden layer + elementwise mul/add
        film_layers = max(1, cfg.mlp_layers)
        macs += film_layers * (cond_dim * 2 * cfg.mlp_hidden + 2 * cfg.mlp_hidden)
    if cfg.direct_skip:
        macs += feat_dim * 8
    if cfg.level_blend == "learned_2lvl":
        # Tiny 4 -> 1 gate
        macs += cond_dim * 4 + 4
    return int(macs), int(total_taps)


# ---------------------------------------------------------------------------
# Differentiable Periodic Bilinear & Mip Sampling (Exact GPU Hardware Match)
# ---------------------------------------------------------------------------
def sample_periodic_bilinear(tex_1chw: torch.Tensor, uv_n2: torch.Tensor) -> torch.Tensor:
    """Differentiable periodic-wrapped bilinear sample matching WebGPU RepeatWrapping."""
    uv_w = torch.remainder(uv_n2, 1.0)
    padded = F.pad(tex_1chw, (1, 1, 1, 1), mode="circular")
    _, c, hp, wp = padded.shape
    h = hp - 2
    w = wp - 2
    gx = ((uv_w[:, 0] * w + 1.0) / wp) * 2.0 - 1.0
    gy = ((uv_w[:, 1] * h + 1.0) / hp) * 2.0 - 1.0
    grid = torch.stack([gx, gy], dim=-1).view(1, -1, 1, 2)
    out = F.grid_sample(padded, grid, mode="bilinear", padding_mode="border", align_corners=False)
    return out.squeeze(0).squeeze(-1).transpose(0, 1)  # (N, C)


def quantize_ste_u8grid(x: torch.Tensor, bits: int) -> torch.Tensor:
    """Straight-through quantizer snapping [0,1] values to exact RGBA8Unorm grid values.

    For bits=b: q = floor(x * (2^b - 1) + 0.5), u8 = floor(q * 255 / (2^b - 1) + 0.5), x_q = u8 / 255.0.
    Guarantees BIT-EXACT match with WebGPU RGBA8Unorm texture reads and JS Math.floor(v + 0.5)!
    """
    levels = float((1 << bits) - 1)
    x_clamped = x.clamp(0.0, 1.0)
    with torch.no_grad():
        q = torch.floor(x_clamped * levels + 0.5)
        u8 = torch.floor(q * (255.0 / levels) + 0.5)
        x_q = u8 / 255.0
    return x_clamped + (x_q - x_clamped).detach()


def quantize_ste_u8grid_per_channel(
    x: torch.Tensor,
    channel_bits: Sequence[int],
    noise_scale: float = 0.0,
) -> torch.Tensor:
    """Per-channel STE quantizer (or uniform quantization noise when noise_scale > 0 and STE disabled)."""
    if len(set(channel_bits)) == 1:
        b = int(channel_bits[0])
        if noise_scale > 0.0:
            levels = float((1 << b) - 1)
            noise = (torch.rand_like(x) - 0.5) * (noise_scale / levels)
            return (x + noise).clamp(0.0, 1.0)
        return quantize_ste_u8grid(x, b)

    # Per-channel levels vector broadcast over (1, C, H, W)
    lv = torch.tensor(
        [float((1 << int(b)) - 1) for b in channel_bits],
        dtype=x.dtype,
        device=x.device,
    ).view(1, -1, 1, 1)
    x_clamped = x.clamp(0.0, 1.0)
    if noise_scale > 0.0:
        noise = (torch.rand_like(x_clamped) - 0.5) * (noise_scale / lv)
        return (x_clamped + noise).clamp(0.0, 1.0)
    with torch.no_grad():
        q = torch.floor(x_clamped * lv + 0.5)
        u8 = torch.floor(q * (255.0 / lv) + 0.5)
        x_q = u8 / 255.0
    return x_clamped + (x_q - x_clamped).detach()


# ---------------------------------------------------------------------------
# Footprint Conditioning & Activation Helpers (Exact WGSL Mirrors)
# ---------------------------------------------------------------------------
def encode_footprint(
    minor_lod: torch.Tensor,  # (N,)
    aspect: torch.Tensor,     # (N,)
    theta: torch.Tensor,      # (N,) in radians
    mode: str,
) -> torch.Tensor:
    lod_n = minor_lod.clamp(0.0, 6.0) / 4.0
    asp_c = aspect.clamp(1.0, 16.0)
    log_a = torch.log2(asp_c) / 4.0
    if mode == "raw3":
        # Normalize theta modulo pi to [0, 1]
        th_n = torch.remainder(theta, math.pi) / math.pi
        return torch.stack([lod_n, log_a, th_n], dim=-1)
    if mode == "trig4":
        c2 = torch.cos(2.0 * theta)
        s2 = torch.sin(2.0 * theta)
        return torch.stack([lod_n, log_a, c2, s2], dim=-1)
    if mode == "trig6":
        c2 = torch.cos(2.0 * theta)
        s2 = torch.sin(2.0 * theta)
        lod_x_loga = lod_n * log_a
        excess = torch.sqrt(torch.clamp(asp_c * asp_c - 1.0, min=0.0)) / 12.0
        return torch.stack([lod_n, log_a, c2, s2, lod_x_loga, excess], dim=-1)
    if mode == "jacobian4":
        # Normalized anisotropic covariance tensor in unit-minor coordinates:
        # e = (aspect - 1) / (aspect + 1) in [0, 1)
        ecc = (asp_c - 1.0) / (asp_c + 1.0)
        c2 = torch.cos(2.0 * theta)
        s2 = torch.sin(2.0 * theta)
        j_xx = 0.5 * (1.0 + ecc * c2)
        j_yy = 0.5 * (1.0 - ecc * c2)
        j_xy = 0.5 * ecc * s2
        return torch.stack([lod_n, j_xx, j_xy, j_yy], dim=-1)
    raise ValueError(f"Unknown cond_mode: {mode}")


def apply_activation(x: torch.Tensor, name: str) -> torch.Tensor:
    if name == "relu":
        return F.relu(x)
    if name == "silu":
        return x * torch.sigmoid(x)
    if name == "relu2":
        r = F.relu(x)
        return r * r
    if name == "gelu":
        # Fast sigmoid GELU matching WGSL: x * sigmoid(1.702 * x)
        return x * torch.sigmoid(1.702 * x)
    if name == "sin":
        return torch.sin(x)
    raise ValueError(f"Unknown activation: {name}")


def decode_oct_to_nxny_enc(oct_uv: torch.Tensor) -> torch.Tensor:
    """Decode octahedral (u, v) in [-1, 1]^2 (hemisphere) to [0, 1]-encoded (nx, ny)."""
    u = oct_uv[:, 0]
    v = oct_uv[:, 1]
    nz = 1.0 - torch.abs(u) - torch.abs(v)
    # Hemisphere fold: keep nz >= 0 smoothly
    t = torch.clamp(-nz, min=0.0)
    nx = u + torch.where(u >= 0.0, -t, t)
    ny = v + torch.where(v >= 0.0, -t, t)
    nz = torch.clamp(nz, min=0.05)
    inv = torch.rsqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    nx_u = nx * inv
    ny_u = ny * inv
    return torch.stack([nx_u * 0.5 + 0.5, ny_u * 0.5 + 0.5], dim=-1).clamp(0.0, 1.0)


# ---------------------------------------------------------------------------
# Multi-Scale Quantized Feature Pyramid Module
# ---------------------------------------------------------------------------
class FeaturePyramid(nn.Module):
    def __init__(
        self,
        base_res: int,
        channels: int,
        mip_mode: str,
        quant_bits: int,
        *,
        channel_bits: Optional[Sequence[int]] = None,
        mip_u8_full: bool = False,
        entropy_mode: str = "planar_avg",
    ):
        super().__init__()
        self.base_res = int(base_res)
        self.channels = int(channels)
        self.mip_mode = str(mip_mode)  # "box", "independent", "residual"
        self.learnable_mips = self.mip_mode in ("independent", "residual")
        self.quant_bits = int(quant_bits)
        self.channel_bits = (
            [int(b) for b in channel_bits]
            if (channel_bits is not None and len(channel_bits) == self.channels)
            else [int(quant_bits)] * self.channels
        )
        self.mip_u8_full = bool(mip_u8_full)
        self.entropy_mode = str(entropy_mode)

        self.num_mips = int(round(math.log2(self.base_res))) + 1
        # Store raw unconstrained logits -> sigmoid -> [0, 1] -> quantize_ste_u8grid
        if self.mip_mode == "independent":
            self.levels = nn.ParameterList()
            res = self.base_res
            for _ in range(self.num_mips):
                p = nn.Parameter(torch.randn(1, self.channels, res, res) * 0.25)
                self.levels.append(p)
                res = max(1, res // 2)
        elif self.mip_mode == "residual":
            # Level 0 is base logits; levels 1..L-1 are zero-initialized residual deltas over box avg_pool2d!
            self.levels = nn.ParameterList()
            res = self.base_res
            for idx in range(self.num_mips):
                if idx == 0:
                    p = nn.Parameter(torch.randn(1, self.channels, res, res) * 0.25)
                else:
                    p = nn.Parameter(torch.zeros(1, self.channels, res, res))
                self.levels.append(p)
                res = max(1, res // 2)
        else:
            self.levels = nn.ParameterList([
                nn.Parameter(torch.randn(1, self.channels, self.base_res, self.base_res) * 0.25)
            ])

    def get_quantized_mips(
        self,
        apply_quant: bool = True,
        noise_scale: float = 0.0,
    ) -> List[torch.Tensor]:
        mips: List[torch.Tensor] = []
        if self.mip_mode == "independent":
            for p in self.levels:
                x = torch.sigmoid(p)
                if apply_quant:
                    x = quantize_ste_u8grid_per_channel(x, self.channel_bits)
                elif noise_scale > 0.0:
                    x = quantize_ste_u8grid_per_channel(x, self.channel_bits, noise_scale=noise_scale)
                mips.append(x)
        elif self.mip_mode == "residual":
            x0 = torch.sigmoid(self.levels[0])
            if apply_quant:
                x0 = quantize_ste_u8grid_per_channel(x0, self.channel_bits)
            elif noise_scale > 0.0:
                x0 = quantize_ste_u8grid_per_channel(x0, self.channel_bits, noise_scale=noise_scale)
            mips.append(x0)
            curr = x0
            for idx in range(1, self.num_mips):
                box = F.avg_pool2d(curr, kernel_size=2, stride=2)
                curr = (box + 0.25 * torch.tanh(self.levels[idx])).clamp(0.0, 1.0)
                if apply_quant:
                    curr = quantize_ste_u8grid_per_channel(curr, self.channel_bits)
                mips.append(curr)
        else:
            x0 = torch.sigmoid(self.levels[0])
            if apply_quant:
                x0 = quantize_ste_u8grid_per_channel(x0, self.channel_bits)
            elif noise_scale > 0.0:
                x0 = quantize_ste_u8grid_per_channel(x0, self.channel_bits, noise_scale=noise_scale)
            mips.append(x0)
            curr = x0
            for _ in range(1, self.num_mips):
                curr = F.avg_pool2d(curr, kernel_size=2, stride=2)
                if apply_quant:
                    if self.mip_u8_full:
                        curr = quantize_ste_u8grid(curr, 8)
                    else:
                        curr = quantize_ste_u8grid_per_channel(curr, self.channel_bits)
                mips.append(curr)
        return mips

    def spatial_tv_loss(self) -> torch.Tensor:
        """Differentiable 2D predictor residual L1 proxy matching planar_avg or planar_med entropy coding."""
        x0 = torch.sigmoid(self.levels[0])
        if x0.shape[2] < 2 or x0.shape[3] < 2:
            return x0.new_tensor(0.0)
        a = x0[:, :, 1:, :-1]   # left
        b = x0[:, :, :-1, 1:]   # up
        if self.entropy_mode == "planar_med":
            c = x0[:, :, :-1, :-1]  # up-left
            mn = torch.minimum(a, b)
            mx = torch.maximum(a, b)
            pred = torch.where(c >= mx, mn, torch.where(c <= mn, mx, a + b - c))
        else:
            pred = 0.5 * (a + b)
        return torch.mean(torch.abs(x0[:, :, 1:, 1:] - pred))

    def sample_level_trilinear(
        self,
        mips: List[torch.Tensor],
        uv: torch.Tensor,   # (N, 2)
        lod: torch.Tensor,  # (N,)
    ) -> torch.Tensor:
        max_lvl = len(mips) - 1
        lod_c = lod.clamp(0.0, float(max_lvl))
        l0 = torch.floor(lod_c).long()
        l1 = torch.clamp(l0 + 1, max=max_lvl)
        frac = (lod_c - l0.float()).unsqueeze(-1)

        out0 = torch.zeros(uv.shape[0], self.channels, device=uv.device, dtype=mips[0].dtype)
        out1 = torch.zeros_like(out0)
        # Iterate only over unique mip levels present in batch (super fast on GPU!)
        for lvl in range(len(mips)):
            m0 = (l0 == lvl)
            if m0.any():
                out0[m0] = sample_periodic_bilinear(mips[lvl], uv[m0])
            m1 = (l1 == lvl)
            if m1.any():
                out1[m1] = sample_periodic_bilinear(mips[lvl], uv[m1])
        return out0 * (1.0 - frac) + out1 * frac

    def sample_two_levels(
        self,
        mips: List[torch.Tensor],
        uv: torch.Tensor,
        lod: torch.Tensor,
    ) -> Tuple[torch.Tensor, torch.Tensor, torch.Tensor]:
        max_lvl = len(mips) - 1
        lod_c = lod.clamp(0.0, float(max_lvl))
        l0 = torch.floor(lod_c).long()
        l1 = torch.clamp(l0 + 1, max=max_lvl)
        frac = (lod_c - l0.float()).unsqueeze(-1)

        out0 = torch.zeros(uv.shape[0], self.channels, device=uv.device, dtype=mips[0].dtype)
        out1 = torch.zeros_like(out0)
        for lvl in range(len(mips)):
            m0 = (l0 == lvl)
            if m0.any():
                out0[m0] = sample_periodic_bilinear(mips[lvl], uv[m0])
            m1 = (l1 == lvl)
            if m1.any():
                out1[m1] = sample_periodic_bilinear(mips[lvl], uv[m1])
        return out0, out1, frac


# ---------------------------------------------------------------------------
# WGSL-Native Decoder MLP
# ---------------------------------------------------------------------------
class AFNTCDecoderMLP(nn.Module):
    def __init__(self, in_dim: int, cond_dim: int, cfg: AFNTCConfig):
        super().__init__()
        self.cfg = cfg
        self.in_dim = in_dim
        self.cond_dim = cond_dim
        self.feat_dim = in_dim - cond_dim
        self.hidden = cfg.mlp_hidden
        self.num_layers = cfg.mlp_layers
        self.activation = cfg.activation
        self.use_skip = cfg.use_skip
        self.use_film = cfg.use_film
        self.direct_skip = cfg.direct_skip
        self.normal_mode = cfg.normal_mode

        layers: List[nn.Linear] = []
        d = in_dim
        for _ in range(self.num_layers):
            layers.append(nn.Linear(d, self.hidden))
            d = self.hidden
        self.hidden_layers = nn.ModuleList(layers)
        self.out_layer = nn.Linear(self.hidden, 8)

        if self.direct_skip:
            self.direct_layer = nn.Linear(self.feat_dim, 8, bias=False)
            nn.init.zeros_(self.direct_layer.weight)
        else:
            self.direct_layer = None

        if self.use_film:
            self.film_layers = nn.ModuleList([
                nn.Linear(cond_dim, 2 * self.hidden) for _ in range(self.num_layers)
            ])
            # Initialize FiLM close to identity (gamma=1, beta=0)
            for fl in self.film_layers:
                nn.init.zeros_(fl.weight)
                nn.init.zeros_(fl.bias)
                with torch.no_grad():
                    fl.bias[:self.hidden].fill_(1.0)
        else:
            self.film_layers = nn.ModuleList()

        if cfg.level_blend == "learned_2lvl":
            self.blend_fc1 = nn.Linear(cond_dim, 4)
            self.blend_fc2 = nn.Linear(4, 1)
            nn.init.zeros_(self.blend_fc2.weight)
            nn.init.zeros_(self.blend_fc2.bias)
        else:
            self.blend_fc1 = None
            self.blend_fc2 = None

        # Careful initialization for SIREN if sin activation is used
        if self.activation == "sin":
            for i, lin in enumerate(self.hidden_layers):
                bound = (1.0 / lin.in_features) if i == 0 else math.sqrt(6.0 / lin.in_features)
                nn.init.uniform_(lin.weight, -bound, bound)

    def compute_blend_delta(self, cond: torch.Tensor) -> torch.Tensor:
        assert self.blend_fc1 is not None and self.blend_fc2 is not None
        h = F.relu(self.blend_fc1(cond))
        return 0.35 * torch.tanh(self.blend_fc2(h))

    def forward(self, x_in: torch.Tensor, cond: torch.Tensor) -> torch.Tensor:
        h = x_in
        for idx, lin in enumerate(self.hidden_layers):
            prev = h
            h = lin(h)
            if self.use_film:
                gb = self.film_layers[idx](cond)
                gamma = gb[:, :self.hidden]
                beta = gb[:, self.hidden:]
                h = h * gamma + beta
            h = apply_activation(h, self.activation)
            if self.use_skip and idx > 0 and prev.shape == h.shape:
                h = h + prev
        raw = self.out_layer(h)
        if self.direct_layer is not None:
            raw = raw + self.direct_layer(x_in[:, :self.feat_dim])
        if self.normal_mode == "oct":
            alb_rm = torch.sigmoid(raw[:, 0:5])
            nrm_enc = decode_oct_to_nxny_enc(torch.tanh(raw[:, 5:7]))
            ao_h = torch.sigmoid(raw[:, 7:8])
            return torch.cat([alb_rm, nrm_enc, ao_h], dim=-1)
        return torch.sigmoid(raw)


# ---------------------------------------------------------------------------
# Full Joint 5-Channel PBR AF-NTC Codec Module
# ---------------------------------------------------------------------------
class AFNTCModel(nn.Module):
    def __init__(self, cfg: AFNTCConfig, shared_decoder: Optional[AFNTCDecoderMLP] = None):
        super().__init__()
        self.cfg = cfg
        eff_mip_mode = cfg.effective_mip_mode()
        self.pyr = FeaturePyramid(
            cfg.pyr_res,
            cfg.pyr_channels,
            eff_mip_mode,
            cfg.quant_bits,
            channel_bits=cfg.effective_pyr_channel_bits(),
            mip_u8_full=cfg.mip_u8_full,
            entropy_mode=cfg.entropy_mode,
        )
        self.has_aux = cfg.aux_res > 0 and cfg.aux_channels > 0
        if self.has_aux:
            self.aux_pyr = FeaturePyramid(
                cfg.aux_res,
                cfg.aux_channels,
                eff_mip_mode,
                cfg.effective_aux_bits(),
                channel_bits=cfg.effective_aux_channel_bits(),
                mip_u8_full=cfg.mip_u8_full,
                entropy_mode=cfg.entropy_mode,
            )
        else:
            self.aux_pyr = None

        offsets, weights = get_tap_offsets_and_weights(cfg.tap_count, cfg.tap_scheme)
        self.register_buffer("tap_offsets", torch.tensor(offsets, dtype=torch.float32))
        self.register_buffer("tap_weights", torch.tensor(weights, dtype=torch.float32))

        if self.has_aux:
            aux_taps = cfg.effective_aux_taps()
            a_off, a_wt = get_tap_offsets_and_weights(aux_taps, cfg.tap_scheme)
            self.register_buffer("aux_offsets", torch.tensor(a_off, dtype=torch.float32))
            self.register_buffer("aux_weights", torch.tensor(a_wt, dtype=torch.float32))

        self.learn_taps = bool(cfg.learn_taps)
        if self.learn_taps:
            self.raw_tap_offsets = nn.Parameter(torch.tensor(offsets, dtype=torch.float32))
            self.raw_tap_w_logits = nn.Parameter(torch.log(torch.tensor(weights, dtype=torch.float32).clamp(min=1e-4)))
            self.raw_log_span = nn.Parameter(torch.tensor(math.log(max(cfg.span_scale, 0.25)), dtype=torch.float32))
            self.raw_lod_shift = nn.Parameter(torch.tensor(float(cfg.lod_bias_shift), dtype=torch.float32))
            if self.has_aux:
                self.raw_aux_offsets = nn.Parameter(torch.tensor(a_off, dtype=torch.float32))
                self.raw_aux_w_logits = nn.Parameter(torch.log(torch.tensor(a_wt, dtype=torch.float32).clamp(min=1e-4)))
                self.raw_log_aux_span = nn.Parameter(
                    torch.tensor(math.log(max(cfg.effective_aux_span(), 0.25)), dtype=torch.float32)
                )

        feat_dim = cfg.pyr_channels * (2 if cfg.agg_mode == "mean_spread" else 1)
        if self.has_aux:
            feat_dim += cfg.aux_channels * (2 if cfg.agg_mode == "mean_spread" else 1)
        if cfg.cond_mode == "raw3":
            cond_dim = 3
        elif cfg.cond_mode == "trig6":
            cond_dim = 6
        else:
            cond_dim = 4

        if shared_decoder is not None:
            self.decoder = shared_decoder
        else:
            self.decoder = AFNTCDecoderMLP(feat_dim + cond_dim, cond_dim, cfg)

        self.pyr_lod_bias = math.log2(float(cfg.base_res) / float(cfg.pyr_res))
        self.aux_lod_bias = math.log2(float(cfg.base_res) / float(cfg.aux_res)) if self.has_aux else 0.0

    def get_effective_taps(self) -> Tuple[
        torch.Tensor, torch.Tensor, torch.Tensor, torch.Tensor,
        Optional[torch.Tensor], Optional[torch.Tensor], Optional[torch.Tensor],
    ]:
        """Return (tap_offsets, tap_weights, span_scale, lod_shift, aux_offsets, aux_weights, aux_span)."""
        if not self.learn_taps:
            dev = self.tap_offsets.device
            span = torch.tensor(float(self.cfg.span_scale), dtype=torch.float32, device=dev)
            lod_s = torch.tensor(float(self.cfg.lod_bias_shift), dtype=torch.float32, device=dev)
            if self.has_aux:
                aux_span = torch.tensor(float(self.cfg.effective_aux_span()), dtype=torch.float32, device=dev)
                return self.tap_offsets, self.tap_weights, span, lod_s, self.aux_offsets, self.aux_weights, aux_span
            return self.tap_offsets, self.tap_weights, span, lod_s, None, None, None

        # Exact antisymmetric offsets + symmetric normalized weights -> zero phase shift!
        t_off = 0.5 * (self.raw_tap_offsets - torch.flip(self.raw_tap_offsets, dims=[0]))
        t_off = t_off.clamp(-0.85, 0.85)
        w_sym = 0.5 * (self.raw_tap_w_logits + torch.flip(self.raw_tap_w_logits, dims=[0]))
        t_wt = torch.softmax(w_sym, dim=0)
        span = torch.exp(self.raw_log_span).clamp(0.4, 2.5)
        lod_s = self.raw_lod_shift.clamp(-1.0, 1.0)
        if self.has_aux:
            a_off = 0.5 * (self.raw_aux_offsets - torch.flip(self.raw_aux_offsets, dims=[0]))
            a_off = a_off.clamp(-0.85, 0.85)
            aw_sym = 0.5 * (self.raw_aux_w_logits + torch.flip(self.raw_aux_w_logits, dims=[0]))
            a_wt = torch.softmax(aw_sym, dim=0)
            a_span = torch.exp(self.raw_log_aux_span).clamp(0.4, 2.5)
            return t_off, t_wt, span, lod_s, a_off, a_wt, a_span
        return t_off, t_wt, span, lod_s, None, None, None

    def _compute_span_factor(self, aspect: torch.Tensor) -> torch.Tensor:
        asp = aspect.clamp(1.0, 16.0)
        if self.cfg.span_mode == "excess_sqrt":
            # Heckbert EWA excess major-axis variance: sqrt(aspect^2 - 1), exact 0 at frontal aspect=1!
            return torch.sqrt(torch.clamp(asp * asp - 1.0, min=0.0))
        if self.cfg.span_mode == "excess_blend":
            return torch.sqrt(torch.clamp(asp * asp - 0.75, min=0.0))
        return asp

    def _sample_aniso_pyramid(
        self,
        pyr: FeaturePyramid,
        mips: List[torch.Tensor],
        uv: torch.Tensor,
        minor_lod: torch.Tensor,
        aspect: torch.Tensor,
        theta: torch.Tensor,
        lod_bias: float,
        offsets: torch.Tensor,
        weights: torch.Tensor,
        blend_delta: Optional[torch.Tensor],
        span_scale_override: Optional[Any] = None,
        lod_shift_override: Optional[Any] = None,
    ) -> torch.Tensor:
        # Major-axis span in UV units
        sc = float(self.cfg.span_scale) if span_scale_override is None else span_scale_override
        lod_s = float(self.cfg.lod_bias_shift) if lod_shift_override is None else lod_shift_override
        asp_eff = self._compute_span_factor(aspect)
        span = (sc * asp_eff * torch.pow(2.0, minor_lod)) / float(self.cfg.base_res)
        dx = torch.cos(theta) * span
        dy = torch.sin(theta) * span
        lod_pyr = minor_lod - lod_bias + lod_s

        taps: List[torch.Tensor] = []
        for k in range(offsets.shape[0]):
            t = offsets[k]
            uv_k = torch.stack([uv[:, 0] + t * dx, uv[:, 1] + t * dy], dim=-1)
            if blend_delta is not None:
                v0, v1, frac = pyr.sample_two_levels(mips, uv_k, lod_pyr)
                w = (frac + blend_delta).clamp(0.0, 1.0)
                fk = v0 * (1.0 - w) + v1 * w
            else:
                fk = pyr.sample_level_trilinear(mips, uv_k, lod_pyr)
            taps.append(fk)

        # Weighted mean in [-1, 1] (centered from [0, 1] RGBA8Unorm)
        mean = torch.zeros_like(taps[0])
        for k in range(len(taps)):
            mean = mean + weights[k] * (taps[k] * 2.0 - 1.0)

        if self.cfg.agg_mode == "mean_spread":
            var = torch.zeros_like(mean)
            for k in range(len(taps)):
                diff = (taps[k] * 2.0 - 1.0) - mean
                var = var + weights[k] * (diff * diff)
            spread = torch.sqrt(var + 1e-4)
            return torch.cat([mean, spread], dim=-1)
        return mean

    def forward(
        self,
        uv: torch.Tensor,         # (N, 2)
        minor_lod: torch.Tensor,  # (N,)
        aspect: torch.Tensor,     # (N,)
        theta: torch.Tensor,      # (N,)
        *,
        apply_quant: bool = True,
        noise_scale: float = 0.0,
        cached_mips: Optional[Tuple[List[torch.Tensor], Optional[List[torch.Tensor]]]] = None,
    ) -> torch.Tensor:
        cond = encode_footprint(minor_lod, aspect, theta, self.cfg.cond_mode)
        blend_delta = (
            self.decoder.compute_blend_delta(cond)
            if self.cfg.level_blend == "learned_2lvl"
            else None
        )

        if cached_mips is not None:
            mips, aux_mips = cached_mips
        else:
            mips = self.pyr.get_quantized_mips(apply_quant=apply_quant, noise_scale=noise_scale)
            aux_mips = (
                self.aux_pyr.get_quantized_mips(apply_quant=apply_quant, noise_scale=noise_scale)
                if self.aux_pyr is not None
                else None
            )

        t_off, t_wt, span_sc, lod_s, a_off, a_wt, a_span = self.get_effective_taps()
        feat = self._sample_aniso_pyramid(
            self.pyr, mips, uv, minor_lod, aspect, theta,
            self.pyr_lod_bias, t_off, t_wt, blend_delta,
            span_scale_override=span_sc,
            lod_shift_override=lod_s,
        )
        if self.aux_pyr is not None and aux_mips is not None and a_off is not None and a_wt is not None:
            aux_feat = self._sample_aniso_pyramid(
                self.aux_pyr, aux_mips, uv, minor_lod, aspect, theta,
                self.aux_lod_bias, a_off, a_wt, None,
                span_scale_override=a_span,
                lod_shift_override=lod_s,
            )
            feat = torch.cat([feat, aux_feat], dim=-1)

        x_in = torch.cat([feat, cond], dim=-1)
        return self.decoder(x_in, cond)


# ---------------------------------------------------------------------------
# Zero-Per-Asset Generalized Patch Upscaler (arXiv:2611.07289v2)
# ---------------------------------------------------------------------------
class GeneralizedPatchUpscaler(nn.Module):
    """Single shared MLP trained across 8 train materials that upscales any
    unseen low-res (256x256) PBR texture anisotropically with ZERO per-asset training."""

    def __init__(self, cfg: AFNTCConfig):
        super().__init__()
        self.cfg = cfg
        offsets, weights = get_tap_offsets_and_weights(3, "gauss_legendre")
        self.register_buffer("tap_offsets", torch.tensor(offsets, dtype=torch.float32))
        self.register_buffer("tap_weights", torch.tensor(weights, dtype=torch.float32))
        in_dim = 3 * 8 + 4  # 3 anisotropic taps of 8 PBR channels + trig4 footprint
        self.mlp = AFNTCDecoderMLP(in_dim, 4, AFNTCConfig(
            mlp_hidden=cfg.mlp_hidden,
            mlp_layers=cfg.mlp_layers,
            activation=cfg.activation,
            use_skip=cfg.use_skip,
            use_film=cfg.use_film,
            normal_mode="xy_direct",
            cond_mode="trig4",
            level_blend="trilinear",
        ))

    def forward(
        self,
        lowres_mips: List[torch.Tensor],  # mip chain of 256x256 8-ch texture
        uv: torch.Tensor,
        minor_lod: torch.Tensor,
        aspect: torch.Tensor,
        theta: torch.Tensor,
    ) -> torch.Tensor:
        cond = encode_footprint(minor_lod, aspect, theta, "trig4")
        span = (0.85 * aspect.clamp(1.0, 16.0) * torch.pow(2.0, minor_lod)) / float(self.cfg.base_res)
        dx = torch.cos(theta) * span
        dy = torch.sin(theta) * span
        lod_low = minor_lod - math.log2(float(self.cfg.upscaler_downscale))

        # Helper to trilinearly sample 8ch mip chain
        max_lvl = len(lowres_mips) - 1
        lod_c = lod_low.clamp(0.0, float(max_lvl))
        l0 = torch.floor(lod_c).long()
        l1 = torch.clamp(l0 + 1, max=max_lvl)
        frac = (lod_c - l0.float()).unsqueeze(-1)

        taps = []
        base_avg = torch.zeros(uv.shape[0], 8, device=uv.device, dtype=torch.float32)
        for k in range(3):
            t = self.tap_offsets[k]
            uv_k = torch.stack([uv[:, 0] + t * dx, uv[:, 1] + t * dy], dim=-1)
            o0 = torch.zeros(uv.shape[0], 8, device=uv.device, dtype=torch.float32)
            o1 = torch.zeros_like(o0)
            for lvl in range(len(lowres_mips)):
                m0 = (l0 == lvl)
                if m0.any():
                    o0[m0] = sample_periodic_bilinear(lowres_mips[lvl], uv_k[m0])
                m1 = (l1 == lvl)
                if m1.any():
                    o1[m1] = sample_periodic_bilinear(lowres_mips[lvl], uv_k[m1])
            fk = o0 * (1.0 - frac) + o1 * frac
            taps.append(fk * 2.0 - 1.0)
            base_avg = base_avg + self.tap_weights[k] * fk

        x_in = torch.cat(taps + [cond], dim=-1)
        # Residual refinement over anisotropic low-res tap average
        pred = self.mlp(x_in, cond)
        return (0.5 * base_avg + 0.5 * pred).clamp(0.0, 1.0)


# ---------------------------------------------------------------------------
# Bit-Packing & Binary `.afntc` Serialization / Deserialization
# ---------------------------------------------------------------------------
def pack_bits_u8(values_u8: np.ndarray, bits: int) -> bytes:
    """Pack uint8 values in [0, 2^bits - 1] tightly into a little-endian bitstream."""
    flat = np.ascontiguousarray(values_u8.reshape(-1), dtype=np.uint8)
    if bits == 8:
        return flat.tobytes()
    n = flat.size
    out_len = (n * bits + 7) // 8
    out = bytearray(out_len)
    bit_pos = 0
    mask = (1 << bits) - 1
    # Vectorized bit packing using numpy for speed!
    # Pack in chunks of 8 values -> `bits` bytes
    pad = (-n) % 8
    if pad:
        flat = np.concatenate([flat, np.zeros(pad, dtype=np.uint8)])
    chunks = flat.reshape(-1, 8).astype(np.uint64)
    acc = np.zeros(chunks.shape[0], dtype=np.uint64)
    for i in range(8):
        acc |= (chunks[:, i] & mask) << np.uint64(i * bits)
    # Extract `bits` bytes per 8-value group
    raw_bytes = acc.view(np.uint8).reshape(-1, 8)[:, :bits].reshape(-1)
    return bytes(raw_bytes[:out_len].tobytes())


def unpack_bits_u8(data: bytes, count: int, bits: int) -> np.ndarray:
    """Inverse of pack_bits_u8: unpack `count` integers in [0, 2^bits - 1]."""
    if bits == 8:
        return np.frombuffer(data, dtype=np.uint8, count=count).copy()
    groups = (count + 7) // 8
    needed_bytes = groups * bits
    buf = np.zeros(groups * 8, dtype=np.uint8)
    src = np.frombuffer(data, dtype=np.uint8)
    tmp = np.zeros(needed_bytes, dtype=np.uint8)
    tmp[: min(len(src), needed_bytes)] = src[: min(len(src), needed_bytes)]
    buf_2d = buf.reshape(groups, 8)
    buf_2d[:, :bits] = tmp.reshape(groups, bits)
    acc = buf.view(np.uint64)
    mask = np.uint64((1 << bits) - 1)
    out = np.empty((groups, 8), dtype=np.uint8)
    for i in range(8):
        out[:, i] = ((acc >> np.uint64(i * bits)) & mask).astype(np.uint8)
    return out.reshape(-1)[:count].copy()


def encode_planar_avg_u8(q_hwc: np.ndarray, bits: int) -> bytes:
    """Lossless planar 2D Avg-predictor + zigzag residual encoding (PNG-style, byte-aligned for zlib)."""
    h, w, c = q_hwc.shape
    mask = (1 << bits) - 1
    half = 1 << (bits - 1)
    out = bytearray()
    for ch in range(c):
        pl = q_hwc[:, :, ch].astype(np.int32)
        pred = np.zeros_like(pl)
        if w > 1:
            pred[0, 1:] = pl[0, :-1]
        if h > 1:
            pred[1:, 0] = pl[:-1, 0]
        if h > 1 and w > 1:
            pred[1:, 1:] = (pl[1:, :-1] + pl[:-1, 1:]) >> 1
        d = (pl - pred) & mask
        s = np.where(d >= half, d - (mask + 1), d)
        zz = np.where(s >= 0, 2 * s, -2 * s - 1).astype(np.uint8)
        out.extend(zz.tobytes())
    return bytes(out)


def decode_planar_avg_u8(data: bytes, h: int, w: int, c: int, bits: int) -> np.ndarray:
    """Exact bit-for-bit inverse of encode_planar_avg_u8."""
    mask = (1 << bits) - 1
    zz_all = np.frombuffer(data, dtype=np.uint8, count=h * w * c).reshape(c, h, w)
    s_all = np.where((zz_all & 1) == 0, zz_all.astype(np.int32) >> 1, -((zz_all.astype(np.int32) + 1) >> 1))
    out = np.empty((h, w, c), dtype=np.uint8)
    for ch in range(c):
        s_ch = s_all[ch]
        pl = np.empty((h, w), dtype=np.int32)
        # Row 0: pure horizontal prefix sum (vectorized!)
        pl[0, :] = np.cumsum(s_ch[0, :]) & mask
        if h > 1:
            # Remaining rows: fast Python list scanline (~35ms for 1024x1024)
            s_list = s_ch.tolist()
            prev_row = pl[0, :].tolist()
            for y in range(1, h):
                sr = s_list[y]
                cur = [0] * w
                v = (prev_row[0] + sr[0]) & mask
                cur[0] = v
                for x in range(1, w):
                    v = (((v + prev_row[x]) >> 1) + sr[x]) & mask
                    cur[x] = v
                pl[y, :] = cur
                prev_row = cur
        out[:, :, ch] = pl.astype(np.uint8)
    return np.ascontiguousarray(out)


def encode_planar_med_u8(q_hwc: np.ndarray, channel_bits: Sequence[int]) -> bytes:
    """Lossless planar LOCO-I / PNG Median Edge Detector (MED) predictor + zigzag residuals (per-channel bits)."""
    h, w, c = q_hwc.shape
    out = bytearray()
    for ch in range(c):
        b = int(channel_bits[ch])
        mask = (1 << b) - 1
        half = 1 << (b - 1)
        pl = q_hwc[:, :, ch].astype(np.int32)
        pred = np.zeros_like(pl)
        if w > 1:
            pred[0, 1:] = pl[0, :-1]
        if h > 1:
            pred[1:, 0] = pl[:-1, 0]
        if h > 1 and w > 1:
            a = pl[1:, :-1]   # left
            up = pl[:-1, 1:]  # top
            tl = pl[:-1, :-1] # top-left
            mn = np.minimum(a, up)
            mx = np.maximum(a, up)
            pred[1:, 1:] = np.where(tl >= mx, mn, np.where(tl <= mn, mx, a + up - tl))
        d = (pl - pred) & mask
        s = np.where(d >= half, d - (mask + 1), d)
        zz = np.where(s >= 0, 2 * s, -2 * s - 1).astype(np.uint8)
        out.extend(zz.tobytes())
    return bytes(out)


def decode_planar_med_u8(data: bytes, h: int, w: int, c: int, channel_bits: Sequence[int]) -> np.ndarray:
    """Exact bit-for-bit inverse of encode_planar_med_u8."""
    zz_all = np.frombuffer(data, dtype=np.uint8, count=h * w * c).reshape(c, h, w)
    s_all = np.where((zz_all & 1) == 0, zz_all.astype(np.int32) >> 1, -((zz_all.astype(np.int32) + 1) >> 1))
    out = np.empty((h, w, c), dtype=np.uint8)
    for ch in range(c):
        b = int(channel_bits[ch])
        mask = (1 << b) - 1
        s_ch = s_all[ch]
        pl = np.empty((h, w), dtype=np.int32)
        pl[0, :] = np.cumsum(s_ch[0, :]) & mask
        if h > 1:
            s_list = s_ch.tolist()
            prev_row = pl[0, :].tolist()
            for y in range(1, h):
                sr = s_list[y]
                cur = [0] * w
                v = (prev_row[0] + sr[0]) & mask
                cur[0] = v
                for x in range(1, w):
                    a = v
                    up = prev_row[x]
                    tl = prev_row[x - 1]
                    mn = a if a < up else up
                    mx = up if a < up else a
                    if tl >= mx:
                        p = mn
                    elif tl <= mn:
                        p = mx
                    else:
                        p = a + up - tl
                    v = (p + sr[x]) & mask
                    cur[x] = v
                pl[y, :] = cur
                prev_row = cur
        out[:, :, ch] = pl.astype(np.uint8)
    return np.ascontiguousarray(out)


def _quantize_level_to_q(lvl_1chw: torch.Tensor, channel_bits: Sequence[int]) -> np.ndarray:
    """Convert (1, C, H, W) float in [0,1] to integer grid q in [0, 2^bits[c] - 1] with shape (H, W, C)."""
    arr = lvl_1chw.squeeze(0).permute(1, 2, 0).detach().cpu().clamp(0.0, 1.0).numpy()
    lv = np.array([float((1 << int(b)) - 1) for b in channel_bits], dtype=np.float32).reshape(1, 1, -1)
    q = np.floor(arr * lv + 0.5).astype(np.uint8)
    return np.ascontiguousarray(q)


def _dequantize_q_to_u8_float(q_hwc: np.ndarray, channel_bits: Sequence[int]) -> torch.Tensor:
    """Exact RGBA8Unorm reconstruction matching WebGPU & JS Math.floor(v + 0.5)."""
    lv = np.array([float((1 << int(b)) - 1) for b in channel_bits], dtype=np.float32).reshape(1, 1, -1)
    u8 = np.floor(q_hwc.astype(np.float32) * (255.0 / lv) + 0.5).astype(np.uint8)
    t = torch.from_numpy(u8.astype(np.float32) / 255.0).permute(2, 0, 1).unsqueeze(0)
    return t


def _build_deterministic_box_mips_from_base(
    q0_hwc: np.ndarray,
    channel_bits: Sequence[int],
    device: torch.device,
    *,
    mip_u8_full: bool = False,
) -> List[torch.Tensor]:
    """Deterministically reconstruct box mip chain from base level matching JS AFNTCLoader.ts bit-for-bit."""
    lv = np.array([float((1 << int(b)) - 1) for b in channel_bits], dtype=np.float32).reshape(1, 1, -1)
    scale_to_u8 = 255.0 / lv
    u8 = np.floor(q0_hwc.astype(np.float32) * scale_to_u8 + 0.5).astype(np.uint8)
    mips: List[torch.Tensor] = [
        torch.from_numpy(u8.astype(np.float32) / 255.0).permute(2, 0, 1).unsqueeze(0).to(device)
    ]
    h, w, c = u8.shape
    curr_u8 = u8
    while h > 1 or w > 1:
        nh = max(1, h // 2)
        nw = max(1, w // 2)
        # Exact 2x2 box average on uint8/255.0 grid matching FeaturePyramid.get_quantized_mips()
        f = curr_u8.astype(np.float32) / 255.0
        if h >= 2 and w >= 2:
            avg = 0.25 * (f[0:2*nh:2, 0:2*nw:2] + f[0:2*nh:2, 1:2*nw:2] + f[1:2*nh:2, 0:2*nw:2] + f[1:2*nh:2, 1:2*nw:2])
        else:
            avg = f.mean(axis=(0, 1), keepdims=True)
        if mip_u8_full:
            curr_u8 = np.floor(np.clip(avg, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
        else:
            q_next = np.floor(np.clip(avg, 0.0, 1.0) * lv + 0.5).astype(np.uint8)
            curr_u8 = np.floor(q_next.astype(np.float32) * scale_to_u8 + 0.5).astype(np.uint8)
        mips.append(
            torch.from_numpy(curr_u8.astype(np.float32) / 255.0).permute(2, 0, 1).unsqueeze(0).to(device)
        )
        h, w = nh, nw
    return mips


def _export_decoder_weights(decoder: AFNTCDecoderMLP, weight_quant: str) -> Tuple[List[Dict[str, Any]], bytes]:
    """Serialize decoder weights & biases in exact FP16 (or per-tensor INT8) order."""
    specs: List[Dict[str, Any]] = []
    chunks: List[bytes] = []

    named_tensors: List[Tuple[str, torch.Tensor]] = []
    for i, lin in enumerate(decoder.hidden_layers):
        named_tensors.append((f"hidden.{i}.weight", lin.weight))
        named_tensors.append((f"hidden.{i}.bias", lin.bias))
    named_tensors.append(("out.weight", decoder.out_layer.weight))
    named_tensors.append(("out.bias", decoder.out_layer.bias))
    if decoder.direct_layer is not None:
        named_tensors.append(("direct.weight", decoder.direct_layer.weight))
    for i, fl in enumerate(decoder.film_layers):
        named_tensors.append((f"film.{i}.weight", fl.weight))
        named_tensors.append((f"film.{i}.bias", fl.bias))
    if decoder.blend_fc1 is not None and decoder.blend_fc2 is not None:
        named_tensors.append(("blend.0.weight", decoder.blend_fc1.weight))
        named_tensors.append(("blend.0.bias", decoder.blend_fc1.bias))
        named_tensors.append(("blend.1.weight", decoder.blend_fc2.weight))
        named_tensors.append(("blend.1.bias", decoder.blend_fc2.bias))

    for name, tensor in named_tensors:
        arr = tensor.detach().cpu().float().numpy()
        if weight_quant == "int8" and name.endswith(".weight"):
            max_abs = float(np.max(np.abs(arr)))
            scale = max(max_abs / 127.0, 1e-8)
            q = np.clip(np.round(arr / scale), -127, 127).astype(np.int8)
            raw = q.tobytes()
            specs.append({"name": name, "shape": list(arr.shape), "dtype": "int8", "scale": scale, "nbytes": len(raw)})
            chunks.append(raw)
        else:
            fp16 = np.ascontiguousarray(arr.astype("<f2"))
            raw = fp16.tobytes()
            specs.append({"name": name, "shape": list(arr.shape), "dtype": "fp16", "scale": 1.0, "nbytes": len(raw)})
            chunks.append(raw)

    return specs, b"".join(chunks)


def serialize_afntc(
    model: AFNTCModel,
    *,
    material_id: str,
    out_path: Optional[Path] = None,
) -> Tuple[bytes, Dict[str, Any]]:
    """Serialize trained AFNTCModel to the binary `.afntc` format and return (bytes, header)."""
    cfg = model.cfg
    eff_mip_mode = cfg.effective_mip_mode()
    eff_mip_storage = "base_only" if (cfg.mip_storage == "base_only" and eff_mip_mode == "box") else "all"
    aux_qbits = cfg.effective_aux_bits()
    pyr_ch_bits = cfg.effective_pyr_channel_bits()
    aux_ch_bits = cfg.effective_aux_channel_bits()

    mips = model.pyr.get_quantized_mips(apply_quant=True)
    aux_mips = model.aux_pyr.get_quantized_mips(apply_quant=True) if model.aux_pyr is not None else []

    def _pack_level(lvl: torch.Tensor, ch_bits: Sequence[int]) -> Tuple[bytes, Dict[str, Any]]:
        q = _quantize_level_to_q(lvl, ch_bits)
        if cfg.entropy_mode == "planar_med":
            packed = encode_planar_med_u8(q, ch_bits)
        elif cfg.entropy_mode == "planar_avg":
            packed = encode_planar_avg_u8(q, int(ch_bits[0]))
        else:
            packed = pack_bits_u8(q, int(ch_bits[0]))
        meta = {"h": int(q.shape[0]), "w": int(q.shape[1]), "c": int(q.shape[2]), "nbytes": len(packed)}
        return packed, meta

    payload_parts: List[bytes] = []
    pyr_level_meta: List[Dict[str, Any]] = []
    mips_to_store = mips[:1] if eff_mip_storage == "base_only" else mips
    for lvl in mips_to_store:
        packed, meta = _pack_level(lvl, pyr_ch_bits)
        pyr_level_meta.append(meta)
        payload_parts.append(packed)

    aux_level_meta: List[Dict[str, Any]] = []
    aux_to_store = aux_mips[:1] if (eff_mip_storage == "base_only" and aux_mips) else aux_mips
    for lvl in aux_to_store:
        packed, meta = _pack_level(lvl, aux_ch_bits)
        aux_level_meta.append(meta)
        payload_parts.append(packed)

    weight_specs, weight_bytes = _export_decoder_weights(model.decoder, cfg.weight_quant)
    payload_parts.append(weight_bytes)

    raw_payload = b"".join(payload_parts)
    comp_payload = zlib.compress(raw_payload, level=9)
    use_zlib = len(comp_payload) < len(raw_payload)
    final_payload = comp_payload if use_zlib else raw_payload

    with torch.no_grad():
        t_off, t_wt, span_sc, lod_s, a_off, a_wt, a_span = model.get_effective_taps()
        offsets = [float(x) for x in t_off.detach().cpu().tolist()]
        weights = [float(x) for x in t_wt.detach().cpu().tolist()]
        eff_span = float(span_sc.detach().cpu().item())
        eff_lod_shift = float(lod_s.detach().cpu().item())
        aux_taps = cfg.effective_aux_taps()
        if model.has_aux and a_off is not None and a_wt is not None and a_span is not None:
            aux_offsets = [float(x) for x in a_off.detach().cpu().tolist()]
            aux_weights = [float(x) for x in a_wt.detach().cpu().tolist()]
            eff_aux_span = float(a_span.detach().cpu().item())
        else:
            aux_offsets, aux_weights, eff_aux_span = [], [], cfg.effective_aux_span()
    macs, taps = compute_wgsl_cost(cfg)

    header: Dict[str, Any] = {
        "format": "AFNTC",
        "version": AFNTC_VERSION,
        "material_id": material_id,
        "gen_id": cfg.gen_id,
        "base_res": cfg.base_res,
        "pyr_res": cfg.pyr_res,
        "pyr_channels": cfg.pyr_channels,
        "aux_res": cfg.aux_res,
        "aux_channels": cfg.aux_channels,
        "learnable_mips": eff_mip_mode != "box",
        "mip_mode": eff_mip_mode,
        "quant_bits": cfg.quant_bits,
        "aux_quant_bits": aux_qbits,
        "pyr_channel_bits": pyr_ch_bits,
        "aux_channel_bits": aux_ch_bits,
        "mip_u8_full": bool(cfg.mip_u8_full),
        "entropy_mode": cfg.entropy_mode,
        "mip_storage": eff_mip_storage,
        "pyr_num_mips": len(mips),
        "aux_num_mips": len(aux_mips),
        "tap_count": cfg.tap_count,
        "aux_tap_count": aux_taps,
        "tap_scheme": cfg.tap_scheme,
        "tap_offsets": offsets,
        "tap_weights": weights,
        "aux_offsets": aux_offsets,
        "aux_weights": aux_weights,
        "span_scale": eff_span,
        "aux_span_scale": eff_aux_span,
        "span_mode": cfg.span_mode,
        "lod_bias_shift": eff_lod_shift,
        "level_blend": cfg.level_blend,
        "agg_mode": cfg.agg_mode,
        "cond_mode": cfg.cond_mode,
        "mlp_hidden": cfg.mlp_hidden,
        "mlp_layers": cfg.mlp_layers,
        "activation": cfg.activation,
        "use_skip": cfg.use_skip,
        "use_film": cfg.use_film,
        "direct_skip": cfg.direct_skip,
        "normal_mode": cfg.normal_mode,
        "weight_quant": cfg.weight_quant,
        "wgsl_macs_per_pixel": macs,
        "wgsl_taps_per_pixel": taps,
        "pyr_levels": pyr_level_meta,
        "aux_levels": aux_level_meta,
        "weights": weight_specs,
        "compression": "zlib" if use_zlib else "raw",
        "raw_payload_bytes": len(raw_payload),
        "compressed_payload_bytes": len(final_payload),
    }

    header_bytes = json.dumps(header, separators=(",", ":")).encode("utf-8")
    blob = AFNTC_MAGIC + struct.pack("<HI", AFNTC_VERSION, len(header_bytes)) + header_bytes + final_payload
    if out_path is not None:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(blob)
    return blob, header


def deserialize_afntc(blob: bytes, device: torch.device = torch.device("cpu")) -> Tuple[AFNTCModel, List[torch.Tensor], Optional[List[torch.Tensor]], Dict[str, Any]]:
    """Deserialize `.afntc` bytes back into an exact-precision PyTorch model + quantized mip tensors.

    Running inference on the deserialized model uses the EXACT FP16/INT8 weights and RGBA8Unorm
    pyramid values that WebGPU reads — guaranteeing honest evaluation AND bit-parity!
    """
    if blob[:4] != AFNTC_MAGIC:
        raise ValueError(f"Invalid AFNTC magic: {blob[:4]!r}")
    ver, hdr_len = struct.unpack("<HI", blob[4:10])
    if ver != AFNTC_VERSION:
        raise ValueError(f"Unsupported AFNTC version: {ver}")
    header = json.loads(blob[10 : 10 + hdr_len].decode("utf-8"))
    payload = blob[10 + hdr_len :]
    if header["compression"] == "zlib":
        payload = zlib.decompress(payload)

    entropy_mode = str(header.get("entropy_mode", "bitpack"))
    mip_storage = str(header.get("mip_storage", "all"))
    qbits = int(header["quant_bits"])
    aux_qbits = int(header.get("aux_quant_bits", qbits))
    pyr_ch_bits = [int(b) for b in header.get("pyr_channel_bits", [qbits] * int(header["pyr_channels"]))]
    aux_ch_bits = [int(b) for b in header.get("aux_channel_bits", [aux_qbits] * int(header["aux_channels"]))]
    mip_u8_full = bool(header.get("mip_u8_full", False))

    cfg = AFNTCConfig(
        gen_id=header["gen_id"],
        base_res=header["base_res"],
        pyr_res=header["pyr_res"],
        pyr_channels=header["pyr_channels"],
        aux_res=header["aux_res"],
        aux_channels=header["aux_channels"],
        learnable_mips=header["learnable_mips"],
        mip_mode=header.get("mip_mode", "independent" if header["learnable_mips"] else "box"),
        quant_bits=qbits,
        aux_quant_bits=aux_qbits,
        pyr_channel_bits=pyr_ch_bits,
        aux_channel_bits=aux_ch_bits if header["aux_channels"] > 0 else None,
        mip_u8_full=mip_u8_full,
        entropy_mode=entropy_mode,
        mip_storage=mip_storage,
        tap_count=header["tap_count"],
        aux_tap_count=int(header.get("aux_tap_count", 0)),
        tap_scheme=header["tap_scheme"],
        learn_taps=False,
        span_scale=header["span_scale"],
        aux_span_scale=float(header.get("aux_span_scale", 0.0)),
        span_mode=str(header.get("span_mode", "linear")),
        lod_bias_shift=float(header.get("lod_bias_shift", 0.0)),
        level_blend=header["level_blend"],
        agg_mode=header["agg_mode"],
        cond_mode=header["cond_mode"],
        mlp_hidden=header["mlp_hidden"],
        mlp_layers=header["mlp_layers"],
        activation=header["activation"],
        use_skip=header["use_skip"],
        use_film=header["use_film"],
        direct_skip=bool(header.get("direct_skip", False)),
        normal_mode=header["normal_mode"],
        weight_quant=header["weight_quant"],
    )

    model = AFNTCModel(cfg).to(device)
    # Restore exact serialized tap offsets & weights (crucial when learn_taps=True was used!)
    model.tap_offsets.copy_(torch.tensor(header["tap_offsets"], dtype=torch.float32, device=device))
    model.tap_weights.copy_(torch.tensor(header["tap_weights"], dtype=torch.float32, device=device))
    if model.has_aux and header.get("aux_offsets") and header.get("aux_weights"):
        model.aux_offsets.copy_(torch.tensor(header["aux_offsets"], dtype=torch.float32, device=device))
        model.aux_weights.copy_(torch.tensor(header["aux_weights"], dtype=torch.float32, device=device))

    cursor = 0

    def _unpack_level(lm: Dict[str, Any], ch_bits: Sequence[int]) -> np.ndarray:
        nonlocal cursor
        nb = int(lm["nbytes"])
        chunk = payload[cursor : cursor + nb]
        cursor += nb
        h, w, c = int(lm["h"]), int(lm["w"]), int(lm["c"])
        if entropy_mode == "planar_med":
            return decode_planar_med_u8(chunk, h, w, c, ch_bits)
        if entropy_mode == "planar_avg":
            return decode_planar_avg_u8(chunk, h, w, c, int(ch_bits[0]))
        return unpack_bits_u8(chunk, h * w * c, int(ch_bits[0])).reshape(h, w, c)

    if mip_storage == "base_only":
        q0 = _unpack_level(header["pyr_levels"][0], pyr_ch_bits)
        mips = _build_deterministic_box_mips_from_base(q0, pyr_ch_bits, device, mip_u8_full=mip_u8_full)
    else:
        mips = []
        for lm in header["pyr_levels"]:
            q = _unpack_level(lm, pyr_ch_bits)
            mips.append(_dequantize_q_to_u8_float(q, pyr_ch_bits).to(device))

    aux_mips: Optional[List[torch.Tensor]] = None
    if header["aux_levels"]:
        if mip_storage == "base_only":
            qa0 = _unpack_level(header["aux_levels"][0], aux_ch_bits)
            aux_mips = _build_deterministic_box_mips_from_base(qa0, aux_ch_bits, device, mip_u8_full=mip_u8_full)
        else:
            aux_mips = []
            for lm in header["aux_levels"]:
                q = _unpack_level(lm, aux_ch_bits)
                aux_mips.append(_dequantize_q_to_u8_float(q, aux_ch_bits).to(device))

    # Load exact quantized weights into decoder
    param_map: Dict[str, torch.nn.Parameter] = {}
    for i, lin in enumerate(model.decoder.hidden_layers):
        param_map[f"hidden.{i}.weight"] = lin.weight
        param_map[f"hidden.{i}.bias"] = lin.bias
    param_map["out.weight"] = model.decoder.out_layer.weight
    param_map["out.bias"] = model.decoder.out_layer.bias
    if model.decoder.direct_layer is not None:
        param_map["direct.weight"] = model.decoder.direct_layer.weight
    for i, fl in enumerate(model.decoder.film_layers):
        param_map[f"film.{i}.weight"] = fl.weight
        param_map[f"film.{i}.bias"] = fl.bias
    if model.decoder.blend_fc1 is not None and model.decoder.blend_fc2 is not None:
        param_map["blend.0.weight"] = model.decoder.blend_fc1.weight
        param_map["blend.0.bias"] = model.decoder.blend_fc1.bias
        param_map["blend.1.weight"] = model.decoder.blend_fc2.weight
        param_map["blend.1.bias"] = model.decoder.blend_fc2.bias

    with torch.no_grad():
        for ws in header["weights"]:
            nb = int(ws["nbytes"])
            chunk = payload[cursor : cursor + nb]
            cursor += nb
            shape = tuple(ws["shape"])
            if ws["dtype"] == "int8":
                arr = np.frombuffer(chunk, dtype=np.int8).reshape(shape).astype(np.float32) * float(ws["scale"])
            else:
                arr = np.frombuffer(chunk, dtype="<f2").reshape(shape).astype(np.float32)
            param_map[ws["name"]].copy_(torch.from_numpy(arr).to(device))

    model.eval()
    return model, mips, aux_mips, header
