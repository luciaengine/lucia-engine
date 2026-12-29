#pragma once

#include "KonstruktTypes.h"

#include <span>

namespace GameEngine::KonstruktJs
{

/// Deterministic terrain-fit and water-clearance solver matching upstream/terrain/site.js.
/// Computes required bridge deck lift above water freeboard and ground reserve plus
/// per-station footing embedment depths.
TerrainFitResult SolveTerrainFit(std::span<const PathPoint> points,
                                 const TerrainFitOptions& options);

/// Generates a sampled straight or gently curved polyline of `length` meters along the X axis.
std::vector<PathPoint> BuildSampledPath(float length,
                                        float curveAmplitude,
                                        std::size_t minSamples = 8u);

/// Evaluates the built-in deterministic preview terrain slope used when no external height callback
/// is attached.
float EvaluateSlopeHeight(float x, float z, float slopeX, float slopeZ, float waterTroughDepth);

} // namespace GameEngine::KonstruktJs
