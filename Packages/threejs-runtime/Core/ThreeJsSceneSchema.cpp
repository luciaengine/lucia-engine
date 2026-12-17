#include "ThreeJsSceneSchema.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "ThreeJsSceneComponent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

std::string ToLowerAscii(std::string_view text)
{
    std::string out(text);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool ParseBoolValue(std::string_view value, bool& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind != Scene::SceneValueKind::Bool)
    {
        if (outError)
            *outError = "Expected true/false";
        return false;
    }
    out = v.BoolValue;
    return true;
}

bool ParseStringValue(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String || v.Kind == Scene::SceneValueKind::Identifier)
    {
        out = std::move(v.StringValue);
        return true;
    }
    if (outError)
        *outError = "Expected string";
    return false;
}

class ThreeJsSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ThreeJsScene"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::ThreeJsScene>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::ThreeJsScene>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity, const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::ThreeJsScene>(entity);
        if (!comp)
            return;

        const std::string entryScript = GetEntryScript(*comp);
        const std::string threeRoot = GetThreeRoot(*comp);
        const std::string webRoot = GetWebLibraryRoot(*comp);

        outLines.push_back("ThreeJsScene.entryScript = " + Scene::FormatQuoted(entryScript));
        if (!threeRoot.empty())
            outLines.push_back("ThreeJsScene.threeRoot = " + Scene::FormatQuoted(threeRoot));
        if (!webRoot.empty())
            outLines.push_back("ThreeJsScene.webLibraryRoot = " + Scene::FormatQuoted(webRoot));
        outLines.push_back(std::string("ThreeJsScene.autoStart = ") + (comp->AutoStart ? "true" : "false"));
        if (std::fabs(comp->ResolutionScale - 1.0f) > 1e-4f)
        {
            outLines.push_back("ThreeJsScene.resolutionScale = " +
                               Scene::FormatFloat(std::clamp(comp->ResolutionScale, 0.25f, 2.0f)));
        }
        if (comp->UseSharedScene)
            outLines.push_back("ThreeJsScene.useSharedScene = true");
        const bool customPathTracing = comp->PathTracingEnabled || comp->UseNativePathTracer ||
                                       comp->PathTracingMaxBounces != 4u ||
                                       comp->PathTracingSamplesPerPixel != 1u || !comp->PathTracingAccumulate ||
                                       std::fabs(comp->PathTracingExposure - 1.0f) > 1e-4f ||
                                       std::fabs(comp->PathTracingSkyIntensity - 1.0f) > 1e-4f ||
                                       !comp->PathTracingDenoise ||
                                       std::fabs(comp->PathTracingDenoiseStrength - 1.0f) > 1e-4f ||
                                       comp->PathTracingDenoiseIterations != 3u;
        if (customPathTracing)
        {
            outLines.push_back(std::string("ThreeJsScene.pathTracingEnabled = ") +
                               (comp->PathTracingEnabled ? "true" : "false"));
            outLines.push_back(std::string("ThreeJsScene.useNativePathTracer = ") +
                               (comp->UseNativePathTracer ? "true" : "false"));
            outLines.push_back("ThreeJsScene.pathTracingMaxBounces = " +
                               std::to_string(std::clamp(comp->PathTracingMaxBounces, 1u, 12u)));
            outLines.push_back("ThreeJsScene.pathTracingSamplesPerPixel = " +
                               std::to_string(std::clamp(comp->PathTracingSamplesPerPixel, 1u, 16u)));
            outLines.push_back(std::string("ThreeJsScene.pathTracingAccumulate = ") +
                               (comp->PathTracingAccumulate ? "true" : "false"));
            outLines.push_back("ThreeJsScene.pathTracingExposure = " +
                               Scene::FormatFloat(std::max(0.05f, comp->PathTracingExposure)));
            outLines.push_back("ThreeJsScene.pathTracingSkyIntensity = " +
                               Scene::FormatFloat(std::max(0.05f, comp->PathTracingSkyIntensity)));
            outLines.push_back(std::string("ThreeJsScene.pathTracingDenoise = ") +
                               (comp->PathTracingDenoise ? "true" : "false"));
            outLines.push_back("ThreeJsScene.pathTracingDenoiseStrength = " +
                               Scene::FormatFloat(std::clamp(comp->PathTracingDenoiseStrength, 0.0f, 2.0f)));
            outLines.push_back("ThreeJsScene.pathTracingDenoiseIterations = " +
                               std::to_string(std::clamp(comp->PathTracingDenoiseIterations, 1u, 5u)));
        }

        const auto overrides = GetNodeOverrides(*comp);
        const std::uint32_t count = std::min(static_cast<std::uint32_t>(overrides.size()),
                                             Components::ThreeJsScene::kMaxNodeOverrides);
        if (count == 0)
            return;

        outLines.push_back("ThreeJsScene.overrides.count = " + std::to_string(count));
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const auto& ov = overrides[i];
            const std::string prefix = "ThreeJsScene.overrides." + std::to_string(i) + ".";
            const std::string_view path =
                ViewFixedString(ov.NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity);
            outLines.push_back(prefix + "path = " + Scene::FormatQuoted(path));
            if (ov.Deleted)
            {
                outLines.push_back(prefix + "deleted = true");
                continue;
            }
            if (ov.HasVisibilityOverride)
                outLines.push_back(prefix + "visible = " + (ov.Visible ? "true" : "false"));
            if (ov.HasTransformDelta)
            {
                outLines.push_back(prefix + "deltaPos = " +
                                   Scene::FormatFloat3(ov.DeltaPos[0], ov.DeltaPos[1], ov.DeltaPos[2]));
                outLines.push_back(prefix + "deltaQuat = " +
                                   Scene::FormatFloat4(ov.DeltaQuat[0], ov.DeltaQuat[1], ov.DeltaQuat[2],
                                                       ov.DeltaQuat[3]));
                outLines.push_back(prefix + "scaleMult = " +
                                   Scene::FormatFloat3(ov.ScaleMult[0], ov.ScaleMult[1], ov.ScaleMult[2]));
            }
        }
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity, const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value, std::string* outError) const override
    {
        Components::ThreeJsScene comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::ThreeJsScene>(entity));

        const std::string lowerProp = ToLowerAscii(property);
        const std::string_view key = lowerProp;
        bool ok = true;

        if (key == "entryscript")
        {
            std::string str;
            ok = ParseStringValue(value, str, outError);
            if (ok)
                SetEntryScript(comp, str);
        }
        else if (key == "threeroot")
        {
            std::string str;
            ok = ParseStringValue(value, str, outError);
            if (ok)
                SetThreeRoot(comp, str);
        }
        else if (key == "weblibraryroot")
        {
            std::string str;
            ok = ParseStringValue(value, str, outError);
            if (ok)
                SetWebLibraryRoot(comp, str);
        }
        else if (key == "autostart")
        {
            ok = ParseBoolValue(value, comp.AutoStart, outError);
        }
        else if (key == "resolutionscale")
        {
            ok = Scene::ParseClampedFloat(value, comp.ResolutionScale, 0.25f, 2.0f, outError);
        }
        else if (key == "usesharedscene")
        {
            ok = ParseBoolValue(value, comp.UseSharedScene, outError);
        }
        else if (key == "pathtracingenabled")
        {
            ok = ParseBoolValue(value, comp.PathTracingEnabled, outError);
        }
        else if (key == "usenativepathtracer")
        {
            ok = ParseBoolValue(value, comp.UseNativePathTracer, outError);
        }
        else if (key == "pathtracingmaxbounces")
        {
            std::uint32_t v = 4;
            ok = Scene::ParseInteger(value, v, outError);
            if (ok)
                comp.PathTracingMaxBounces = std::clamp(v, 1u, 12u);
        }
        else if (key == "pathtracingsamplesperpixel")
        {
            std::uint32_t v = 1;
            ok = Scene::ParseInteger(value, v, outError);
            if (ok)
                comp.PathTracingSamplesPerPixel = std::clamp(v, 1u, 16u);
        }
        else if (key == "pathtracingaccumulate")
        {
            ok = ParseBoolValue(value, comp.PathTracingAccumulate, outError);
        }
        else if (key == "pathtracingexposure")
        {
            ok = Scene::ParseClampedFloat(value, comp.PathTracingExposure, 0.05f, 16.0f, outError);
        }
        else if (key == "pathtracingskyintensity")
        {
            ok = Scene::ParseClampedFloat(value, comp.PathTracingSkyIntensity, 0.05f, 16.0f, outError);
        }
        else if (key == "pathtracingdenoise")
        {
            ok = ParseBoolValue(value, comp.PathTracingDenoise, outError);
        }
        else if (key == "pathtracingdenoisestrength")
        {
            ok = Scene::ParseClampedFloat(value, comp.PathTracingDenoiseStrength, 0.0f, 2.0f, outError);
        }
        else if (key == "pathtracingdenoiseiterations")
        {
            std::uint32_t v = 3;
            ok = Scene::ParseInteger(value, v, outError);
            if (ok)
                comp.PathTracingDenoiseIterations = std::clamp(v, 1u, 5u);
        }
        else if (key == "overrides.count")
        {
            std::uint32_t count = 0;
            ok = Scene::ParseInteger(value, count, outError);
            if (ok)
                ReserveNodeOverrides(comp, count);
        }
        else if (key.starts_with("overrides."))
        {
            const std::string_view rest = key.substr(std::string_view("overrides.").size());
            const std::size_t dot = rest.find('.');
            if (dot == std::string_view::npos)
                return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

            std::uint32_t idx = 0;
            if (!Scene::ParseInteger(rest.substr(0, dot), idx, outError))
                return false;
            if (idx >= Components::ThreeJsScene::kMaxNodeOverrides)
            {
                if (outError)
                {
                    *outError = "ThreeJsScene overrides index must be 0 to " +
                                std::to_string(Components::ThreeJsScene::kMaxNodeOverrides - 1);
                }
                return false;
            }

            const std::string_view field = rest.substr(dot + 1u);
            bool recognizedField = true;
            std::string fieldError;
            if (field == "path")
            {
                std::string str;
                ok = ParseStringValue(value, str, outError);
                if (ok)
                {
                    SetIndexedNodeOverride(comp, idx, [&str](Components::ThreeJsNodeOverrideEntry& ov) {
                        CopyFixedString(ov.NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity, str);
                    });
                }
            }
            else if (field == "deleted")
            {
                bool deleted = false;
                ok = ParseBoolValue(value, deleted, outError);
                if (ok)
                {
                    SetIndexedNodeOverride(comp, idx, [deleted](Components::ThreeJsNodeOverrideEntry& ov) {
                        ov.Deleted = deleted;
                    });
                }
            }
            else if (field == "visible")
            {
                bool vis = true;
                ok = ParseBoolValue(value, vis, outError);
                if (ok)
                {
                    SetIndexedNodeOverride(comp, idx, [vis](Components::ThreeJsNodeOverrideEntry& ov) {
                        ov.HasVisibilityOverride = true;
                        ov.Visible = vis;
                    });
                }
            }
            else if (field == "deltapos")
            {
                Scene::Float3 v{};
                if (!Scene::ParseFloat3(value, v))
                {
                    if (outError)
                        *outError = "Expected (x, y, z) float3";
                    return false;
                }
                SetIndexedNodeOverride(comp, idx, [v](Components::ThreeJsNodeOverrideEntry& ov) {
                    ov.DeltaPos[0] = v.X;
                    ov.DeltaPos[1] = v.Y;
                    ov.DeltaPos[2] = v.Z;
                    ov.HasTransformDelta = true;
                });
            }
            else if (field == "deltaquat")
            {
                Scene::Float4 v{};
                if (!Scene::ParseFloat4(value, v))
                {
                    if (outError)
                        *outError = "Expected (x, y, z, w) float4";
                    return false;
                }
                SetIndexedNodeOverride(comp, idx, [v](Components::ThreeJsNodeOverrideEntry& ov) {
                    const float len = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z + v.W * v.W);
                    if (len > 1.0e-6f)
                    {
                        const float inv = 1.0f / len;
                        ov.DeltaQuat[0] = v.X * inv;
                        ov.DeltaQuat[1] = v.Y * inv;
                        ov.DeltaQuat[2] = v.Z * inv;
                        ov.DeltaQuat[3] = v.W * inv;
                    }
                    ov.HasTransformDelta = true;
                });
            }
            else if (field == "scalemult")
            {
                Scene::Float3 v{};
                if (!Scene::ParseFloat3(value, v))
                {
                    if (outError)
                        *outError = "Expected (x, y, z) float3";
                    return false;
                }
                SetIndexedNodeOverride(comp, idx, [v](Components::ThreeJsNodeOverrideEntry& ov) {
                    ov.ScaleMult[0] = v.X;
                    ov.ScaleMult[1] = v.Y;
                    ov.ScaleMult[2] = v.Z;
                    ov.HasTransformDelta = true;
                });
            }
            else
            {
                recognizedField = false;
            }
            (void)fieldError;
            if (!recognizedField)
                return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }
        else
        {
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::ThreeJsScene{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::ThreeJsScene>(entity);
        return true;
    }
};

} // namespace

void RegisterThreeJsSceneComponent()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ThreeJsScene>("ThreeJsScene");
    const Components::ThreeJsScene defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(ECS::GetComponentTypeId<Components::ThreeJsScene>(), &defaults,
                                                sizeof(defaults), /*addable=*/true);
}

void RegisterThreeJsSceneSchema()
{
    if (Scene::SceneSchemaRegistry::HasRegistered("ThreeJsScene"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<ThreeJsSceneSchema>());
}

void RegisterThreeJsSceneComponentAndSchema()
{
    RegisterThreeJsSceneComponent();
    RegisterThreeJsSceneSchema();
}

} // namespace GameEngine::ThreeJsRuntime
