#pragma once

#include "LevelDesign/SpatialPlacement.h"

#include <optional>

namespace GameEngine::LevelDesign
{
struct PlacementCamera
{
    Mathematics::Vector3 Eye;
    Mathematics::Vector3 Target;
    float VerticalFovDegrees = 60.0f;
    float Near = 0.1f;
    float Far = 10000.0f;
};

/// CPU preview of oriented placement boxes. A sample is the nearest object's index, or -1 for sky.
struct PlacementView
{
    static constexpr int Width = 64;
    static constexpr int Height = 36;
    std::vector<int> Samples;
    std::vector<int> Projected;
    std::vector<int> Visible;
};

/// Input poses and bounds come from a successful placement solve, in the camera's reference frame.
std::optional<PlacementView> InspectPlacement(std::span<const PlacementObject> objects,
                                              const PlacementCamera& camera);
} // namespace GameEngine::LevelDesign
