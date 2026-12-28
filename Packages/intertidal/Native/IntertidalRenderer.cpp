// Ported from jeantimex/Intertidal web/src/render/renderer.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalRenderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>

namespace GameEngine::Intertidal
{

#if defined(GE_INTERTIDAL_HAS_WGPU)
namespace
{

constexpr std::uint32_t kRockSamples = 24u;
constexpr float kHistorySamples = 6.0f;
constexpr std::uint32_t kTurns = 8u;
constexpr float kSplitLean = 0.30573068f; // tan(17 deg)
constexpr std::uint64_t kViewBytes = 304u;
constexpr std::uint64_t kPostBytes = 32u;
constexpr std::uint64_t kPackBytes = 80u;

const char* kSceneRockWgsl = R"wgsl(
struct VsOut {
  @builtin(position) position: vec4f,
}

@vertex
fn vs(@builtin(vertex_index) idx: u32) -> VsOut {
  let xy = vec2f(f32((idx << 1u) & 2u), f32(idx & 2u)) * 2.0 - 1.0;
  var out: VsOut;
  out.position = vec4f(xy, 0.0, 1.0);
  return out;
}

struct PackParams {
  eyeTime: vec4f,
  forwardMode: vec4f,
  rightPixelSize: vec4f,
  upFeather: vec4f,
  resFoam: vec4f,
}

@group(0) @binding(0) var<uniform> pack: PackParams;
@group(0) @binding(1) var rockTexture: texture_3d<f32>;
@group(0) @binding(2) var linearSampler: sampler;

const ROCK_ORIGIN = vec3f(-0.92, -0.30, 0.0);
const ROCK_SIZE = vec3f(3.84, 3.60, 0.96);

struct Out {
  @location(0) dry: vec4f,
  @location(1) wet: vec4f,
  @location(2) misc: vec4f,
  @location(3) rayDistance: vec4f,
}

fn safe_inv(v: vec3f) -> vec3f {
  return 1.0 / select(v, sign(v + vec3f(1e-12)) * 1e-6, abs(v) < vec3f(1e-6));
}

fn ray_box(o: vec3f, invDir: vec3f, bmin: vec3f, bmax: vec3f) -> vec2f {
  let t0 = (bmin - o) * invDir;
  let t1 = (bmax - o) * invDir;
  let tmin = min(t0, t1);
  let tmax = max(t0, t1);
  return vec2f(max(max(tmin.x, tmin.y), tmin.z), min(min(tmax.x, tmax.y), tmax.z));
}

@fragment
fn main(@builtin(position) fragCoord: vec4f) -> Out {
  let offset = (fragCoord.xy - pack.resFoam.xy * 0.5) * pack.rightPixelSize.w;
  let rayDir = normalize(
    pack.forwardMode.xyz + pack.rightPixelSize.xyz * offset.x - pack.upFeather.xyz * offset.y);

  let boxRange = ray_box(pack.eyeTime.xyz, safe_inv(rayDir), ROCK_ORIGIN + 0.004, ROCK_ORIGIN + ROCK_SIZE - 0.004);
  var hitT = 1.0e4;
  if (boxRange.y > max(boxRange.x, 0.0)) {
    var t = max(boxRange.x, 0.05);
    for (var i = 0; i < 128 && t < boxRange.y; i++) {
      let p = pack.eyeTime.xyz + rayDir * t;
      let rockDist = textureSampleLevel(rockTexture, linearSampler, (p - ROCK_ORIGIN) / ROCK_SIZE, 0.0).r;
      // eval_scene_sdf already applies OBSTACLE_CONTACT_INSET so water meets Lucia meshes flush.
      let d = rockDist;
      if (d < 0.0005) {
        hitT = t;
        break;
      }
      t += max(d * 0.85, 0.002);
    }
  }
  return Out(
    vec4f(0.0, 0.0, 0.0, 1.0),
    vec4f(0.0),
    vec4f(0.0, 1.0, select(0.0, 1.0, hitT < 1.0e3), 1.0),
    vec4f(hitT, 0.0, 0.0, 1.0));
}
)wgsl";

const char* kScenePackWgsl = R"wgsl(
struct VsOut {
  @builtin(position) position: vec4f,
}

@vertex
fn vs(@builtin(vertex_index) idx: u32) -> VsOut {
  let xy = vec2f(f32((idx << 1u) & 2u), f32(idx & 2u)) * 2.0 - 1.0;
  var out: VsOut;
  out.position = vec4f(xy, 0.0, 1.0);
  return out;
}

struct PackParams {
  eyeTime: vec4f,       // xyz = eye, w = time
  forwardMode: vec4f,   // xyz = forward, w = 0 SceneIntersection, 1 BasaltCove, 2 RoundedFeather (WholeOcean / Ocean overlay)
  rightPixelSize: vec4f,// xyz = right, w = pixelSize
  upFeather: vec4f,     // xyz = up, w = boundaryFeather
  resFoam: vec4f,       // xy = resolution, z = includeFoamOnObstacles, w = 0
}

@group(0) @binding(0) var<uniform> pack: PackParams;
@group(0) @binding(1) var hdrTexture: texture_2d<f32>;
@group(0) @binding(2) var dryTexture: texture_2d<f32>;
@group(0) @binding(3) var normalTexture: texture_2d<f32>;
@group(0) @binding(4) var depthTexture: texture_2d<f32>;
@group(0) @binding(5) var rockDepthTexture: texture_2d<f32>;

struct Out {
  @location(0) color: vec4f,
  @location(1) depth: vec4f,
}

@fragment
fn main(@builtin(position) fragCoord: vec4f) -> Out {
  let px = vec2i(fragCoord.xy);
  let hdr = textureLoad(hdrTexture, px, 0);
  let t = textureLoad(depthTexture, px, 0).r;

  // BasaltCove mode: pass full HDR with distant horizon fade.
  if (pack.forwardMode.w > 0.5 && pack.forwardMode.w < 1.5) {
    if (!(t > 0.0 && t < 900.0)) {
      return Out(vec4f(0.0), vec4f(1.0e4, 0.0, 0.0, 1.0));
    }
    let alpha = 1.0 - smoothstep(18.0, 38.0, t);
    if (alpha <= 0.002) {
      return Out(vec4f(0.0), vec4f(1.0e4, 0.0, 0.0, 1.0));
    }
    return Out(vec4f(max(hdr.rgb, vec3f(0.0)), alpha), vec4f(t, 0.0, 0.0, 1.0));
  }

  // SceneIntersection / WholeOcean / Ocean-overlay mode: keep only water, whitewater, and optional obstacle foam.
  if (!(t > 0.0 && t < 900.0)) {
    return Out(vec4f(0.0), vec4f(1.0e4, 0.0, 0.0, 1.0));
  }

  let offset = (fragCoord.xy - pack.resFoam.xy * 0.5) * pack.rightPixelSize.w;
  let rayDir = normalize(
    pack.forwardMode.xyz + pack.rightPixelSize.xyz * offset.x - pack.upFeather.xyz * offset.y);
  let pos = pack.eyeTime.xyz + rayDir * t;

  var boxAlpha = 0.0;
  if (pack.forwardMode.w > 1.5) {
    let q = abs(pos.xy - vec2f(1.038, 0.885)) - (vec2f(0.94, 0.76) - vec2f(0.28));
    let roundedSdf = length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - 0.28;
    let edgeDist = -roundedSdf;
    let feather = max(pack.upFeather.w, 0.24);
    let u = clamp(edgeDist / feather, 0.0, 1.0);
    boxAlpha = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);
  } else {
    let edgeDist = min(min(pos.x - 0.06, 2.016 - pos.x), min(pos.y - 0.09, 1.68 - pos.y));
    boxAlpha = smoothstep(0.0, max(pack.upFeather.w, 0.02), edgeDist);
  }
  if (boxAlpha <= 0.002) {
    return Out(vec4f(0.0), vec4f(1.0e4, 0.0, 0.0, 1.0));
  }

