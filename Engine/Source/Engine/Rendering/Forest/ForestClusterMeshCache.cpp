#include "ForestPlacementFeature.h"

#include "ForestPlacementSession.h"
#include "Assets/ClusterLOD/MeshClusterLODAsset.h"
#include "Assets/AssetManager.h"
#include "Assets/MeshLODGeometry.h"
#include "Core/Engine.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODFeature.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/RenderServices.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"

#include <algorithm>

namespace GameEngine::Engine::Renderer
{
namespace
{

Mesh SnapshotClusterLevel(const Mesh& source, uint32 level)
{
    Mesh mesh;
    CopyMeshClusterLODPlacement(source, mesh);
    const auto baseSlot = level == 0 ? source.ExtraLODVertices.size() : level - 1;
    const bool ownVertices = baseSlot < source.ExtraLODVertices.size() &&
        !source.ExtraLODVertices[baseSlot].empty();
    mesh.Vertices = ownVertices ? source.ExtraLODVertices[baseSlot] : source.Vertices;
    mesh.Indices = source.LODIndices(level);
    if (!ownVertices)
    {
        mesh.Color0 = source.Color0;
        mesh.TexCoords1 = source.TexCoords1;
        mesh.ExtraTexCoords = source.ExtraTexCoords;
    }
    else if (baseSlot < source.ExtraLODColor0.size())
        mesh.Color0 = source.ExtraLODColor0[baseSlot];
    if (level == 0)
    {
        std::ranges::copy(source.MinBounds, mesh.MinBounds);
        std::ranges::copy(source.MaxBounds, mesh.MaxBounds);
        return mesh;
    }

    Vector<uint32> remap(mesh.Vertices.size(), kMeshClusterLODUnusedVertex);
    Vector<uint32> used;
    auto compact = CompactMeshClusterLODTriangles(mesh, mesh.Indices, remap, used);
    const auto copyStream = [&used](const Vector<float>& data, size_t width, Vector<float>& destination)
    {
        if (data.empty())
            return;
        destination.reserve(used.size() * width);
        for (uint32 index : used)
            destination.insert(destination.end(), data.data() + index * width, data.data() + (index + 1) * width);
    };
    copyStream(mesh.Color0, 4, compact.Color0);
    copyStream(mesh.TexCoords1, 2, compact.TexCoords1);
    compact.ExtraTexCoords.resize(mesh.ExtraTexCoords.size());
    for (size_t i = 0; i < mesh.ExtraTexCoords.size(); ++i)
        copyStream(mesh.ExtraTexCoords[i], 2, compact.ExtraTexCoords[i]);
    return compact;
}

void BuildClusterParts(ForestClusterBake& bake, const std::vector<Mesh>& source)
{
    bake.Meshes.resize(source.size());
    for (size_t i = 0; i < source.size(); ++i)
    {
        auto& part = bake.Draws.Parts[i];
        const uint32 levels = std::min(kForestClusterLevels, ResolveMeshLODGeometry(source[i]).LevelCount);
        for (uint32 lod = 0; lod < levels; ++lod)
        {
            auto mesh = SnapshotClusterLevel(source[i], lod);
            String error;
            if (BuildForestClusterGeometry(mesh, part.Masked, part.Levels[lod].Cuts, error))
                bake.Meshes[i][lod] = std::move(mesh);
            else
                Logger::Log::Warning("Packed forest keeps ordinary mesh LOD {} for part {}: {}", lod, i, error);
        }
    }
}

uint32 ClusterMeshIndex(uint32 part, uint32 lod)
{
    return part * kForestClusterLevels + lod;
}

bool StartClusterBake(ForestClusterModel& cached, const ForestPlacementSession& session)
{
    auto asset = session.Assets->GetAsset(session.Model);
    const auto* model = dynamic_cast<const ModelAsset*>(asset.get());
    if (!model || model->GetMeshCount() != session.SourceParts.size())
        return false;

    auto bake = std::make_shared<ForestClusterBake>();
    bake->Draws.Parts.reserve(session.SourceParts.size());
    std::vector<Mesh> source;
    source.reserve(session.SourceParts.size());
    for (uint32 i = 0; i < session.SourceParts.size(); ++i)
    {
        bake->Draws.Parts.push_back({.Source = session.SourceParts[i].Mesh, .Masked = cached.Masked[i]});
        source.push_back(model->GetMesh(i));
    }
    cached.Job = EngineCore::GetInstance().GetJobSystem().Submit([bake, source = std::move(source)]
    {
        BuildClusterParts(*bake, source);
        return bake;
    }, JobSystem::JobPriority::Background);
    return cached.Job.IsValid();
}

void RemoveClusterParts(Rendering::MeshGPURegistry& registry, const ForestClusterModel& model)
{
    if (model.Bake)
        for (uint32 i = 0; i < model.Bake->Draws.Parts.size(); ++i)
            for (uint32 lod = 0; lod < kForestClusterLevels; ++lod)
                registry.UnregisterSubmesh({model.Derived, ClusterMeshIndex(i, lod)});
}

} // namespace

void ForestPlacementFeature::PrepareClusterMeshes(RenderServices& services, uint64 world)
{
    auto& registry = services.GetMeshGPURegistry();
    std::erase_if(m_ClusterModels, [this, &registry](const ForestClusterModel& model)
    {
        if (std::ranges::any_of(m_Sessions, [&model](const auto& weak)
            {
                const auto session = weak.lock();
                return session && session->Model == model.Source;
            }))
            return false;
        RemoveClusterParts(registry, model);
        return true;
    });
    const auto* cluster = services.GetFeature<ClusterLODFeature>();
    const auto* device = services.GetDevice();
    const bool enabled = device && cluster && cluster->ReadActivity(world).Enabled;
    for (const auto& weak : m_Sessions)
    {
        const auto session = weak.lock();
        if (!session || session->World != world)
            continue;
        session->ClusterBake.reset();
        if (!enabled || !session->Card || session->SourceParts.empty())
            continue;

        auto cached = std::ranges::find(m_ClusterModels, session->Model, &ForestClusterModel::Source);
        if (cached == m_ClusterModels.end())
        {
            ForestClusterModel model;
            model.Source = session->Model;
            model.Derived = GUID::Derive(session->Model, "packed-forest-cluster-cuts");
            m_ClusterModels.push_back(std::move(model));
            cached = std::prev(m_ClusterModels.end());
        }

        std::vector<uint64> partHashes;
        std::vector<bool> masked;
        for (const auto& part : session->SourceParts)
        {
            const uint32 index = static_cast<uint32>(masked.size());
            const auto* mesh = registry.Find(part.Mesh);
            const auto* material = services.Materials().Registry().Find(part.Material);
            if (!mesh || !material || mesh->contentHash == 0 || registry.FindHandle({session->Model, index}) != part.Mesh)
                break;
            partHashes.push_back(mesh->contentHash);
            masked.push_back(material->GetAlphaMode() == MaterialAlphaMode::Mask);
        }
        if (masked.size() != session->SourceParts.size())
            continue;

        if (cached->PartHashes != partHashes || cached->Masked != masked)
        {
            RemoveClusterParts(registry, *cached);
            cached->Bake.reset();
            cached->Job = {};
            cached->PartHashes = std::move(partHashes);
            cached->Masked = std::move(masked);
        }

        if (!cached->Job.IsValid() && !StartClusterBake(*cached, *session))
            continue;
        if (!cached->Job.IsDone())
            continue;
        const uint64 deviceGeneration = device->GetDeviceRebuildGeneration();
        if (!cached->Bake || cached->DeviceGeneration != deviceGeneration)
        {
            if (!cached->Job.TryGetResult(cached->Bake) || !cached->Bake)
                continue;
            cached->DeviceGeneration = deviceGeneration;
            for (uint32 i = 0; i < cached->Bake->Draws.Parts.size(); ++i)
            {
                auto& part = cached->Bake->Draws.Parts[i];
                for (uint32 lod = 0; lod < kForestClusterLevels; ++lod)
                {
                    auto& level = part.Levels[lod];
                    if (!level.Cuts.empty())
                        level.Geometry = registry.RegisterSubmesh({cached->Derived, ClusterMeshIndex(i, lod)},
                                                                  cached->Bake->Meshes[i][lod]);
                }
            }
        }
        for (size_t i = 0; i < session->SourceParts.size(); ++i)
            cached->Bake->Draws.Parts[i].Source = session->SourceParts[i].Mesh;
        session->ClusterBake = cached->Bake;
    }
}

} // namespace GameEngine::Engine::Renderer
