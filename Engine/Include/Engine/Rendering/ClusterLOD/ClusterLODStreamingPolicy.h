#pragma once

#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

namespace GameEngine::Engine::Renderer
{

/// Per-view smoothed linear velocity and angular turn margin used for ClusterLOD prefetching.
struct ClusterLODViewMotionState
{
    Mathematics::WorldPosition PrevEye{};
    Mathematics::Vector3 PrevForward{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 SmoothedVelocity{0.0f, 0.0f, 0.0f};
    float TurnMarginRad = 0.0f;
    bool Valid = false;
};

/// Result of splitting aggregate memory shortage across off-frustum ("beside") and on-screen geometry.
struct ClusterLODMemoryPressureSplit
{
    float BesideScale = 1.0f;
    float PictureScale = 1.0f;
};

/// Advances per-view velocity and angular turn-cone tracking and returns the predicted lookahead eye.
Mathematics::WorldPosition UpdateClusterLODViewMotion(ClusterLODViewMotionState& state,
                                                      const Mathematics::WorldPosition& eye,
                                                      const Mathematics::Vector3& forward,
                                                      float dtSec,
                                                      float lookaheadSec = 1.5f);

/// Returns [0, 1] indicating how far outside the camera's priority view cone a bounding sphere sits
/// (0 inside the view cone or within 30 m of the eye, ramping linearly to 1 over 0.6 rad).
float ComputeClusterLODViewConeBeside(const Mathematics::WorldPosition& eye,
                                      const Mathematics::Vector3& forward,
                                      float halfConeRad,
                                      float turnMarginRad,
                                      const Mathematics::WorldPosition& center,
                                      float radius);

/// Updates memory shortage factor with hysteresis: ramps up above 0.85 fill, holds in [0.75, 0.85],
/// and decays slowly below 0.75 back toward 1.0.
float UpdateClusterLODMemoryPressure(float currentShortage, float fillRatio);

/// Degrades off-frustum ("beside") geometry up to `maxBesideFactor` before relaxing on-screen detail.
ClusterLODMemoryPressureSplit SplitClusterLODMemoryPressure(float shortage, float maxBesideFactor = 6.0f);

} // namespace GameEngine::Engine::Renderer
