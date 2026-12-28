// Ported from jeantimex/Intertidal web/src/main.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalSession.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Intertidal
{

IntertidalSession::IntertidalSession() = default;

IntertidalSession::~IntertidalSession()
{
    Shutdown();
}

bool IntertidalSession::Initialize(IntertidalQuality quality,
                                   IntertidalSolver solver,
                                   const std::filesystem::path& shadersDir,
                                   std::string* outError)
{
#if !defined(GE_INTERTIDAL_HAS_WGPU)
    (void)quality;
    (void)solver;
    (void)shadersDir;
    m_LastError = "Intertidal requires wgpu-native (GE_INTERTIDAL_HAS_WGPU is disabled).";
    if (outError)
        *outError = m_LastError;
    return false;
#else
    Shutdown();

    const std::filesystem::path resolvedDir =
        shadersDir.empty() ? ResolveDefaultShadersDirectory() : shadersDir;
    if (resolvedDir.empty())
    {
        m_LastError = "Could not locate Intertidal WGSL shaders directory.";
        if (outError)
            *outError = m_LastError;
        return false;
    }

    m_Gpu = std::make_unique<IntertidalGpu>();
    if (!m_Gpu->Initialize(resolvedDir, outError))
    {
        m_LastError = outError ? *outError : "Failed to initialize Intertidal WebGPU device.";
        Shutdown();
        return false;
    }

    m_Rock = std::make_unique<IntertidalRockVolume>(*m_Gpu);
    m_Renderer = std::make_unique<IntertidalRenderer>(*m_Gpu);

    if (!m_Rock->Compile(outError) ||
        !m_Renderer->CompileCore(outError) ||
        !m_Renderer->CompileWhitewater(outError) ||
        !IntertidalSim::CompileCore(*m_Gpu, m_CoreKernels, outError))
    {
        m_LastError = outError ? *outError : "Failed to compile Intertidal pipelines.";
        Shutdown();
        return false;
    }

    m_Renderer->SetMode(m_Mode);
    m_Renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
    m_Renderer->SetViewMode(m_ViewMode);
    m_Renderer->SetSplit(m_Split);

    if (!RebuildSim(quality, solver, false, outError))
    {
        m_LastError = outError ? *outError : "Failed to build Intertidal simulation.";
        Shutdown();
        return false;
    }

    m_Ready = true;
    return true;
#endif
}

void IntertidalSession::Shutdown()
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    m_Sim.reset();
    m_CoreKernels.Kernels.clear();
    m_SolverKernels.clear();
    m_WhitewaterKernels.clear();
    m_ViewRenderers.clear();
    m_Renderer.reset();
    m_Rock.reset();
    m_Gpu.reset();
#endif
    m_Ready = false;
    m_SurfaceBuilt = false;
    m_PendingTime = 0.0f;
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
bool IntertidalSession::EnsureSolverKernels(IntertidalSolver solver, std::string* outError)
{
    const int key = static_cast<int>(solver);
    if (m_SolverKernels.find(key) != m_SolverKernels.end())
        return true;
    IntertidalKernelSet set;
    if (!IntertidalSim::CompileSolver(*m_Gpu, solver, set, outError))
        return false;
    m_SolverKernels.emplace(key, std::move(set));
    return true;
}

bool IntertidalSession::EnsureWhitewaterKernels(IntertidalSolver solver, std::string* outError)
{
    const int key = static_cast<int>(solver);
    if (m_WhitewaterKernels.find(key) != m_WhitewaterKernels.end())
        return true;
    IntertidalKernelSet set;
    if (!IntertidalSim::CompileWhitewater(*m_Gpu, solver, set, outError))
        return false;
    m_WhitewaterKernels.emplace(key, std::move(set));
    return true;
}

bool IntertidalSession::RebuildSim(IntertidalQuality quality, IntertidalSolver solver, bool doWarmup,
                                   std::string* outError)
{
    if (!m_Gpu || !m_Rock || !m_Renderer)
        return false;

    const auto& spec = GetQualitySpec(quality);
    const bool usesSceneSdf = (m_Mode != IntertidalMode::BasaltCove);
    if (usesSceneSdf)
    {
        if (!m_Rock->BakeScene(spec.RockVoxel, m_LastSceneSdf, outError))
            return false;
        m_LastSceneSdfHash = m_LastSceneSdf.ContentHash;
        m_HasSceneSdfHash = true;
    }
    else
    {
        if (!m_Rock->Bake(spec.RockVoxel, nullptr, outError))
            return false;
    }
    if (!EnsureSolverKernels(solver, outError))
        return false;
    if (!EnsureWhitewaterKernels(solver, outError))
        return false;

    m_Sim.reset();
    m_Gpu->Poll(true);

    m_Sim = IntertidalSim::Create(*m_Gpu,
                                  &m_CoreKernels,
                                  &m_SolverKernels.at(static_cast<int>(solver)),
                                  &m_WhitewaterKernels.at(static_cast<int>(solver)),
                                  quality,
                                  solver,
                                  m_Rock->Texture(),
                                  m_Renderer->LinearSampler(),
                                  m_Settings,
                                  outError,
                                  usesSceneSdf);
    if (!m_Sim)
        return false;
    m_Sim->SetWaveOriginOffset(m_PocketOffsetX, m_PocketOffsetY);

    m_Quality = quality;
    m_Solver = solver;
    m_SurfaceBuilt = false;
    m_PendingTime = 0.0f;
    m_Pace.Reset();
    m_Renderer->ResetRockHistory();
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->ResetRockHistory();
        slot.HasPrevCamera = false;
    }

    if (doWarmup)
        Warmup(kWarmupSeconds);
    return true;
}
#endif

