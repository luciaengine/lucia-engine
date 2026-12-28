#pragma once

#include "Rendering/Core/FrameInterpolator.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
namespace Rendering
{
namespace Passes
{
enum class FrameGenerationMode : uint8_t;
}

/// Supported temporal upscaler provider identifiers.
enum class TemporalUpscalerBackend : uint8_t
{
    BuiltInTaa = 0,
    Fsr = 1,
    Xess = 2,
    MetalFx = 3
};

/// Supported frame-generation provider identifiers.
enum class FrameGenerationBackend : uint8_t
{
    None = 0,
    FsrFrameGen = 1,
    MetalFxFrameGen = 2
};

inline constexpr size_t kTemporalUpscalerBackendCount = 4u;
inline constexpr size_t kFrameGenerationBackendCount = 3u;

std::string_view ToString(TemporalUpscalerBackend backend);
std::string_view ToString(FrameGenerationBackend backend);

/// Maps the engine's NextGenRenderOptions frame-generation mode to the hook backend enum.
FrameGenerationBackend FromFrameGenerationMode(Passes::FrameGenerationMode mode);

/// Runtime capability report for a registered temporal upscaler provider.
struct TemporalUpscalerProviderCapabilities
{
    TemporalUpscalerBackend Backend = TemporalUpscalerBackend::BuiltInTaa;
    bool Available = false;
    bool SupportsHdr = true;
    bool SupportsReactiveMask = false;
    bool SupportsAutoExposure = false;
    bool RequiresPreparedDepth = false;
    float MinScaleRatio = 0.5f;
    float MaxScaleRatio = 1.0f;
    uint32_t MaxOutputWidth = 0;
    uint32_t MaxOutputHeight = 0;
    std::string ProviderName;
};

/// Runtime capability report for a registered frame-generation provider.
struct FrameGenerationProviderCapabilities
{
    FrameGenerationBackend Backend = FrameGenerationBackend::None;
    bool Available = false;
    bool SupportsHudlessInput = false;
    bool SupportsAsyncCompute = false;
    bool SupportsOwnedSwapchain = false;
    uint32_t MaxGeneratedFramesPerRealFrame = 0;
    std::string ProviderName;
};

/// Result of validating per-frame inputs before dispatching an upscaler or frame generator.
struct HookValidationResult
{
    bool Valid = false;
    std::string Reason;
};

/// Per-frame validation snapshot for external temporal upscalers.
struct UpscalerFrameValidationInput
{
    uint32_t RenderWidth = 0;
    uint32_t RenderHeight = 0;
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    bool HasColor = false;
    bool HasDepth = false;
    bool HasMotionVectors = false;
    bool HasOutput = false;
    bool HasReactiveMask = false;
    float JitterX = 0.0f;
    float JitterY = 0.0f;
    float MotionVectorScaleX = 1.0f;
    float MotionVectorScaleY = 1.0f;
    float PreExposure = 1.0f;
    float FrameTimeMs = 0.0f;
    float CameraNearMeters = 0.1f;
    float CameraFarMeters = 1000.0f;
    float VerticalFovRadians = 1.0f;
};

/// Per-frame validation snapshot for optical frame-generation providers.
struct FrameGenFrameValidationInput
{
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    bool HasCurrentColor = false;
    bool HasPreviousColor = false;
    bool HasDepth = false;
    bool HasMotionVectors = false;
    bool HasOutput = false;
    bool HasHudlessColor = false;
    bool RequireHudlessColor = false;
    float JitterX = 0.0f;
    float JitterY = 0.0f;
    float MotionVectorScaleX = 1.0f;
    float MotionVectorScaleY = 1.0f;
    float DeltaTimeSeconds = 1.0f / 60.0f;
    float CameraNearMeters = 0.1f;
    float CameraFarMeters = 1000.0f;
    float VerticalFovRadians = 1.0f;
};

/// Builds a validation input snapshot from Lucia's TemporalUpscaler descriptor and frame structs.
UpscalerFrameValidationInput MakeUpscalerValidationInput(const TemporalUpscalerDesc& desc,
                                                         const TemporalUpscalerFrame& frame);

/// Builds a validation input snapshot from Lucia's FrameInterpolator descriptor and frame structs.
FrameGenFrameValidationInput MakeFrameGenValidationInput(const FrameInterpolatorDesc& desc,
                                                         const FrameInterpolatorFrame& frame,
                                                         bool hasHudlessColor = false,
                                                         bool requireHudlessColor = false);

HookValidationResult ValidateTemporalUpscalerInputs(const UpscalerFrameValidationInput& input);
HookValidationResult ValidateFrameGenerationInputs(const FrameGenFrameValidationInput& input);

/// Provider-agnostic factory interface for external temporal upscalers (FSR, XeSS, MetalFX, BuiltInTaa).
class ITemporalUpscalerProvider
{
  public:
    virtual ~ITemporalUpscalerProvider() = default;

