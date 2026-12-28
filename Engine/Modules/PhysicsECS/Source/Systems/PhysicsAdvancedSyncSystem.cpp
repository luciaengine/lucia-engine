#include "PhysicsECS/Systems/PhysicsAdvancedSyncSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Physics/ClothCollision.h"
#include "Physics/ClothSimulation.h"
#include "Physics/ClothVbdSolver.h"
#include "Physics/GeometryCollection.h"
#include "Physics/PhysicsConstraints.h"
#include "Physics/PhysicsRagdoll.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsVehicles.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/DestructibleGeometryCollection.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsConstraint.h"
#include "PhysicsECS/Components/PhysicsRagdoll.h"
#include "PhysicsECS/Components/PlaneColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <memory>
#include <mutex>
#include <string_view>

namespace GameEngine::PhysicsECS
{
namespace
{

constexpr std::string_view kClothProviderId = "PhysicsClothSurface";
constexpr std::string_view kDestructibleProviderId = "DestructibleGeometryCollection";
constexpr float32 kHalfPi = 1.5707963267948966f;
constexpr float32 kClothSkinThickness = 0.02f;

struct ClothRuntimeEntry
{
    Physics::ClothVbdSolver vbdSolver;
    Physics::ClothMesh compatMesh;
    std::uint64_t geometryRevision = 0u;
    std::uint32_t cols = 2u;
    std::uint32_t rows = 2u;
};

struct DestructibleRuntimeEntry
{
    std::uint64_t worldGeneration = 0u;
    std::unique_ptr<Physics::GeometryCollectionInstance> instance;
    std::vector<Physics::FracturePieceMesh> pieceMeshes;
    std::vector<Physics::Transform> lastPublishedTransforms;
    std::uint64_t geometryRevision = 0u;
};

struct PendingMeshPublish
{
    std::string_view providerId;
    ECS::EntityHandle entity{};
    GameEngine::Components::WorldTransform worldTransform{};
    Engine::Renderer::ProceduralMeshPayload payload{};
};

struct ClothCapsuleCollider
{
    Physics::BoneConvexHull hull;
    Physics::Vector3 position{};
    Physics::Quaternion rotation = Physics::Quaternion::Identity();
    float32 skinThickness = kClothSkinThickness;
};

struct ClothPlaneCollider
{
    Physics::BoneHullPlane plane{};
    float32 skinThickness = kClothSkinThickness;
};

struct ClothRuntimeStore
{
    std::mutex Mutex;
    std::uint64_t NextId = 1u;
    FlatMap<std::uint64_t, ClothRuntimeEntry> Cloths;
    FlatMap<std::uint64_t, DestructibleRuntimeEntry> Destructibles;
    FlatMap<uint32, Physics::ShapeHandle> RagdollCapsuleShapes;
    FlatMap<uint32, Physics::ShapeHandle> RagdollHeadShapes;
    std::uint64_t LastWorldGeneration = 0u;
};

ClothRuntimeStore& GetStore()
{
    static ClothRuntimeStore s_Store;
    return s_Store;
}

void EnsureExternalProvidersRegistered()
{
    static std::once_flag s_Flag;
    std::call_once(s_Flag, []() {
        auto& svc = Engine::Renderer::ProceduralMeshInstanceService::Get();
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kClothProviderId,
            [&svc](ECS::World& world,
                   ECS::EntityHandle entity,
                   Engine::Renderer::ExternalProceduralMeshInfo& outInfo) {
                return svc.ResolveExternalMesh(kClothProviderId, world, entity, outInfo);
            });
        Engine::Renderer::RegisterExternalCpuMeshProvider(
            kDestructibleProviderId,
            [&svc](ECS::World& world,
                   ECS::EntityHandle entity,
                   Engine::Renderer::ExternalProceduralMeshInfo& outInfo) {
                return svc.ResolveExternalMesh(kDestructibleProviderId, world, entity, outInfo);
            });
    });
}

Physics::Vector3 NormalizeOrDefault(const Physics::Vector3& v, const Physics::Vector3& fallback)
{
    const float32 len = v.Length();
    return (len > 1.0e-5f) ? (v / len) : fallback;
}

Physics::Vector3 OrthogonalNormalAxis(const Physics::Vector3& primaryAxis)
{
    const Physics::Vector3 fallback =
        (std::abs(primaryAxis.x) < 0.9f) ? Physics::Vector3{1.0f, 0.0f, 0.0f} : Physics::Vector3{0.0f, 1.0f, 0.0f};
    return NormalizeOrDefault(Physics::Vector3::Cross(primaryAxis, fallback), Physics::Vector3{1.0f, 0.0f, 0.0f});
}

Physics::Quaternion RotationFromWorldTransform(const GameEngine::Components::WorldTransform& wt)
{
    GameEngine::Components::Transform temp{};
    temp.Position = wt.Position;
    temp.Basis = wt.Basis;
    return temp.GetRotation().Normalized();
}

GameEngine::Components::WorldTransform MakePublishWorldTransform(const GameEngine::Components::WorldTransform* wt,
                                                                 const Physics::Transform& fallbackTransform)
{
    if (wt)
        return *wt;
    return GameEngine::Components::WorldTransform{
        fallbackTransform.position,
        GameEngine::Components::Transform::FromTRS(
            fallbackTransform.position, fallbackTransform.rotation, Physics::Vector3{1.0f, 1.0f, 1.0f}).Basis,
        1u};
}

void WriteVertex(Vertex& dst,
                 const Physics::Vector3& pos,
                 const Physics::Vector3& normal,
                 float32 u,
                 float32 v,
                 const Physics::Vector3& tangent)
{
    dst.Position[0] = pos.x;
    dst.Position[1] = pos.y;
    dst.Position[2] = pos.z;
    dst.Normal[0] = normal.x;
    dst.Normal[1] = normal.y;
    dst.Normal[2] = normal.z;
    dst.TexCoords[0] = u;
    dst.TexCoords[1] = v;
    dst.Tangent[0] = tangent.x;
    dst.Tangent[1] = tangent.y;
    dst.Tangent[2] = tangent.z;
    dst.Tangent[3] = 1.0f;
}

std::shared_ptr<Mesh> BuildClothRenderMesh(const ClothRuntimeEntry& entry,
                                           const GameEngine::Components::WorldTransform& wt)
{
    const auto& worldPositions = entry.vbdSolver.GetPositions();
    const auto& worldNormals = entry.vbdSolver.GetNormals();
    const auto& indices = entry.vbdSolver.GetIndices();
    if (worldPositions.empty() || indices.empty())
        return nullptr;

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "PhysicsClothSurface";
    mesh->Vertices.resize(worldPositions.size());
    mesh->Indices.assign(indices.begin(), indices.end());

    const Physics::Quaternion invRot = RotationFromWorldTransform(wt).Conjugated();
    const float32 denomU = static_cast<float32>(std::max(1u, entry.cols - 1u));
    const float32 denomV = static_cast<float32>(std::max(1u, entry.rows - 1u));

    for (std::size_t i = 0; i < worldPositions.size(); ++i)
    {
        const Physics::WorldPosition pWorld = Physics::WorldPosition::FromVector3(worldPositions[i]);
        const Physics::Vector3 localPos = invRot.Rotate(pWorld - wt.Position);
        const Physics::Vector3 rawNormal = (i < worldNormals.size()) ? worldNormals[i] : Physics::Vector3{0.0f, 0.0f, 1.0f};
        const Physics::Vector3 localNormal = NormalizeOrDefault(invRot.Rotate(rawNormal), Physics::Vector3{0.0f, 0.0f, 1.0f});
        const Physics::Vector3 tangent = OrthogonalNormalAxis(localNormal);
        const uint32 c = static_cast<uint32>(i % entry.cols);
        const uint32 r = static_cast<uint32>(i / entry.cols);
        WriteVertex(mesh->Vertices[i], localPos, localNormal,
                    static_cast<float32>(c) / denomU,
                    static_cast<float32>(r) / denomV,
                    tangent);
    }

    return mesh;
}

void AppendFlatTriangle(Mesh& mesh,
                        const Physics::Vector3& p0,
                        const Physics::Vector3& p1,
                        const Physics::Vector3& p2)
{
    const Physics::Vector3 n = NormalizeOrDefault(Physics::Vector3::Cross(p1 - p0, p2 - p0), Physics::Vector3{0.0f, 1.0f, 0.0f});
    const Physics::Vector3 t = OrthogonalNormalAxis(n);
    const uint32 base = static_cast<uint32>(mesh.Vertices.size());
    mesh.Vertices.resize(base + 3u);
    WriteVertex(mesh.Vertices[base + 0u], p0, n, 0.0f, 0.0f, t);
    WriteVertex(mesh.Vertices[base + 1u], p1, n, 1.0f, 0.0f, t);
    WriteVertex(mesh.Vertices[base + 2u], p2, n, 0.0f, 1.0f, t);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
}

void AppendPieceBoxFallback(Mesh& mesh,
                            const Physics::Vector3& halfExtents,
                            const Physics::Vector3& localPos,
                            const Physics::Quaternion& localRot)
{
    const Physics::Vector3 h{
        std::max(halfExtents.x, 0.01f),
        std::max(halfExtents.y, 0.01f),
        std::max(halfExtents.z, 0.01f)};
    const std::array<Physics::Vector3, 8> corners = {
        localPos + localRot.Rotate({-h.x, -h.y, -h.z}),
        localPos + localRot.Rotate({ h.x, -h.y, -h.z}),
        localPos + localRot.Rotate({ h.x,  h.y, -h.z}),
        localPos + localRot.Rotate({-h.x,  h.y, -h.z}),
        localPos + localRot.Rotate({-h.x, -h.y,  h.z}),
        localPos + localRot.Rotate({ h.x, -h.y,  h.z}),
        localPos + localRot.Rotate({ h.x,  h.y,  h.z}),
        localPos + localRot.Rotate({-h.x,  h.y,  h.z}),
    };
    constexpr std::array<std::array<uint32, 3>, 12> kTris = {{
        {{0, 2, 1}}, {{0, 3, 2}}, // -Z
        {{4, 5, 6}}, {{4, 6, 7}}, // +Z
        {{0, 1, 5}}, {{0, 5, 4}}, // -Y
        {{3, 6, 2}}, {{3, 7, 6}}, // +Y
        {{0, 4, 7}}, {{0, 7, 3}}, // -X
        {{1, 2, 6}}, {{1, 6, 5}}, // +X
    }};
    for (const auto& tri : kTris)
        AppendFlatTriangle(mesh, corners[tri[0]], corners[tri[1]], corners[tri[2]]);
}

std::shared_ptr<Mesh> BuildDestructibleRenderMesh(const std::vector<Physics::FracturePieceMesh>& pieceMeshes,
                                                  const std::vector<Physics::Transform>& pieceWorldTransforms,
                                                  const Physics::Transform& rootTransform)
{
    if (pieceMeshes.empty() || pieceWorldTransforms.size() != pieceMeshes.size())
        return nullptr;

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "DestructibleGeometryCollection";

    const Physics::Quaternion invRootRot = rootTransform.rotation.Normalized().Conjugated();

    for (std::size_t pIdx = 0; pIdx < pieceMeshes.size(); ++pIdx)
    {
        const Physics::FracturePieceMesh& piece = pieceMeshes[pIdx];
        const Physics::Transform& pieceWorld = pieceWorldTransforms[pIdx];
        const Physics::Vector3 localPos = invRootRot.Rotate(pieceWorld.position - rootTransform.position);
        const Physics::Quaternion localRot = (invRootRot * pieceWorld.rotation.Normalized()).Normalized();

        if (piece.vertices.size() >= 3u && piece.indices.size() >= 3u)
        {
            const std::size_t triCount = piece.indices.size() / 3u;
            for (std::size_t t = 0; t < triCount; ++t)
            {
                const uint32 i0 = piece.indices[t * 3u + 0u];
                const uint32 i1 = piece.indices[t * 3u + 1u];
                const uint32 i2 = piece.indices[t * 3u + 2u];
                if (i0 >= piece.vertices.size() || i1 >= piece.vertices.size() || i2 >= piece.vertices.size())
                    continue;
                const Physics::Vector3 p0 = localPos + localRot.Rotate(piece.vertices[i0]);
                const Physics::Vector3 p1 = localPos + localRot.Rotate(piece.vertices[i1]);
                const Physics::Vector3 p2 = localPos + localRot.Rotate(piece.vertices[i2]);
                AppendFlatTriangle(*mesh, p0, p1, p2);
            }
        }
        else
        {
            AppendPieceBoxFallback(*mesh, piece.halfExtents, localPos, localRot);
        }
    }

    if (mesh->Vertices.empty() || mesh->Indices.empty())
        return nullptr;
    return mesh;
}

bool ShardTransformsChanged(const std::vector<Physics::Transform>& a,
                            const std::vector<Physics::Transform>& b)
{
    if (a.size() != b.size())
        return true;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const Physics::Vector3 dp = a[i].position - b[i].position;
        if (dp.LengthSquared() > 1.0e-8f)
            return true;
        const float32 dot = std::abs(glm::dot(a[i].rotation.GetGLM(), b[i].rotation.GetGLM()));
        if (dot < 0.999999f)
            return true;
    }
    return false;
}