bool IntertidalSession::SetMode(IntertidalMode mode, std::string* outError)
{
    if (m_Mode == mode && m_Ready)
        return true;
    m_Mode = mode;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Renderer)
        m_Renderer->SetMode(m_Mode);
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->SetMode(m_Mode);
    }
    if (!m_Ready)
        return true;
    m_HasSceneSdfHash = false;
    return RebuildSim(m_Quality, m_Solver, true, outError);
#else
    (void)outError;
    return false;
#endif
}

void IntertidalSession::SetIntersectionLook(float boundaryFeather,
                                            bool includeFoamOnObstacles,
                                            bool roundedFeather) noexcept
{
    m_BoundaryFeather = std::clamp(boundaryFeather, 0.01f, 0.8f);
    m_IncludeFoamOnObstacles = includeFoamOnObstacles;
    m_RoundedFeather = roundedFeather;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Renderer)
        m_Renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
    }
#endif
}

bool IntertidalSession::UpdateSceneObstacles(const IntertidalSceneSdfInput& input, std::string* outError)
{
    m_LastSceneSdf = input;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Rock || !m_Sim || !m_Renderer || m_Mode == IntertidalMode::BasaltCove)
        return true;
    if (m_HasSceneSdfHash && input.ContentHash == m_LastSceneSdfHash)
        return true;

    const auto& spec = GetQualitySpec(m_Quality);
    if (!m_Rock->BakeScene(spec.RockVoxel, input, outError))
        return false;
    m_Sim->ReadRock(m_Rock->Texture(), m_Renderer->LinearSampler());
    m_Renderer->ResetRockHistory();
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->ResetRockHistory();
    }
    m_LastSceneSdfHash = input.ContentHash;
    m_HasSceneSdfHash = true;
    return true;
#else
    (void)outError;
    return false;
#endif
}

void IntertidalSession::ShiftPocketOrigin(float dxI, float dyI)
{
    m_PocketOffsetX += dxI;
    m_PocketOffsetY += dyI;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Sim)
        return;
    m_Sim->SetWaveOriginOffset(m_PocketOffsetX, m_PocketOffsetY);
    if (std::abs(dxI) > 0.65f || std::abs(dyI) > 0.65f)
    {
        m_Sim->Reset();
        for (int i = 0; i < 4; ++i)
            m_Sim->Step();
    }
    else
    {
        m_Sim->ShiftParticles(dxI, dyI);
    }
    m_SurfaceBuilt = false;
#else
    (void)dxI;
    (void)dyI;
#endif
}

bool IntertidalSession::SetQuality(IntertidalQuality quality, std::string* outError)
{
    if (m_Quality == quality && m_Ready)
        return true;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready)
    {
        m_Quality = quality;
        return true;
    }
    return RebuildSim(quality, m_Solver, true, outError);