  let normalW = textureLoad(normalTexture, px, 0);
  let isWater = normalW.w > 0.5;
  if (isWater) {
    let rockT = textureLoad(rockDepthTexture, px, 0).r;
    var waterAlpha = boxAlpha;
    var waterRgb = max(hdr.rgb, vec3f(0.0));
    var outT = t;
    if (rockT < 900.0) {
      let waterThickness = max(rockT - t, 0.0);
      let filmAlpha = smoothstep(0.001, 0.008, waterThickness);
      let surfaceUp = smoothstep(0.25, 0.60, normalW.z);
      let maxRgb = max(waterRgb.r, max(waterRgb.g, waterRgb.b));
      let bright = smoothstep(0.18, 0.55, maxRgb);
      waterAlpha = boxAlpha * max(max(filmAlpha, surfaceUp), bright);

      let rockPos = pack.eyeTime.xyz + rayDir * rockT;
      let nearObstacle = (1.0 - smoothstep(0.0, 0.08, waterThickness)) * smoothstep(0.16, 0.22, rockPos.z);
      outT = max(t - 0.022 * nearObstacle, 0.001);

      let aboveSea = smoothstep(0.37, 0.46, pos.z) * smoothstep(0.35, 0.44, rockPos.z);
      if (aboveSea > 0.001) {
        let foamVis = smoothstep(0.06, 0.38, hdr.a);
        let lightVis = smoothstep(0.09, 0.34, maxRgb);
        let splashOpacity = clamp(max(foamVis, lightVis) * 0.90 + 0.14, 0.0, 1.0);
        waterAlpha *= mix(1.0, splashOpacity, aboveSea);
        let minSplashTint = vec3f(0.025, 0.085, 0.105) * smoothstep(0.0, 0.20, maxRgb);
        waterRgb = mix(waterRgb, max(waterRgb, minSplashTint), aboveSea * (1.0 - foamVis));
      }
    }
    if (waterAlpha <= 0.002) {
      return Out(vec4f(0.0), vec4f(1.0e4, 0.0, 0.0, 1.0));
    }
    return Out(vec4f(waterRgb, waterAlpha), vec4f(outT, 0.0, 0.0, 1.0));
  }

  // Obstacle waterline pixel: sceneRock wrote dry = 0, so hdr.rgb holds pure premultiplied foam/spray.
  if (pack.resFoam.z > 0.5 && hdr.a > 0.36 && pos.z < 0.62) {
    let foamAlpha = smoothstep(0.36, 0.78, hdr.a) * boxAlpha;
    if (foamAlpha > 0.002) {
      let foamRgb = min(hdr.rgb / max(hdr.a, 0.36), vec3f(6.0));
      if (max(foamRgb.r, max(foamRgb.g, foamRgb.b)) >= 0.28) {
        return Out(vec4f(foamRgb, foamAlpha), vec4f(max(t - 0.015, 0.001), 0.0, 0.0, 1.0));
      }
    }
  }

