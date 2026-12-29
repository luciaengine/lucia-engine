#include "FluidPhysicsSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "FlipGridSolver.h"
#include "FluidPhysicsComponent.h"
#include "GranularSoilDeposition.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "SphFluidSolver.h"
#include "StiffRodSolver.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMaxStepDt = 1.0f / 30.0f;
constexpr std::size_t kMaxRenderedParticles = 600u;
constexpr int kSoilGridN = 21;
constexpr int kSoilGridHeight = 18;
constexpr int kSoilInitialGrains = 120;
constexpr int kSoilGrainsPerTick = 3;
constexpr int kSoilMaxGrains = 420;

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

struct SolverEntry
{
    Components::FluidPhysicsMode Mode = Components::FluidPhysicsMode::Sph;
    std::uint64_t ConfigHash = 0u;
    std::uint64_t GeometryRevision = 0u;
    SphFluidSolver Sph;
    FlipGridSolver Flip;
    GranularSoilDeposition Soil;
    StiffRodSolver Rod;
    int SoilTotalDeposited = 0;
    bool Initialized = false;
    bool SeenThisFrame = false;
};

std::mutex g_SolverMutex;
std::unordered_map<EntityKey, SolverEntry, EntityKeyHash> g_Solvers;

std::uint64_t HashFloatBits(std::uint64_t seed, float value) noexcept
{
    const float safe = std::isfinite(value) ? value : 0.0f;
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &safe, sizeof(bits));
    return Hashing::HashCombine(seed, bits);
}

std::uint64_t HashConfig(const Components::FluidPhysics& comp) noexcept
{
    std::uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(comp.Mode));
    switch (comp.Mode)
    {
    case Components::FluidPhysicsMode::Sph:
        h = HashFloatBits(h, comp.SphSmoothingRadius);
        h = HashFloatBits(h, comp.SphRestDensity);
        h = HashFloatBits(h, comp.SphPressureStiffness);
        h = HashFloatBits(h, comp.SphViscosity);
        h = HashFloatBits(h, comp.SphSurfaceTension);
        break;
    case Components::FluidPhysicsMode::Flip:
        h = HashFloatBits(h, comp.FlipRatio);
        h = HashFloatBits(h, comp.FlipOverRelaxation);
        h = HashFloatBits(h, comp.FlipGravityY);
        break;
    case Components::FluidPhysicsMode::Soil:
        h = HashFloatBits(h, comp.SoilAngleOfReposeDeg);
        h = HashFloatBits(h, comp.SoilVoxelSize);
        h = Hashing::HashCombine(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(comp.SoilSourceX)));
        h = Hashing::HashCombine(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(comp.SoilSourceZ)));
        break;
    case Components::FluidPhysicsMode::Rod:
        h = HashFloatBits(h, comp.RodGravityY);
        h = HashFloatBits(h, comp.RodLinearDamping);
        h = HashFloatBits(h, comp.RodAngularDamping);
        break;
    }
    return h;
}