void FlushMeshPublishes(ECS::World& world,
                        const std::vector<PendingMeshPublish>& publishes,
                        Engine::Renderer::RenderServices* renderServices)
{
    if (publishes.empty())
        return;
    auto& svc = Engine::Renderer::ProceduralMeshInstanceService::Get();
    for (const PendingMeshPublish& pub : publishes)
    {
        svc.UpsertEntityMesh(pub.providerId, renderServices, world, pub.entity,
                             pub.worldTransform, pub.payload);
    }
}

void GatherClothColliders(ECS::World& world,
                          std::vector<ClothCapsuleCollider>& outCapsules,
                          std::vector<ClothPlaneCollider>& outPlanes)
{
    outCapsules.clear();
    outPlanes.clear();

    auto qCap = world.Query<ECS::Read<GameEngine::Components::WorldTransform>,
                            ECS::Read<GameEngine::Components::CapsuleColliderShape>>();
    qCap.Each(
        [&outCapsules](ECS::EntityHandle /*entity*/,
                       const GameEngine::Components::WorldTransform& wt,
                       const GameEngine::Components::CapsuleColliderShape& cap)
        {
            if (!(cap.radius > 0.0f) || cap.halfHeight < 0.0f)
                return;
            ClothCapsuleCollider col{};
            col.hull.BuildCapsuleApproximation(cap.radius, cap.halfHeight, 24u);
            col.position = Physics::Vector3{
                static_cast<float32>(wt.Position.X),
                static_cast<float32>(wt.Position.Y),
                static_cast<float32>(wt.Position.Z)};
            Physics::Quaternion axisRot = Physics::Quaternion::Identity();
            if (cap.axis == 0u)
                axisRot = Physics::Quaternion::FromAxisAngle(Physics::Vector3{0.0f, 0.0f, 1.0f}, -kHalfPi);
            else if (cap.axis == 2u)
                axisRot = Physics::Quaternion::FromAxisAngle(Physics::Vector3{1.0f, 0.0f, 0.0f}, kHalfPi);
            col.rotation = (RotationFromWorldTransform(wt) * axisRot).Normalized();
            col.skinThickness = kClothSkinThickness;
            outCapsules.push_back(col);
        });

    auto qPlane = world.Query<ECS::Optional<GameEngine::Components::WorldTransform>,
                              ECS::Read<GameEngine::Components::PlaneColliderShape>>();
    qPlane.Each(
        [&outPlanes](ECS::EntityHandle /*entity*/,
                     const GameEngine::Components::WorldTransform* wt,
                     const GameEngine::Components::PlaneColliderShape& p)
        {
            const Physics::Vector3 rawNormal{p.normalX, p.normalY, p.normalZ};
            const float32 len = rawNormal.Length();
            if (len <= 1.0e-5f)
                return;
            const Physics::Vector3 localNormal = rawNormal / len;
            const float32 localD = p.d / len;
            Physics::Vector3 worldNormal = localNormal;
            Physics::Vector3 originOffset{};
            if (wt)
            {
                worldNormal = NormalizeOrDefault(RotationFromWorldTransform(*wt).Rotate(localNormal), localNormal);
                originOffset = Physics::Vector3{
                    static_cast<float32>(wt->Position.X),
                    static_cast<float32>(wt->Position.Y),
                    static_cast<float32>(wt->Position.Z)};
            }
            ClothPlaneCollider col{};
            col.plane.Normal = worldNormal;
            col.plane.Offset = Physics::Vector3::Dot(worldNormal, originOffset) - localD;
            col.skinThickness = kClothSkinThickness;
            outPlanes.push_back(col);
        });
}

