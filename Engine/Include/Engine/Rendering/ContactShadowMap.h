#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// World-space XZ footprint of a static or moving object that casts soft contact darkening
/// onto a horizontal receiver plane (floors, decks, tables).
struct ContactShadowFootprint
{
    /// Bottom-center of the caster in world space (meters, +Y up).
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    /// Local XZ half-extents of the footprint in meters.
    Mathematics::Vector2 HalfExtents{0.5f, 0.5f};
    /// Counter-clockwise yaw rotation around +Y in radians.
    float YawRadians = 0.0f;
    /// Vertical height of the caster in meters; taller objects broaden the soft contact penumbra.
    float Height = 1.0f;
    /// Peak occlusion darkness in [0, 1] directly under the footprint.
    float Opacity = 0.65f;
    /// Minimum penumbra radius in meters outside the footprint perimeter.
    float Softness = 0.25f;
};

struct ContactShadowReceiverDesc
{
    Mathematics::Vector2 BoundsMinXZ{-10.0f, -10.0f};
    Mathematics::Vector2 BoundsMaxXZ{10.0f, 10.0f};
    /// Receiver plane elevation in world Y (meters).
    float ReceiverY = 0.0f;
    /// Vertical clearance above ReceiverY at which a floating caster's contact shadow fades to zero.
    float MaxCasterGapY = 2.0f;
    /// Target texel density along X and Z; clamped to [kMinResolution, kMaxResolution] per axis.
    float TexelsPerMeter = 8.0f;
};

/// 2D top-down analytical footprint contact-shadow map with cached static footprints and fast
/// per-frame dynamic compositing. Stores visibility in [0, 1] (1 = unoccluded, 0 = fully darkened).
class ContactShadowMap
{
public:
    static constexpr uint32_t kMinResolution = 16u;
    static constexpr uint32_t kMaxResolution = 2048u;

    bool Configure(const ContactShadowReceiverDesc& desc);

    /// Rasterizes static footprints into the cached base occlusion layer and resets the composite
    /// layer to match. Call only when static furniture or architecture changes.
    void SetStaticFootprints(std::span<const ContactShadowFootprint> footprints);

    /// Copies the cached static layer and composites moving footprints on top without re-rasterizing
    /// static casters.
    void CompositeDynamicFootprints(std::span<const ContactShadowFootprint> dynamicFootprints);

    /// Bilinear visibility lookup in world XZ (1.0 = unoccluded, 0.0 = fully occluded).
    /// Returns 1.0 outside the receiver bounds or when unconfigured.
    float SampleWorld(float worldX, float worldZ) const;

    /// Packs the current composite visibility field into R8_UNORM bytes (255 = unoccluded, 0 = dark)
    /// for GPU texture upload and sampling via contact_shadow_sample.glsl.
    void ExportR8Unorm(std::vector<uint8_t>& outTexels) const;

    uint32_t Width() const { return m_Width; }
    uint32_t Height() const { return m_Height; }
    bool IsConfigured() const { return m_Width > 0 && m_Height > 0; }
    const ContactShadowReceiverDesc& Desc() const { return m_Desc; }

private:
    void RasterizeInto(std::span<const ContactShadowFootprint> footprints, std::vector<float>& targetOcclusion) const;

    ContactShadowReceiverDesc m_Desc{};
    uint32_t m_Width = 0u;
    uint32_t m_Height = 0u;
    std::vector<float> m_StaticOcclusion;
    std::vector<float> m_CompositeOcclusion;
};

} // namespace GameEngine::Engine::Renderer
