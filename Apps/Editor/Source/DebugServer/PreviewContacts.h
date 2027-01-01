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
// Match the complete ordered compound and the specific child at each end.
// Never use a sender's backend keys as receiver-side subshape IDs.
class Contacts
{
    using Scene = std::map<std::string, ECS::EntityHandle>;
    using Json = nlohmann::json;
    using Body = Components::PhysicsBody;
    static constexpr size_t kLimit = 8192;

    using Pair = Physics::ContactSnapshot;
    using Shape = Physics::ContactShape;

    static Json Triple(const Vector3& v) { return {v.x, v.y, v.z}; }

    static Json Describe(const Shape& shape, uint32 key)
    {
        const auto& d = shape.Dimensions;
        const float parameter = shape.Type == Shape::Kind::Plane ? shape.PlaneOffset : shape.Radius;
        Json geometry = {static_cast<int>(shape.Type), {d.x, d.y, d.z, parameter, shape.Extent}, shape.Layer, shape.Sensor};
        if (shape.Children.empty())
            return key == shape.Key ? geometry : Json(nullptr);
        auto children = Json::array();
        size_t selected = shape.Children.size();
        for (const auto& child : shape.Children)
        {
            if (child.Key == key)
                selected = children.size();
            children.push_back({Describe(child, child.Key), Triple(child.Offset), Triple(child.Rotation), child.RotationW});
        }
        if (selected == shape.Children.size())
            return nullptr;
        geometry.push_back(selected);
        geometry.push_back(std::move(children));
        return geometry;
    }

    static bool Resolve(Physics::ContactHistory& history, Physics::BodyHandle body, const Json& data,
                        bool extended, uint32& key)
    {
        Shape shape;
        if (!history.Describe(body, shape) || !data.is_array())
            return false;
        if (!shape.Children.empty())
        {
            if (!extended || data.size() != 6 || !data[4].is_number_unsigned() ||
                data[4].get<uint64>() >= shape.Children.size())
                return false;
            key = shape.Children[data[4].get<size_t>()].Key;
        }
        return data == Describe(shape, key);
    }

    static bool ReadTriple(const Json& data, Vector3& out)
    {
        return data.is_array() && data.size() == 3 && Scalar(data[0], out.x) && Scalar(data[1], out.y)
            && Scalar(data[2], out.z) && std::max({std::abs(out.x), std::abs(out.y), std::abs(out.z)}) <= 1.e12f;
    }

    static bool ReadSolver(const Json& data, Pair& pair)
    {
        const auto& points = data.at("points");
        if (data.size() != 3 || !Scalar(data.at("step"), pair.Step) || pair.Step <= 0 || pair.Step > 1
            || !ReadTriple(data.at("friction"), pair.Friction) || !points.is_array()
            || points.empty() || points.size() > 4)
            return false;
        for (const auto& point : points)
        {
            auto& out = pair.Points.emplace_back();
            if (!point.is_array() || point.size() != 3 || !ReadTriple(point[0], out.LocalA)
                || !ReadTriple(point[1], out.LocalB) || !Scalar(point[2], out.Impulse)
                || out.Impulse < 0 || out.Impulse > 1.e12f)
                return false;
        }
        return true;
    }

public:
    static bool Capture(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene,
                        Json& state, std::string& error)
    {
        auto& contacts = state["contacts"] = Json::array();
        auto* history = physics ? physics->GetContactHistory() : nullptr;
        if (!history)
            return true;
        std::vector<Pair> pairs;
        if (!history->ReadPairs(pairs, kLimit))
        {
            error = "Active physics contacts exceed the limit or lack portable solver data.";
            return false;
        }
        if (pairs.empty())
            return true;
        // Preserve the last event-only wire format on an immediate re-capture.
        // Never downgrade a mixture of solver and legacy contacts.
        const bool legacy = pairs.front().Points.empty();
        if (legacy)
        {
            auto& extensions = state.at("extensions");
            extensions.erase(extensions.begin() + static_cast<size_t>(GameplayFormat::CameraLayers), extensions.end());
        }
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
            Shape left, right;
            const auto first = history->Describe(pair.bodyA, left) ? Describe(left, pair.KeyA) : Json(nullptr);
            const auto second = history->Describe(pair.bodyB, right) ? Describe(right, pair.KeyB) : Json(nullptr);
            if (first.is_null() || second.is_null() || pair.Points.empty() != legacy ||
                (legacy && (!left.Children.empty() || !right.Children.empty())))
            {
                error = "An active contact uses an unsupported collider.";
                return false;
            }
            auto& row = contacts.emplace_back(Json{{"a", a->second}, {"b", b->second},
                {"first", first}, {"second", second}, {"point", {pair.point.X, pair.point.Y, pair.point.Z}},
                {"normal", {pair.normal.x, pair.normal.y, pair.normal.z}}});
            if (legacy)
                continue;
            Json points = Json::array();
            for (const auto& point : pair.Points)
                points.push_back({Triple(point.LocalA), Triple(point.LocalB), point.Impulse});
            row["solver"] = {{"step", pair.Step}, {"friction", Triple(pair.Friction)}, {"points", std::move(points)}};
        }
        return true;
    }

    bool Read(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene,
              const Json& state, bool extended, std::string& error)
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
        using End = std::pair<uint64, uint32>;
        std::set<std::pair<End, End>> seen;
        for (const auto& row : contacts)
        {
            const auto a = bodies.Find(row.at("a").get_ref<const std::string&>());
            const auto b = bodies.Find(row.at("b").get_ref<const std::string&>());
            auto& pair = m_Pairs.emplace_back();
            if (!a || !b || *a == *b || row.size() != (extended ? 7u : 6u)
                || !Resolve(*history, *a, row.at("first"), extended, pair.KeyA)
                || !Resolve(*history, *b, row.at("second"), extended, pair.KeyB)
                || !seen.insert(std::minmax(End{a->Value(), pair.KeyA}, End{b->Value(), pair.KeyB})).second)
            {
                error = "Contact identities, collider geometry or sensor roles differ.";
                return false;
            }
            if (extended && (!ReadSolver(row.at("solver"), pair) || pair.Step != m_Pairs.front().Step))
            {
                error = "Incompatible contact impulses or solver step.";
                return false;
            }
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

    bool Apply(Physics::PhysicsWorld* physics) const
    {
        return m_Scope.empty() || physics->GetContactHistory()->Replace(m_Scope, m_Pairs);
    }

private:
    std::vector<Physics::BodyHandle> m_Scope;
    std::vector<Pair> m_Pairs;
};
} // namespace GameEngine::Editor::Preview
