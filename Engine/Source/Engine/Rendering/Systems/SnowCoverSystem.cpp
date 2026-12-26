#include "ECSModules/Rendering/Systems/SnowCoverSystem.h"

#include "Assets/AssetManager.h"
#include "Components/GeneratedEntity.h"
#include "Components/Hierarchy.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Weather/SnowGeometry.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <vector>

namespace GameEngine::Engine::Renderer
{
void SnowCoverSystem::Update(ECS::World& world, float32)
{
    if (!m_Services)
        return;
    const auto id = world.GetWorldId();
    const auto* weather = m_Services->FindWorldWeatherWind(id);
    const bool active = weather && weather->Snow.Cover.x * weather->Snow.Optics.w > 0.012f;
    if (!active && !m_Caps.Find(id))
        return;

    auto& caps = m_Caps.GetOrInsert(id);
    auto& meshes = m_Services->GetMeshGPURegistry();
    auto& materials = m_Services->Materials();
    const auto& material = SnowCoverMaterial();
    auto ownsChild = [&](const Cap& cap)
    {
        if (!world.IsValid(cap.Child) || !world.HasComponent<Components::GeneratedEntity>(cap.Child))
            return false;
        const auto* renderer = world.GetComponent<Components::MeshRenderer>(cap.Child);
        return renderer && renderer->modelAssetGuid.ToGuid() == cap.MeshGuid &&
               renderer->materialAssetGuid.ToGuid() == material;
    };
    auto release = [&](Cap& cap)
    {
        if (ownsChild(cap))
            world.DestroyEntityImmediate(cap.Child);
        if (!cap.MeshGuid.IsNull())
            meshes.UnregisterSubmesh({cap.MeshGuid, 0u});
    };
    for (auto& pair : caps)
        pair.second.Seen = false;

    struct Candidate
    {
        ECS::EntityHandle Host;
        double Distance;
    };
    std::vector<Candidate> candidates;
    if (active)
    {
        const auto tree = ECS::ComponentRegistry::FindByName("ProcThreeTree");
        const auto& views = m_Services->Views();
        world.Query<ECS::Read<Components::WorldTransform>>()
            .Without<Components::GeneratedEntity>()
            .Each([&](ECS::EntityHandle host, const Components::WorldTransform& pose)
            {
                const auto* mr = world.GetComponent<Components::MeshRenderer>(host);
                if (mr ? (mr->modelAssetGuid.IsNull() || world.HasComponent<ECS::ComponentDisabled<Components::MeshRenderer>>(host))
                       : (!tree || !world.HasComponent(host, tree)))
                    return;
                if (mr)
                {
                    if (mr->shadowCasting == Components::ShadowCasting::ShadowsOnly)
                        return;
                    const Material* base = materials.Registry().Find(mr->materialAssetGuid.ToGuid());
                    if (!base && mr->meshGpuHandleId)
                    {
                        if (const auto* entry = meshes.Find(Rendering::MeshGPUHandle(mr->meshGpuHandleId)))
                            base = materials.Registry().Find(entry->FollowMaterial);
                    }
                    if (base && (base->GetAlphaMode() != MaterialAlphaMode::Opaque ||
                        Rendering::HasKeyword(base->GetVariantKey().materialKeywords, Rendering::MaterialKeyword::Transmission)))
                        return;
                }
                double nearest = 1e10;
                for (const auto& view : views.GetViews())
                {
                    if (view.worldId != 0 && view.worldId != id)
                        continue;
                    if (const auto* camera = views.FindCameraData(view.cameraId))
                    {
                        const double dx = pose.Position.X - camera->cameraPos.x;
                        const double dy = pose.Position.Y - camera->cameraPos.y;
                        const double dz = pose.Position.Z - camera->cameraPos.z;
                        nearest = std::min(nearest, dx * dx + dy * dy + dz * dz);
                    }
                }
                if (nearest < 48.0 * 48.0)
                    candidates.push_back({host, nearest});
            });
    }
    // Bound close-up mesh memory. Farther receivers retain the regular material response.
    constexpr size_t budget = 32;
    if (candidates.size() > budget)
    {
        std::partial_sort(candidates.begin(), candidates.begin() + budget, candidates.end(),
                          [](const auto& a, const auto& b)
                          { return a.Distance < b.Distance; });
        candidates.resize(budget);
    }
    size_t builds = 0;
    for (const auto& [host, distance] : candidates)
    {
        const auto* pose = world.GetComponent<Components::WorldTransform>(host);
        const auto* mr = world.GetComponent<Components::MeshRenderer>(host);
        auto layers = Rendering::RenderLayerMask::Default();
        const Mesh* source = nullptr;
        std::shared_ptr<Asset> asset;
        ExternalProceduralMeshInfo external{};
        GUID guid{};
        uint64 revision = Hashing::Fnv1a64(pose->Basis.Data(), sizeof(float) * 9, Hashing::kFnv1a64OffsetBasis);
        if (mr)
        {
            layers = mr->RenderLayers;
            revision = Hashing::Fnv1a64Value(revision, layers.Bits);
            guid = mr->modelAssetGuid.ToGuid();
            auto* assets = EngineCore::GetInstance().TryGetAssetManager();
            asset = assets ? assets->GetAsset(guid) : nullptr;
            const auto* model = dynamic_cast<const ModelAsset*>(asset.get());
            if (!model || !model->IsLoaded())
                continue;
            const uint32 index = ResolveSubmeshIndex(guid, *model, *mr);
            if (index >= model->GetMeshCount())
                continue;
            source = &model->GetMesh(index);
            revision = Hashing::Fnv1a64Value(revision, index);
            revision = Hashing::Fnv1a64Value(revision, mr->meshGpuHandleId);
        }
        else
        {
            if (!ResolveExternalCpuMesh(world, host, external) || !external.IsTreeOrFoliage || !external.CpuMesh)
                continue;
            source = external.CpuMesh.get();
            guid = external.MeshGuid;
            revision = Hashing::Fnv1a64Value(revision, external.GeometryRevision);
        }
        auto& cap = caps.GetOrInsert(host);
        cap.Seen = true;
        if (cap.Source == guid && cap.Revision == revision && (cap.MeshGuid.IsNull() || ownsChild(cap)))
            continue;
        if (builds >= 2)
            continue;
        ++builds;
        release(cap);
        cap = {};
        cap.Seen = true;
        cap.Source = guid;
        cap.Revision = revision;
        auto mesh = BuildSnowCover(*source, pose->Basis, !mr);
        if (mesh.Indices.empty())
            continue;
        if (!materials.Registry().Find(material))
        {
            auto doc = MaterialDocument::CreateDefaultPBR("Snow cover");
            doc.vertexModifier = "VertexModifiers/snow_cover.glsl";
            doc.surfaceShader = "Surfaces/snow_cover.glsl";
            doc.doubleSided = true;
            doc.alphaMode = MaterialAlphaMode::Mask;
            if (!materials.RegisterMaterialFromDocument(material, doc))
                continue;
        }
        cap.MeshGuid = GUID::Derive(material, std::to_string(id) + "/" + std::to_string(host.Bits()));
        const auto handle = meshes.RegisterSubmesh({cap.MeshGuid, 0u}, mesh, true);
        if (!handle.IsValid())
            continue;
        Components::MeshRenderer renderer{};
        renderer.modelAssetGuid.Set(cap.MeshGuid);
        renderer.meshGpuHandleId = handle.id;
        renderer.materialAssetGuid.Set(material);
        renderer.RenderLayers = layers;
        renderer.shadowCasting = Components::ShadowCasting::On;
        renderer.receiveShadows = true;
        cap.Child = world.CreateEntity();
        world.AddComponentImmediate(cap.Child, Components::GeneratedEntity{});
        world.AddComponentImmediate(cap.Child, Components::Parent{host});
        world.AddComponentImmediate(cap.Child, Components::Transform{});
        world.AddComponentImmediate(cap.Child, renderer);
    }
    caps.EraseIf([&](const ECS::EntityHandle&, Cap& cap)
                 {
        if (cap.Seen)
            return false;
        release(cap);
        return true; });
    if (!active)
        m_Caps.Erase(id);
}
} // namespace GameEngine::Engine::Renderer
