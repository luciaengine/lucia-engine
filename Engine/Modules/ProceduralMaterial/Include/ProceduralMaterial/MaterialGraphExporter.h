// Procedural material graph exporter adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "ProceduralMaterial/MaterialGraphEvaluator.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ProceduralMaterial
{

struct ExportedMaterialFiles
{
    std::filesystem::path MaterialJsonPath;
    std::vector<std::filesystem::path> WrittenTextures;
};

bool ExportMaterialGraph(const CompiledMaterialGraph& graph, const std::filesystem::path& outputDir,
                         std::string_view baseName, ExportedMaterialFiles& outFiles,
                         std::string& outError, const MaterialEvalOptions& options = {});

bool BakeMaterialGraphFile(const std::filesystem::path& graphJsonPath,
                           const std::filesystem::path& outputDir,
                           ExportedMaterialFiles& outFiles, std::string& outError,
                           const MaterialEvalOptions& options = {});

} // namespace GameEngine::ProceduralMaterial