void ResolveClothColliders(Physics::ClothVbdSolver& solver,
                           const std::vector<ClothCapsuleCollider>& capsules,
                           const std::vector<ClothPlaneCollider>& planes)
{
    if (capsules.empty() && planes.empty())
        return;

    const auto& positions = solver.GetPositions();
    const auto& prevPositions = solver.GetPreviousPositions();
    bool anyResolved = false;

    for (uint32 i = 0; i < static_cast<uint32>(positions.size()); ++i)
    {
        if (solver.IsVertexPinned(i))
            continue;

        const Physics::Vector3 prevPos = (i < prevPositions.size()) ? prevPositions[i] : positions[i];
        Physics::Vector3 resolved = positions[i];
        bool vertexHit = false;

        for (const ClothCapsuleCollider& cap : capsules)
        {
            const Physics::BoneHullContactResult hit =
                cap.hull.ResolveWorld(prevPos, resolved, cap.position, cap.rotation, cap.skinThickness);
            if (hit.Collided)
            {
                resolved = hit.PushOutPosition;
                vertexHit = true;
            }
        }

        for (const ClothPlaneCollider& pl : planes)
        {
            const float32 dist = Physics::Vector3::Dot(pl.plane.Normal, resolved) - pl.plane.Offset;
            if (dist < pl.skinThickness)
            {
                resolved = resolved + pl.plane.Normal * (pl.skinThickness - dist);
                vertexHit = true;
            }
        }

        if (vertexHit)
        {
            solver.SetVertexPosition(i, resolved, true);
            anyResolved = true;
        }
    }

    if (anyResolved)
        solver.RecomputeNormals();
}

