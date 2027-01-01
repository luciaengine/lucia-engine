#include "DebugServer/Preview/PreviewGameplay.h"

#include "Components/Hierarchy.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "DebugServer/Preview/PreviewComponentState.h"
#include "DebugServer/Preview/PreviewContacts.h"
#include "DebugServer/Preview/PreviewJoints.h"
#include "DebugServer/Preview/PreviewSpawns.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/MovingPlatform.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "Types/Types.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
using Json = nlohmann::json;
using Preview::Scalar;
using Pause = ECS::SimulationClock::PauseSource;
using Position = Mathematics::WorldPosition;
using Scene = FastHashMap<std::string, ECS::EntityHandle>;

bool Refuse(std::string& error, std::string message)
{
    error = std::move(message);
    return false;
}

bool PausedBy(ECS::SimulationClock clock, Pause source)
{
    // Removing the other pause request on a copy preserves both independent owners.
    clock.Resume(source == Pause::Game ? Pause::Editor : Pause::Game);
    return clock.IsPaused();
}

bool IndexScene(ECS::World& world, Physics::PhysicsWorld* physics, Scene& index, std::string& error)
{
    if (!PausedBy(world.GetSimulationClock(), Pause::Editor))
        return Refuse(error, "Pause the editor before transferring gameplay.");
    // Include inactive entities. This runs only on an explicit version switch.
    bool unique = true;
    world.Query<ECS::Read<Components::SceneEntityTag>>().IncludeDisabled().Each(
        [&](ECS::EntityHandle entity, const Components::SceneEntityTag& tag)
        {
            if (unique && index.size() <= 16384)
                unique = !tag.View().empty() && index.emplace(std::string(tag.View()), entity).second;
        });
    if (!unique)
        return Refuse(error, "A saved scene ID is empty or duplicated.");
    if (index.size() > 16384)
        return Refuse(error, "The scene exceeds the 16384 entity preview limit.");
    for (const auto& [id, entity] : index)
    {
        const auto* body = world.GetComponent<Components::PhysicsBody>(entity);
        const auto* motor = world.GetComponent<Components::CharacterController>(entity);
        if (!world.HasComponent<Components::Transform>(entity) &&
            (body || motor || world.HasComponent<Components::MovingPlatform>(entity)))
            return Refuse(error, "Missing transform on " + id);
        if (body && (!physics || !body->initialized || !physics->IsBodyValid(body->body) || motor))
            return Refuse(error, "A live rigid body is unavailable on " + id);
        if (motor && (!physics || !motor->initialized || !physics->IsCharacterValid(motor->character)))
            return Refuse(error, "A live character controller is unavailable on " + id);
    }
    return true;
}

bool ParentId(ECS::World& world, const Scene& index, ECS::EntityHandle entity, std::string& id)
{
    const auto* parent = world.GetComponent<Components::Parent>(entity);
    if (!parent || !parent->Entity)
        return true;
    const auto* tag = world.GetComponent<Components::SceneEntityTag>(parent->Entity);
    if (!tag)
        return Preview::Spawns::FindParent(index, world, entity, parent->Entity, id);
    if (tag->View().empty())
        return false;
    id.assign(tag->View());
    return true;
}

Json XYZ(const Position& position)
{
    return {position.X, position.Y, position.Z};
}

Json XYZ(const Vector3& velocity)
{
    return {velocity.x, velocity.y, velocity.z};
}

const char* Motion(Physics::MotionType type)
{
    switch (type)
    {
    case Physics::MotionType::Static: return "static";
    case Physics::MotionType::Dynamic: return "dynamic";
    case Physics::MotionType::Kinematic: return "kinematic";
    }
    return "unknown";
}

Json SaveBody(Physics::PhysicsWorld& physics, const Components::PhysicsBody& body)
{
    const auto pose = physics.GetBodyTransform(body.body);
    const auto& q = pose.rotation.GetGLM();
    Json previous = nullptr;
    if (body.hasPrevPhysicsTransform)
    {
        const auto& last = body.prevPhysicsTransform;
        const auto& r = last.rotation.GetGLM();
        previous = {{"position", XYZ(last.position)}, {"rotation", {r.w, r.x, r.y, r.z}}};
    }
    return {{"previous", std::move(previous)}, {"motion", Motion(body.motionType)}, {"position", XYZ(pose.position)},
            {"rotation", {q.w, q.x, q.y, q.z}}, {"awake", physics.IsBodyActive(body.body)},
            {"linear", XYZ(physics.GetLinearVelocity(body.body))},
            {"angular", XYZ(physics.GetAngularVelocity(body.body))}};
}

