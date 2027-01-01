#pragma once

#include "Components/Animation/AnimatorRef.h"
#include "Components/GameplayTags.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/ClipStore.h"

#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace GameEngine::Editor::Preview
{
template<typename T>
bool Scalar(const nlohmann::json& value, T& out)
{
    if (!value.is_number())
        return false;
    const double number = value.get<double>();
    if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<T>::max())
        return false;
    out = static_cast<T>(number);
    return true;
}

// The packet names components and clips. Only the receiver's pending changes
// contain its local type IDs, entity handles and clip indices.
class ComponentState
{
    using Json = nlohmann::json;
    using Registry = ECS::ComponentRegistry;
    using Tags = Components::GameplayTags;
    using Camera = Components::Camera;
    using Light = Components::Light;
    using Mesh = Components::MeshRenderer;
    using Playback = Components::AnimatorRef;
    using Clips = Engine::Renderer::ClipStore;

public:
    static bool Capture(ECS::World& world, ECS::EntityHandle entity, Json& row)
    {
        const auto& signature = world.GetEntityArchetype(entity)->GetSignature();
        auto& switches = row["switches"] = Json::object();
        for (const auto type : signature.GetComponents())
        {
            if (!Registry::SwitchesThroughDisabledTag(type))
                continue;
            const auto& name = Registry::GetComponentInfo(type)->Name;
            switches[name] = !signature.Contains(ECS::ComponentDisabledTypeId(name));
        }
        if (const auto* tags = world.GetComponent<Tags>(entity))
            row["gameplayTags"] = FixedStringView(tags->Names);
        if (const auto* camera = world.GetComponent<Camera>(entity))
            row["camera"] = {{"perspective", camera->Perspective}, {"fov", camera->FovY},
                             {"size", camera->OrthographicSize}, {"near", camera->NearZ}, {"far", camera->FarZ},
                             {"focus", camera->FocusDistance}, {"exposure", camera->ExposureCompensation}};
        if (const auto* light = world.GetComponent<Light>(entity))
            row["light"] = {{"type", static_cast<uint32>(light->Type)},
                            {"unit", static_cast<uint32>(light->IntensityUnit)},
                            {"color", {light->Color[0], light->Color[1], light->Color[2]}},
                            {"intensity", light->Intensity}, {"range", light->Range},
                            {"lit", light->CastsLight}, {"shadows", light->CastsShadows}};
        if (const auto* mesh = world.GetComponent<Mesh>(entity))
            row["mesh"] = {{"layers", mesh->RenderLayers.Bits},
                           {"casting", static_cast<uint32>(mesh->shadowCasting)},
                           {"receive", mesh->receiveShadows}, {"motion", mesh->motionVectors}};
        const auto* playback = world.GetComponent<Playback>(entity);
        if (!playback)
            return true;
        auto& clip = row["clip"];
        clip = {{"time", playback->Time}, {"previousTime", playback->PrevTime}, {"speed", playback->Speed},
                {"blendTime", playback->BlendTime}, {"blendDuration", playback->BlendDuration},
                {"sectionStart", playback->SectionStart}, {"sectionEnd", playback->SectionEnd},
                {"flags", playback->Flags}};
        return SaveClip(playback->ClipIndex, clip["incoming"]) && SaveClip(playback->PrevClipIndex, clip["outgoing"]);
    }

    bool Read(ECS::World& world, ECS::EntityHandle entity, const Json& row, bool extended, bool views, bool meshes)
    {
        if (row.contains("mesh") != (meshes && world.HasComponent<Mesh>(entity))
            || (row.contains("mesh") && !ReadMesh(entity, row.at("mesh"))))
            return false;
        if (views ? !ReadViews(world, entity, row) : (row.contains("camera") || row.contains("light")))
            return false;
        if (!extended)
            return !row.contains("switches") && !row.contains("gameplayTags") && !row.contains("clip");
        if (!ReadSwitches(world, entity, row.at("switches")))
            return false;
        const auto* tags = world.GetComponent<Tags>(entity);
        const auto* playback = world.GetComponent<Playback>(entity);
        if (row.contains("gameplayTags") != (tags != nullptr) || row.contains("clip") != (playback != nullptr))
            return false;
        if (tags)
        {
            const auto& names = row.at("gameplayTags").get_ref<const std::string&>();
            Tags value{};
            if (names.size() >= sizeof(value.Names) || !value.TryAssign(names) || FixedStringView(value.Names) != names)
                return false;
            if (FixedStringView(tags->Names) != names)
                m_Tags.emplace_back(entity, value);
        }
        if (playback)
        {
            Playback value{};
            if (!ReadPlayback(row.at("clip"), value))
                return false;
            m_Playback.emplace_back(entity, value);
        }
        return true;
    }