  return Out(vec4f(0.0), vec4f(1.0e4, 0.0, 0.0, 1.0));
}
)wgsl";
const char* kSceneWaterTailWgsl = R"wgsl(
@group(0) @binding(1) var rockDepthTexture: texture_2d<f32>;

struct Out {
  @location(0) n: vec4f,
  @location(1) t: vec4f,
}

@fragment
fn main(@builtin(position) pixel: vec4f) -> Out {
  let rayDir = pixel_ray(pixel.xy);
  let rockDistance = textureLoad(rockDepthTexture, vec2i(pixel.xy), 0).r;
  let limit = min(rockDistance, 40.0);
  let t = water_march(view.eye, rayDir, 0.03, limit, 1.0);
  if (t >= limit) {
    return Out(vec4f(0), vec4f(rockDistance, 0, 0, 1));
  }
  let n = water_normal(view.eye + rayDir * t);
  return Out(vec4f(normalize(mix(n, vec3f(0, 0, 1), smooth_ramp(2.5, 9.0, t))), 1), vec4f(t, 0, 0, 1));
}
)wgsl";

constexpr std::uint64_t kDropsArgsOffset = 0u;
constexpr std::uint64_t kFoamArgsOffset = 16u;
constexpr std::uint64_t kDomesArgsOffset = 48u;

constexpr WGPUTextureFormat kHdrFormat = WGPUTextureFormat_RGBA16Float;
constexpr WGPUTextureFormat kDistanceFormat = WGPUTextureFormat_R32Float;
constexpr WGPUTextureFormat kOutputFormat = WGPUTextureFormat_RGBA8Unorm;

float Halton(std::uint32_t index, std::uint32_t base) noexcept
{
    float fraction = 1.0f;
    float result = 0.0f;
    while (index > 0u)
    {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}

std::array<float, 16> CameraBlock(const IntertidalCamera& cam) noexcept
{
    return {
        cam.Eye().x, cam.Eye().y, cam.Eye().z, 0.0f,
        cam.Forward().x, cam.Forward().y, cam.Forward().z, 0.0f,
        cam.Right().x, cam.Right().y, cam.Right().z, 0.0f,
        cam.Up().x, cam.Up().y, cam.Up().z, 0.0f,
    };
}

std::string LightKey(const std::array<float, 20>& light)
{
    std::ostringstream ss;
    for (float v : light)
        ss << v << ',';
    return ss.str();
}

} // namespace

IntertidalRenderer::IntertidalRenderer(IntertidalGpu& gpu)
    : m_Gpu(gpu)
{
    m_ViewUniform = m_Gpu.CreateUniformBuffer("view", kViewBytes);
    m_PostUniform = m_Gpu.CreateUniformBuffer("post", kPostBytes);
    m_PackUniform = m_Gpu.CreateUniformBuffer("pack", kPackBytes);
    m_LinearSampler = m_Gpu.CreateLinearClampSampler("intertidalLinear");
}

IntertidalRenderer::~IntertidalRenderer()
{
    Destroy();
}

bool IntertidalRenderer::CompileCore(std::string* outError)
{
    if (m_CoreCompiled)
        return true;

    const std::vector<std::string_view> base{"common", "view"};
    const std::vector<std::string_view> rock{"rockbox", "rockfield"};
    const std::vector<std::string_view> water{"common", "view", "grid", "waves", "rockbox", "rockfield", "water"};
    std::vector<std::string_view> shade = water;
    for (std::string_view s : {"ripples", "surf", "waterlook", "beauty", "clay", "particles", "wetness", "mesh", "shade"})
        shade.push_back(s);

    std::vector<std::string_view> rockProg = base;
    for (std::string_view s : {"rockbox", "rockfield", "terrain", "rock"})
        rockProg.push_back(s);

    std::vector<std::string_view> waterProg = water;
    waterProg.push_back("waterg");

    auto pShade = m_Gpu.CompileRender(shade, {{kHdrFormat, RenderBlendMode::None}}, {}, outError);
    auto pRock = m_Gpu.CompileRender(
        rockProg,
        {
            {kHdrFormat, RenderBlendMode::None},
            {kHdrFormat, RenderBlendMode::None},
            {kHdrFormat, RenderBlendMode::None},
            {kDistanceFormat, RenderBlendMode::None},
        },
        {}, outError);
    auto pWater = m_Gpu.CompileRender(
        waterProg, {{kHdrFormat, RenderBlendMode::None}, {kDistanceFormat, RenderBlendMode::None}}, {}, outError);
    std::vector<std::string_view> sceneWaterList{"fullscreen"};
    sceneWaterList.insert(sceneWaterList.end(), water.begin(), water.end());
    std::string sceneWaterCode;
    if (!m_Gpu.Shaders().Join(sceneWaterList, sceneWaterCode, outError))
        return false;
    sceneWaterCode.push_back('\n');
    sceneWaterCode.append(kSceneWaterTailWgsl);
    auto pSceneWater = m_Gpu.CompileRenderFromSource(
        "sceneWater", sceneWaterCode,
        {{kHdrFormat, RenderBlendMode::None}, {kDistanceFormat, RenderBlendMode::None}}, {}, outError);
    auto pPost = m_Gpu.CompileRender({"post"}, {{kOutputFormat, RenderBlendMode::None}}, {}, outError);
    auto pSceneRock = m_Gpu.CompileRenderFromSource(
        "sceneRock", kSceneRockWgsl,
        {
            {kHdrFormat, RenderBlendMode::None},
            {kHdrFormat, RenderBlendMode::None},
            {kHdrFormat, RenderBlendMode::None},
            {kDistanceFormat, RenderBlendMode::None},
        },
        {"vs", "main", {}, false, false}, outError);
    auto pScenePack = m_Gpu.CompileRenderFromSource(
        "scenePack", kScenePackWgsl,
        {{kHdrFormat, RenderBlendMode::None}, {kDistanceFormat, RenderBlendMode::None}},
        {"vs", "main", {}, false, false}, outError);

    if (!pShade || !pRock || !pWater || !pSceneWater || !pPost || !pSceneRock || !pScenePack)
        return false;

    m_Pipelines["shade"] = std::move(pShade);
    m_Pipelines["rock"] = std::move(pRock);
    m_Pipelines["water"] = std::move(pWater);
    m_Pipelines["sceneWater"] = std::move(pSceneWater);
    m_Pipelines["post"] = std::move(pPost);
    m_Pipelines["sceneRock"] = std::move(pSceneRock);
    m_Pipelines["scenePack"] = std::move(pScenePack);
    m_CoreCompiled = true;
    return true;
}

