#include "PlayerTerrainPatch.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "ECS/Entity.h"
#include "Logger/Logger.h"
#include "TerrainECS/SurfaceHeightQuery.h"

#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{
using Mathematics::Vector3;
using Mathematics::WorldPosition;
using Json = nlohmann::json;

bool ReadVector(const Json& value, Vector3& out)
{
    if (!value.is_array() || value.size() != 3)
        return false;
    for (size_t axis = 0; axis < 3; ++axis)
    {
        if (!value[axis].is_number())
            return false;
        out[axis] = value[axis].get<float>();
        if (!std::isfinite(out[axis]))
            return false;
    }
    return true;
}

bool ReadCount(const Json& value, uint32& out)
{
    if (!value.is_number_unsigned() || value.get<uint64>() > std::numeric_limits<uint32>::max())
        return false;
    out = value.get<uint32>();
    return true;
}

bool ReadCapsule(const Json& value, Terrain::HybridTerrainEdit& edit)
{
    if (!value.is_object() || !value.contains("op") || !value.contains("start") || !value.contains("end") ||
        !value.contains("radius") || !value["radius"].is_number() ||
        !ReadVector(value["start"], edit.Start) || !ReadVector(value["end"], edit.End))
        return false;
    if (value["op"] == "add")
        edit.Operation = Terrain::HybridTerrainOperation::Add;
    else if (value["op"] == "subtract")
        edit.Operation = Terrain::HybridTerrainOperation::Subtract;
    else
        return false;
    edit.Radius = value["radius"].get<float>();
    return std::isfinite(edit.Radius) && edit.Radius > 0;
}
} // namespace

bool PlayerTerrainPatch::Load(ECS::World& world, const std::filesystem::path& path)
{
    std::ifstream input(path);
    if (!input)
        return false;
    const auto doc = Json::parse(input, nullptr, false);
    if (!doc.is_object() || !doc.contains("origin") || !ReadVector(doc["origin"], m_Origin) ||
        !doc.contains("cells") || !doc["cells"].is_array() || doc["cells"].size() != 3 ||
        !doc.contains("cellSize") || !doc["cellSize"].is_number() ||
        !doc.contains("edits") || !doc["edits"].is_array() || doc["edits"].empty() || doc["edits"].size() > 4096)
        return false;
    Terrain::HybridTerrainConfig config{};
    const auto& cells = doc["cells"];
    if (!ReadCount(cells[0], config.CellsX) || !ReadCount(cells[1], config.CellsY) ||
        !ReadCount(cells[2], config.CellsZ) || config.CellsX > 256 || config.CellsZ > 256 ||
        (config.CellsY != 16 && config.CellsY != 32))
        return false;
    config.CellSize = doc["cellSize"].get<float>();
    if (!std::isfinite(config.CellSize) || config.CellSize <= 0.0f || config.CellSize > 1024.0f)
        return false;
    if (doc.contains("materialPath"))
    {
        if (!doc["materialPath"].is_string() || doc.contains("material"))
            return false;
        const std::filesystem::path asset(doc["materialPath"].get<std::string>());
        if (asset.has_root_path() || asset.extension() != ".material")
            return false;
        for (const auto& component : asset)
            if (component == "..")
                return false;
        m_Material = EngineCore::GetInstance().GetAssetManager().ResolveAssetGuid(asset);
        if (m_Material.IsNull())
            return false;
    }
    else if (doc.contains("material"))
    {
        if (!doc["material"].is_string())
            return false;
        m_Material = GUID(doc["material"].get<std::string>());
        if (m_Material.IsNull())
            return false;
    }
    for (const auto& operation : doc["edits"])
    {
        Change change{};
        if (!ReadCapsule(operation, change.Edit) ||
            (operation.contains("frame") && !ReadCount(operation["frame"], change.Frame)) ||
            (!m_Changes.empty() && change.Frame < m_Changes.back().Frame))
            return false;
        m_Changes.push_back(change);
    }

    // The existing heightfield owns the ground. Sink the overlay's base below it, so a cut
    // through the added rock opens onto the original surface without a coplanar second floor.
    const auto query = TerrainECS::ResolveSurfaceHeightQuery(world, WorldPosition::FromVector3(m_Origin));
    if (!query.IsValid())
        return false;
    std::vector<float> heights;
    heights.reserve((config.CellsX + 1u) * (config.CellsZ + 1u));
    for (uint32 z = 0; z <= config.CellsZ; ++z)
    {
        for (uint32 x = 0; x <= config.CellsX; ++x)
        {
            const Vector3 point = m_Origin + Vector3(x * config.CellSize, 0.0f, z * config.CellSize);
            TerrainECS::SurfaceHeightSample sample;
            if (!query.SampleHeight(WorldPosition::FromVector3(point), TerrainECS::SurfaceHeightPolicy::RequireFinest,
                                    sample))
                return false;
            heights.push_back(sample.Height - m_Origin.y - 2.0f * config.CellSize);
        }
    }
    Logger::Log::Info("Terrain patch: center ground {} m", heights[(config.CellsZ / 2) * (config.CellsX + 1) +
                                    config.CellsX / 2] + m_Origin.y + 2.0f * config.CellSize);
    return m_Surface.Initialize(config, heights);
}

bool PlayerTerrainPatch::Advance(ECS::World& world, Rendering::MeshGPURegistry& meshes, const std::filesystem::path& path)
{
    if (m_Frame == 0)
    {
        m_WorldId = world.GetWorldId();
        if (!Load(world, path))
            return false;
    }
    if (world.GetWorldId() != m_WorldId || Finished())
        return false;
    const uint64 frame = m_Frame++;
    if (m_Changes[m_Next].Frame != frame)
        return true;
    const auto start = std::chrono::steady_clock::now();
    while (!Finished() && m_Changes[m_Next].Frame == frame)
    {
        if (!m_Surface.AppendEdit(m_Changes[m_Next].Edit))
            return false;
        ++m_Next;
    }
    const uint32 rebuilt = m_Surface.RebuildDirtyBricks();
    if (!m_Publication.Synchronize(world, meshes, m_Surface.GetBricks(), m_Material, m_Origin))
        return false;
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    size_t triangles = 0;
    for (const auto& brick : m_Surface.GetBricks())
        triangles += brick.Indices.size() / 3;
    Logger::Log::Info("Terrain patch: frame {} rebuilt {} of {} bricks, {} triangles, {:.3f} ms CPU publication",
                      frame, rebuilt, m_Surface.GetBricks().size(), triangles, elapsed.count());
    return true;
}

void PlayerTerrainPatch::Clear(ECS::World& world, Rendering::MeshGPURegistry& meshes)
{
    if (world.GetWorldId() == m_WorldId)
        m_Publication.Clear(world, meshes);
}
} // namespace GameEngine