    bool Apply(ECS::World& world) const
    {
        // Changing a switch can move the entity. Acquire write grants only afterwards.
        for (const auto& change : m_Switches)
            if (!world.SetComponentEnabledImmediate(change.Entity, change.Type, change.Enabled))
                return false;
        for (const auto& settings : m_Meshes)
        {
            auto* mesh = world.GetComponentForWrite<Mesh>(settings.Entity);
            mesh->RenderLayers.Bits = settings.Layers;
            mesh->shadowCasting = settings.Casting;
            mesh->receiveShadows = settings.Receive;
            mesh->motionVectors = settings.Motion;
        }
        for (const auto& lens : m_Cameras)
        {
            auto* camera = world.GetComponentForWrite<Camera>(lens.Entity);
            camera->Perspective = lens.Perspective;
            camera->FovY = lens.Fov;
            camera->OrthographicSize = lens.Size;
            camera->NearZ = lens.Near;
            camera->FarZ = lens.Far;
            camera->FocusDistance = lens.Focus;
            camera->ExposureCompensation = lens.Exposure;
        }
        for (const auto& [entity, light] : m_Lights)
            *world.GetComponentForWrite<Light>(entity) = light;
        for (const auto& [entity, tags] : m_Tags)
            *world.GetComponentForWrite<Tags>(entity) = tags;
        for (const auto& [entity, playback] : m_Playback)
            *world.GetComponentForWrite<Playback>(entity) = playback;
        return true;
    }

private:
    // Geometry, material variants and GPU bindings belong to the receiving editor.
    struct MeshSettings
    {
        ECS::EntityHandle Entity;
        uint32 Layers;
        Components::ShadowCasting Casting;
        bool Receive, Motion;
    };
    std::vector<MeshSettings> m_Meshes;

    bool ReadMesh(ECS::EntityHandle entity, const Json& data)
    {
        const auto& layers = data.at("layers");
        const auto& casting = data.at("casting");
        if (data.size() != 4 || !layers.is_number_unsigned() || layers.get<uint64>() > std::numeric_limits<uint32>::max()
            || !casting.is_number_unsigned() || casting.get<uint64>() > static_cast<uint32>(Components::ShadowCasting::ShadowsOnly)
            || !data.at("receive").is_boolean() || !data.at("motion").is_boolean())
            return false;
        m_Meshes.push_back({entity, layers.get<uint32>(), static_cast<Components::ShadowCasting>(casting.get<uint32>()),
                            data.at("receive").get<bool>(), data.at("motion").get<bool>()});
        return true;
    }

    // Stage only portable lens values. Profiles, layer masks, render targets
    // and light-function IDs remain owned by the receiving editor.
    struct Lens
    {
        ECS::EntityHandle Entity;
        bool Perspective;
        float Fov, Size, Near, Far, Focus, Exposure;
    };
    std::vector<Lens> m_Cameras;
    std::vector<std::pair<ECS::EntityHandle, Light>> m_Lights;

    bool ReadViews(ECS::World& world, ECS::EntityHandle entity, const Json& row)
    {
        const auto* light = world.GetComponent<Light>(entity);
        const bool camera = world.HasComponent<Camera>(entity);
        if (row.contains("camera") != camera || row.contains("light") != (light != nullptr))
            return false;
        if (camera)
        {
            const auto& data = row.at("camera");
            Lens lens{};
            lens.Entity = entity;
            if (data.size() != 7 || !data.at("perspective").is_boolean()
                || !Scalar(data.at("fov"), lens.Fov) || lens.Fov <= 0 || lens.Fov >= 180
                || !Scalar(data.at("size"), lens.Size) || lens.Size <= 0
                || !Scalar(data.at("near"), lens.Near) || !Scalar(data.at("far"), lens.Far)
                || lens.Far <= lens.Near || (data.at("perspective").get<bool>() && lens.Near <= 0)
                || !Scalar(data.at("focus"), lens.Focus) || lens.Focus < 0
                || !Scalar(data.at("exposure"), lens.Exposure))
                return false;
            lens.Perspective = data.at("perspective").get<bool>();
            m_Cameras.push_back(lens);
        }
        if (light)
        {
            const auto& data = row.at("light");
            const auto& color = data.at("color");
            Light value = *light;
            if (data.size() != 7 || data.at("type") != static_cast<uint32>(value.Type)
                || data.at("unit") != static_cast<uint32>(value.IntensityUnit)
                || !data.at("lit").is_boolean() || !data.at("shadows").is_boolean()
                || !Scalar(data.at("intensity"), value.Intensity) || value.Intensity < 0
                || !Scalar(data.at("range"), value.Range) || value.Range < 0
                || !color.is_array() || color.size() != 3)
                return false;
            for (size_t i = 0; i < 3; ++i)
                if (!Scalar(color[i], value.Color[i]) || value.Color[i] < 0)
                    return false;
            value.CastsLight = data.at("lit").get<bool>();
            value.CastsShadows = data.at("shadows").get<bool>();
            m_Lights.emplace_back(entity, value);
        }
        return true;
    }

