#pragma once

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/Preview/PreviewComponentState.h"
#include "DebugServer/Preview/PreviewPrimitive.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "Physics/ContactHistory.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "Types/FlatSet.h"
#include "Types/Types.h"
#include "Types/Utf8.h"

#include <algorithm>
#include <vector>

namespace GameEngine::Editor::Preview
{
// CreateEmptyEntity gives a runtime object a name but no saved scene tag. Match unique
// names in a separate namespace. Never write tags back to the running game.
class Spawns
{
    using Json = nlohmann::json;
    using Entity = ECS::EntityHandle;
    using Scene = FastHashMap<std::string, Entity>;
    using Body = Components::PhysicsBody;
    using Collider = Components::PhysicsCollider;
    using Sphere = Components::SphereColliderShape;
    using Box = Components::BoxColliderShape;
    using Capsule = Components::CapsuleColliderShape;
    static constexpr std::string_view kPrefix = "@spawn/";

public:
    static constexpr size_t kLimit = 512;
    Spawns(ECS::World& world, Physics::PhysicsWorld* physics) : m_World(world), m_Physics(physics) {}

    Spawns(const Spawns&) = delete;
    Spawns& operator=(const Spawns&) = delete;

    ~Spawns()
    {
        // A later row, component, or contact may still reject this transfer.
        for (auto entity : m_Created)
        {
            if (auto* body = m_World.GetComponentForWrite<Body>(entity))
            {
                if (body->body.IsValid())
                    m_Physics->DestroyBody(body->body);
                if (body->shape.IsValid())
                    m_Physics->DestroyShape(body->shape);
                Components::ClearPhysicsBodyRuntimeState(*body);
            }
            m_World.DestroyEntityImmediate(entity);
        }
    }

    void Commit() { m_Created.Clear(); }

    bool Discover(Scene& index, Json& recipes, std::string& error, const Json* requested = nullptr)
    {
        recipes = Json::object();
        bool valid = true;
        bool skipped = false;
        // Only retain names of supported entities. Their storage remains valid until
        // this read-only pass ends. Skipped entities contribute to the untagged count.
        FastHashMap<std::string_view, Entity> names;
        auto named = m_World.Query<ECS::Read<Components::Name>>();
        named.IncludeDisabled();
        named.Each([&](Entity entity, const Components::Name& name)
        {
            if (!valid || m_World.HasComponent<Components::SceneEntityTag>(entity) || name.View().empty())
                return;
            if (!Supported(entity))
            {
                skipped = true;
                // Keep non-spatial engine records local. Silently omitting a named
                // gameplay object would make it disappear in the destination.
                if (m_World.HasComponent<Components::Transform>(entity) ||
                    (requested && requested->contains(Key(name.View()))))
                    valid = Reject(error, "A runtime name belongs to an incompatible object.");
                return;
            }
            if (!names.emplace(name.View(), entity).second)
                valid = Reject(error, "Two runtime objects have the same name.");
            else
                valid = Record(index, recipes, entity, name.View(), error);
        });
        if (valid && skipped && !names.empty())
        {
            // A skipped object can have appeared before the one being transferred.
            named.Each([&](Entity entity, const Components::Name& name)
            {
                const auto it = names.find(name.View());
                if (it != names.end() && it->second != entity && !m_World.HasComponent<Components::SceneEntityTag>(entity))
                    valid = Reject(error, "A runtime name is ambiguous.");
            });
        }
        return valid;
    }

    static bool FindParent(const Scene& index, ECS::World& world, Entity child, Entity parent, std::string& id)
    {
        if (world.HasComponent<Components::SceneEntityTag>(child))
            return false;
        const auto* name = world.GetComponent<Components::Name>(parent);
        if (!name)
            return false;
        id = Key(name->View());
        const auto it = index.find(id);
        return it != index.end() && it->second == parent;
    }