    virtual TemporalUpscalerBackend GetBackend() const = 0;
    virtual TemporalUpscalerProviderCapabilities GetCapabilities() const = 0;
    virtual bool IsAvailable() const = 0;
    virtual std::unique_ptr<ITemporalUpscaler> CreateUpscaler(IDevice& device,
                                                              const TemporalUpscalerDesc& desc) = 0;
};

/// Provider-agnostic factory interface for frame-generation backends (FSR frame-gen, MetalFX frame-gen).
class IFrameGenerationProvider
{
  public:
    virtual ~IFrameGenerationProvider() = default;

    virtual FrameGenerationBackend GetBackend() const = 0;
    virtual FrameGenerationProviderCapabilities GetCapabilities() const = 0;
    virtual bool IsAvailable() const = 0;
    virtual std::unique_ptr<IFrameInterpolator> CreateInterpolator(IDevice& device,
                                                                     const FrameInterpolatorDesc& desc) = 0;
};

struct UpscalerSelectionResult
{
    TemporalUpscalerBackend SelectedBackend = TemporalUpscalerBackend::BuiltInTaa;
    std::shared_ptr<ITemporalUpscalerProvider> Provider;
};

struct FrameGenSelectionResult
{
    FrameGenerationBackend SelectedBackend = FrameGenerationBackend::None;
    std::shared_ptr<IFrameGenerationProvider> Provider;
};

/// Thread-safe registry managing temporal upscaler and frame-generation providers with
/// deterministic fallback resolution (requested -> first available -> BuiltInTaa / None).
class UpscalingProviderRegistry
{
  public:
    void RegisterUpscalerProvider(std::shared_ptr<ITemporalUpscalerProvider> provider);
    void UnregisterUpscalerProvider(TemporalUpscalerBackend backend);
    void RegisterFrameGenProvider(std::shared_ptr<IFrameGenerationProvider> provider);
    void UnregisterFrameGenProvider(FrameGenerationBackend backend);
    void Clear();

    std::shared_ptr<ITemporalUpscalerProvider> GetUpscalerProvider(TemporalUpscalerBackend backend) const;
    std::shared_ptr<IFrameGenerationProvider> GetFrameGenProvider(FrameGenerationBackend backend) const;

    TemporalUpscalerProviderCapabilities QueryUpscalerCapabilities(TemporalUpscalerBackend backend) const;
    FrameGenerationProviderCapabilities QueryFrameGenCapabilities(FrameGenerationBackend backend) const;
    std::vector<TemporalUpscalerProviderCapabilities> GetAllUpscalerCapabilities() const;
    std::vector<FrameGenerationProviderCapabilities> GetAllFrameGenCapabilities() const;

    /// Resolves @p requested to the first available upscaler in fallback order
    /// (requested -> Fsr -> MetalFx -> Xess -> BuiltInTaa).
    TemporalUpscalerBackend ResolveTemporalUpscalerBackend(TemporalUpscalerBackend requested) const;
    UpscalerSelectionResult SelectUpscalerProvider(TemporalUpscalerBackend requested) const;

    /// Resolves @p requested to the first available frame-generation backend in fallback order
    /// (requested -> FsrFrameGen -> MetalFxFrameGen -> None).
    FrameGenerationBackend ResolveFrameGenerationBackend(FrameGenerationBackend requested) const;
    FrameGenSelectionResult SelectFrameGenProvider(FrameGenerationBackend requested) const;

  private:
    mutable std::mutex m_Mutex;
    std::array<std::shared_ptr<ITemporalUpscalerProvider>, kTemporalUpscalerBackendCount> m_Upscalers{};
    std::array<std::shared_ptr<IFrameGenerationProvider>, kFrameGenerationBackendCount> m_FrameGenerators{};
};

/// Process-wide default registry instance for runtime provider registration.
UpscalingProviderRegistry& GetDefaultUpscalingProviderRegistry();

} // namespace Rendering
} // namespace GameEngine
