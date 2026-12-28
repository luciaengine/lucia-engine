#include "Ocean/OceanFFT.h"
#include "Ocean/OceanShader/OceanShaderProgram.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "OceanShader/OceanShaderDirectory.h"

#include "Logger/Logger.h"
#include "Mathematics/VectorOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <vector>

namespace GameEngine::Ocean
{

namespace fs = std::filesystem;
using namespace ::GameEngine::Rendering;

namespace
{

constexpr double kTwoPi = 2.0 * static_cast<double>(Mathematics::Pi);
// The next three constants must match ocean_fft_common.glsl and ocean_fft_spectrum_init.comp.
// The init keeps only texels with max(|x|, |y|) < GE_WAVE_SAMPLE_FACTOR (8) from the cascade
// center, so the largest wavenumber of each cascade is at (7, 7).
constexpr double kLargestBandCoord = 7.0;
// OceanPiersonMoskowitzWindTerm: peak = 0.87 g / U and wind term = exp(-1.291 (peak / w)^4).
constexpr double kPiersonMoskowitzPeakScale = 0.87;
constexpr double kPiersonMoskowitzExponentScale = 1.291;
// In float, exp(-x) rounds to zero for x above 104. The margin covers the GPU's approximate exp and pow.
constexpr double kZeroWindTermExponent = 120.0;

bool AllFinite(const float32* values, size_t count)
{
    return std::all_of(values, values + count, [](float32 v) { return std::isfinite(v); });
}

// the reference InitializeButterfly (MIT): radix-2 twiddle table, width = resolution,
// height = log2(resolution). Each texel is (cos, -sin, 0, 1).
void GenerateButterflyTable(uint32 resolution, uint32 passes, std::vector<float>& out)
{
    out.assign(static_cast<size_t>(resolution) * passes * 4u, 0.0f);
    int offset = 1;
    int numIterations = static_cast<int>(resolution) >> 1;
    constexpr float kPi2 = 6.28318530717959f;

    for (int rowIndex = 0; rowIndex < static_cast<int>(passes); ++rowIndex)
    {
        const int rowOffset = rowIndex * static_cast<int>(resolution);
        int start = 0;
        int end = 2 * offset;
        for (int iteration = 0; iteration < numIterations; ++iteration)
        {
            float bigK = 0.0f;
            for (int K = start; K < end; K += 2)
            {
                const float phase = kPi2 * bigK * static_cast<float>(numIterations) / static_cast<float>(resolution);
                const float c = std::cos(phase);
                const float s = std::sin(phase);
                const int i0 = rowOffset + K / 2;
                const int i1 = rowOffset + K / 2 + offset;
                out[i0 * 4 + 0] = c;  out[i0 * 4 + 1] = -s; out[i0 * 4 + 2] = 0.0f; out[i0 * 4 + 3] = 1.0f;
                out[i1 * 4 + 0] = -c; out[i1 * 4 + 1] = s;  out[i1 * 4 + 2] = 0.0f; out[i1 * 4 + 3] = 1.0f;
                bigK += 1.0f;
            }
            start += 4 * offset;
            end = start + 2 * offset;
        }
        numIterations >>= 1;
        offset <<= 1;
    }
}

DescriptorSetLayoutDesc MakeComputeLayout(const char* name, std::initializer_list<uint32> storageImageBindings)
{
    DescriptorSetLayoutDesc layout{};
    layout.debugName = name;

    DescriptorBinding ub{};
    ub.binding = 0;
    ub.type = DescriptorType::UniformBuffer;
    ub.count = 1;
    ub.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(ub);

    for (uint32 binding : storageImageBindings)
    {
        DescriptorBinding si{};
        si.binding = binding;
        si.type = DescriptorType::StorageImage;
        si.count = 1;
        si.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(si);
    }
    return layout;
}

uint32 PassesForResolution(uint32 resolution)
{
    if (resolution == 64u)
        return 6u;
    if (resolution == 128u)
        return 7u;
    return 8u;
}

// Makes the storage writes to `texture` complete before the next pass reads them.
void BarrierAfterStorageWrite(CommandList& commandList, TextureHandle texture, uint32 layerCount)
{
    commandList.Barrier(ResourceBarrier::CreateTextureBarrier(
        texture, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess, 0, 1, 0, layerCount));
}

} // anonymous namespace

uint32 OceanFFT::SanitizeResolution(uint32 resolution)
{
    if (resolution <= 64u)
        return 64u;
    if (resolution <= 128u)
        return 128u;
    return 256u;
}

OceanFFT::~OceanFFT()
{
    DestroyResources();
}

void OceanFFT::DestroyResources()
{
    if (!m_Device)
        return;
    for (auto t : {m_H0, m_SpecHX, m_SpecZ, m_TmpHX, m_TmpZ, m_Displacement, m_Butterfly})
    {
        if (t.IsValid())
            m_Device->DestroyTexture(t);
    }
    m_H0 = {};
    m_SpecHX = {};
    m_SpecZ = {};
    m_TmpHX = {};
    m_TmpZ = {};
    m_Displacement = {};
    m_Butterfly = {};
    if (m_Sampler.IsValid())
    {
        m_Device->DestroySampler(m_Sampler);
        m_Sampler = {};
    }
}

bool OceanFFT::SetResolution(IDevice* device, uint32 resolution)
{
    const uint32 sanitized = SanitizeResolution(resolution);
    if (sanitized == m_Resolution)
        return true;
    m_Resolution = sanitized;
    m_Passes = PassesForResolution(sanitized);
    if (!m_Ready)
        return true;
    IDevice* targetDevice = device ? device : m_Device;
    if (!targetDevice)
        return false;
    targetDevice->WaitForIdle();
    DestroyResources();
    m_Ready = false;
    m_SpectrumDirty = true;
    m_DisplacementWritten = false;
    return Initialize(targetDevice);
}

bool OceanFFT::Initialize(IDevice* device)
{
    if (m_Ready)
        return true;
    if (!device)
        return false;
    m_Device = device;

    if (!CreateTextures() || !CreateButterflyTable() || !CompilePipelines())
    {
        Logger::Log::Error("OceanFFT: initialization failed");
        return false;
    }

    m_Ready = true;
    Logger::Log::Info("OceanFFT: ready ({}x{} x{} cascades)", m_Resolution, m_Resolution,
                      kOceanFFTCascades);
    return true;
}

bool OceanFFT::CreateTextures()
{
    auto makeArray = [&](TextureFormat fmt, const char* name,
                         ResourceState initialState) -> TextureHandle {
        TextureDesc d{};
        d.width = m_Resolution;
        d.height = m_Resolution;
        d.arrayLayers = kOceanFFTCascades;
        d.mipLevels = 1;
        d.format = static_cast<uint32>(fmt);
        d.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | m_ExtraTextureUsage);
        d.flags = TextureCreateFlags::ForceArrayView;
        d.persistent = true;
        d.initialState = initialState;
        d.debugName = name;
        return m_Device->CreateTexture(d);
    };