#else
    (void)outError;
    m_Quality = quality;
    return false;
#endif
}

bool IntertidalSession::SetSolver(IntertidalSolver solver, std::string* outError)
{
    if (m_Solver == solver && m_Ready)
        return true;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready)
    {
        m_Solver = solver;
        return true;
    }
    return RebuildSim(m_Quality, solver, true, outError);
#else
    (void)outError;
    m_Solver = solver;
    return false;
#endif
}

void IntertidalSession::SetViewMode(IntertidalViewMode mode) noexcept
{
    m_ViewMode = mode;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Renderer)
        m_Renderer->SetViewMode(mode);
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->SetViewMode(mode);
    }
#endif
}

void IntertidalSession::SetSplit(float fraction) noexcept
{
    m_Split = std::clamp(fraction, 0.0f, 1.0f);
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Renderer)
        m_Renderer->SetSplit(m_Split);
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->SetSplit(m_Split);
    }
#endif
}

void IntertidalSession::SetDayCycle(bool enabled) noexcept
{
    m_DayCycle = enabled;
    if (enabled)
        m_TimeOfDay = DayOf(m_Settings.LightDirectionDeg);
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Renderer)
        m_Renderer->SetDrifting(enabled);
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->SetDrifting(enabled);
    }
#endif
}

void IntertidalSession::SetSettings(const IntertidalSettings& settings) noexcept
{
    m_Settings = settings;
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Sim)
        m_Sim->UpdateSettings(m_Settings);
#endif
}

float IntertidalSession::SimTime() const noexcept
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    return m_Sim ? m_Sim->Time() : 0.0f;
#else
    return 0.0f;
#endif
}

std::uint32_t IntertidalSession::StepCount() const noexcept
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    return m_Sim ? m_Sim->Steps() : 0u;
#else
    return 0u;
#endif
}

void IntertidalSession::Restart(bool warmup)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Sim || !m_Renderer)
        return;
    m_Sim->Reset();
    m_SurfaceBuilt = false;
    m_PendingTime = 0.0f;
    m_Renderer->ResetRockHistory();
    for (auto& [key, slot] : m_ViewRenderers)
    {
        if (slot.Renderer)
            slot.Renderer->ResetRockHistory();
        slot.HasPrevCamera = false;
    }
    if (warmup)
        Warmup(kWarmupSeconds);
#else
    (void)warmup;
#endif
}

void IntertidalSession::Warmup(float simulatedSeconds)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Sim || !m_Gpu)
        return;
    const auto targetSteps =
        static_cast<std::uint32_t>(std::lround(std::max(0.0f, simulatedSeconds) / m_Sim->QualitySpec().Dt));
    std::uint32_t batch = 0u;
    while (m_Sim->Steps() < targetSteps)
    {
        m_Sim->Step();
        if (++batch >= kWarmupBatch)
        {
            batch = 0u;
            m_Gpu->Poll(true);
        }
    }
    m_Gpu->Poll(true);
    m_SurfaceBuilt = false;
#else
    (void)simulatedSeconds;
#endif
}

void IntertidalSession::StepOnce()
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Sim)
        return;
    m_Sim->Step();
    m_SurfaceBuilt = false;
#endif
}

void IntertidalSession::SetStir(const Mathematics::Vector3& position,
                                const Mathematics::Vector3& velocity,
                                float strength,
                                float radius) noexcept
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Sim)
        m_Sim->SetStir(IntertidalStirState{position, velocity, strength, radius});
#else
    (void)position;
    (void)velocity;
    (void)strength;
    (void)radius;
