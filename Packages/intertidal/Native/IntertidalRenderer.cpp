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
    auto pPost = m_Gpu.CompileRender({"post"}, {{kOutputFormat, RenderBlendMode::None}}, {}, outError);

    if (!pShade || !pRock || !pWater || !pPost)
        return false;

    m_Pipelines["shade"] = std::move(pShade);
    m_Pipelines["rock"] = std::move(pRock);
    m_Pipelines["water"] = std::move(pWater);
    m_Pipelines["post"] = std::move(pPost);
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

    GpuResourceMap common = sim.Resources();
    common["view"] = GpuResourceBinding::FromBuffer(m_ViewUniform);
    common["linearSampler"] = GpuResourceBinding::FromSampler(m_LinearSampler);
    common["rockTexture"] = GpuResourceBinding::FromTexture(rock.Texture());
    common["surfaceTexture"] = GpuResourceBinding::FromTexture(sim.SurfaceTexture());
    common["occupancyTexture"] = GpuResourceBinding::FromTexture(sim.OccupancyTexture());
    common["volumeTexture"] = GpuResourceBinding::FromTexture(sim.VolumeTexture());

    // Rock pass (accumulates up to 24 jittered samples while camera rests).
    if (samples < kRockSamples)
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
    {
        GpuResourceMap waterBindings = common;
        waterBindings["rockDepthTexture"] = GpuResourceBinding::FromTexture(rockDepth);
        DrawPass(encoder, *m_Pipelines.at("water"), waterBindings,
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

    // Final tone-map / FXAA / foam sharpen / bloom / vignette pass.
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
    m_CoreCompiled = false;
    m_HasWhitewater = false;
    m_Width = 0u;
    m_Height = 0u;
}

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
