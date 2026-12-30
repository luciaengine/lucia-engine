#pragma once

namespace GameEngine
{
class EditorDebugServer;

/// Registers debug-server handlers for Scene Check, Image Diff, Profiling Hints,
/// Physics Placement, Sprite Normals, Texture Synthesis, and Device Simulation.
void RegisterJasperToolHandlers(EditorDebugServer& server);

} // namespace GameEngine