    // Follow each chain once. A child may sort before its parent in the packet.
    static bool ParentOrder(const Json& recipes, const Json& rows, std::vector<std::string>& order)
    {
        FlatSet<std::string> visited;
        FlatSet<std::string> complete;
        for (const auto& [id, _] : recipes.items())
        {
            const size_t start = order.size();
            auto next = id;
            while (recipes.contains(next) && !complete.Contains(next))
            {
                if (!visited.Insert(next) || !rows.contains(next))
                    return false;
                order.push_back(next);
                next = rows.at(next).at("parent").get<std::string>();
            }
            std::reverse(order.begin() + start, order.end());
            for (size_t k = start; k < order.size(); ++k)
                complete.Insert(order[k]);
        }
        return true;
    }

    bool Prepare(Scene& index, const Json& rows, const Json& requested, bool capsules, std::string& error)
    {
        if (!requested.is_object() || requested.size() > kLimit)
            return false;
        Json existing;
        if (!Discover(index, existing, error, &requested))
            return false;
        for (const auto& [id, recipe] : existing.items())
            if (!requested.contains(id) || requested.at(id) != recipe)
                return false;
        std::vector<std::string> order;
        if (!ParentOrder(requested, rows, order))
            return Reject(error, "A runtime parent chain is cyclic or incomplete.");
        for (const auto& id : order)
        {
            const auto& recipe = requested.at(id);
            if (!rows.contains(id) || !recipe.is_object() || !recipe.at("name").is_string() ||
                !recipe.at("tags").is_boolean() ||
                recipe.size() != 2 + size_t(recipe.contains("rigid")) + size_t(recipe.contains("primitive")))
                return false;
            const auto& name = recipe.at("name").get_ref<const std::string&>();
            if (!ValidName(name) || id != Key(name))
                return false;
            if (!capsules && recipe.contains("rigid") && recipe.at("rigid").contains("capsuleY"))
                return false;
            if (existing.contains(id))
                continue; // Start recreated it. Keep the receiver's handles and script references.
            const auto& parent = rows.at(id).at("parent").get_ref<const std::string&>();
            if (index.contains(id) || (!parent.empty() && !index.contains(parent)))
                return false;
            const auto entity = m_World.CreateEntity();
            if (!entity)
                return false;
            m_Created.Insert(entity);
            index.emplace(id, entity);
            m_World.AddComponentImmediate(entity, Components::MakeName(name));
            m_World.AddComponentImmediate(entity, Components::Transform{});
            if (!parent.empty())
                m_World.AddComponentImmediate(entity, Components::Parent{index.at(parent)});
            if (recipe.at("tags").get<bool>())
                m_World.AddComponentImmediate(entity, Components::GameplayTags{});
            if (recipe.contains("primitive"))
            {
                Components::MeshRenderer mesh{};
                Components::LocalBounds bounds{};
                if (!Primitive::Resolve(EngineCore::GetInstance().GetRenderServices(), recipe.at("primitive"),
                                        mesh, bounds))
                    return false;
                m_World.AddComponentImmediate(entity, mesh);
                m_World.AddComponentImmediate(entity, bounds);
            }
            if (recipe.contains("rigid") && (!parent.empty() || !ReadBody(entity, recipe.at("rigid"))))
                return false;
        }
        return true;
    }

