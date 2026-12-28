// Ported from jeantimex/Intertidal web/src/main.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "IntertidalCamera.h"
#include "IntertidalGpu.h"
#include "IntertidalPace.h"
#include "IntertidalRenderer.h"
#include "IntertidalRockVolume.h"
#include "IntertidalSettings.h"
#include "IntertidalSim.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::Intertidal
{

class IntertidalSession
{
public:
    IntertidalSession();
    ~IntertidalSession();
    IntertidalSession(const IntertidalSession&) = delete;
    IntertidalSession& operator=(const IntertidalSession&) = delete;

    bool Initialize(IntertidalQuality quality = IntertidalQuality::Medium,
                    IntertidalSolver solver = IntertidalSolver::Adaptive,
                    const std::filesystem::path& shadersDir = {},
                    std::string* outError = nullptr);
    void Shutdown();
    bool IsReady() const noexcept { return m_Ready; }
    const std::string& LastError() const noexcept { return m_LastError; }

    bool SetMode(IntertidalMode mode, std::string* outError = nullptr);
    void SetIntersectionLook(float boundaryFeather, bool includeFoamOnObstacles, bool roundedFeather = false) noexcept;
    bool UpdateSceneObstacles(const IntertidalSceneSdfInput& input, std::string* outError = nullptr);
    void ShiftPocketOrigin(float dxI, float dyI);
    float PocketOffsetX() const noexcept { return m_PocketOffsetX; }
    float PocketOffsetY() const noexcept { return m_PocketOffsetY; }

    bool SetQuality(IntertidalQuality quality, std::string* outError = nullptr);
    bool SetSolver(IntertidalSolver solver, std::string* outError = nullptr);
    void SetViewMode(IntertidalViewMode mode) noexcept;
    void SetSplit(float fraction) noexcept;
    void SetPaused(bool paused) noexcept { m_Paused = paused; }
    void SetPlaybackSpeed(float factor) noexcept { m_Speed = factor * kFilmSpeed; }
    void SetResolutionScale(float scale) noexcept { m_ResolutionScale = scale; }
    void SetDayCycle(bool enabled) noexcept;
    void SetSettings(const IntertidalSettings& settings) noexcept;

    IntertidalSettings& Settings() noexcept { return m_Settings; }
    const IntertidalSettings& Settings() const noexcept { return m_Settings; }
    IntertidalCamera& Camera() noexcept { return m_Camera; }
    const IntertidalCamera& Camera() const noexcept { return m_Camera; }
    IntertidalPace& Pace() noexcept { return m_Pace; }

    IntertidalMode Mode() const noexcept { return m_Mode; }
    IntertidalQuality Quality() const noexcept { return m_Quality; }
    IntertidalSolver Solver() const noexcept { return m_Solver; }
    IntertidalViewMode ViewMode() const noexcept { return m_ViewMode; }
    float Split() const noexcept { return m_Split; }
    bool IsPaused() const noexcept { return m_Paused; }
    bool IsDayCycle() const noexcept { return m_DayCycle; }
    float SimTime() const noexcept;
    std::uint32_t StepCount() const noexcept;

    void Restart(bool warmup = true);
    void Warmup(float simulatedSeconds = kWarmupSeconds);
    void StepOnce();
    void SetStir(const Mathematics::Vector3& position,
                 const Mathematics::Vector3& velocity,
                 float strength,
                 float radius = 0.07f) noexcept;

    // Advances simulation and renders a frame into the internal RGBA8 output texture.
    void Tick(float dtSeconds, std::uint32_t viewportWidth, std::uint32_t viewportHeight);

    // Advances only the simulation (no render) once per entity per frame.
    void StepSimulation(float dtSeconds);

    // Renders a specific 3D view camera into a per-view renderer and reads back linear HDR + ray distance.
    bool RenderViewHdrAndDepth(std::uint64_t viewKey,
                               const IntertidalCamera& viewCamera,
                               std::uint32_t width,
                               std::uint32_t height,
                               std::vector<std::uint8_t>& outHdrRgba16f,
                               std::vector<std::uint8_t>& outDepthR32f);

#if defined(GE_INTERTIDAL_HAS_WGPU)
    // Renders a specific 3D view camera on the GPU only (no CPU readback) and returns native Metal textures.
    bool RenderViewGpuOnly(std::uint64_t viewKey,
                           const IntertidalCamera& viewCamera,
                           std::uint32_t width,
                           std::uint32_t height,
                           GpuNativeMetalTextureInfo& outHdrInfo,
                           GpuNativeMetalTextureInfo& outDepthInfo);
#endif

    void ReleaseViewRenderer(std::uint64_t viewKey);

    // Forces rendering a single frame at the exact specified resolution without advancing simulation.
    void RenderOnly(std::uint32_t width, std::uint32_t height);

    bool ReadbackFrameRgba8(std::vector<std::uint8_t>& outPixels,
                            std::uint32_t& outWidth, std::uint32_t& outHeight);
    bool EnqueueFrameReadback();
    bool TryConsumeFrameReadback(std::vector<std::uint8_t>& outPixels,
                                 std::uint32_t& outWidth, std::uint32_t& outHeight);

#if defined(GE_INTERTIDAL_HAS_WGPU)
    bool TryGetNativeMetalTextureInfo(GpuNativeMetalTextureInfo& outInfo);
    void WaitForGpu();
    std::vector<std::string> DrainGpuErrors();
    bool ReadDiagnostics(float& outWaterLevel, float& outLift, std::int32_t& outFreeSlots,
                         std::uint32_t& outMaxParticles) const;
#endif

private:
#if defined(GE_INTERTIDAL_HAS_WGPU)
    struct ViewRendererSlot
    {
        std::unique_ptr<IntertidalRenderer> Renderer;
        bool HasPrevCamera = false;
        Mathematics::Vector3 PrevEye{};
        Mathematics::Vector3 PrevForward{};
        Mathematics::Vector3 PrevRight{};
        Mathematics::Vector3 PrevUp{};
        float PrevFovRad = 0.0f;
    };

    std::uint32_t AdvanceSimulation(float clampedDt);
    bool RebuildSim(IntertidalQuality quality, IntertidalSolver solver, bool doWarmup,
                    std::string* outError);
    bool EnsureSolverKernels(IntertidalSolver solver, std::string* outError);
    bool EnsureWhitewaterKernels(IntertidalSolver solver, std::string* outError);

    std::unique_ptr<IntertidalGpu> m_Gpu;
    std::unique_ptr<IntertidalRockVolume> m_Rock;
    std::unique_ptr<IntertidalRenderer> m_Renderer;
    std::unordered_map<std::uint64_t, ViewRendererSlot> m_ViewRenderers;
    IntertidalKernelSet m_CoreKernels;
    std::unordered_map<int, IntertidalKernelSet> m_SolverKernels;
    std::unordered_map<int, IntertidalKernelSet> m_WhitewaterKernels;
    std::unique_ptr<IntertidalSim> m_Sim;
#endif

    IntertidalSettings m_Settings{};
    IntertidalCamera m_Camera{};
    IntertidalPace m_Pace{};
    IntertidalMode m_Mode = IntertidalMode::SceneIntersection;
    float m_BoundaryFeather = 0.18f;
    bool m_IncludeFoamOnObstacles = true;
    bool m_RoundedFeather = false;
    IntertidalSceneSdfInput m_LastSceneSdf{};
    std::uint64_t m_LastSceneSdfHash = 0u;
    bool m_HasSceneSdfHash = false;
    IntertidalQuality m_Quality = IntertidalQuality::Medium;
    IntertidalSolver m_Solver = IntertidalSolver::Adaptive;
    IntertidalViewMode m_ViewMode = IntertidalViewMode::Beauty;
    float m_Split = 0.36f;
    float m_Speed = kFilmSpeed;
    float m_ResolutionScale = 0.0f; // 0 = auto pace
    float m_PendingTime = 0.0f;
    float m_PocketOffsetX = 0.0f;
    float m_PocketOffsetY = 0.0f;
    float m_TimeOfDay = 0.5f;
    bool m_Paused = false;
    bool m_DayCycle = false;
    bool m_SurfaceBuilt = false;
    bool m_Ready = false;
    std::string m_LastError;
};

} // namespace GameEngine::Intertidal
