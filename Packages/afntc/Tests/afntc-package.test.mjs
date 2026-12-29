import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import {
  AFNTC_MAGIC,
  AFNTC_VERSION,
  applyActivation,
  buildDeterministicBoxMips,
  computeAnisotropicFootprint,
  computeWgslCost,
  decodeOctToNxNyEnc,
  decodePlanarAvgU8,
  decodePlanarMedU8,
  encodeAFNTCBuffer,
  encodeFootprint,
  encodePlanarAvgU8,
  encodePlanarMedU8,
  evaluateAFNTC,
  float16ToFloat32,
  float32ToFloat16,
  getTapOffsetsAndWeights,
  packBitsU8,
  parseAFNTCBuffer,
  unpackBitsU8,
} from '../web/index.mjs';

const pkgRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

test('float16 round-trip preserves normal, signed, zero, subnormal, and infinite values', () => {
  const cases = [0, -0, 1.0, -1.0, 0.5, 3.140625, -0.0009765625, 65504.0, Infinity, -Infinity];
  for (const v of cases) {
    const h = float32ToFloat16(v);
    const out = float16ToFloat32(h);
    if (Number.isFinite(v)) {
      assert.ok(Math.abs(out - v) <= 1e-3, `mismatch for ${v}: got ${out}`);
    } else {
      assert.equal(out, v);
    }
  }
  assert.ok(Number.isNaN(float16ToFloat32(float32ToFloat16(Number.NaN))));
});

test('bitpack round-trip is exact across 4..8 bits and non-multiple-of-8 lengths', () => {
  for (const bits of [4, 5, 6, 7, 8]) {
    const mask = (1 << bits) - 1;
    const len = 37;
    const src = new Uint8Array(len);
    for (let i = 0; i < len; i++) {
      src[i] = (i * 19 + bits * 7) & mask;
    }
    const packed = packBitsU8(src, bits);
    assert.equal(packed.byteLength, Math.floor((len * bits + 7) / 8));
    const unpacked = unpackBitsU8(packed, len, bits);
    assert.deepEqual(unpacked, src);
  }
});

test('planar Avg and LOCO-I MED residual coders are lossless for mixed bit depths', () => {
  const h = 8;
  const w = 10;
  const c = 4;
  const bits = [7, 6, 5, 4];
  const src = new Uint8Array(h * w * c);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      for (let ch = 0; ch < c; ch++) {
        const mask = (1 << bits[ch]) - 1;
        src[(y * w + x) * c + ch] = (x * 3 + y * 5 + ch * 11 + ((x ^ y) & 3)) & mask;
      }
    }
  }

  const medEncoded = encodePlanarMedU8(src, h, w, c, bits);
  const medDecoded = decodePlanarMedU8(medEncoded, h, w, c, bits);
  assert.deepEqual(medDecoded, src);

  const avgSrc = new Uint8Array(h * w * c);
  for (let i = 0; i < avgSrc.length; i++) avgSrc[i] = src[i] & 0x3f;
  const avgEncoded = encodePlanarAvgU8(avgSrc, h, w, c, 6);
  const avgDecoded = decodePlanarAvgU8(avgEncoded, h, w, c, 6);
  assert.deepEqual(avgDecoded, avgSrc);
});

test('deterministic box mip reconstruction matches expected pyramid depth and ranges', () => {
  const h = 4;
  const w = 4;
  const c = 4;
  const bits = [7, 7, 7, 7];
  const qBase = new Uint8Array(h * w * c);
  for (let i = 0; i < qBase.length; i++) qBase[i] = (i * 9) & 127;

  const mipsFull = buildDeterministicBoxMips(qBase, h, w, c, bits, true);
  const mipsQuant = buildDeterministicBoxMips(qBase, h, w, c, bits, false);
  assert.equal(mipsFull.length, 3);
  assert.equal(mipsFull[0].width, 4);
  assert.equal(mipsFull[1].width, 2);
  assert.equal(mipsFull[2].width, 1);
  assert.deepEqual(mipsFull[0].data, mipsQuant[0].data);
  assert.equal(mipsQuant.length, 3);
});

