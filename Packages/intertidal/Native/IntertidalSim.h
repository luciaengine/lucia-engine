// Ported from jeantimex/Intertidal web/src/sim/sim.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "IntertidalGpu.h"
#include "IntertidalSettings.h"

#include "Mathematics/Vector3.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::Intertidal
{

#if defined(GE_INTERTIDAL_HAS_WGPU)

struct IntertidalStirState
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 0.0f};
    float Strength = 0.0f;
    float Radius = 0.07f;
};

struct IntertidalKernelSet
{
    std::unordered_map<std::string, std::unique_ptr<GpuKernel>> Kernels;

    GpuKernel* Get(const std::string& name) const
    {
        const auto it = Kernels.find(name);
        return (it != Kernels.end()) ? it->second.get() : nullptr;
    }
    bool Has(const std::string& name) const { return Kernels.find(name) != Kernels.end(); }
    void Merge(IntertidalKernelSet&& other)
    {
        for (auto& [k, v] : other.Kernels)
            Kernels[k] = std::move(v);
        other.Kernels.clear();
    }
};

class IntertidalSim
{
public:
    static constexpr std::uint32_t kMaxMist = 2u * 65536u;

    ~IntertidalSim();
    IntertidalSim(const IntertidalSim&) = delete;
    IntertidalSim& operator=(const IntertidalSim&) = delete;

    static bool CompileCore(IntertidalGpu& gpu, IntertidalKernelSet& outKernels, std::string* outError);
    static bool CompileSolver(IntertidalGpu& gpu, IntertidalSolver solver,
                              IntertidalKernelSet& outKernels, std::string* outError);
    static bool CompileWhitewater(IntertidalGpu& gpu, IntertidalSolver solver,
                                  IntertidalKernelSet& outKernels, std::string* outError);

    static std::unique_ptr<IntertidalSim> Create(IntertidalGpu& gpu,
                                                 const IntertidalKernelSet* coreKernels,
                                                 const IntertidalKernelSet* solverKernels,
                                                 const IntertidalKernelSet* whitewaterKernels,
                                                 IntertidalQuality quality,
                                                 IntertidalSolver solver,
                                                 const GpuTexture& rockTexture,
                                                 const GpuSampler& linearSampler,
                                                 const IntertidalSettings& settings,
                                                 std::string* outError,
                                                 bool openBasin = false);

    void SetWhitewaterKernels(const IntertidalKernelSet* whitewaterKernels) noexcept
    {
        m_WhitewaterKernels = whitewaterKernels;
    }
    bool HasWhitewater() const noexcept { return m_WhitewaterKernels && m_WhitewaterKernels->Has("emit"); }

    void UpdateSettings(const IntertidalSettings& settings) noexcept { m_Settings = settings; }
    void SetStir(const IntertidalStirState& stir) noexcept { m_Stir = stir; }
    void SetWaveOriginOffset(float ox, float oy) noexcept
    {
        m_WaveOriginOffsetX = ox;
        m_WaveOriginOffsetY = oy;
    }
    void ShiftParticles(float dxI, float dyI);

    void ReadRock(const GpuTexture& rockTexture, const GpuSampler& linearSampler);
    void Reset();
    void Step();
    void BuildSurface(WGPUCommandEncoder encoder);
    void Destroy();

    float Time() const noexcept { return m_Time; }
    std::uint32_t Steps() const noexcept { return m_Steps; }
    const IntertidalQualitySpec& QualitySpec() const noexcept { return m_QualitySpec; }
    IntertidalSolver Solver() const noexcept { return m_Solver; }
    std::uint32_t MaxParticles() const noexcept { return m_MaxParticles; }
    std::uint32_t MaxWhitewater() const noexcept { return m_MaxWhitewater; }
    std::uint32_t Substeps() const noexcept;

