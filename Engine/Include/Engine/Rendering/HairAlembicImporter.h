#pragma once

#include "Engine/Rendering/HairStrandComponent.h"
#include "Engine/Rendering/HairStrandTypes.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Safety bounds and conversion options for clean-room Ogawa Alembic (.abc) hair curve import.
struct HairAlembicImportOptions
{
    float DefaultRadius = 0.0025f;
    float UnitScale = 1.0f;
    uint64_t MaxFileBytes = 256ull * 1024ull * 1024ull;
    uint32_t MaxStrands = 262144u;
    uint32_t MaxVertices = 4194304u;
    uint32_t MaxGroupDepth = 32u;
    uint32_t MaxChildrenPerGroup = 65536u;
    uint32_t MaxVisitedGroups = 4096u;
};

/// Imported hair groom buffers and component summary extracted from an Ogawa Alembic curve archive.
struct HairAlembicImportResult
{
    bool Success = false;
    std::string Error;
    std::vector<HairStrandHeaderGPU> Headers;
    std::vector<HairStrandVertexGPU> Vertices;
    std::vector<HairMaterialParamsGPU> Materials;
    Components::HairStrandGroom ComponentSummary{};
    Mathematics::Vector3 BoundsMin{};
    Mathematics::Vector3 BoundsMax{};
};

/// Parses an in-memory Ogawa binary Alembic (.abc) buffer and extracts curve strands safely.
/// Rejects malformed, truncated, cyclic, non-finite, or oversized payloads without throwing.
HairAlembicImportResult ImportHairAlembicFromBytes(
    std::span<const uint8_t> bytes,
    const HairAlembicImportOptions& options = {});

/// Reads an Ogawa Alembic (.abc) file after validating its size budget and imports its curves.
HairAlembicImportResult ImportHairAlembicFromFile(
    const std::filesystem::path& path,
    const HairAlembicImportOptions& options = {});

} // namespace GameEngine::Engine::Renderer