void SyncConstraints(ECS::World& world, Physics::PhysicsWorld& pw, std::uint64_t gen)
{
    auto query = world.Query<ECS::Read<GameEngine::Components::WorldTransform>,
                             ECS::Read<GameEngine::Components::PhysicsBody>,
                             ECS::Write<GameEngine::Components::PhysicsConstraint>>();
    query.Each(
        [&](ECS::EntityHandle /*entity*/,
            const GameEngine::Components::WorldTransform& wtA,
            const GameEngine::Components::PhysicsBody& bodyA,
            GameEngine::Components::PhysicsConstraint& comp)
        {
            if (comp.initialized && comp.worldGeneration != gen)
            {
                comp.handle = {};
                comp.initialized = false;
            }

            if (!comp.initialized)
            {
                if (!bodyA.initialized || !pw.IsBodyValid(bodyA.body))
                    return;

                Physics::BodyHandle bodyHandleB{};
                Physics::WorldPosition anchorBWorld = wtA.Position;
                if (comp.targetEntity.IsValid())
                {
                    const auto* bodyB = world.GetComponent<GameEngine::Components::PhysicsBody>(comp.targetEntity);
                    if (!bodyB || !bodyB->initialized || !pw.IsBodyValid(bodyB->body))
                        return;
                    bodyHandleB = bodyB->body;
                    if (const auto* wtB = world.GetComponent<GameEngine::Components::WorldTransform>(comp.targetEntity))
                        anchorBWorld = wtB->Position;
                }

                const Physics::WorldPosition anchorAWorld{
                    wtA.Position.X + comp.localAnchorX,
                    wtA.Position.Y + comp.localAnchorY,
                    wtA.Position.Z + comp.localAnchorZ};
                anchorBWorld = Physics::WorldPosition{
                    anchorBWorld.X + comp.targetAnchorX,
                    anchorBWorld.Y + comp.targetAnchorY,
                    anchorBWorld.Z + comp.targetAnchorZ};

                const Physics::Vector3 axis = NormalizeOrDefault(
                    Physics::Vector3{comp.axisX, comp.axisY, comp.axisZ},
                    Physics::Vector3{0.0f, 1.0f, 0.0f});
                const Physics::Vector3 normalAxis = OrthogonalNormalAxis(axis);

                Physics::ConstraintDefinition def{};
                switch (comp.kind)
                {
                case GameEngine::Components::ConstraintKind::Distance:
                {
                    Physics::DistanceConstraintSettings s{};
                    s.bodyA = bodyA.body;
                    s.bodyB = bodyHandleB;
                    s.enableCollision = comp.enableCollision;
                    s.space = Physics::ConstraintSpace::WorldSpace;
                    s.anchorA = anchorAWorld;
                    s.anchorB = anchorBWorld;
                    s.minDistance = comp.minLimit;
                    s.maxDistance = comp.maxLimit;
                    def = s;
                    break;
                }
                case GameEngine::Components::ConstraintKind::Fixed:
                {
                    Physics::FixedConstraintSettings s{};
                    s.bodyA = bodyA.body;
                    s.bodyB = bodyHandleB;
                    s.enableCollision = comp.enableCollision;
                    s.space = Physics::ConstraintSpace::WorldSpace;
                    s.autoDetectPoint = true;
                    s.anchorA = anchorAWorld;
                    s.anchorB = anchorBWorld;
                    def = s;
                    break;
                }
                case GameEngine::Components::ConstraintKind::Point:
                {
                    Physics::PointConstraintSettings s{};
                    s.bodyA = bodyA.body;
                    s.bodyB = bodyHandleB;
                    s.enableCollision = comp.enableCollision;
                    s.space = Physics::ConstraintSpace::WorldSpace;
                    s.anchorA = anchorAWorld;
                    s.anchorB = anchorBWorld;
                    def = s;
                    break;
                }
                case GameEngine::Components::ConstraintKind::Hinge:
                {
                    Physics::HingeConstraintSettings s{};
                    s.bodyA = bodyA.body;
                    s.bodyB = bodyHandleB;
                    s.enableCollision = comp.enableCollision;
                    s.space = Physics::ConstraintSpace::WorldSpace;
                    s.anchorA = anchorAWorld;
                    s.anchorB = anchorBWorld;
                    s.hingeAxisA = axis;
                    s.hingeAxisB = axis;
                    s.normalAxisA = normalAxis;
                    s.normalAxisB = normalAxis;
                    if (comp.maxLimit >= comp.minLimit && comp.minLimit > -1.0f * 100.0f)
                    {
                        s.limitsMin = comp.minLimit;
                        s.limitsMax = comp.maxLimit;
                    }
                    def = s;
                    break;
                }
                case GameEngine::Components::ConstraintKind::Slider:
                {
                    Physics::SliderConstraintSettings s{};
                    s.bodyA = bodyA.body;
                    s.bodyB = bodyHandleB;
                    s.enableCollision = comp.enableCollision;
                    s.space = Physics::ConstraintSpace::WorldSpace;
                    s.anchorA = anchorAWorld;
                    s.anchorB = anchorBWorld;
                    s.sliderAxisA = axis;
                    s.sliderAxisB = axis;
                    s.normalAxisA = normalAxis;
                    s.normalAxisB = normalAxis;
                    if (comp.maxLimit >= comp.minLimit)
                    {
                        s.limitsMin = comp.minLimit;
                        s.limitsMax = comp.maxLimit;
                    }
                    def = s;
                    break;
                }
                case GameEngine::Components::ConstraintKind::Cone:
                {
                    Physics::ConeConstraintSettings s{};
                    s.bodyA = bodyA.body;
                    s.bodyB = bodyHandleB;
                    s.enableCollision = comp.enableCollision;
                    s.space = Physics::ConstraintSpace::WorldSpace;
                    s.anchorA = anchorAWorld;
                    s.anchorB = anchorBWorld;
                    s.twistAxisA = axis;
                    s.twistAxisB = axis;
                    s.halfConeAngle = (comp.maxLimit > 0.0f) ? comp.maxLimit : 0.6f;
                    def = s;
                    break;
                }
                }

                comp.handle = pw.CreateConstraint(def);
                comp.initialized = comp.handle.IsValid();
                comp.worldGeneration = gen;
            }

            if (comp.initialized && pw.IsConstraintValid(comp.handle))
            {
                pw.SetConstraintEnabled(comp.handle, comp.enabled);
                const auto motorState = static_cast<Physics::ConstraintMotorState>(
                    std::min<uint8>(comp.motorMode, static_cast<uint8>(Physics::ConstraintMotorState::Position)));
                if (comp.kind == GameEngine::Components::ConstraintKind::Hinge)
                    pw.SetHingeMotor(comp.handle, motorState, comp.motorTarget);
                else if (comp.kind == GameEngine::Components::ConstraintKind::Slider)
                    pw.SetSliderMotor(comp.handle, motorState, comp.motorTarget);
            }
        });
}

void SyncVehicles(ECS::World& world, Physics::PhysicsWorld& pw, std::uint64_t gen)
{
    auto query = world.Query<ECS::Read<GameEngine::Components::PhysicsBody>,
                             ECS::Write<GameEngine::Components::WheeledVehicle>>();
    query.Each(
        [&](ECS::EntityHandle /*entity*/,
            const GameEngine::Components::PhysicsBody& body,
            GameEngine::Components::WheeledVehicle& veh)
        {
            if (veh.initialized && veh.worldGeneration != gen)
            {
                veh.handle = {};
                veh.initialized = false;
            }

            if (!veh.initialized)
            {
                if (!veh.enabled || !body.initialized || !pw.IsBodyValid(body.body))
                    return;

                Physics::VehicleSettings vs{};
                vs.chassisBody = body.body;
                vs.engine.maxTorque = veh.maxTorque;
                vs.engine.minRPM = veh.minRpm;
                vs.engine.maxRPM = veh.maxRpm;

                const uint32 wheelsToBuild = std::clamp(veh.wheelCount, 2u, 8u);
                const uint32 pairs = wheelsToBuild / 2u;
                for (uint32 p = 0; p < pairs; ++p)
                {
                    const float32 t = (pairs > 1u)
                                          ? (1.0f - 2.0f * (static_cast<float32>(p) / static_cast<float32>(pairs - 1u)))
                                          : 0.0f;
                    const float32 zPos = veh.chassisHalfLength * t;
                    const bool frontSteer = !veh.tracked && (p == 0u);
                    for (int side : {-1, 1})
                    {
                        Physics::WheelSettings w{};
                        w.position = Physics::Vector3{veh.chassisHalfWidth * static_cast<float32>(side), 0.0f, zPos};
                        w.radius = veh.wheelRadius;
                        w.width = veh.wheelWidth;
                        w.suspensionMinLength = veh.suspensionMinLength;
                        w.suspensionMaxLength = veh.suspensionMaxLength;
                        w.suspensionFrequency = veh.suspensionFrequency;
                        w.suspensionDamping = veh.suspensionDamping;
                        w.maxSteerAngleRadians = frontSteer ? veh.maxSteerAngleRadians : 0.0f;
                        vs.wheels.push_back(w);
                    }
                    Physics::VehicleDifferentialSettings diff{};
                    diff.leftWheel = static_cast<int32>(p * 2u);
                    diff.rightWheel = static_cast<int32>(p * 2u + 1u);
                    diff.engineTorqueRatio = 1.0f / static_cast<float32>(pairs);
                    vs.differentials.push_back(diff);
                }

                veh.handle = pw.CreateVehicle(vs);
                veh.initialized = veh.handle.IsValid();
                veh.worldGeneration = gen;
            }

            if (veh.initialized && pw.IsVehicleValid(veh.handle))
            {
                Physics::VehicleInput in{};
                in.throttle = veh.enabled ? veh.throttle : 0.0f;
                in.steer = veh.enabled && !veh.tracked ? veh.steer : 0.0f;
                in.brake = veh.enabled ? veh.brake : 1.0f;
                in.handBrake = veh.handBrake;
                pw.SetVehicleInput(veh.handle, in);

                if (veh.enabled && veh.tracked && std::abs(veh.steer) > 1.0e-3f &&
                    body.initialized && pw.IsBodyValid(body.body))
                {
                    // Skid-steer differential yaw torque for tracked vehicles.
                    pw.AddTorque(body.body, Physics::Vector3{0.0f, veh.steer * veh.maxTorque * 2.5f, 0.0f});
                }
            }
        });
}

