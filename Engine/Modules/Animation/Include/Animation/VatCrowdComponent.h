// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

// Trivially copyable POD component driving instanced Vertex Animation Texture (VAT) playback.
// Consumed by GameEngine::Animation::VatCrowdSystem and packed into inst.custom0 for vat_crowd.glsl.
struct VatCrowd
{
    uint32_t clipIndex = 0u;
    float speed = 1.0f;
    float timeOffset = 0.0f;
    uint32_t frameCount = 1u;
    float fps = 30.0f;
    bool looping = true;
    bool playing = true;
};

static_assert(std::is_trivially_copyable_v<VatCrowd>);
static_assert(std::is_standard_layout_v<VatCrowd>);

} // namespace GameEngine::Components
