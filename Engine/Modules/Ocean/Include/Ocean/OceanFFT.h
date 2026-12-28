#pragma once

#include "Ocean/OceanTypes.h"
#include "Ocean/OceanPreparedDispatch.h"

#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Device.h" // DescriptorSetLayoutDesc

#include <array>
#include <cstdint>

namespace GameEngine::Rendering
{
class IDevice;
class CommandList;
} // namespace GameEngine::Rendering

namespace GameEngine::Rendering::RenderGraph
{
class RGFrame;
struct RGTexture;
} // namespace GameEngine::Rendering::RenderGraph

namespace GameEngine::Ocean
{

struct OceanPreparedFFTDispatch
{
    OceanPreparedDispatch Init;
    OceanPreparedDispatch Update;
    OceanPreparedDispatch Horizontal;
    OceanPreparedDispatch Vertical;
    uint32 DispatchedCascades = kOceanFFTCascades;
    bool InitializeSpectrum = false;

    bool IsValid() const
    {
        if (InitializeSpectrum && !Init.IsValid())
            return false;
        if (DispatchedCascades == 0u)
            return true;
        return Update.IsValid() && Horizontal.IsValid() && Vertical.IsValid();
    }
};

// Turns a wind spectrum into a tileable displacement cascade array via FFT, a
// faithful port of the reference's compute chain (SpectrumInit -> SpectrumUpdate ->
// butterfly IFFT rows -> cols). Owns its GPU textures (stable handles, so the
// displacement can be bound on the ocean surface draw) and compute pipelines.
//
// OceanRenderFeature holds one instance for the ocean and one per local stream
// (m_LocalFFT). RecordDispatch() records all passes inside one render-graph pass; the
// surface samples GetDisplacementTexture() (Repeat/Linear) and sums the cascades.
class OceanFFT
{
public:
    ~OceanFFT();

    bool Initialize(::GameEngine::Rendering::IDevice* device);
    // Reconfigures the FFT grid resolution (sanitized to 64, 128, or 256). When already
    // initialized at a different resolution, recreates textures, butterfly table, and
    // butterfly pipelines cleanly and marks the spectrum dirty.
    bool SetResolution(::GameEngine::Rendering::IDevice* device, uint32 resolution);
    uint32 GetResolution() const { return m_Resolution; }
    uint32 GetPasses() const { return m_Passes; }
    static uint32 SanitizeResolution(uint32 resolution);
    // Asks the device for the pipelines that the next RecordDispatch binds. The builds run off the
    // calling thread.
    ::GameEngine::Rendering::PipelineBuildState RequestPipelines(::GameEngine::Rendering::IDevice& device) const;
    bool IsReady() const { return m_Ready; }

    // Per-frame parameters (filled by OceanExtractionSystem). spectrumDirty forces
    // the otherwise-cached H0 spectrum-init to re-run (wind/spectrum changed).
    void SetParams(const OceanFFTParamsGPU& params, bool spectrumDirty);

    // Finalize this frame's GPU params. Called at DECLARE time; the caller writes
    // the result into a render-graph upload-ring allocation and hands the
    // {buffer, offset} to PrepareDispatch. After a spectrum change
    // it also sets how many cascades can hold energy.
    void FillParams(OceanFFTParamsGPU& out);

    /// Declare these IDs with RGPassBuilder::UsePipeline before preparation.
    std::array<::GameEngine::Rendering::ComputePipelineId, 4> GetPipelineIds() const
    {
        return {m_InitPipe, m_UpdatePipe, m_FFTHPipe, m_FFTVPipe};
    }

    /// Render-thread preparation borrows the frame upload and allocates frame-local bindings.
    /// Keep this simulation and its textures unchanged until the graph records.
    OceanPreparedFFTDispatch PrepareDispatch(::GameEngine::Rendering::IDevice* device,
                                              ::GameEngine::Rendering::BufferHandle paramsBuffer,
                                              uint64 paramsOffset) const;
    /// Render-thread recording commits spectrum initialization only after commands are emitted.
    void RecordDispatch(::GameEngine::Rendering::CommandList* commands,
                        const OceanPreparedFFTDispatch& dispatch);

    ::GameEngine::Rendering::TextureHandle GetDisplacementTexture() const { return m_Displacement; }
    ::GameEngine::Rendering::SamplerHandle GetSampler() const { return m_Sampler; }
    uint32 GetCascadeCount() const { return kOceanFFTCascades; }
    // Outside this prefix the displacement is exactly zero. A pending spectrum change
    // needs every layer until the new spectrum has replaced the previous one.
    uint32 GetActiveCascadeCount() const { return m_SpectrumDirty ? kOceanFFTCascades : m_CascadesWithEnergy; }