void SyncCloths(ECS::World& world,
                float32 deltaTime,
                const Physics::Vector3& gravity,
                Engine::Renderer::RenderServices* renderServices)
{
    EnsureExternalProvidersRegistered();

    std::vector<ClothCapsuleCollider> capsules;
    std::vector<ClothPlaneCollider> planes;
    bool collidersGathered = false;
    std::vector<PendingMeshPublish> publishes;

    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);

        auto query = world.Query<ECS::Optional<GameEngine::Components::WorldTransform>,
                                 ECS::Write<GameEngine::Components::ClothSurface>>();
        query.Each(
            [&](ECS::EntityHandle entity,
                const GameEngine::Components::WorldTransform* wt,
                GameEngine::Components::ClothSurface& cloth)
            {
                bool needsPublish = false;
                ClothRuntimeEntry* entry =
                    (cloth.clothRuntimeId != 0u) ? store.Cloths.Find(cloth.clothRuntimeId) : nullptr;
                if (!cloth.initialized || cloth.clothRuntimeId == 0u || entry == nullptr)
                {
                    const std::uint64_t id = store.NextId++;
                    ClothRuntimeEntry newEntry{};
                    newEntry.cols = std::max(2u, cloth.cols);
                    newEntry.rows = std::max(2u, cloth.rows);

                    const float32 width = std::max(0.05f, cloth.width);
                    const float32 height = std::max(0.05f, cloth.height);
                    const Physics::Vector3 origin =
                        wt ? Physics::Vector3{static_cast<float32>(wt->Position.X),
                                              static_cast<float32>(wt->Position.Y),
                                              static_cast<float32>(wt->Position.Z)}
                           : Physics::Vector3{};

                    Physics::ClothVbdSettings vbdCfg{};
                    vbdCfg.Cols = newEntry.cols;
                    vbdCfg.Rows = newEntry.rows;
                    vbdCfg.Width = width;
                    vbdCfg.Height = height;
                    vbdCfg.TotalMass = 1.0f;
                    vbdCfg.StretchStiffness = std::clamp(1.0f / std::max(cloth.structuralCompliance, 1.0e-3f), 100.0f, 2000.0f);
                    vbdCfg.ShearStiffness = std::clamp(1.0f / std::max(cloth.shearCompliance, 2.0e-3f), 50.0f, 1000.0f);
                    vbdCfg.BendStiffness = std::clamp(1.0f / std::max(cloth.bendCompliance, 1.0e-2f), 10.0f, 400.0f);
                    vbdCfg.RayleighDamping = std::clamp(cloth.damping, 0.0f, 0.25f);
                    vbdCfg.Substeps = std::clamp(cloth.substeps, 1u, 8u);
                    vbdCfg.IterationsPerSubstep = 8u;
                    vbdCfg.EnableGeometricContact = (newEntry.cols * newEntry.rows <= 256u);

                    newEntry.vbdSolver.InitializeGrid(vbdCfg, origin);

                    Physics::ClothSettings compatCfg{};
                    compatCfg.cols = newEntry.cols;
                    compatCfg.rows = newEntry.rows;
                    compatCfg.width = width;
                    compatCfg.height = height;
                    compatCfg.structuralCompliance = cloth.structuralCompliance;
                    compatCfg.shearCompliance = cloth.shearCompliance;
                    compatCfg.bendCompliance = cloth.bendCompliance;
                    compatCfg.damping = cloth.damping;
                    compatCfg.aerodynamicDrag = cloth.aerodynamicDrag;
                    compatCfg.substeps = std::max(1u, cloth.substeps);
                    newEntry.compatMesh.InitializeGrid(compatCfg, origin);

                    if (cloth.pinTopRow)
                    {
                        for (uint32 c = 0; c < newEntry.cols; ++c)
                        {
                            newEntry.vbdSolver.PinVertex(c, true);
                            newEntry.compatMesh.PinVertex(c, true);
                        }
                    }
                    else if (cloth.pinTopCorners)
                    {
                        newEntry.vbdSolver.PinVertex(0u, true);
                        newEntry.vbdSolver.PinVertex(newEntry.cols - 1u, true);
                        newEntry.compatMesh.PinVertex(0u, true);
                        newEntry.compatMesh.PinVertex(newEntry.cols - 1u, true);
                    }

                    cloth.clothRuntimeId = id;
                    cloth.vertexCount = newEntry.vbdSolver.GetVertexCount();
                    cloth.initialized = true;
                    entry = &store.Cloths.InsertOrAssign(id, std::move(newEntry));
                    needsPublish = true;
                }

                if (cloth.enabled && deltaTime > 0.0f && entry)
                {
                    if (!collidersGathered)
                    {
                        GatherClothColliders(world, capsules, planes);
                        collidersGathered = true;
                    }

                    const Physics::Vector3 wind{cloth.windX, cloth.windY, cloth.windZ};
                    const float32 drag = std::max(cloth.aerodynamicDrag, 0.0f);
                    Physics::Vector3 avgNormal{0.0f, 0.0f, 0.0f};
                    for (const Physics::Vector3& n : entry->vbdSolver.GetNormals())
                        avgNormal = avgNormal + n;
                    avgNormal = NormalizeOrDefault(avgNormal, Physics::Vector3{0.0f, 0.0f, 1.0f});
                    const float32 windProj = Physics::Vector3::Dot(wind, avgNormal);
                    const Physics::Vector3 externalAccel = avgNormal * (windProj * drag) + wind * (0.25f * drag);

                    entry->vbdSolver.Step(deltaTime, gravity, externalAccel);
                    ResolveClothColliders(entry->vbdSolver, capsules, planes);

                    entry->compatMesh.Step(deltaTime, gravity, wind);
                    entry->compatMesh.RecomputeNormals();
                    needsPublish = true;
                }

                if (needsPublish && entry)
                {
                    const GameEngine::Components::WorldTransform publishWt =
                        MakePublishWorldTransform(wt, Physics::Transform{});
                    if (auto cpuMesh = BuildClothRenderMesh(*entry, publishWt))
                    {
                        ++entry->geometryRevision;
                        Engine::Renderer::ProceduralMeshPayload payload{};
                        payload.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*cpuMesh);
                        payload.CpuMesh = std::move(cpuMesh);
                        payload.GeometryRevision = entry->geometryRevision;
                        payload.BaseColor = Mathematics::Vector4{0.76f, 0.74f, 0.70f, 1.0f};
                        payload.Roughness = 0.85f;
                        payload.Metallic = 0.0f;
                        payload.DoubleSided = true;
                        publishes.push_back(PendingMeshPublish{kClothProviderId, entity, publishWt, std::move(payload)});
                    }
                }
            });
    }

    FlushMeshPublishes(world, publishes, renderServices);
}