    // Internals never leave this class; they live in UnorderedAccess and get
    // their first-use init inside RecordDispatch. The displacement is the module
    // output: created at ShaderResource so it RESTS at the state the render
    // graph import claims (same contract as OceanCascadeArray).
    m_H0 = makeArray(TextureFormat::R32G32B32A32_FLOAT, "Ocean_FFT_H0", ResourceState::Undefined);
    m_SpecHX = makeArray(TextureFormat::R32G32B32A32_FLOAT, "Ocean_FFT_SpecHX", ResourceState::Undefined);
    m_SpecZ = makeArray(TextureFormat::R32G32B32A32_FLOAT, "Ocean_FFT_SpecZ", ResourceState::Undefined);
    m_TmpHX = makeArray(TextureFormat::R32G32B32A32_FLOAT, "Ocean_FFT_TmpHX", ResourceState::Undefined);
    m_TmpZ = makeArray(TextureFormat::R32G32B32A32_FLOAT, "Ocean_FFT_TmpZ", ResourceState::Undefined);
    m_Displacement = makeArray(TextureFormat::R16G16B16A16_FLOAT, "Ocean_FFT_Displacement",
                               ResourceState::ShaderResource);

    m_Sampler = m_Device->CreateSampler(SamplerDesc::MaterialLinearRepeat("Ocean_FFT_Sampler"));

    return m_H0.IsValid() && m_SpecHX.IsValid() && m_SpecZ.IsValid() &&
           m_TmpHX.IsValid() && m_TmpZ.IsValid() && m_Displacement.IsValid() &&
           m_Sampler.IsValid();
}

bool OceanFFT::CreateButterflyTable()
{
    std::vector<float> data;
    GenerateButterflyTable(m_Resolution, m_Passes, data);

    TextureDesc d{};
    d.width = m_Resolution;
    d.height = m_Passes;
    d.arrayLayers = 1;
    d.mipLevels = 1;
    d.format = static_cast<uint32>(TextureFormat::R32G32B32A32_FLOAT);
    d.usage = static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                  TextureUsage::TransferDst);
    d.persistent = true;
    d.debugName = "Ocean_FFT_Butterfly";
    m_Butterfly = m_Device->CreateTexture(d);
    if (!m_Butterfly.IsValid())
        return false;

    UploadTexture2D(m_Device, m_Butterfly, data.data(), m_Resolution, m_Passes,
                    static_cast<size_t>(m_Resolution) * 4u * sizeof(float),
                    "Ocean_FFT_Butterfly_Upload");
    return true;
}

