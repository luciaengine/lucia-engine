// Trim-sheet UV mapping adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LevelDesign
{

struct TrimStrip
{
    std::string Name;
    float32 V0 = 0.0f;
    float32 V1 = 1.0f;
};

struct TrimSheetDesc
{
    std::string Material;
    float32 Aspect = 1.0f;
    std::vector<TrimStrip> Strips;
};

bool ParseTrimSheetJson(std::string_view jsonText, TrimSheetDesc& outSheet,
                        std::string& outError);

PolyMesh ApplyTrimStrip(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                        const TrimSheetDesc& sheet, std::string_view stripName,
                        bool propagateSharedEdges = true);

} // namespace GameEngine::LevelDesign