void SyncRagdolls(ECS::World& world, Physics::PhysicsWorld& pw, std::uint64_t gen)
{
    auto query = world.Query<ECS::Optional<GameEngine::Components::WorldTransform>,
                             ECS::Write<GameEngine::Components::PhysicsRagdoll>>();
    query.Each(
        [&](ECS::EntityHandle /*entity*/,
            const GameEngine::Components::WorldTransform* wt,
            GameEngine::Components::PhysicsRagdoll& ragdoll)
        {
            if (ragdoll.initialized && ragdoll.worldGeneration != gen)
            {
                ragdoll.handle = {};
                ragdoll.initialized = false;
            }

            if (!ragdoll.initialized && ragdoll.active)
            {
                auto& store = GetStore();
                Physics::ShapeHandle limbShape{};
                Physics::ShapeHandle headShape{};
                {
                    std::lock_guard<std::mutex> lock(store.Mutex);
                    if (auto* existing = store.RagdollCapsuleShapes.Find(pw.GetBodyCount() & 0u))
                        limbShape = *existing;
                    if (!limbShape.IsValid() || !pw.IsShapeValid(limbShape))
                    {
                        limbShape = pw.CreateShape(
                            Physics::CapsuleShapeDef{ragdoll.capsuleRadius, ragdoll.torsoHeight * 0.35f});
                        store.RagdollCapsuleShapes.InsertOrAssign(0u, limbShape);
                    }
                    if (auto* existingHead = store.RagdollHeadShapes.Find(0u))
                        headShape = *existingHead;
                    if (!headShape.IsValid() || !pw.IsShapeValid(headShape))
                    {
                        headShape = pw.CreateShape(Physics::SphereShapeDef{ragdoll.capsuleRadius * 1.15f});
                        store.RagdollHeadShapes.InsertOrAssign(0u, headShape);
                    }
                }

                const Physics::WorldPosition basePos = wt ? wt->Position : Physics::WorldPosition{0.0, 2.0, 0.0};
                Physics::RagdollSettings rs{};

                Physics::RagdollPartDesc pelvis{};
                pelvis.name = "Pelvis";
                pelvis.parentIndex = -1;
                pelvis.position = basePos;
                pelvis.shape = limbShape;
                pelvis.mass = ragdoll.partMass;

                Physics::RagdollPartDesc torso{};
                torso.name = "Torso";
                torso.parentIndex = 0;
                torso.position = Physics::WorldPosition{basePos.X, basePos.Y + ragdoll.torsoHeight * 0.65, basePos.Z};
                torso.jointAnchorWorld = Physics::WorldPosition{basePos.X, basePos.Y + ragdoll.torsoHeight * 0.3, basePos.Z};
                torso.shape = limbShape;
                torso.mass = ragdoll.partMass;

                Physics::RagdollPartDesc head{};
                head.name = "Head";
                head.parentIndex = 1;
                head.position = Physics::WorldPosition{basePos.X, basePos.Y + ragdoll.torsoHeight * 1.25, basePos.Z};
                head.jointAnchorWorld = Physics::WorldPosition{basePos.X, basePos.Y + ragdoll.torsoHeight * 1.0, basePos.Z};
                head.shape = headShape;
                head.mass = ragdoll.partMass * 0.45f;

                rs.parts = {pelvis, torso, head};
                ragdoll.handle = pw.CreateRagdoll(rs);
                ragdoll.partCount = static_cast<uint32>(rs.parts.size());
                ragdoll.initialized = ragdoll.handle.IsValid();
                ragdoll.worldGeneration = gen;
                ragdoll.rootX = static_cast<float32>(basePos.X);
                ragdoll.rootY = static_cast<float32>(basePos.Y);
                ragdoll.rootZ = static_cast<float32>(basePos.Z);
            }
        });
}

Physics::Transform ExtractDestructibleRootTransform(const GameEngine::Components::WorldTransform* wt,
                                                    const GameEngine::Components::Transform* t)
{
    Physics::Transform out{};
    if (wt)
    {
        out.position = wt->Position;
        GameEngine::Components::Transform temp{};
        temp.Position = wt->Position;
        temp.Basis = wt->Basis;
        const auto q = temp.GetRotation().GetGLM();
        out.rotation = Physics::Quaternion(q.w, q.x, q.y, q.z);
    }
    else if (t)
    {
        out.position = t->Position;
        const auto q = t->GetRotation().GetGLM();
        out.rotation = Physics::Quaternion(q.w, q.x, q.y, q.z);
    }
    return out;
}