bool IntertidalRenderer::CompileWhitewater(std::string* outError)
{
    if (m_HasWhitewater)
        return true;

    const GpuRenderOptions sprite{"vs", "fs", {}, true, false};
    const GpuRenderOptions spriteDepth{"vs", "fs", {}, true, true};
    const GpuRenderOptions pointsOpts{"vs_points", "points", {}, true, false};

    auto pFoam = m_Gpu.CompileRender(
        {"common", "view", "records", "foam"},
        {{kHdrFormat, RenderBlendMode::AddKeepHighest}}, sprite, outError);
    auto pDomes = m_Gpu.CompileRender(
        {"common", "view", "records", "grid", "domesize", "domes"},
        {{kHdrFormat, RenderBlendMode::None}}, spriteDepth, outError);
    auto pMist = m_Gpu.CompileRender(
        {"common", "view", "records", "droplet", "mist"},
        {{kHdrFormat, RenderBlendMode::PremultipliedLayer}}, sprite, outError);
    auto pDrops = m_Gpu.CompileRender(
        {"common", "view", "records", "drops"},
        {{kHdrFormat, RenderBlendMode::Over}}, sprite, outError);
    auto pPoints = m_Gpu.CompileRender(
        {"common", "view", "records", "foam"},
        {{kHdrFormat, RenderBlendMode::Add}}, pointsOpts, outError);

    auto pShrinkFoam = m_Gpu.CompileRender(
        {"blur"}, {{WGPUTextureFormat_R16Float, RenderBlendMode::None}},
        {"", "down", {}, false, false}, outError);
    auto pBlurFoamX = m_Gpu.CompileRender(
        {"blur"}, {{WGPUTextureFormat_R16Float, RenderBlendMode::None}},
        {"", "main", {{"AXIS", 0.0}}, false, false}, outError);
    auto pBlurFoamY = m_Gpu.CompileRender(
        {"blur"}, {{WGPUTextureFormat_R16Float, RenderBlendMode::None}},
        {"", "main", {{"AXIS", 1.0}}, false, false}, outError);

    auto pShrinkBright = m_Gpu.CompileRender(
        {"blur"}, {{kHdrFormat, RenderBlendMode::None}},
        {"", "down", {{"BRIGHT", 1.0}}, false, false}, outError);
    auto pBlurBrightX = m_Gpu.CompileRender(
        {"blur"}, {{kHdrFormat, RenderBlendMode::None}},
        {"", "main", {{"AXIS", 0.0}}, false, false}, outError);
    auto pBlurBrightY = m_Gpu.CompileRender(
        {"blur"}, {{kHdrFormat, RenderBlendMode::None}},
        {"", "main", {{"AXIS", 1.0}}, false, false}, outError);

    if (!pFoam || !pDomes || !pMist || !pDrops || !pPoints || !pShrinkFoam || !pBlurFoamX || !pBlurFoamY ||
        !pShrinkBright || !pBlurBrightX || !pBlurBrightY)
    {
        return false;
    }

    m_Pipelines["foam"] = std::move(pFoam);
    m_Pipelines["domes"] = std::move(pDomes);
    m_Pipelines["mist"] = std::move(pMist);
    m_Pipelines["drops"] = std::move(pDrops);
    m_Pipelines["points"] = std::move(pPoints);
    m_Pipelines["shrinkFoam"] = std::move(pShrinkFoam);
    m_Pipelines["blurFoamX"] = std::move(pBlurFoamX);
    m_Pipelines["blurFoamY"] = std::move(pBlurFoamY);
    m_Pipelines["shrinkBright"] = std::move(pShrinkBright);
    m_Pipelines["blurBrightX"] = std::move(pBlurBrightX);
    m_Pipelines["blurBrightY"] = std::move(pBlurBrightY);
    m_HasWhitewater = true;
    return true;
}