    bool BuildBody(Entity entity, const Components::Transform& local, const Physics::Transform& pose)
    {
        if (m_World.HasComponent<Components::SceneEntityTag>(entity) || !m_World.HasComponent<Body>(entity))
            return true;
        const auto scale = local.GetScale();
        if (!Size(scale.x) || !Size(scale.y) || !Size(scale.z))
            return false;
        if (!m_Created.Contains(entity))
            return MatchesCollider(entity, *m_World.GetComponent<Body>(entity), local);
        const auto* collider = m_World.GetComponent<Collider>(entity);
        auto* body = m_World.GetComponentForWrite<Body>(entity);
        if (!body || !collider)
            return false;
        if (const auto* sphere = m_World.GetComponent<Sphere>(entity))
            body->shape = m_Physics->CreateShape(Physics::SphereShapeDef{sphere->radius}, scale);
        else if (const auto* box = m_World.GetComponent<Box>(entity))
            body->shape = m_Physics->CreateShape(Physics::BoxShapeDef{
                {box->halfExtentsX, box->halfExtentsY, box->halfExtentsZ}}, scale);
        else if (const auto* capsule = m_World.GetComponent<Capsule>(entity))
            body->shape = m_Physics->CreateShape(Physics::CapsuleShapeDef{capsule->radius, capsule->halfHeight}, scale);
        if (!body->shape.IsValid())
            return false;
        Physics::BodySettings settings{};
        settings.shape = body->shape;
        settings.position = pose.position;
        settings.rotation = pose.rotation;
        settings.userData = entity.Bits(); // Always the receiving entity.
        settings.mass = body->mass;
        settings.linearDamping = body->linearDamping;
        settings.angularDamping = body->angularDamping;
        settings.gravityScale = body->gravityScale;
        settings.friction = body->material.friction;
        settings.restitution = body->material.restitution;
        settings.allowSleep = body->allowSleep;
        settings.startAwake = body->startAwake;
        settings.continuousCollision = body->continuousCollision;
        settings.layer = collider->layer;
        settings.isSensor = collider->isTrigger;
        body->body = m_Physics->CreateBody(settings);
        body->initialized = body->body.IsValid();
        return body->initialized;
    }

private:
    static std::string Key(std::string_view name) { return std::string(kPrefix).append(name); }

    static bool Reject(std::string& error, const char* message)
    {
        error = message;
        return false;
    }

    bool Record(Scene& index, Json& recipes, Entity entity, std::string_view name, std::string& error) const
    {
        if (recipes.size() >= kLimit)
            return Reject(error, "More than 512 named runtime objects are active.");
        const auto id = Key(name);
        if (!ValidName(name) || !index.emplace(id, entity).second)
            return Reject(error, "Invalid runtime name or conflicting scene ID.");
        auto& recipe = recipes[id];
        recipe = {{"name", name}, {"tags", m_World.HasComponent<Components::GameplayTags>(entity)}};
        if (const auto* mesh = m_World.GetComponent<Components::MeshRenderer>(entity))
        {
            if (!Primitive::Save(EngineCore::GetInstance().GetRenderServices(), *mesh,
                                 m_World.GetComponent<Components::LocalBounds>(entity), recipe["primitive"]))
                return Reject(error, "A runtime mesh is not a registered primitive with its default material.");
        }
        if (const auto* body = m_World.GetComponent<Body>(entity))
        {
            if (!body->initialized || !m_Physics || !m_Physics->IsBodyValid(body->body) ||
                !SaveBody(entity, *body, recipe["rigid"]))
                return Reject(error, "A runtime body needs a live dynamic box, sphere or vertical capsule without a parent.");
            if (!MatchesCollider(entity, *body, *m_World.GetComponent<Components::Transform>(entity)))
                return Reject(error, "A runtime collider does not match the object's shape and scale.");
        }
        return true;
    }

    static bool Size(float value) { return value >= .001f && value <= 1000.f; }

    // PhysicsInit keeps valid shapes. Inspect the baked geometry, since either
    // world's transform may have been resized after the collider was created.
    bool MatchesCollider(Entity entity, const Body& body, const Components::Transform& local) const
    {
        const auto scale = local.GetScale();
        const auto* history = m_Physics->GetContactHistory();
        Physics::ContactShape shape;
        if (!Size(scale.x) || !Size(scale.y) || !Size(scale.z) || !history || !history->Describe(body.body, shape))
            return false;
        // Rotation can introduce small rounding differences in basis lengths.
        const auto matches = [](float actual, float expected)
        {
            return std::isfinite(expected) && std::abs(actual - expected) <= 1.e-5f * expected;
        };
        if (const auto* sphere = m_World.GetComponent<Sphere>(entity))
            return shape.Type == Physics::ContactShape::Kind::Sphere &&
                   matches(shape.Radius, sphere->radius * std::max({scale.x, scale.y, scale.z}));
        if (const auto* capsule = m_World.GetComponent<Capsule>(entity))
        {
            const auto scaled = Physics::CapsuleShapeDef{capsule->radius, capsule->halfHeight}.Scaled(scale);
            return shape.Type == Physics::ContactShape::Kind::Capsule &&
                   matches(shape.Radius, scaled.radius) && matches(shape.Extent, scaled.halfHeight);
        }
        const auto* box = m_World.GetComponent<Box>(entity);
        return box && shape.Type == Physics::ContactShape::Kind::Box &&
               matches(shape.Dimensions.x, box->halfExtentsX * scale.x) &&
               matches(shape.Dimensions.y, box->halfExtentsY * scale.y) &&
               matches(shape.Dimensions.z, box->halfExtentsZ * scale.z);
    }

