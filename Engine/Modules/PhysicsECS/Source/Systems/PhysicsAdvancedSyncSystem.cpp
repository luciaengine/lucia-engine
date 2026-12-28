#include "PhysicsECS/Systems/PhysicsAdvancedSyncSystem.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Physics/ClothSimulation.h"
#include "Physics/GeometryCollection.h"
#include "Physics/PhysicsConstraints.h"
#include "Physics/PhysicsRagdoll.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsVehicles.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/DestructibleGeometryCollection.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsConstraint.h"
#include "PhysicsECS/Components/PhysicsRagdoll.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <memory>
#include <mutex>

namespace GameEngine::PhysicsECS
{
namespace
{

struct DestructibleRuntimeEntry
{
    std::uint64_t worldGeneration = 0u;
    std::unique_ptr<Physics::GeometryCollectionInstance> instance;
};

struct ClothRuntimeStore
{
    std::mutex Mutex;
    std::uint64_t NextId = 1u;
    FlatMap<std::uint64_t, Physics::ClothMesh> Meshes;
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

void SyncCloths(ECS::World& world, float32 deltaTime, const Physics::Vector3& gravity)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);

    auto query = world.Query<ECS::Optional<GameEngine::Components::WorldTransform>,
                             ECS::Write<GameEngine::Components::ClothSurface>>();
    query.Each(
        [&](ECS::EntityHandle /*entity*/,
            const GameEngine::Components::WorldTransform* wt,
            GameEngine::Components::ClothSurface& cloth)
        {
            if (!cloth.initialized || cloth.clothRuntimeId == 0u ||
                store.Meshes.Find(cloth.clothRuntimeId) == nullptr)
            {
                const std::uint64_t id = store.NextId++;
                Physics::ClothMesh mesh;
                Physics::ClothSettings cfg{};
                cfg.cols = std::max(2u, cloth.cols);
                cfg.rows = std::max(2u, cloth.rows);
                cfg.width = std::max(0.05f, cloth.width);
                cfg.height = std::max(0.05f, cloth.height);
                cfg.structuralCompliance = cloth.structuralCompliance;
                cfg.shearCompliance = cloth.shearCompliance;
                cfg.bendCompliance = cloth.bendCompliance;
                cfg.damping = cloth.damping;
                cfg.aerodynamicDrag = cloth.aerodynamicDrag;
                cfg.substeps = std::max(1u, cloth.substeps);

                const Physics::Vector3 origin =
                    wt ? Physics::Vector3{static_cast<float32>(wt->Position.X),
                                          static_cast<float32>(wt->Position.Y),
                                          static_cast<float32>(wt->Position.Z)}
                       : Physics::Vector3{};
                mesh.InitializeGrid(cfg, origin);
                if (cloth.pinTopRow)
                {
                    for (uint32 c = 0; c < cfg.cols; ++c)
                        mesh.PinVertex(c, true);
                }
                else if (cloth.pinTopCorners)
                {
                    mesh.PinVertex(0u, true);
                    mesh.PinVertex(cfg.cols - 1u, true);
                }
                cloth.clothRuntimeId = id;
                cloth.vertexCount = mesh.VertexCount();
                cloth.initialized = true;
                store.Meshes.InsertOrAssign(id, std::move(mesh));
            }

            if (cloth.enabled && deltaTime > 0.0f)
            {
                if (Physics::ClothMesh* m = store.Meshes.Find(cloth.clothRuntimeId))
                {
                    m->Step(deltaTime, gravity, Physics::Vector3{cloth.windX, cloth.windY, cloth.windZ});
                    m->RecomputeNormals();
                }
            }
        });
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

void SyncDestructibles(ECS::World& world, Physics::PhysicsWorld& pw, std::uint64_t gen, float32 deltaTime)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);

    auto query = world.Query<ECS::Optional<GameEngine::Components::WorldTransform>,
                             ECS::Optional<GameEngine::Components::Transform>,
                             ECS::Write<GameEngine::Components::DestructibleGeometryCollection>>();
    query.Each(
        [&](ECS::EntityHandle /*entity*/,
            const GameEngine::Components::WorldTransform* wt,
            const GameEngine::Components::Transform* t,
            GameEngine::Components::DestructibleGeometryCollection& dc)
        {
            const Physics::Transform rootTransform = ExtractDestructibleRootTransform(wt, t);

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

                const Physics::GeometryCollectionAsset asset = Physics::BuildVoronoiBoxCollection(desc);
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
                entry = &store.Destructibles.InsertOrAssign(id, std::move(newEntry));
            }

            if (dc.triggerBlast && entry && entry->instance)
            {
                const Physics::Vector3 rootOrigin = rootTransform.position - Physics::WorldPosition{};
                const Physics::Vector3 blastWorld = rootOrigin + rootTransform.rotation.Rotate(dc.blastLocalOffset);
                entry->instance->ApplyRadialStrain(blastWorld, dc.blastRadius, dc.blastStrain, dc.blastImpulse);
                dc.triggerBlast = false;
                dc.intactPieceCount = entry->instance->GetIntactPieceCount();
                dc.detachedPieceCount = entry->instance->GetDetachedPieceCount();
            }

            if (entry && entry->instance && deltaTime > 0.0f)
                (void)entry->instance->UpdateDebrisSleep(deltaTime);
        });
}

} // namespace

Physics::ClothMesh* PhysicsAdvancedSyncSystem::FindRuntimeClothMesh(std::uint64_t runtimeId)
{
    if (runtimeId == 0u)
        return nullptr;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    return store.Meshes.Find(runtimeId);
}

bool PhysicsAdvancedSyncSystem::CopyClothVertices(std::uint64_t runtimeId,
                                                  std::vector<Mathematics::Vector3>& outPositions)
{
    outPositions.clear();
    if (runtimeId == 0u)
        return false;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const Physics::ClothMesh* mesh = store.Meshes.Find(runtimeId);
    if (!mesh)
        return false;
    outPositions = mesh->GetPositions();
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
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Meshes.Clear();
    store.Destructibles.Clear();
    store.RagdollCapsuleShapes.Clear();
    store.RagdollHeadShapes.Clear();
    store.NextId = 1u;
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
    SyncCloths(world, deltaTime, gravity);

    if (!pw)
        return;

    SyncConstraints(world, *pw, gen);
    SyncVehicles(world, *pw, gen);
    SyncRagdolls(world, *pw, gen);
    SyncDestructibles(world, *pw, gen, deltaTime);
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
