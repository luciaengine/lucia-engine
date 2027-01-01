#include "NativeWebGLRenderer.h"

#include "Logger/Logger.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/DescriptorWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

constexpr uint32_t kThreeWrapRepeat = 1000;
constexpr uint32_t kThreeWrapClampToEdge = 1001;
constexpr uint32_t kThreeWrapMirroredRepeat = 1002;
constexpr uint32_t kThreeNearestFilter = 1003;
constexpr uint32_t kThreeNearestMipmapNearest = 1004;
constexpr uint32_t kThreeLinearMipmapNearest = 1005;
constexpr uint32_t kThreeLinearFilter = 1006;

uint32_t CalcMipCount(uint32_t w, uint32_t h)
{
    uint32_t levels = 1;
    uint32_t dim = std::max(w, h);
    while (dim > 1u)
    {
        dim >>= 1u;
        ++levels;
    }
    return levels;
}

uint32_t AlignUp(uint32_t value, uint32_t align)
{
    return (align <= 1u) ? value : ((value + align - 1u) & ~(align - 1u));
}

size_t FormatBytesPerPixel(Rendering::TextureFormat fmt)
{
    switch (fmt)
    {
    case Rendering::TextureFormat::RGBA8_UNORM:
    case Rendering::TextureFormat::RGBA8_SRGB:
    case Rendering::TextureFormat::BGRA8_UNORM:
    case Rendering::TextureFormat::D32_FLOAT:
        return 4;
    case Rendering::TextureFormat::R16G16B16A16_FLOAT:
        return 8;
    case Rendering::TextureFormat::R32G32B32A32_FLOAT:
        return 16;
    default:
        return 4;
    }
}

Rendering::Format VertexFormatForFloats(uint32_t floatCount)
{
    switch (floatCount)
    {
    case 1:
    case 2:
        return Rendering::Format::R32G32_FLOAT;
    case 3:
        return Rendering::Format::R32G32B32_FLOAT;
    default:
        return Rendering::Format::R32G32B32A32_FLOAT;
    }
}

uint32_t MapAddressMode(uint32_t threeWrap)
{
    if (threeWrap == kThreeWrapRepeat)
        return 0; // Repeat
    if (threeWrap == kThreeWrapMirroredRepeat)
        return 1; // MirroredRepeat
    (void)kThreeWrapClampToEdge;
    return 2; // ClampToEdge
}

void MapFilter(uint32_t threeFilter, uint32_t& outFilter, uint32_t& outMip)
{
    if (threeFilter == kThreeNearestFilter)
    {
        outFilter = 0;
        outMip = 0;
    }
    else if (threeFilter == kThreeNearestMipmapNearest)
    {
        outFilter = 0;
        outMip = 0;
    }
    else if (threeFilter == kThreeLinearMipmapNearest)
    {
        outFilter = 1;
        outMip = 0;
    }
    else if (threeFilter == kThreeLinearFilter)
    {
        outFilter = 1;
        outMip = 1;
    }
    else
    {
        outFilter = 1;
        outMip = 1;
    }
}

uint64_t HashString(std::string_view s)
{
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : s)
    {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

struct MotionBlurUbo
{
    float InvCurVP[16]{};
    float PrevVP[16]{};
    float Params0[4]{}; // intensity, maxVelPx, sampleCount, velThreshold
    float Params1[4]{}; // depthWeight, reversedZ, width, height
};

void MulMat4(const float a[16], const float b[16], float out[16])
{
    for (uint32_t col = 0; col < 4u; ++col)
    {
        for (uint32_t row = 0; row < 4u; ++row)
        {
            double sum = 0.0;
            for (uint32_t k = 0; k < 4u; ++k)
                sum += static_cast<double>(a[k * 4u + row]) * static_cast<double>(b[col * 4u + k]);
            out[col * 4u + row] = static_cast<float>(sum);
        }
    }
}

bool InvertMat4(const float m[16], float out[16])
{
    double inv[16]{};
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    double det = static_cast<double>(m[0]) * inv[0] + static_cast<double>(m[1]) * inv[4] +
                 static_cast<double>(m[2]) * inv[8] + static_cast<double>(m[3]) * inv[12];
    if (std::abs(det) < 1e-12)
        return false;
    const double invDet = 1.0 / det;
    for (int i = 0; i < 16; ++i)
        out[i] = static_cast<float>(inv[i] * invDet);
    return true;
}

} // namespace

size_t NativeWebGLRenderer::PipelineVariantKeyHash::operator()(const PipelineVariantKey& k) const noexcept
{
    uint64_t h = k.AttrMaskHash;
    h ^= static_cast<uint64_t>(k.ColorFormat) * 0x9e3779b97f4a7c15ull;
    h ^= static_cast<uint64_t>(k.DepthFormat) << 12;
    h ^= static_cast<uint64_t>(k.Samples) << 24;
    h ^= static_cast<uint64_t>(k.ColorCount) << 28;
    h ^= static_cast<uint64_t>(k.Side) << 31;
    // PipelineVariantKey
    h ^= static_cast<uint64_t>(k.DepthTest ? 1 : 0) << 34;
    h ^= static_cast<uint64_t>(k.DepthWrite ? 1 : 0) << 35;
    h ^= static_cast<uint64_t>(k.Blending) << 36;
    h ^= static_cast<uint64_t>(k.IsPoints ? 1 : 0) << 39;
    h ^= static_cast<uint64_t>(k.ReversedZ ? 1 : 0) << 40;
    return static_cast<size_t>(h);
}

NativeWebGLRenderer::~NativeWebGLRenderer()
{
    Shutdown();
}

bool NativeWebGLRenderer::Initialize(Rendering::IDevice* device, const std::filesystem::path& shaderCacheRoot)
{
    Shutdown();
    m_Device = device;
    if (!m_Device)
        return false;

    m_ShaderCacheRoot = shaderCacheRoot;
    std::error_code ec;
    if (!m_ShaderCacheRoot.empty())
        std::filesystem::create_directories(m_ShaderCacheRoot, ec);

    m_DefaultWhiteUploaded = false;
    m_HasUsedWebGL = false;

    // 1x1 fallback texture for unbound sampler slots (uploaded safely on first FlushTextureUploads)
    {
        Rendering::TextureDesc td{};
        td.width = 1;
        td.height = 1;
        td.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
        td.persistent = true;
        td.debugName = "ThreeJs.DefaultWhite";
        m_DefaultWhiteTex = m_Device->CreateTexture(td);
        m_DefaultWhiteState = Rendering::ResourceState::Undefined;

        Rendering::SamplerDesc sd{};
        sd.minFilter = sd.magFilter = sd.mipFilter = 1;
        sd.addressModeU = sd.addressModeV = sd.addressModeW = 2;
        sd.debugName = "ThreeJs.DefaultSampler";
        m_DefaultSampler = m_Device->CreateSampler(sd);
    }

    // Dummy 1-vec4 instanced vertex buffer so missing optional attributes safely read 0
    {
        Rendering::BufferDesc db{};
        db.size = 64;
        db.usage = static_cast<uint32_t>(Rendering::BufferUsage::Vertex);
        db.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        db.debugName = "ThreeJs.DummyAttr";
        m_DummyAttrBuffer = m_Device->CreateBuffer(db);
        if (m_DummyAttrBuffer.IsValid())
        {
            if (void* ptr = m_Device->MapBuffer(m_DummyAttrBuffer))
            {
                std::memset(ptr, 0, 64);
                m_Device->UnmapBuffer(m_DummyAttrBuffer);
            }
        }
    }

    EnsurePrimaryTargets();

    m_PathTracer = std::make_unique<NativePathTracer>();
    m_PathTracer->Initialize(m_Device, m_ShaderCacheRoot);
    m_HasPendingPathTraceFrame = false;
    m_PendingPathTraceFrame = {};
    m_PathTracingSettings = {};
    return true;
}

void NativeWebGLRenderer::Shutdown()
{
    if (!m_Device)
        return;

    m_Device->WaitForSubmittedQueueWork(Rendering::IDevice::QueueType::Graphics);

    if (m_PathTracer)
    {
        m_PathTracer->Shutdown();
        m_PathTracer.reset();
    }
    m_HasPendingPathTraceFrame = false;
    m_PendingPathTraceFrame = {};
    m_PathTracingSettings = {};

    m_RecordedPasses.clear();
    m_PendingUploads.clear();
    m_PendingUploadScratch.clear();
    m_ActiveUploadIndices.clear();
    m_StagedUploadSlices.clear();

    for (auto& [id, rt] : m_RenderTargets)
        ReleaseRenderTargetResources(rt);
    m_RenderTargets.clear();

    for (auto& [id, tex] : m_Textures)
    {
        if (!tex.OwnedByRenderTarget && tex.Handle.IsValid())
            m_Device->DestroyTexture(tex.Handle);
        if (tex.Sampler.IsValid())
            m_Device->DestroySampler(tex.Sampler);
    }
    m_Textures.clear();

    for (auto& [id, geom] : m_Geometries)
    {
        for (auto& [name, attr] : geom.Attributes)
        {
            if (attr.Buf.IsValid())
                m_Device->DestroyBuffer(attr.Buf);
        }
        if (geom.IndexBuf.IsValid())
            m_Device->DestroyBuffer(geom.IndexBuf);
    }
    m_Geometries.clear();

    for (auto& [id, sb] : m_SharedVertexBuffers)
    {
        if (sb.Buf.IsValid())
            m_Device->DestroyBuffer(sb.Buf);
    }
    m_SharedVertexBuffers.clear();

    for (auto& [id, prog] : m_Programs)
    {
        for (auto& [key, pipe] : prog.Pipelines)
        {
            if (pipe.IsValid())
                m_Device->DestroyPipeline(pipe);
        }
    }
    m_Programs.clear();
    m_ProgramCache.clear();

    for (uint32_t i = 0; i < kFrameRingCount; ++i)
    {
        if (m_UniformRing[i].IsValid())
            m_Device->DestroyBuffer(m_UniformRing[i]);
        m_UniformRing[i] = {};
        m_UniformRingCapacity[i] = 0;
        if (m_TexUploadRing[i].IsValid())
            m_Device->DestroyBuffer(m_TexUploadRing[i]);
        m_TexUploadRing[i] = {};
        m_TexUploadRingCapacity[i] = 0;
        if (m_ExternalPresentRing[i].IsValid())
            m_Device->DestroyBuffer(m_ExternalPresentRing[i]);
        m_ExternalPresentRing[i] = {};
        m_ExternalPresentRingCapacity[i] = 0;
        for (const auto buf : m_RetiredStagingBuffers[i])
        {
            if (buf.IsValid())
                m_Device->DestroyBuffer(buf);
        }
        m_RetiredStagingBuffers[i].clear();
    }

    if (m_ExternalNativeTex.IsValid())
        m_Device->DestroyTexture(m_ExternalNativeTex);
    if (m_PrimaryColorTex.IsValid())
        m_Device->DestroyTexture(m_PrimaryColorTex);
    if (m_PrimaryDepthTex.IsValid())
        m_Device->DestroyTexture(m_PrimaryDepthTex);
    if (m_MotionBlurTempColorTex.IsValid())
        m_Device->DestroyTexture(m_MotionBlurTempColorTex);
    if (m_MotionDepthTex.IsValid())
        m_Device->DestroyTexture(m_MotionDepthTex);
    if (m_MotionBlurLinearSampler.IsValid())
        m_Device->DestroySampler(m_MotionBlurLinearSampler);
    if (m_MotionBlurPointSampler.IsValid())
        m_Device->DestroySampler(m_MotionBlurPointSampler);
    if (m_MotionBlurPipeline.IsValid())
        m_Device->DestroyPipeline(m_MotionBlurPipeline);
    if (m_DefaultWhiteTex.IsValid())
        m_Device->DestroyTexture(m_DefaultWhiteTex);
    if (m_DefaultSampler.IsValid())
        m_Device->DestroySampler(m_DefaultSampler);
    if (m_DummyAttrBuffer.IsValid())
        m_Device->DestroyBuffer(m_DummyAttrBuffer);

    m_PrimaryColorTex = {};
    m_PrimaryDepthTex = {};
    m_PrimaryColorState = Rendering::ResourceState::Undefined;
    m_PrimaryDepthState = Rendering::ResourceState::Undefined;
    m_MotionBlurTempColorTex = {};
    m_MotionBlurTempColorState = Rendering::ResourceState::Undefined;
    m_MotionDepthTex = {};
    m_MotionDepthState = Rendering::ResourceState::Undefined;
    m_MotionDepthWidth = 0;
    m_MotionDepthHeight = 0;
    m_MotionBlurLinearSampler = {};
    m_MotionBlurPointSampler = {};
    m_MotionBlurPipeline = {};
    m_MotionBlurPipelineAttempted = false;
    m_HasPrevMainVP = false;
    m_DefaultWhiteTex = {};
    m_DefaultWhiteState = Rendering::ResourceState::Undefined;
    m_DefaultWhiteUploaded = false;
    m_HasUsedWebGL = false;
    m_HasPendingExternalPresent = false;
    m_ExternalPresentFlipY = false;
    m_ExternalPresentWidth = 0;
    m_ExternalPresentHeight = 0;
    m_ExternalPresentBytes.clear();
    m_ExternalNativeTex = {};
    m_ExternalNativePtr = nullptr;
    m_ExternalNativeGeneration = 0;
    m_ExternalNativeWidth = 0;
    m_ExternalNativeHeight = 0;
    m_PendingExternalNativeQueue = nullptr;
    m_HasPendingExternalNativePresent = false;
    m_DefaultSampler = {};
    m_DummyAttrBuffer = {};
    m_Device = nullptr;
}

void NativeWebGLRenderer::EnsurePrimaryTargets()
{
    if (!m_Device)
        return;

    const uint32_t w = std::max(1u, m_OutputWidth);
    const uint32_t h = std::max(1u, m_OutputHeight);

    if (m_PrimaryColorTex.IsValid())
    {
        uint32_t cw = 0, ch = 0;
        m_Device->GetTextureSize(m_PrimaryColorTex, cw, ch);
        if (cw == w && ch == h)
            return;
        m_Device->DestroyTexture(m_PrimaryColorTex);
        m_PrimaryColorTex = {};
        m_PrimaryColorState = Rendering::ResourceState::Undefined;
    }
    if (m_PrimaryDepthTex.IsValid())
    {
        m_Device->DestroyTexture(m_PrimaryDepthTex);
        m_PrimaryDepthTex = {};
        m_PrimaryDepthState = Rendering::ResourceState::Undefined;
    }
    if (m_MotionBlurTempColorTex.IsValid())
    {
        m_Device->DestroyTexture(m_MotionBlurTempColorTex);
        m_MotionBlurTempColorTex = {};
        m_MotionBlurTempColorState = Rendering::ResourceState::Undefined;
    }
    if (m_MotionDepthTex.IsValid())
    {
        m_Device->DestroyTexture(m_MotionDepthTex);
        m_MotionDepthTex = {};
        m_MotionDepthState = Rendering::ResourceState::Undefined;
        m_MotionDepthWidth = 0;
        m_MotionDepthHeight = 0;
    }
    m_HasPrevMainVP = false;

    Rendering::TextureDesc cd{};
    cd.width = w;
    cd.height = h;
    cd.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    cd.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget | Rendering::TextureUsage::ShaderResource |
                                     Rendering::TextureUsage::TransferSrc | Rendering::TextureUsage::TransferDst);
    cd.persistent = true;
    cd.debugName = "ThreeJs.WebGLOutputColor";
    m_PrimaryColorTex = m_Device->CreateTexture(cd);

    Rendering::TextureDesc dd{};
    dd.width = w;
    dd.height = h;
    dd.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
    dd.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil | Rendering::TextureUsage::ShaderResource);
    dd.persistent = true;
    dd.debugName = "ThreeJs.WebGLOutputDepth";
    m_PrimaryDepthTex = m_Device->CreateTexture(dd);
}