float IntertidalRenderer::Slope(float aspect) const noexcept
{
    const float most = 2.0f * aspect * std::min(m_Split, 1.0f - m_Split);
    const float lean = kSplitLean * std::sin(6.28318530717958647692f * m_Split);
    return std::clamp(lean, -most, most);
}

void IntertidalRenderer::ResetRockHistory() noexcept
{
    m_RestingFrames = 0u;
    m_HasPreviousCamera = false;
    m_History = 0.0f;
}

void IntertidalRenderer::Resize(std::uint32_t width, std::uint32_t height)
{
    width = std::max(width, 16u);
    height = std::max(height, 16u);
    if (width == m_Width && height == m_Height)
        return;

    m_Width = width;
    m_Height = height;
    ResetRockHistory();
    ForgetAllBindGroups();

    for (auto& [name, tex] : m_Targets)
        m_Gpu.DestroyTexture(tex);
    m_Targets.clear();
    m_Gpu.DestroyTexture(m_OutputTexture);

    const WGPUTextureUsage usage =
        WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc;
    auto createTarget = [&](const std::string& name, WGPUTextureFormat format, std::uint32_t shrink = 1u) {
        const std::uint32_t w = (width + shrink - 1u) / shrink;
        const std::uint32_t h = (height + shrink - 1u) / shrink;
        m_Targets.emplace(name, m_Gpu.CreateTexture2D(name, w, h, format, usage));
    };

    for (int i = 0; i < 2; ++i)
    {
        const std::string idx = std::to_string(i);
        createTarget("rockDry" + idx, kHdrFormat);
        createTarget("rockWet" + idx, kHdrFormat);
        createTarget("rockMisc" + idx, kHdrFormat);
        createTarget("rockDistance" + idx, kDistanceFormat);
        createTarget("foamWide" + idx, WGPUTextureFormat_R16Float, 4u);
        createTarget("bloom" + idx, kHdrFormat, 4u);
    }
    createTarget("normals", kHdrFormat);
    createTarget("distance", kDistanceFormat);
    createTarget("foam", kHdrFormat);
    createTarget("domes", kHdrFormat);
    createTarget("domesDepth", WGPUTextureFormat_Depth32Float);
    createTarget("hdr", kHdrFormat);
    for (std::uint32_t s = 0u; s < kPackRingCount; ++s)
    {
        const std::string slotIdx = std::to_string(s);
        createTarget("sceneHdr" + slotIdx, kHdrFormat);
        createTarget("sceneDepth" + slotIdx, kDistanceFormat);
    }
    m_PackSlot = 0u;

    m_OutputTexture = m_Gpu.CreateTexture2D("intertidalOutput", width, height, kOutputFormat, usage);
}

void IntertidalRenderer::DrawPass(WGPUCommandEncoder encoder,
                                  GpuDraw& draw,
                                  const GpuResourceMap& bindings,
                                  const std::vector<const GpuTexture*>& colorTargets,
                                  const IntertidalPassOptions& options)
{
    std::vector<WGPURenderPassColorAttachment> attachments;
    attachments.reserve(colorTargets.size());
    for (const GpuTexture* tex : colorTargets)
    {
        WGPURenderPassColorAttachment att = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        att.view = tex->DefaultView;
        att.loadOp = options.Keep ? WGPULoadOp_Load : WGPULoadOp_Clear;
        att.storeOp = WGPUStoreOp_Store;
        att.clearValue = {0.0, 0.0, 0.0, 0.0};
        attachments.push_back(att);
    }

    WGPURenderPassDepthStencilAttachment depthAtt = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    if (options.UseDepth)
    {
        depthAtt.view = m_Targets.at("domesDepth").DefaultView;
        depthAtt.depthClearValue = 1.0f;
        depthAtt.depthLoadOp = WGPULoadOp_Clear;
        depthAtt.depthStoreOp = WGPUStoreOp_Discard;
    }

    WGPURenderPassDescriptor rpd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rpd.colorAttachmentCount = attachments.size();
    rpd.colorAttachments = attachments.data();
    if (options.UseDepth)
        rpd.depthStencilAttachment = &depthAtt;

    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &rpd);
    wgpuRenderPassEncoderSetPipeline(pass, draw.Pipeline);
    if (m_Gpu.BindRender(pass, draw, bindings))
    {
        if (options.IndirectBuffer)
            wgpuRenderPassEncoderDrawIndirect(pass, options.IndirectBuffer->Handle, options.IndirectOffset);
        else if (options.Sprites > 0u)
            wgpuRenderPassEncoderDraw(pass, 4u, options.Sprites, 0u, 0u);
        else
            wgpuRenderPassEncoderDraw(pass, 3u, 1u, 0u, 0u);
    }
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

void IntertidalRenderer::CheckRockPicture(const IntertidalRockVolume& rock, bool moved,
                                          const std::string& lightKey)
{
    if (m_SeenRockVersion != rock.Version())
    {
        m_SeenRockVersion = rock.Version();
        ResetRockHistory();
    }
    if (m_SeenLight != lightKey)
    {
        m_SeenLight = lightKey;
        m_RestingFrames = 0u;
        if (!m_Drifting)
            m_HasPreviousCamera = false;
    }
    if (moved)
        m_RestingFrames = 0u;
    if (m_RestingFrames == 0u)
        m_History = m_HasPreviousCamera ? kHistorySamples : 0.0f;
}

