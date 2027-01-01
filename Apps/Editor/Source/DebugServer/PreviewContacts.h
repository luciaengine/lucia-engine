#pragma once

#include "DebugServer/PreviewComponentState.h"
#include "Physics/ContactHistory.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>

namespace GameEngine::Editor::Preview
{
// Only transfer pairs whose endpoints have both a stable identity and a single
// compatible primitive. Jolt rebuilds its manifolds and impulses locally.
class Contacts
{
    using Scene = std::map<std::string, ECS::EntityHandle>;
    using Json = nlohmann::json;
    using Body = Components::PhysicsBody;
    static constexpr size_t kLimit = 8192;

    static Json Describe(Physics::ContactHistory& history, Physics::BodyHandle body)
    {
        Physics::ContactShape shape;
        if (!history.Describe(body, shape))
            return nullptr;
        const auto& d = shape.Dimensions;
        const float parameter = shape.Type == Physics::ContactShape::Kind::Plane ? shape.PlaneOffset : shape.Radius;
        return {static_cast<int>(shape.Type), {d.x, d.y, d.z, parameter, shape.Extent}, shape.Layer, shape.Sensor};
    }

public:
    static bool Capture(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene,
                        Json& state, std::string& error)
    {
        auto& contacts = state["contacts"] = Json::array();
        auto* history = physics ? physics->GetContactHistory() : nullptr;
        if (!history)
            return true;
        std::vector<Physics::ContactEvent> pairs;
        if (!history->ReadPairs(pairs, kLimit))
        {
            error = "Active physics contacts exceed the limit or involve nonportable subshapes.";
            return false;
        }
        if (pairs.empty())
            return true;
        std::map<uint64, std::string> ids;
        for (const auto& [id, entity] : scene)
            if (const auto* body = world.GetComponent<Body>(entity))
                ids.emplace(body->body.Value(), id);

        for (const auto& pair : pairs)
        {
            const auto a = ids.find(pair.bodyA.Value());
            const auto b = ids.find(pair.bodyB.Value());
            if (a == ids.end() || b == ids.end())
            {
                error = "An active contact has no transferable body identity.";
                return false;
            }
            const auto first = Describe(*history, pair.bodyA);
            const auto second = Describe(*history, pair.bodyB);
            if (first.is_null() || second.is_null())
            {
                error = "An active contact uses an unsupported collider.";
                return false;
            }
            contacts.push_back({{"a", a->second}, {"b", b->second}, {"first", first}, {"second", second},
                                {"point", {pair.point.X, pair.point.Y, pair.point.Z}},
                                {"normal", {pair.normal.x, pair.normal.y, pair.normal.z}}});
        }
        return true;
    }

    bool Read(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene,
              const Json& state, std::string& error)
    {
        if (!state.contains("contacts") && (!state.contains("extensions") ||
            std::find(state.at("extensions").begin(), state.at("extensions").end(), "contacts") ==
                state.at("extensions").end()))
            return true;
        const auto& contacts = state.at("contacts");
        auto* history = physics ? physics->GetContactHistory() : nullptr;
        if (!contacts.is_array() || contacts.size() > kLimit || (!history && !contacts.empty()))
        {
            error = "Incompatible physics contact history.";
            return false;
        }
        if (!history)
            return true;
        FlatMap<std::string, Physics::BodyHandle> bodies;
        bodies.Reserve(scene.size());
        for (const auto& [id, entity] : scene)
        {
            const auto* body = world.GetComponent<Body>(entity);
            Physics::ContactShape shape;
            if (body && history->Describe(body->body, shape))
            {
                bodies.InsertOrAssign(id, body->body);
                m_Scope.push_back(body->body);
            }
        }
        std::set<std::pair<uint64, uint64>> seen;
        for (const auto& row : contacts)
        {
            const auto a = bodies.Find(row.at("a").get_ref<const std::string&>());
            const auto b = bodies.Find(row.at("b").get_ref<const std::string&>());
            if (!a || !b || *a == *b
                || !seen.insert(std::minmax(a->Value(), b->Value())).second
                || row.at("first") != Describe(*history, *a)
                || row.at("second") != Describe(*history, *b))
            {
                error = "Contact identities, collider geometry or sensor roles differ.";
                return false;
            }
            auto& pair = m_Pairs.emplace_back();
            pair.bodyA = *a;
            pair.bodyB = *b;
            const auto& point = row.at("point");
            const auto& normal = row.at("normal");
            auto& n = pair.normal;
            if (!point.is_array() || point.size() != 3 || !Scalar(point[0], pair.point.X)
                || !Scalar(point[1], pair.point.Y) || !Scalar(point[2], pair.point.Z)
                || !normal.is_array() || normal.size() != 3 || !Scalar(normal[0], n.x)
                || !Scalar(normal[1], n.y) || !Scalar(normal[2], n.z)
                || std::abs(n.x * n.x + n.y * n.y + n.z * n.z - 1) > .001f)
            {
                error = "Invalid contact point or normal.";
                return false;
            }
        }
        return true;
    }

    void Apply(Physics::PhysicsWorld* physics) const
    {
        if (!m_Scope.empty())
            physics->GetContactHistory()->Replace(m_Scope, m_Pairs);
    }

private:
    std::vector<Physics::BodyHandle> m_Scope;
    std::vector<Physics::ContactEvent> m_Pairs;
};
} // namespace GameEngine::Editor::Preview
