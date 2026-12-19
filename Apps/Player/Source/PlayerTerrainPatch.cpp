#include "PlayerTerrainPatch.h"

#include "Assets/AssetManager.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/Terrain/TerrainModifierEffects.h"
#include "Components/Terrain/TerrainModifierVolume.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/Entity.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Weather/TerrainRainCover.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "TerrainECS/SurfaceHeightQuery.h"

#include <algorithm>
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
// Keep the capsule inside the fully lowered region and above its buried backing surface.
bool FitsExcavation(const Terrain::HybridTerrainEdit& edit, const Terrain::HybridTerrainConfig& config,
                    float inset)
{
    const Vector3 minPoint(inset + edit.Radius, config.Bottom + config.CellSize + edit.Radius,
                           inset + edit.Radius);
    const Vector3 maxPoint(config.CellsX * config.CellSize - inset - edit.Radius,
                           config.Bottom + (config.CellsY - 1) * config.CellSize - edit.Radius,
                           config.CellsZ * config.CellSize - inset - edit.Radius);
    for (size_t axis = 0; axis < 3; ++axis)
    {
        if (std::min(edit.Start[axis], edit.End[axis]) < minPoint[axis] ||
            std::max(edit.Start[axis], edit.End[axis]) > maxPoint[axis])
            return false;
    }
    return true;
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
    if (doc.contains("rainStack"))
    {
        if (!doc["rainStack"].is_string())
            return false;
        m_RainStack = GUID(doc["rainStack"].get<std::string>());
        if (m_RainStack.IsNull())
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

    if (doc.contains("excavate") && !doc["excavate"].is_boolean())
        return false;
    const bool excavate = doc.value("excavate", false);
    const auto query = TerrainECS::ResolveSurfaceHeightQuery(world, WorldPosition::FromVector3(m_Origin));
    if (!query.IsValid())
        return false;

    const float width = config.CellsX * config.CellSize;
    const float length = config.CellsZ * config.CellSize;
    const float rim = std::max({query.LatticeSpacingX(), query.LatticeSpacingZ(), config.CellSize});
    if (excavate)
    {
        config.Bottom = -0.5f * config.CellsY * config.CellSize;
        const float inset = 3.0f * rim;
        if (width <= 2.0f * inset || length <= 2.0f * inset || m_Changes.front().Frame != 0 ||
            !std::ranges::all_of(m_Changes, [&](const Change& change) {
                return FitsExcavation(change.Edit, config, inset);
            }))
            return false;

        m_ExcavationHalfExtent = {width * 0.5f - 2.0f * rim, length * 0.5f - 2.0f * rim};
        m_ExcavationCenter = m_Origin + Vector3(width * 0.5f, config.Bottom - rim, length * 0.5f);
        if (!std::isfinite(m_ExcavationCenter.y))
            return false;
    }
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
            // The replacement crosses into the native surface within the outer collar.
            // Inside the collar the slight lift keeps the two surfaces from sharing a plane.
            const float edge = config.CellSize * std::min({x, z, config.CellsX - x, config.CellsZ - z});
            const float offset = excavate
                ? std::lerp(-0.5f, 0.05f, std::min(edge / rim, 1.0f)) * config.CellSize
                : -2.0f * config.CellSize;
            heights.push_back(sample.Height - m_Origin.y + offset);
        }
    }
    const size_t centerSample = (config.CellsZ / 2) * (config.CellsX + 1) + config.CellsX / 2;
    const float centerOffset = (excavate ? 0.05f : -2.0f) * config.CellSize;
    Logger::Log::Info("Terrain patch: center ground {} m", heights[centerSample] + m_Origin.y - centerOffset);
    return m_Surface.Initialize(config, heights);
}

bool PlayerTerrainPatch::ActivateExcavation(ECS::World& world)
{
    if (m_ExcavationHalfExtent.x <= 0.0f || world.IsValid(m_Excavation))
        return true;

    Components::Transform transform{};
    transform.Position = WorldPosition::FromVector3(m_ExcavationCenter);
    Components::TerrainModifierVolume volume{};
    volume.Shape = Components::TerrainVolumeShape::Rectangle;
    volume.RectHalfX = m_ExcavationHalfExtent.x;
    volume.RectHalfZ = m_ExcavationHalfExtent.y;
    volume.Falloff = 0.0f;
    volume.Priority = std::numeric_limits<float>::max();
    Components::TerrainFlattenEffect floor{};
    floor.UseVolumeHeight = false;
    floor.TargetHeight = m_ExcavationCenter.y;
    floor.Blend = Components::TerrainModifierBlend::Min;
    Components::TerrainGrassEffect grass{};
    grass.HeightScale = 0.0f;
    grass.DensityScale = 0.0f;
    grass.GroundDarkeningScale = 0.0f;
    m_Excavation = world.CreateHandle(transform, volume, floor, grass, Components::RuntimeOnlyEntity{});
    return m_Excavation.IsValid();
}

