#include "FireSimulationSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Fnv1a.h"
#include "VolumetricFireParams.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <numbers>

namespace GameEngine::FireSimulation
{
namespace
{

constexpr std::size_t kMaxPlumeFlameCards = 48u;
constexpr std::size_t kMaxEmberShards = 16u;
constexpr std::uint32_t kBaseDiscSegments = 8u;
constexpr std::uint32_t kCentralConeSegments = 8u;
constexpr float kMaxFrameDeltaSeconds = 0.25f;

struct StatsKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityBits = 0u;

    bool operator==(const StatsKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }
};

struct StatsKeyHash
{
    std::size_t operator()(const StatsKey& k) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
        h = Hashing::HashCombine(h, k.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

std::mutex g_StatsMutex;
std::unordered_map<StatsKey, ActiveFireStats, StatsKeyHash> g_ActiveStats;

std::uint64_t HashFloat(std::uint64_t seed, float value) noexcept
{
    const float normalized = (value == 0.0f) ? 0.0f : value;
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &normalized, sizeof(bits));
    return Hashing::HashCombine(seed, bits);
}

void PublishActiveStats(std::uint64_t worldId, ECS::EntityHandle entity, const ActiveFireStats& stats)
{
    if (!entity.IsValid())
        return;
    std::lock_guard<std::mutex> lock(g_StatsMutex);
    g_ActiveStats[StatsKey{worldId, entity.Bits()}] = stats;
}

std::uint32_t AppendVertex(Mesh& mesh,
                           float px, float py, float pz,
                           float u, float v,
                           float cr, float cg, float cb, float ca)
{
    Vertex vert{};
    vert.Position[0] = px;
    vert.Position[1] = py;
    vert.Position[2] = pz;
    vert.Normal[0] = 0.0f;
    vert.Normal[1] = 1.0f;
    vert.Normal[2] = 0.0f;
    vert.TexCoords[0] = u;
    vert.TexCoords[1] = v;
    vert.Tangent[0] = 1.0f;
    vert.Tangent[1] = 0.0f;
    vert.Tangent[2] = 0.0f;
    vert.Tangent[3] = 1.0f;
    const auto idx = static_cast<std::uint32_t>(mesh.Vertices.size());
    mesh.Vertices.push_back(vert);
    mesh.Color0.push_back(std::clamp(cr, 0.0f, 1.0f));
    mesh.Color0.push_back(std::clamp(cg, 0.0f, 1.0f));
    mesh.Color0.push_back(std::clamp(cb, 0.0f, 1.0f));
    mesh.Color0.push_back(std::clamp(ca, 0.0f, 1.0f));
    return idx;
}

void AppendTriangle(Mesh& mesh, std::uint32_t i0, std::uint32_t i1, std::uint32_t i2)
{
    mesh.Indices.push_back(i0);
    mesh.Indices.push_back(i1);
    mesh.Indices.push_back(i2);
}

void EvaluateEmberTint(float kelvin, float intensity, float& outR, float& outG, float& outB)
{
    const ColorLinear bb = EvaluateBlackbodyColor(kelvin);
    const float peak = std::max({bb.r, bb.g, bb.b, 0.001f});
    const float gain = std::clamp(0.45f + 0.55f * intensity, 0.2f, 1.0f);
    outR = std::clamp((bb.r / peak) * gain, 0.0f, 1.0f);
    outG = std::clamp((bb.g / peak) * gain, 0.0f, 1.0f);
    outB = std::clamp((bb.b / peak) * gain, 0.0f, 1.0f);
}

void AppendCharredEmberDisc(Mesh& mesh, float radiusX, float radiusZ, float height, bool hasActiveFire)
{
    const float r = hasActiveFire ? 0.55f : 0.28f;
    const float g = hasActiveFire ? 0.16f : 0.08f;
    const float b = hasActiveFire ? 0.04f : 0.03f;

    const std::uint32_t centerIdx = AppendVertex(mesh, 0.0f, height, 0.0f, 0.5f, 0.5f, r, g, b, 1.0f);
    const std::uint32_t ringStart = static_cast<std::uint32_t>(mesh.Vertices.size());

    for (std::uint32_t s = 0u; s < kBaseDiscSegments; ++s)
    {
        const float angle = (static_cast<float>(s) / static_cast<float>(kBaseDiscSegments)) *
                            (2.0f * std::numbers::pi_v<float>);
        const float c = std::cos(angle);
        const float sn = std::sin(angle);
        AppendVertex(mesh,
                     c * radiusX,
                     0.0f,
                     sn * radiusZ,
                     0.5f + 0.5f * c,
                     0.5f + 0.5f * sn,
                     0.18f, 0.06f, 0.03f, 1.0f);
    }

    for (std::uint32_t s = 0u; s < kBaseDiscSegments; ++s)
    {
        const std::uint32_t i0 = ringStart + s;
        const std::uint32_t i1 = ringStart + ((s + 1u) % kBaseDiscSegments);
        AppendTriangle(mesh, centerIdx, i1, i0);
    }
}

void AppendTaperedCone(Mesh& mesh,
                       float baseX, float baseY, float baseZ,
                       float baseRadiusX, float baseRadiusZ,
                       float height,
                       float shearX, float shearZ,
                       float baseR, float baseG, float baseB,
                       float tipR, float tipG, float tipB)
{
    const std::uint32_t tipIdx = AppendVertex(
        mesh,
        baseX + shearX,
        baseY + height,
        baseZ + shearZ,
        0.5f, 1.0f,
        tipR, tipG, tipB, 1.0f);

    const std::uint32_t ringStart = static_cast<std::uint32_t>(mesh.Vertices.size());
    for (std::uint32_t s = 0u; s < kCentralConeSegments; ++s)
    {
        const float u = static_cast<float>(s) / static_cast<float>(kCentralConeSegments);
        const float angle = u * (2.0f * std::numbers::pi_v<float>);
        AppendVertex(mesh,
                     baseX + std::cos(angle) * baseRadiusX,
                     baseY,
                     baseZ + std::sin(angle) * baseRadiusZ,
                     u, 0.0f,
                     baseR, baseG, baseB, 1.0f);
    }

    for (std::uint32_t s = 0u; s < kCentralConeSegments; ++s)
    {
        const std::uint32_t i0 = ringStart + s;
        const std::uint32_t i1 = ringStart + ((s + 1u) % kCentralConeSegments);
        AppendTriangle(mesh, i0, i1, tipIdx);
    }
}

void AppendTaperedFlameCard(Mesh& mesh,
                            float baseX, float baseY, float baseZ,
                            float dirX, float dirZ,
                            float halfWidth,
                            float height,
                            float shearX, float shearZ,
                            float baseR, float baseG, float baseB,
                            float tipR, float tipG, float tipB)
{
    const float tipHalfWidth = halfWidth * 0.2f;
    const std::uint32_t bl = AppendVertex(
        mesh, baseX - dirX * halfWidth, baseY, baseZ - dirZ * halfWidth,
        0.0f, 0.0f, baseR, baseG, baseB, 1.0f);
    const std::uint32_t br = AppendVertex(
        mesh, baseX + dirX * halfWidth, baseY, baseZ + dirZ * halfWidth,
        1.0f, 0.0f, baseR, baseG, baseB, 1.0f);
    const std::uint32_t tr = AppendVertex(
        mesh, baseX + shearX + dirX * tipHalfWidth, baseY + height, baseZ + shearZ + dirZ * tipHalfWidth,
        0.65f, 1.0f, tipR, tipG, tipB, 1.0f);
    const std::uint32_t tl = AppendVertex(
        mesh, baseX + shearX - dirX * tipHalfWidth, baseY + height, baseZ + shearZ - dirZ * tipHalfWidth,
        0.35f, 1.0f, tipR, tipG, tipB, 1.0f);

    AppendTriangle(mesh, bl, br, tr);
    AppendTriangle(mesh, bl, tr, tl);
}

void AppendEmberShard(Mesh& mesh,
                      float cx, float cy, float cz,
                      float radius,
                      float r, float g, float b)
{
    const std::uint32_t top = AppendVertex(mesh, cx, cy + radius, cz, 0.5f, 1.0f, r, g, b, 1.0f);
    const std::uint32_t bot = AppendVertex(mesh, cx, cy - radius, cz, 0.5f, 0.0f, r, g, b, 1.0f);
    const std::uint32_t px = AppendVertex(mesh, cx + radius, cy, cz, 1.0f, 0.5f, r, g, b, 1.0f);
    const std::uint32_t nx = AppendVertex(mesh, cx - radius, cy, cz, 0.0f, 0.5f, r, g, b, 1.0f);
    const std::uint32_t pz = AppendVertex(mesh, cx, cy, cz + radius, 0.5f, 0.5f, r, g, b, 1.0f);
    const std::uint32_t nz = AppendVertex(mesh, cx, cy, cz - radius, 0.5f, 0.5f, r, g, b, 1.0f);

    AppendTriangle(mesh, px, pz, top);
    AppendTriangle(mesh, pz, nx, top);
    AppendTriangle(mesh, nx, nz, top);
    AppendTriangle(mesh, nz, px, top);

    AppendTriangle(mesh, pz, px, bot);
    AppendTriangle(mesh, nx, pz, bot);
    AppendTriangle(mesh, nz, nx, bot);
    AppendTriangle(mesh, px, nz, bot);
}

} // namespace

std::uint64_t HashFireSimulationComponent(const Components::FireSimulation& comp) noexcept
{
    std::uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, comp.Enabled ? 1ull : 0ull);
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(comp.Preset));
    h = Hashing::HashCombine(h, comp.GridWidth);
    h = Hashing::HashCombine(h, comp.GridHeight);
    h = HashFloat(h, comp.CellSize);
    h = Hashing::HashCombine(h, comp.Seed);
    h = HashFloat(h, comp.WindX);
    h = HashFloat(h, comp.WindZ);
    h = HashFloat(h, comp.HeatDiffusionRate);
    h = HashFloat(h, comp.WindHeatBias);
    h = HashFloat(h, comp.HeatCoolingRate);
    h = HashFloat(h, comp.IgnitionTemperature);
    h = HashFloat(h, comp.BurnRate);
    h = HashFloat(h, comp.BurnHeatRelease);
    h = HashFloat(h, comp.MoistureCoolingFactor);
    h = HashFloat(h, comp.MoistureEvaporationRate);
    h = HashFloat(h, comp.ExtinguishMoistureThreshold);
    h = HashFloat(h, comp.SmokeEmissionRate);
    h = HashFloat(h, comp.SmokeDissipationRate);
    h = HashFloat(h, comp.EmberSpawnChance);
    h = HashFloat(h, comp.EmberHeatImpulse);
    h = HashFloat(h, comp.HalfExtentX);
    h = HashFloat(h, comp.FlameHalfHeight);
    h = HashFloat(h, comp.HalfExtentZ);
    h = HashFloat(h, comp.WindShearX);
    h = HashFloat(h, comp.WindShearZ);
    h = HashFloat(h, comp.NoiseScale);
    h = HashFloat(h, comp.WarpStrength);
    h = HashFloat(h, comp.RiseSpeed);
    h = HashFloat(h, comp.DensityScale);
    h = HashFloat(h, comp.AbsorptionCoeff);
    h = HashFloat(h, comp.EmissionIntensity);
    h = HashFloat(h, comp.MinKelvin);
    h = HashFloat(h, comp.MaxKelvin);
    h = HashFloat(h, comp.CoreTaperPower);
    h = Hashing::HashCombine(h, comp.RaySteps);
    h = HashFloat(h, comp.FlameIntensity);
    return h == 0u ? 1ull : h;
}