void FinalizeMesh(Mesh& mesh, Mathematics::BoundingBox& outBounds)
{
    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(mesh);

    for (Vertex& v : mesh.Vertices)
    {
        const Mathematics::Vector3 n{v.Normal[0], v.Normal[1], v.Normal[2]};
        const Mathematics::Vector3 refUp = (std::fabs(n.y) < 0.9f)
            ? Mathematics::Vector3{0.0f, 1.0f, 0.0f}
            : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
        const Mathematics::Vector3 tangent =
            Mathematics::Vector3::Cross(refUp, n).NormalizeOr(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
        v.Tangent[0] = tangent.x;
        v.Tangent[1] = tangent.y;
        v.Tangent[2] = tangent.z;
        v.Tangent[3] = 1.0f;
    }

    outBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(mesh);
    mesh.MinBounds[0] = outBounds.center.x - outBounds.halfExtents.x;
    mesh.MinBounds[1] = outBounds.center.y - outBounds.halfExtents.y;
    mesh.MinBounds[2] = outBounds.center.z - outBounds.halfExtents.z;
    mesh.MaxBounds[0] = outBounds.center.x + outBounds.halfExtents.x;
    mesh.MaxBounds[1] = outBounds.center.y + outBounds.halfExtents.y;
    mesh.MaxBounds[2] = outBounds.center.z + outBounds.halfExtents.z;
}

void AppendOctahedron(Mesh& mesh, const Mathematics::Vector3& center, float radius)
{
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z))
        return;

    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());
    const std::array<std::array<float, 3>, 6> offsets{{
        {0.0f, radius, 0.0f},   // 0: +Y
        {radius, 0.0f, 0.0f},   // 1: +X
        {0.0f, 0.0f, radius},   // 2: +Z
        {-radius, 0.0f, 0.0f},  // 3: -X
        {0.0f, 0.0f, -radius},  // 4: -Z
        {0.0f, -radius, 0.0f},  // 5: -Y
    }};
    const std::array<std::array<float, 2>, 6> uvs{{
        {0.5f, 1.0f},
        {0.0f, 0.5f},
        {0.25f, 0.5f},
        {0.5f, 0.5f},
        {0.75f, 0.5f},
        {0.5f, 0.0f},
    }};

    for (std::size_t i = 0; i < offsets.size(); ++i)
    {
        Vertex v{};
        v.Position[0] = center.x + offsets[i][0];
        v.Position[1] = center.y + offsets[i][1];
        v.Position[2] = center.z + offsets[i][2];
        v.TexCoords[0] = uvs[i][0];
        v.TexCoords[1] = uvs[i][1];
        mesh.Vertices.push_back(v);
    }

    // CCW outward-facing winding (viewed from outside the octahedron).
    constexpr std::array<std::uint32_t, 24> kTris{
        0u, 2u, 1u,
        0u, 3u, 2u,
        0u, 4u, 3u,
        0u, 1u, 4u,
        5u, 1u, 2u,
        5u, 2u, 3u,
        5u, 3u, 4u,
        5u, 4u, 1u,
    };
    for (std::uint32_t idx : kTris)
        mesh.Indices.push_back(base + idx);
}

