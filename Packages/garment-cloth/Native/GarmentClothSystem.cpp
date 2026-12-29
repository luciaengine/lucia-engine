#include "GarmentClothSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "GarmentCloth.h"
#include "GarmentClothComponent.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace GameEngine::GarmentCloth
{
namespace
{

constexpr float kMaxStepDt = 0.05f;

struct EntityKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityBits = 0u;

    bool operator==(const EntityKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& key) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, key.WorldId);
        h = Hashing::HashCombine(h, key.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct SessionEntry
{
    GarmentClothSession Session;
    std::uint64_t SettingsHash = 0u;
    std::uint64_t GeometryRevision = 0u;
    bool Initialized = false;
    bool SeenThisFrame = false;
};

std::mutex g_SessionMutex;
std::unordered_map<EntityKey, SessionEntry, EntityKeyHash> g_Sessions;

std::uint64_t HashFloatBits(std::uint64_t seed, float value) noexcept
{
    const float safe = std::isfinite(value) ? value : 0.0f;
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &safe, sizeof(bits));
    return Hashing::HashCombine(seed, bits);
}

GarmentClothSettings ToSessionSettings(const Components::GarmentCloth& comp) noexcept
{
    GarmentClothSettings settings{};
    settings.Preset = static_cast<GarmentPreset>(comp.Preset);
    settings.HandleCount = comp.HandleCount;
    settings.VbdIterations = comp.VbdIterations;
    settings.StretchStiffness = comp.StretchStiffness;
    settings.ContactRadius = comp.ContactRadius;
    settings.PatternMinAngleDegrees = comp.PatternMinAngleDegrees;
    settings.PatternMaxArea = comp.PatternMaxArea;
    settings.IncludeDartSeams = comp.IncludeDartSeams;
    settings.EnableHandProbe = comp.EnableHandProbe;
    settings.HandProbeStrength = comp.HandProbeStrength;
    settings.Sanitize();
    return settings;
}

std::uint64_t HashSettings(const GarmentClothSettings& s) noexcept
{
    std::uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(s.Preset));
    h = Hashing::HashCombine(h, s.HandleCount);
    h = Hashing::HashCombine(h, s.VbdIterations);
    h = HashFloatBits(h, s.StretchStiffness);
    h = HashFloatBits(h, s.ContactRadius);
    h = HashFloatBits(h, s.PatternMinAngleDegrees);
    h = HashFloatBits(h, s.PatternMaxArea);
    h = Hashing::HashCombine(h, s.IncludeDartSeams ? 1u : 0u);
    h = Hashing::HashCombine(h, s.EnableHandProbe ? 1u : 0u);
    h = HashFloatBits(h, s.HandProbeStrength);
    return h;
}

Mathematics::Vector4 PresetFabricColor(GarmentPreset preset) noexcept
{
    switch (preset)
    {
    case GarmentPreset::PanelSkirt:
        return Mathematics::Vector4{0.62f, 0.24f, 0.28f, 1.0f};
    case GarmentPreset::TunicCape:
        return Mathematics::Vector4{0.20f, 0.34f, 0.56f, 1.0f};
    case GarmentPreset::FlowingBanner:
        return Mathematics::Vector4{0.78f, 0.58f, 0.22f, 1.0f};
    case GarmentPreset::TailoredSleeve:
        return Mathematics::Vector4{0.32f, 0.44f, 0.36f, 1.0f};
    default:
        return Mathematics::Vector4{0.58f, 0.56f, 0.52f, 1.0f};
    }
}

std::shared_ptr<Mesh> BuildClothRenderMesh(const GarmentClothSession& session,
                                           Mathematics::BoundingBox& outBounds)
{
    const GarmentMesh& src = session.GetRenderMesh();
    const std::vector<Vector3>& positions =
        session.GetDeformedPositions().size() == src.Positions.size()
            ? session.GetDeformedPositions()
            : src.Positions;

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "GarmentCloth";
    const std::size_t vertCount = positions.size();
    mesh->Vertices.reserve(vertCount);
    mesh->Indices.reserve(src.Indices.size());

    for (std::size_t i = 0; i < vertCount; ++i)
    {
        Vertex v{};
        v.Position[0] = std::isfinite(positions[i].x) ? positions[i].x : 0.0f;
        v.Position[1] = std::isfinite(positions[i].y) ? positions[i].y : 0.0f;
        v.Position[2] = std::isfinite(positions[i].z) ? positions[i].z : 0.0f;
        if (i < src.UVs.size())
        {
            v.TexCoords[0] = src.UVs[i].x;
            v.TexCoords[1] = src.UVs[i].y;
        }
        mesh->Vertices.push_back(v);
    }

    const std::uint32_t maxIndex = static_cast<std::uint32_t>(vertCount);
    const std::size_t triCount = src.Indices.size() / 3u;
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = src.Indices[t * 3u + 0u];
        const std::uint32_t i1 = src.Indices[t * 3u + 1u];
        const std::uint32_t i2 = src.Indices[t * 3u + 2u];
        if (i0 < maxIndex && i1 < maxIndex && i2 < maxIndex)
        {
            mesh->Indices.push_back(i0);
            mesh->Indices.push_back(i1);
            mesh->Indices.push_back(i2);
        }
    }

    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(*mesh);
    for (Vertex& v : mesh->Vertices)
    {
        const Mathematics::Vector3 n(v.Normal[0], v.Normal[1], v.Normal[2]);
        const Mathematics::Vector3 refUp = (std::fabs(n.y) < 0.9f)
            ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
            : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        const Mathematics::Vector3 tangent =
            Mathematics::Vector3::Cross(refUp, n).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        v.Tangent[0] = tangent.x;
        v.Tangent[1] = tangent.y;
        v.Tangent[2] = tangent.z;
        v.Tangent[3] = 1.0f;
    }

    outBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = outBounds.center.x - outBounds.halfExtents.x;
    mesh->MinBounds[1] = outBounds.center.y - outBounds.halfExtents.y;
    mesh->MinBounds[2] = outBounds.center.z - outBounds.halfExtents.z;
    mesh->MaxBounds[0] = outBounds.center.x + outBounds.halfExtents.x;
    mesh->MaxBounds[1] = outBounds.center.y + outBounds.halfExtents.y;
    mesh->MaxBounds[2] = outBounds.center.z + outBounds.halfExtents.z;
    return mesh;
}

} // namespace