PipelineBuildState OceanFFT::RequestPipelines(IDevice& device) const
{
    auto result = PipelineBuildState::Warm;
    for (const auto id : GetPipelineIds())
    {
        // The spectrum init runs only while the spectrum is dirty (RecordDispatch).
        if (!id.IsValid() || (id == m_InitPipe && !m_SpectrumDirty))
            continue;
        const auto state = device.RequestComputePipeline(id);
        if (state != PipelineBuildState::Warm && result != PipelineBuildState::Failed)
            result = state;
    }
    return result;
}

bool OceanFFT::CompilePipelines()
{
    const fs::path shaderDir = OceanShaderDirectory(m_FirstShaderFile);
    if (shaderDir.empty())
    {
        Logger::Log::Error("OceanFFT: FFT compute shaders not found");
        return false;
    }
    const fs::path includeDir = shaderDir.parent_path(); // Assets/Shaders, for "Ocean/..." includes
    const fs::path cacheRoot = fs::path(".Cache") / "Shaders";

    struct CompiledStage
    {
        std::shared_ptr<const std::vector<uint8_t>> ShaderBytes;
        ShaderMeta Meta;
        explicit operator bool() const { return ShaderBytes != nullptr; }
    };

    auto compile = [&](const char* file, const std::string& dbg,
                       const std::vector<std::string>& defines) -> CompiledStage {
        ShaderProgramCompileRequest req{};
        req.debugName = dbg;
        req.baseDirectory = shaderDir;
        req.cacheRoot = cacheRoot;
        req.includeDirs = {includeDir};
        req.stages = {{"cs", file, "main", defines}};

        ShaderProgramCompileResult result{};
        std::string err;
        if (!LoadOceanShaderProgram(req, m_Device->PreferredShaderSource(), result, &err))
        {
            Logger::Log::Error("OceanFFT: compile {} failed: {}", file, err);
            return {};
        }
        auto it = result.stageBytes.find("cs");
        if (it == result.stageBytes.end() || it->second.empty())
        {
            Logger::Log::Error("OceanFFT: no SPIR-V for {}", file);
            return {};
        }
        return CompiledStage{std::make_shared<const std::vector<uint8_t>>(std::move(it->second)),
                             std::move(result.meta)};
    };

    std::vector<std::string> fftDefines;
    std::string hName = "ocean_fft_h";
    std::string vName = "ocean_fft_v";
    if (m_Resolution != 256u)
    {
        const std::string suffix = "_" + std::to_string(m_Resolution);
        hName += suffix;
        vName += suffix;
        fftDefines = {"GE_FFT_SIZE=" + std::to_string(m_Resolution),
                      "GE_FFT_PASSES=" + std::to_string(m_Passes)};
    }

    auto initBytes = compile("ocean_fft_spectrum_init.comp", "ocean_fft_init", {});
    auto updateBytes = compile("ocean_fft_spectrum_update.comp", "ocean_fft_update", {});
    auto fftHBytes = compile("ocean_fft_horizontal.comp", hName, fftDefines);
    auto fftVBytes = compile("ocean_fft_vertical.comp", vName, fftDefines);
    if (!initBytes || !updateBytes || !fftHBytes || !fftVBytes)
        return false;

    m_InitLayout = MakeComputeLayout("OceanFFT_Init_Set0", {1});
    m_UpdateLayout = MakeComputeLayout("OceanFFT_Update_Set0", {1, 2, 3});
    m_FFTHLayout = MakeComputeLayout("OceanFFT_FFTH_Set0", {1, 2, 4, 5, 6});
    m_FFTVLayout = MakeComputeLayout("OceanFFT_FFTV_Set0", {1, 2, 4, 5});

    auto intern = [&](const CompiledStage& stage, DescriptorSetLayoutDesc& layout,
                      const char* dbg) -> ComputePipelineId {
        ComputePipelineDesc cd{};
        cd.ComputeShader = stage.ShaderBytes;
        // The cascades are rgba32f 2D arrays, which a WebGPU layout must state.
        Rendering::ApplyMetaImageShapeToLayout(stage.Meta, layout);
        cd.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(layout));
        cd.DebugName = dbg;
        return m_Device->InternComputePipeline(cd);
    };

    m_InitPipe = intern(initBytes, m_InitLayout, "OceanFFT_Init");
    m_UpdatePipe = intern(updateBytes, m_UpdateLayout, "OceanFFT_Update");
    m_FFTHPipe = intern(fftHBytes, m_FFTHLayout, "OceanFFT_FFTH");
    m_FFTVPipe = intern(fftVBytes, m_FFTVLayout, "OceanFFT_FFTV");

    return m_InitPipe.IsValid() && m_UpdatePipe.IsValid() && m_FFTHPipe.IsValid() && m_FFTVPipe.IsValid();
}

