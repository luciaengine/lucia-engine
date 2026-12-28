// Ported from jeantimex/Intertidal web/src/render/renderer.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "IntertidalCamera.h"
#include "IntertidalGpu.h"
#include "IntertidalRockVolume.h"
#include "IntertidalSettings.h"
#include "IntertidalSim.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::Intertidal
{

#if defined(GE_INTERTIDAL_HAS_WGPU)

struct IntertidalPassOptions
{
    bool UseDepth = false;
    bool Keep = false;
    const GpuBuffer* IndirectBuffer = nullptr;
    std::uint64_t IndirectOffset = 0u;
    std::uint32_t Sprites = 0u;
};

class IntertidalRenderer
{
public:
    explicit IntertidalRenderer(IntertidalGpu& gpu);
    ~IntertidalRenderer();
    IntertidalRenderer(const IntertidalRenderer&) = delete;
    IntertidalRenderer& operator=(const IntertidalRenderer&) = delete;

    bool CompileCore(std::string* outError = nullptr);
    bool CompileWhitewater(std::string* outError = nullptr);
    bool HasWhitewater() const noexcept { return m_HasWhitewater; }

    void Resize(std::uint32_t width, std::uint32_t height);
    void ResetRockHistory() noexcept;
    float Slope(float aspect) const noexcept;

    void SetMode(IntertidalMode mode) noexcept { m_IntertidalMode = mode; }
    IntertidalMode Mode() const noexcept { return m_IntertidalMode; }
    void SetIntersectionLook(float boundaryFeather, bool includeFoamOnObstacles, bool roundedFeather = false) noexcept
    {
        m_BoundaryFeather = boundaryFeather;
        m_IncludeFoamOnObstacles = includeFoamOnObstacles;
        m_RoundedFeather = roundedFeather;
    }
    void SetViewMode(IntertidalViewMode mode) noexcept { m_Mode = mode; }
    IntertidalViewMode ViewMode() const noexcept { return m_Mode; }
    void SetSplit(float fraction) noexcept { m_Split = fraction; }
    float Split() const noexcept { return m_Split; }
    void SetDrifting(bool drifting) noexcept { m_Drifting = drifting; }
    void SetTileSaving(std::uint32_t saving) noexcept { m_TileSaving = saving; }

    static constexpr std::uint32_t kPackRingCount = 4u;

    const GpuSampler& LinearSampler() const noexcept { return m_LinearSampler; }
    const GpuTexture& OutputTexture() const noexcept { return m_OutputTexture; }
    const GpuTexture& HdrTexture() const noexcept
    {
        static const GpuTexture kEmpty{};
        const auto it = m_Targets.find("sceneHdr" + std::to_string(m_PackSlot));
        return (it != m_Targets.end()) ? it->second : kEmpty;
    }
    const GpuTexture& DistanceTexture() const noexcept
    {
        static const GpuTexture kEmpty{};
        const auto it = m_Targets.find("sceneDepth" + std::to_string(m_PackSlot));
        return (it != m_Targets.end()) ? it->second : kEmpty;
    }
    std::uint32_t Width() const noexcept { return m_Width; }
    std::uint32_t Height() const noexcept { return m_Height; }

    void RenderFrame(WGPUCommandEncoder encoder,
                     const IntertidalSim& sim,
                     const IntertidalRockVolume& rock,
                     const IntertidalCamera& camera,
                     const IntertidalSettings& settings,
                     bool moved);

    void Destroy();

private:
    void DrawPass(WGPUCommandEncoder encoder,
                  GpuDraw& draw,
                  const GpuResourceMap& bindings,
                  const std::vector<const GpuTexture*>& colorTargets,
                  const IntertidalPassOptions& options = {});
    void CheckRockPicture(const IntertidalRockVolume& rock, bool moved, const std::string& lightKey);
    void UploadView(const IntertidalSim& sim,
                    const IntertidalCamera& camera,
                    const IntertidalSettings& settings,
                    const std::array<float, 20>& light,
                    std::uint32_t samples,
                    std::uint32_t tilePhase);
    void ForgetAllBindGroups();

    IntertidalGpu& m_Gpu;
    GpuSampler m_LinearSampler{};
    GpuBuffer m_ViewUniform{};
    GpuBuffer m_PostUniform{};
    GpuBuffer m_PackUniform{};
    std::unordered_map<std::string, std::unique_ptr<GpuDraw>> m_Pipelines;
    std::unordered_map<std::string, GpuTexture> m_Targets;
    GpuTexture m_OutputTexture{};

    bool m_CoreCompiled = false;
    bool m_HasWhitewater = false;

    IntertidalMode m_IntertidalMode = IntertidalMode::SceneIntersection;
    float m_BoundaryFeather = 0.18f;
    bool m_IncludeFoamOnObstacles = true;
    bool m_RoundedFeather = false;
    IntertidalViewMode m_Mode = IntertidalViewMode::Beauty;
    float m_Split = 0.36f;
    bool m_Drifting = false;
    std::uint32_t m_TileSaving = 1u;
    std::uint32_t m_Width = 0u;
    std::uint32_t m_Height = 0u;

    std::uint32_t m_Latest = 0u;
    std::uint32_t m_PackSlot = 0u;
    std::uint32_t m_TileTurns = 8u;
    std::uint32_t m_RestingFrames = 0u;
    bool m_HasPreviousCamera = false;
    std::array<float, 16> m_PreviousCamera{};
    float m_History = 0.0f;
    std::uint32_t m_Turn = 0u;
    std::uint32_t m_SeenRockVersion = 0u;
    std::string m_SeenLight;
};

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
