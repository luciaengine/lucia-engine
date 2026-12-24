#pragma once

#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

// Per-stamp moss brush authoring settings preserved across rebakes, undo/redo, and scene saves.
// Exported game scenes strip this component and keep the baked coat meshes and 3D moss tufts.
// @ge-no-add        created by the Scene View moss brush, never added by hand
// @ge-editor-only   editor brush metadata, no game data
struct MossPatch
{
    // @ge-tooltip Tuft density multiplier authored for this painted patch.
    float32 Density = 1.0f; // @ge-range 0.25 2.5
    // @ge-tooltip Paint 3D moss tufts only without baking or projecting a surface coat.
    bool MossOnly = false;
    uint8 _Pad[3] = {}; // @ge-hidden
};

static_assert(std::is_trivially_copyable_v<MossPatch>,
              "MossPatch must be trivially copyable for ECS storage");
static_assert(std::is_standard_layout_v<MossPatch>,
              "MossPatch must be standard layout for ECS storage");

} // namespace GameEngine::Components