void SyncDestructibles(ECS::World& world,
                       Physics::PhysicsWorld& pw,
                       std::uint64_t gen,
                       float32 deltaTime,
                       Engine::Renderer::RenderServices* renderServices)
{
    EnsureExternalProvidersRegistered();

    std::vector<PendingMeshPublish> publishes;
    std::vector<Physics::Transform> currentTransforms;

    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);

        auto query = world.Query<ECS::Optional<GameEngine::Components::WorldTransform>,
                                 ECS::Optional<GameEngine::Components::Transform>,
                                 ECS::Write<GameEngine::Components::DestructibleGeometryCollection>>();
        query.Each(
            [&](ECS::EntityHandle entity,
                const GameEngine::Components::WorldTransform* wt,
                const GameEngine::Components::Transform* t,
                GameEngine::Components::DestructibleGeometryCollection& dc)
            {
                const Physics::Transform rootTransform = ExtractDestructibleRootTransform(wt, t);
                bool forcePublish = false;

                DestructibleRuntimeEntry* entry =
                    (dc.runtimeId != 0u) ? store.Destructibles.Find(dc.runtimeId) : nullptr;
                if (!dc.initialized || dc.worldGeneration != gen || dc.runtimeId == 0u || !entry || !entry->instance)
                {
                    if (entry && entry->instance && entry->worldGeneration != gen)
                        entry->instance->DetachWorld();

                    const float32 hx = 0.5f * std::max(0.05f, dc.boundsX);
                    const float32 hy = 0.5f * std::max(0.05f, dc.boundsY);
                    const float32 hz = 0.5f * std::max(0.05f, dc.boundsZ);

                    Physics::VoronoiFractureDesc desc{};
                    desc.boundsMin = Physics::Vector3(-hx, -hy, -hz);
                    desc.boundsMax = Physics::Vector3(hx, hy, hz);
                    desc.seedCount = std::clamp(dc.seedCount, 2u, 64u);
                    desc.randomSeed = dc.randomSeed;
                    desc.density = std::max(1.0f, dc.density);
                    desc.baseDamageThreshold = std::max(0.1f, dc.baseDamageThreshold);
                    desc.bondStrengthPerArea = std::max(0.1f, dc.bondStrengthPerArea);
                    desc.anchorBottomPieces = dc.anchorBottomPieces;
                    desc.anchorBandHeight = dc.anchorBandHeight;

                    Physics::GeometryCollectionAsset asset = Physics::BuildVoronoiBoxCollection(desc);
                    auto instance = std::make_unique<Physics::GeometryCollectionInstance>();
                    instance->Initialize(asset, rootTransform, &pw);

                    const std::uint64_t id = store.NextId++;
                    dc.runtimeId = id;
                    dc.worldGeneration = gen;
                    dc.totalPieceCount = static_cast<uint32>(asset.pieces.size());
                    dc.intactPieceCount = instance->GetIntactPieceCount();
                    dc.detachedPieceCount = instance->GetDetachedPieceCount();
                    dc.initialized = true;

                    DestructibleRuntimeEntry newEntry{};
                    newEntry.worldGeneration = gen;
                    newEntry.instance = std::move(instance);
                    newEntry.pieceMeshes = std::move(asset.pieces);
                    entry = &store.Destructibles.InsertOrAssign(id, std::move(newEntry));
                    forcePublish = true;
                }

                if (dc.triggerBlast && entry && entry->instance)
                {
                    const Physics::Vector3 rootOrigin = rootTransform.position - Physics::WorldPosition{};
                    const Physics::Vector3 blastWorld = rootOrigin + rootTransform.rotation.Rotate(dc.blastLocalOffset);
                    entry->instance->ApplyRadialStrain(blastWorld, dc.blastRadius, dc.blastStrain, dc.blastImpulse);
                    dc.triggerBlast = false;
                    dc.intactPieceCount = entry->instance->GetIntactPieceCount();
                    dc.detachedPieceCount = entry->instance->GetDetachedPieceCount();
                    forcePublish = true;
                }

                if (entry && entry->instance && deltaTime > 0.0f)
                    (void)entry->instance->UpdateDebrisSleep(deltaTime);

                if (entry && entry->instance)
                {
                    currentTransforms.clear();
                    entry->instance->SyncTransformsFromPhysics(currentTransforms);
                    if (forcePublish || ShardTransformsChanged(entry->lastPublishedTransforms, currentTransforms))
                    {
                        if (auto cpuMesh = BuildDestructibleRenderMesh(entry->pieceMeshes, currentTransforms, rootTransform))
                        {
                            ++entry->geometryRevision;
                            entry->lastPublishedTransforms = currentTransforms;
                            const GameEngine::Components::WorldTransform publishWt =
                                MakePublishWorldTransform(wt, rootTransform);
                            Engine::Renderer::ProceduralMeshPayload payload{};
                            payload.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*cpuMesh);
                            payload.CpuMesh = std::move(cpuMesh);
                            payload.GeometryRevision = entry->geometryRevision;
                            payload.BaseColor = Mathematics::Vector4{0.68f, 0.65f, 0.60f, 1.0f};
                            payload.Roughness = 0.78f;
                            payload.Metallic = 0.0f;
                            payload.DoubleSided = false;
                            publishes.push_back(PendingMeshPublish{kDestructibleProviderId, entity, publishWt, std::move(payload)});
                        }
                    }
                }
            });
    }

    FlushMeshPublishes(world, publishes, renderServices);
}

} // namespace

Physics::ClothMesh* PhysicsAdvancedSyncSystem::FindRuntimeClothMesh(std::uint64_t runtimeId)
{
    if (runtimeId == 0u)
        return nullptr;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    ClothRuntimeEntry* entry = store.Cloths.Find(runtimeId);
    return entry ? &entry->compatMesh : nullptr;
}

Physics::ClothVbdSolver* PhysicsAdvancedSyncSystem::FindRuntimeClothVbdSolver(std::uint64_t runtimeId)
{
    if (runtimeId == 0u)
        return nullptr;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    ClothRuntimeEntry* entry = store.Cloths.Find(runtimeId);
    return entry ? &entry->vbdSolver : nullptr;
}

bool PhysicsAdvancedSyncSystem::PinRuntimeClothVertex(std::uint64_t runtimeId,
                                                      std::uint32_t vertexIndex,
                                                      bool pinned)
{
    if (runtimeId == 0u)
        return false;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    ClothRuntimeEntry* entry = store.Cloths.Find(runtimeId);
    if (!entry || vertexIndex >= entry->vbdSolver.GetVertexCount())
        return false;
    entry->vbdSolver.PinVertex(vertexIndex, pinned);
    if (vertexIndex < entry->compatMesh.VertexCount())
        entry->compatMesh.PinVertex(vertexIndex, pinned);
    return true;
}

bool PhysicsAdvancedSyncSystem::CopyClothVertices(std::uint64_t runtimeId,
                                                  std::vector<Mathematics::Vector3>& outPositions)
{
    outPositions.clear();
    if (runtimeId == 0u)
        return false;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const ClothRuntimeEntry* entry = store.Cloths.Find(runtimeId);
    if (!entry)
        return false;
    outPositions = entry->vbdSolver.GetPositions();
    return !outPositions.empty();
}

Physics::GeometryCollectionInstance* PhysicsAdvancedSyncSystem::FindRuntimeDestructible(std::uint64_t runtimeId)
{
    if (runtimeId == 0u)
        return nullptr;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    DestructibleRuntimeEntry* entry = store.Destructibles.Find(runtimeId);
    return entry ? entry->instance.get() : nullptr;
}

bool PhysicsAdvancedSyncSystem::CopyDestructibleShardTransforms(std::uint64_t runtimeId,
                                                                std::vector<Physics::Transform>& outTransforms)
{
    outTransforms.clear();
    if (runtimeId == 0u)
        return false;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const DestructibleRuntimeEntry* entry = store.Destructibles.Find(runtimeId);
    if (!entry || !entry->instance)
        return false;
    entry->instance->SyncTransformsFromPhysics(outTransforms);
    return !outTransforms.empty();
}

