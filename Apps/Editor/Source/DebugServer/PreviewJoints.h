#pragma once

#include "DebugServer/PreviewComponentState.h"
#include "Physics/ContactHistory.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"

#include <map>
#include <string>

namespace GameEngine::Editor::Preview
{
class Joints
{
    using Scene = std::map<std::string, ECS::EntityHandle>;
    using Json = nlohmann::json;

    bool Collect(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene)
    {
        auto* history = physics ? physics->GetContactHistory() : nullptr;
        if (!history)
            return true;
        if (!history->ReadJoints(m_Joints, m_Step))
            return false;
        if (m_Joints.empty())
            return true;
        std::map<uint64, std::string> ids;
        for (const auto& [id, entity] : scene)
            if (const auto* body = world.GetComponent<Components::PhysicsBody>(entity))
                ids.emplace(body->body.Value(), id);

        for (size_t i = 0; i < m_Joints.size(); ++i)
        {
            const auto& joint = m_Joints[i];
            const auto a = ids.find(joint.A.Value());
            const auto b = ids.find(joint.B.Value());
            if (a == ids.end() || (joint.B.IsValid() && b == ids.end()))
                return false;
            Json key = {{"a", a->second}, {"b", joint.B.IsValid() ? Json(b->second) : Json(nullptr)},
                        {"kind", joint.Kind}, {"settings", std::to_string(joint.Settings)}};
            if (!m_Index.emplace(std::move(key), i).second)
                return false;
        }
        return true;
    }

public:
    bool Capture(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene, Json& state)
    {
        if (!Collect(world, physics, scene))
            return false;
        if (m_Joints.empty())
            return true;
        if (state["extensions"].size() != static_cast<size_t>(GameplayFormat::ContactImpulses))
            return false;
        state["extensions"].push_back("jointImpulses");
        state["jointStep"] = m_Step;
        auto& rows = state["joints"] = Json::array();
        for (const auto& [key, index] : m_Index)
        {
            auto& row = rows.emplace_back(key);
            row["values"] = m_Joints[index].Values;
        }
        return true;
    }

    bool Read(ECS::World& world, Physics::PhysicsWorld* physics, const Scene& scene, const Json& state,
              GameplayFormat format)
    {
        if (format < GameplayFormat::Joints)
            return !state.contains("jointStep") && !state.contains("joints");
        const auto& rows = state.at("joints");
        if (!rows.is_array() || rows.empty() || !Collect(world, physics, scene) || rows.size() != m_Joints.size() ||
            !Scalar(state.at("jointStep"), m_Step) || m_Step < 0 || m_Step > 1)
            return false;
        const auto& contacts = state.at("contacts");
        if (!contacts.empty() && contacts.at(0).at("solver").at("step").get<float>() != m_Step)
            return false;
        for (const auto& row : rows)
        {
            if (!row.is_object() || row.size() != 5 || !row.at("kind").is_number_unsigned() ||
                row.at("kind").get<uint64>() > 255 || !row.at("settings").is_string() ||
                !row.at("a").is_string() || !(row.at("b").is_null() || row.at("b").is_string()))
                return false;
            const auto& data = row.at("values");
            const auto it = m_Index.find(Json{{"a", row.at("a")}, {"b", row.at("b")}, {"kind", row.at("kind")},
                                              {"settings", row.at("settings")}});
            if (it == m_Index.end())
                return false;
            auto& joint = m_Joints[it->second];
            auto& values = joint.Values;
            m_Index.erase(it);
            if (!data.is_array() || data.size() != values.size())
                return false;
            for (size_t i = 0; i < values.size(); ++i)
                if (!Scalar(data[i], values[i]) || std::abs(values[i]) > 1.e12f)
                    return false;
            if (joint.HasAxis)
            {
                const float* axis = values.data() + values.size() - 3;
                const float squared = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
                if (std::abs(squared - 1) > .001f)
                    return false;
            }
        }
        return m_Index.empty();
    }

    bool Apply(Physics::PhysicsWorld* physics) const
    {
        return m_Joints.empty() || physics->GetContactHistory()->RestoreJoints(m_Joints, m_Step);
    }

private:
    std::map<Json, size_t> m_Index;
    std::vector<Physics::JointSnapshot> m_Joints;
    float m_Step = 0;
};
} // namespace GameEngine::Editor::Preview