test('binary .afntc encode/parse/evaluate round-trip works for dual pyramid FiLM+skip+direct', async () => {
  const pyrH = 4;
  const pyrW = 4;
  const pyrC = 4;
  const auxH = 8;
  const auxW = 8;
  const auxC = 1;

  const pyrData = new Uint8Array(pyrH * pyrW * pyrC);
  for (let i = 0; i < pyrData.length; i++) pyrData[i] = (i * 5 + 17) & 127;
  const auxData = new Uint8Array(auxH * auxW * auxC);
  for (let i = 0; i < auxData.length; i++) auxData[i] = (i * 3 + 5) & 63;

  const hidden = 4;
  const featDim = pyrC + auxC; // 5
  const condDim = 6; // trig6
  const inDim = featDim + condDim; // 11

  const weightShapes = {
    'hidden.0.weight': [hidden, inDim],
    'hidden.0.bias': [hidden],
    'hidden.1.weight': [hidden, hidden],
    'hidden.1.bias': [hidden],
    'out.weight': [8, hidden],
    'out.bias': [8],
    'direct.weight': [8, featDim],
    'film.0.weight': [2 * hidden, condDim],
    'film.0.bias': [2 * hidden],
    'film.1.weight': [2 * hidden, condDim],
    'film.1.bias': [2 * hidden],
  };

  const weights = {};
  for (const [name, shape] of Object.entries(weightShapes)) {
    const numel = shape.reduce((a, b) => a * b, 1);
    const arr = new Float32Array(numel);
    for (let i = 0; i < numel; i++) {
      if (name.startsWith('film.') && name.endsWith('.bias')) {
        arr[i] = i < hidden ? 1.0 : 0.0;
      } else {
        arr[i] = ((i % 7) - 3) * 0.05;
      }
    }
    weights[name] = arr;
  }

  const { offsets: tapOffsets, weights: tapWeights } = getTapOffsetsAndWeights(4, 'gauss_legendre');
  const { offsets: auxOffsets, weights: auxWeights } = getTapOffsetsAndWeights(2, 'uniform');

  const header = {
    material_id: 'synthetic_test',
    gen_id: 'unit_test',
    base_res: 8,
    pyr_res: 4,
    pyr_channels: pyrC,
    aux_res: 8,
    aux_channels: auxC,
    learnable_mips: false,
    mip_mode: 'box',
    quant_bits: 7,
    aux_quant_bits: 6,
    pyr_channel_bits: [7, 7, 7, 7],
    aux_channel_bits: [6],
    mip_u8_full: true,
    entropy_mode: 'planar_med',
    mip_storage: 'base_only',
    pyr_num_mips: 3,
    aux_num_mips: 4,
    tap_count: 4,
    aux_tap_count: 2,
    tap_scheme: 'gauss_legendre',
    tap_offsets: tapOffsets,
    tap_weights: tapWeights,
    aux_offsets: auxOffsets,
    aux_weights: auxWeights,
    span_scale: 1.0,
    aux_span_scale: 0.9,
    span_mode: 'linear',
    lod_bias_shift: -0.1,
    level_blend: 'trilinear',
    agg_mode: 'mean',
    cond_mode: 'trig6',
    mlp_hidden: hidden,
    mlp_layers: 2,
    activation: 'gelu',
    use_skip: true,
    use_film: true,
    direct_skip: true,
    normal_mode: 'xy_direct',
    weight_quant: 'fp16',
  };

  const blob = await encodeAFNTCBuffer({
    header,
    pyramidQuantLevels: [{ data: pyrData, width: pyrW, height: pyrH, channels: pyrC }],
    auxQuantLevels: [{ data: auxData, width: auxW, height: auxH, channels: auxC }],
    weights,
    weightShapes,
    weightOrder: Object.keys(weightShapes),
    compress: true,
  });

  assert.equal(String.fromCharCode(blob[0], blob[1], blob[2], blob[3]), AFNTC_MAGIC);
  const parsed = await parseAFNTCBuffer(blob);
  assert.equal(parsed.header.version, AFNTC_VERSION);
  assert.equal(parsed.pyramidLevels.length, 3);
  assert.equal(parsed.auxLevels.length, 4);
  assert.ok(parsed.weightVec4.count > 0);

  const pbr = evaluateAFNTC(parsed, 0.35, 0.62, 0.5, 4.0, 0.7);
  for (const ch of [...pbr.albedo, pbr.roughness, pbr.metallic, ...pbr.normalEnc, ...pbr.normalRGB, pbr.aoHeight]) {
    assert.ok(Number.isFinite(ch) && ch >= 0.0 && ch <= 1.0, `channel out of [0,1]: ${ch}`);
  }
});

