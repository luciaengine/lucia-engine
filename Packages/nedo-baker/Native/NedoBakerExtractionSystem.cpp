#include "NedoBakerExtractionSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "NedoBakerService.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>
#include <vector>

namespace GameEngine::NedoBaker
{
namespace
{

std::shared_ptr<Mesh> BuildInterpolatedClothMesh(const std::vector<float>& allPos,
                                                 std::uint32_t frames,
                                                 std::uint32_t verts,
                                                 const std::vector<std::uint32_t>& tris,
                                                 float framePos)
{
    if (frames == 0u || verts == 0u || tris.size() < 3u)
        return nullptr;

    const float clamped = std::clamp(framePos, 0.0f, static_cast<float>(frames - 1u));
    const std::uint32_t f0 = static_cast<std::uint32_t>(std::floor(clamped));
    const std::uint32_t f1 = std::min(f0 + 1u, frames - 1u);
    const float alpha = clamped - static_cast<float>(f0);
    const std::size_t stride = static_cast<std::size_t>(verts) * 3u;
    if ((static_cast<std::size_t>(f1) + 1u) * stride > allPos.size())
        return nullptr;

    const float* p0 = allPos.data() + static_cast<std::size_t>(f0) * stride;
    const float* p1 = allPos.data() + static_cast<std::size_t>(f1) * stride;

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "NedoCloth";
    mesh->Vertices.resize(verts);
    for (std::uint32_t i = 0u; i < verts; ++i)
    {
        auto& v = mesh->Vertices[i];
        const std::size_t o = static_cast<std::size_t>(i) * 3u;
        v.Position[0] = p0[o + 0u] * (1.0f - alpha) + p1[o + 0u] * alpha;
        v.Position[1] = p0[o + 1u] * (1.0f - alpha) + p1[o + 1u] * alpha;
        v.Position[2] = p0[o + 2u] * (1.0f - alpha) + p1[o + 2u] * alpha;
        v.Normal[0] = 0.0f;
        v.Normal[1] = 1.0f;
        v.Normal[2] = 0.0f;
        v.TexCoords[0] = static_cast<float>(i % 33u) / 32.0f;
        v.TexCoords[1] = static_cast<float>(i / 33u) / 24.0f;
        v.Tangent[0] = 1.0f;
        v.Tangent[1] = 0.0f;
        v.Tangent[2] = 0.0f;
        v.Tangent[3] = 1.0f;
    }

    mesh->Indices.reserve(tris.size());
    for (std::uint32_t idx : tris)
    {
        if (idx < verts)
            mesh->Indices.push_back(idx);
    }
    const std::size_t usable = (mesh->Indices.size() / 3u) * 3u;
    mesh->Indices.resize(usable);
    if (mesh->Indices.empty())
        return nullptr;

    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(*mesh);
    return mesh;
}

} // namespace

NedoBakerExtractionSystem::NedoBakerExtractionSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

NedoBakerExtractionSystem::~NedoBakerExtractionSystem() = default;

bool NedoBakerExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::NedoBaker>>().Count() != 0u;
}

void NedoBakerExtractionSystem::Update(ECS::World& world, float deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    FlatSet<std::uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;
    std::vector<std::pair<ECS::EntityHandle, Components::NedoBaker>> updatedComponents;

    world.Query<ECS::Read<Components::NedoBaker>>().Each(
        [&](ECS::EntityHandle entity, const Components::NedoBaker& rawComp)
        {
            const std::uint64_t entityBits = entity.Bits();
            seenEntities.Insert(entityBits);

            Components::NedoBaker comp = rawComp;
            const EntityKey key{worldId, entityBits};
            CachedCloth* entry = m_Cache.Find(key);
            const std::string customPath(comp.CustomScenePath);
            const std::string outDir(comp.LastOutputDir);

            const bool sourceChanged =
                !entry ||
                entry->Preset != comp.Preset ||
                entry->CustomScenePath != customPath ||
                entry->OutputDir != outDir ||
                entry->BakeRevision != comp.BakeRevision;

            if (sourceChanged)
            {
                CachedCloth fresh{};
                fresh.Preset = comp.Preset;
                fresh.CustomScenePath = customPath;
                fresh.OutputDir = outDir;
                fresh.BakeRevision = comp.BakeRevision;
                std::string err;

                if (!outDir.empty() &&
                    NedoBakerService::LoadAllBakeFrames(outDir, fresh.Frames, fresh.Vertices, fresh.Fps,
                                                        fresh.AllPositionsXyz, fresh.Triangles, err))
                {
                    fresh.UsingBakedFrames = true;
                }
                else
                {
                    std::vector<float> restPos;
                    if (NedoBakerService::LoadRestPoseMesh(comp.Preset, customPath, restPos, fresh.Triangles, err) &&
                        !restPos.empty())
                    {
                        fresh.UsingBakedFrames = false;
                        fresh.Frames = 1u;
                        fresh.Vertices = static_cast<std::uint32_t>(restPos.size() / 3u);
                        fresh.Fps = 30.0f;
                        fresh.AllPositionsXyz = std::move(restPos);
                    }
                }
                fresh.LastFrame = -1.0f;
                fresh.GeometryRevision = entry ? entry->GeometryRevision : 0u;
                entry = &m_Cache.InsertOrAssign(key, std::move(fresh));
            }

            if (entry->UsingBakedFrames && entry->Frames > 1u && comp.Playing && deltaTime > 0.0f && comp.PlaybackSpeed > 0.0f)
            {
                const float maxFrame = static_cast<float>(entry->Frames - 1u);
                const float step = deltaTime * std::max(1.0f, entry->Fps) * comp.PlaybackSpeed;
                comp.CurrentFrame += step;
                if (comp.LoopPlayback)
                {
                    const float len = static_cast<float>(entry->Frames);
                    comp.CurrentFrame = std::fmod(comp.CurrentFrame, len);
                    if (comp.CurrentFrame < 0.0f)
                        comp.CurrentFrame += len;
                }
                else if (comp.CurrentFrame >= maxFrame)
                {
                    comp.CurrentFrame = maxFrame;
                    comp.Playing = false;
                }
                updatedComponents.emplace_back(entity, comp);
            }

            const float desiredFrame =
                (entry->Frames > 1u) ? std::clamp(comp.CurrentFrame, 0.0f, static_cast<float>(entry->Frames - 1u)) : 0.0f;

            if (!entry->CpuMesh || std::fabs(desiredFrame - entry->LastFrame) > 0.01f)
            {
                auto mesh = BuildInterpolatedClothMesh(
                    entry->AllPositionsXyz, entry->Frames, entry->Vertices, entry->Triangles, desiredFrame);
                if (mesh)
                {
                    entry->CpuMesh = std::move(mesh);
                    entry->LastFrame = desiredFrame;
                    ++entry->GeometryRevision;

                    Components::LocalBounds lb{};
                    lb.Box = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*entry->CpuMesh);
                    updatedBounds.emplace_back(entity, lb);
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

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = entry->CpuMesh;
            payload.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*entry->CpuMesh);
            payload.GeometryRevision = entry->GeometryRevision;
            payload.BaseColor = {0.76f, 0.72f, 0.67f, 1.0f};
            payload.Roughness = 0.78f;
            payload.Metallic = 0.0f;
            payload.DoubleSided = true;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kNedoBakerProviderId,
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

    m_Cache.EraseIf([worldId, &seenEntities](const EntityKey& key, const CachedCloth&) {
        return key.WorldId == worldId && !seenEntities.Contains(key.EntityBits);
    });

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::NedoBaker