#endif
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
std::uint32_t IntertidalSession::AdvanceSimulation(float clampedDt)
{
    if (m_DayCycle && !m_Paused)
    {
        m_TimeOfDay = std::fmod(m_TimeOfDay + clampedDt / kDayLengthSeconds, 1.0f);
        const SunAngles sun = SunAt(m_TimeOfDay);
        m_Settings.LightDirectionDeg = sun.DirectionDeg;
        m_Settings.LightHeightDeg = sun.HeightDeg;
    }

    m_Sim->UpdateSettings(m_Settings);

    std::uint32_t stepsToRun = 0u;
    if (!m_Paused)
    {
        m_PendingTime += clampedDt * m_Speed * m_Pace.TimeScale();
        const float stepDt = m_Sim->QualitySpec().Dt;
        const auto due = static_cast<std::uint32_t>(std::floor(m_PendingTime / stepDt));
        stepsToRun = std::min(due, kMaxStepsPerFrame);
        m_PendingTime -= static_cast<float>(stepsToRun) * stepDt;
        if (due > kMaxStepsPerFrame)
            m_PendingTime = 0.0f;
    }

    for (std::uint32_t i = 0; i < stepsToRun; ++i)
        m_Sim->Step();

    if (stepsToRun > 0u)
        m_SurfaceBuilt = false;
    return stepsToRun;
}
#endif

void IntertidalSession::StepSimulation(float dtSeconds)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Sim || !m_Gpu)
        return;
    const float clampedDt = std::clamp(dtSeconds, 0.0f, 0.1f);
    AdvanceSimulation(clampedDt);
#else
    (void)dtSeconds;
#endif
}

bool IntertidalSession::RenderViewHdrAndDepth(std::uint64_t viewKey,
                                              const IntertidalCamera& viewCamera,
                                              std::uint32_t width,
                                              std::uint32_t height,
                                              std::vector<std::uint8_t>& outHdrRgba16f,
                                              std::vector<std::uint8_t>& outDepthR32f)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Sim || !m_Rock || !m_Gpu)
        return false;

    auto& slot = m_ViewRenderers[viewKey];
    if (!slot.Renderer)
    {
        auto renderer = std::make_unique<IntertidalRenderer>(*m_Gpu);
        std::string err;
        if (!renderer->CompileCore(&err) || !renderer->CompileWhitewater(&err))
        {
            m_LastError = err;
            return false;
        }
        renderer->SetMode(m_Mode);
        renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
        renderer->SetViewMode(m_ViewMode);
        renderer->SetSplit(m_Split);
        renderer->SetDrifting(m_DayCycle);
        slot.Renderer = std::move(renderer);
    }

    const std::uint32_t renderW = std::max(16u, width);
    const std::uint32_t renderH = std::max(16u, height);
    slot.Renderer->Resize(renderW, renderH);
    slot.Renderer->SetMode(m_Mode);
    slot.Renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
    slot.Renderer->SetViewMode(m_ViewMode);
    slot.Renderer->SetSplit(m_Split);
    slot.Renderer->SetDrifting(m_DayCycle);
    slot.Renderer->SetTileSaving(m_Pace.TileSaving());

    auto movedDist = [](const Mathematics::Vector3& a, const Mathematics::Vector3& b) {
        return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z);
    };
    const bool moved = !slot.HasPrevCamera ||
                       movedDist(slot.PrevEye, viewCamera.Eye()) > 1e-4f ||
                       movedDist(slot.PrevForward, viewCamera.Forward()) > 1e-4f ||
                       movedDist(slot.PrevRight, viewCamera.Right()) > 1e-4f ||
                       movedDist(slot.PrevUp, viewCamera.Up()) > 1e-4f ||
                       std::abs(slot.PrevFovRad - viewCamera.FovRad()) > 1e-4f;
    slot.HasPrevCamera = true;
    slot.PrevEye = viewCamera.Eye();
    slot.PrevForward = viewCamera.Forward();
    slot.PrevRight = viewCamera.Right();
    slot.PrevUp = viewCamera.Up();
    slot.PrevFovRad = viewCamera.FovRad();

    m_Sim->UpdateSettings(m_Settings);
    WGPUCommandEncoder enc = m_Gpu->CreateCommandEncoder("IntertidalSceneView");
    if (!m_SurfaceBuilt)
    {
        m_Sim->BuildSurface(enc);
        m_SurfaceBuilt = true;
    }
    slot.Renderer->RenderFrame(enc, *m_Sim, *m_Rock, viewCamera, m_Settings, moved);
    m_Gpu->Submit(enc);

    return m_Gpu->ReadbackTexturesHdrAndDepth(slot.Renderer->HdrTexture(), outHdrRgba16f,
                                               slot.Renderer->DistanceTexture(), outDepthR32f);