Json SaveCharacter(Physics::PhysicsWorld& physics, const Components::CharacterController& motor)
{
    Json displacement = nullptr;
    if (motor.hasAnimationDisplacement)
        displacement = {motor.animationDisplacementX, motor.animationDisplacementY, motor.animationDisplacementZ};
    return {{"displacement", std::move(displacement)}, {"motor", static_cast<int>(motor.createdMotor)},
            {"position", XYZ(physics.GetCharacterTransform(motor.character).position)},
            {"linear", XYZ(physics.GetCharacterLinearVelocity(motor.character))},
            {"desired", {motor.desiredVelocityX, motor.desiredVelocityY, motor.desiredVelocityZ}},
            {"grounded", motor.grounded}, {"normal", {motor.groundNormalX, motor.groundNormalY, motor.groundNormalZ}},
            {"groundSpeed", motor.groundSpeedScale}};
}

bool ReadPosition(const Json& value, Position& out)
{
    return value.is_array() && value.size() == 3 && Scalar(value[0], out.X) && Scalar(value[1], out.Y)
        && Scalar(value[2], out.Z);
}

bool ReadVector(const Json& value, Vector3& out)
{
    return value.is_array() && value.size() == 3 && Scalar(value[0], out.x) && Scalar(value[1], out.y)
        && Scalar(value[2], out.z);
}

// A kinematic platform is driven from the distance along its path. Copying
// just the backend pose would move it back to its warmup position on the next step.
std::string PathId(ECS::World& world, const Components::MovingPlatform& platform)
{
    if (!world.IsValid(platform.path))
        return {};
    const auto* tag = world.GetComponent<Components::SceneEntityTag>(platform.path);
    return tag ? std::string(tag->View()) : std::string{};
}

struct Pose
{
    ECS::EntityHandle Entity;
    Components::Transform Local;
    Physics::Transform Backend;
    Physics::Transform Previous;
    bool HasPrevious = false;
    bool HasDisplacement = false;
    Vector3 Displacement{};
    Vector3 Linear;
    Vector3 Angular;
    Vector3 Force{};
    Vector3 Torque{};
    bool ReplaceForces = false;
    bool Awake = false;
    Vector3 Desired;
    Vector3 Normal;
    float GroundSpeed = 1;
    bool Grounded = false;
    bool Disabled = false;
    bool HasPlatform = false;
    Components::MovingPlatform Platform{};
};

// Restore(tick) intentionally keeps the current clock's residual time for
// scene loads. A live switch instead needs the source's interpolation phase.
// Build the clock off-world so a rejected packet cannot advance either game.
bool PrepareClock(const Json& state, ECS::SimulationClock& next, bool history)
{
    double scale;
    if (!Scalar(state.at("scale"), scale) || scale < 0 || scale > 1000)
        return false;
    if (history)
    {
        float alpha;
        if (!Scalar(state.at("alpha"), alpha) || alpha < 0 || alpha >= 1)
            return false;
        const double step = next.GetFixedDeltaSeconds();
        const auto cap = next.GetMaxStepsPerFrame();
        next = {};
        next.SetFixedDeltaSeconds(step);
        next.SetMaxStepsPerFrame(cap);
        const double residual = step * alpha;
        // Advance clamps frame deltas before applying the scale. Even a
        // slow fixed-step simulation can have more than one frame left over.
        constexpr double limit = ECS::SimulationClock::kMaxFrameDeltaSeconds;
        if (residual > limit && !next.SetTimeScale(residual / limit))
            return false;
        next.Advance(std::min(residual, limit));
        next.Advance(0);
        if (next.GetAlpha() != alpha)
            return false;
        next.Pause(Pause::Editor);
    }
    next.Restore(state.at("tick").get<uint64>());
    next.SetTimeScale(scale);
    if (state.at("gamePaused").get<bool>())
        next.Pause(Pause::Game);
    else
        next.Resume(Pause::Game);
    return true;
}