    bool ReadSwitches(ECS::World& world, ECS::EntityHandle entity, const Json& switches)
    {
        if (!switches.is_object())
            return false;
        const auto& signature = world.GetEntityArchetype(entity)->GetSignature();
        size_t count = 0;
        for (const auto type : signature.GetComponents())
        {
            if (!Registry::SwitchesThroughDisabledTag(type))
                continue;
            const auto& name = Registry::GetComponentInfo(type)->Name;
            const auto it = switches.find(name);
            if (it == switches.end() || !it->is_boolean())
                return false;
            const bool enabled = it->get<bool>();
            if (enabled == signature.Contains(ECS::ComponentDisabledTypeId(name)))
                m_Switches.push_back({entity, type, enabled});
            ++count;
        }
        return count == switches.size();
    }

    static bool SaveClip(uint32 index, Json& value)
    {
        if (index == 0)
        {
            value = nullptr;
            return true;
        }
        auto& store = Clips::Instance();
        const auto clip = store.Get(index);
        if (!clip || clip->GetGUID().IsNull() || store.GetIndexIfPresent(clip->GetGUID()) != index)
            return false;
        value = {{"guid", clip->GetGUID().ToString()}, {"duration", clip->GetDuration()}};
        return true;
    }

    // Only try resident assets. Never wait for an import while the source is paused.
    static bool ReadClip(const Json& value, uint32& index)
    {
        if (value.is_null())
            return true;
        const auto& name = value.at("guid").get_ref<const std::string&>();
        const GUID guid(name);
        if (guid.IsNull() || guid.ToString() != name)
            return false;
        auto& store = Clips::Instance();
        index = store.GetIndexIfPresent(guid);
        const auto clip = store.Get(index);
        return clip && clip->GetGUID() == guid && value.at("duration") == clip->GetDuration();
    }

    static bool ReadPlayback(const Json& row, Playback& value)
    {
        constexpr uint32 kFlags = Playback::kFlag_Loop | Playback::kFlag_Paused | Playback::kFlag_Section;
        const auto& flags = row.at("flags");
        if (!flags.is_number_unsigned() || flags.get<uint64>() > kFlags)
            return false;
        value.Flags = flags.get<uint32>();
        if (!ReadClip(row.at("incoming"), value.ClipIndex) || !ReadClip(row.at("outgoing"), value.PrevClipIndex)
            || !Scalar(row.at("time"), value.Time) || value.Time < 0
            || !Scalar(row.at("previousTime"), value.PrevTime) || value.PrevTime < 0
            || !Scalar(row.at("speed"), value.Speed) || value.Speed < 0
            || !Scalar(row.at("blendTime"), value.BlendTime) || value.BlendTime < 0
            || !Scalar(row.at("blendDuration"), value.BlendDuration) || value.BlendDuration < 0
            || !Scalar(row.at("sectionStart"), value.SectionStart) || value.SectionStart < 0
            || !Scalar(row.at("sectionEnd"), value.SectionEnd) || value.SectionEnd < 0)
            return false;
        if (value.IsSectionPlayback() && value.SectionEnd <= value.SectionStart)
            return false;
        if (value.PrevClipIndex == 0)
            return value.PrevTime == 0 && value.BlendTime == 0 && value.BlendDuration == 0;
        return value.ClipIndex != 0 && value.ClipIndex != value.PrevClipIndex && value.IsBlending();
    }

    struct Switch
    {
        ECS::EntityHandle Entity;
        ECS::ComponentTypeId Type;
        bool Enabled;
    };
    std::vector<Switch> m_Switches;
    std::vector<std::pair<ECS::EntityHandle, Tags>> m_Tags;
    std::vector<std::pair<ECS::EntityHandle, Playback>> m_Playback;
};
} // namespace GameEngine::Editor::Preview