test('footprint extraction, conditioning encodings, activations, and WGSL cost match specification', () => {
  const fp = computeAnisotropicFootprint([4 / 1024, 0], [0, 1 / 1024], 1024);
  assert.ok(Math.abs(fp.minorLod - 0.0) < 1e-4);
  assert.ok(Math.abs(fp.aspect - 4.0) < 1e-4);
  assert.ok(Math.abs(fp.theta - 0.0) < 1e-4);

  assert.equal(encodeFootprint(1.0, 4.0, 0.3, 'raw3').length, 3);
  assert.equal(encodeFootprint(1.0, 4.0, 0.3, 'trig4').length, 4);
  assert.equal(encodeFootprint(1.0, 4.0, 0.3, 'jacobian4').length, 4);
  assert.equal(encodeFootprint(1.0, 4.0, 0.3, 'trig6').length, 6);

  assert.equal(applyActivation(-1.0, 'relu'), 0);
  assert.equal(applyActivation(2.0, 'relu2'), 4);
  assert.ok(Math.abs(applyActivation(0.0, 'silu')) < 1e-6);
  assert.ok(Math.abs(applyActivation(0.0, 'gelu')) < 1e-6);
  assert.ok(Math.abs(applyActivation(Math.PI / 2, 'sin') - 1.0) < 1e-6);

  const [nx, ny] = decodeOctToNxNyEnc(0.0, 0.0);
  assert.ok(Math.abs(nx - 0.5) < 1e-5 && Math.abs(ny - 0.5) < 1e-5);

  // Gen-59 Apex Champion cost check (48x3 FiLM + direct_skip + trig6, 4+2 taps)
  const cost = computeWgslCost({
    level_blend: 'trilinear',
    tap_count: 4,
    aux_res: 1024,
    aux_channels: 1,
    aux_tap_count: 2,
    agg_mode: 'mean',
    pyr_channels: 4,
    cond_mode: 'trig6',
    mlp_layers: 3,
    mlp_hidden: 48,
    use_film: true,
    direct_skip: true,
  });
  assert.equal(cost.taps, 6);
  assert.equal(cost.macs, 7576);
});

test('vendored upstream files and MIT license exist under Packages/afntc', () => {
  for (const rel of [
    'Licenses/LICENSE.txt',
    'upstream/LICENSE.txt',
    'upstream/AFNTCLoader.ts',
    'upstream/AFNTCNodeMaterial.ts',
    'upstream/PatchUpscalerNode.ts',
    'upstream/afntc_codec.py',
    'Assets/Shaders/Includes/afntc_decode.glsl',
  ]) {
    const full = path.join(pkgRoot, rel);
    assert.ok(fs.existsSync(full), `missing vendored/package file: ${rel}`);
  }
  const license = fs.readFileSync(path.join(pkgRoot, 'Licenses/LICENSE.txt'), 'utf8');
  assert.match(license, /MIT License/);
  assert.match(license, /wrong-nebula/);
});
