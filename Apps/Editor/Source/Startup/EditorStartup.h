#pragma once

#include "Core/CommandLine.h"
#include "Core/Application.h" // ApplicationConfig
#include "Startup/EditorCommandLine.h"

namespace GameEngine::Editor::Startup
{
GameEngine::ApplicationConfig BuildEditorApplicationConfig(const EditorCommandLineArgs& editorArgs,
                                                           const GameEngine::EngineArgs& engineArgs);

/// Read the Editor's renderer policy before any startup scene requests assets.
bool ShouldDeferDisabledRenderers();
} // namespace GameEngine::Editor::Startup