FireSpreadConfig BuildFireSpreadConfig(const Components::FireSimulation& comp) noexcept
{
    FireSpreadConfig cfg{};
    cfg.Width = std::clamp(comp.GridWidth, 8u, 256u);
    cfg.Height = std::clamp(comp.GridHeight, 8u, 256u);
    cfg.CellSize = std::max(comp.CellSize, 0.05f);
    cfg.Origin = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    cfg.FixedStepSeconds = 1.0f / 60.0f;
    cfg.WindVelocity = Mathematics::Vector2(comp.WindX, comp.WindZ);
    cfg.HeatDiffusionRate = comp.HeatDiffusionRate;
    cfg.WindHeatBias = comp.WindHeatBias;
    cfg.HeatCoolingRate = comp.HeatCoolingRate;
    cfg.IgnitionTemperature = comp.IgnitionTemperature;
    cfg.BurnRate = comp.BurnRate;
    cfg.BurnHeatRelease = comp.BurnHeatRelease;
    cfg.MoistureCoolingFactor = comp.MoistureCoolingFactor;
    cfg.MoistureEvaporationRate = comp.MoistureEvaporationRate;
    cfg.ExtinguishMoistureThreshold = comp.ExtinguishMoistureThreshold;
    cfg.SmokeEmissionRate = comp.SmokeEmissionRate;
    cfg.SmokeDissipationRate = comp.SmokeDissipationRate;
    cfg.EmberSpawnChance = comp.EmberSpawnChance;
    cfg.EmberHeatImpulse = comp.EmberHeatImpulse;
    cfg.Seed = comp.Seed;
    return cfg;
}

