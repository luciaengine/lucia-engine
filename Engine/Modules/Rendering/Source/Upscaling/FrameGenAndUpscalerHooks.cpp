#include "Rendering/Upscaling/FrameGenAndUpscalerHooks.h"

#include "Rendering/Passes/NextGenRenderOptions.h"

#include <cmath>
#include <numbers>

namespace GameEngine
{
namespace Rendering
{
namespace
{

constexpr std::array<TemporalUpscalerBackend, 4> kUpscalerFallbackOrder = {
    TemporalUpscalerBackend::Fsr,
    TemporalUpscalerBackend::MetalFx,
    TemporalUpscalerBackend::Xess,
    TemporalUpscalerBackend::BuiltInTaa,
};

constexpr std::array<FrameGenerationBackend, 3> kFrameGenFallbackOrder = {
    FrameGenerationBackend::FsrFrameGen,
    FrameGenerationBackend::MetalFxFrameGen,
    FrameGenerationBackend::None,
};

bool IsValidUpscalerIndex(TemporalUpscalerBackend backend)
{
    return static_cast<size_t>(backend) < kTemporalUpscalerBackendCount;
}

bool IsValidFrameGenIndex(FrameGenerationBackend backend)
{
    return static_cast<size_t>(backend) < kFrameGenerationBackendCount;
}

HookValidationResult Fail(std::string_view reason)
{
    return {false, std::string(reason)};
}

HookValidationResult ValidateCommonCameraAndMotion(float jitterX,
                                                   float jitterY,
                                                   float motionScaleX,
                                                   float motionScaleY,
                                                   float nearMeters,
                                                   float farMeters,
                                                   float verticalFovRadians)
{
    if (!std::isfinite(jitterX) || !std::isfinite(jitterY))
    {
        return Fail("Jitter offset must be finite");
    }
    if (!std::isfinite(motionScaleX) || !std::isfinite(motionScaleY))
    {
        return Fail("Motion vector scale must be finite");
    }
    if (!std::isfinite(nearMeters) || !(nearMeters > 0.0f))
    {
        return Fail("Camera near plane must be finite and greater than zero");
    }
    if (!std::isfinite(farMeters) || !(farMeters > nearMeters))
    {
        return Fail("Camera far plane must be finite and greater than near plane");
    }
    if (!std::isfinite(verticalFovRadians) || !(verticalFovRadians > 0.0f) ||
        !(verticalFovRadians < std::numbers::pi_v<float>))
    {
        return Fail("Vertical FOV must be finite and within (0, pi) radians");
    }
    return {true, {}};
}

TemporalUpscalerProviderCapabilities DefaultBuiltInTaaCapabilities()
{
    TemporalUpscalerProviderCapabilities caps{};
    caps.Backend = TemporalUpscalerBackend::BuiltInTaa;
    caps.Available = true;
    caps.SupportsHdr = true;
    caps.SupportsReactiveMask = false;
    caps.SupportsAutoExposure = false;
    caps.RequiresPreparedDepth = false;
    caps.MinScaleRatio = 0.5f;
    caps.MaxScaleRatio = 1.0f;
    caps.ProviderName = "BuiltInTaa";
    return caps;
}

} // namespace

std::string_view ToString(TemporalUpscalerBackend backend)
{
    switch (backend)
    {
    case TemporalUpscalerBackend::BuiltInTaa: return "BuiltInTaa";
    case TemporalUpscalerBackend::Fsr:        return "Fsr";
    case TemporalUpscalerBackend::Xess:       return "Xess";
    case TemporalUpscalerBackend::MetalFx:    return "MetalFx";
    }
    return "BuiltInTaa";
}

std::string_view ToString(FrameGenerationBackend backend)
{
    switch (backend)
    {
    case FrameGenerationBackend::None:            return "None";
    case FrameGenerationBackend::FsrFrameGen:     return "FsrFrameGen";
    case FrameGenerationBackend::MetalFxFrameGen: return "MetalFxFrameGen";
    }
    return "None";
}

FrameGenerationBackend FromFrameGenerationMode(Passes::FrameGenerationMode mode)
{
    switch (mode)
    {
    case Passes::FrameGenerationMode::MetalFX: return FrameGenerationBackend::MetalFxFrameGen;
    case Passes::FrameGenerationMode::Off:     return FrameGenerationBackend::None;
    }
    return FrameGenerationBackend::None;
}

UpscalerFrameValidationInput MakeUpscalerValidationInput(const TemporalUpscalerDesc& desc,
                                                         const TemporalUpscalerFrame& frame)
{
    UpscalerFrameValidationInput input{};
    input.RenderWidth = desc.InputWidth;
    input.RenderHeight = desc.InputHeight;
    input.OutputWidth = desc.OutputWidth;
    input.OutputHeight = desc.OutputHeight;
    input.HasColor = frame.Color.IsValid();
    input.HasDepth = frame.Depth.IsValid();
    input.HasMotionVectors = frame.Motion.IsValid();
    input.HasOutput = frame.Output.IsValid();
    input.HasReactiveMask = frame.ReactiveMask.IsValid();
    input.JitterX = frame.JitterX;
    input.JitterY = frame.JitterY;
    input.MotionVectorScaleX = frame.MotionScaleX;
    input.MotionVectorScaleY = frame.MotionScaleY;
    input.PreExposure = frame.PreExposure;
    input.FrameTimeMs = frame.FrameTimeMilliseconds;
    input.CameraNearMeters = frame.CameraNearMeters;
    input.CameraFarMeters = frame.CameraFarMeters;
    input.VerticalFovRadians = frame.VerticalFovRadians;
    return input;
}

FrameGenFrameValidationInput MakeFrameGenValidationInput(const FrameInterpolatorDesc& desc,
                                                         const FrameInterpolatorFrame& frame,
                                                         bool hasHudlessColor,
                                                         bool requireHudlessColor)
{
    FrameGenFrameValidationInput input{};
    input.OutputWidth = desc.OutputWidth;
    input.OutputHeight = desc.OutputHeight;
    input.HasCurrentColor = frame.Color.IsValid();
    input.HasPreviousColor = frame.PrevColor.IsValid();
    input.HasDepth = frame.Depth.IsValid();
    input.HasMotionVectors = frame.Motion.IsValid();
    input.HasOutput = frame.Output.IsValid();
    input.HasHudlessColor = hasHudlessColor;
    input.RequireHudlessColor = requireHudlessColor;
    input.JitterX = frame.JitterX;
    input.JitterY = frame.JitterY;
    input.MotionVectorScaleX = frame.MotionScaleX;
    input.MotionVectorScaleY = frame.MotionScaleY;
    input.DeltaTimeSeconds = frame.DeltaTime;
    input.CameraNearMeters = frame.NearPlane;
    input.CameraFarMeters = frame.FarPlane;
    input.VerticalFovRadians = frame.FieldOfViewRadians;
    return input;
}

HookValidationResult ValidateTemporalUpscalerInputs(const UpscalerFrameValidationInput& input)
{
    if (input.RenderWidth == 0u || input.RenderHeight == 0u ||
        input.OutputWidth == 0u || input.OutputHeight == 0u)
    {
        return Fail("Render and output extents must be non-zero");
    }
    if (input.RenderWidth > input.OutputWidth || input.RenderHeight > input.OutputHeight)
    {
        return Fail("Render extent must not exceed output extent");
    }
    if (!input.HasColor)
    {
        return Fail("Missing color input texture");
    }
    if (!input.HasDepth)
    {
        return Fail("Missing depth input texture");
    }
    if (!input.HasMotionVectors)
    {
        return Fail("Missing motion vector input texture");
    }
    if (!input.HasOutput)
    {
        return Fail("Missing output texture");
    }
    if (!std::isfinite(input.PreExposure) || !(input.PreExposure > 0.0f))
    {
        return Fail("PreExposure must be finite and greater than zero");
    }
    if (!std::isfinite(input.FrameTimeMs) || input.FrameTimeMs < 0.0f)
    {
        return Fail("FrameTimeMs must be finite and non-negative");
    }
    return ValidateCommonCameraAndMotion(input.JitterX, input.JitterY,
                                         input.MotionVectorScaleX, input.MotionVectorScaleY,
                                         input.CameraNearMeters, input.CameraFarMeters,
                                         input.VerticalFovRadians);
}

HookValidationResult ValidateFrameGenerationInputs(const FrameGenFrameValidationInput& input)
{
    if (input.OutputWidth == 0u || input.OutputHeight == 0u)
    {
        return Fail("Frame-generation output extent must be non-zero");
    }
    if (!input.HasCurrentColor)
    {
        return Fail("Missing current color input texture");
    }
    if (!input.HasPreviousColor)
    {
        return Fail("Missing previous color input texture");
    }
    if (!input.HasDepth)
    {
        return Fail("Missing depth input texture");
    }
    if (!input.HasMotionVectors)
    {
        return Fail("Missing motion vector input texture");
    }
    if (!input.HasOutput)
    {
        return Fail("Missing output texture");
    }
    if (input.RequireHudlessColor && !input.HasHudlessColor)
    {
        return Fail("Missing required HUDless color input texture");
    }
    if (!std::isfinite(input.DeltaTimeSeconds) || !(input.DeltaTimeSeconds > 0.0f))
    {
        return Fail("DeltaTimeSeconds must be finite and greater than zero");
    }
    return ValidateCommonCameraAndMotion(input.JitterX, input.JitterY,
                                         input.MotionVectorScaleX, input.MotionVectorScaleY,
                                         input.CameraNearMeters, input.CameraFarMeters,
                                         input.VerticalFovRadians);
}

void UpscalingProviderRegistry::RegisterUpscalerProvider(std::shared_ptr<ITemporalUpscalerProvider> provider)
{
    if (!provider)
    {
        return;
    }
    const TemporalUpscalerBackend backend = provider->GetBackend();
    if (!IsValidUpscalerIndex(backend))
    {
        return;
    }
    std::lock_guard lock(m_Mutex);
    m_Upscalers[static_cast<size_t>(backend)] = std::move(provider);
}

void UpscalingProviderRegistry::UnregisterUpscalerProvider(TemporalUpscalerBackend backend)
{
    if (!IsValidUpscalerIndex(backend))
    {
        return;
    }
    std::lock_guard lock(m_Mutex);
    m_Upscalers[static_cast<size_t>(backend)].reset();
}

void UpscalingProviderRegistry::RegisterFrameGenProvider(std::shared_ptr<IFrameGenerationProvider> provider)
{
    if (!provider)
    {
        return;
    }
    const FrameGenerationBackend backend = provider->GetBackend();
    if (!IsValidFrameGenIndex(backend))
    {
        return;
    }
    std::lock_guard lock(m_Mutex);
    m_FrameGenerators[static_cast<size_t>(backend)] = std::move(provider);
}

void UpscalingProviderRegistry::UnregisterFrameGenProvider(FrameGenerationBackend backend)
{
    if (!IsValidFrameGenIndex(backend))
    {
        return;
    }
    std::lock_guard lock(m_Mutex);
    m_FrameGenerators[static_cast<size_t>(backend)].reset();
}

void UpscalingProviderRegistry::Clear()
{
    std::lock_guard lock(m_Mutex);
    m_Upscalers.fill(nullptr);
    m_FrameGenerators.fill(nullptr);
}

std::shared_ptr<ITemporalUpscalerProvider> UpscalingProviderRegistry::GetUpscalerProvider(
    TemporalUpscalerBackend backend) const
{
    if (!IsValidUpscalerIndex(backend))
    {
        return nullptr;
    }
    std::lock_guard lock(m_Mutex);
    return m_Upscalers[static_cast<size_t>(backend)];
}

std::shared_ptr<IFrameGenerationProvider> UpscalingProviderRegistry::GetFrameGenProvider(
    FrameGenerationBackend backend) const
{
    if (!IsValidFrameGenIndex(backend))
    {
        return nullptr;
    }
    std::lock_guard lock(m_Mutex);
    return m_FrameGenerators[static_cast<size_t>(backend)];
}

TemporalUpscalerProviderCapabilities UpscalingProviderRegistry::QueryUpscalerCapabilities(
    TemporalUpscalerBackend backend) const
{
    if (auto provider = GetUpscalerProvider(backend))
    {
        return provider->GetCapabilities();
    }
    if (backend == TemporalUpscalerBackend::BuiltInTaa)
    {
        return DefaultBuiltInTaaCapabilities();
    }
    TemporalUpscalerProviderCapabilities caps{};
    caps.Backend = backend;
    caps.Available = false;
    caps.ProviderName = std::string(ToString(backend));
    return caps;
}

FrameGenerationProviderCapabilities UpscalingProviderRegistry::QueryFrameGenCapabilities(
    FrameGenerationBackend backend) const
{
    if (auto provider = GetFrameGenProvider(backend))
    {
        return provider->GetCapabilities();
    }
    FrameGenerationProviderCapabilities caps{};
    caps.Backend = backend;
    caps.Available = false;
    caps.ProviderName = std::string(ToString(backend));
    return caps;
}

std::vector<TemporalUpscalerProviderCapabilities> UpscalingProviderRegistry::GetAllUpscalerCapabilities() const
{
    std::vector<TemporalUpscalerProviderCapabilities> result;
    result.reserve(kTemporalUpscalerBackendCount);
    for (size_t i = 0; i < kTemporalUpscalerBackendCount; ++i)
    {
        result.push_back(QueryUpscalerCapabilities(static_cast<TemporalUpscalerBackend>(i)));
    }
    return result;
}

std::vector<FrameGenerationProviderCapabilities> UpscalingProviderRegistry::GetAllFrameGenCapabilities() const
{
    std::vector<FrameGenerationProviderCapabilities> result;
    result.reserve(kFrameGenerationBackendCount);
    for (size_t i = 0; i < kFrameGenerationBackendCount; ++i)
    {
        result.push_back(QueryFrameGenCapabilities(static_cast<FrameGenerationBackend>(i)));
    }
    return result;
}

TemporalUpscalerBackend UpscalingProviderRegistry::ResolveTemporalUpscalerBackend(
    TemporalUpscalerBackend requested) const
{
    return SelectUpscalerProvider(requested).SelectedBackend;
}

UpscalerSelectionResult UpscalingProviderRegistry::SelectUpscalerProvider(
    TemporalUpscalerBackend requested) const
{
    if (requested == TemporalUpscalerBackend::BuiltInTaa)
    {
        auto builtIn = GetUpscalerProvider(TemporalUpscalerBackend::BuiltInTaa);
        return {TemporalUpscalerBackend::BuiltInTaa,
                (builtIn && builtIn->IsAvailable()) ? builtIn : nullptr};
    }

    if (IsValidUpscalerIndex(requested))
    {
        if (auto provider = GetUpscalerProvider(requested); provider && provider->IsAvailable())
        {
            return {requested, std::move(provider)};
        }
    }

    for (TemporalUpscalerBackend candidate : kUpscalerFallbackOrder)
    {
        if (candidate == requested)
        {
            continue;
        }
        if (candidate == TemporalUpscalerBackend::BuiltInTaa)
        {
            auto builtIn = GetUpscalerProvider(TemporalUpscalerBackend::BuiltInTaa);
            return {TemporalUpscalerBackend::BuiltInTaa,
                    (builtIn && builtIn->IsAvailable()) ? builtIn : nullptr};
        }
        if (auto provider = GetUpscalerProvider(candidate); provider && provider->IsAvailable())
        {
            return {candidate, std::move(provider)};
        }
    }

    return {TemporalUpscalerBackend::BuiltInTaa, nullptr};
}

FrameGenerationBackend UpscalingProviderRegistry::ResolveFrameGenerationBackend(
    FrameGenerationBackend requested) const
{
    return SelectFrameGenProvider(requested).SelectedBackend;
}

FrameGenSelectionResult UpscalingProviderRegistry::SelectFrameGenProvider(
    FrameGenerationBackend requested) const
{
    if (requested == FrameGenerationBackend::None)
    {
        return {FrameGenerationBackend::None, nullptr};
    }

    if (IsValidFrameGenIndex(requested))
    {
        if (auto provider = GetFrameGenProvider(requested); provider && provider->IsAvailable())
        {
            return {requested, std::move(provider)};
        }
    }

    for (FrameGenerationBackend candidate : kFrameGenFallbackOrder)
    {
        if (candidate == requested)
        {
            continue;
        }
        if (candidate == FrameGenerationBackend::None)
        {
            break;
        }
        if (auto provider = GetFrameGenProvider(candidate); provider && provider->IsAvailable())
        {
            return {candidate, std::move(provider)};
        }
    }

    return {FrameGenerationBackend::None, nullptr};
}

UpscalingProviderRegistry& GetDefaultUpscalingProviderRegistry()
{
    static UpscalingProviderRegistry s_Registry;
    return s_Registry;
}

} // namespace Rendering
} // namespace GameEngine
