#pragma once

namespace GameEngine
{
class EditorDebugServer;

/// Registers debug-server handlers for Scene Check, Image Diff, Profiling Hints,
/// Physics Placement, Sprite Normals, Texture Synthesis, and Device Simulation.
struct JasperToolHandlers
{
    static void Register(EditorDebugServer& server);
};

void RegisterJasperToolHandlers(EditorDebugServer& server);

} // namespace GameEngine