GarmentClothSystem::GarmentClothSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

void GarmentClothSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;

    m_ChangedCasters.clear();
    auto& meshService = Engine::Renderer::ProceduralMeshInstanceService::Get();

    std::vector<EntityKey> staleKeys;
    {
        std::lock_guard<std::mutex> lock(g_SessionMutex);
        for (auto& [key, entry] : g_Sessions)
        {
            if (key.WorldId == worldId)
                entry.SeenThisFrame = false;
        }

        world.Query<ECS::Read<Components::GarmentCloth>, ECS::Read<Components::WorldTransform>>().Each(
            [&](ECS::EntityHandle entity,
                const Components::GarmentCloth& comp,
                const Components::WorldTransform& worldTransform)
            {
                if (!ECS::Entity(&world, entity).IsEnabled<Components::GarmentCloth>())
                    return;

                const GarmentClothSettings settings = ToSessionSettings(comp);
                const std::uint64_t settingsHash = HashSettings(settings);
                const EntityKey key{worldId, entity.Bits()};
                SessionEntry& entry = g_Sessions[key];
                entry.SeenThisFrame = true;

                bool meshChanged = false;
                if (!entry.Initialized || entry.SettingsHash != settingsHash)
                {
                    entry.Session.Rebuild(settings);
                    entry.SettingsHash = settingsHash;
                    entry.Initialized = true;
                    meshChanged = true;
                }

                if (comp.Enabled && dt > 0.0f)
                {
                    entry.Session.StepSimulation(dt);
                    meshChanged = true;
                }

                if (meshChanged || entry.GeometryRevision == 0u)
                {
                    ++entry.GeometryRevision;
                    Mathematics::BoundingBox localBounds{};
                    std::shared_ptr<Mesh> cpuMesh = BuildClothRenderMesh(entry.Session, localBounds);

                    Engine::Renderer::ProceduralMeshPayload payload{};
                    payload.CpuMesh = std::move(cpuMesh);
                    payload.LocalBounds = localBounds;
                    payload.GeometryRevision = entry.GeometryRevision;
                    payload.BaseColor = PresetFabricColor(settings.Preset);
                    payload.Roughness = 0.84f;
                    payload.Metallic = 0.0f;
                    payload.DoubleSided = true;
                    payload.IsTreeOrFoliage = false;
                    payload.CastsShadows = true;

                    meshService.UpsertEntityMesh(kProceduralProviderId,
                                                 m_RenderServices,
                                                 world,
                                                 entity,
                                                 worldTransform,
                                                 payload,
                                                 &m_ChangedCasters);
                }
            });

        for (auto it = g_Sessions.begin(); it != g_Sessions.end();)
        {
            if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
            {
                staleKeys.push_back(it->first);
                it = g_Sessions.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    for (const EntityKey& key : staleKeys)
    {
        meshService.ReleaseEntity(kProceduralProviderId,
                                  key.WorldId,
                                  ECS::EntityHandle::FromBits(key.EntityBits),
                                  m_RenderServices);
    }

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

void GarmentClothSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_SessionMutex);
    g_Sessions.erase(EntityKey{worldId, entity.Bits()});
}

void GarmentClothSystem::ClearWorld(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(g_SessionMutex);
    for (auto it = g_Sessions.begin(); it != g_Sessions.end();)
    {
        if (it->first.WorldId == worldId)
            it = g_Sessions.erase(it);
        else
            ++it;
    }
}

bool GarmentClothSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_SessionMutex);
        if (!g_Sessions.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::GarmentCloth>>().Count() != 0u;
}

void GarmentClothSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_SessionMutex);
    g_Sessions.clear();
}

} // namespace GameEngine::GarmentCloth
