#include "TreadmarksExtractionSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "TreadmarksComponent.h"
#include "TreadmarksMeshBuilder.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace GameEngine::Treadmarks
{
namespace
{

void MaterialForSurfaceKind(SurfaceKind kind, Mathematics::Vector4& outColor, float& outRoughness)
{
    switch (kind)
    {
    case SurfaceKind::Asphalt:
        outColor = {0.19f, 0.20f, 0.22f, 1.0f};
        outRoughness = 0.78f;
        break;
    case SurfaceKind::Snow:
        outColor = {0.91f, 0.94f, 0.99f, 1.0f};
        outRoughness = 0.85f;
        break;
    case SurfaceKind::Clay:
        outColor = {0.43f, 0.30f, 0.21f, 1.0f};
        outRoughness = 0.42f;
        break;
    case SurfaceKind::Dust:
        outColor = {0.78f, 0.69f, 0.55f, 1.0f};
        outRoughness = 0.90f;
        break;
    case SurfaceKind::Leaves:
        outColor = {0.56f, 0.34f, 0.18f, 1.0f};
        outRoughness = 0.78f;
        break;
    case SurfaceKind::Puddle:
        outColor = {0.35f, 0.40f, 0.44f, 1.0f};
        outRoughness = 0.10f;
        break;
    }
}

std::shared_ptr<Mesh> ConvertToEngineMesh(const TreadmarksField& field)
{
    const TreadmarksMeshData data = BuildTreadmarksMesh(field);
    const std::size_t vertCount = data.Positions.size() / 3u;
    if (vertCount == 0u || data.Indices.empty())
        return nullptr;

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "TreadmarksSurface";
    mesh->Vertices.resize(vertCount);
    for (std::size_t i = 0u; i < vertCount; ++i)
    {
        auto& v = mesh->Vertices[i];
        v.Position[0] = data.Positions[i * 3u + 0u];
        v.Position[1] = data.Positions[i * 3u + 1u];
        v.Position[2] = data.Positions[i * 3u + 2u];
        v.Normal[0] = data.Normals[i * 3u + 0u];
        v.Normal[1] = data.Normals[i * 3u + 1u];
        v.Normal[2] = data.Normals[i * 3u + 2u];
        v.TexCoords[0] = data.Uvs[i * 2u + 0u];
        v.TexCoords[1] = data.Uvs[i * 2u + 1u];
        v.Tangent[0] = 1.0f;
        v.Tangent[1] = 0.0f;
        v.Tangent[2] = 0.0f;
        v.Tangent[3] = 1.0f;
    }
    mesh->Indices.assign(data.Indices.begin(), data.Indices.end());
    return mesh;
}

} // namespace

TreadmarksExtractionSystem::TreadmarksExtractionSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

TreadmarksExtractionSystem::~TreadmarksExtractionSystem() = default;

bool TreadmarksExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::TreadmarksSurface>>().Count() != 0u;
}