bool ReadTransform(const Json& value, Physics::Transform& pose)
{
    const Json& q = value.at("rotation");
    float w, x, y, z;
    if (!q.is_array() || q.size() != 4 || !Scalar(q[0], w) || !Scalar(q[1], x)
        || !Scalar(q[2], y) || !Scalar(q[3], z) || std::abs(w * w + x * x + y * y + z * z - 1) > .0001f)
        return false;
    pose.rotation = Quaternion(w, x, y, z);
    return ReadPosition(value.at("position"), pose.position);
}

bool ReadBody(const Json& value, const Components::PhysicsBody& body, Pose& pose, bool history)
{
    if (value.at("motion") != Motion(body.motionType) || !value.at("awake").is_boolean()
        || value.contains("previous") != history)
        return false;
    pose.HasPrevious = history && !value.at("previous").is_null();
    pose.Awake = value.at("awake").get<bool>();
    return (!pose.HasPrevious || ReadTransform(value.at("previous"), pose.Previous))
        && ReadTransform(value, pose.Backend) && ReadVector(value.at("linear"), pose.Linear)
        && ReadVector(value.at("angular"), pose.Angular);
}

bool ReadCharacter(const Json& value, const Components::CharacterController& motor, Pose& pose, bool history)
{
    if (value.contains("displacement") != history)
        return false;
    pose.HasDisplacement = history && !value.at("displacement").is_null();
    if (pose.HasDisplacement && !ReadVector(value.at("displacement"), pose.Displacement))
        return false;
    if (value.at("motor") != static_cast<int>(motor.createdMotor) || !value.at("grounded").is_boolean())
        return false;
    pose.Grounded = value.at("grounded").get<bool>();
    return ReadPosition(value.at("position"), pose.Backend.position) && ReadVector(value.at("linear"), pose.Linear)
        && ReadVector(value.at("desired"), pose.Desired) && ReadVector(value.at("normal"), pose.Normal)
        && Scalar(value.at("groundSpeed"), pose.GroundSpeed);
}

bool ReadPose(ECS::World& world, const Scene& index, const Json& value, Pose& pose, bool history)
{
    std::string parent;
    // A component added by a newer sender must not disappear on an older receiver.
    for (const auto& [key, _] : value.items())
        if (key != "parent" && key != "position" && key != "basis" && key != "disabled" && key != "platform" &&
            key != "body" && key != "character" && key != "switches" && key != "gameplayTags" &&
            key != "mesh" && key != "camera" && key != "light" && key != "clip")
            return false;
    if (!ParentId(world, index, pose.Entity, parent) || value.at("parent") != parent)
        return false;
    const auto& position = value.at("position");
    const auto& basis = value.at("basis");
    if (world.HasComponent<Components::Transform>(pose.Entity))
    {
        if (!ReadPosition(position, pose.Local.Position) || !basis.is_array() || basis.size() != 9)
            return false;
        for (size_t i = 0; i < 9; ++i)
            if (!Scalar(basis[i], pose.Local.Basis.Data()[i]))
                return false;
    }
    else if (!position.is_null() || !basis.is_null())
        return false;
    const auto* body = world.GetComponent<Components::PhysicsBody>(pose.Entity);
    const auto* motor = world.GetComponent<Components::CharacterController>(pose.Entity);
    if (value.contains("disabled") && !value.at("disabled").is_boolean())
        return false;
    pose.Disabled = value.value("disabled", false);
    const auto* platform = world.GetComponent<Components::MovingPlatform>(pose.Entity);
    if (value.contains("platform") != (platform != nullptr))
        return false;
    if (platform)
    {
        const auto& row = value.at("platform");
        const auto path = PathId(world, *platform);
        pose.HasPlatform = true;
        pose.Platform = *platform; // Keep the receiver's own path handle.
        if (path.empty() || row.at("path") != path || row.at("mode") != static_cast<int>(platform->pathMode)
            || (row.at("direction") != 1 && row.at("direction") != -1) || !row.at("finished").is_boolean()
            || !Scalar(row.at("distance"), pose.Platform.distance) || pose.Platform.distance < 0
            || !Scalar(row.at("pause"), pose.Platform.pauseRemaining) || pose.Platform.pauseRemaining < 0)
            return false;
        pose.Platform.direction = row.at("direction").get<int8>();
        pose.Platform.finished = row.at("finished").get<bool>();
    }
    return (body ? ReadBody(value.at("body"), *body, pose, history) : !value.contains("body"))
        && (motor ? ReadCharacter(value.at("character"), *motor, pose, history) : !value.contains("character"));
}