uint32 OceanFFT::CascadesWithEnergy(const OceanFFTParamsGPU& params)
{
    // The bound holds only for finite inputs and positive gravity: zero times infinity is not zero.
    // It reads only inputs that set the dirty flag, because it runs only on a spectrum change.
    const float32 scalars[] = {params.Gravity, params.WindSpeed, params.WindDirX, params.WindDirZ,
                               params.Turbulence, params.Period};
    if (!AllFinite(scalars, std::size(scalars)) ||
        !AllFinite(params.SpectrumPower, kOceanSpectrumOctaves) ||
        !AllFinite(params.ChopScales, kOceanSpectrumOctaves) ||
        !AllFinite(params.GravityScales, kOceanSpectrumOctaves) || params.Gravity <= 0.0f)
        return kOceanFFTCascades;
    // OceanPiersonMoskowitzWindTerm is zero when there is no wind.
    if (params.WindSpeed <= 0.0f)
        return 0;

    double maxGravityScale = 0.0;
    for (uint32 octave = 0; octave < kOceanSpectrumOctaves; ++octave)
        maxGravityScale = std::max(maxGravityScale, std::abs(static_cast<double>(params.GravityScales[octave])));
    const double gravity = params.Gravity;
    const double peakFrequency = kPiersonMoskowitzPeakScale * gravity / params.WindSpeed;
    // A loop period moves each frequency up by less than one step of 2 pi / period.
    const double periodStep = params.Period > 0.0f ? kTwoPi / params.Period : 0.0;

    // The wind term grows with w, and the bound on w grows with the wavenumber, which halves
    // from one cascade to the next. So the cascades with energy come first.
    for (uint32 cascade = 0; cascade < kOceanFFTCascades; ++cascade)
    {
        const double worldSize = 0.5 * static_cast<double>(1u << cascade);
        const double largestWavenumber = kTwoPi * std::sqrt(2.0) * kLargestBandCoord / worldSize;
        const double largestFrequency = std::sqrt(gravity * maxGravityScale * largestWavenumber) + periodStep;
        const double ratio = peakFrequency / largestFrequency;
        if (kPiersonMoskowitzExponentScale * ratio * ratio * ratio * ratio > kZeroWindTermExponent)
            return cascade;
    }
    return kOceanFFTCascades;
}

void OceanFFT::SetParams(const OceanFFTParamsGPU& params, bool spectrumDirty)
{
    m_Params = params;
    if (spectrumDirty)
        m_SpectrumDirty = true;
}

void OceanFFT::FillParams(OceanFFTParamsGPU& out)
{
    out = m_Params;
    out.Resolution = m_Resolution;
    // The count and the init of a spectrum change read the same params.
    if (m_SpectrumDirty)
        m_CascadesWithEnergy = CascadesWithEnergy(m_Params);
}

OceanPreparedDispatch OceanFFT::PreparePass(IDevice* device, ComputePipelineId pipeline,
                          const DescriptorSetLayoutDesc& layout, BufferHandle paramsBuffer,
                          uint64 paramsOffset, const TextureHandle* images, const uint32* slots,
                          uint32 imageCount, uint32 groupsX, uint32 groupsY, uint32 groupsZ) const
{
    const PipelineHandle pipe = device->TryGetWarmComputePipeline(pipeline);
    if (!pipe.IsValid())
        return {};
    DescriptorSetDesc desc{};
    desc.layout = layout;
    desc.transient = true;
    desc.debugName = "OceanFFT_DS";
    const auto set = device->CreateDescriptorSet(desc);
    if (!set.IsValid())
        return {};
    device->UpdateBufferBinding(set, 0, paramsBuffer, paramsOffset, sizeof(OceanFFTParamsGPU));
    for (uint32 i = 0; i < imageCount; ++i)
        device->UpdateStorageImageBinding(set, slots[i], images[i]);
    return {pipe, set, groupsX, groupsY, groupsZ, images[imageCount - 1u]};
}