    const GpuResourceMap& Resources() const noexcept { return m_Resources; }
    const GpuTexture& SurfaceTexture() const noexcept { return m_SurfaceTexture; }
    const GpuTexture& OccupancyTexture() const noexcept { return m_OccupancyTexture; }
    const GpuTexture& VolumeTexture() const noexcept { return m_VolumeTexture; }
    const GpuBuffer& DrawArgsBuffer() const noexcept { return m_Buffers.at("drawArgs"); }
    bool ReadDiagnostics(float& outWaterLevel, float& outLift, std::int32_t& outFreeSlots,
                         std::uint32_t& outMaxParticles) const;

private:
    IntertidalSim(IntertidalGpu& gpu,
                  const IntertidalKernelSet* coreKernels,
                  const IntertidalKernelSet* solverKernels,
                  const IntertidalKernelSet* whitewaterKernels,
                  const IntertidalQualitySpec& qualitySpec,
                  IntertidalSolver solver,
                  const IntertidalSettings& settings,
                  bool openBasin,
                  std::uint64_t maxStorageBindingBytes);

    GpuKernel* FindKernel(const std::string& name) const;
    GpuBuffer& CreateBuffer(const std::string& name, std::uint64_t bytes,
                            WGPUBufferUsage extraUsage = WGPUBufferUsage_None);
    GpuTexture& CreateVolume(GpuTexture& slot, const std::string& label,
                             const std::array<std::uint32_t, 3>& size,
                             WGPUTextureFormat format, WGPUTextureUsage usage);
    const std::array<GpuBuffer, 2>& GetOrCreateHalfSweeps(float relaxation);

    void UploadParams();
    void ListAllTiles();
    void WipeGrid(WGPUCommandEncoder encoder);
    void SortParticles(WGPUCommandEncoder encoder);
    void SweepPressure(WGPUComputePassEncoder pass, std::uint32_t count, float relaxation,
                       const std::string& kernelName = "pressureSweep",
                       const GpuResourceMap* customBindings = nullptr);
    void SolveOnTwoGrids(WGPUComputePassEncoder pass);
    void StepGrid(WGPUComputePassEncoder pass);
    void StepSph(WGPUCommandEncoder encoder);
    void ForgetAllBindGroups();

    IntertidalGpu& m_Gpu;
    const IntertidalKernelSet* m_CoreKernels = nullptr;
    const IntertidalKernelSet* m_SolverKernels = nullptr;
    const IntertidalKernelSet* m_WhitewaterKernels = nullptr;
    IntertidalQualitySpec m_QualitySpec{};
    IntertidalSolver m_Solver = IntertidalSolver::Adaptive;
    IntertidalSettings m_Settings{};
    IntertidalStirState m_Stir{};
    bool m_OpenBasin = false;

    std::array<std::uint32_t, 3> m_GridSize{};
    std::array<std::uint32_t, 3> m_SurfaceSize{};
    std::array<std::uint32_t, 3> m_VolumeSize{};
    std::array<std::uint32_t, 3> m_TileGridSize{};
    std::array<std::uint32_t, 2> m_FoamMapSize{};
    float m_Voxel = 0.0f;
    std::uint32_t m_MaxParticles = 0u;
    std::uint32_t m_MaxWhitewater = 0u;
    std::uint32_t m_BinCount = 0u;

    float m_Time = 0.0f;
    float m_WaveOriginOffsetX = 0.0f;
    float m_WaveOriginOffsetY = 0.0f;
    std::uint32_t m_Steps = 0u;

    std::array<std::uint8_t, 720> m_ParamBytes{};
    std::unordered_map<std::string, GpuBuffer> m_Buffers;
    std::unordered_map<int, std::array<GpuBuffer, 2>> m_HalfSweeps;
    GpuBuffer m_ShiftUniform{};
    GpuResourceMap m_Resources;
    GpuTexture m_SurfaceTexture{};
    GpuTexture m_OccupancyTexture{};
    GpuTexture m_VolumeTexture{};
};

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