    static bool ValidName(std::string_view name)
    {
        return !name.empty() && name.size() < sizeof(Components::Name::value) &&
               name.find('\0') == name.npos && IsValidUtf8(name);
    }

    bool Supported(Entity entity) const
    {
        if (!m_World.HasComponent<Components::Transform>(entity))
            return false;
        const auto& signature = m_World.GetEntityArchetype(entity)->GetSignature();
        for (auto type : signature.GetComponents())
            if (type != ECS::GetComponentTypeId<Components::Transform>() &&
                type != ECS::GetComponentTypeId<Components::WorldTransform>() &&
                type != ECS::GetComponentTypeId<Components::Name>() &&
                type != ECS::GetComponentTypeId<Components::Parent>() &&
                type != ECS::GetComponentTypeId<Components::GameplayTags>() &&
                type != ECS::GetComponentTypeId<Components::MeshRenderer>() &&
                type != ECS::GetComponentTypeId<Components::MeshGPUData>() &&
                type != ECS::GetComponentTypeId<Components::LocalBounds>() &&
                type != ECS::GetComponentTypeId<Body>() && type != ECS::GetComponentTypeId<Collider>() &&
                type != ECS::GetComponentTypeId<Box>() && type != ECS::GetComponentTypeId<Sphere>() &&
                type != ECS::GetComponentTypeId<Capsule>() &&
                type != ECS::GetComponentTypeId<ECS::Disabled>() &&
                type != ECS::GetComponentTypeId<ECS::DisabledInHierarchy>() &&
                !ECS::ComponentRegistry::IsEnableStateTag(type))
                return false;
        if (!m_World.HasComponent<Components::MeshRenderer>(entity) &&
            (m_World.HasComponent<Components::LocalBounds>(entity) ||
             m_World.HasComponent<Components::MeshGPUData>(entity)))
            return false;
        return m_World.HasComponent<Body>(entity) ||
               (!m_World.HasComponent<Collider>(entity) && !m_World.HasComponent<Box>(entity) &&
                !m_World.HasComponent<Sphere>(entity) && !m_World.HasComponent<Capsule>(entity));
    }

    bool SaveBody(Entity entity, const Body& body, Json& result) const
    {
        const auto* c = m_World.GetComponent<Collider>(entity);
        const auto* sphere = m_World.GetComponent<Sphere>(entity);
        const auto* box = m_World.GetComponent<Box>(entity);
        const auto* capsule = m_World.GetComponent<Capsule>(entity);
        // Jolt currently falls back to Y for other capsule axes. Never silently rotate a spawn.
        if (!c || (int(sphere != nullptr) + int(box != nullptr) + int(capsule != nullptr)) != 1 ||
            (capsule && (capsule->axis != static_cast<uint8>(Physics::CapsuleAxis::Y) ||
                         !Size(capsule->radius) || !Size(capsule->halfHeight))) ||
            body.motionType != Physics::MotionType::Dynamic ||
            m_World.HasComponent<Components::Parent>(entity) || body.childShapeCount ||
            c->overrideMaterial || !c->materialAsset.IsNull() || c->collisionGroup.groupId ||
            c->collisionGroup.subGroupId || c->belongsToMask != ~0u || c->collidesWithMask != ~0u ||
            body.centerOfMassOffsetX || body.centerOfMassOffsetY || body.centerOfMassOffsetZ ||
            body.material.frictionCombine != Physics::MaterialCombine::Average ||
            body.material.restitutionCombine != Physics::MaterialCombine::Average)
            return false;
        result = {{"mass", body.mass}, {"linearDamping", body.linearDamping}, {"angularDamping", body.angularDamping},
                  {"gravity", body.gravityScale}, {"friction", body.material.friction},
                  {"restitution", body.material.restitution}, {"allowSleep", body.allowSleep},
                  {"startAwake", body.startAwake}, {"continuous", body.continuousCollision},
                  {"layer", c->layer}, {"trigger", c->isTrigger},
                  {"launch", {body.linearVelocityX, body.linearVelocityY, body.linearVelocityZ}},
                  {"spin", {body.angularVelocityX, body.angularVelocityY, body.angularVelocityZ}}};
        if (sphere)
            result["sphere"] = sphere->radius;
        else if (capsule)
            result["capsuleY"] = {capsule->radius, capsule->halfHeight};
        else
            result["box"] = {box->halfExtentsX, box->halfExtentsY, box->halfExtentsZ};
        return true;
    }

