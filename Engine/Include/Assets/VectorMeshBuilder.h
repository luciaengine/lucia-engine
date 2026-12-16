#pragma once

#include "Assets/ModelAsset.h"
#include "Types/Types.h"

#include <span>
#include <string_view>

namespace GameEngine
{

struct ExtrudeVectorOptions
{
    float32 Depth = 0.2f;
    float32 BevelSize = 0.0f;
    uint32 CurveSegments = 8;
    float32 Scale = 1.0f;
};

/// Parses SVG vector elements (<path>, <rect>, <circle>, <polygon>) and extrudes them into a 3D Mesh.
Mesh BuildSvgExtrudedMesh(std::string_view svgUtf8, const ExtrudeVectorOptions& options = {});

/// Extracts TrueType/OpenType glyph outlines via FreeType and extrudes UTF-8 text into a 3D Mesh.
Mesh BuildExtrudedTextMesh(std::span<const uint8> fontFileBytes,
                           std::string_view textUtf8,
                           float32 fontSizeMeters = 1.0f,
                           const ExtrudeVectorOptions& options = {});

} // namespace GameEngine