// Validate against the live receiving body, including a just-created spawn.
// A pre-accumulator snapshot must clear forces queued during preview warmup.
bool PrepareForces(const Components::PhysicsBody& body, Physics::PhysicsWorld& physics,
                   const Json& data, Pose& pose, bool forces)
{
    const bool dynamic = body.motionType == Physics::MotionType::Dynamic;
    if (data.contains("pending") != (forces && dynamic))
        return false;
    if (!dynamic)
        return true;
    Vector3 force, torque;
    pose.ReplaceForces = physics.ReadPendingForces(body.body, force, torque);
    if (!pose.ReplaceForces && physics.GetActiveBackend() == Physics::PhysicsBackend::Jolt)
        return false;
    if (!forces)
        return true;
    const auto& pending = data.at("pending");
    if (!pose.ReplaceForces)
        return pending.is_null();
    return pending.is_object() && pending.size() == 2 && ReadVector(pending.at("force"), pose.Force)
        && ReadVector(pending.at("torque"), pose.Torque);
}

bool ApplyPose(ECS::World& world, Physics::PhysicsWorld* physics, const Pose& pose)
{
    if (pose.Disabled != world.HasComponent<ECS::Disabled>(pose.Entity))
        world.SetEntityEnabledImmediate(pose.Entity, !pose.Disabled);
    if (pose.HasPlatform)
        *world.GetComponentForWrite<Components::MovingPlatform>(pose.Entity) = pose.Platform;
    // A write grant marks the whole chunk dirty. Leave unchanged scenery alone.
    const auto* local = world.GetComponent<Components::Transform>(pose.Entity);
    if (local && std::memcmp(local, &pose.Local, sizeof(pose.Local)) != 0)
        *world.GetComponentForWrite<Components::Transform>(pose.Entity) = pose.Local;
    if (world.GetComponent<Components::PhysicsBody>(pose.Entity))
    {
        auto* body = world.GetComponentForWrite<Components::PhysicsBody>(pose.Entity);
        const auto activation = pose.Awake ? Physics::ActivationMode::Activate : Physics::ActivationMode::DontActivate;
        physics->SetBodyTransform(body->body, pose.Backend, activation);
        if (body->motionType != Physics::MotionType::Static)
        {
            physics->SetLinearVelocity(body->body, pose.Linear);
            physics->SetAngularVelocity(body->body, pose.Angular);
            if (!pose.Awake)
                physics->SetBodyActive(body->body, false);
        }
        if (pose.ReplaceForces && !physics->ReplacePendingForces(body->body, pose.Force, pose.Torque))
            return false;
        // Keep both ends of the source interpolation interval. Never blend
        // from the destination's warmup pose or reuse its cached writeback.
        body->hasPrevPhysicsTransform = pose.HasPrevious;
        if (pose.HasPrevious)
            body->prevPhysicsTransform = pose.Previous;
        body->WritebackRecord.Valid = false;
    }
    if (world.GetComponent<Components::CharacterController>(pose.Entity))
    {
        auto* motor = world.GetComponentForWrite<Components::CharacterController>(pose.Entity);
        physics->SetCharacterPosition(motor->character, pose.Backend.position);
        physics->SetCharacterLinearVelocity(motor->character, pose.Linear);
        motor->desiredVelocityX = pose.Desired.x;
        motor->desiredVelocityY = pose.Desired.y;
        motor->desiredVelocityZ = pose.Desired.z;
        motor->grounded = pose.Grounded;
        motor->groundNormalX = pose.Normal.x;
        motor->groundNormalY = pose.Normal.y;
        motor->groundNormalZ = pose.Normal.z;
        motor->groundSpeedScale = pose.GroundSpeed;
        motor->hasAnimationDisplacement = pose.HasDisplacement;
        motor->animationDisplacementX = pose.Displacement.x;
        motor->animationDisplacementY = pose.Displacement.y;
        motor->animationDisplacementZ = pose.Displacement.z;
        motor->WritebackRecord.Valid = false;
    }
    return true;
}
} // namespace

