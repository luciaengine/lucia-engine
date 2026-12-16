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

/// In-memory RGBA8 plane triplet ready for direct PageStreaming `.vmat` cooking without disk PNGs.
struct PackedVirtualMaterialPlanes
{
    uint32 Width = 0u;
    uint32 Height = 0u;
    std::vector<uint8> AlbedoSrgbRgba8;
    std::vector<uint8> NormalLinearRgba8;
    std::vector<uint8> OrmLinearRgba8; // R=Occlusion, G=Roughness, B=Metallic, A=255
};

/// Packs evaluated PBR maps into sRGB Albedo, Linear Normal, and Linear ORM (`R=AO, G=Rough, B=Metal`).
bool PackBakedMaterialToVirtualPlanes(const BakedMaterialOutputs& maps,
                                      const MaterialBakeSettings& defaults,
                                      PackedVirtualMaterialPlanes& outPlanes,
                                      std::string& outError);

bool ExportMaterialGraph(const CompiledMaterialGraph& graph, const std::filesystem::path& outputDir,
                         std::string_view baseName, ExportedMaterialFiles& outFiles,
                         std::string& outError, const MaterialEvalOptions& options = {});

bool BakeMaterialGraphFile(const std::filesystem::path& graphJsonPath,
                           const std::filesystem::path& outputDir,
                           ExportedMaterialFiles& outFiles, std::string& outError,
                           const MaterialEvalOptions& options = {});

} // namespace GameEngine::ProceduralMaterial