bool NativeWebGLRenderer::EnsureMotionBlurPipeline()
{
    if (m_MotionBlurPipeline.IsValid())
        return true;
    if (m_MotionBlurPipelineAttempted || !m_Device)
        return false;
    m_MotionBlurPipelineAttempted = true;

    static constexpr const char* kMotionBlurVs = R"GLSL(
#version 450
void main() {
    vec2 p = vec2((gl_VertexIndex == 2) ? 3.0 : -1.0, (gl_VertexIndex == 1) ? 3.0 : -1.0);
    gl_Position = vec4(p, 0.0, 1.0);
}
)GLSL";

    static constexpr const char* kMotionBlurFs = R"GLSL(
#version 450
layout(set = 0, binding = 0) uniform MotionBlurParams {
    mat4 uInvCurVP;
    mat4 uPrevVP;
    vec4 uParams0; // intensity, maxVelPx, sampleCount, velThreshold
    vec4 uParams1; // depthWeight, reversedZ, width, height
};
layout(set = 0, binding = 1) uniform sampler2D uColor;
layout(set = 0, binding = 2) uniform sampler2D uDepth;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 res = max(uParams1.zw, vec2(1.0));
    vec2 uv = gl_FragCoord.xy / res;
    vec4 center = texture(uColor, uv);

    float d = texture(uDepth, uv).r;
    float isRevZ = uParams1.y;
    float zGl = mix(2.0 * d - 1.0, 1.0 - 2.0 * d, isRevZ);
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    vec4 worldH = uInvCurVP * vec4(ndc, zGl, 1.0);
    if (abs(worldH.w) < 1e-6) {
        outColor = center;
        return;
    }

    vec4 prevClip = uPrevVP * vec4(worldH.xyz / worldH.w, 1.0);
    if (prevClip.w <= 1e-4) {
        outColor = center;
        return;
    }

    vec2 prevNdc = prevClip.xy / prevClip.w;
    vec2 prevUv = vec2(prevNdc.x * 0.5 + 0.5, 0.5 - prevNdc.y * 0.5);
    vec2 velPx = (uv - prevUv) * res * uParams0.x;
    float speedPx = length(velPx);
    if (speedPx <= uParams0.w) {
        outColor = center;
        return;
    }

    float maxVel = max(uParams0.y, 1.0);
    if (speedPx > maxVel)
        velPx *= maxVel / speedPx;

    vec2 velUv = velPx / res;
    int samples = clamp(int(uParams0.z + 0.5), 4, 24);
    float ign = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float depthWeightScale = uParams1.x * 200.0;

    vec4 accum = center;
    float weightSum = 1.0;
    for (int i = 0; i < samples; ++i) {
        float t = ((float(i) + ign) / float(samples)) - 0.5;
        vec2 suv = clamp(uv + velUv * t, vec2(0.001), vec2(0.999));
        float sd = texture(uDepth, suv).r;
        float w = (depthWeightScale > 0.0) ? exp(-abs(sd - d) * depthWeightScale) : 1.0;
        accum += texture(uColor, suv) * w;
        weightSum += w;
    }
    outColor = accum / max(weightSum, 1e-4);
}
)GLSL";

    Rendering::ShaderProgramCompileRequest req{};
    req.debugName = "ThreeJs.MotionBlur";
    req.cacheRoot = m_ShaderCacheRoot;
    Rendering::ShaderStageCompileSpec vsSpec{};
    vsSpec.stage = "vs";
    vsSpec.sourcePath = "ThreeJs.MotionBlur.vert";
    vsSpec.inlineSource = kMotionBlurVs;
    Rendering::ShaderStageCompileSpec fsSpec{};
    fsSpec.stage = "fs";
    fsSpec.sourcePath = "ThreeJs.MotionBlur.frag";
    fsSpec.inlineSource = kMotionBlurFs;
    req.stages = {vsSpec, fsSpec};

    std::string err;
    Rendering::ShaderProgramCompileResult compiled{};
    if (!Rendering::ShaderCompileService::CompileProgramToCache(req, Rendering::ShaderSourceKind::SpirV, compiled, &err))
    {
        Logger::Log::Warning("[ThreeJsMotionBlur] Shader compile failed: {}", err);
        return false;
    }

    Rendering::GraphicsPipelineDesc gd{};
    gd.Kind = Rendering::GraphicsPipelineKind::VertexFragment;
    gd.VertexShader = std::make_shared<const std::vector<uint8_t>>(compiled.stageBytes.at("vs"));
    gd.PixelShader = std::make_shared<const std::vector<uint8_t>>(compiled.stageBytes.at("fs"));
    if (!Rendering::MaterialHelper::ApplyShaderMetaToGraphicsDesc(
            *m_Device, compiled.meta, gd, Rendering::MaterialBuilder::MergeMode::Auto, {true, 128},
            [&](uint32_t setIndex, Rendering::DescriptorSetLayoutDesc& dsl) {
                if (setIndex == 0)
                    m_MotionBlurSet0Layout = dsl;
            },
            &err))
    {
        Logger::Log::Warning("[ThreeJsMotionBlur] Descriptor layout reflection failed: {}", err);
        return false;
    }

    for (const auto& set : compiled.meta.Sets)
    {
        if (set.Set != 0)
            continue;
        for (const auto& b : set.Bindings)
        {
            if (b.Name == "MotionBlurParams")
                m_MotionBlurUboBinding = static_cast<int32_t>(b.Binding);
            else if (b.Name == "uColor")
                m_MotionBlurColorBinding = static_cast<int32_t>(b.Binding);
            else if (b.Name == "uDepth")
                m_MotionBlurDepthBinding = static_cast<int32_t>(b.Binding);
        }
    }

    gd.Topology = Rendering::PrimitiveTopology::TriangleList;
    gd.Rasterization.frontFace = Rendering::FrontFace::CounterClockwise;
    gd.Rasterization.cullMode = Rendering::CullModeFlagBits::None;
    gd.DepthStencil.depthTestEnable = false;
    gd.DepthStencil.depthWriteEnable = false;
    gd.ColorBlend.attachments.push_back(Rendering::ColorBlendAttachmentState{});
    Rendering::DynamicStateInfo dyn{};
    dyn.states = {Rendering::DynamicState::Viewport, Rendering::DynamicState::Scissor};
    gd.DynamicState = std::move(dyn);
    gd.DebugName = "ThreeJs.MotionBlurPipeline";

    Rendering::PipelineFormatKey fk{};
    fk.ColorCount = 1;
    fk.ColorFormats[0] = Rendering::TextureFormat::RGBA8_UNORM;
    fk.DepthFormat = Rendering::TextureFormat::Unknown;
    fk.RasterizationSamples = 1;

    const Rendering::GraphicsPipelineId completeId = m_Device->InternGraphicsPipeline(std::move(gd));
    m_MotionBlurPipeline = m_Device->GetOrCreateGraphicsPipeline(completeId, fk);

    Rendering::SamplerDesc ls = Rendering::SamplerDesc::MaterialLinearClamp("ThreeJs.MotionBlurLinear");
    ls.mipFilter = 0;
    ls.maxLod = 0.0f;
    m_MotionBlurLinearSampler = m_Device->CreateSampler(ls);
    m_MotionBlurPointSampler = m_Device->CreateSampler(Rendering::SamplerDesc::PointClamp("ThreeJs.MotionBlurPoint"));

    return m_MotionBlurPipeline.IsValid();
}

void NativeWebGLRenderer::EnsureMotionBlurTextures(uint32_t depthWidth, uint32_t depthHeight, bool needDepthResolve)
{
    if (!m_Device)
        return;

    const uint32_t w = std::max(1u, m_OutputWidth);
    const uint32_t h = std::max(1u, m_OutputHeight);
    if (!m_MotionBlurTempColorTex.IsValid())
    {
        Rendering::TextureDesc td{};
        td.width = w;
        td.height = h;
        td.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
        td.persistent = true;
        td.debugName = "ThreeJs.MotionBlurColorCopy";
        m_MotionBlurTempColorTex = m_Device->CreateTexture(td);
        m_MotionBlurTempColorState = Rendering::ResourceState::Undefined;
    }

    if (needDepthResolve)
    {
        const uint32_t dw = std::max(1u, depthWidth);
        const uint32_t dh = std::max(1u, depthHeight);
        if (!m_MotionDepthTex.IsValid() || m_MotionDepthWidth != dw || m_MotionDepthHeight != dh)
        {
            if (m_MotionDepthTex.IsValid())
                m_Device->DestroyTexture(m_MotionDepthTex);
            Rendering::TextureDesc dd{};
            dd.width = dw;
            dd.height = dh;
            dd.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
            dd.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil | Rendering::TextureUsage::ShaderResource);
            dd.sampleCount = 1;
            dd.persistent = true;
            dd.debugName = "ThreeJs.MotionBlurResolvedDepth";
            m_MotionDepthTex = m_Device->CreateTexture(dd);
            m_MotionDepthState = Rendering::ResourceState::Undefined;
            m_MotionDepthWidth = dw;
            m_MotionDepthHeight = dh;
        }
    }
}

void NativeWebGLRenderer::SetOutputSize(uint32_t width, uint32_t height)
{
    const uint32_t w = std::max(1u, width);
    const uint32_t h = std::max(1u, height);
    if (m_OutputWidth == w && m_OutputHeight == h)
        return;
    m_OutputWidth = w;
    m_OutputHeight = h;
    EnsurePrimaryTargets();
}

uint32_t NativeWebGLRenderer::CreateTexture()
{
    const uint32_t id = m_NextId++;
    GpuTexture t{};
    t.Id = id;
    m_Textures.emplace(id, std::move(t));
    return id;
}

void NativeWebGLRenderer::DestroyTexture(uint32_t texId)
{
    const auto it = m_Textures.find(texId);
    if (it == m_Textures.end())
        return;
    if (m_Device)
    {
        if (!it->second.OwnedByRenderTarget && it->second.Handle.IsValid())
            m_Device->DestroyTexture(it->second.Handle);
        if (it->second.Sampler.IsValid())
            m_Device->DestroySampler(it->second.Sampler);
    }
    if (m_PathTracer)
        m_PathTracer->RemoveTexture(texId);
    m_Textures.erase(it);
}

void NativeWebGLRenderer::ConfigureTexture(uint32_t texId, uint32_t wrapS, uint32_t wrapT, uint32_t minFilter,
                                           uint32_t magFilter, bool generateMipmaps, float anisotropy)
{
    const auto it = m_Textures.find(texId);
    if (it == m_Textures.end())
        return;
    GpuTexture& t = it->second;
    const float maxAniso = m_Device ? std::max(1.0f, m_Device->GetCapabilities().maxSamplerAnisotropy) : 16.0f;
    const float clampedAniso = std::clamp(anisotropy, 1.0f, maxAniso);
    if (t.WrapS != wrapS || t.WrapT != wrapT || t.MinFilter != minFilter || t.MagFilter != magFilter ||
        t.GenerateMipmaps != generateMipmaps || std::abs(t.Anisotropy - clampedAniso) > 0.01f)
    {
        if (m_Device && t.Sampler.IsValid())
        {
            m_Device->DestroySampler(t.Sampler);
            t.Sampler = {};
        }
        t.WrapS = wrapS;
        t.WrapT = wrapT;
        t.MinFilter = minFilter;
        t.MagFilter = magFilter;
        t.GenerateMipmaps = generateMipmaps;
        t.Anisotropy = clampedAniso;
    }
}

void NativeWebGLRenderer::QueueTextureUpload(uint32_t texId, uint32_t width, uint32_t height,
                                               Rendering::TextureFormat format, const void* pixelBytes,
                                               size_t byteCount, bool flipY)
{
    if (!m_Device || !pixelBytes || byteCount == 0 || width == 0 || height == 0)
        return;
    const auto it = m_Textures.find(texId);
    if (it == m_Textures.end())
        return;

    GpuTexture& t = it->second;
    const uint32_t targetMips = t.GenerateMipmaps ? CalcMipCount(width, height) : 1u;
    if (!t.Handle.IsValid() || t.Width != width || t.Height != height || t.Format != format || t.MipLevels != targetMips)
    {
        if (t.Handle.IsValid() && !t.OwnedByRenderTarget)
            m_Device->DestroyTexture(t.Handle);
        Rendering::TextureDesc td{};
        td.width = width;
        td.height = height;
        td.mipLevels = targetMips;
        td.format = static_cast<uint32_t>(format);
        td.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst |
                                         (targetMips > 1u ? (Rendering::TextureUsage::TransferSrc |
                                                             Rendering::TextureUsage::RenderTarget)
                                                          : Rendering::TextureUsage::None));
        td.persistent = true;
        td.debugName = "ThreeJs.Texture2D";
        t.Handle = m_Device->CreateTexture(td);
        t.Width = width;
        t.Height = height;
        t.MipLevels = targetMips;
        t.Format = format;
        t.CurrentState = Rendering::ResourceState::Undefined;
    }

    if (m_PathTracer && m_PathTracer->IsSupported() &&
        (format == Rendering::TextureFormat::RGBA8_UNORM || format == Rendering::TextureFormat::RGBA8_SRGB) &&
        byteCount >= static_cast<size_t>(width) * static_cast<size_t>(height) * 4u)
    {
        m_PathTracer->UpsertTexture(texId, width, height, static_cast<const uint8_t*>(pixelBytes), flipY);
    }

    // Coalesce repeated same-size same-frame updates in place before falling back to append.
    for (size_t i = m_PendingUploads.size(); i > 0; --i)
    {
        PendingTextureUpload& existing = m_PendingUploads[i - 1u];
        if (existing.TexId == texId)
        {
            if (existing.Width == width && existing.Height == height && existing.Format == format &&
                existing.ByteCount == byteCount &&
                existing.ByteOffset + byteCount <= m_PendingUploadScratch.size())
            {
                std::memcpy(m_PendingUploadScratch.data() + existing.ByteOffset, pixelBytes, byteCount);
                existing.FlipY = flipY;
                return;
            }
            break;
        }
    }

    const size_t offset = m_PendingUploadScratch.size();
    m_PendingUploadScratch.resize(offset + byteCount);
    std::memcpy(m_PendingUploadScratch.data() + offset, pixelBytes, byteCount);

    PendingTextureUpload up;
    up.TexId = texId;
    up.Width = width;
    up.Height = height;
    up.Format = format;
    up.ByteOffset = offset;
    up.ByteCount = byteCount;
    up.FlipY = flipY;
    m_PendingUploads.push_back(up);
}

