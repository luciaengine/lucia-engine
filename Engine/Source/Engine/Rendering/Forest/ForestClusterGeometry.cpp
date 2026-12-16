#include "ForestClusterGeometry.h"

#include "Assets/ClusterLOD/MeshClusterLODAsset.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODCut.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{

MeshClusterLODManifest MakeManifest(const MeshClusterLODDag& dag)
{
    MeshClusterLODManifest manifest;
    manifest.Groups.resize(dag.Groups.size());
    manifest.Units.reserve(dag.Units.size());
    std::vector<std::vector<uint32>> produced(dag.Groups.size());
    for (const auto& unit : dag.Units)
    {
        const uint32 index = static_cast<uint32>(manifest.Units.size());
        auto& group = manifest.Groups[unit.Group];
        if (group.UnitCount++ == 0)
            group.FirstUnit = index;
        if (unit.Producer != kMeshClusterLODSourceGroup)
            produced[unit.Producer].push_back(index);
        manifest.Units.push_back({.Group = unit.Group, .Producer = unit.Producer,
                                  .IndexCount = static_cast<uint32>(unit.Indices.size())});
    }
    for (uint32 index = 0; index < dag.Groups.size(); ++index)
    {
        auto& group = manifest.Groups[index];
        const auto& source = dag.Groups[index];
        group.Terminal = source.Terminal;
        group.FirstProduced = static_cast<uint32>(manifest.ProducedUnits.size());
        group.ProducedCount = static_cast<uint32>(produced[index].size());
        manifest.ProducedUnits.insert(manifest.ProducedUnits.end(), produced[index].begin(), produced[index].end());
    }
    manifest.Meshes.push_back({.GroupCount = static_cast<uint32>(manifest.Groups.size()),
                               .UnitCount = static_cast<uint32>(manifest.Units.size())});
    return manifest;
}

} // namespace

bool BuildForestClusterGeometry(Mesh& geometry, bool masked, std::vector<ForestClusterCut>& cuts, String& error)
{
    MeshClusterLODConfig config;
    config.KeepOptionalVertexStreams = true;
    config.AllowPositionOnlyFallback = !masked && geometry.Color0.empty() &&
        geometry.TexCoords1.empty() && geometry.ExtraTexCoords.empty();
    MeshClusterLODDag dag;
    if (!GenerateMeshClusterLODDag(geometry, config, dag, error))
        return false;
    AppendMeshClusterLODExtraVertices(geometry, dag);

    const float extent = std::max({geometry.MaxBounds[0] - geometry.MinBounds[0],
                                   geometry.MaxBounds[1] - geometry.MinBounds[1],
                                   geometry.MaxBounds[2] - geometry.MinBounds[2]});
    if (!std::isfinite(extent) || extent <= 0.0f)
    {
        error = "Cluster mesh bounds are degenerate";
        return false;
    }

    // Bucket projected error so trees can share instanced draws while each group in a cut
    // refines independently. Each stored cut uses the original leaf UVs and vertex streams.
    constexpr std::array kErrorFractions{1.0f / 2048, 1.0f / 1024, 1.0f / 512, 1.0f / 256,
        1.0f / 128, 1.0f / 64, 1.0f / 32, 1.0f / 16, 1.0f / 8};
    static_assert(kErrorFractions.size() + 1 == kMaxForestClusterCuts);
    constexpr size_t kMaxIndexBytes = 64u * 1024u * 1024u;
    const auto manifest = MakeManifest(dag);
    std::vector<ClusterLODCutGroup> input(manifest.Groups.size());
    std::vector<ClusterLODCutDecision> decisions(input.size());
    const ClusterLODCutInstance instance{&manifest, 0, input, decisions};
    uint32 previousCount = static_cast<uint32>(geometry.Indices.size());
    cuts = {{0, previousCount, 0.0f}};
    for (float fraction : kErrorFractions)
    {
        const float errorLimit = extent * fraction;
        for (size_t index = 0; index < input.size(); ++index)
            input[index] = {dag.Groups[index].Error / errorLimit, false, true, true};
        const uint64 indexCount = SelectClusterLODCuts(std::span(&instance, 1), 0, 0) * 3;
        if (indexCount == 0 || indexCount >= previousCount)
            continue;
        if (geometry.Indices.size() + indexCount > kMaxIndexBytes / sizeof(uint32))
            break;

        const auto first = static_cast<uint32>(geometry.Indices.size());
        for (uint32 i = 0; i < dag.Units.size(); ++i)
            if (IsClusterLODUnitDrawn(manifest, i, decisions))
                geometry.Indices.insert(geometry.Indices.end(), dag.Units[i].Indices.begin(), dag.Units[i].Indices.end());
        previousCount = static_cast<uint32>(geometry.Indices.size()) - first;
        cuts.push_back({first, previousCount, errorLimit});
    }
    return true;
}

uint32 SelectForestClusterCut(std::span<const ForestClusterCut> cuts, float coverage, float modelRadius,
                              float sseScale)
{
    for (size_t index = cuts.size(); index > 1; --index)
        if (cuts[index - 1].Error * coverage <= sseScale * modelRadius)
            return static_cast<uint32>(index - 1);
    return 0;
}

} // namespace GameEngine::Engine::Renderer