bool PhysicsAdvancedSyncSystem::ApplyDestructibleImpulse(ECS::World& world,
                                                         ECS::EntityHandle entity,
                                                         const Mathematics::Vector3& worldPoint,
                                                         const Mathematics::Vector3& impulse,
                                                         float radius)
{
    if (!entity.IsValid() || !(radius > 0.0f) || !std::isfinite(radius))
        return false;
    const float32 impulseMag = impulse.Length();
    if (!(impulseMag > 1.0e-5f) || !std::isfinite(impulseMag))
        return false;

    auto* dc = world.GetComponentForWrite<GameEngine::Components::DestructibleGeometryCollection>(entity);
    if (!dc || !dc->initialized || dc->runtimeId == 0u)
        return false;

    const auto* wt = world.GetComponent<GameEngine::Components::WorldTransform>(entity);
    const auto* t = world.GetComponent<GameEngine::Components::Transform>(entity);
    const Physics::Transform rootTransform = ExtractDestructibleRootTransform(wt, t);

    EnsureExternalProvidersRegistered();
    PendingMeshPublish pending{};
    bool hasPublish = false;

    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        DestructibleRuntimeEntry* entry = store.Destructibles.Find(dc->runtimeId);
        if (!entry || !entry->instance)
            return false;

        const float32 peakStrain = impulseMag * 2.0f;
        entry->instance->ApplyRadialStrain(worldPoint, radius, peakStrain, impulseMag);
        dc->intactPieceCount = entry->instance->GetIntactPieceCount();
        dc->detachedPieceCount = entry->instance->GetDetachedPieceCount();

        std::vector<Physics::Transform> currentTransforms;
        entry->instance->SyncTransformsFromPhysics(currentTransforms);
        if (auto cpuMesh = BuildDestructibleRenderMesh(entry->pieceMeshes, currentTransforms, rootTransform))
        {
            ++entry->geometryRevision;
            entry->lastPublishedTransforms = std::move(currentTransforms);
            const GameEngine::Components::WorldTransform publishWt = MakePublishWorldTransform(wt, rootTransform);
            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*cpuMesh);
            payload.CpuMesh = std::move(cpuMesh);
            payload.GeometryRevision = entry->geometryRevision;
            payload.BaseColor = Mathematics::Vector4{0.68f, 0.65f, 0.60f, 1.0f};
            payload.Roughness = 0.78f;
            payload.Metallic = 0.0f;
            payload.DoubleSided = false;
            pending = PendingMeshPublish{kDestructibleProviderId, entity, publishWt, std::move(payload)};
            hasPublish = true;
        }
        else
        {
            ++entry->geometryRevision;
        }
    }

    if (hasPublish)
    {
        Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
            pending.providerId, nullptr, world, pending.entity, pending.worldTransform, pending.payload);
    }
    return true;
}

bool PhysicsAdvancedSyncSystem::GetVehicleWheelTelemetry(Physics::VehicleHandle handle,
                                                         std::uint32_t wheelCount,
                                                         std::vector<VehicleWheelTelemetry>& outWheels)
{
    outWheels.clear();
    auto* pw = PhysicsWorldService::TryGet();
    if (!pw || !handle.IsValid() || !pw->IsVehicleValid(handle))
        return false;
    const std::uint32_t clamped = std::clamp(wheelCount, 2u, 8u);
    outWheels.reserve(clamped);
    for (std::uint32_t i = 0u; i < clamped; ++i)
    {
        const Physics::WheelState ws = pw->GetWheelState(handle, i);
        VehicleWheelTelemetry wt{};
        wt.hasContact = ws.hasContact;
        wt.suspensionLength = ws.suspensionLength;
        wt.steerAngle = ws.steerAngle;
        wt.rotationAngle = ws.rotationAngle;
        outWheels.push_back(wt);
    }
    return true;
}

void PhysicsAdvancedSyncSystem::ClearRuntimeState()
{
    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        store.Cloths.Clear();
        store.Destructibles.Clear();
        store.RagdollCapsuleShapes.Clear();
        store.RagdollHeadShapes.Clear();
        store.NextId = 1u;
    }
    auto& svc = Engine::Renderer::ProceduralMeshInstanceService::Get();
    svc.ReleaseProvider(kClothProviderId, nullptr);
    svc.ReleaseProvider(kDestructibleProviderId, nullptr);
}

void PhysicsAdvancedSyncSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t gen = PhysicsWorldService::GetWorldGeneration();
    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        if (store.LastWorldGeneration != gen)
        {
            store.RagdollCapsuleShapes.Clear();
            store.RagdollHeadShapes.Clear();
            for (auto& [id, entry] : store.Destructibles)
            {
                if (entry.instance && entry.worldGeneration != gen)
                    entry.instance->DetachWorld();
            }
            store.Destructibles.Clear();
            store.LastWorldGeneration = gen;
        }
    }

    auto* pw = PhysicsWorldService::TryGet();
    const Physics::Vector3 gravity = PhysicsWorldService::GetSettings().gravity;
    SyncCloths(world, deltaTime, gravity, m_RenderServices);

    if (!pw)
        return;

    SyncConstraints(world, *pw, gen);
    SyncVehicles(world, *pw, gen);
    SyncRagdolls(world, *pw, gen);
    SyncDestructibles(world, *pw, gen, deltaTime, m_RenderServices);
}

void PhysicsAdvancedWritebackSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    auto* pw = PhysicsWorldService::TryGet();
    if (!pw)
        return;

    {
        auto qVeh = world.Query<ECS::Read<GameEngine::Components::PhysicsBody>,
                                ECS::Write<GameEngine::Components::WheeledVehicle>>();
        qVeh.Each(
            [pw](ECS::EntityHandle /*e*/,
                 const GameEngine::Components::PhysicsBody& body,
                 GameEngine::Components::WheeledVehicle& veh)
            {
                if (!veh.initialized || !pw->IsVehicleValid(veh.handle))
                    return;
                const Physics::VehicleState st = pw->GetVehicleState(veh.handle);
                veh.engineRpm = st.engineRPM;
                veh.currentGear = st.currentGear;
                if (body.initialized && pw->IsBodyValid(body.body))
                    veh.speedMps = pw->GetLinearVelocity(body.body).Length();

                const uint32 wheels = std::clamp(veh.wheelCount, 2u, 8u);
                uint32 grounded = 0u;
                float32 rotSum = 0.0f;
                for (uint32 wi = 0u; wi < wheels; ++wi)
                {
                    const Physics::WheelState ws = pw->GetWheelState(veh.handle, wi);
                    if (ws.hasContact)
                        ++grounded;
                    rotSum += ws.rotationAngle;
                }
                veh.groundedWheelCount = grounded;
                veh.averageWheelRotation = wheels > 0u ? (rotSum / static_cast<float32>(wheels)) : 0.0f;
            });
    }

    {
        auto qRag = world.Query<ECS::Write<GameEngine::Components::PhysicsRagdoll>>();
        std::vector<Physics::Transform> transforms;
        qRag.Each(
            [pw, &transforms](ECS::EntityHandle /*e*/, GameEngine::Components::PhysicsRagdoll& rag)
            {
                if (!rag.initialized || !pw->IsRagdollValid(rag.handle))
                    return;
                transforms.clear();
                if (pw->GetRagdollBodyTransforms(rag.handle, transforms) && !transforms.empty())
                {
                    rag.rootX = static_cast<float32>(transforms[0].position.X);
                    rag.rootY = static_cast<float32>(transforms[0].position.Y);
                    rag.rootZ = static_cast<float32>(transforms[0].position.Z);
                }
            });
    }

    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        auto qDestr = world.Query<ECS::Write<GameEngine::Components::DestructibleGeometryCollection>>();
        qDestr.Each(
            [&store](ECS::EntityHandle /*e*/, GameEngine::Components::DestructibleGeometryCollection& dc)
            {
                if (!dc.initialized || dc.runtimeId == 0u)
                    return;
                const DestructibleRuntimeEntry* entry = store.Destructibles.Find(dc.runtimeId);
                if (!entry || !entry->instance)
                    return;
                dc.intactPieceCount = entry->instance->GetIntactPieceCount();
                dc.detachedPieceCount = entry->instance->GetDetachedPieceCount();
            });
    }
}

} // namespace GameEngine::PhysicsECS
