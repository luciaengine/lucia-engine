#pragma once

#include "KimodoSkeletonMap.h"
#include "Types/StringUtils.h"
#include "Types/Types.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

/// Trivially copyable ECS component driving two-stage kinematic motion synthesis
/// onto SkeletonStore runtimes and optional articulated child bone transforms.
struct KimodoMotion
{
    bool Enabled = true;
    bool Playing = true;
    bool Looping = true;
    bool FootLockEnabled = true;
    bool ApplyRootMotion = false;
    bool DriveChildTransforms = true;
    bool Core30Only = true;
    ::GameEngine::KimodoMotion::KimodoSkeletonKind SkeletonKind =
        ::GameEngine::KimodoMotion::KimodoSkeletonKind::Soma;

    float PlaybackTime = 0.0f;
    float PlaybackSpeed = 1.0f;
    float DurationSeconds = 4.0f;
    float TargetSpeedMps = 1.35f;

    float WaypointEndX = 0.0f;
    float WaypointEndZ = 2.4f;

    bool UseHandConstraint = false;
    uint8 Pad0 = 0u;
    uint8 Pad1 = 0u;
    uint8 Pad2 = 0u;
    float HandTargetX = 0.35f;
    float HandTargetY = 1.28f;
    float HandTargetZ = 0.42f;

    uint32 Seed = 1u;
    uint32 DirtyRevision = 1u;

    char Prompt[128] = "walk forward smoothly";
    char EndpointUrl[128] = "";

    // Runtime-updated readouts (not serialized to scenes).
    float ActiveRootX = 0.0f;
    float ActiveRootY = 0.0f;
    float ActiveRootZ = 0.0f;
    float ActiveHeadingDeg = 0.0f;
    uint8 ActiveIntent = 1u;
    uint8 LeftFootLocked = 0u;
    uint8 RightFootLocked = 0u;
    uint8 Pad3 = 0u;

    [[nodiscard]] std::string_view GetPromptView() const { return FixedStringView(Prompt); }
    [[nodiscard]] std::string_view GetEndpointView() const { return FixedStringView(EndpointUrl); }

    void SetPrompt(std::string_view text)
    {
        const size_t n = std::min(text.size(), sizeof(Prompt) - 1u);
        std::memset(Prompt, 0, sizeof(Prompt));
        if (n > 0u)
            std::memcpy(Prompt, text.data(), n);
        ++DirtyRevision;
    }

    void SetEndpoint(std::string_view text)
    {
        const size_t n = std::min(text.size(), sizeof(EndpointUrl) - 1u);
        std::memset(EndpointUrl, 0, sizeof(EndpointUrl));
        if (n > 0u)
            std::memcpy(EndpointUrl, text.data(), n);
    }
};

static_assert(std::is_trivially_copyable_v<KimodoMotion>,
              "KimodoMotion must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<KimodoMotion>,
              "KimodoMotion must be standard layout for ECS");

} // namespace GameEngine::Components
