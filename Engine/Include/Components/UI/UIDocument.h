#pragma once

#include <cstdint>
#include <type_traits>

#include "AssetCore/AssetTypes.h"
#include "Components/AssetRef.h"

namespace GameEngine {
namespace Components {

// How a UI document composites into its render target.
enum class UIRenderMode : uint8_t
{
    Overlay = 0,    // composite the UI OVER existing content (a HUD over the scene) — the default
    Fullscreen = 1, // the UI owns/clears the target (a full-screen menu)
};

// Where a UIDocument is projected and hit-tested.
enum class UIRenderSpace : uint8_t
{
    ScreenSpace = 0, // Composite over the camera/view viewport (default).
    WorldSpace = 1,  // Projected onto an oriented 3D quad in the entity's transform space.
};

// Attaches a UI document (a layout + style) to an entity — the way Unity's UI
// Toolkit UIDocument references a VisualTreeAsset + StyleSheets, but with the
// PanelSettings concerns folded into this one component + host defaults (no
// separate settings asset to create and assign).
//
// The referenced layout (.uxml) and style (.css) are mounted as a subtree of the
// shared game UIManager; multiple UIDocuments compose in one space ordered by
// SortOrder (back-to-front compositing + hit-test priority, realized as a CSS
// z-index). The render TARGET (Player backbuffer, editor Game View, Scene View)
// is chosen by the host — not the component — so the SAME document renders
// identically in each. Compose multiple stylesheets via CSS @import on Style.
struct UIDocument
{
    AssetRef<AssetType::UILayout> Layout; // the .uxml — the only field you must set
    AssetRef<AssetType::UIStyle>  Style;  // the .css (composes more sheets via @import)

    int32_t       SortOrder        = 0;                          // back-to-front order + hit-test priority
    UIRenderMode  RenderMode       = UIRenderMode::Overlay;      // Overlay=HUD (blend) · Fullscreen=menu (clear)
    UIRenderSpace RenderSpace      = UIRenderSpace::ScreenSpace; // ScreenSpace HUD vs 3D world-space panel
    float         PanelWidthMeters = 1.6f;                       // WorldSpace quad width in meters
    float         PanelHeightMeters = 0.9f;                      // WorldSpace quad height in meters
    float         PixelsPerMeter   = 600.0f;                     // Virtual pixel density for WorldSpace rasterization
    bool          WorldDoubleSided = true;                       // Allow hit-testing and rendering from the back face
    bool          WorldLit         = false;                      // Emissive unlit UI vs scene-lit panel surface
};

static_assert(std::is_trivially_copyable_v<UIDocument>,
              "UIDocument must be trivially copyable for ECS chunk storage");
static_assert(std::is_standard_layout_v<UIDocument>,
              "UIDocument must be standard layout for ECS chunk storage");

} // namespace Components
} // namespace GameEngine
