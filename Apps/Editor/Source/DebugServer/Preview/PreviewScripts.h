#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>

namespace GameEngine::Editor
{
// These commands run on the editor thread between Play ticks. Only the disposable,
// paused preview may receive state. Discard it on failure, even after a partial restore.
bool CapturePreviewScripts(nlohmann::json& state, std::string& error);
bool RestorePreviewScripts(const nlohmann::json& state, std::string& error);
} // namespace GameEngine::Editor