OceanPreparedFFTDispatch OceanFFT::PrepareDispatch(
    IDevice* device, BufferHandle paramsBuffer, uint64 paramsOffset) const
{
    OceanPreparedFFTDispatch dispatch{};
    if (!m_Ready || !device || !paramsBuffer.IsValid())
        return dispatch;
    const uint32 layers = kOceanFFTCascades;
    const uint32 res = m_Resolution;
    const uint32 g8 = (res + 7u) / 8u;
    // A spectrum change runs every cascade once so cascades without energy hold zeros;
    // later frames skip them.
    const uint32 dispatchedCascades = m_SpectrumDirty ? kOceanFFTCascades : m_CascadesWithEnergy;
    dispatch.InitializeSpectrum = m_SpectrumDirty;
    dispatch.DispatchedCascades = dispatchedCascades;
    if (dispatch.InitializeSpectrum)
    {
        const TextureHandle images[] = {m_H0};
        const uint32 slots[] = {1};
        dispatch.Init = PreparePass(device, m_InitPipe, m_InitLayout, paramsBuffer, paramsOffset,
                                    images, slots, 1, g8, g8, layers);
    }
    if (dispatchedCascades > 0u)
    {
        {
            const TextureHandle images[] = {m_H0, m_SpecHX, m_SpecZ};
            const uint32 slots[] = {1, 2, 3};
            dispatch.Update = PreparePass(device, m_UpdatePipe, m_UpdateLayout, paramsBuffer, paramsOffset,
                                          images, slots, 3, g8, g8, dispatchedCascades);
        }
        {
            const TextureHandle images[] = {m_SpecHX, m_SpecZ, m_Butterfly, m_TmpHX, m_TmpZ};
            const uint32 slots[] = {1, 2, 4, 5, 6};
            dispatch.Horizontal = PreparePass(device, m_FFTHPipe, m_FFTHLayout, paramsBuffer, paramsOffset,
                                              images, slots, 5, 1, res, dispatchedCascades);
        }
        {
            const TextureHandle images[] = {m_TmpHX, m_TmpZ, m_Butterfly, m_Displacement};
            const uint32 slots[] = {1, 2, 4, 5};
            dispatch.Vertical = PreparePass(device, m_FFTVPipe, m_FFTVLayout, paramsBuffer, paramsOffset,
                                            images, slots, 4, res, 1, dispatchedCascades);
        }
    }
    return dispatch;
}

void OceanFFT::RecordDispatch(CommandList* cl, const OceanPreparedFFTDispatch& dispatch)
{
    if (!cl || !dispatch.IsValid())
        return;
    const uint32 layers = kOceanFFTCascades;
    // First use: move the internal storage textures to UnorderedAccess. They stay in it, and the
    // render graph does not see them. Only actual recorded work initializes them: a later prepare
    // can still abort the whole frame after all four packets have been built.
    if (!m_DisplacementWritten)
    {
        for (auto texture : {m_H0, m_SpecHX, m_SpecZ, m_TmpHX, m_TmpZ})
            cl->Barrier(ResourceBarrier::CreateTextureBarrier(
                texture, ResourceState::Undefined, ResourceState::UnorderedAccess, 0, 1, 0, layers));
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(
            m_Butterfly, ResourceState::ShaderResource, ResourceState::UnorderedAccess, 0, 1, 0, 1));
    }
    m_DispatchedCascades = dispatch.DispatchedCascades;
    if (dispatch.InitializeSpectrum && m_SpectrumDirty)
    {
        RecordOceanPreparedDispatch(cl, dispatch.Init);
        BarrierAfterStorageWrite(*cl, m_H0, layers);
        m_SpectrumDirty = false;
    }
    if (dispatch.DispatchedCascades > 0u)
    {
        RecordOceanPreparedDispatch(cl, dispatch.Update);
        BarrierAfterStorageWrite(*cl, m_SpecHX, layers);
        BarrierAfterStorageWrite(*cl, m_SpecZ, layers);
        RecordOceanPreparedDispatch(cl, dispatch.Horizontal);
        BarrierAfterStorageWrite(*cl, m_TmpHX, layers);
        BarrierAfterStorageWrite(*cl, m_TmpZ, layers);
        RecordOceanPreparedDispatch(cl, dispatch.Vertical);
    }
    m_DisplacementWritten = true;
}

RenderGraph::RGTexture OceanFFT::ImportDisplacementRG(RenderGraph::RGFrame& frame) const
{
    if (!m_Ready || !m_Displacement.IsValid())
        return {};
    return frame.ImportExternalTexture("Ocean_FFT_Displacement", m_Displacement,
                                       ResourceState::ShaderResource,
                                       TextureFormat::R16G16B16A16_FLOAT, 1, kOceanFFTCascades);
}

} // namespace GameEngine::Ocean