void AppendCylinderSegment(Mesh& mesh,
                           const Mathematics::Vector3& startPos,
                           const Mathematics::Vector3& endPos,
                           float radius,
                           std::uint32_t radialSegments)
{
    const Mathematics::Vector3 delta = endPos - startPos;
    if (delta.LengthSquared() < 1.0e-8f)
        return;

    const std::uint32_t rSeg = std::max(6u, radialSegments);
    const Mathematics::Vector3 axis = delta.NormalizeOr(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 refUp = (std::fabs(axis.y) < 0.9f)
        ? Mathematics::Vector3{0.0f, 1.0f, 0.0f}
        : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 right =
        Mathematics::Vector3::Cross(refUp, axis).NormalizeOr(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 forward =
        Mathematics::Vector3::Cross(axis, right).NormalizeOr(Mathematics::Vector3{0.0f, 0.0f, 1.0f});

    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
    for (std::uint32_t ring = 0u; ring < 2u; ++ring)
    {
        const Mathematics::Vector3 center = (ring == 0u) ? startPos : endPos;
        const float vt = static_cast<float>(ring);
        for (std::uint32_t s = 0u; s <= rSeg; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(rSeg);
            const float angle = u * kTwoPi;
            const Mathematics::Vector3 radial =
                right * std::cos(angle) + forward * std::sin(angle);
            const Mathematics::Vector3 p = center + radial * radius;
            Vertex v{};
            v.Position[0] = p.x;
            v.Position[1] = p.y;
            v.Position[2] = p.z;
            v.TexCoords[0] = u;
            v.TexCoords[1] = vt;
            mesh.Vertices.push_back(v);
        }
    }

    const std::uint32_t stride = rSeg + 1u;
    for (std::uint32_t s = 0u; s < rSeg; ++s)
    {
        const std::uint32_t i0 = baseVertex + s;
        const std::uint32_t i1 = i0 + 1u;
        const std::uint32_t i2 = i0 + stride;
        const std::uint32_t i3 = i2 + 1u;
        mesh.Indices.push_back(i0);
        mesh.Indices.push_back(i1);
        mesh.Indices.push_back(i2);
        mesh.Indices.push_back(i1);
        mesh.Indices.push_back(i3);
        mesh.Indices.push_back(i2);
    }

    // End caps so rod segments read as solid closed cylinders.
    const std::uint32_t startCapCenter = static_cast<std::uint32_t>(mesh.Vertices.size());
    Vertex vStart{};
    vStart.Position[0] = startPos.x;
    vStart.Position[1] = startPos.y;
    vStart.Position[2] = startPos.z;
    vStart.TexCoords[0] = 0.5f;
    vStart.TexCoords[1] = 0.5f;
    mesh.Vertices.push_back(vStart);

    const std::uint32_t endCapCenter = static_cast<std::uint32_t>(mesh.Vertices.size());
    Vertex vEnd{};
    vEnd.Position[0] = endPos.x;
    vEnd.Position[1] = endPos.y;
    vEnd.Position[2] = endPos.z;
    vEnd.TexCoords[0] = 0.5f;
    vEnd.TexCoords[1] = 0.5f;
    mesh.Vertices.push_back(vEnd);

    for (std::uint32_t s = 0u; s < rSeg; ++s)
    {
        mesh.Indices.push_back(startCapCenter);
        mesh.Indices.push_back(baseVertex + s + 1u);
        mesh.Indices.push_back(baseVertex + s);

        mesh.Indices.push_back(endCapCenter);
        mesh.Indices.push_back(baseVertex + stride + s);
        mesh.Indices.push_back(baseVertex + stride + s + 1u);
    }
}

void InitializeSolver(SolverEntry& entry, const Components::FluidPhysics& comp)
{
    entry.Mode = comp.Mode;
    entry.SoilTotalDeposited = 0;

    switch (comp.Mode)
    {
    case Components::FluidPhysicsMode::Sph:
    {
        SphParameters params{};
        params.SmoothingRadius = std::clamp(comp.SphSmoothingRadius, 0.08f, 0.6f);
        params.RestDensity = std::clamp(comp.SphRestDensity, 100.0f, 5000.0f);
        params.PressureStiffness = std::max(0.1f, comp.SphPressureStiffness);
        params.Viscosity = std::max(0.0f, comp.SphViscosity);
        params.SurfaceTension = std::max(0.0f, comp.SphSurfaceTension);
        params.BoundsMin = Mathematics::Vector3{-0.75f, 0.0f, -0.75f};
        params.BoundsMax = Mathematics::Vector3{0.75f, 1.8f, 0.75f};
        params.Gravity = Mathematics::Vector3{0.0f, -9.81f, 0.0f};
        entry.Sph.SetParameters(params);
        entry.Sph.Clear();
        const float spacing = std::clamp(params.SmoothingRadius * 0.5f, 0.08f, 0.2f);
        entry.Sph.InitializeBlock(
            Mathematics::Vector3{-0.32f, 0.25f, -0.32f},
            Mathematics::Vector3{0.32f, 0.85f, 0.32f},
            spacing,
            true);
        break;
    }
    case Components::FluidPhysicsMode::Flip:
    {
        FlipParameters params{};
        params.Nx = 12;
        params.Ny = 12;
        params.Nz = 12;
        params.CellSize = 0.12f;
        params.FlipRatio = std::clamp(comp.FlipRatio, 0.0f, 1.0f);
        params.OverRelaxation = std::clamp(comp.FlipOverRelaxation, 1.0f, 1.95f);
        params.PressureIterations = 30;
        params.Origin = Mathematics::Vector3{-0.72f, 0.0f, -0.72f};
        params.Gravity = Mathematics::Vector3{0.0f, comp.FlipGravityY, 0.0f};
        entry.Flip.Configure(params);
        entry.Flip.ClearParticles();
        entry.Flip.InitializeBlock(
            Mathematics::Vector3{-0.30f, 0.30f, -0.30f},
            Mathematics::Vector3{0.30f, 0.90f, 0.30f},
            2);
        break;
    }
    case Components::FluidPhysicsMode::Soil:
    {
        SoilDepositionParameters params{};
        params.Nx = kSoilGridN;
        params.Ny = kSoilGridHeight;
        params.Nz = kSoilGridN;
        params.VoxelSize = std::clamp(comp.SoilVoxelSize, 0.05f, 1.0f);
        params.AngleOfReposeDeg = std::clamp(comp.SoilAngleOfReposeDeg, 10.0f, 65.0f);
        entry.Soil.Configure(params);
        entry.Soil.Clear(false);
        entry.Soil.FillBedrockFloor(1);
        const int sx = std::clamp(comp.SoilSourceX, 0, kSoilGridN - 1);
        const int sz = std::clamp(comp.SoilSourceZ, 0, kSoilGridN - 1);
        entry.SoilTotalDeposited = entry.Soil.DepositFromSource(sx, sz, kSoilInitialGrains);
        break;
    }
    case Components::FluidPhysicsMode::Rod:
    {
        RodSolverParameters params{};
        params.NewtonIterations = 6;
        params.LinearDamping = std::clamp(comp.RodLinearDamping, 0.0f, 1.0f);
        params.AngularDamping = std::clamp(comp.RodAngularDamping, 0.0f, 1.0f);
        params.Gravity = Mathematics::Vector3{0.0f, comp.RodGravityY, 0.0f};
        entry.Rod.SetParameters(params);
        entry.Rod.BuildCantileverChain(
            8,
            0.28f,
            Mathematics::Vector3{0.0f, 1.4f, 0.0f},
            Mathematics::Vector3{1.0f, 0.0f, 0.0f},
            0.5f,
            1.0e-6f,
            1.5e-4f,
            1.0e-4f);
        break;
    }
    }

    entry.Initialized = true;
}

std::shared_ptr<Mesh> BuildModeMesh(const SolverEntry& entry,
                                    Mathematics::BoundingBox& outBounds,
                                    Mathematics::Vector4& outColor,
                                    float& outRoughness,
                                    float& outMetallic)
{
    auto mesh = std::make_shared<Mesh>();

    switch (entry.Mode)
    {
    case Components::FluidPhysicsMode::Sph:
    {
        mesh->Name = "FluidPhysics_SPH";
        outColor = Mathematics::Vector4{0.18f, 0.56f, 0.88f, 1.0f};
        outRoughness = 0.12f;
        outMetallic = 0.05f;

        const auto& particles = entry.Sph.GetParticles();
        const std::size_t count = std::min(particles.size(), kMaxRenderedParticles);
        const std::size_t stride = count > 0u ? std::max<std::size_t>(1u, particles.size() / count) : 1u;
        const float radius = std::clamp(entry.Sph.GetParameters().SmoothingRadius * 0.36f, 0.03f, 0.10f);
        mesh->Vertices.reserve(count * 6u);
        mesh->Indices.reserve(count * 24u);
        for (std::size_t i = 0u; i < particles.size() && (mesh->Vertices.size() / 6u) < kMaxRenderedParticles; i += stride)
            AppendOctahedron(*mesh, particles[i].Position, radius);
        break;
    }
    case Components::FluidPhysicsMode::Flip:
    {
        mesh->Name = "FluidPhysics_FLIP";
        outColor = Mathematics::Vector4{0.12f, 0.42f, 0.82f, 1.0f};
        outRoughness = 0.10f;
        outMetallic = 0.05f;

        const auto& particles = entry.Flip.GetParticles();
        const std::size_t count = std::min(particles.size(), kMaxRenderedParticles);
        const std::size_t stride = count > 0u ? std::max<std::size_t>(1u, particles.size() / count) : 1u;
        const float radius = std::clamp(entry.Flip.GetParameters().CellSize * 0.42f, 0.025f, 0.09f);
        mesh->Vertices.reserve(count * 6u);
        mesh->Indices.reserve(count * 24u);
        for (std::size_t i = 0u; i < particles.size() && (mesh->Vertices.size() / 6u) < kMaxRenderedParticles; i += stride)
            AppendOctahedron(*mesh, particles[i].Position, radius);
        break;
    }
    case Components::FluidPhysicsMode::Soil:
    {
        mesh->Name = "FluidPhysics_Soil";
        outColor = Mathematics::Vector4{0.50f, 0.35f, 0.22f, 1.0f};
        outRoughness = 0.92f;
        outMetallic = 0.0f;

        const SoilDepositionParameters& params = entry.Soil.GetParameters();
        const int nx = std::max(2, params.Nx);
        const int nz = std::max(2, params.Nz);
        const float vs = std::max(0.05f, params.VoxelSize);
        const float halfX = 0.5f * static_cast<float>(nx - 1) * vs;
        const float halfZ = 0.5f * static_cast<float>(nz - 1) * vs;

        mesh->Vertices.reserve(static_cast<std::size_t>(nx * nz));
        mesh->Indices.reserve(static_cast<std::size_t>((nx - 1) * (nz - 1) * 6));

        for (int z = 0; z < nz; ++z)
        {
            for (int x = 0; x < nx; ++x)
            {
                const int topY = std::max(0, entry.Soil.GetTopSolidY(x, z));
                Vertex v{};
                v.Position[0] = static_cast<float>(x) * vs - halfX;
                v.Position[1] = static_cast<float>(topY) * vs;
                v.Position[2] = static_cast<float>(z) * vs - halfZ;
                v.TexCoords[0] = static_cast<float>(x) / static_cast<float>(nx - 1);
                v.TexCoords[1] = static_cast<float>(z) / static_cast<float>(nz - 1);
                mesh->Vertices.push_back(v);
            }
        }

        const std::uint32_t unx = static_cast<std::uint32_t>(nx);
        for (int z = 0; z < nz - 1; ++z)
        {
            for (int x = 0; x < nx - 1; ++x)
            {
                const std::uint32_t i0 = static_cast<std::uint32_t>(z) * unx + static_cast<std::uint32_t>(x);
                const std::uint32_t i1 = i0 + 1u;
                const std::uint32_t i2 = i0 + unx;
                const std::uint32_t i3 = i2 + 1u;
                // Outward +Y CCW winding.
                mesh->Indices.push_back(i0);
                mesh->Indices.push_back(i2);
                mesh->Indices.push_back(i1);
                mesh->Indices.push_back(i1);
                mesh->Indices.push_back(i2);
                mesh->Indices.push_back(i3);
            }
        }
        break;
    }
    case Components::FluidPhysicsMode::Rod:
    {
        mesh->Name = "FluidPhysics_Rod";
        outColor = Mathematics::Vector4{0.78f, 0.56f, 0.24f, 1.0f};
        outRoughness = 0.34f;
        outMetallic = 0.65f;

        const auto& segments = entry.Rod.GetSegments();
        for (const RodSegment& seg : segments)
        {
            const float halfLen = std::max(0.05f, seg.Length * 0.5f);
            const Mathematics::Vector3 upAxis = seg.Orientation.Rotate(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
            const Mathematics::Vector3 startPos = seg.Position - upAxis * halfLen;
            const Mathematics::Vector3 endPos = seg.Position + upAxis * halfLen;
            AppendCylinderSegment(*mesh, startPos, endPos, std::max(0.015f, seg.Radius), 8u);
        }
        break;
    }
    }

    if (mesh->Vertices.empty() || mesh->Indices.empty())
        AppendOctahedron(*mesh, Mathematics::Vector3{0.0f, 0.25f, 0.0f}, 0.1f);

    FinalizeMesh(*mesh, outBounds);
    return mesh;
}

} // namespace

FluidPhysicsSystem::FluidPhysicsSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

void FluidPhysicsSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;

    m_ChangedCasters.clear();
    auto& meshService = Engine::Renderer::ProceduralMeshInstanceService::Get();

    std::vector<EntityKey> staleKeys;
    {
        std::lock_guard<std::mutex> lock(g_SolverMutex);
        for (auto& [key, entry] : g_Solvers)
        {
            if (key.WorldId == worldId)
                entry.SeenThisFrame = false;
        }

        world.Query<ECS::Read<Components::FluidPhysics>, ECS::Read<Components::WorldTransform>>().Each(
            [&](ECS::EntityHandle entity,
                const Components::FluidPhysics& comp,
                const Components::WorldTransform& worldTransform)
            {
                if (!ECS::Entity(&world, entity).IsEnabled<Components::FluidPhysics>())
                    return;

                const std::uint64_t configHash = HashConfig(comp);
                const EntityKey key{worldId, entity.Bits()};
                SolverEntry& entry = g_Solvers[key];
                entry.SeenThisFrame = true;

                bool changed = false;
                if (!entry.Initialized || entry.Mode != comp.Mode || entry.ConfigHash != configHash)
                {
                    InitializeSolver(entry, comp);
                    entry.ConfigHash = configHash;
                    changed = true;
                }

                if (dt > 0.0f)
                {
                    switch (entry.Mode)
                    {
                    case Components::FluidPhysicsMode::Sph:
                        entry.Sph.StepSubsteps(dt, 2);
                        changed = true;
                        break;
                    case Components::FluidPhysicsMode::Flip:
                        entry.Flip.Step(dt);
                        changed = true;
                        break;
                    case Components::FluidPhysicsMode::Soil:
                        if (entry.SoilTotalDeposited < kSoilMaxGrains)
                        {
                            const int sx = std::clamp(comp.SoilSourceX, 0, kSoilGridN - 1);
                            const int sz = std::clamp(comp.SoilSourceZ, 0, kSoilGridN - 1);
                            const int added = entry.Soil.DepositFromSource(sx, sz, kSoilGrainsPerTick);
                            if (added > 0)
                            {
                                entry.SoilTotalDeposited += added;
                                changed = true;
                            }
                        }
                        break;
                    case Components::FluidPhysicsMode::Rod:
                        entry.Rod.Step(dt);
                        changed = true;
                        break;
                    }
                }

                if (changed || entry.GeometryRevision == 0u)
                {
                    ++entry.GeometryRevision;
                    Mathematics::BoundingBox localBounds{};
                    Mathematics::Vector4 color{0.72f, 0.72f, 0.72f, 1.0f};
                    float roughness = 0.65f;
                    float metallic = 0.0f;
                    std::shared_ptr<Mesh> cpuMesh =
                        BuildModeMesh(entry, localBounds, color, roughness, metallic);

                    Engine::Renderer::ProceduralMeshPayload payload{};
                    payload.CpuMesh = std::move(cpuMesh);
                    payload.LocalBounds = localBounds;
                    payload.GeometryRevision = entry.GeometryRevision;
                    payload.BaseColor = color;
                    payload.Roughness = roughness;
                    payload.Metallic = metallic;
                    payload.DoubleSided = (entry.Mode == Components::FluidPhysicsMode::Soil);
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

        for (auto it = g_Solvers.begin(); it != g_Solvers.end();)
        {
            if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
            {
                staleKeys.push_back(it->first);
                it = g_Solvers.erase(it);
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

void FluidPhysicsSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_SolverMutex);
    g_Solvers.erase(EntityKey{worldId, entity.Bits()});
}

void FluidPhysicsSystem::ClearWorld(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(g_SolverMutex);
    for (auto it = g_Solvers.begin(); it != g_Solvers.end();)
    {
        if (it->first.WorldId == worldId)
            it = g_Solvers.erase(it);
        else
            ++it;
    }
}

bool FluidPhysicsSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_SolverMutex);
        if (!g_Solvers.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::FluidPhysics>>().Count() != 0u;
}

void FluidPhysicsSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_SolverMutex);
    g_Solvers.clear();
}

} // namespace GameEngine::FluidPhysics