std::size_t FireSimulationSystem::EntityKeyHash::operator()(const EntityKey& k) const noexcept
{
    std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
    h = Hashing::HashCombine(h, k.EntityBits);
    return static_cast<std::size_t>(h);
}

FireSimulationSystem::FireSimulationSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

void FireSimulationSystem::InitializeGridForPreset(FireSpreadGrid& grid,
                                                   const Components::FireSimulation& comp)
{
    grid.Reset(BuildFireSpreadConfig(comp));
    grid.FillDefaultFuelBed();

    const float w = static_cast<float>(grid.GetWidth());
    const float h = static_cast<float>(grid.GetHeight());
    const float minDim = std::min(w, h);

    switch (comp.Preset)
    {
    case Components::FireSimulationPreset::BrushFire:
        grid.IgniteRadius(w * 0.5f, h * 0.5f, std::max(2.0f, minDim * 0.12f), 2.0f);
        break;
    case Components::FireSimulationPreset::WindDrivenSpread:
        grid.IgniteRadius(w * 0.25f, h * 0.5f, std::max(2.0f, minDim * 0.10f), 2.0f);
        break;
    case Components::FireSimulationPreset::DampContainment:
        grid.IgniteRadius(w * 0.45f, h * 0.5f, std::max(2.0f, minDim * 0.10f), 1.9f);
        break;
    case Components::FireSimulationPreset::Campfire:
    default:
        grid.IgniteRadius(w * 0.5f, h * 0.5f, std::max(1.5f, minDim * 0.08f), 1.8f);
        break;
    }
}

