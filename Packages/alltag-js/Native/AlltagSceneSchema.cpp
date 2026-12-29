#include "AlltagSceneSchema.h"

#include "AlltagCatalog.h"
#include "AlltagComponent.h"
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

namespace GameEngine::AlltagJs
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

bool ParseString(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String)
    {
        out = v.StringValue;
        return true;
    }
    out = std::string(value);
    return true;
}

class AlltagObjectSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "AlltagObject"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::AlltagObject>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::AlltagObject>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::AlltagObject>(entity);
        if (!comp)
            return;

        const AlltagCatalogEntry& entry = GetCatalogEntry(comp->KindIndex);
        outLines.push_back(std::string("AlltagObject.kind = \"") + entry.Kind + "\"");
        outLines.push_back("AlltagObject.seed = " + std::to_string(comp->Seed));
        outLines.push_back("AlltagObject.year = " + std::to_string(comp->Year));
        outLines.push_back("AlltagObject.finish = " + std::to_string(static_cast<int>(comp->Finish)));
        outLines.push_back("AlltagObject.construction = " + std::to_string(static_cast<int>(comp->Construction)));
        outLines.push_back("AlltagObject.lod = " + std::to_string(static_cast<int>(comp->Lod)));
        outLines.push_back("AlltagObject.attachmentMode = " + std::to_string(static_cast<int>(comp->AttachmentMode)));
        outLines.push_back(std::string("AlltagObject.repaired = ") + (comp->Repaired ? "true" : "false"));
        outLines.push_back(std::string("AlltagObject.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back(std::string("AlltagObject.useCustomColor = ") + (comp->UseCustomColor ? "true" : "false"));
        outLines.push_back("AlltagObject.wear = " + Scene::FormatFloat(comp->Wear));
        outLines.push_back("AlltagObject.primaryControl = " + Scene::FormatFloat(comp->PrimaryControl));
        outLines.push_back("AlltagObject.secondaryControl = " + Scene::FormatFloat(comp->SecondaryControl));
        outLines.push_back("AlltagObject.tertiaryControl = " + Scene::FormatFloat(comp->TertiaryControl));
        outLines.push_back("AlltagObject.wetness = " + Scene::FormatFloat(comp->Wetness));
        outLines.push_back("AlltagObject.groundSlopeDeg = " + Scene::FormatFloat(comp->GroundSlopeDeg));
        outLines.push_back("AlltagObject.customColorR = " + Scene::FormatFloat(comp->CustomColorRgb[0]));
        outLines.push_back("AlltagObject.customColorG = " + Scene::FormatFloat(comp->CustomColorRgb[1]));
        outLines.push_back("AlltagObject.customColorB = " + Scene::FormatFloat(comp->CustomColorRgb[2]));
        outLines.push_back("AlltagObject.upX = " + Scene::FormatFloat(comp->UpX));
        outLines.push_back("AlltagObject.upY = " + Scene::FormatFloat(comp->UpY));
        outLines.push_back("AlltagObject.upZ = " + Scene::FormatFloat(comp->UpZ));
        outLines.push_back("AlltagObject.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::AlltagObject comp{};
        if (const auto* existing = world.GetComponent<Components::AlltagObject>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        int64_t tmpInt = 0;
        std::string tmpStr;

        if (key == "kind")
        {
            ok = ParseString(value, tmpStr, outError);
            if (ok)
            {
                std::size_t idx = 0u;
                if (!FindCatalogIndex(tmpStr, idx))
                {
                    if (outError) *outError = "Unknown AlltagObject kind: " + tmpStr;
                    return false;
                }
                comp.KindIndex = static_cast<uint16_t>(idx);
            }
        }
        else if (key == "seed")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Seed = static_cast<uint32_t>(std::max<int64_t>(0, tmpInt));
        }
        else if (key == "year")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Year = static_cast<uint16_t>(std::clamp<int64_t>(tmpInt, 1800, 2200));
        }
        else if (key == "finish")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Finish = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(AlltagFinish::Count) - 1));
        }
        else if (key == "construction")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Construction = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, 1));
        }
        else if (key == "lod")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Lod = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, 2));
        }
        else if (key == "attachmentmode")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.AttachmentMode = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, 5));
        }
        else if (key == "repaired")
            ok = ParseBool(value, comp.Repaired, outError);
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "usecustomcolor")
            ok = ParseBool(value, comp.UseCustomColor, outError);
        else if (key == "wear")
            ok = ParseFloat(value, comp.Wear, outError);
        else if (key == "primarycontrol")
            ok = ParseFloat(value, comp.PrimaryControl, outError);
        else if (key == "secondarycontrol")
            ok = ParseFloat(value, comp.SecondaryControl, outError);
        else if (key == "tertiarycontrol")
            ok = ParseFloat(value, comp.TertiaryControl, outError);
        else if (key == "wetness")
            ok = ParseFloat(value, comp.Wetness, outError);
        else if (key == "groundslopedeg")
            ok = ParseFloat(value, comp.GroundSlopeDeg, outError);
        else if (key == "customcolorr")
            ok = ParseFloat(value, comp.CustomColorRgb[0], outError);
        else if (key == "customcolorg")
            ok = ParseFloat(value, comp.CustomColorRgb[1], outError);
        else if (key == "customcolorb")
            ok = ParseFloat(value, comp.CustomColorRgb[2], outError);
        else if (key == "upx")
            ok = ParseFloat(value, comp.UpX, outError);
        else if (key == "upy")
            ok = ParseFloat(value, comp.UpY, outError);
        else if (key == "upz")
            ok = ParseFloat(value, comp.UpZ, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
        {
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }

        if (!ok)
            return false;
        SanitizeAlltagObject(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::AlltagObject{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::AlltagObject>(entity);
        return true;
    }
};

} // namespace

void RegisterAlltagSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::AlltagObject>("AlltagObject");
    if (Scene::SceneSchemaRegistry::HasRegistered("AlltagObject"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<AlltagObjectSceneSchema>());
}

} // namespace GameEngine::AlltagJs