void TreadmarksExtractionSystem::Update(ECS::World& world, float deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    FlatSet<std::uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;
    std::vector<std::pair<ECS::EntityHandle, Components::TreadmarksSurface>> updatedComponents;

    world.Query<ECS::Read<Components::TreadmarksSurface>>().Each(
        [&](ECS::EntityHandle entity, const Components::TreadmarksSurface& rawComp)
        {
            const std::uint64_t entityBits = entity.Bits();
            seenEntities.Insert(entityBits);

            Components::TreadmarksSurface comp = rawComp;
            const EntityKey key{worldId, entityBits};
            CachedSurface* entry = m_Cache.Find(key);

            const bool configChanged =
                !entry ||
                entry->Kind != comp.Kind ||
                entry->Resolution != comp.Resolution ||
                entry->Levels != comp.Levels ||
                std::fabs(entry->CellSize - comp.CellSize) > 1e-6f ||
                std::fabs(entry->MaxSink - comp.MaxSink) > 1e-6f ||
                std::fabs(entry->Wetness - comp.Wetness) > 1e-6f ||
                std::fabs(entry->SnowCohesion - comp.SnowCohesion) > 1e-6f ||
                std::fabs(entry->WeatherRefillRate - comp.WeatherRefillRate) > 1e-6f;

            bool dirty = false;
            if (configChanged)
            {
                TreadmarksConfig cfg{};
                cfg.Kind = comp.Kind;
                cfg.Resolution = std::clamp(comp.Resolution, 32u, 256u);
                cfg.Levels = std::clamp(comp.Levels, 1u, 4u);
                cfg.CellSize = std::max(0.005f, comp.CellSize);
                cfg.MaxSink = std::max(0.001f, comp.MaxSink);
                cfg.Wetness = std::clamp(comp.Wetness, 0.0f, 1.0f);
                cfg.SnowCohesion = std::clamp(comp.SnowCohesion, 0.0f, 1.0f);
                cfg.WeatherRefillRate = std::max(0.0f, comp.WeatherRefillRate);

                CachedSurface fresh{TreadmarksField{cfg}};
                fresh.Kind = comp.Kind;
                fresh.Resolution = comp.Resolution;
                fresh.Levels = comp.Levels;
                fresh.CellSize = comp.CellSize;
                fresh.MaxSink = comp.MaxSink;
                fresh.Wetness = comp.Wetness;
                fresh.SnowCohesion = comp.SnowCohesion;
                fresh.WeatherRefillRate = comp.WeatherRefillRate;
                fresh.LastActionNonce = comp.ActionNonce;
                fresh.GeometryRevision = entry ? entry->GeometryRevision : 0u;
                entry = &m_Cache.InsertOrAssign(key, std::move(fresh));
                dirty = true;
            }

            if (comp.ActionNonce != entry->LastActionNonce)
            {
                entry->LastActionNonce = comp.ActionNonce;
                switch (comp.PendingAction)
                {
                case 1u:
                {
                    ContactSample s{};
                    s.Kind = comp.DemoContact;
                    s.Tread = comp.DefaultTread;
                    s.Sole = comp.DefaultSole;
                    s.X = 0.0f;
                    s.Z = 0.0f;
                    s.Impact = 0.65f;
                    entry->Field.Stamp(s, 0u);
                    dirty = true;
                    break;
                }
                case 2u:
                {
                    ContactSample w{};
                    w.Kind = ContactKind::Tyre;
                    w.Tread = comp.DefaultTread;
                    w.Speed = 2.0f;
                    w.X = 0.0f;
                    for (int i = 0; i <= 12; ++i)
                    {
                        w.Z = 0.48f - static_cast<float>(i) * 0.08f;
                        entry->Field.Track(0u, w, i == 12);
                    }
                    entry->Field.Update(1.0f / 60.0f);
                    dirty = true;
                    break;
                }
                case 3u:
                    entry->Field.Clear();
                    dirty = true;
                    break;
                default:
                    break;
                }
            }

            if (entry->Field.IsActive() && deltaTime > 0.0f)
            {
                entry->Field.Update(deltaTime);
                dirty = true;
            }

            if (dirty || !entry->CpuMesh)
            {
                auto mesh = ConvertToEngineMesh(entry->Field);
                if (mesh)
                {
                    entry->CpuMesh = std::move(mesh);
                    ++entry->GeometryRevision;
                    Components::LocalBounds lb{};
                    lb.Box = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*entry->CpuMesh);
                    updatedBounds.emplace_back(entity, lb);
                }

                const std::uint32_t stamps = entry->Field.GetStampCount();
                const float maxSink = entry->Field.GetMaxSinkDepth();
                const float vol = entry->Field.GetTotalDisplacedVolume();
                if (comp.LastStampCount != stamps ||
                    std::fabs(comp.LastMaxSink - maxSink) > 1e-5f ||
                    std::fabs(comp.LastDisplacedVolume - vol) > 1e-6f)
                {
                    comp.LastStampCount = stamps;
                    comp.LastMaxSink = maxSink;
                    comp.LastDisplacedVolume = vol;
                    updatedComponents.emplace_back(entity, comp);
                }
            }

            if (!entry->CpuMesh)
                return;

            Components::WorldTransform worldTransform{};
            if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
            {
                worldTransform = *wt;
            }
            else if (const auto* tf = world.GetComponent<Components::Transform>(entity))
            {
                worldTransform.Position = tf->Position;
                worldTransform.Basis = tf->Basis;
                worldTransform.Version = 1u;
            }

            Mathematics::Vector4 baseColor{};
            float roughness = 0.78f;
            MaterialForSurfaceKind(comp.Kind, baseColor, roughness);

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = entry->CpuMesh;
            payload.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*entry->CpuMesh);
            payload.GeometryRevision = entry->GeometryRevision;
            payload.BaseColor = baseColor;
            payload.Roughness = roughness;
            payload.Metallic = 0.0f;
            payload.DoubleSided = true;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kTreadmarksProviderId,
                m_RenderServices,
                world,
                entity,
                worldTransform,
                payload,
                &m_ChangedCasters);
        });

    for (const auto& [entity, comp] : updatedComponents)
        world.AddComponentImmediate(entity, comp);

    for (const auto& [entity, lb] : updatedBounds)
        world.AddComponent(entity, lb);

    m_Cache.EraseIf([worldId, &seenEntities](const EntityKey& key, const CachedSurface&) {
        return key.WorldId == worldId && !seenEntities.Contains(key.EntityBits);
    });

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::Treadmarks