void NativeWebGLRenderer::AllocateRenderTargetResources(GpuRenderTarget& rt)
{
    if (!m_Device)
        return;

    const uint32_t w = std::max(1u, rt.Width);
    const uint32_t h = std::max(1u, rt.Height);
    const bool hasExplicitDepthTex = (rt.DepthTexId != 0);
    if (hasExplicitDepthTex)
        rt.Samples = 1u;

    const uint32_t count = std::min(rt.ColorTargetCount, kMaxColorTargets);
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t texId = rt.ColorTexIds[i];
        if (texId == 0)
            continue;
        GpuTexture& cTex = m_Textures[texId];
        cTex.Id = texId;
        cTex.OwnedByRenderTarget = true;
        cTex.Width = w;
        cTex.Height = h;
        cTex.Format = rt.ColorFormat;
        cTex.MipLevels = (i == 0 && rt.GenerateMipmaps) ? CalcMipCount(w, h) : 1u;
        cTex.GenerateMipmaps = (i == 0 && rt.GenerateMipmaps);
        cTex.IsDepth = false;

        Rendering::TextureDesc cd{};
        cd.width = w;
        cd.height = h;
        cd.mipLevels = cTex.MipLevels;
        cd.format = static_cast<uint32_t>(rt.ColorFormat);
        cd.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget | Rendering::TextureUsage::ShaderResource |
                                         Rendering::TextureUsage::TransferSrc | Rendering::TextureUsage::TransferDst);
        cd.sampleCount = 1;
        cd.persistent = true;
        cd.debugName = "ThreeJs.RenderTarget.Color";
        cTex.Handle = m_Device->CreateTexture(cd);
        cTex.CurrentState = Rendering::ResourceState::Undefined;

        if (rt.Samples > 1u)
        {
            Rendering::TextureDesc msaa{};
            msaa.width = w;
            msaa.height = h;
            msaa.format = static_cast<uint32_t>(rt.ColorFormat);
            msaa.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget);
            msaa.sampleCount = rt.Samples;
            msaa.persistent = true;
            msaa.debugName = "ThreeJs.RenderTarget.MsaaColor";
            rt.MsaaColorHandles[i] = m_Device->CreateTexture(msaa);
            rt.MsaaColorStates[i] = Rendering::ResourceState::Undefined;
        }
    }

    if (hasExplicitDepthTex)
    {
        GpuTexture& dTex = m_Textures[rt.DepthTexId];
        dTex.Id = rt.DepthTexId;
        dTex.OwnedByRenderTarget = true;
        dTex.Width = w;
        dTex.Height = h;
        dTex.Format = Rendering::TextureFormat::D32_FLOAT;
        dTex.MipLevels = 1;
        dTex.IsDepth = true;

        Rendering::TextureDesc dd{};
        dd.width = w;
        dd.height = h;
        dd.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
        dd.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil | Rendering::TextureUsage::ShaderResource);
        dd.sampleCount = 1u;
        dd.persistent = true;
        dd.debugName = "ThreeJs.RenderTarget.DepthTex";
        dTex.Handle = m_Device->CreateTexture(dd);
        dTex.CurrentState = Rendering::ResourceState::Undefined;
    }
    else if (rt.HasDepth)
    {
        Rendering::TextureDesc dd{};
        dd.width = w;
        dd.height = h;
        dd.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
        dd.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil |
                                         (rt.Samples == 1u ? Rendering::TextureUsage::ShaderResource
                                                           : Rendering::TextureUsage::None));
        dd.sampleCount = rt.Samples;
        dd.persistent = true;
        dd.debugName = "ThreeJs.RenderTarget.Depth";
        rt.InternalDepthHandle = m_Device->CreateTexture(dd);
        rt.InternalDepthState = Rendering::ResourceState::Undefined;
    }
}

void NativeWebGLRenderer::ReleaseRenderTargetResources(GpuRenderTarget& rt)
{
    if (!m_Device)
        return;

    for (uint32_t i = 0; i < kMaxColorTargets; ++i)
    {
        const uint32_t texId = rt.ColorTexIds[i];
        if (texId != 0)
        {
            if (auto it = m_Textures.find(texId); it != m_Textures.end() && it->second.Handle.IsValid())
            {
                m_Device->DestroyTexture(it->second.Handle);
                it->second.Handle = {};
                it->second.CurrentState = Rendering::ResourceState::Undefined;
            }
        }
        if (rt.MsaaColorHandles[i].IsValid())
        {
            m_Device->DestroyTexture(rt.MsaaColorHandles[i]);
            rt.MsaaColorHandles[i] = {};
            rt.MsaaColorStates[i] = Rendering::ResourceState::Undefined;
        }
    }
    if (rt.DepthTexId != 0)
    {
        if (auto it = m_Textures.find(rt.DepthTexId); it != m_Textures.end() && it->second.Handle.IsValid())
        {
            m_Device->DestroyTexture(it->second.Handle);
            it->second.Handle = {};
            it->second.CurrentState = Rendering::ResourceState::Undefined;
        }
    }
    if (rt.InternalDepthHandle.IsValid())
    {
        m_Device->DestroyTexture(rt.InternalDepthHandle);
        rt.InternalDepthHandle = {};
        rt.InternalDepthState = Rendering::ResourceState::Undefined;
    }
}

uint32_t NativeWebGLRenderer::CreateRenderTarget(uint32_t width, uint32_t height,
                                                 Rendering::TextureFormat colorFormat, bool hasDepth,
                                                 uint32_t outColorTexId, uint32_t outDepthTexId, uint32_t samples,
                                                 bool generateMipmaps)
{
    return CreateRenderTarget(width, height, colorFormat, hasDepth, &outColorTexId,
                              outColorTexId != 0 ? 1u : 0u, outDepthTexId, samples, generateMipmaps);
}

uint32_t NativeWebGLRenderer::CreateRenderTarget(uint32_t width, uint32_t height,
                                                 Rendering::TextureFormat colorFormat, bool hasDepth,
                                                 const uint32_t* outColorTexIds, uint32_t colorTexCount,
                                                 uint32_t outDepthTexId, uint32_t samples, bool generateMipmaps)
{
    const uint32_t id = m_NextId++;
    GpuRenderTarget rt{};
    rt.Id = id;
    rt.Width = std::max(1u, width);
    rt.Height = std::max(1u, height);
    rt.ColorFormat = colorFormat;
    rt.HasDepth = hasDepth;
    rt.DepthTexId = outDepthTexId;
    rt.Samples = (outDepthTexId != 0) ? 1u : ((samples > 1u) ? 4u : 1u);
    rt.GenerateMipmaps = generateMipmaps;
    const uint32_t count = std::min(colorTexCount, kMaxColorTargets);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (outColorTexIds && outColorTexIds[i] != 0)
            rt.ColorTexIds[rt.ColorTargetCount++] = outColorTexIds[i];
    }
    AllocateRenderTargetResources(rt);
    m_RenderTargets.emplace(id, std::move(rt));
    return id;
}

void NativeWebGLRenderer::ResizeRenderTarget(uint32_t rtId, uint32_t width, uint32_t height)
{
    const auto it = m_RenderTargets.find(rtId);
    if (it == m_RenderTargets.end())
        return;
    GpuRenderTarget& rt = it->second;
    const uint32_t w = std::max(1u, width);
    const uint32_t h = std::max(1u, height);
    if (rt.Width == w && rt.Height == h)
        return;
    ReleaseRenderTargetResources(rt);
    rt.Width = w;
    rt.Height = h;
    AllocateRenderTargetResources(rt);
}

void NativeWebGLRenderer::DestroyRenderTarget(uint32_t rtId)
{
    const auto it = m_RenderTargets.find(rtId);
    if (it == m_RenderTargets.end())
        return;
    ReleaseRenderTargetResources(it->second);
    m_RenderTargets.erase(it);
}

uint32_t NativeWebGLRenderer::CreateSharedVertexBuffer()
{
    const uint32_t id = m_NextId++;
    m_SharedVertexBuffers.emplace(id, SharedVertexBuffer{});
    return id;
}

void NativeWebGLRenderer::DestroySharedVertexBuffer(uint32_t bufId)
{
    const auto it = m_SharedVertexBuffers.find(bufId);
    if (it == m_SharedVertexBuffers.end())
        return;
    if (m_Device && it->second.Buf.IsValid())
        m_Device->DestroyBuffer(it->second.Buf);
    m_SharedVertexBuffers.erase(it);
}

void NativeWebGLRenderer::UploadSharedVertexBufferRange(uint32_t bufId, size_t totalCapacityBytes, size_t byteOffset,
                                                        const void* data, size_t byteCount)
{
    if (!m_Device)
        return;
    const auto it = m_SharedVertexBuffers.find(bufId);
    if (it == m_SharedVertexBuffers.end())
        return;

    SharedVertexBuffer& sb = it->second;
    // +8u tail padding guarantees a 1-float attribute mapped to R32G32_FLOAT at stride-4 never overreads.
    const size_t neededCapacity = std::max<size_t>(totalCapacityBytes + 8u, 64u);
    if (!sb.Buf.IsValid() || sb.CapacityBytes < neededCapacity)
    {
        if (sb.Buf.IsValid())
            m_Device->DestroyBuffer(sb.Buf);
        Rendering::BufferDesc bd{};
        bd.size = neededCapacity;
        bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Vertex);
        bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        bd.debugName = "ThreeJs.InterleavedVertexBuffer";
        sb.Buf = m_Device->CreateBuffer(bd);
        sb.CapacityBytes = sb.Buf.IsValid() ? neededCapacity : 0u;
        if (sb.Buf.IsValid())
        {
            if (void* ptr = m_Device->MapBuffer(sb.Buf))
            {
                std::memset(ptr, 0, sb.CapacityBytes);
                m_Device->UnmapBuffer(sb.Buf);
            }
        }
    }

    if (sb.Buf.IsValid() && data && byteCount > 0u && byteOffset + byteCount <= sb.CapacityBytes)
    {
        m_Device->UpdateBuffer(sb.Buf, byteOffset, byteCount, data);
        if (sb.CpuBytes.size() < sb.CapacityBytes)
            sb.CpuBytes.resize(sb.CapacityBytes, 0u);
        std::memcpy(sb.CpuBytes.data() + byteOffset, data, byteCount);
    }
}

uint32_t NativeWebGLRenderer::CreateGeometry()
{
    const uint32_t id = m_NextId++;
    GpuGeometry g{};
    g.Id = id;
    m_Geometries.emplace(id, std::move(g));
    return id;
}

void NativeWebGLRenderer::DestroyGeometry(uint32_t geomId)
{
    const auto it = m_Geometries.find(geomId);
    if (it == m_Geometries.end())
        return;
    if (m_PathTracer)
        m_PathTracer->RemoveGeometry(geomId);
    if (m_Device)
    {
        for (auto& [name, attr] : it->second.Attributes)
        {
            if (attr.Buf.IsValid())
                m_Device->DestroyBuffer(attr.Buf);
        }
        if (it->second.IndexBuf.IsValid())
            m_Device->DestroyBuffer(it->second.IndexBuf);
    }
    m_Geometries.erase(it);
}

void NativeWebGLRenderer::SetGeometryAttribute(uint32_t geomId, const std::string& name, const float* data,
                                               uint32_t itemSize, uint32_t vertexCount, bool instanced)
{
    if (!m_Device || !data || vertexCount == 0 || itemSize == 0)
        return;
    const auto it = m_Geometries.find(geomId);
    if (it == m_Geometries.end())
        return;

    const auto [attrIt, isNew] = it->second.Attributes.try_emplace(name);
    AttrBuffer& attr = attrIt->second;
    if (isNew || attr.SharedBufId != 0 || attr.ItemSize != itemSize || attr.Instanced != instanced)
        ++it->second.LayoutVersion;
    attr.SharedBufId = 0;
    attr.StrideBytes = 0;
    attr.OffsetBytes = 0;
    attr.ItemSize = itemSize;
    attr.UploadFloatsPerItem = (itemSize == 1u) ? 2u : std::min(itemSize, 4u);
    attr.VertexCount = vertexCount;
    attr.Instanced = instanced;

    // For multi-column matrices (16 floats -> 4 vec4s), upload verbatim 16 floats per instance
    const uint32_t actualFloatsPerItem = (itemSize > 4u) ? itemSize : attr.UploadFloatsPerItem;
    const size_t neededBytes = static_cast<size_t>(vertexCount) * actualFloatsPerItem * sizeof(float);

    if (!attr.Buf.IsValid() || attr.CapacityBytes < neededBytes)
    {
        if (attr.Buf.IsValid())
            m_Device->DestroyBuffer(attr.Buf);
        const size_t allocBytes = std::max(neededBytes, size_t(64));
        Rendering::BufferDesc bd{};
        bd.size = allocBytes;
        bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Vertex);
        bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        bd.debugName = "ThreeJs.VertexAttr";
        attr.Buf = m_Device->CreateBuffer(bd);
        attr.CapacityBytes = allocBytes;
    }

    if (!attr.Buf.IsValid())
        return;

    if (itemSize == 1u)
    {
        std::vector<float> widened(static_cast<size_t>(vertexCount) * 2u, 0.0f);
        for (uint32_t i = 0; i < vertexCount; ++i)
            widened[i * 2u] = data[i];
        m_Device->UpdateBuffer(attr.Buf, 0, neededBytes, widened.data());
    }
    else
    {
        m_Device->UpdateBuffer(attr.Buf, 0, neededBytes, data);
    }

    if (itemSize == 3u && (name == "position" || name == "normal"))
    {
        auto& dstVec = (name == "position") ? it->second.PathTraceData.Positions : it->second.PathTraceData.Normals;
        dstVec.assign(data, data + static_cast<size_t>(vertexCount) * 3u);
        ++it->second.PathTraceData.Version;
        it->second.PathTraceDirty = true;
    }
    else if (itemSize == 2u && name == "uv")
    {
        it->second.PathTraceData.Uvs.assign(data, data + static_cast<size_t>(vertexCount) * 2u);
        ++it->second.PathTraceData.Version;
        it->second.PathTraceDirty = true;
    }
}

