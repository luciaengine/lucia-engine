#pragma once

// The DebugDraw script API: lightweight 3D wireframe primitives for hitboxes, rays, AI sight
// cones, and spatial queries. Lines stay visible for durationSeconds (0 means one frame).
// Every marked declaration is generated into the C# class DebugDraw.

#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Color.h"

#include <cstdint>

namespace GameEngine::Rendering::Script
{

/// Draws a world-space line segment between from and to (meters).
// @ge-script @ge-any-thread
void DrawLine(Mathematics::WorldPosition from, Mathematics::WorldPosition to, ColorLinear color,
              float durationSeconds = 0.0f, bool depthTest = true);

/// Draws a world-space ray starting at origin along direction (meters).
// @ge-script @ge-any-thread
void DrawRay(Mathematics::WorldPosition origin, Mathematics::Vector3 direction, ColorLinear color,
             float durationSeconds = 0.0f, bool depthTest = true);

/// Draws an axis-aligned wireframe box centered at center with halfExtents along each axis (meters).
// @ge-script @ge-any-thread
void DrawBox(Mathematics::WorldPosition center, Mathematics::Vector3 halfExtents, ColorLinear color,
             float durationSeconds = 0.0f, bool depthTest = true);

/// Draws a wireframe sphere (three orthogonal great circles) centered at center with the given radius (meters).
// @ge-script @ge-any-thread
void DrawSphere(Mathematics::WorldPosition center, float radius, ColorLinear color,
                float durationSeconds = 0.0f, std::int32_t segments = 16, bool depthTest = true);

/// Draws a 3D axis cross marker centered at center with total span size (meters).
// @ge-script @ge-any-thread
void DrawCross(Mathematics::WorldPosition center, float size, ColorLinear color,
               float durationSeconds = 0.0f, bool depthTest = true);

/// Clears all queued debug lines immediately.
// @ge-script @ge-any-thread
void Clear();

/// Returns the number of debug lines currently queued.
// @ge-script @ge-any-thread
std::uint32_t GetLineCount();

} // namespace GameEngine::Rendering::Script