Json PreviewGameplayExtensions()
{
    return {"platform", "disabled", "componentSwitches", "gameplayTags", "clipPlayback",
            "spawns", "contacts", "motionHistory", "cameraAndLight", "meshSettings",
            "pendingForces", "capsuleSpawns", "cameraLayers", "compoundContacts", "contactImpulses", "jointImpulses"};
}

using Preview::GameplayFormat;

static GameplayFormat ReadFormat(const Json& state)
{
    if (!state.contains("extensions"))
        return GameplayFormat::Legacy;
    const auto& extensions = state.at("extensions");
    const auto supported = PreviewGameplayExtensions();
    if (!extensions.is_array() || extensions.size() > supported.size() ||
        !std::equal(extensions.begin(), extensions.end(), supported.begin()))
        return GameplayFormat::Invalid;
    switch (const auto format = static_cast<GameplayFormat>(extensions.size()))
    {
    case GameplayFormat::Components:
    case GameplayFormat::Spawns:
    case GameplayFormat::History:
    case GameplayFormat::Meshes:
    case GameplayFormat::Forces:
    case GameplayFormat::Capsules:
    case GameplayFormat::CameraLayers:
    case GameplayFormat::Joints:
    case GameplayFormat::ContactImpulses:
        return format;
    default:
        return GameplayFormat::Invalid;
    }
}

bool CapturePreviewGameplay(ECS::World& world, Physics::PhysicsWorld* physics, Json& state, std::string& error)
{
    Scene index;
    if (!IndexScene(world, physics, index, error))
        return false;
    Json recipes;
    Preview::Spawns spawns(world, physics);
    if (!spawns.Discover(index, recipes, error))
        return false;
    if (index.empty())
        return Refuse(error, "No stable scene IDs or named runtime objects are available.");
    const auto& clock = world.GetSimulationClock();
    state = {{"schema", 1}, {"extensions", PreviewGameplayExtensions()},
             {"tick", clock.GetTick()}, {"step", clock.GetFixedDeltaSeconds()}, {"alpha", clock.GetAlpha()},
             {"scale", clock.GetTimeScale()}, {"gamePaused", PausedBy(clock, Pause::Game)},
             {"untagged", world.GetEntityCount() - index.size()}, {"entities", Json::object()}};
    // Keep the previous wire format for scenes without transferable joints.
    state["extensions"].erase(state["extensions"].end() - 1);
    state["spawns"] = std::move(recipes);
    auto& rows = state["entities"];
    for (const auto& [id, entity] : index)
    {
        std::string parent;
        if (!ParentId(world, index, entity, parent))
            return Refuse(error, "No transferable parent for " + id);
        auto& row = rows[id];
        // Settings and other non-spatial records still need identity and component validation.
        if (const auto* local = world.GetComponent<Components::Transform>(entity))
            row = {{"parent", parent}, {"position", XYZ(local->Position)},
                   {"basis", std::vector<float>(local->Basis.Data(), local->Basis.Data() + 9)}};
        else
            row = {{"parent", parent}, {"position", nullptr}, {"basis", nullptr}};
        if (!Preview::ComponentState::Capture(world, entity, row))
            return Refuse(error, "A loaded animation clip has no stable asset ID on " + id);
        if (world.HasComponent<ECS::Disabled>(entity))
            row["disabled"] = true;
        if (const auto* platform = world.GetComponent<Components::MovingPlatform>(entity))
        {
            const auto path = PathId(world, *platform);
            if (path.empty())
                return Refuse(error, "A moving platform has no saved path on " + id);
            row["platform"] = {{"path", path}, {"mode", static_cast<int>(platform->pathMode)},
                               {"distance", platform->distance}, {"direction", platform->direction},
                               {"pause", platform->pauseRemaining}, {"finished", platform->finished}};
        }
        if (const auto* body = world.GetComponent<Components::PhysicsBody>(entity))
        {
            auto& data = row["body"] = SaveBody(*physics, *body);
            if (body->motionType == Physics::MotionType::Dynamic)
            {
                auto& pending = data["pending"];
                Vector3 force, torque;
                if (physics->ReadPendingForces(body->body, force, torque))
                    pending = {{"force", XYZ(force)}, {"torque", XYZ(torque)}};
                else if (physics->GetActiveBackend() == Physics::PhysicsBackend::Jolt)
                    return Refuse(error, "Cannot read pending forces on " + id);
            }
        }
        if (const auto* motor = world.GetComponent<Components::CharacterController>(entity))
            row["character"] = SaveCharacter(*physics, *motor);
    }
    std::vector<std::string> order;
    if (!Preview::Spawns::ParentOrder(state.at("spawns"), rows, order))
        return Refuse(error, "A runtime parent chain is cyclic or incomplete.");
    if (!Preview::Contacts::Capture(world, physics, index, state, error))
        return false;
    return Preview::Joints{}.Capture(world, physics, index, state)
        || Refuse(error, "Preview joints need unique settings and transferable endpoints.");
}