void NativeWebGLRenderer::SetGeometryInterleavedAttribute(uint32_t geomId, const std::string& name, uint32_t sharedBufId,
                                                          uint32_t itemSize, uint32_t strideBytes,
                                                          uint32_t offsetBytes, uint32_t vertexCount, bool instanced)
{
    if (!m_Device || sharedBufId == 0u || itemSize == 0u || strideBytes == 0u)
        return;
    const auto it = m_Geometries.find(geomId);
    if (it == m_Geometries.end())
        return;

    const auto [attrIt, isNew] = it->second.Attributes.try_emplace(name);
    AttrBuffer& attr = attrIt->second;
    if (isNew || attr.SharedBufId != sharedBufId || attr.ItemSize != itemSize || attr.StrideBytes != strideBytes ||
        attr.OffsetBytes != offsetBytes || attr.Instanced != instanced)
    {
        ++it->second.LayoutVersion;
    }
    if (attr.Buf.IsValid())
    {
        m_Device->DestroyBuffer(attr.Buf);
        attr.Buf = {};
        attr.CapacityBytes = 0;
    }
    attr.SharedBufId = sharedBufId;
    attr.ItemSize = itemSize;
    attr.UploadFloatsPerItem = (itemSize == 1u) ? 2u : std::min(itemSize, 4u);
    attr.StrideBytes = strideBytes;
    attr.OffsetBytes = offsetBytes;
    attr.VertexCount = vertexCount;
    attr.Instanced = instanced;

    if ((itemSize == 3u && (name == "position" || name == "normal")) || (itemSize == 2u && name == "uv"))
    {
        if (const auto sbIt = m_SharedVertexBuffers.find(sharedBufId);
            sbIt != m_SharedVertexBuffers.end() && !sbIt->second.CpuBytes.empty())
        {
            const auto& raw = sbIt->second.CpuBytes;
            auto& dstVec = (name == "position")
                               ? it->second.PathTraceData.Positions
                               : ((name == "normal") ? it->second.PathTraceData.Normals : it->second.PathTraceData.Uvs);
            dstVec.resize(static_cast<size_t>(vertexCount) * itemSize);
            for (uint32_t v = 0; v < vertexCount; ++v)
            {
                const size_t byteOff = static_cast<size_t>(offsetBytes) + static_cast<size_t>(v) * strideBytes;
                if (byteOff + static_cast<size_t>(itemSize) * sizeof(float) <= raw.size())
                    std::memcpy(&dstVec[static_cast<size_t>(v) * itemSize], raw.data() + byteOff,
                                static_cast<size_t>(itemSize) * sizeof(float));
            }
            ++it->second.PathTraceData.Version;
            it->second.PathTraceDirty = true;
        }
    }
}

void NativeWebGLRenderer::SetGeometryIndex(uint32_t geomId, const void* data, size_t byteCount, bool isUint32,
                                           uint32_t indexCount)
{
    if (!m_Device || !data || byteCount == 0 || indexCount == 0)
        return;
    const auto it = m_Geometries.find(geomId);
    if (it == m_Geometries.end())
        return;

    GpuGeometry& geom = it->second;
    geom.IndexKind = isUint32 ? Rendering::IndexType::Uint32 : Rendering::IndexType::Uint16;
    geom.IndexCount = indexCount;

    geom.PathTraceData.Indices.resize(indexCount);
    if (isUint32)
    {
        const size_t copyCount = std::min<size_t>(indexCount, byteCount / sizeof(uint32_t));
        std::memcpy(geom.PathTraceData.Indices.data(), data, copyCount * sizeof(uint32_t));
    }
    else
    {
        const auto* u16 = static_cast<const uint16_t*>(data);
        const size_t copyCount = std::min<size_t>(indexCount, byteCount / sizeof(uint16_t));
        for (size_t i = 0; i < copyCount; ++i)
            geom.PathTraceData.Indices[i] = static_cast<uint32_t>(u16[i]);
    }
    ++geom.PathTraceData.Version;
    geom.PathTraceDirty = true;

    if (!geom.IndexBuf.IsValid() || geom.IndexCapacityBytes < byteCount)
    {
        if (geom.IndexBuf.IsValid())
            m_Device->DestroyBuffer(geom.IndexBuf);
        const size_t allocBytes = std::max(byteCount, size_t(64));
        Rendering::BufferDesc bd{};
        bd.size = allocBytes;
        bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Index);
        bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        bd.debugName = "ThreeJs.IndexBuffer";
        geom.IndexBuf = m_Device->CreateBuffer(bd);
        geom.IndexCapacityBytes = allocBytes;
    }
    if (geom.IndexBuf.IsValid())
        m_Device->UpdateBuffer(geom.IndexBuf, 0, byteCount, data);
}

uint32_t NativeWebGLRenderer::GetOrCompileProgram(const std::string& vertexSource, const std::string& fragmentSource,
                                                  const std::vector<std::pair<std::string, std::string>>& defines,
                                                  bool isPoints, bool isDepthMaterial, std::string& outError)
{
    std::ostringstream keyStream;
    keyStream << (isDepthMaterial ? "DEPTH" : "STD") << "|" << (isPoints ? "PTS" : "TRI") << "|";
    for (const auto& [k, v] : defines)
        keyStream << k << "=" << v << ";";
    keyStream << "|" << HashString(vertexSource) << ":" << HashString(fragmentSource);
    const std::string cacheKey = keyStream.str();

    if (const auto hit = m_ProgramCache.find(cacheKey); hit != m_ProgramCache.end())
        return hit->second;

    GlslTranspileOptions opts;
    opts.Defines = defines;
    opts.IsPoints = isPoints;
    TranspiledProgram transpiled =
        isDepthMaterial ? GlslTranspiler::BuildMeshDepthProgram()
                        : GlslTranspiler::Transpile(vertexSource, fragmentSource, opts);
    if (!transpiled.Success)
    {
        outError = transpiled.Error;
        return 0;
    }

    Rendering::ShaderProgramCompileRequest req{};
    const uint64_t vsHash = HashString(transpiled.VertexGlsl450);
    const uint64_t fsHash = HashString(transpiled.FragmentGlsl450);
    char shaderHashName[64]{};
    std::snprintf(shaderHashName, sizeof(shaderHashName),
                  isDepthMaterial ? "ThreeJs.MeshDepth.%016llx_%016llx" : "ThreeJs.Shader.%016llx_%016llx",
                  static_cast<unsigned long long>(vsHash), static_cast<unsigned long long>(fsHash));
    req.debugName = shaderHashName;
    req.cacheRoot = m_ShaderCacheRoot;

    Rendering::ShaderStageCompileSpec vsSpec{};
    vsSpec.stage = "vs";
    vsSpec.sourcePath = req.debugName + ".vert";
    vsSpec.inlineSource = transpiled.VertexGlsl450;

    Rendering::ShaderStageCompileSpec fsSpec{};
    fsSpec.stage = "fs";
    fsSpec.sourcePath = req.debugName + ".frag";
    fsSpec.inlineSource = transpiled.FragmentGlsl450;
    req.stages = {vsSpec, fsSpec};

    Rendering::ShaderProgramCompileResult compiled{};
    if (!Rendering::ShaderCompileService::CompileProgramToCache(req, Rendering::ShaderSourceKind::SpirV, compiled,
                                                                 &outError))
    {
        return 0;
    }

    GpuProgram prog{};
    prog.Id = m_NextId++;
    prog.Transpiled = std::move(transpiled);
    prog.Meta = std::move(compiled.meta);
    prog.VsBytes = std::make_shared<const std::vector<uint8_t>>(compiled.stageBytes.at("vs"));
    prog.FsBytes = std::make_shared<const std::vector<uint8_t>>(compiled.stageBytes.at("fs"));

    Rendering::GraphicsPipelineDesc templateDesc{};
    if (!Rendering::MaterialHelper::ApplyShaderMetaToGraphicsDesc(
            *m_Device, prog.Meta, templateDesc, Rendering::MaterialBuilder::MergeMode::Auto, {true, 128},
            [&](uint32_t setIndex, Rendering::DescriptorSetLayoutDesc& dsl) {
                if (setIndex == 0)
                    prog.Set0Layout = dsl;
            },
            &outError))
    {
        return 0;
    }
    prog.DescriptorLayoutIds = std::move(templateDesc.DescriptorSetLayouts);

    for (const auto& set : prog.Meta.Sets)
    {
        if (set.Set != 0)
            continue;
        for (const auto& b : set.Bindings)
        {
            if (b.Name == "ThreeBuiltins")
            {
                prog.BuiltinsBinding = static_cast<int32_t>(b.Binding);
            }
            else if (b.Name == "ThreeUserUniforms" && b.Block)
            {
                prog.UserUboBinding = static_cast<int32_t>(b.Binding);
                prog.UserUboSize = b.Block->Size;
                for (const auto& m : b.Block->Members)
                {
                    UniformMemberLayout layout;
                    layout.Offset = m.Offset;
                    layout.Size = m.Size;
                    layout.Rows = m.Type.Rows;
                    layout.Cols = m.Type.Cols;
                    layout.VecSize = m.Type.VecSize;
                    layout.MatrixStride = m.MatrixStride;
                    prog.UserMembers.emplace(m.Name, layout);
                    prog.OrderedUserMembers.push_back({m.Name, layout});
                }
            }
        }
        for (const GlslSamplerDesc& s : prog.Transpiled.Samplers)
        {
            for (const auto& b : set.Bindings)
            {
                if (b.Name == s.Name)
                {
                    prog.OrderedSamplers.push_back({s.Name, static_cast<int32_t>(b.Binding)});
                    break;
                }
            }
        }
    }

    const uint32_t progId = prog.Id;
    m_ProgramCache.emplace(cacheKey, progId);
    m_Programs.emplace(progId, std::move(prog));
    return progId;
}

uint32_t NativeWebGLRenderer::ProgramUserUboSize(uint32_t progId) const
{
    const auto it = m_Programs.find(progId);
    return (it != m_Programs.end()) ? it->second.UserUboSize : 0u;
}

const std::vector<NativeWebGLRenderer::ProgramUniformBinding>& NativeWebGLRenderer::ProgramUserUniforms(
    uint32_t progId) const
{
    static const std::vector<ProgramUniformBinding> kEmpty;
    const auto it = m_Programs.find(progId);
    return (it != m_Programs.end()) ? it->second.OrderedUserMembers : kEmpty;
}

const std::vector<NativeWebGLRenderer::ProgramSamplerBinding>& NativeWebGLRenderer::ProgramSamplerBindings(
    uint32_t progId) const
{
    static const std::vector<ProgramSamplerBinding> kEmpty;
    const auto it = m_Programs.find(progId);
    return (it != m_Programs.end()) ? it->second.OrderedSamplers : kEmpty;
}

void NativeWebGLRenderer::WriteUniformLayout(uint8_t* dstBytes, size_t dstSize, const UniformMemberLayout& layout,
                                               const float* values, uint32_t valueFloatCount, bool isBool)
{
    if (!dstBytes || !values || valueFloatCount == 0 || layout.Offset + layout.Size > dstSize)
        return;

    if (isBool)
    {
        const uint32_t flag = (values[0] != 0.0f) ? 1u : 0u;
        std::memcpy(dstBytes + layout.Offset, &flag, std::min<uint32_t>(layout.Size, sizeof(uint32_t)));
        return;
    }

    // Handle std140 mat3 (3 columns padded to 16-byte stride) cleanly
    if (valueFloatCount == 9 && layout.Cols == 3 && layout.Rows == 3 && layout.Size >= 48)
    {
        const uint32_t stride = layout.MatrixStride.value_or(16u);
        for (uint32_t col = 0; col < 3; ++col)
            std::memcpy(dstBytes + layout.Offset + col * stride, values + col * 3u, 3u * sizeof(float));
        return;
    }

    const size_t copyBytes = std::min<size_t>(layout.Size, static_cast<size_t>(valueFloatCount) * sizeof(float));
    std::memcpy(dstBytes + layout.Offset, values, copyBytes);
}

bool NativeWebGLRenderer::BuildUniformBlob(uint32_t progId, std::vector<uint8_t>& outBytes) const
{
    const auto it = m_Programs.find(progId);
    if (it == m_Programs.end())
        return false;
    outBytes.assign(it->second.UserUboSize, 0u);
    return true;
}

bool NativeWebGLRenderer::WriteUniformMember(uint32_t progId, std::vector<uint8_t>& uniformBytes,
                                               const std::string& name, const float* values, uint32_t valueFloatCount,
                                               bool isBool) const
{
    const auto progIt = m_Programs.find(progId);
    if (progIt == m_Programs.end() || !values || valueFloatCount == 0)
        return false;
    const auto memIt = progIt->second.UserMembers.find(name);
    if (memIt == progIt->second.UserMembers.end())
        return false;
    if (memIt->second.Offset + memIt->second.Size > uniformBytes.size())
        return false;
    WriteUniformLayout(uniformBytes.data(), uniformBytes.size(), memIt->second, values, valueFloatCount, isBool);
    return true;
}

const std::vector<GlslSamplerDesc>& NativeWebGLRenderer::ProgramSamplers(uint32_t progId) const
{
    static const std::vector<GlslSamplerDesc> kEmpty;
    const auto it = m_Programs.find(progId);
    return (it != m_Programs.end()) ? it->second.Transpiled.Samplers : kEmpty;
}

Rendering::SamplerHandle NativeWebGLRenderer::ResolveSampler(GpuTexture& tex)
{
    if (tex.Sampler.IsValid())
        return tex.Sampler;
    if (!m_Device)
        return m_DefaultSampler;

    Rendering::SamplerDesc sd{};
    sd.addressModeU = MapAddressMode(tex.WrapS);
    sd.addressModeV = MapAddressMode(tex.WrapT);
    sd.addressModeW = 2;
    uint32_t minF = 1, mipF = 1, magF = 1, unused = 1;
    MapFilter(tex.MinFilter, minF, mipF);
    MapFilter(tex.MagFilter, magF, unused);
    sd.minFilter = minF;
    sd.magFilter = magF;
    sd.mipFilter = mipF;
    sd.maxLod = tex.GenerateMipmaps ? 1000.0f : 0.0f;
    sd.maxAnisotropy = tex.Anisotropy;
    sd.debugName = "ThreeJs.Sampler";
    tex.Sampler = m_Device->CreateSampler(sd);
    return tex.Sampler.IsValid() ? tex.Sampler : m_DefaultSampler;
}

void NativeWebGLRenderer::TransitionTexture(Rendering::CommandList& cmd, Rendering::TextureHandle tex,
                                            Rendering::ResourceState& state, Rendering::ResourceState targetState,
                                            uint32_t baseMip, uint32_t mipCount)
{
    if (!tex.IsValid() || state == targetState)
        return;
    cmd.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(tex, state, targetState, baseMip, mipCount, 0u, 1u));
    if (baseMip == 0)
        state = targetState;
}