    bool ReadBody(Entity entity, const Json& data)
    {
        Body body{};
        Collider c{};
        if (!m_Physics || !data.is_object() || data.size() != 14 ||
            !data.at("layer").is_number_unsigned() || data.at("layer") >= Physics::kMaxCollisionLayers ||
            !Scalar(data.at("mass"), body.mass) || body.mass < .001f || body.mass > 1000000.f ||
            !Scalar(data.at("gravity"), body.gravityScale) || std::abs(body.gravityScale) > 100 ||
            !Scalar(data.at("friction"), body.material.friction) || body.material.friction < 0 ||
            body.material.friction > 100 || !Scalar(data.at("restitution"), body.material.restitution) ||
            body.material.restitution < 0 || body.material.restitution > 1 ||
            !Scalar(data.at("linearDamping"), body.linearDamping) || body.linearDamping < 0 || body.linearDamping > 1 ||
            !Scalar(data.at("angularDamping"), body.angularDamping) || body.angularDamping < 0 || body.angularDamping > 1 ||
            !Triple(data.at("launch"), body.linearVelocityX, body.linearVelocityY, body.linearVelocityZ) ||
            !Triple(data.at("spin"), body.angularVelocityX, body.angularVelocityY, body.angularVelocityZ))
            return false;
        body.allowSleep = data.at("allowSleep").get<bool>();
        body.startAwake = data.at("startAwake").get<bool>();
        body.continuousCollision = data.at("continuous").get<bool>();
        c.layer = data.at("layer").get<Physics::CollisionLayer>();
        c.isTrigger = data.at("trigger").get<bool>();
        m_World.AddComponentImmediate(entity, body);
        m_World.AddComponentImmediate(entity, c);
        if (data.contains("sphere"))
        {
            Sphere sphere{};
            if (!Scalar(data.at("sphere"), sphere.radius) || !Size(sphere.radius))
                return false;
            m_World.AddComponentImmediate(entity, sphere);
        }
        else if (data.contains("capsuleY"))
        {
            const auto& dimensions = data.at("capsuleY");
            Capsule capsule{};
            if (!dimensions.is_array() || dimensions.size() != 2 ||
                !Scalar(dimensions[0], capsule.radius) || !Size(capsule.radius) ||
                !Scalar(dimensions[1], capsule.halfHeight) || !Size(capsule.halfHeight))
                return false;
            m_World.AddComponentImmediate(entity, capsule);
        }
        else
        {
            Box box{};
            if (!Triple(data.at("box"), box.halfExtentsX, box.halfExtentsY, box.halfExtentsZ) ||
                !Size(box.halfExtentsX) || !Size(box.halfExtentsY) || !Size(box.halfExtentsZ))
                return false;
            m_World.AddComponentImmediate(entity, box);
        }
        return true;
    }

    static bool Triple(const Json& numbers, float& x, float& y, float& z)
    {
        return numbers.is_array() && numbers.size() == 3 && Scalar(numbers[0], x) &&
               Scalar(numbers[1], y) && Scalar(numbers[2], z);
    }

    ECS::World& m_World;
    Physics::PhysicsWorld* m_Physics;
    FlatSet<Entity> m_Created;
};
} // namespace GameEngine::Editor::Preview
