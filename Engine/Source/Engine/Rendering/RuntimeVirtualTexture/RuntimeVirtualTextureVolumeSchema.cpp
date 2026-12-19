#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "Scene/SceneIO.h"

#include "Components/Rendering/RuntimeVirtualTextureVolume.h"
#include "ECS/ECSTemplates.h"

#include "Types/StringUtils.h"

#include <algorithm>
#include <array>

#include <charconv>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>

namespace GameEngine::Scene
{
namespace
{

constexpr std::string_view kSchemaName = "RuntimeVirtualTextureVolume";
constexpr uint32 kMinPageCount = 1u;
constexpr uint32 kMaxPageCount = 64u;
constexpr uint32 kMinMipLevels = 1u;
constexpr uint32 kMaxMipLevels = 8u;
constexpr uint32 kMinPhysicalPages = 1u;
constexpr uint32 kMaxPhysicalPages = 256u;
constexpr float kMinTiling = 0.001f;
constexpr float kMaxTiling = 1024.0f;
constexpr float kMaxLayerWeight = 16.0f;

bool ReadUnsigned(const SceneValue& value, uint32& out, uint32 minimum, uint32 maximum)
{
    if (value.Kind != SceneValueKind::Int || value.IntValue < static_cast<long long>(minimum) ||
        value.IntValue > static_cast<long long>(maximum))
        return false;
    out = static_cast<uint32>(value.IntValue);
    return true;
}

bool ReadFloat(const SceneValue& value, float& out, float minimum, float maximum)
{
    double number = 0.0;
    if (value.Kind == SceneValueKind::Float)
        number = value.FloatValue;
    else if (value.Kind == SceneValueKind::Int)
        number = static_cast<double>(value.IntValue);
    else
        return false;
    if (!std::isfinite(number) || number < static_cast<double>(minimum) || number > static_cast<double>(maximum))
        return false;
    out = static_cast<float>(number);
    return true;
}

std::string FieldError(std::string_view property, std::string_view expectation)
{
    return std::string(kSchemaName) + "." + std::string(property) + " " + std::string(expectation);
}

std::string FormatFloat(float value)
{
    char buffer[32]{};
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc{})
        return "0";
    return std::string(buffer, result.ptr);
}

std::string_view ProjectionName(Components::RuntimeVirtualTextureProjection projection)
{
    switch (projection)
    {
    case Components::RuntimeVirtualTextureProjection::XZ:
        return "XZ";
    case Components::RuntimeVirtualTextureProjection::XY:
        return "XY";
    case Components::RuntimeVirtualTextureProjection::YZ:
        return "YZ";
    }
    return "XZ";
}

bool ParseProjection(const SceneValue& value, Components::RuntimeVirtualTextureProjection& out)
{
    if (value.Kind == SceneValueKind::Int)
    {
        if (value.IntValue < 0 || value.IntValue > 2)
            return false;
        out = static_cast<Components::RuntimeVirtualTextureProjection>(value.IntValue);
        return true;
    }
    if (value.Kind != SceneValueKind::Identifier && value.Kind != SceneValueKind::String)
        return false;
    const std::string text = ToLowerAscii(value.StringValue);
    if (text == "xz" || text == "0")
        out = Components::RuntimeVirtualTextureProjection::XZ;
    else if (text == "xy" || text == "1")
        out = Components::RuntimeVirtualTextureProjection::XY;
    else if (text == "yz" || text == "2")
        out = Components::RuntimeVirtualTextureProjection::YZ;
    else
        return false;
    return true;
}

std::string LayerProperty(uint32 layer, std::string_view suffix)
{
    std::string property = "layer" + std::to_string(layer);
    property += suffix;
    return property;
}

void AppendTextureRef(const SceneWriteContext& ctx, const Components::TextureRef& reference,
                      std::string_view property, std::vector<std::string>& outLines)
{
    if (reference.IsNull() && !ctx.WriteEveryField)
        return;
    std::string value = "0";
    if (!reference.IsNull())
        value = FormatAssetReferenceForSave(ctx, reference.ToGuid(), "");
    outLines.push_back(std::string(kSchemaName) + "." + std::string(property) + " = " + value);
}

bool ApplyTextureRef(const SceneReadContext& ctx, const SceneValue& value, Components::TextureRef& reference,
                     std::string_view property, std::string* outError)
{
    if (value.Kind == SceneValueKind::Int && value.IntValue == 0)
    {
        reference.Clear();
        return true;
    }
    AssetReference resolved{};
    std::string error;
    if (!TryResolveAssetReference(ctx, value, AssetType::Texture, resolved, &error) || resolved.guid.IsNull())
    {
        if (outError)
            *outError = FieldError(property, error.empty() ? "must be a texture reference or 0" : error.c_str());
        return false;
    }
    reference.Set(resolved.guid);
    return true;
}

class RuntimeVirtualTextureVolumeSchema final : public ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return kSchemaName; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::RuntimeVirtualTextureVolume>();
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity, const SceneWriteContext& ctx,
                   std::vector<std::string>& outLines) const override
    {
        const auto* volume = world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity);
        if (!volume)
            return;
        const std::string prefix = std::string(kSchemaName) + ".";
        outLines.push_back(prefix + "Enabled = " + (volume->Enabled ? "true" : "false"));
        outLines.push_back(prefix + "Projection = " + std::string(ProjectionName(volume->Projection)));
        outLines.push_back(prefix + "PageCountX = " + std::to_string(volume->PageCountX));
        outLines.push_back(prefix + "PageCountY = " + std::to_string(volume->PageCountY));
        outLines.push_back(prefix + "MaxMipLevels = " + std::to_string(volume->MaxMipLevels));
        outLines.push_back(prefix + "PhysicalPages = " + std::to_string(volume->PhysicalPages));
        AppendTextureRef(ctx, volume->WeightMap, "WeightMap", outLines);
        for (uint32 layer = 0u; layer < Components::kRuntimeVirtualTextureVolumeMaxLayers; ++layer)
        {
            AppendTextureRef(ctx, volume->Layers[layer], LayerProperty(layer, ""), outLines);
            outLines.push_back(prefix + LayerProperty(layer, "Tiling") + " = " + FormatFloat(volume->LayerTiling[layer]));
            outLines.push_back(prefix + LayerProperty(layer, "Weight") + " = " + FormatFloat(volume->LayerWeight[layer]));
            outLines.push_back(prefix + LayerProperty(layer, "WeightChannel") + " = " +
                               std::to_string(volume->LayerWeightChannel[layer]));
        }
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity, const SceneReadContext& ctx,
                       std::string_view property, std::string_view value, std::string* outError) const override
    {
        Components::RuntimeVirtualTextureVolume volume{};
        if (const auto* existing = world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity))
            volume = *existing;
        SceneValue parsed{};
        if (!ParseValue(value, parsed, outError))
            return false;

        if (property == "enabled")
        {
            if (parsed.Kind == SceneValueKind::Bool)
                volume.Enabled = parsed.BoolValue;
            else if (parsed.Kind == SceneValueKind::Int && (parsed.IntValue == 0 || parsed.IntValue == 1))
                volume.Enabled = parsed.IntValue != 0;
            else
            {
                if (outError)
                    *outError = FieldError(property, "must be true or false");
                return false;
            }
        }
        else if (property == "projection")
        {
            if (!ParseProjection(parsed, volume.Projection))
            {
                if (outError)
                    *outError = FieldError(property, "must be XZ, XY, or YZ");
                return false;
            }
        }
        else if (property == "pagecountx" || property == "pagecounty" || property == "maxmiplevels" ||
                 property == "physicalpages")
        {
            uint32 minimum = kMinPageCount;
            uint32 maximum = kMaxPageCount;
            uint32* target = nullptr;
            if (property == "pagecountx")
                target = &volume.PageCountX;
            else if (property == "pagecounty")
                target = &volume.PageCountY;
            else if (property == "maxmiplevels")
            {
                minimum = kMinMipLevels;
                maximum = kMaxMipLevels;
                target = &volume.MaxMipLevels;
            }
            else
            {
                minimum = kMinPhysicalPages;
                maximum = kMaxPhysicalPages;
                target = &volume.PhysicalPages;
            }
            if (!ReadUnsigned(parsed, *target, minimum, maximum))
            {
                if (outError)
                    *outError = FieldError(property, "must be an integer in [" + std::to_string(minimum) + ", " +
                        std::to_string(maximum) + "]");
                return false;
            }
        }
        else if (property == "weightmap")
        {
            if (!ApplyTextureRef(ctx, parsed, volume.WeightMap, property, outError))
                return false;
        }
        else
        {
            bool matched = false;
            for (uint32 layer = 0u; layer < Components::kRuntimeVirtualTextureVolumeMaxLayers && !matched; ++layer)
            {
                if (property == LayerProperty(layer, ""))
                {
                    matched = true;
                    if (!ApplyTextureRef(ctx, parsed, volume.Layers[layer], property, outError))
                        return false;
                }
                else if (property == LayerProperty(layer, "tiling"))
                {
                    matched = true;
                    if (!ReadFloat(parsed, volume.LayerTiling[layer], kMinTiling, kMaxTiling))
                    {
                        if (outError)
                            *outError = FieldError(property, "must be a finite number in [0.001, 1024]");
                        return false;
                    }
                }
                else if (property == LayerProperty(layer, "weight"))
                {
                    matched = true;
                    if (!ReadFloat(parsed, volume.LayerWeight[layer], 0.0f, kMaxLayerWeight))
                    {
                        if (outError)
                            *outError = FieldError(property, "must be a finite number in [0, 16]");
                        return false;
                    }
                }
                else if (property == LayerProperty(layer, "weightchannel"))
                {
                    matched = true;
                    if (parsed.Kind != SceneValueKind::Int || parsed.IntValue < -1 || parsed.IntValue > 3)
                    {
                        if (outError)
                            *outError = FieldError(property, "must be -1 (constant) or a weight-map channel 0..3");
                        return false;
                    }
                    volume.LayerWeightChannel[layer] = static_cast<int32>(parsed.IntValue);
                }
            }
            if (!matched)
                return ReportUnknownField(ctx, kSchemaName, property, outError);
        }
        world.AddComponentImmediate(entity, volume);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string*) const override
    {
        if (!world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity))
            world.AddComponentImmediate(entity, Components::RuntimeVirtualTextureVolume{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::RuntimeVirtualTextureVolume>(entity);
        return true;
    }

    void EnumerateAssetReferences(const ECS::World& world, ECS::EntityHandle entity,
                                  const AssetRefVisitor& visitor) const override
    {
        const auto* volume = world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity);
        if (!volume || !visitor)
            return;
        if (!volume->WeightMap.IsNull())
            visitor(volume->WeightMap.ToGuid(), AssetType::Texture, std::string_view{}, "weightmap");
        for (uint32 layer = 0u; layer < Components::kRuntimeVirtualTextureVolumeMaxLayers; ++layer)
        {
            if (!volume->Layers[layer].IsNull())
                visitor(volume->Layers[layer].ToGuid(), AssetType::Texture, std::string_view{},
                        LayerProperty(layer, ""));
        }
    }
};

} // namespace

GE_REGISTER_SCENE_SCHEMA(RuntimeVirtualTextureVolumeSchema)

} // namespace GameEngine::Scene
