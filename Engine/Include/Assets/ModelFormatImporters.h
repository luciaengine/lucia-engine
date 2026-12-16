#pragma once

#include "Assets/ModelAsset.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine
{

/// Parses an ASCII or binary STL file into an indexed, welded Mesh.
bool ParseStlMesh(std::span<const uint8> bytes, Mesh& outMesh);

/// Parses an ASCII or binary little-endian PLY triangle/polygon mesh into a Mesh.
bool ParsePlyMesh(std::span<const uint8> bytes, Mesh& outMesh);

/// Parses COLLADA (.dae) <library_geometries> triangle/polylist meshes via pugixml.
bool ParseColladaMeshes(std::span<const uint8> bytes, std::vector<Mesh>& outMeshes);

} // namespace GameEngine