std::shared_ptr<const Mesh> FireSimulationSystem::BuildFirePlumeMesh(
    const Components::FireSimulation& comp,
    const FireSpreadGrid& grid,
    const std::vector<FireInstance>& flames,
    const std::vector<EmberHopEvent>& embers)
{
    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "FireSimulationPlume";
    mesh->PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    const float halfExtentX = std::max(std::isfinite(comp.HalfExtentX) ? comp.HalfExtentX : 0.55f, 0.1f);
    const float halfHeight = std::max(std::isfinite(comp.FlameHalfHeight) ? comp.FlameHalfHeight : 1.3f, 0.1f);
    const float halfExtentZ = std::max(std::isfinite(comp.HalfExtentZ) ? comp.HalfExtentZ : 0.55f, 0.1f);
    const float flameIntensity = std::clamp(std::isfinite(comp.FlameIntensity) ? comp.FlameIntensity : 1.0f, 0.0f, 4.0f);
    const float shearX = std::clamp(std::isfinite(comp.WindShearX) ? comp.WindShearX : 0.0f, -4.0f, 4.0f);
    const float shearZ = std::clamp(std::isfinite(comp.WindShearZ) ? comp.WindShearZ : 0.0f, -4.0f, 4.0f);
    const float cellSize = grid.GetConfig().CellSize;
    const float gridCenterX = static_cast<float>(grid.GetWidth()) * 0.5f * cellSize;
    const float gridCenterZ = static_cast<float>(grid.GetHeight()) * 0.5f * cellSize;
    const float simTime = static_cast<float>(grid.GetTickCount()) * grid.GetConfig().FixedStepSeconds;

    const bool hasActiveFire = !flames.empty() && flameIntensity > 0.001f;

    // 1. Charred base ember bed at the entity origin.
    AppendCharredEmberDisc(*mesh,
                           halfExtentX * 1.15f,
                           halfExtentZ * 1.15f,
                           hasActiveFire ? 0.08f : 0.04f,
                           hasActiveFire);

    if (hasActiveFire)
    {
        float sumIntensity = 0.0f;
        float peakTemp = comp.MinKelvin;
        for (const FireInstance& inst : flames)
        {
            sumIntensity += inst.Intensity;
            peakTemp = std::max(peakTemp, inst.Temperature);
        }
        const float meanIntensity = sumIntensity / static_cast<float>(flames.size());
        const float coreScale = std::clamp(0.55f + 0.65f * meanIntensity, 0.35f, 1.5f) * flameIntensity;
        const float plumeHeight = std::max(0.25f, halfHeight * 2.0f * coreScale);

        float outerR = 1.0f, outerG = 0.35f, outerB = 0.06f;
        float coreR = 1.0f, coreG = 0.85f, coreB = 0.45f;
        EvaluateEmberTint(std::max(comp.MinKelvin, peakTemp * 0.55f), meanIntensity, outerR, outerG, outerB);
        EvaluateEmberTint(std::min(comp.MaxKelvin, std::max(peakTemp, 2400.0f)), 1.0f, coreR, coreG, coreB);

        const float flickerX = std::sin(simTime * 5.2f) * 0.08f * halfExtentX;
        const float flickerZ = std::cos(simTime * 4.4f) * 0.08f * halfExtentZ;

        // 2. Layered central flame cones (outer body + hot inner core).
        AppendTaperedCone(*mesh,
                          0.0f, 0.04f, 0.0f,
                          halfExtentX, halfExtentZ,
                          plumeHeight,
                          shearX * plumeHeight + flickerX,
                          shearZ * plumeHeight + flickerZ,
                          outerR, outerG, outerB,
                          coreR, coreG, coreB);

        AppendTaperedCone(*mesh,
                          0.0f, 0.06f, 0.0f,
                          halfExtentX * 0.58f, halfExtentZ * 0.58f,
                          plumeHeight * 0.72f,
                          shearX * plumeHeight * 0.6f - flickerX * 0.5f,
                          shearZ * plumeHeight * 0.6f - flickerZ * 0.5f,
                          coreR, coreG, coreB,
                          1.0f, 0.96f, 0.78f);

        // 3. Crossed tapered flame cards driven by live burning cell intensity & temperature.
        const std::size_t cardCount = std::min(flames.size(), kMaxPlumeFlameCards);
        for (std::size_t i = 0u; i < cardCount; ++i)
        {
            const FireInstance& inst = flames[i];
            const float lx = inst.Position.x - gridCenterX;
            const float lz = inst.Position.z - gridCenterZ;
            const float instHeight = std::max(
                0.2f,
                halfHeight * (0.45f + 1.15f * inst.Intensity) * std::clamp(flameIntensity, 0.25f, 2.0f));
            const float halfW = std::max(0.08f, inst.Scale * 0.55f);
            const float sway = std::sin(simTime * 6.0f + inst.Phase * 6.2831853f) * halfW * 0.45f;
            const float tiltX = shearX * instHeight + sway;
            const float tiltZ = shearZ * instHeight + sway * 0.5f;

            float baseR = 1.0f, baseG = 0.4f, baseB = 0.08f;
            float tipR = 1.0f, tipG = 0.88f, tipB = 0.45f;
            EvaluateEmberTint(inst.Temperature * 0.7f, inst.Intensity, baseR, baseG, baseB);
            EvaluateEmberTint(inst.Temperature, 1.0f, tipR, tipG, tipB);

            const float angle = inst.Phase * std::numbers::pi_v<float>;
            const float dirX = std::cos(angle);
            const float dirZ = std::sin(angle);
            AppendTaperedFlameCard(*mesh, lx, 0.02f, lz, dirX, dirZ,
                                   halfW, instHeight, tiltX, tiltZ,
                                   baseR, baseG, baseB, tipR, tipG, tipB);
            AppendTaperedFlameCard(*mesh, lx, 0.02f, lz, -dirZ, dirX,
                                   halfW, instHeight, tiltX, tiltZ,
                                   baseR, baseG, baseB, tipR, tipG, tipB);
        }

        // 4. Rising glowing ember shards for recent deterministic ember-hop events.
        const std::size_t emberCount = std::min(embers.size(), kMaxEmberShards);
        for (std::size_t i = 0u; i < emberCount; ++i)
        {
            const EmberHopEvent& hop = embers[i];
            const float mx = (hop.StartWorld.x + hop.EndWorld.x) * 0.5f - gridCenterX;
            const float mz = (hop.StartWorld.z + hop.EndWorld.z) * 0.5f - gridCenterZ;
            const float hopHeight = std::max(0.25f, halfHeight * 0.65f);
            AppendEmberShard(*mesh, mx, hopHeight, mz, std::max(0.04f, cellSize * 0.14f), 1.0f, 0.72f, 0.22f);
        }
    }

    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(*mesh);
    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;
    return mesh;
}