void NativeWebGLRenderer::FlushTextureUploads(Rendering::CommandList& cmd)
{
    if (!m_Device)
        return;

    if (!m_DefaultWhiteUploaded && m_DefaultWhiteTex.IsValid())
    {
        const uint8_t fallback[4] = {0, 0, 0, 255};
        Rendering::BufferDesc sb{};
        sb.size = 256;
        sb.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
        sb.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        sb.debugName = "ThreeJs.DefaultWhiteStage";
        Rendering::BufferHandle stage = m_Device->CreateBuffer(sb);
        if (stage.IsValid())
        {
            if (void* ptr = m_Device->MapBuffer(stage))
            {
                std::memcpy(ptr, fallback, sizeof(fallback));
                m_Device->UnmapBuffer(stage);
            }
            cmd.CopyBufferToTextureSubresource(stage, m_DefaultWhiteTex, 0, 0, 1, 1, 0, 4, 1, 4, 0, 0,
                                               m_DefaultWhiteState);
            cmd.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                m_DefaultWhiteTex, Rendering::ResourceState::CopyDest, Rendering::ResourceState::ShaderResource));
            m_DefaultWhiteState = Rendering::ResourceState::ShaderResource;
            m_RetiredStagingBuffers[m_ActiveRingSlot].push_back(stage);
        }
        m_DefaultWhiteUploaded = true;
    }

    if (m_PendingUploads.empty())
        return;

    const uint32_t rowAlign = std::max(1u, m_Device->GetCapabilities().textureCopyRowPitchAlignment);
    const size_t offsetAlign = std::max<size_t>(512u, rowAlign);

    // Coalesce multiple updates to the same texture within one frame (keep the latest).
    m_ActiveUploadIndices.clear();
    m_ActiveUploadIndices.reserve(m_PendingUploads.size());
    for (size_t i = m_PendingUploads.size(); i > 0; --i)
    {
        const size_t idx = i - 1u;
        const PendingTextureUpload& up = m_PendingUploads[idx];
        auto texIt = m_Textures.find(up.TexId);
        if (texIt == m_Textures.end() || !texIt->second.Handle.IsValid())
            continue;
        bool duplicate = false;
        for (size_t prevIdx : m_ActiveUploadIndices)
        {
            if (m_PendingUploads[prevIdx].TexId == up.TexId)
            {
                duplicate = true;
                break;
            }
        }
        if (!duplicate)
            m_ActiveUploadIndices.push_back(idx);
    }
    std::reverse(m_ActiveUploadIndices.begin(), m_ActiveUploadIndices.end());

    m_StagedUploadSlices.clear();
    m_StagedUploadSlices.reserve(m_ActiveUploadIndices.size());
    size_t totalRingBytes = 0;

    for (size_t idx : m_ActiveUploadIndices)
    {
        const PendingTextureUpload& up = m_PendingUploads[idx];
        const size_t bpp = FormatBytesPerPixel(up.Format);
        const uint32_t srcPitch = up.Width * static_cast<uint32_t>(bpp);
        const uint32_t dstPitch = AlignUp(srcPitch, rowAlign);
        const size_t stagingBytes = static_cast<size_t>(dstPitch) * up.Height;

        totalRingBytes = (totalRingBytes + offsetAlign - 1u) & ~(offsetAlign - 1u);
        m_StagedUploadSlices.push_back({idx, totalRingBytes, dstPitch, srcPitch, stagingBytes});
        totalRingBytes += stagingBytes;
    }

    if (totalRingBytes > 0u)
    {
        Rendering::BufferHandle& ringBuf = m_TexUploadRing[m_ActiveRingSlot];
        size_t& ringCap = m_TexUploadRingCapacity[m_ActiveRingSlot];
        if (!ringBuf.IsValid() || ringCap < totalRingBytes)
        {
            if (ringBuf.IsValid())
                m_RetiredStagingBuffers[m_ActiveRingSlot].push_back(ringBuf);
            const size_t newCap = std::max<size_t>({totalRingBytes * 2u, ringCap * 2u, 262144u});
            Rendering::BufferDesc bd{};
            bd.size = newCap;
            bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
            bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
            bd.debugName = "ThreeJs.TexUploadRing";
            ringBuf = m_Device->CreateBuffer(bd);
            ringCap = ringBuf.IsValid() ? newCap : 0u;
        }

        if (ringBuf.IsValid())
        {
            if (void* mapped = m_Device->MapBuffer(ringBuf))
            {
                auto* dstBase = static_cast<uint8_t*>(mapped);
                const uint8_t* scratchBase = m_PendingUploadScratch.data();
                const size_t scratchSize = m_PendingUploadScratch.size();
                for (const StagedUploadSlice& s : m_StagedUploadSlices)
                {
                    const PendingTextureUpload& up = m_PendingUploads[s.UploadIndex];
                    if (up.ByteOffset + up.ByteCount > scratchSize)
                        continue;
                    const uint8_t* srcPixels = scratchBase + up.ByteOffset;
                    uint8_t* dst = dstBase + s.OffsetBytes;
                    const bool doFlip = up.FlipY && up.Height > 1u && (up.ByteCount % up.Height) == 0u;
                    if (!doFlip && s.DstPitch == s.SrcPitch)
                    {
                        std::memcpy(dst, srcPixels, std::min(up.ByteCount, s.StagingBytes));
                    }
                    else
                    {
                        const size_t rowCopy = std::min<size_t>(s.SrcPitch, up.ByteCount / std::max(1u, up.Height));
                        for (uint32_t row = 0; row < up.Height; ++row)
                        {
                            const uint32_t srcRow = doFlip ? (up.Height - 1u - row) : row;
                            const size_t srcOff = static_cast<size_t>(srcRow) * rowCopy;
                            if (srcOff + rowCopy <= up.ByteCount)
                                std::memcpy(dst + static_cast<size_t>(row) * s.DstPitch, srcPixels + srcOff, rowCopy);
                        }
                    }
                }
                m_Device->UnmapBuffer(ringBuf);

                for (const StagedUploadSlice& s : m_StagedUploadSlices)
                {
                    const PendingTextureUpload& up = m_PendingUploads[s.UploadIndex];
                    GpuTexture& tex = m_Textures[up.TexId];
                    cmd.CopyBufferToTextureSubresource(ringBuf, tex.Handle, 0, 0, up.Width, up.Height, s.OffsetBytes,
                                                       s.DstPitch, 1, s.StagingBytes, 0, 0, tex.CurrentState);
                    tex.CurrentState = Rendering::ResourceState::CopyDest;

                    if (tex.MipLevels > 1u)
                    {
                        for (uint32_t m = 1; m < tex.MipLevels; ++m)
                            cmd.BlitImageMip(tex.Handle, m - 1u, m, 0u);
                    }

                    TransitionTexture(cmd, tex.Handle, tex.CurrentState, Rendering::ResourceState::ShaderResource, 0u,
                                      tex.MipLevels);
                }
            }
        }
    }

    m_PendingUploads.clear();
    m_PendingUploadScratch.clear();
}

Rendering::PipelineHandle NativeWebGLRenderer::ResolvePipeline(GpuProgram& prog, const GpuGeometry& geom,
                                                               const WebGLRecordedDraw& draw,
                                                               Rendering::TextureFormat colorFmt, uint8_t colorCount,
                                                               Rendering::TextureFormat depthFmt, uint8_t samples,
                                                               bool reversedZ)
{
    struct SharedSlotMap
    {
        uint32_t SharedBufId = 0;
        bool Instanced = false;
        uint32_t BindingSlot = 0;
    };

    uint64_t attrHash = 0;
    auto& geomCacheEntry = prog.GeomLayoutCache[geom.Id];
    if (geomCacheEntry.LayoutVersion == geom.LayoutVersion)
    {
        attrHash = geomCacheEntry.AttrHash;
    }
    else
    {
        uint32_t sharedBufIds[16]{};
        bool sharedInst[16]{};
        uint32_t sharedCount = 0;
        for (const auto& a : prog.Transpiled.Attributes)
        {
            if (const auto it = geom.Attributes.find(a.Name); it != geom.Attributes.end())
            {
                attrHash ^= HashString(a.Name) ^ (static_cast<uint64_t>(it->second.ItemSize) << 4);
                if (it->second.Instanced)
                    attrHash ^= 0x100000000ull;
                if (it->second.SharedBufId != 0)
                {
                    uint32_t groupIdx = 0;
                    bool foundGroup = false;
                    for (uint32_t i = 0; i < sharedCount; ++i)
                    {
                        if (sharedBufIds[i] == it->second.SharedBufId && sharedInst[i] == it->second.Instanced)
                        {
                            groupIdx = i;
                            foundGroup = true;
                            break;
                        }
                    }
                    if (!foundGroup && sharedCount < 16u)
                    {
                        groupIdx = sharedCount;
                        sharedBufIds[sharedCount] = it->second.SharedBufId;
                        sharedInst[sharedCount] = it->second.Instanced;
                        ++sharedCount;
                    }
                    attrHash ^= (static_cast<uint64_t>(groupIdx + 1u) << 40) ^
                                (static_cast<uint64_t>(it->second.StrideBytes) << 48) ^
                                (static_cast<uint64_t>(it->second.OffsetBytes) << 16);
                }
            }
        }
        geomCacheEntry.LayoutVersion = geom.LayoutVersion;
        geomCacheEntry.AttrHash = attrHash;
    }

    const uint8_t effectiveColorCount =
        (colorFmt != Rendering::TextureFormat::Unknown && colorCount > 0u)
            ? static_cast<uint8_t>(std::min<uint32_t>(colorCount, kMaxColorTargets))
            : 0u;

    PipelineVariantKey key{};
    key.AttrMaskHash = attrHash;
    key.ColorFormat = colorFmt;
    key.DepthFormat = depthFmt;
    key.ColorCount = effectiveColorCount;
    key.Samples = samples;
    key.Side = draw.Side;
    key.DepthTest = draw.DepthTest;
    key.DepthWrite = draw.DepthWrite;
    key.ReversedZ = reversedZ;
    key.Blending = draw.Blending;
    key.IsPoints = draw.IsPoints;

    if (const auto found = prog.Pipelines.find(key); found != prog.Pipelines.end())
        return found->second;

    Rendering::GraphicsPipelineDesc gd{};
    gd.Kind = Rendering::GraphicsPipelineKind::VertexFragment;
    gd.VertexShader = prog.VsBytes;
    if (colorFmt != Rendering::TextureFormat::Unknown)
        gd.PixelShader = prog.FsBytes;
    gd.DescriptorSetLayouts = prog.DescriptorLayoutIds;
    gd.Topology = draw.IsPoints ? Rendering::PrimitiveTopology::PointList
                                : Rendering::PrimitiveTopology::TriangleList;

    // Lucia normalizes both Vulkan (via negative viewport) and Metal (native Y-up NDC)
    // to Y-up clip space with Flipped=false, so OpenGL CCW front-faces stay CounterClockwise.
    gd.Rasterization.frontFace = Rendering::FrontFace::CounterClockwise;
    if (draw.Side == WebGLCullSide::Front)
        gd.Rasterization.cullMode = Rendering::CullModeFlagBits::Back;
    else if (draw.Side == WebGLCullSide::Back)
        gd.Rasterization.cullMode = Rendering::CullModeFlagBits::Front;
    else
        gd.Rasterization.cullMode = Rendering::CullModeFlagBits::None;

    gd.DepthStencil.depthTestEnable = (depthFmt != Rendering::TextureFormat::Unknown) && draw.DepthTest;
    gd.DepthStencil.depthWriteEnable = (depthFmt != Rendering::TextureFormat::Unknown) && draw.DepthWrite;
    gd.DepthStencil.depthCompareOp =
        reversedZ ? Rendering::CompareOp::GreaterOrEqual : Rendering::CompareOp::LessOrEqual;

    if (effectiveColorCount > 0u)
    {
        for (uint8_t cIdx = 0; cIdx < effectiveColorCount; ++cIdx)
        {
            Rendering::ColorBlendAttachmentState att{};
            if (draw.Blending == WebGLBlendMode::Normal)
            {
                att.blendEnable = true;
                att.srcColorBlendFactor = Rendering::BlendFactor::SrcAlpha;
                att.dstColorBlendFactor = Rendering::BlendFactor::OneMinusSrcAlpha;
                att.srcAlphaBlendFactor = Rendering::BlendFactor::One;
                att.dstAlphaBlendFactor = Rendering::BlendFactor::OneMinusSrcAlpha;
            }
            else if (draw.Blending == WebGLBlendMode::Additive)
            {
                att.blendEnable = true;
                att.srcColorBlendFactor = Rendering::BlendFactor::SrcAlpha;
                att.dstColorBlendFactor = Rendering::BlendFactor::One;
                att.srcAlphaBlendFactor = Rendering::BlendFactor::One;
                att.dstAlphaBlendFactor = Rendering::BlendFactor::One;
            }
            gd.ColorBlend.attachments.push_back(att);
        }
    }

    Rendering::DynamicStateInfo dyn{};
    dyn.states = {Rendering::DynamicState::Viewport, Rendering::DynamicState::Scissor};
    gd.DynamicState = std::move(dyn);
    gd.DebugName = "ThreeJs.Pipeline";

    Rendering::PipelineFormatKey fk{};
    if (effectiveColorCount > 0u)
    {
        fk.ColorCount = effectiveColorCount;
        for (uint8_t cIdx = 0; cIdx < effectiveColorCount; ++cIdx)
            fk.ColorFormats[cIdx] = colorFmt;
    }
    fk.DepthFormat = depthFmt;
    fk.RasterizationSamples = samples;

    bool hasInstMat = false;
    uint32_t instMatSlot = 0;
    std::vector<SharedSlotMap> sharedSlots;

    for (const auto& a : prog.Transpiled.Attributes)
    {
        if (a.Name.rfind("_ge_instanceMatrix", 0) == 0)
        {
            const uint32_t col = static_cast<uint32_t>(a.Name.back() - '0');
            if (!hasInstMat)
            {
                hasInstMat = true;
                instMatSlot = a.Location;
                gd.VertexBindings.push_back({instMatSlot, WebGLRecordedDraw::kInstanceMatrixBytes, 1u});
            }
            gd.VertexAttributes.push_back(
                {a.Location, instMatSlot, Rendering::Format::R32G32B32A32_FLOAT, col * 16u});
            continue;
        }

        const auto attrIt = geom.Attributes.find(a.Name);
        if (attrIt != geom.Attributes.end())
        {
            const AttrBuffer& ab = attrIt->second;
            if (ab.SharedBufId != 0)
            {
                uint32_t slot = a.Location;
                bool found = false;
                for (const auto& s : sharedSlots)
                {
                    if (s.SharedBufId == ab.SharedBufId && s.Instanced == ab.Instanced)
                    {
                        slot = s.BindingSlot;
                        found = true;
                        break;
                    }
                }
                if (!found)
                {
                    sharedSlots.push_back({ab.SharedBufId, ab.Instanced, slot});
                    gd.VertexBindings.push_back({slot, ab.StrideBytes, ab.Instanced ? 1u : 0u});
                }
                gd.VertexAttributes.push_back(
                    {a.Location, slot, VertexFormatForFloats(ab.ItemSize), ab.OffsetBytes});
            }
            else
            {
                const uint32_t floatsPerVertex = ab.UploadFloatsPerItem;
                gd.VertexBindings.push_back({a.Location, floatsPerVertex * static_cast<uint32_t>(sizeof(float)),
                                             ab.Instanced ? 1u : 0u});
                gd.VertexAttributes.push_back(
                    {a.Location, a.Location, VertexFormatForFloats(floatsPerVertex), 0u});
            }
        }
        else
        {
            // Bind dummy instanced zero vec4 for undeclared optional attributes
            gd.VertexBindings.push_back({a.Location, 16u, 1u});
            gd.VertexAttributes.push_back(
                {a.Location, a.Location, Rendering::Format::R32G32B32A32_FLOAT, 0u});
        }
    }

    const Rendering::GraphicsPipelineId completeId = m_Device->InternGraphicsPipeline(std::move(gd));
    const Rendering::PipelineHandle handle = m_Device->GetOrCreateGraphicsPipeline(completeId, fk);
    prog.Pipelines.emplace(key, handle);
    return handle;
}

void NativeWebGLRenderer::EnqueuePass(WebGLRecordedPass pass)
{
    m_HasUsedWebGL = true;
    m_RecordedPasses.push_back(std::move(pass));
}