bool PlayerTerrainPatch::QueueBatch()
{
    // One batch ahead. A worker owns the moved lattice and immutable strokes, never the
    // Player or a world pointer. Quitting can discard a late result without blocking.
    const auto due = m_Changes[m_Next].Frame;
    size_t end = m_Next;
    std::vector<Terrain::HybridTerrainEdit> edits;
    while (end < m_Changes.size() && m_Changes[end].Frame == due)
        edits.push_back(m_Changes[end++].Edit);
    m_Pending = MakeShared<Batch>();
    m_Pending->Surface = std::move(m_Surface);
    m_Pending->End = end;
    // A broad replacement surface needs a longer texture repeat than a raised outcrop.
    const float32 metersPerTile = m_ExcavationHalfExtent.x > 0.0f ? 5.0f : 1.0f;
    auto build = [metersPerTile, batch = m_Pending, edits = std::move(edits), revision = m_Revision,
                  rain = m_RainStack, origin = m_Origin]
    {
        for (const auto& edit : edits)
            if (!batch->Surface.AppendEdit(edit))
                return;
        batch->Rebuilt = batch->Surface.RebuildDirtyBricks();
        batch->Prepared = Engine::HybridTerrainMesh::Prepare(batch->Surface.GetBricks(), revision, rain, origin, metersPerTile);
    };
    if (due == 0)
    {
        build();
        return true;
    }
    m_Task = EngineCore::GetInstance().GetJobSystem().Submit(std::move(build));
    return m_Task.IsValid();
}

bool PlayerTerrainPatch::Advance(ECS::World& world, Rendering::MeshGPURegistry& meshes, const std::filesystem::path& path)
{
    if (m_Frame == 0)
    {
        m_WorldId = world.GetWorldId();
        if (!Load(world, path) || !QueueBatch())
            return false;
    }
    if (world.GetWorldId() != m_WorldId || Finished())
        return false;
    const uint64 frame = m_Frame++;
    const auto due = m_Changes[m_Next].Frame;
    if (frame < due)
    {
        constexpr uint64 kPreviewFrames = 24;
        if (due - frame <= kPreviewFrames && m_Task.IsCompleted() && m_Pending->Prepared)
        {
            const auto* cover = Engine::FindTerrainRainCover(world);
            if (cover && cover->AfterRevision == meshes.GetContentRevision())
                Engine::PreviewTerrainRainCover(world, m_Pending->Surface.GetBricks(), m_Origin);
        }
        return true;
    }
    if (m_Task.IsValid() && !m_Task.IsDone())
        return true;
    if ((m_Task.IsValid() && !m_Task.IsCompleted()) || !m_Pending->Prepared)
        return false;
    const auto start = std::chrono::steady_clock::now();
    m_Surface = std::move(m_Pending->Surface);
    if (!m_Publication.Synchronize(world, meshes, m_Surface.GetBricks(), m_Material, m_Origin,
                                   m_Pending->Prepared.get()) || !ActivateExcavation(world))
        return false;
    size_t triangles = 0;
    for (const auto& brick : m_Surface.GetBricks())
    {
        m_Revision = std::max(m_Revision, brick.Revision);
        triangles += brick.Indices.size() / 3;
    }
    m_Next = m_Pending->End;
    const auto rebuilt = m_Pending->Rebuilt;
    m_Task = {};
    m_Pending.reset();
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    Logger::Log::Info("Terrain patch: frame {} rebuilt {} of {} bricks, {} triangles, {:.3f} ms CPU publication (due {})",
                      frame, rebuilt, m_Surface.GetBricks().size(), triangles, elapsed.count(), due);
    return Finished() || QueueBatch();
}

void PlayerTerrainPatch::Clear(ECS::World& world, Rendering::MeshGPURegistry& meshes)
{
    if (world.GetWorldId() == m_WorldId)
    {
        if (world.IsValid(m_Excavation))
            world.DestroyEntityImmediate(m_Excavation);
        m_Excavation = {};
        m_Publication.Clear(world, meshes);
    }
}
} // namespace GameEngine
