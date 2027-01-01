#include "Island.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <vector>

#include <nlohmann/json.hpp>

namespace GameEngine::Shadeland
{
namespace
{
using Island = Components::ShadelandIsland;
using Json = nlohmann::json;

// Immutable revisions let the ECS and undo service copy just a handle.
// Branches share their entire stroke prefix, including after a duplicate.
struct Stroke
{
    uint64_t Parent;
    std::string Data;
};
std::mutex g_Mutex;
std::vector<Stroke> g_Strokes;

bool Number(const Json& item, const char* key, double low, double high)
{
    const auto it = item.find(key);
    return it != item.end() && it->is_number() && *it >= low && *it <= high;
}

bool ValidOperation(const Json& op)
{
    if (!Number(op, "x", -160, 160) || !Number(op, "z", -160, 160) ||
        !op.contains("tool") || !op["tool"].is_string())
        return false;
    const auto tool = op["tool"].get<std::string>();
    constexpr std::string_view place[] = {"rock", "stack", "palm", "tree", "bush", "plant", "shell"};
    if (std::ranges::find(place, tool) != std::end(place))
        return Number(op, "scale", 0.01, 20) && Number(op, "yaw", 0, 7);
    if (tool == "erode")
        return true;
    if (tool == "waterfall")
        return Number(op, "radius", .39, 6.01) && op.contains("start") && op.at("start").is_boolean() &&
               op.contains("remove") && op.at("remove").is_boolean() &&
               (!op.contains("downhill") || op.at("downhill").is_boolean()) &&
               (!op.contains("channel") || (op.at("channel").is_boolean() && !op.value("start", false) && !op.value("remove", false)));
    if (!Number(op, "radius", 0.0001, 42))
        return false;
    if (tool == "erase")
        return !op.contains("type") || (op["type"].is_string() && std::ranges::find(place, op["type"].get<std::string>()) != std::end(place));
    constexpr std::string_view sculpt[] = {"raise", "lower", "push", "smooth", "flatten", "cliff", "noise",
                                           "paint-sand", "paint-rock", "paint-grass", "paint-auto", "clear"};
    return std::ranges::find(sculpt, tool) != std::end(sculpt) && Number(op, "strength", 0, 12) &&
           Number(op, "dt", 0, 0.11) && (tool == "clear" ||
           (Number(op, "level", -100, 100) && Number(op, "dx", -250, 250) && Number(op, "dz", -250, 250)));
}

template <class T>
class EnvironmentSchema final : public Scene::ISceneComponentSchema
{
public:
    explicit EnvironmentSchema(std::string_view name) : m_Name(name) {}
    std::string_view GetComponentName() const override { return m_Name; }
    ECS::ComponentTypeId GetOwnedComponentType() const override { return ECS::GetComponentTypeId<T>(); }
    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<T>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity, const Scene::SceneWriteContext&,
                   std::vector<std::string>& lines) const override
    {
        if (const auto* component = world.GetComponent<T>(entity))
            for (size_t i = 0; i < component->Values.size(); ++i)
                lines.push_back(std::string(m_Name) + "." + kParameters[T::First + i].Key + " = " +
                                Scene::FormatFloat(component->Values[i]));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity, const Scene::SceneReadContext& context,
                       std::string_view property, std::string_view value, std::string* error) const override
    {
        T settings{};
        if (const auto* existing = world.GetComponent<T>(entity))
            settings = *existing;
        for (size_t i = 0; i < settings.Values.size(); ++i)
        {
            const auto& field = kParameters[T::First + i];
            if (!EqualsIgnoreCase(field.Key, property))
                continue;
            if (!Scene::ParseClampedFloat(value, settings.Values[i], field.Minimum, field.Maximum, error))
                return false;
            world.AddComponentImmediate(entity, settings);
            return true;
        }
        return Scene::ReportUnknownField(context, GetComponentName(), property, error);
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string*) const override
    {
        world.AddComponentImmediate(entity, T{});
        return true;
    }
    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<T>(entity);
        return true;
    }

private:
    std::string_view m_Name;
};

class IslandSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ShadelandIsland"; }
    ECS::ComponentTypeId GetOwnedComponentType() const override { return ECS::GetComponentTypeId<Island>(); }
    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Island>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity, const Scene::SceneWriteContext&,
                   std::vector<std::string>& lines) const override
    {
        const auto* island = world.GetComponent<Island>(entity);
        if (!island)
            return;
        lines.push_back("ShadelandIsland.seed = " + std::to_string(island->Seed));
        if (island->Layout)
            lines.push_back("ShadelandIsland.layout = 1");
        for (size_t i = 0; i < island->Values.size(); ++i)
        {
            if (island->Layout && i < 14)
                continue;
            lines.push_back(std::string("ShadelandIsland.") + kParameters[i].Key + " = " +
                            Scene::FormatFloat(island->Values[i]));
        }
        if (island->Revision)
            lines.push_back("ShadelandIsland.strokes = " + Scene::FormatQuoted(SerializeStrokes(island->Revision)));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity, const Scene::SceneReadContext& context,
                       std::string_view property, std::string_view value, std::string* error) const override
    {
        Island island;
        if (auto* current = world.GetComponent<Island>(entity))
            island = *current;
        if (property == "seed")
        {
            if (!Scene::ParseInteger(value, island.Seed, error) || !island.Seed || island.Seed > 1000000000)
            {
                if (error) *error = "Use an island seed between 1 and 1000000000.";
                return false;
            }
        }
        else if (property == "layout")
        {
            if (!Scene::ParseInteger(value, island.Layout, error) || island.Layout > 1)
            {
                if (error) *error = "Unsupported procedural island layout.";
                return false;
            }
        }
        else if (property == "strokes")
        {
            std::string text;
            if (!Scene::ParseQuotedString(value, text) || !ParseStrokes(text, island.Revision))
            {
                if (error) *error = "Invalid Shadeland stroke data.";
                return false;
            }
        }
        else
        {
            const auto* parameter = std::ranges::find_if(kParameters, [property](const auto& field) {
                return EqualsIgnoreCase(field.Key, property);
            });
            if (parameter == std::end(kParameters))
                return Scene::ReportUnknownField(context, GetComponentName(), property, error);
            if (!Scene::ParseClampedFloat(value, island.Values[parameter - kParameters],
                                          parameter->Minimum, parameter->Maximum, error))
                return false;
        }
        world.AddComponentImmediate(entity, island);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string*) const override
    {
        world.AddComponentImmediate(entity, Island{});
        return true;
    }
    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Island>(entity);
        return true;
    }
};
}

void RegisterScene()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ShadelandOcean>("ShadelandOcean");
    ECS::ComponentRegistry::RegisterComponent<Components::ShadelandSky>("ShadelandSky");
    if (!Scene::SceneSchemaRegistry::HasRegistered("ShadelandOcean"))
        Scene::SceneSchemaRegistry::Register(std::make_unique<EnvironmentSchema<Components::ShadelandOcean>>("ShadelandOcean"));
    if (!Scene::SceneSchemaRegistry::HasRegistered("ShadelandSky"))
        Scene::SceneSchemaRegistry::Register(std::make_unique<EnvironmentSchema<Components::ShadelandSky>>("ShadelandSky"));
    ECS::ComponentRegistry::RegisterComponent<Island>("ShadelandIsland");
    if (!Scene::SceneSchemaRegistry::HasRegistered("ShadelandIsland"))
        Scene::SceneSchemaRegistry::Register(std::make_unique<IslandSchema>());
}

uint64_t AppendStroke(uint64_t parent, std::string stroke)
{
    std::lock_guard lock(g_Mutex);
    g_Strokes.push_back({parent, std::move(stroke)});
    return g_Strokes.size();
}

std::string SerializeStrokes(uint64_t revision)
{
    std::lock_guard lock(g_Mutex);
    std::vector<std::string_view> parts;
    while (revision && revision <= g_Strokes.size())
    {
        const auto& stroke = g_Strokes[revision - 1];
        parts.push_back(stroke.Data);
        revision = stroke.Parent;
    }
    std::string result = "[";
    for (auto it = parts.rbegin(); it != parts.rend(); ++it)
    {
        if (result.size() > 1)
            result += ',';
        result += *it;
    }
    return result + "]";
}

bool ParseStrokes(std::string_view text, uint64_t& revision)
{
    const auto data = Json::parse(text, nullptr, false);
    if (!data.is_array())
        return false;
    for (const auto& stroke : data)
    {
        if (!Number(stroke, "tide", -1.21, 2) || !Number(stroke, "wild", 0, 1) ||
            (stroke.contains("bearing") && !Number(stroke, "bearing", -3.142, 3.142)) ||
            !stroke.contains("operations") || !stroke["operations"].is_array() ||
            !std::ranges::all_of(stroke["operations"], ValidOperation))
            return false;
        const auto& operations = stroke["operations"];
        size_t points = 0, streams = 0;
        for (size_t i = 0; i < operations.size(); ++i)
        {
            const auto& op = operations[i];
            if (op["tool"] == "erode" && operations.size() != 1)
                return false;
            if (op["tool"] == "waterfall")
            {
                if (operations[0]["tool"] != "waterfall" || op["remove"] != operations[0]["remove"] ||
                    op["radius"] != operations[0]["radius"] || (i == 0 && !op["start"].get<bool>()))
                    return false;
                if (op.value("channel", false) && (i + 1 < operations.size() && !operations[i + 1].value("start", false)))
                    return false;
                if (op["start"].get<bool>())
                {
                    if (i && (op["remove"].get<bool>() || points < 2 || !op.value("downhill", false)))
                        return false;
                    if (++streams > 24)
                        return false;
                    points = 0;
                }
                if (!op["remove"].get<bool>() && (++points > 256 || (i + 1 == operations.size() && points < 2)))
                    return false;
            }
            else if (operations[0]["tool"] == "waterfall")
                return false;
        }
    }
    revision = 0;
    for (const auto& stroke : data)
        revision = AppendStroke(revision, stroke.dump());
    return true;
}
}