void NativeWebGLRenderer::SetPathTracingSettings(const WebGLPathTracingSettings& settings)
{
    const bool wasEnabled = m_PathTracingSettings.Enabled;
    const uint32_t prevDiag = m_PathTracingSettings.DiagnosticMode;
    m_PathTracingSettings = settings;
    if (!m_PathTracingSettings.Enabled)
        m_HasPendingPathTraceFrame = false;
    if (m_PathTracer && (wasEnabled != settings.Enabled || prevDiag != settings.DiagnosticMode || !settings.Accumulate))
        m_PathTracer->ResetAccumulation();
}

bool NativeWebGLRenderer::IsPathTracingSupported() const
{
    return m_PathTracer && m_PathTracer->IsSupported();
}

uint32_t NativeWebGLRenderer::PathTracingAccumulatedSamples() const
{
    return m_PathTracer ? m_PathTracer->AccumulatedSamples() : 0u;
}

NativePathTracerStats NativeWebGLRenderer::GetPathTracingStats() const
{
    if (m_PathTracer)
        return m_PathTracer->GetStats();
    return {};
}

void NativeWebGLRenderer::ResetPathTracingAccumulation()
{
    if (m_PathTracer)
        m_PathTracer->ResetAccumulation();
}

void NativeWebGLRenderer::EnqueuePathTraceFrame(PathTraceFrameDesc frame)
{
    m_PendingPathTraceFrame = std::move(frame);
    m_HasPendingPathTraceFrame = true;
    m_HasUsedWebGL = true;
}

void NativeWebGLRenderer::PresentExternalRgba8(const uint8_t* rgba8, uint32_t width, uint32_t height, bool flipY)
{
    if (!rgba8 || width == 0 || height == 0)
        return;
    const size_t byteCount = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    std::vector<uint8_t> copy(rgba8, rgba8 + byteCount);
    PresentExternalRgba8(std::move(copy), width, height, flipY);
}

void NativeWebGLRenderer::PresentExternalRgba8(std::vector<uint8_t>&& rgba8, uint32_t width, uint32_t height,
                                               bool flipY)
{
    const size_t byteCount = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (width == 0 || height == 0 || rgba8.size() < byteCount)
        return;
    m_HasUsedWebGL = true;
    m_OutputWidth = width;
    m_OutputHeight = height;
    m_ExternalPresentBytes = std::move(rgba8);
    m_ExternalPresentWidth = width;
    m_ExternalPresentHeight = height;
    m_ExternalPresentFlipY = flipY;
    m_HasPendingExternalPresent = true;
    m_HasPendingExternalNativePresent = false;
}

bool NativeWebGLRenderer::PresentExternalNativeTexture(const Rendering::IDevice::ExternalNativeTextureDesc& desc,
                                                       void* nativeExternalQueue, uint64_t generation)
{
    if (!m_Device || !desc.NativeTexture || desc.Width == 0 || desc.Height == 0)
        return false;

    const bool needsReimport = !m_ExternalNativeTex.IsValid() || m_ExternalNativePtr != desc.NativeTexture ||
                               m_ExternalNativeGeneration != generation || m_ExternalNativeWidth != desc.Width ||
                               m_ExternalNativeHeight != desc.Height;
    if (needsReimport)
    {
        if (m_ExternalNativeTex.IsValid())
        {
            m_Device->DestroyTexture(m_ExternalNativeTex);
            m_ExternalNativeTex = {};
        }
        m_ExternalNativeTex = m_Device->ImportExternalNativeTexture(desc);
        if (!m_ExternalNativeTex.IsValid())
        {
            m_ExternalNativePtr = nullptr;
            m_ExternalNativeGeneration = 0;
            m_ExternalNativeWidth = 0;
            m_ExternalNativeHeight = 0;
            return false;
        }
        m_ExternalNativePtr = desc.NativeTexture;
        m_ExternalNativeGeneration = generation;
        m_ExternalNativeWidth = desc.Width;
        m_ExternalNativeHeight = desc.Height;
    }

    m_HasUsedWebGL = true;
    m_OutputWidth = desc.Width;
    m_OutputHeight = desc.Height;
    m_PendingExternalNativeQueue = nativeExternalQueue;
    m_HasPendingExternalNativePresent = true;
    m_HasPendingExternalPresent = false;
    m_ExternalPresentBytes.clear();
    return true;
}

