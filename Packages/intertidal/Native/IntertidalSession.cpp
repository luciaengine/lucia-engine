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
    if (!m_Rock->Bake(spec.RockVoxel, nullptr, outError))
        return false;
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
                                  outError);
    if (!m_Sim)
        return false;

    m_Quality = quality;
    m_Solver = solver;
    m_SurfaceBuilt = false;
    m_PendingTime = 0.0f;
    m_Pace.Reset();
    m_Renderer->ResetRockHistory();

    if (doWarmup)
        Warmup(kWarmupSeconds);
    return true;
}
#endif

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
#endif
}

void IntertidalSession::SetSplit(float fraction) noexcept
{
    m_Split = std::clamp(fraction, 0.0f, 1.0f);
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Renderer)
        m_Renderer->SetSplit(m_Split);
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
                                float strength) noexcept
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (m_Sim)
        m_Sim->SetStir(IntertidalStirState{position, velocity, strength});
#else
    (void)position;
    (void)velocity;
    (void)strength;
#endif
}

void IntertidalSession::Tick(float dtSeconds, std::uint32_t viewportWidth, std::uint32_t viewportHeight)
{
#if defined(GE_INTERTIDAL_HAS_WGPU)
    if (!m_Ready || !m_Sim || !m_Renderer || !m_Rock || !m_Gpu)
        return;

    const float clampedDt = std::clamp(dtSeconds, 0.0f, 0.1f);
    const bool cameraMoved = m_Camera.Update(clampedDt);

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

    const float scale = (m_ResolutionScale > 0.0f) ? m_ResolutionScale : m_Pace.Scale();
    const auto renderW =
        std::max(16u, static_cast<std::uint32_t>(std::lround(static_cast<float>(viewportWidth) * scale)));
    const auto renderH =
        std::max(16u, static_cast<std::uint32_t>(std::lround(static_cast<float>(viewportHeight) * scale)));
    m_Renderer->Resize(renderW, renderH);
    m_Renderer->SetTileSaving(m_Pace.TileSaving());

    WGPUCommandEncoder enc = m_Gpu->CreateCommandEncoder("IntertidalFrame");
    if (stepsToRun > 0u || !m_SurfaceBuilt)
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

std::vector<std::string> IntertidalSession::DrainGpuErrors()
{
    return m_Gpu ? m_Gpu->DrainErrors() : std::vector<std::string>{};
}
#endif

} // namespace GameEngine::Intertidal