bool FireSimulationSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.empty())
        return true;
    return world.Query<ECS::Read<Components::FireSimulation>>().Count() != 0u;
}

void FireSimulationSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    for (auto& [key, entry] : m_Cache)
    {
        if (key.WorldId == worldId)
            entry.SeenThisFrame = false;
    }

    const float clampedDt =
        std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxFrameDeltaSeconds) : 0.0f;

    m_ChangedCasters.clear();
    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();

    world.Query<ECS::Read<Components::FireSimulation>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::FireSimulation& comp,
            const Components::WorldTransform& worldTransform)
        {
            if (!comp.Enabled || !ECS::Entity(&world, entity).IsEnabled<Components::FireSimulation>())
                return;

            const EntityKey key{worldId, entity.Bits()};
            const std::uint64_t compHash = HashFireSimulationComponent(comp);
            auto it = m_Cache.find(key);
            const bool isNew = (it == m_Cache.end());
            if (isNew)
            {
                it = m_Cache.try_emplace(key).first;
            }

            CachedFireEntity& entry = it->second;
            entry.SeenThisFrame = true;

            const bool configChanged = isNew || (entry.ComponentHash != compHash);
            if (configChanged)
            {
                InitializeGridForPreset(entry.Grid, comp);
                entry.ComponentHash = compHash;
            }

            const std::uint64_t ticksBefore = entry.Grid.GetTickCount();
            if (clampedDt > 0.0f)
                entry.Grid.Advance(clampedDt);
            const std::uint64_t ticksAfter = entry.Grid.GetTickCount();

            const bool needsMeshRebuild = configChanged || !entry.CpuMesh || (ticksAfter != ticksBefore);
            if (needsMeshRebuild)
            {
                entry.Grid.ExtractRenderInstances(entry.Flames, entry.Smoke, entry.Embers);
                entry.CpuMesh = BuildFirePlumeMesh(comp, entry.Grid, entry.Flames, entry.Embers);
                ++entry.GeometryRevision;
            }

            const FireSpreadStats simStats = entry.Grid.ComputeStats();
            ActiveFireStats activeStats{};
            activeStats.BurningCellCount = simStats.BurningCellCount;
            activeStats.BurnedOutCellCount = simStats.BurnedOutCellCount;
            activeStats.TotalFuel = simStats.TotalFuel;
            activeStats.TotalHeat = simStats.TotalHeat;
            activeStats.TotalSmoke = simStats.TotalSmoke;
            activeStats.TotalEmberHops = simStats.TotalEmberHops;
            activeStats.TickCount = simStats.TickCount;
            activeStats.FlameInstanceCount = static_cast<std::uint32_t>(entry.Flames.size());
            activeStats.SmokeInstanceCount = static_cast<std::uint32_t>(entry.Smoke.size());
            activeStats.EmberEventCount = static_cast<std::uint32_t>(entry.Embers.size());
            activeStats.GeometryRevision = entry.GeometryRevision;
            activeStats.ComponentHash = entry.ComponentHash;
            if (entry.CpuMesh)
            {
                activeStats.VertexCount = static_cast<std::uint32_t>(entry.CpuMesh->Vertices.size());
                activeStats.IndexCount = static_cast<std::uint32_t>(entry.CpuMesh->Indices.size());
            }
            PublishActiveStats(worldId, entity, activeStats);

            if (!entry.CpuMesh || entry.CpuMesh->Vertices.empty() || entry.CpuMesh->Indices.empty())
                return;

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = entry.CpuMesh;
            payload.LocalBounds = Mathematics::BoundingBox{};
            payload.LocalBounds.center = Mathematics::Vector3(
                (entry.CpuMesh->MinBounds[0] + entry.CpuMesh->MaxBounds[0]) * 0.5f,
                (entry.CpuMesh->MinBounds[1] + entry.CpuMesh->MaxBounds[1]) * 0.5f,
                (entry.CpuMesh->MinBounds[2] + entry.CpuMesh->MaxBounds[2]) * 0.5f);
            payload.LocalBounds.halfExtents = Mathematics::Vector3(
                std::max(0.01f, (entry.CpuMesh->MaxBounds[0] - entry.CpuMesh->MinBounds[0]) * 0.5f),
                std::max(0.01f, (entry.CpuMesh->MaxBounds[1] - entry.CpuMesh->MinBounds[1]) * 0.5f),
                std::max(0.01f, (entry.CpuMesh->MaxBounds[2] - entry.CpuMesh->MinBounds[2]) * 0.5f));
            payload.GeometryRevision = entry.GeometryRevision;
            payload.BaseColor = Mathematics::Vector4(1.0f, 0.48f, 0.12f, 1.0f);
            payload.Roughness = 0.2f;
            payload.Metallic = 0.0f;
            payload.DoubleSided = true;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = false;

            service.UpsertEntityMesh(kProceduralProviderId,
                                     m_RenderServices,
                                     world,
                                     entity,
                                     worldTransform,
                                     payload,
                                     &m_ChangedCasters);
        });

    for (auto it = m_Cache.begin(); it != m_Cache.end();)
    {
        if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
        {
            const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(it->first.EntityBits);
            service.ReleaseEntity(kProceduralProviderId, it->first.WorldId, handle, m_RenderServices);
            ReleaseActiveFireStats(it->first.WorldId, handle);
            it = m_Cache.erase(it);
        }
        else
        {
            ++it;
        }
    }

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

bool FireSimulationSystem::GetActiveFireStats(std::uint64_t worldId,
                                              ECS::EntityHandle entity,
                                              ActiveFireStats& outStats)
{
    if (!entity.IsValid())
        return false;
    std::lock_guard<std::mutex> lock(g_StatsMutex);
    const auto it = g_ActiveStats.find(StatsKey{worldId, entity.Bits()});
    if (it == g_ActiveStats.end())
        return false;
    outStats = it->second;
    return true;
}

void FireSimulationSystem::ReleaseActiveFireStats(std::uint64_t worldId, ECS::EntityHandle entity)
{
    if (!entity.IsValid())
        return;
    std::lock_guard<std::mutex> lock(g_StatsMutex);
    g_ActiveStats.erase(StatsKey{worldId, entity.Bits()});
}

void FireSimulationSystem::ClearActiveFireStats()
{
    std::lock_guard<std::mutex> lock(g_StatsMutex);
    g_ActiveStats.clear();
}

} // namespace GameEngine::FireSimulation
