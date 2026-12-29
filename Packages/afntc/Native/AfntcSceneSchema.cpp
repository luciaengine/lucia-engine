#include "AfntcSceneSchema.h"

#include "AfntcComponent.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::Afntc
{
namespace
{

bool ParseBool(std::string_view value, bool& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind != Scene::SceneValueKind::Bool)
    {
        if (outError) *outError = "Expected true or false";
        return false;
    }
    out = v.BoolValue;
    return true;
}

bool ParseInt(std::string_view value, int64_t& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = v.IntValue;
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<int64_t>(std::llround(v.FloatValue));
        return true;
    }
    if (outError) *outError = "Expected integer";
    return false;
}

bool ParseFloat(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<float>(v.FloatValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<float>(v.IntValue);
        return true;
    }
    if (outError) *outError = "Expected number";
    return false;
}

class AfntcSurfaceSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "AfntcSurface"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::AfntcSurface>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::AfntcSurface>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::AfntcSurface>(entity);
        if (!comp)
            return;

        const std::string path = AfntcPathStore::Get().Resolve(comp->AssetPathHash);
        outLines.push_back("AfntcSurface.assetPath = \"" + path + "\"");
        outLines.push_back("AfntcSurface.uvScaleX = " + Scene::FormatFloat(comp->UvScaleX));
        outLines.push_back("AfntcSurface.uvScaleY = " + Scene::FormatFloat(comp->UvScaleY));
        outLines.push_back("AfntcSurface.uvOffsetX = " + Scene::FormatFloat(comp->UvOffsetX));
        outLines.push_back("AfntcSurface.uvOffsetY = " + Scene::FormatFloat(comp->UvOffsetY));
        outLines.push_back("AfntcSurface.lodBiasShift = " + Scene::FormatFloat(comp->LodBiasShift));
        outLines.push_back(std::string("AfntcSurface.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back("AfntcSurface.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::AfntcSurface comp{};
        if (const auto* existing = world.GetComponent<Components::AfntcSurface>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        int64_t tmpInt = 0;
        if (key == "assetpath")
        {
            Scene::SceneValue v;
            ok = Scene::ParseValue(value, v, outError);
            if (ok)
            {
                if (v.Kind == Scene::SceneValueKind::String)
                    comp.AssetPathHash = AfntcPathStore::Get().Intern(v.StringValue);
                else
                {
                    if (outError) *outError = "Expected string path";
                    ok = false;
                }
            }
        }
        else if (key == "uvscalex")     ok = ParseFloat(value, comp.UvScaleX, outError);
        else if (key == "uvscaley")     ok = ParseFloat(value, comp.UvScaleY, outError);
        else if (key == "uvoffsetx")    ok = ParseFloat(value, comp.UvOffsetX, outError);
        else if (key == "uvoffsety")    ok = ParseFloat(value, comp.UvOffsetY, outError);
        else if (key == "lodbiasshift") ok = ParseFloat(value, comp.LodBiasShift, outError);
        else if (key == "enabled")      ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::AfntcSurface{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::AfntcSurface>(entity);
        return true;
    }
};

} // namespace

void RegisterAfntcSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::AfntcSurface>("AfntcSurface");
    if (Scene::SceneSchemaRegistry::HasRegistered("AfntcSurface"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<AfntcSurfaceSceneSchema>());
}

} // namespace GameEngine::Afntc