bool RestorePreviewGameplay(ECS::World& world, Physics::PhysicsWorld* physics, const Json& state, std::string& error)
{
    Scene index;
    if (!IndexScene(world, physics, index, error))
        return false;
    // Stage missing entities separately. On rejection the batch tears down its new
    // entities and physics objects without touching any pre-existing pose or clock.
    Preview::Spawns spawns(world, physics);
    Preview::Contacts contacts;
    Preview::Joints joints;
    auto& clock = world.GetSimulationClock();
    std::vector<Pose> poses;
    Preview::ComponentState components;
    auto nextClock = clock;
    try
    {
        const auto& rows = state.at("entities");
        const auto format = ReadFormat(state);
        const bool runtime = format >= GameplayFormat::Spawns;
        const bool history = format >= GameplayFormat::History;
        if (format == GameplayFormat::Invalid
            || (!runtime && ((state.contains("spawns") && !state.at("spawns").empty())
                || (state.contains("contacts") && !state.at("contacts").empty())))
            || state.at("schema") != 1 || !rows.is_object() || rows.empty() || rows.size() > 16384 + Preview::Spawns::kLimit
            || !state.at("tick").is_number_unsigned() || state.at("tick") == std::numeric_limits<uint64>::max()
            || state.at("step") != clock.GetFixedDeltaSeconds() || !state.at("gamePaused").is_boolean()
            || !PrepareClock(state, nextClock, history))
            return Refuse(error, "The preview scene, simulation step or gameplay format differs.");
        std::string reason;
        if ((runtime && !spawns.Prepare(index, rows, state.at("spawns"), format >= GameplayFormat::Capsules, reason))
            || rows.size() != index.size())
            return Refuse(error, reason.empty() ? "Runtime object identities, parents or spawn settings differ." : reason);
        poses.reserve(index.size());
        for (const auto& [id, entity] : index)
        {
            auto& pose = poses.emplace_back();
            pose.Entity = entity;
            if (!rows.contains(id) || !ReadPose(world, index, rows.at(id), pose, history))
                return Refuse(error, "Incompatible gameplay state on " + id);
            if (!components.Read(world, entity, rows.at(id), format))
                return Refuse(error, "Check component switches, tags, mesh, camera, light and animation clips on " + id);
        }
        // Preserve the validation pass above before allocating any new physics objects.
        auto next = poses.begin();
        for (const auto& [id, entity] : index)
        {
            auto& pose = *next++;
            if (!spawns.BuildBody(entity, pose.Local, pose.Backend))
                return Refuse(error, "The preview could not create a dynamic body.");
            const auto* body = world.GetComponent<Components::PhysicsBody>(entity);
            if (body && !PrepareForces(*body, *physics, rows.at(id).at("body"), pose, format >= GameplayFormat::Forces))
                return Refuse(error, "Incompatible pending forces on " + id);
        }
        if (!joints.Read(world, physics, index, state, format))
            return Refuse(error, "Joint anchors, settings or solver impulses differ.");
        if (!contacts.Read(world, physics, index, state, format >= GameplayFormat::ContactImpulses, error))
            return false;
    }
    catch (const Json::exception&)
    {
        return Refuse(error, "Gameplay state is incomplete.");
    }
    if (!components.Apply(world))
        return Refuse(error, "A component switch could not be restored.");
    for (const Pose& pose : poses)
        if (!ApplyPose(world, physics, pose))
            return Refuse(error, "The preview body disappeared during restore.");
    if (!contacts.Apply(physics))
        return Refuse(error, "The preview could not restore the contact solver cache.");
    if (!joints.Apply(physics))
        return Refuse(error, "Could not restore the joint solver cache.");
    spawns.Commit();
    clock = nextClock;
    return true;
}
} // namespace GameEngine::Editor