void IntertidalRenderer::UploadView(const IntertidalSim& sim,
                                    const IntertidalCamera& camera,
                                    const IntertidalSettings& settings,
                                    const std::array<float, 20>& light,
                                    std::uint32_t samples,
                                    std::uint32_t tilePhase)
{
    const float fW = static_cast<float>(m_Width);
    const float fH = static_cast<float>(m_Height);
    const float pixelSize = (2.0f * std::tan(camera.FovRad() * 0.5f)) / fH;
    const float jitterX = samples ? (Halton(samples, 2u) - 0.5f) : 0.0f;
    const float jitterY = samples ? (Halton(samples, 3u) - 0.5f) : 0.0f;
    const float speckScale = std::sqrt(2.5e6f / static_cast<float>(sim.MaxWhitewater()));

    std::array<float, 16> prevCam = m_HasPreviousCamera ? m_PreviousCamera : CameraBlock(camera);
    prevCam[3] = m_History;
    prevCam[7] = static_cast<float>(tilePhase);
    prevCam[15] = static_cast<float>(m_TileTurns);

    const auto look = BuildLookBlock(settings);
    std::array<float, 76> data{};
    std::size_t idx = 0u;
    data[idx++] = camera.Eye().x;
    data[idx++] = camera.Eye().y;
    data[idx++] = camera.Eye().z;
    data[idx++] = sim.Time();
    data[idx++] = camera.Forward().x;
    data[idx++] = camera.Forward().y;
    data[idx++] = camera.Forward().z;
    data[idx++] = static_cast<float>(static_cast<std::uint8_t>(m_Mode));
    data[idx++] = camera.Right().x;
    data[idx++] = camera.Right().y;
    data[idx++] = camera.Right().z;
    data[idx++] = pixelSize;
    data[idx++] = camera.Up().x;
    data[idx++] = camera.Up().y;
    data[idx++] = camera.Up().z;
    data[idx++] = static_cast<float>(samples);
    data[idx++] = fW;
    data[idx++] = fH;
    data[idx++] = jitterX;
    data[idx++] = jitterY;
    data[idx++] = 0.00095f * speckScale * settings.FoamSize;
    data[idx++] = 0.85f * settings.SpraySize;
    data[idx++] = m_Split * fW;
    data[idx++] = Slope(fW / fH);

    for (float v : prevCam)
        data[idx++] = v;
    for (float v : look)
        data[idx++] = v;
    for (float v : light)
        data[idx++] = v;

    static_assert(sizeof(data) == kViewBytes, "View uniform must match 304 bytes in view.wgsl");
    m_Gpu.WriteBuffer(m_ViewUniform, 0u, data.data(), sizeof(data));
}