#else
    (void)viewKey;
    (void)viewCamera;
    (void)width;
    (void)height;
    (void)outHdrRgba16f;
    (void)outDepthR32f;
    return false;
#endif
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
bool IntertidalSession::RenderViewGpuOnly(std::uint64_t viewKey,
                                          const IntertidalCamera& viewCamera,
                                          std::uint32_t width,
                                          std::uint32_t height,
                                          GpuNativeMetalTextureInfo& outHdrInfo,
                                          GpuNativeMetalTextureInfo& outDepthInfo)
{
    if (!m_Ready || !m_Sim || !m_Rock || !m_Gpu)
        return false;

    auto& slot = m_ViewRenderers[viewKey];
    if (!slot.Renderer)
    {
        auto renderer = std::make_unique<IntertidalRenderer>(*m_Gpu);
        std::string err;
        if (!renderer->CompileCore(&err) || !renderer->CompileWhitewater(&err))
        {
            m_LastError = err;
            return false;
        }
        renderer->SetMode(m_Mode);
        renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
        renderer->SetViewMode(m_ViewMode);
        renderer->SetSplit(m_Split);
        renderer->SetDrifting(m_DayCycle);
        slot.Renderer = std::move(renderer);
    }

    const std::uint32_t renderW = std::max(16u, width);
    const std::uint32_t renderH = std::max(16u, height);
    slot.Renderer->Resize(renderW, renderH);
    slot.Renderer->SetMode(m_Mode);
    slot.Renderer->SetIntersectionLook(m_BoundaryFeather, m_IncludeFoamOnObstacles, m_RoundedFeather);
    slot.Renderer->SetViewMode(m_ViewMode);
    slot.Renderer->SetSplit(m_Split);
    slot.Renderer->SetDrifting(m_DayCycle);
    slot.Renderer->SetTileSaving(m_Pace.TileSaving());

    auto movedDist = [](const Mathematics::Vector3& a, const Mathematics::Vector3& b) {
        return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z);
    };
    const bool moved = !slot.HasPrevCamera ||
                       movedDist(slot.PrevEye, viewCamera.Eye()) > 1e-4f ||
                       movedDist(slot.PrevForward, viewCamera.Forward()) > 1e-4f ||
                       movedDist(slot.PrevRight, viewCamera.Right()) > 1e-4f ||
                       movedDist(slot.PrevUp, viewCamera.Up()) > 1e-4f ||
                       std::abs(slot.PrevFovRad - viewCamera.FovRad()) > 1e-4f;
    slot.HasPrevCamera = true;
    slot.PrevEye = viewCamera.Eye();
    slot.PrevForward = viewCamera.Forward();
    slot.PrevRight = viewCamera.Right();
    slot.PrevUp = viewCamera.Up();
    slot.PrevFovRad = viewCamera.FovRad();

    m_Sim->UpdateSettings(m_Settings);
    WGPUCommandEncoder enc = m_Gpu->CreateCommandEncoder("IntertidalSceneViewGpuOnly");
    if (!m_SurfaceBuilt)
    {
        m_Sim->BuildSurface(enc);
        m_SurfaceBuilt = true;
    }
    slot.Renderer->RenderFrame(enc, *m_Sim, *m_Rock, viewCamera, m_Settings, moved);
    m_Gpu->Submit(enc);

    if (!m_Gpu->TryGetNativeMetalTextureInfo(slot.Renderer->HdrTexture(), outHdrInfo) ||
        !m_Gpu->TryGetNativeMetalTextureInfo(slot.Renderer->DistanceTexture(), outDepthInfo))
    {
        return false;
    }

    if (outHdrInfo.NativeQueue == nullptr)
        m_Gpu->WaitForLastSubmission();
    else
        m_Gpu->Poll(false);
    return true;
}
#endif

void IntertidalSession::ReleaseViewRenderer(std::uint64_t viewKey)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    m_ViewRenderers.erase(viewKey);
#else
    (void)viewKey;
#endif
}