void NativeWebGLRenderer::RecordFrame(Rendering::CommandList& cmd,
                                      std::optional<Rendering::ResourceState> externalEndPrimaryState)
{
    if (!m_Device)
        return;

    EnsurePrimaryTargets();

    m_ActiveRingSlot = (m_ActiveRingSlot + 1u) % kFrameRingCount;
    for (const auto buf : m_RetiredStagingBuffers[m_ActiveRingSlot])
    {
        if (buf.IsValid())
            m_Device->DestroyBuffer(buf);
    }
    m_RetiredStagingBuffers[m_ActiveRingSlot].clear();

    FlushTextureUploads(cmd);

    if (m_PathTracingSettings.Enabled && m_HasPendingPathTraceFrame && m_PathTracer && m_PathTracer->IsSupported() &&
        m_PrimaryColorTex.IsValid())
    {
        for (auto& [gid, geom] : m_Geometries)
        {
            if (geom.PathTraceDirty && !geom.PathTraceData.Positions.empty())
            {
                m_PathTracer->UpsertGeometry(gid, geom.PathTraceData);
                geom.PathTraceDirty = false;
            }
        }
        const bool traced = m_PathTracer->RecordFrame(cmd, m_PathTracingSettings, m_PendingPathTraceFrame,
                                                      m_PrimaryColorTex, m_PrimaryColorState, m_OutputWidth,
                                                      m_OutputHeight);
        m_HasPendingPathTraceFrame = false;
        if (traced)
        {
            m_RecordedPasses.clear();
            TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState,
                              externalEndPrimaryState.value_or(Rendering::ResourceState::ShaderResource));
            return;
        }
    }

    if (m_RecordedPasses.empty() && m_HasPendingExternalNativePresent && m_ExternalNativeTex.IsValid() &&
        m_PrimaryColorTex.IsValid())
    {
        if (m_ExternalNativeWidth == m_OutputWidth && m_ExternalNativeHeight == m_OutputHeight)
        {
            if (m_PendingExternalNativeQueue != nullptr)
                (void)m_Device->SynchronizeExternalNativeQueue(m_PendingExternalNativeQueue,
                                                               Rendering::IDevice::QueueType::Graphics);
            TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState, Rendering::ResourceState::CopyDest);
            cmd.CopyTexture(m_ExternalNativeTex, m_PrimaryColorTex);
        }
        m_HasPendingExternalNativePresent = false;
        m_PendingExternalNativeQueue = nullptr;
        TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState,
                          externalEndPrimaryState.value_or(Rendering::ResourceState::ShaderResource));
        return;
    }

    if (m_RecordedPasses.empty() && m_HasPendingExternalPresent && m_PrimaryColorTex.IsValid())
    {
        const uint32_t w = m_ExternalPresentWidth;
        const uint32_t h = m_ExternalPresentHeight;
        const size_t needBytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
        if (w == m_OutputWidth && h == m_OutputHeight && m_ExternalPresentBytes.size() >= needBytes)
        {
            const uint32_t rowAlign = std::max(1u, m_Device->GetCapabilities().textureCopyRowPitchAlignment);
            const uint32_t srcPitch = w * 4u;
            const uint32_t dstPitch = AlignUp(srcPitch, rowAlign);
            const size_t stagingBytes = static_cast<size_t>(dstPitch) * h;

            Rendering::BufferHandle& stage = m_ExternalPresentRing[m_ActiveRingSlot];
            size_t& stageCap = m_ExternalPresentRingCapacity[m_ActiveRingSlot];
            if (!stage.IsValid() || stageCap < stagingBytes)
            {
                if (stage.IsValid())
                    m_Device->DestroyBuffer(stage);
                Rendering::BufferDesc sb{};
                sb.size = stagingBytes;
                sb.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
                sb.memoryUsage = Rendering::BufferMemoryUsage::Upload;
                sb.debugName = "ThreeJs.ExternalPresentStage";
                stage = m_Device->CreateBuffer(sb);
                stageCap = stage.IsValid() ? stagingBytes : 0u;
            }
            if (stage.IsValid())
            {
                if (void* mapped = m_Device->MapBuffer(stage))
                {
                    auto* dstBase = static_cast<uint8_t*>(mapped);
                    const uint8_t* srcBase = m_ExternalPresentBytes.data();
                    if (!m_ExternalPresentFlipY && dstPitch == srcPitch)
                    {
                        std::memcpy(dstBase, srcBase, needBytes);
                    }
                    else
                    {
                        for (uint32_t row = 0; row < h; ++row)
                        {
                            const uint32_t srcRow = m_ExternalPresentFlipY ? (h - 1u - row) : row;
                            std::memcpy(dstBase + static_cast<size_t>(row) * dstPitch,
                                        srcBase + static_cast<size_t>(srcRow) * srcPitch, srcPitch);
                        }
                    }
                    m_Device->UnmapBuffer(stage);
                }
                cmd.CopyBufferToTextureSubresource(stage, m_PrimaryColorTex, 0, 0, w, h, 0, dstPitch, 1, stagingBytes,
                                                   0, 0, m_PrimaryColorState);
                m_PrimaryColorState = Rendering::ResourceState::CopyDest;
            }
        }
        m_HasPendingExternalPresent = false;
        TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState,
                          externalEndPrimaryState.value_or(Rendering::ResourceState::ShaderResource));
        return;
    }

    struct PassPlan
    {
        bool ValidTarget = true;
        bool LocalUsesDepth = false;
        bool HasExplicitDepthTex = false;
        bool HasAnyDepth = false;
        bool LocalReadsFragCoordZ = false;
        bool UsesDepth = false;
        bool ReversedZ = false;
        bool PreserveDepthStore = false;
        bool HasLaterColorConsumer = false;
    };
    std::vector<PassPlan> passPlans(m_RecordedPasses.size());

    for (size_t pIdx = 0; pIdx < m_RecordedPasses.size(); ++pIdx)
    {
        const WebGLRecordedPass& pass = m_RecordedPasses[pIdx];
        PassPlan& plan = passPlans[pIdx];
        GpuRenderTarget* rtPtr = nullptr;
        if (pass.RenderTargetId != 0)
        {
            const auto rtIt = m_RenderTargets.find(pass.RenderTargetId);
            if (rtIt == m_RenderTargets.end())
            {
                plan.ValidTarget = false;
                continue;
            }
            rtPtr = &rtIt->second;
        }
        plan.HasExplicitDepthTex = (rtPtr && rtPtr->DepthTexId != 0);
        plan.HasAnyDepth =
            (pass.RenderTargetId == 0) || plan.HasExplicitDepthTex || (rtPtr && rtPtr->InternalDepthHandle.IsValid());
        if (plan.HasExplicitDepthTex || (pass.Draws.empty() && pass.ClearDepth))
            plan.LocalUsesDepth = true;
        for (const WebGLRecordedDraw& draw : pass.Draws)
        {
            if (draw.DepthTest || draw.DepthWrite)
                plan.LocalUsesDepth = true;
            if (const auto progIt = m_Programs.find(draw.ProgramId); progIt != m_Programs.end())
            {
                if (progIt->second.Transpiled.ReadsFragCoordZ)
                    plan.LocalReadsFragCoordZ = true;
            }
        }
    }

    for (size_t pIdx = 0; pIdx < m_RecordedPasses.size(); ++pIdx)
    {
        PassPlan& plan = passPlans[pIdx];
        if (!plan.ValidTarget)
            continue;
        const uint32_t rtId = m_RecordedPasses[pIdx].RenderTargetId;
        bool epochUsesDepth = plan.LocalUsesDepth;
        bool epochExplicitDepth = plan.HasExplicitDepthTex;
        bool epochReadsFragCoordZ = plan.LocalReadsFragCoordZ;
        bool hasLaterDepthConsumer = false;

        if (!m_RecordedPasses[pIdx].ClearDepth)
        {
            for (size_t back = pIdx; back > 0; --back)
            {
                const size_t k = back - 1u;
                if (m_RecordedPasses[k].RenderTargetId != rtId || !passPlans[k].ValidTarget)
                    continue;
                epochUsesDepth |= passPlans[k].LocalUsesDepth;
                epochExplicitDepth |= passPlans[k].HasExplicitDepthTex;
                epochReadsFragCoordZ |= passPlans[k].LocalReadsFragCoordZ;
                if (m_RecordedPasses[k].ClearDepth)
                    break;
            }
        }
        for (size_t fwd = pIdx + 1u; fwd < m_RecordedPasses.size(); ++fwd)
        {
            if (m_RecordedPasses[fwd].RenderTargetId != rtId || !passPlans[fwd].ValidTarget)
                continue;
            if (!m_RecordedPasses[fwd].ClearColor)
                plan.HasLaterColorConsumer = true;
            else
                break;
        }
        for (size_t fwd = pIdx + 1u; fwd < m_RecordedPasses.size(); ++fwd)
        {
            if (m_RecordedPasses[fwd].RenderTargetId != rtId || !passPlans[fwd].ValidTarget)
                continue;
            if (m_RecordedPasses[fwd].ClearDepth)
                break;
            hasLaterDepthConsumer = true;
            epochUsesDepth |= passPlans[fwd].LocalUsesDepth;
            epochExplicitDepth |= passPlans[fwd].HasExplicitDepthTex;
            epochReadsFragCoordZ |= passPlans[fwd].LocalReadsFragCoordZ;
        }

        plan.UsesDepth = plan.HasAnyDepth && epochUsesDepth;
        plan.ReversedZ = plan.UsesDepth && !epochExplicitDepth && !epochReadsFragCoordZ;
        plan.PreserveDepthStore = plan.HasExplicitDepthTex || (plan.UsesDepth && hasLaterDepthConsumer);
    }

    size_t motionPassIdx = SIZE_MAX;
    uint32_t motionPassW = m_OutputWidth;
    uint32_t motionPassH = m_OutputHeight;
    uint32_t motionPassSamples = 1;
    bool hasCaptured3D = false;
    float curVP[16]{};
    float invCurVP[16]{};
    for (size_t pIdx = 0; pIdx < m_RecordedPasses.size(); ++pIdx)
    {
        if (!passPlans[pIdx].ValidTarget || !passPlans[pIdx].UsesDepth)
            continue;
        const WebGLRecordedPass& pass = m_RecordedPasses[pIdx];
        for (const WebGLRecordedDraw& draw : pass.Draws)
        {
            if (std::fabs(draw.Builtins.ProjectionMatrix[11]) > 0.5f)
            {
                MulMat4(draw.Builtins.ProjectionMatrix, draw.Builtins.ViewMatrix, curVP);
                hasCaptured3D = true;
                motionPassIdx = pIdx;
                if (pass.RenderTargetId == 0)
                {
                    motionPassW = m_OutputWidth;
                    motionPassH = m_OutputHeight;
                    motionPassSamples = 1;
                }
                else if (const auto rtIt = m_RenderTargets.find(pass.RenderTargetId); rtIt != m_RenderTargets.end())
                {
                    motionPassW = rtIt->second.Width;
                    motionPassH = rtIt->second.Height;
                    motionPassSamples = rtIt->second.Samples;
                }
                break;
            }
        }
    }

    const bool wantMotionBlur = hasCaptured3D && m_MotionBlurSettings.Enabled &&
                                  (m_MotionBlurSettings.Intensity > 1e-4f) && m_HasPrevMainVP &&
                                  InvertMat4(curVP, invCurVP) && m_PrimaryColorTex.IsValid();
    bool doMotionBlur = false;
    if (wantMotionBlur)
    {
        passPlans[motionPassIdx].PreserveDepthStore = true;
        const bool needResolve = (motionPassSamples > 1u);
        EnsureMotionBlurTextures(motionPassW, motionPassH, needResolve);
        doMotionBlur = EnsureMotionBlurPipeline() && m_MotionBlurTempColorTex.IsValid() &&
                       (!needResolve || m_MotionDepthTex.IsValid());
    }

    // Pack uniforms and instance streams in one mapped frame buffer. The base instance
    // selects a draw's matrices without changing shared geometry or earlier passes.
    struct DrawUniformSlice
    {
        size_t BuiltinsOffset = 0;
        size_t UserOffset = 0;
        uint32_t FirstInstance = 0;
        bool Valid = false;
    };
    std::vector<std::vector<DrawUniformSlice>> passDrawSlices(m_RecordedPasses.size());
    size_t totalUniformBytes = 0;
    size_t motionBlurUboOffset = 0;
    constexpr size_t kUniformAlign = 256u;
    constexpr size_t kMatrixStride = WebGLRecordedDraw::kInstanceMatrixBytes;

    for (size_t pIdx = 0; pIdx < m_RecordedPasses.size(); ++pIdx)
    {
        if (!passPlans[pIdx].ValidTarget)
            continue;
        const WebGLRecordedPass& pass = m_RecordedPasses[pIdx];
        auto& slices = passDrawSlices[pIdx];
        slices.resize(pass.Draws.size());
        for (size_t dIdx = 0; dIdx < pass.Draws.size(); ++dIdx)
        {
            const WebGLRecordedDraw& draw = pass.Draws[dIdx];
            const auto progIt = m_Programs.find(draw.ProgramId);
            const auto geomIt = m_Geometries.find(draw.GeometryId);
            if (progIt == m_Programs.end() || geomIt == m_Geometries.end())
                continue;
            const GpuProgram& prog = progIt->second;

            if (!draw.InstanceMatrixBytes.empty())
            {
                totalUniformBytes = (totalUniformBytes + kMatrixStride - 1u) & ~(kMatrixStride - 1u);
                slices[dIdx].FirstInstance = static_cast<uint32_t>(totalUniformBytes / kMatrixStride);
                totalUniformBytes += draw.InstanceMatrixBytes.size();
            }
            totalUniformBytes = (totalUniformBytes + kUniformAlign - 1u) & ~(kUniformAlign - 1u);
            slices[dIdx].BuiltinsOffset = totalUniformBytes;
            totalUniformBytes += sizeof(WebGLBuiltinsUbo);

            if (prog.UserUboSize > 0)
            {
                totalUniformBytes = (totalUniformBytes + kUniformAlign - 1u) & ~(kUniformAlign - 1u);
                slices[dIdx].UserOffset = totalUniformBytes;
                totalUniformBytes += prog.UserUboSize;
            }
            slices[dIdx].Valid = true;
        }
    }

    if (doMotionBlur)
    {
        totalUniformBytes = (totalUniformBytes + kUniformAlign - 1u) & ~(kUniformAlign - 1u);
        motionBlurUboOffset = totalUniformBytes;
        totalUniformBytes += sizeof(MotionBlurUbo);
    }

    Rendering::BufferHandle uniformRingBuf{};
    if (totalUniformBytes > 0u)
    {
        Rendering::BufferHandle& ringBuf = m_UniformRing[m_ActiveRingSlot];
        size_t& ringCap = m_UniformRingCapacity[m_ActiveRingSlot];
        if (!ringBuf.IsValid() || ringCap < totalUniformBytes)
        {
            if (ringBuf.IsValid())
                m_RetiredStagingBuffers[m_ActiveRingSlot].push_back(ringBuf);
            const size_t newCap = std::max<size_t>({totalUniformBytes * 2u, ringCap * 2u, 262144u});
            Rendering::BufferDesc bd{};
            bd.size = newCap;
            bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Uniform) |
                       static_cast<uint32_t>(Rendering::BufferUsage::Vertex);
            bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
            bd.debugName = "ThreeJs.UniformRing";
            ringBuf = m_Device->CreateBuffer(bd);
            ringCap = ringBuf.IsValid() ? newCap : 0u;
        }
        if (ringBuf.IsValid())
        {
            if (void* mapped = m_Device->MapBuffer(ringBuf))
            {
                uniformRingBuf = ringBuf;
                auto* dstBase = static_cast<uint8_t*>(mapped);
                for (size_t pIdx = 0; pIdx < m_RecordedPasses.size(); ++pIdx)
                {
                    if (!passPlans[pIdx].ValidTarget)
                        continue;
                    const PassPlan& plan = passPlans[pIdx];
                    const WebGLRecordedPass& pass = m_RecordedPasses[pIdx];
                    for (size_t dIdx = 0; dIdx < pass.Draws.size(); ++dIdx)
                    {
                        const DrawUniformSlice& sl = passDrawSlices[pIdx][dIdx];
                        if (!sl.Valid)
                            continue;
                        const WebGLRecordedDraw& draw = pass.Draws[dIdx];
                        const GpuProgram& prog = m_Programs.at(draw.ProgramId);
                        if (!draw.InstanceMatrixBytes.empty())
                            std::memcpy(dstBase + sl.FirstInstance * kMatrixStride, draw.InstanceMatrixBytes.data(),
                                        draw.InstanceMatrixBytes.size());
                        WebGLBuiltinsUbo builtins = draw.Builtins;
                        if (plan.ReversedZ)
                        {
                            if (prog.Transpiled.UsesProjectionMatrix)
                            {
                                // Remap Z row in double precision before float32 to avoid near-plane
                                // cancellation in `0.5 * z + 0.5 * w` at distant/thin-layer geometry.
                                for (uint32_t col = 0; col < 4u; ++col)
                                {
                                    const double zRow = static_cast<double>(builtins.ProjectionMatrix[col * 4u + 2u]);
                                    const double wRow = static_cast<double>(builtins.ProjectionMatrix[col * 4u + 3u]);
                                    builtins.ProjectionMatrix[col * 4u + 2u] =
                                        static_cast<float>(0.5 * wRow - 0.5 * zRow);
                                }
                                builtins.DepthRemap[0] = 1.0f;
                                builtins.DepthRemap[1] = 0.0f;
                            }
                            else
                            {
                                builtins.DepthRemap[0] = -0.5f;
                                builtins.DepthRemap[1] = 0.5f;
                            }
                        }
                        else
                        {
                            builtins.DepthRemap[0] = 0.5f;
                            builtins.DepthRemap[1] = 0.5f;
                        }
                        std::memcpy(dstBase + sl.BuiltinsOffset, &builtins, sizeof(WebGLBuiltinsUbo));
                        if (prog.UserUboSize > 0)
                        {
                            uint8_t* userDst = dstBase + sl.UserOffset;
                            const size_t copyBytes = std::min<size_t>(draw.UserUniformBytes.size(), prog.UserUboSize);
                            if (copyBytes > 0)
                                std::memcpy(userDst, draw.UserUniformBytes.data(), copyBytes);
                            if (copyBytes < prog.UserUboSize)
                                std::memset(userDst + copyBytes, 0, prog.UserUboSize - copyBytes);
                        }
                    }
                }
                if (doMotionBlur)
                {
                    MotionBlurUbo mbUbo{};
                    std::memcpy(mbUbo.InvCurVP, invCurVP, sizeof(invCurVP));
                    std::memcpy(mbUbo.PrevVP, m_PrevMainVP, sizeof(m_PrevMainVP));
                    mbUbo.Params0[0] = std::max(0.0f, m_MotionBlurSettings.Intensity);
                    mbUbo.Params0[1] = std::max(1.0f, m_MotionBlurSettings.MaxVelocityPixels);
                    mbUbo.Params0[2] = static_cast<float>(std::clamp(m_MotionBlurSettings.SampleCount, 4, 24));
                    mbUbo.Params0[3] = std::max(0.0f, m_MotionBlurSettings.VelocityThreshold);
                    mbUbo.Params1[0] = std::max(0.0f, m_MotionBlurSettings.DepthWeight);
                    mbUbo.Params1[1] = passPlans[motionPassIdx].ReversedZ ? 1.0f : 0.0f;
                    mbUbo.Params1[2] = static_cast<float>(std::max(1u, m_OutputWidth));
                    mbUbo.Params1[3] = static_cast<float>(std::max(1u, m_OutputHeight));
                    std::memcpy(dstBase + motionBlurUboOffset, &mbUbo, sizeof(MotionBlurUbo));
                }
                m_Device->UnmapBuffer(uniformRingBuf);
            }
        }
    }

    Rendering::TextureHandle sampledMotionDepthTex{};

    for (size_t passIndex = 0; passIndex < m_RecordedPasses.size(); ++passIndex)
    {
        const PassPlan& plan = passPlans[passIndex];
        if (!plan.ValidTarget)
            continue;
        const WebGLRecordedPass& pass = m_RecordedPasses[passIndex];
        Rendering::TextureHandle colorTexs[kMaxColorTargets]{};
        Rendering::TextureHandle resolveTexs[kMaxColorTargets]{};
        uint8_t colorCount = 0;
        Rendering::TextureHandle depthTex{};
        Rendering::TextureFormat colorFmt = Rendering::TextureFormat::Unknown;
        Rendering::TextureFormat depthFmt = Rendering::TextureFormat::Unknown;
        uint32_t w = m_OutputWidth;
        uint32_t h = m_OutputHeight;
        uint8_t samples = 1;
        GpuRenderTarget* rtPtr = nullptr;
        const bool passUsesDepth = plan.UsesDepth;

        if (pass.RenderTargetId == 0)
        {
            colorTexs[0] = m_PrimaryColorTex;
            colorCount = m_PrimaryColorTex.IsValid() ? 1u : 0u;
            colorFmt = Rendering::TextureFormat::RGBA8_UNORM;
            TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState, Rendering::ResourceState::RenderTarget);
            if (passUsesDepth)
            {
                depthTex = m_PrimaryDepthTex;
                depthFmt = Rendering::TextureFormat::D32_FLOAT;
                TransitionTexture(cmd, m_PrimaryDepthTex, m_PrimaryDepthState, Rendering::ResourceState::DepthWrite);
            }
        }
        else
        {
            const auto rtIt = m_RenderTargets.find(pass.RenderTargetId);
            if (rtIt == m_RenderTargets.end())
                continue;
            rtPtr = &rtIt->second;
            w = rtPtr->Width;
            h = rtPtr->Height;
            samples = static_cast<uint8_t>(rtPtr->Samples);

            const uint32_t rtColors = std::min(rtPtr->ColorTargetCount, kMaxColorTargets);
            for (uint32_t i = 0; i < rtColors; ++i)
            {
                const uint32_t texId = rtPtr->ColorTexIds[i];
                if (texId == 0)
                    continue;
                GpuTexture& resTex = m_Textures[texId];
                if (!resTex.Handle.IsValid())
                    continue;
                colorFmt = rtPtr->ColorFormat;
                if (rtPtr->Samples > 1u && rtPtr->MsaaColorHandles[i].IsValid())
                {
                    colorTexs[colorCount] = rtPtr->MsaaColorHandles[i];
                    resolveTexs[colorCount] = resTex.Handle;
                    TransitionTexture(cmd, colorTexs[colorCount], rtPtr->MsaaColorStates[i],
                                      Rendering::ResourceState::RenderTarget);
                    TransitionTexture(cmd, resolveTexs[colorCount], resTex.CurrentState,
                                      Rendering::ResourceState::RenderTarget, 0u, resTex.MipLevels);
                }
                else
                {
                    colorTexs[colorCount] = resTex.Handle;
                    TransitionTexture(cmd, colorTexs[colorCount], resTex.CurrentState,
                                      Rendering::ResourceState::RenderTarget, 0u, resTex.MipLevels);
                }
                ++colorCount;
            }

            if (passUsesDepth && rtPtr->DepthTexId != 0)
            {
                GpuTexture& dTex = m_Textures[rtPtr->DepthTexId];
                depthTex = dTex.Handle;
                depthFmt = Rendering::TextureFormat::D32_FLOAT;
                TransitionTexture(cmd, depthTex, dTex.CurrentState, Rendering::ResourceState::DepthWrite);
            }
            else if (passUsesDepth && rtPtr->InternalDepthHandle.IsValid())
            {
                depthTex = rtPtr->InternalDepthHandle;
                depthFmt = Rendering::TextureFormat::D32_FLOAT;
                TransitionTexture(cmd, depthTex, rtPtr->InternalDepthState, Rendering::ResourceState::DepthWrite);
            }
        }

        const uint32_t vpW = pass.ViewportWidth > 0 ? pass.ViewportWidth : w;
        const uint32_t vpH = pass.ViewportHeight > 0 ? pass.ViewportHeight : h;

        Rendering::RenderPassDesc rp{};
        rp.mayDrawIndirectCount = false;
        rp.colorTargetCount = colorCount;
        for (uint8_t i = 0; i < colorCount; ++i)
        {
            rp.colorTargets[i] = colorTexs[i];
            rp.resolveColorTargets[i] = resolveTexs[i];
            rp.colorLoadOp[i] = pass.ClearColor ? Rendering::RenderPassDesc::LoadOp::Clear
                                                : Rendering::RenderPassDesc::LoadOp::Load;
            const bool preserveColorStore = !resolveTexs[i].IsValid() || plan.HasLaterColorConsumer;
            rp.colorStoreOp[i] = preserveColorStore ? Rendering::RenderPassDesc::StoreOp::Store
                                                    : Rendering::RenderPassDesc::StoreOp::DontCare;
            rp.clearColor[i] = pass.ClearColor;
            rp.clearColorValue[i] =
                ColorLinear(pass.ClearRgba[0], pass.ClearRgba[1], pass.ClearRgba[2], pass.ClearRgba[3]);
        }
        if (depthTex.IsValid())
        {
            rp.depthTarget = depthTex;
            rp.depthLoadOp = pass.ClearDepth ? Rendering::RenderPassDesc::LoadOp::Clear
                                             : Rendering::RenderPassDesc::LoadOp::Load;
            rp.depthStoreOp = plan.PreserveDepthStore ? Rendering::RenderPassDesc::StoreOp::Store
                                                      : Rendering::RenderPassDesc::StoreOp::DontCare;
            rp.clearDepth = pass.ClearDepth;
            rp.clearDepthValue = plan.ReversedZ ? 0.0f : 1.0f;
            if (doMotionBlur && passIndex == motionPassIdx && samples > 1u && m_MotionDepthTex.IsValid())
            {
                TransitionTexture(cmd, m_MotionDepthTex, m_MotionDepthState, Rendering::ResourceState::DepthWrite);
                rp.resolveDepthTarget = m_MotionDepthTex;
                rp.useDepthResolveMode = true;
                rp.depthResolveMode = Rendering::RenderPassDesc::ResolveMode::SampleZero;
                sampledMotionDepthTex = m_MotionDepthTex;
            }
            else if (doMotionBlur && passIndex == motionPassIdx && samples == 1u)
            {
                sampledMotionDepthTex = depthTex;
            }
        }

        cmd.BeginRenderPass(rp);
        cmd.SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
        if (pass.HasScissor)
            cmd.SetScissor(static_cast<uint32_t>(std::max(0, pass.Scissor[0])),
                           static_cast<uint32_t>(std::max(0, pass.Scissor[1])),
                           static_cast<uint32_t>(std::max(1, pass.Scissor[2])),
                           static_cast<uint32_t>(std::max(1, pass.Scissor[3])));
        else
            cmd.SetScissor(0u, 0u, vpW, vpH);

        for (size_t drawIndex = 0; drawIndex < pass.Draws.size(); ++drawIndex)
        {
            const WebGLRecordedDraw& draw = pass.Draws[drawIndex];
            const DrawUniformSlice& uniformSlice = passDrawSlices[passIndex][drawIndex];
            if (!draw.InstanceMatrixBytes.empty() && (!uniformRingBuf.IsValid() || !uniformSlice.Valid))
                continue;
            const auto progIt = m_Programs.find(draw.ProgramId);
            const auto geomIt = m_Geometries.find(draw.GeometryId);
            if (progIt == m_Programs.end() || geomIt == m_Geometries.end())
                continue;
            GpuProgram& prog = progIt->second;
            const GpuGeometry& geom = geomIt->second;

            const Rendering::PipelineHandle pipe =
                ResolvePipeline(prog, geom, draw, colorFmt, colorCount, depthFmt, samples, plan.ReversedZ);
            if (!pipe.IsValid())
                continue;

            cmd.SetPipeline(pipe);

            // Bind vertex buffers matching pipeline locations
            bool boundInstMat = false;
            uint32_t instMatLoc = 0;
            uint32_t boundSharedIds[16]{};
            bool boundSharedInst[16]{};
            uint32_t boundSharedCount = 0;
            const auto instMatIt = geom.Attributes.find("instanceMatrix");
            for (const auto& a : prog.Transpiled.Attributes)
            {
                if (a.Name.rfind("_ge_instanceMatrix", 0) == 0)
                {
                    if (!boundInstMat)
                    {
                        boundInstMat = true;
                        instMatLoc = a.Location;
                        const auto geometryBuffer = instMatIt != geom.Attributes.end() ? instMatIt->second.Buf
                                                                                     : m_DummyAttrBuffer;
                        cmd.SetVertexBuffer(draw.InstanceMatrixBytes.empty() ? geometryBuffer : uniformRingBuf, instMatLoc);
                    }
                    continue;
                }
                const auto attrIt = geom.Attributes.find(a.Name);
                if (attrIt != geom.Attributes.end() && attrIt->second.SharedBufId != 0)
                {
                    const uint32_t sbId = attrIt->second.SharedBufId;
                    const bool inst = attrIt->second.Instanced;
                    bool alreadyBound = false;
                    for (uint32_t s = 0; s < boundSharedCount; ++s)
                    {
                        if (boundSharedIds[s] == sbId && boundSharedInst[s] == inst)
                        {
                            alreadyBound = true;
                            break;
                        }
                    }
                    if (!alreadyBound)
                    {
                        if (boundSharedCount < 16u)
                        {
                            boundSharedIds[boundSharedCount] = sbId;
                            boundSharedInst[boundSharedCount] = inst;
                            ++boundSharedCount;
                        }
                        const auto sbIt = m_SharedVertexBuffers.find(sbId);
                        const Rendering::BufferHandle b =
                            (sbIt != m_SharedVertexBuffers.end() && sbIt->second.Buf.IsValid())
                                ? sbIt->second.Buf
                                : m_DummyAttrBuffer;
                        cmd.SetVertexBuffer(b, a.Location);
                    }
                    continue;
                }
                const Rendering::BufferHandle b =
                    (attrIt != geom.Attributes.end() && attrIt->second.Buf.IsValid()) ? attrIt->second.Buf
                                                                                      : m_DummyAttrBuffer;
                cmd.SetVertexBuffer(b, a.Location);
            }

            if (draw.Indexed && geom.IndexBuf.IsValid())
                cmd.SetIndexBuffer(geom.IndexBuf, geom.IndexKind);

            // Populate descriptor set 0 directly using pre-resolved bindings
            Rendering::DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            const Rendering::DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (ds.IsValid())
            {
                Rendering::DescriptorWriter wd(m_Device, ds);
                if (prog.BuiltinsBinding >= 0 && uniformRingBuf.IsValid() && uniformSlice.Valid)
                {
                    wd.AddUniformBuffer(static_cast<uint32_t>(prog.BuiltinsBinding), uniformRingBuf,
                                        uniformSlice.BuiltinsOffset, sizeof(WebGLBuiltinsUbo));
                }
                if (prog.UserUboBinding >= 0 && prog.UserUboSize > 0 && uniformRingBuf.IsValid() && uniformSlice.Valid)
                {
                    wd.AddUniformBuffer(static_cast<uint32_t>(prog.UserUboBinding), uniformRingBuf,
                                        uniformSlice.UserOffset, prog.UserUboSize);
                }

                for (size_t sIdx = 0; sIdx < prog.OrderedSamplers.size(); ++sIdx)
                {
                    const ProgramSamplerBinding& sb = prog.OrderedSamplers[sIdx];
                    if (sb.DescriptorBinding < 0)
                        continue;
                    const uint32_t boundTexId =
                        (sIdx < draw.BoundSamplerTexIds.size()) ? draw.BoundSamplerTexIds[sIdx] : 0u;
                    Rendering::TextureHandle th = m_DefaultWhiteTex;
                    Rendering::SamplerHandle sh = m_DefaultSampler;
                    if (boundTexId != 0u)
                    {
                        if (const auto texIt = m_Textures.find(boundTexId);
                            texIt != m_Textures.end() && texIt->second.Handle.IsValid())
                        {
                            th = texIt->second.Handle;
                            sh = ResolveSampler(texIt->second);
                        }
                    }
                    wd.AddCombinedImageSampler(static_cast<uint32_t>(sb.DescriptorBinding), th, sh);
                }
                wd.Flush();
                cmd.BindDescriptorSet(0u, ds, pipe);
            }

            const uint32_t instCount = std::max(1u, draw.InstanceCount);
            if (draw.Indexed && geom.IndexBuf.IsValid())
                cmd.DrawIndexed(draw.DrawCount, instCount, 0u, 0, uniformSlice.FirstInstance);
            else
                cmd.Draw(draw.DrawCount, instCount, draw.FirstVertex, uniformSlice.FirstInstance);
        }

        cmd.EndRenderPass();

        if (pass.RenderTargetId == 0)
        {
            TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState,
                              externalEndPrimaryState.value_or(Rendering::ResourceState::ShaderResource));
            if (doMotionBlur && passIndex == motionPassIdx && m_PrimaryDepthTex.IsValid())
                TransitionTexture(cmd, m_PrimaryDepthTex, m_PrimaryDepthState, Rendering::ResourceState::DepthSampled);
        }
        else if (rtPtr)
        {
            const uint32_t rtColors = std::min(rtPtr->ColorTargetCount, kMaxColorTargets);
            for (uint32_t i = 0; i < rtColors; ++i)
            {
                const uint32_t texId = rtPtr->ColorTexIds[i];
                if (texId == 0)
                    continue;
                GpuTexture& resTex = m_Textures[texId];
                if (resTex.MipLevels > 1u && resTex.Handle.IsValid())
                {
                    for (uint32_t m = 1; m < resTex.MipLevels; ++m)
                        cmd.BlitImageMip(resTex.Handle, m - 1u, m, 0u);
                }
                TransitionTexture(cmd, resTex.Handle, resTex.CurrentState, Rendering::ResourceState::ShaderResource, 0u,
                                  resTex.MipLevels);
            }
            if (rtPtr->DepthTexId != 0)
            {
                GpuTexture& dTex = m_Textures[rtPtr->DepthTexId];
                TransitionTexture(cmd, dTex.Handle, dTex.CurrentState, Rendering::ResourceState::DepthSampled);
            }
            if (doMotionBlur && passIndex == motionPassIdx)
            {
                if (samples > 1u && m_MotionDepthTex.IsValid())
                    TransitionTexture(cmd, m_MotionDepthTex, m_MotionDepthState, Rendering::ResourceState::DepthSampled);
                else if (rtPtr->DepthTexId == 0 && rtPtr->InternalDepthHandle.IsValid())
                    TransitionTexture(cmd, rtPtr->InternalDepthHandle, rtPtr->InternalDepthState,
                                      Rendering::ResourceState::DepthSampled);
            }
        }
    }

    if (doMotionBlur && sampledMotionDepthTex.IsValid() && uniformRingBuf.IsValid())
    {
        TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState, Rendering::ResourceState::CopySource);
        TransitionTexture(cmd, m_MotionBlurTempColorTex, m_MotionBlurTempColorState, Rendering::ResourceState::CopyDest);
        cmd.CopyTexture(m_PrimaryColorTex, m_MotionBlurTempColorTex);
        TransitionTexture(cmd, m_MotionBlurTempColorTex, m_MotionBlurTempColorState,
                          Rendering::ResourceState::ShaderResource);
        TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState, Rendering::ResourceState::RenderTarget);

        Rendering::RenderPassDesc mbPass{};
        mbPass.mayDrawIndirectCount = false;
        mbPass.colorTargetCount = 1;
        mbPass.colorTargets[0] = m_PrimaryColorTex;
        mbPass.colorLoadOp[0] = Rendering::RenderPassDesc::LoadOp::DontCare;
        mbPass.colorStoreOp[0] = Rendering::RenderPassDesc::StoreOp::Store;
        mbPass.clearColor[0] = false;
        cmd.BeginRenderPass(mbPass);
        cmd.SetViewport(0.0f, 0.0f, static_cast<float>(m_OutputWidth), static_cast<float>(m_OutputHeight));
        cmd.SetScissor(0u, 0u, m_OutputWidth, m_OutputHeight);
        cmd.SetPipeline(m_MotionBlurPipeline);

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = m_MotionBlurSet0Layout;
        dsDesc.transient = true;
        const Rendering::DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
        if (ds.IsValid())
        {
            Rendering::DescriptorWriter wd(m_Device, ds);
            if (m_MotionBlurUboBinding >= 0)
            {
                wd.AddUniformBuffer(static_cast<uint32_t>(m_MotionBlurUboBinding), uniformRingBuf, motionBlurUboOffset,
                                    sizeof(MotionBlurUbo));
            }
            if (m_MotionBlurColorBinding >= 0)
            {
                wd.AddCombinedImageSampler(static_cast<uint32_t>(m_MotionBlurColorBinding), m_MotionBlurTempColorTex,
                                           m_MotionBlurLinearSampler.IsValid() ? m_MotionBlurLinearSampler
                                                                               : m_DefaultSampler);
            }
            if (m_MotionBlurDepthBinding >= 0)
            {
                wd.AddCombinedImageSampler(static_cast<uint32_t>(m_MotionBlurDepthBinding), sampledMotionDepthTex,
                                           m_MotionBlurPointSampler.IsValid() ? m_MotionBlurPointSampler
                                                                              : m_DefaultSampler);
            }
            wd.Flush();
            cmd.BindDescriptorSet(0u, ds, m_MotionBlurPipeline);
        }
        cmd.Draw(3u, 1u);
        cmd.EndRenderPass();
        TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState,
                          externalEndPrimaryState.value_or(Rendering::ResourceState::ShaderResource));
    }

    if (hasCaptured3D)
    {
        std::memcpy(m_PrevMainVP, curVP, sizeof(curVP));
        m_HasPrevMainVP = true;
    }

    if (externalEndPrimaryState.has_value() && m_PrimaryColorTex.IsValid())
        TransitionTexture(cmd, m_PrimaryColorTex, m_PrimaryColorState, *externalEndPrimaryState);

    m_RecordedPasses.clear();
}