void IntertidalRenderer::RenderFrame(WGPUCommandEncoder encoder,
                                     const IntertidalSim& sim,
                                     const IntertidalRockVolume& rock,
                                     const IntertidalCamera& camera,
                                     const IntertidalSettings& settings,
                                     bool moved)
{
    if (!m_CoreCompiled || m_Width == 0u || m_Height == 0u)
        return;

    const auto light = BuildLightBlock(settings);
    CheckRockPicture(rock, moved, LightKey(light));

    const std::uint32_t frames = m_RestingFrames;
    if (frames == 0u)
        m_TileTurns = kTurns * std::max(1u, m_TileSaving);
    const std::uint32_t samples = frames ? (1u + (frames - 1u) / m_TileTurns) : 0u;
    const std::uint32_t tilePhase = frames ? ((frames - 1u) % m_TileTurns) : (m_Turn++ % m_TileTurns);

    UploadView(sim, camera, settings, light, samples, tilePhase);

    const float fW = static_cast<float>(m_Width);
    const float fH = static_cast<float>(m_Height);
    const std::array<float, 8> postData{
        fW, fH, static_cast<float>(static_cast<std::uint8_t>(m_Mode)),
        m_Split, Slope(fW / fH), 0.0f, 0.0f, 0.0f,
    };
    static_assert(sizeof(postData) == kPostBytes, "Post uniform must match 32 bytes in post.wgsl");
    m_Gpu.WriteBuffer(m_PostUniform, 0u, postData.data(), sizeof(postData));

    const float pixelSize = (2.0f * std::tan(camera.FovRad() * 0.5f)) / fH;
    const float packMode = (m_IntertidalMode == IntertidalMode::BasaltCove)
                               ? 1.0f
                               : ((m_IntertidalMode == IntertidalMode::WholeOcean || m_RoundedFeather) ? 2.0f : 0.0f);
    const std::array<float, 20> packData{
        camera.Eye().x, camera.Eye().y, camera.Eye().z, sim.Time(),
        camera.Forward().x, camera.Forward().y, camera.Forward().z, packMode,
        camera.Right().x, camera.Right().y, camera.Right().z, pixelSize,
        camera.Up().x, camera.Up().y, camera.Up().z, m_BoundaryFeather,
        fW, fH, m_IncludeFoamOnObstacles ? 1.0f : 0.0f, 0.0f,
    };
    static_assert(sizeof(packData) == kPackBytes, "Pack uniform must match 80 bytes in scenePack WGSL");
    m_Gpu.WriteBuffer(m_PackUniform, 0u, packData.data(), sizeof(packData));

    GpuResourceMap common = sim.Resources();
    common["view"] = GpuResourceBinding::FromBuffer(m_ViewUniform);
    common["linearSampler"] = GpuResourceBinding::FromSampler(m_LinearSampler);
    common["rockTexture"] = GpuResourceBinding::FromTexture(rock.Texture());
    common["surfaceTexture"] = GpuResourceBinding::FromTexture(sim.SurfaceTexture());
    common["occupancyTexture"] = GpuResourceBinding::FromTexture(sim.OccupancyTexture());
    common["volumeTexture"] = GpuResourceBinding::FromTexture(sim.VolumeTexture());

    // Rock pass: SceneIntersection / WholeOcean traces raw SDF without basalt relief for crisp mesh seams.
    if (m_IntertidalMode != IntertidalMode::BasaltCove)
    {
        const std::uint32_t to = 1u - m_Latest;
        const std::string toIdx = std::to_string(to);
        GpuResourceMap sceneRockBindings{
            {"pack", GpuResourceBinding::FromBuffer(m_PackUniform)},
            {"rockTexture", GpuResourceBinding::FromTexture(rock.Texture())},
            {"linearSampler", GpuResourceBinding::FromSampler(m_LinearSampler)},
        };
        DrawPass(encoder, *m_Pipelines.at("sceneRock"), sceneRockBindings,
                 {
                     &m_Targets.at("rockDry" + toIdx),
                     &m_Targets.at("rockWet" + toIdx),
                     &m_Targets.at("rockMisc" + toIdx),
                     &m_Targets.at("rockDistance" + toIdx),
                 });
        m_Latest = to;
        m_RestingFrames = 0u;
        m_HasPreviousCamera = false;
    }
    else if (samples < kRockSamples)
    {
        const std::uint32_t from = m_Latest;
        const std::uint32_t to = 1u - from;
        const std::string fromIdx = std::to_string(from);
        const std::string toIdx = std::to_string(to);

        GpuResourceMap rockBindings = common;
        rockBindings["previousDry"] = GpuResourceBinding::FromTexture(m_Targets.at("rockDry" + fromIdx));
        rockBindings["previousWet"] = GpuResourceBinding::FromTexture(m_Targets.at("rockWet" + fromIdx));
        rockBindings["previousMisc"] = GpuResourceBinding::FromTexture(m_Targets.at("rockMisc" + fromIdx));
        rockBindings["previousDepth"] = GpuResourceBinding::FromTexture(m_Targets.at("rockDistance" + fromIdx));
        rockBindings["previousNormals"] = GpuResourceBinding::FromTexture(m_Targets.at("normals"));

        DrawPass(encoder, *m_Pipelines.at("rock"), rockBindings,
                 {
                     &m_Targets.at("rockDry" + toIdx),
                     &m_Targets.at("rockWet" + toIdx),
                     &m_Targets.at("rockMisc" + toIdx),
                     &m_Targets.at("rockDistance" + toIdx),
                 });
        m_Latest = to;
        ++m_RestingFrames;
        m_PreviousCamera = CameraBlock(camera);
        m_HasPreviousCamera = true;
    }

    const std::string latestIdx = std::to_string(m_Latest);
    const GpuTexture& rockDepth = m_Targets.at("rockDistance" + latestIdx);

    // Water surface ray-march pass.
    // SceneIntersection / WholeOcean skips open_sea_hit so foreground analytic sea never clips 3D pocket waves.
    {
        GpuResourceMap waterBindings = common;
        waterBindings["rockDepthTexture"] = GpuResourceBinding::FromTexture(rockDepth);
        GpuDraw& waterPipe = (m_IntertidalMode != IntertidalMode::BasaltCove)
                                 ? *m_Pipelines.at("sceneWater")
                                 : *m_Pipelines.at("water");
        DrawPass(encoder, waterPipe, waterBindings,
                 {&m_Targets.at("normals"), &m_Targets.at("distance")});
    }

    const GpuBuffer& drawArgs = sim.DrawArgsBuffer();
    GpuResourceMap sprites = common;
    sprites["depthTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("distance"));

    const bool drawWhitewater = m_HasWhitewater && sim.HasWhitewater();
    if (drawWhitewater)
    {
        IntertidalPassOptions foamOpts{};
        foamOpts.IndirectBuffer = &drawArgs;
        foamOpts.IndirectOffset = kFoamArgsOffset;
        DrawPass(encoder, *m_Pipelines.at("foam"), sprites, {&m_Targets.at("foam")}, foamOpts);

        IntertidalPassOptions domeOpts{};
        domeOpts.UseDepth = true;
        domeOpts.IndirectBuffer = &drawArgs;
        domeOpts.IndirectOffset = kDomesArgsOffset;
        DrawPass(encoder, *m_Pipelines.at("domes"), sprites, {&m_Targets.at("domes")}, domeOpts);

        GpuResourceMap blur = common;
        blur["src"] = GpuResourceBinding::FromTexture(m_Targets.at("foam"));
        DrawPass(encoder, *m_Pipelines.at("shrinkFoam"), blur, {&m_Targets.at("foamWide0")});
        blur["src"] = GpuResourceBinding::FromTexture(m_Targets.at("foamWide0"));
        DrawPass(encoder, *m_Pipelines.at("blurFoamX"), blur, {&m_Targets.at("foamWide1")});
        blur["src"] = GpuResourceBinding::FromTexture(m_Targets.at("foamWide1"));
        DrawPass(encoder, *m_Pipelines.at("blurFoamY"), blur, {&m_Targets.at("foamWide0")});
    }

    // View composite pass.
    {
        GpuResourceMap shadeBindings = common;
        shadeBindings["dryTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("rockDry" + latestIdx));
        shadeBindings["wetTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("rockWet" + latestIdx));
        shadeBindings["miscTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("rockMisc" + latestIdx));
        shadeBindings["rockDepthTexture"] = GpuResourceBinding::FromTexture(rockDepth);
        shadeBindings["normalTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("normals"));
        shadeBindings["depthTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("distance"));
        shadeBindings["foamTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("foam"));
        shadeBindings["foamWideTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("foamWide0"));
        shadeBindings["domeTexture"] = GpuResourceBinding::FromTexture(m_Targets.at("domes"));
        DrawPass(encoder, *m_Pipelines.at("shade"), shadeBindings, {&m_Targets.at("hdr")});
    }

    if (drawWhitewater)
    {
        if (m_Mode == IntertidalViewMode::Particles)
        {
            IntertidalPassOptions ptsOpts{};
            ptsOpts.Keep = true;
            ptsOpts.IndirectBuffer = &drawArgs;
            ptsOpts.IndirectOffset = kFoamArgsOffset;
            DrawPass(encoder, *m_Pipelines.at("points"), sprites, {&m_Targets.at("hdr")}, ptsOpts);
        }

        IntertidalPassOptions mistOpts{};
        mistOpts.Keep = true;
        mistOpts.Sprites = IntertidalSim::kMaxMist;
        DrawPass(encoder, *m_Pipelines.at("mist"), sprites, {&m_Targets.at("hdr")}, mistOpts);

        IntertidalPassOptions dropOpts{};
        dropOpts.Keep = true;
        dropOpts.IndirectBuffer = &drawArgs;
        dropOpts.IndirectOffset = kDropsArgsOffset;
        DrawPass(encoder, *m_Pipelines.at("drops"), sprites, {&m_Targets.at("hdr")}, dropOpts);

        GpuResourceMap bloom = common;
        bloom["src"] = GpuResourceBinding::FromTexture(m_Targets.at("hdr"));
        DrawPass(encoder, *m_Pipelines.at("shrinkBright"), bloom, {&m_Targets.at("bloom0")});
        bloom["src"] = GpuResourceBinding::FromTexture(m_Targets.at("bloom0"));
        DrawPass(encoder, *m_Pipelines.at("blurBrightX"), bloom, {&m_Targets.at("bloom1")});
        bloom["src"] = GpuResourceBinding::FromTexture(m_Targets.at("bloom1"));
        DrawPass(encoder, *m_Pipelines.at("blurBrightY"), bloom, {&m_Targets.at("bloom0")});
    }

    // Pack HDR + ray-distance + per-mode alpha into the next ring slot so an in-flight
    // Lucia frame sampling the previous zero-copy Metal texture is never overwritten.
    {
        m_PackSlot = (m_PackSlot + 1u) % kPackRingCount;
        const std::string packIdx = std::to_string(m_PackSlot);
        GpuResourceMap packBindings{
            {"pack", GpuResourceBinding::FromBuffer(m_PackUniform)},
            {"hdrTexture", GpuResourceBinding::FromTexture(m_Targets.at("hdr"))},
            {"dryTexture", GpuResourceBinding::FromTexture(m_Targets.at("rockDry" + latestIdx))},
            {"normalTexture", GpuResourceBinding::FromTexture(m_Targets.at("normals"))},
            {"depthTexture", GpuResourceBinding::FromTexture(m_Targets.at("distance"))},
            {"rockDepthTexture", GpuResourceBinding::FromTexture(rockDepth)},
        };
        DrawPass(encoder, *m_Pipelines.at("scenePack"), packBindings,
                 {&m_Targets.at("sceneHdr" + packIdx), &m_Targets.at("sceneDepth" + packIdx)});
    }

    // Final tone-map / FXAA / foam sharpen / bloom / vignette pass (used in BasaltCove RGBA8 readback).
    if (m_IntertidalMode == IntertidalMode::BasaltCove)
    {
        GpuResourceMap postBindings{
            {"hdr", GpuResourceBinding::FromTexture(m_Targets.at("hdr"))},
            {"bloom", GpuResourceBinding::FromTexture(m_Targets.at("bloom0"))},
            {"linearSampler", GpuResourceBinding::FromSampler(m_LinearSampler)},
            {"post", GpuResourceBinding::FromBuffer(m_PostUniform)},
        };
        DrawPass(encoder, *m_Pipelines.at("post"), postBindings, {&m_OutputTexture});
    }
}

void IntertidalRenderer::ForgetAllBindGroups()
{
    for (auto& [name, draw] : m_Pipelines)
    {
        if (draw)
            m_Gpu.ForgetBindGroups(*draw);
    }
}

void IntertidalRenderer::Destroy()
{
    ForgetAllBindGroups();
    for (auto& [name, tex] : m_Targets)
        m_Gpu.DestroyTexture(tex);
    m_Targets.clear();
    m_Gpu.DestroyTexture(m_OutputTexture);
    m_Pipelines.clear();
    m_Gpu.DestroySampler(m_LinearSampler);
    m_Gpu.DestroyBuffer(m_ViewUniform);
    m_Gpu.DestroyBuffer(m_PostUniform);
    m_Gpu.DestroyBuffer(m_PackUniform);
    m_CoreCompiled = false;
    m_HasWhitewater = false;
    m_Width = 0u;
    m_Height = 0u;
}

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
