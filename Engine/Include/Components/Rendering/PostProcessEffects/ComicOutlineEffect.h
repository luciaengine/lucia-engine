#pragma once

#include "Rendering/RenderLayerMask.h"
#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine {
namespace Components {

enum class ComicOutlineBlendMode : int32
{
    Alpha = 0,
    Multiply = 1,
};

enum class ComicOutlineAnchorSpace : int32
{
    Object = 0,
    World = 1,
};

enum class ComicOutlineGapPattern : int32
{
    Organic = 0,
    StrokeGap = 1,
    StrokeDotGap = 2,
    GapStrokeDot = 3,
    StrokeDoubleDot = 4,
    Custom = 5,
};

// Full-scene hand-inked comic outline post-process attached to a PostProcessVolume.
// Uses foreground depth silhouettes, normal creases, and optional luminance edges modulated
// by world-space noise so gaps and stroke variation stay anchored without camera drift.
struct ComicOutlineEffect {
    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;
    // @ge-tooltip Overall blend strength of the ink outlines (0 = bypass).
    // @ge-range 0.0 1.0
    float32 Intensity{1.0f};
    // @ge-tooltip Ink color and alpha multiplier.
    ColorLinear Color{0.00303527f, 0.00303527f, 0.00303527f, 1.0f};
    // @ge-tooltip Minimum stroke width in screen pixels (below 1.0 yields delicate hairlines).
    // @ge-range 0.25 6.0
    float32 MinWidth{0.55f};
    // @ge-tooltip Maximum stroke width in screen pixels for outer silhouettes and heavy pressure.
    // @ge-range 0.25 6.0
    float32 MaxWidth{2.4f};
    // @ge-tooltip Amount of world-anchored nib pressure variation between min and max width.
    // @ge-range 0.0 1.0
    float32 WidthVariation{0.65f};
    // @ge-tooltip Sensitivity to foreground plane-deviation depth silhouettes.
    // @ge-range 0.0 10.0
    float32 DepthSensitivity{1.25f};
    // @ge-tooltip Sensitivity to surface normal creases.
    // @ge-range 0.0 10.0
    float32 NormalSensitivity{1.0f};
    // @ge-tooltip Optional luminance contrast edge contribution (0 = geometry edges only).
    // @ge-range 0.0 5.0
    float32 LumaSensitivity{0.0f};
    // @ge-tooltip Amount of ink line breakup creating hand-drawn gaps (0 = solid lines).
    // @ge-range 0.0 1.0
    float32 GapAmount{0.35f};
    // @ge-tooltip World-space frequency of ink gaps and stroke variation (cycles per meter).
    // @ge-range 0.05 16.0
    float32 GapScale{1.8f};
    // @ge-tooltip Transition softness at the ends of broken ink dashes.
    // @ge-range 0.0 1.0
    float32 GapSoftness{0.25f};
    // @ge-tooltip Randomizes spacing between gaps and stroke lengths without screen-space drift.
    // @ge-range 0.0 1.0
    float32 GapSpacingRandomness{0.65f};
    // @ge-tooltip Randomizes individual gap widths along the stroke.
    // @ge-range 0.0 1.0
    float32 GapWidthRandomness{0.65f};
    // @ge-tooltip Selects organic noise breakup, a rhythmic stroke/dot/gap preset, or a custom sequence.
    ComicOutlineGapPattern GapPattern{ComicOutlineGapPattern::Organic};
    // @ge-tooltip Packed 2-bit-per-slot custom sequence (0=empty, 1=stroke, 2=dot, 3=gap; default S G D G = 0xED).
    int32 GapCustomPattern{0xED};
    // @ge-tooltip World-anchored wobble and edge irregularity along the ink stroke.
    // @ge-range 0.0 1.0
    float32 Irregularity{0.35f};
    // @ge-tooltip View distance in meters where outlines begin to taper and fade.
    // @ge-range 0.0 2000.0
    float32 DistanceFadeStart{45.0f};
    // @ge-tooltip View distance in meters where outlines completely fade out.
    // @ge-range 1.0 5000.0
    float32 DistanceFadeEnd{180.0f};
    // @ge-tooltip Favors bolder, more continuous ink on outer silhouettes over interior creases.
    // @ge-range 0.0 1.0
    float32 SilhouettePriority{0.75f};
    // @ge-tooltip Thickens ink strokes along darker shadow-side edges.
    // @ge-range 0.0 1.0
    float32 ShadowWeight{0.35f};
    // @ge-tooltip Blend mode used to composite ink over the scene color.
    ComicOutlineBlendMode BlendMode{ComicOutlineBlendMode::Alpha};
    // @ge-tooltip Dry-nib graphite grain breaking up outlines, strongest along sunlit rims.
    // @ge-range 0.0 1.0
    float32 PencilGrain{0.38f};
    // @ge-tooltip Strength of world-anchored contour hatching in shadow roll-offs (0 = outlines only).
    // @ge-range 0.0 1.0
    float32 HatchIntensity{0.55f};
    // @ge-tooltip World-space frequency of parallel contour hatch lines (lines per meter).
    // @ge-range 1.0 32.0
    float32 HatchDensity{11.0f};
    // @ge-tooltip Luminance below which primary pencil hatching and terminator stippling appear.
    // @ge-range 0.05 0.95
    float32 HatchShadowThreshold{0.64f};
    // @ge-tooltip Luminance below which secondary cross-hatching enters in core shadows.
    // @ge-range 0.0 0.85
    float32 HatchCrossThreshold{0.28f};
    // @ge-tooltip Primary hatch stroke orientation in degrees.
    // @ge-range -90.0 90.0
    float32 HatchAngle{36.0f};
    // @ge-tooltip Segments hatch strokes into short pencil ticks and feathered terminator dots.
    // @ge-range 0.0 1.0
    float32 HatchBreakup{0.62f};
    // @ge-tooltip Subtle screen-space paper fiber tooth texture overlaid on the rendered frame.
    // @ge-range 0.0 1.0
    float32 PaperGrain{0.14f};
    // @ge-tooltip Space in which hatching and ink stroke modulation anchor (Object follows moving geometry).
    ComicOutlineAnchorSpace AnchorSpace{ComicOutlineAnchorSpace::Object};
    // @ge-tooltip Render layers eligible for ink outlines.
    Rendering::RenderLayerMask OutlineLayers = Rendering::RenderLayerMask::All();
    // @ge-tooltip Render layers eligible for pencil hatching and shadow stippling.
    Rendering::RenderLayerMask HatchLayers = Rendering::RenderLayerMask::All();
    // @ge-tooltip Blends isotropic 3x3 Scharr edge detection for smoother diagonal and curved outlines.
    // @ge-range 0.0 1.0
    float32 LineSmoothing{0.5f};
    // @ge-tooltip Enables opacity fading of distant outlines between Fade Start and Fade End.
    bool DistanceFadeEnabled{false};
    // @ge-tooltip Minimum outline opacity retained at or past Fade End when Distance Fade is enabled.
    // @ge-range 0.0 1.0
    float32 DistanceMinOpacity{0.0f};
    // @ge-tooltip How strongly distant outlines thin toward Min Width between Fade Start and Fade End.
    // @ge-range 0.0 1.0
    float32 DistanceThinning{1.0f};
};

} // namespace Components
} // namespace GameEngine