bool NativeWebGLRenderer::ExecuteStandalone(std::string& outError)
{
    if (!m_Device)
    {
        outError = "NativeWebGLRenderer has no device.";
        return false;
    }
    if (!m_Device->BeginFrame())
    {
        outError = "IDevice::BeginFrame failed.";
        return false;
    }
    auto cl = m_Device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    if (!cl)
    {
        outError = "Failed to create graphics CommandList.";
        m_Device->Present();
        return false;
    }
    cl->Begin();
    RecordFrame(*cl);
    cl->End();
    const bool submitted = m_Device->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cl.get()}, {}, {});
    m_Device->WaitForSubmittedQueueWork(Rendering::IDevice::QueueType::Graphics);
    m_Device->Present();
    if (!submitted)
    {
        outError = "IDevice::QueueSubmit failed.";
        return false;
    }
    return true;
}

bool NativeWebGLRenderer::ReadbackOutputRgba8(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight,
                                                std::string& outError)
{
    if (!m_Device || !m_PrimaryColorTex.IsValid())
    {
        outError = "No primary output texture to read back.";
        return false;
    }
    outWidth = m_OutputWidth;
    outHeight = m_OutputHeight;
    const uint32_t rowAlign = std::max(1u, m_Device->GetCapabilities().textureCopyRowPitchAlignment);
    const uint32_t srcPitch = outWidth * 4u;
    const uint32_t rowPitch = AlignUp(srcPitch, rowAlign);
    const size_t totalBytes = static_cast<size_t>(rowPitch) * outHeight;

    Rendering::BufferHandle rb = m_Device->CreateReadbackBuffer(totalBytes, "ThreeJs.ReadbackOutput");
    if (!rb.IsValid())
    {
        outError = "CreateReadbackBuffer failed.";
        return false;
    }

    if (!m_Device->BeginFrame())
    {
        m_Device->DestroyBuffer(rb);
        outError = "BeginFrame failed for readback.";
        return false;
    }
    if (auto cl = m_Device->CreateCommandList(Rendering::IDevice::QueueType::Graphics))
    {
        cl->Begin();
        TransitionTexture(*cl, m_PrimaryColorTex, m_PrimaryColorState, Rendering::ResourceState::CopySource);
        cl->CopyTextureToBuffer(m_PrimaryColorTex, rb, outWidth, outHeight, 0u, 0u, 0u, rowPitch);
        TransitionTexture(*cl, m_PrimaryColorTex, m_PrimaryColorState, Rendering::ResourceState::ShaderResource);
        cl->End();
        m_Device->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cl.get()}, {}, {});
        m_Device->WaitForSubmittedQueueWork(Rendering::IDevice::QueueType::Graphics);
    }
    m_Device->Present();

    outRgba.assign(static_cast<size_t>(outWidth) * outHeight * 4u, 0u);
    if (const void* ptr = m_Device->MapBuffer(rb))
    {
        const auto* src = static_cast<const uint8_t*>(ptr);
        for (uint32_t y = 0; y < outHeight; ++y)
        {
            std::memcpy(outRgba.data() + static_cast<size_t>(y) * srcPitch, src + static_cast<size_t>(y) * rowPitch,
                        srcPitch);
        }
        m_Device->UnmapBuffer(rb);
    }
    m_Device->DestroyBuffer(rb);
    return true;
}

} // namespace GameEngine::ThreeJsRuntime