    // Import the displacement into the frame's render graph at its resting
    // state (created at ShaderResource; every dispatching frame restores it).
    // Dedups by physical handle — producer and consumer arms may both import.
    ::GameEngine::Rendering::RenderGraph::RGTexture ImportDisplacementRG(
        ::GameEngine::Rendering::RenderGraph::RGFrame& frame) const;

private:
    friend struct OceanFFTTestAccess;

    // How many cascades, counted from the smallest, can hold wave energy for these spectrum
    // params. In each larger cascade the wind term of the initial spectrum is exactly zero
    // at every texel, so its update and transform write only zeros for all time.
    static uint32 CascadesWithEnergy(const OceanFFTParamsGPU& params);

    void DestroyResources();
    bool CreateTextures();
    bool CreateButterflyTable();
    bool CompilePipelines();

    // Build one pass's UBO/storage-image bindings without a command list.
    OceanPreparedDispatch PreparePass(::GameEngine::Rendering::IDevice* device,
                    ::GameEngine::Rendering::ComputePipelineId pipeline,
                    const ::GameEngine::Rendering::DescriptorSetLayoutDesc& layout,
                    ::GameEngine::Rendering::BufferHandle paramsBuffer,
                    uint64 paramsOffset,
                    const ::GameEngine::Rendering::TextureHandle* images,
                    const uint32* slots, uint32 imageCount,
                    uint32 groupsX, uint32 groupsY, uint32 groupsZ) const;

    ::GameEngine::Rendering::IDevice* m_Device = nullptr;
    bool m_Ready = false;
    bool m_SpectrumDirty = true;
    bool m_DisplacementWritten = false;
    // The usage that CreateTextures adds to each cascade texture. The engine reads no FFT texture back; a test that
    // copies them adds TransferSrc before Initialize.
    ::GameEngine::Rendering::TextureUsage m_ExtraTextureUsage = ::GameEngine::Rendering::TextureUsage::None;
    // The staged shader that CompilePipelines finds first; its folder holds the other FFT shaders. A test names a file
    // that is not staged, so the init fails as with a missing shader.
    const char* m_FirstShaderFile = "ocean_fft_spectrum_init.comp";
    uint32 m_Resolution = kOceanFFTResolution;
    uint32 m_Passes = kOceanFFTPasses;
    uint32 m_CascadesWithEnergy = kOceanFFTCascades;
    uint32 m_DispatchedCascades = 0;

    // Cascade textures (all m_Resolution^2 x kOceanFFTCascades arrays).
    ::GameEngine::Rendering::TextureHandle m_H0;           // rgba32f (ampPos, ampNeg)
    ::GameEngine::Rendering::TextureHandle m_SpecHX;       // rgba32f spectral height (xy) + displaceX (zw)
    ::GameEngine::Rendering::TextureHandle m_SpecZ;        // rgba32f spectral displaceZ (xy)
    ::GameEngine::Rendering::TextureHandle m_TmpHX;        // rgba32f row-pass height (xy) + displaceX (zw)
    ::GameEngine::Rendering::TextureHandle m_TmpZ;         // rgba32f row-pass displaceZ (xy)
    ::GameEngine::Rendering::TextureHandle m_Displacement; // rgba16f (dispX, height, dispZ)
    ::GameEngine::Rendering::TextureHandle m_Butterfly;    // rgba32f res x passes twiddles
    ::GameEngine::Rendering::SamplerHandle m_Sampler;      // repeat/linear for surface sampling

    ::GameEngine::Rendering::ComputePipelineId m_InitPipe{};
    ::GameEngine::Rendering::ComputePipelineId m_UpdatePipe{};
    ::GameEngine::Rendering::ComputePipelineId m_FFTHPipe{};
    ::GameEngine::Rendering::ComputePipelineId m_FFTVPipe{};

    ::GameEngine::Rendering::DescriptorSetLayoutDesc m_InitLayout;
    ::GameEngine::Rendering::DescriptorSetLayoutDesc m_UpdateLayout;
    ::GameEngine::Rendering::DescriptorSetLayoutDesc m_FFTHLayout;
    ::GameEngine::Rendering::DescriptorSetLayoutDesc m_FFTVLayout;

    OceanFFTParamsGPU m_Params;
};

} // namespace GameEngine::Ocean
