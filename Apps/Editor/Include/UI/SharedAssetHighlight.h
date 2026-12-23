#pragma once

#include <cstdint>

namespace GameEngine
{
class AssetField;
class UIElement;

namespace Editor
{

/// CSS class placed on an inspector content root to bound shared-asset highlight scans.
inline constexpr const char* kSharedAssetHighlightScopeClass = "inspector-shared-asset-scope";

/// Walks ancestors of \p field to locate the enclosing inspector scope element (or the top-most
/// ancestor when no explicit scope class is present).
UIElement* FindSharedAssetHighlightScope(UIElement* field);

/// Scans all AssetField descendants under \p root and highlights every field whose non-null
/// asset GUID is referenced by two or more AssetField pickers in the same scope.
/// Returns the number of AssetField elements currently marked as shared.
uint32_t RefreshSharedAssetHighlights(UIElement* root);

/// Updates peer-hover highlighting for all AssetField descendants under \p root when the user
/// hovers over or leaves \p hoveredField.
/// Returns the number of peer fields highlighted (0 when \p hovered is false or not shared).
uint32_t SetSharedAssetPeerHover(UIElement* root, const AssetField* hoveredField, bool hovered);

} // namespace Editor
} // namespace GameEngine
