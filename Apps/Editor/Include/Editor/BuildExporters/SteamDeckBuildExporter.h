#pragma once

namespace GameEngine::Editor
{

/// Registers the Steam Deck and Steam Machine exporters with BuildExporterRegistry. On
/// macOS the build is hosted outside BuildPipeline (a cached export template,
/// else a Docker Linux build); elsewhere BuildPipeline packages natively.
/// Steam Deck builds can run the optional SSH install onto the configured Deck. Main thread,
/// editor startup, once.
void RegisterSteamDeckBuildExporter();

} // namespace GameEngine::Editor