void IntertidalSession::Tick(float dtSeconds, std::uint32_t viewportWidth, std::uint32_t viewportHeight)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Sim || !m_Renderer || !m_Rock || !m_Gpu)
        return;

    const float clampedDt = std::clamp(dtSeconds, 0.0f, 0.1f);
    const bool cameraMoved = m_Camera.Update(clampedDt);
    AdvanceSimulation(clampedDt);

    const float scale = (m_ResolutionScale > 0.0f) ? m_ResolutionScale : m_Pace.Scale();
    const auto renderW =
        std::max(16u, static_cast<std::uint32_t>(std::lround(static_cast<float>(viewportWidth) * scale)));
    const auto renderH =
        std::max(16u, static_cast<std::uint32_t>(std::lround(static_cast<float>(viewportHeight) * scale)));
    m_Renderer->Resize(renderW, renderH);
    m_Renderer->SetTileSaving(m_Pace.TileSaving());

    WGPUCommandEncoder enc = m_Gpu->CreateCommandEncoder("IntertidalFrame");
    if (!m_SurfaceBuilt)
    {
        m_Sim->BuildSurface(enc);
        m_SurfaceBuilt = true;
    }
    m_Renderer->RenderFrame(enc, *m_Sim, *m_Rock, m_Camera, m_Settings, cameraMoved);
    m_Gpu->Submit(enc);
#else
    (void)dtSeconds;
    (void)viewportWidth;
    (void)viewportHeight;
#endif
}

void IntertidalSession::RenderOnly(std::uint32_t width, std::uint32_t height)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Sim || !m_Renderer || !m_Rock || !m_Gpu)
        return;

    m_Sim->UpdateSettings(m_Settings);
    m_Renderer->Resize(std::max(16u, width), std::max(16u, height));

    WGPUCommandEncoder enc = m_Gpu->CreateCommandEncoder("IntertidalRenderOnly");
    if (!m_SurfaceBuilt)
    {
        m_Sim->BuildSurface(enc);
        m_SurfaceBuilt = true;
    }
    m_Renderer->RenderFrame(enc, *m_Sim, *m_Rock, m_Camera, m_Settings, false);
    m_Gpu->Submit(enc);
#else
    (void)width;
    (void)height;
#endif
}

bool IntertidalSession::ReadbackFrameRgba8(std::vector<std::uint8_t>& outPixels,
                                           std::uint32_t& outWidth, std::uint32_t& outHeight)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Gpu || !m_Renderer || !m_Renderer->OutputTexture().Handle)
        return false;
    outWidth = m_Renderer->Width();
    outHeight = m_Renderer->Height();
    return m_Gpu->ReadbackTextureRgba8(m_Renderer->OutputTexture(), outPixels);
#else
    (void)outPixels;
    (void)outWidth;
    (void)outHeight;
    return false;
#endif
}

bool IntertidalSession::EnqueueFrameReadback()
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Gpu || !m_Renderer || !m_Renderer->OutputTexture().Handle)
        return false;
    return m_Gpu->EnqueueAsyncReadback(m_Renderer->OutputTexture());
#else
    return false;
#endif
}

bool IntertidalSession::TryConsumeFrameReadback(std::vector<std::uint8_t>& outPixels,
                                                std::uint32_t& outWidth, std::uint32_t& outHeight)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Gpu)
        return false;
    return m_Gpu->TryConsumeAsyncReadback(outPixels, outWidth, outHeight);
#else
    (void)outPixels;
    (void)outWidth;
    (void)outHeight;
    return false;
#endif
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
bool IntertidalSession::TryGetNativeMetalTextureInfo(GpuNativeMetalTextureInfo& outInfo)
{
    if (!m_Gpu || !m_Renderer)
        return false;
    return m_Gpu->TryGetNativeMetalTextureInfo(m_Renderer->OutputTexture(), outInfo);
}

void IntertidalSession::WaitForGpu()
{
    if (m_Gpu)
        m_Gpu->WaitForLastSubmission();
}

std::vector<std::string> IntertidalSession::DrainGpuErrors()
{
    return m_Gpu ? m_Gpu->DrainErrors() : std::vector<std::string>{};
}

bool IntertidalSession::ReadDiagnostics(float& outWaterLevel, float& outLift, std::int32_t& outFreeSlots,
                                        std::uint32_t& outMaxParticles) const
{
    return m_Sim ? m_Sim->ReadDiagnostics(outWaterLevel, outLift, outFreeSlots, outMaxParticles) : false;
}
#endif

} // namespace GameEngine::Intertidal
