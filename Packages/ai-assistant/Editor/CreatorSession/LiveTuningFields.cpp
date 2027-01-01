#include "LiveTuningController.h"

#include "AssetCore/GUID.h"
#include "Components/Name.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "DebugServer/DebugServerReply.h"
#include "ECS/BlobComponent.h"
#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::CreatorSession
{
namespace
{
// Only advertise controls that have an authored value and a live consumer.
// The component registry still decides whether each field can be written.
struct Setting
{
    const char* Key;
    const char* Label;
    const char* Category;
    const char* Component;
    const char* Field;
    const char* Unit;
    double Min;
    double Max;
    double Step;
    ImpactScope Scope = ImpactScope::VisualTuning;
};

constexpr Setting kSettings[] = {
    {"light.intensity", "Light intensity", "lighting", "Light", "Intensity", "", 0, 10, 0.05},
    {"sky.time", "Time of day", "lighting", "SkyEnvironment", "TimeOfDayHours", "h", 0, 23.95, 0.05},
    {"rain.amount", "Rain", "weather", "RainSettingsEffect", "RainIntensity", "", 0, 1, 0.01},
    {"rain.lens", "Rain on the lens", "weather", "RainSettingsEffect", "LensRainIntensity", "", 0, 1, 0.01},
    {"wind.speed", "Wind speed", "weather", "WindVolume", "Speed", "m/s", 0, 60, 0.1},
    {"audio.volume", "Volume", "audio", "AudioEmitter", "volume", "", 0, 1, 0.01},
    {"audio.pitch", "Pitch", "audio", "AudioEmitter", "pitch", "x", 0.25, 4, 0.05},
    {"video.speed", "Video speed", "video", "VideoTextureComponent", "playbackSpeed", "x", 0.1, 4, 0.05},
    {"animation.speed", "Animation speed", "animation", "AnimatorRef", "Speed", "x", 0, 4, 0.05},
    {"sprite.speed", "Sprite animation speed", "animation", "AnimatedSprite2D", "SpeedScale", "x", 0, 4, 0.05},
    {"flock.speed", "Flock speed limit", "movement", "FlockAgent", "MaxSpeed", "m/s", 0.1, 40, 0.1, ImpactScope::GameplayFeel},
    {"belt.speed", "Belt speed", "movement", "ConveyorBelt", "SpeedMps", "m/s", -25, 25, 0.1, ImpactScope::GameplayFeel},
    {"impact.pause", "Impact pause", "gameplay", "GameFeel", "HitstopMs", "ms", 0, 500, 1, ImpactScope::GameplayFeel},
};

bool SetLightingRange(TuningKeyDescriptor& key, ECS::World& world, ECS::EntityHandle entity)
{
    using namespace Components;
    if (key.ComponentName == "SkyEnvironment")
    {
        const auto* sky = world.GetComponent<SkyEnvironment>(entity);
        return sky && !sky->AnimateTimeOfDay && sky->AutoSunMoon;
    }
    if (key.ComponentName != "Light")
        return true;
    const auto* light = world.GetComponent<Light>(entity);
    if (!light)
        return false;
    bool driven = false;
    if (light->Type == LightType::Directional)
    {
        world.Query<ECS::Read<SkyEnvironment>>().Each([&](const SkyEnvironment& sky) {
            if (sky.SunLight == entity && sky.TimeOfDayDrivesSunLight &&
                sky.SunIlluminanceSource == SkySunIlluminanceSource::Curve)
                driven = true;
        });
    }
    if (driven)
        return false;
    switch (light->IntensityUnit)
    {
    case LightUnit::Lux: key.Unit = "lx"; break;
    case LightUnit::Lumen: key.Unit = "lm"; break;
    case LightUnit::Candela: key.Unit = "cd"; break;
    case LightUnit::Unitless: return true;
    }
    key.MaxValue = light->Type == LightType::Directional ? 150000 : 10000;
    key.Step = light->Intensity >= 10000 ? 100 : 1;
    return true;
}
} // namespace

void LiveTuningController::LoadProjectControls(const std::filesystem::path& projectRoot)
{
    ClearFields();
    m_ProjectControls.clear();
    m_ProjectError.clear();
    if (projectRoot.empty())
        return;
    const auto path = projectRoot / "ProjectSettings" / "LiveTuning.json";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && !ec)
        return;

    m_ProjectError = "Check ProjectSettings/LiveTuning.json before tuning game scripts.";
    ByteBuffer bytes;
    if (ec || std::filesystem::is_symlink(path.parent_path(), ec) || ec ||
        !std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) || ec ||
        !ReadFileBytesShared(path, bytes, 64 * 1024) || !bytes.Size())
        return;
    const auto document = nlohmann::json::parse(bytes.Data(), bytes.Data() + bytes.Size(), nullptr, false);
    if (!document.is_object() || !document.contains("schemaVersion") || document.at("schemaVersion") != 1 ||
        !document.contains("controls") || !document.at("controls").is_array() || document.at("controls").size() > 64)
        return;

    std::vector<TuningKeyDescriptor> controls;
    for (const auto& entry : document.at("controls"))
    {
        for (const char* name : {"component", "field", "label", "unit"})
        {
            if (!entry.contains(name) && std::string_view(name) == "unit")
                continue;
            if (!entry.contains(name) || !entry.at(name).is_string())
                return;
            const auto& text = entry.at(name).get_ref<const std::string&>();
            if (text.empty() || text.size() > 128 || std::ranges::any_of(text, [](unsigned char ch) { return ch < 32; }))
                return;
        }
        for (const char* name : {"min", "max", "step"})
            if (!entry.contains(name) || !entry.at(name).is_number())
                return;
        TuningKeyDescriptor key;
        key.Label = entry.at("label").get<std::string>();
        key.ComponentName = entry.at("component").get<std::string>();
        key.PropertyPath = entry.at("field").get<std::string>();
        key.KeyId = "script." + key.ComponentName + "." + key.PropertyPath;
        key.MinValue = entry.at("min").get<double>();
        key.MaxValue = entry.at("max").get<double>();
        key.Step = entry.at("step").get<double>();
        key.Unit = entry.value("unit", "");
        key.Category = "gameplay";
        const float span = static_cast<float>(key.MaxValue) - static_cast<float>(key.MinValue);
        if (!std::isfinite(span) || span <= 0 || !(static_cast<float>(key.Step) > 0) || key.Step > key.MaxValue - key.MinValue ||
            std::ranges::find(controls, key.KeyId, &TuningKeyDescriptor::KeyId) != controls.end())
            return;
        controls.push_back(std::move(key));
    }
    m_ProjectControls = std::move(controls);
    m_ProjectError.clear();
}

const LiveTuningController::Control* LiveTuningController::FindControl(std::string_view key) const
{
    const auto it = std::ranges::find(m_Controls, key, &Control::Key);
    return it == m_Controls.end() ? nullptr : &*it;
}

LiveTuningController::Control* LiveTuningController::FindControl(std::string_view key)
{
    const auto it = std::ranges::find(m_Controls, key, &Control::Key);
    return it == m_Controls.end() ? nullptr : &*it;
}

std::vector<TuningKeyDescriptor> LiveTuningController::Controls() const
{
    auto keys = m_Registry.ListKeys();
    std::erase_if(keys, [&](const auto& key) { return !ValueFor(key.KeyId); });
    std::stable_partition(keys.begin(), keys.end(), [](const auto& key) { return key.KeyId != kLens; });
    return keys;
}

const std::string& LiveTuningController::BindingFor(std::string_view key) const
{
    if (const auto* control = FindControl(key))
        return control->Token;
    return m_Binding;
}

std::optional<float> LiveTuningController::ValueFor(std::string_view key) const
{
    if (const auto* control = FindControl(key))
        return control->Value;
    if (key == kLens && !m_Binding.empty())
        return m_Degrees;
    return std::nullopt;
}

void LiveTuningController::ClearFields()
{
    if (!m_ActiveKey.empty() && m_ActiveKey != kLens)
        Cancel(m_Gesture);
    for (const auto& control : m_Controls)
        m_Registry.RemoveKey(control.Key);
    m_Controls.clear();
    m_FieldTarget.reset();
    m_FieldSignature.Clear();
}

void LiveTuningController::BindFields(ECS::World& world, ECS::EntityHandle entity)
{
    const auto* archetype = world.GetEntityArchetype(entity);
    if (!archetype)
        return ClearFields();
    if (!m_Controls.empty() && m_FieldTarget == entity && m_FieldSignature == archetype->GetSignature())
        return;
    ClearFields();
    m_FieldTarget = entity;
    m_FieldSignature = archetype->GetSignature();
    const auto* name = world.GetComponent<Components::Name>(entity);
    const auto title = name && !name->View().empty() ? std::string(name->View()) : entity.ToString();
    for (auto key : m_ProjectControls)
    {
        // A project may opt its own script fields in. Native fields retain their per-system
        // controls and checks, including the distinction between authored and driven values.
        const auto type = ECS::ComponentFieldRegistry::FindByName(key.ComponentName);
        if (!type || ECS::ComponentFieldRegistry::GetCanonicalName(type) != key.ComponentName ||
            !dynamic_cast<ECS::BlobComponentHandler*>(ECS::ComponentRegistry::GetHandler(type)))
            continue;
        auto slot = Editor::GameFieldEdit::Bind(world, entity, key.ComponentName, key.PropertyPath);
        if (!slot || slot->Field != key.PropertyPath || !std::holds_alternative<float>(slot->Before))
            continue;
        const float value = std::get<float>(slot->Before);
        if (value < static_cast<float>(key.MinValue) || value > static_cast<float>(key.MaxValue))
            continue;
        key.Label = title + " / " + key.Label;
        key.TargetEntityId = entity.ToString();
        key.DefaultValue = value;
        std::string error;
        if (m_Registry.RegisterKey(key, error))
            m_Controls.push_back({key.KeyId, GUID::Generate().ToCompactString(), std::move(*slot), value});
    }
    for (const auto& setting : kSettings)
    {
        auto slot = Editor::GameFieldEdit::Bind(world, entity, setting.Component, setting.Field);
        if (!slot || !std::holds_alternative<float>(slot->Before))
            continue;
        const float initial = std::get<float>(slot->Before);
        TuningKeyDescriptor key;
        key.KeyId = setting.Key;
        key.Label = title + " / " + setting.Label;
        key.Category = setting.Category;
        key.ComponentName = setting.Component;
        key.PropertyPath = slot->Field;
        key.TargetEntityId = entity.ToString();
        key.Unit = setting.Unit;
        key.MinValue = setting.Min;
        key.MaxValue = setting.Max;
        key.Step = setting.Step;
        key.Scope = setting.Scope;
        key.DefaultValue = initial;
        if (!SetLightingRange(key, world, entity) || initial < key.MinValue)
            continue;
        key.MaxValue = std::max(key.MaxValue, std::ceil(static_cast<double>(initial)));
        std::string error;
        if (m_Registry.RegisterKey(std::move(key), error))
            m_Controls.push_back({setting.Key, GUID::Generate().ToCompactString(), std::move(*slot), initial});
    }
}

void LiveTuningController::UpdateFields(ECS::World* world)
{
    if (!world || world != m_World.Resolve() || world->GetLifecycleResetGeneration() != m_WorldGeneration)
    {
        ClearFields();
        m_World = Editor::HistoryWorldRef(world);
        m_WorldGeneration = world ? world->GetLifecycleResetGeneration() : 0;
        m_Selected.reset();
    }
    if (!world)
        return;
    if (m_Selection)
    {
        const auto ids = m_Selection();
        std::optional<ECS::EntityHandle> selected;
        if (ids.size() == 1)
            selected = ECS::EntityHandle::FromBits(ids.front());
        if (m_Selected != selected)
        {
            m_Selected = selected;
            if (selected && world->IsValid(*selected))
                BindFields(*world, *selected);
            else
                ClearFields();
        }
    }
    // A selected entity can gain its script components after the first Play frame.
    // Rebind only that target when its component set changes. A different target
    // inspected by the assistant keeps its own binding until selection changes.
    if (m_FieldTarget)
    {
        const auto* archetype = world->IsValid(*m_FieldTarget) ? world->GetEntityArchetype(*m_FieldTarget) : nullptr;
        if (!archetype)
            ClearFields();
        else if (m_FieldSignature != archetype->GetSignature())
            BindFields(*world, *m_FieldTarget);
    }
    for (auto& control : m_Controls)
    {
        const auto current = control.Field.ReadNumber(m_Scratch);
        if (!current)
        {
            ClearFields();
            return;
        }
        if (*current == control.Value)
            continue;
        if (m_ActiveKey == control.Key)
            Cancel(m_Gesture);
        control.Value = *current;
        control.Field.Before = *current;
        control.Token = GUID::Generate().ToCompactString();
    }
}

nlohmann::json LiveTuningController::CustomizeEditor(const nlohmann::json& request)
{
    using Editor::RefuseRequest;
    if (!request.is_object() || !request.contains("keyId") || !request.at("keyId").is_string() ||
        !request.contains("bindingId") || !request.contains("action") || !request.contains("projectSessionEpoch") ||
        !request.at("projectSessionEpoch").is_number_integer() || request.at("projectSessionEpoch") != m_Session.Epoch())
        return RefuseRequest("Read the current project and control with creator_list_tuning_keys first.");
    const bool revert = request.at("action") == "revert";
    const bool label = request.contains("label");
    const bool step = request.contains("step");
    if ((revert ? label || step : request.at("action") != "preview" || (!label && !step)) ||
        request.size() != 4u + label + step)
        return RefuseRequest("Preview a label or step, or revert this control without additional settings.");
    if (!Playing() || !m_Gesture.empty())
        return RefuseRequest("Finish the current gesture in Play before changing a control.");
    Update();
    const auto& id = request.at("keyId").get_ref<const std::string&>();
    auto* control = FindControl(id);
    const auto* key = m_Registry.FindKey(id);
    if (!key || (!control && id != kLens) || BindingFor(id).empty() || request.at("bindingId") != BindingFor(id))
        return RefuseRequest("This control changed. Read the current binding and try again.");

    auto next = *key;
    if (revert)
    {
        if (!next.OriginalEditorSettings)
            return RefuseRequest("This control already has its original settings.");
        next.Label = next.OriginalEditorSettings->Label;
        next.Step = next.OriginalEditorSettings->Step;
        next.OriginalEditorSettings.reset();
    }
    else
    {
        if (!next.OriginalEditorSettings)
            next.OriginalEditorSettings = TuningKeyDescriptor::EditorSettings{key->Label, key->Step};
        if (label)
        {
            if (!request.at("label").is_string())
                return RefuseRequest("Use a text label.");
            next.Label = TrimWhitespaceView(request.at("label").get_ref<const std::string&>());
            if (next.Label.empty() || next.Label.size() > 128 ||
                std::ranges::any_of(next.Label, [](unsigned char ch) { return ch < 32; }))
                return RefuseRequest("Use a short, single-line label.");
        }
        if (step)
        {
            if (!request.at("step").is_number())
                return RefuseRequest("Use a numeric slider step.");
            next.Step = request.at("step").get<double>();
            const double span = key->MaxValue - key->MinValue;
            if (!std::isfinite(next.Step) || next.Step > span || !(static_cast<float>(next.Step) > 0) ||
                static_cast<float>(key->MinValue + next.Step) == static_cast<float>(key->MinValue) ||
                static_cast<float>(key->MaxValue - next.Step) == static_cast<float>(key->MaxValue))
                return RefuseRequest("Choose a positive step that fits the slider and changes its value.");
        }
    }
    std::string reason;
    if (!m_Registry.RegisterKey(next, reason))
        return RefuseRequest(reason);
    // Old proposals must not silently use the new snapping rules.
    auto& token = control ? control->Token : m_Binding;
    token = GUID::Generate().ToCompactString();
    return {{"keyId", id}, {"bindingId", token}, {"editorCustomized", !revert},
            {"label", next.Label}, {"step", next.Step}};
}

nlohmann::json LiveTuningController::List(std::string_view category, const nlohmann::json& request)
{
    std::string target;
    if (request.contains("targetEntityId"))
    {
        auto* world = m_World.Resolve();
        ECS::EntityHandle entity;
        std::string error;
        if (!Editor::ReadEntityJson(request.at("targetEntityId"), "targetEntityId", entity, error))
            return Editor::RefuseRequest(error);
        if (!Playing() || !world || !world->IsValid(entity) || !m_Undo)
            return Editor::RefuseRequest("Start Play and choose an entity in this scene.");
        if (!m_Gesture.empty() && (m_Controls.empty() || m_Controls.front().Field.Entity != entity))
            return Editor::RefuseRequest("Finish the current gesture before inspecting another object.");
        target = entity.ToString();
        BindFields(*world, entity);
    }
    auto keys = m_Registry.ToJson(category);
    if (!target.empty())
        std::erase_if(keys.get_ref<nlohmann::json::array_t&>(), [&](const auto& key) {
            return key.at("targetEntityId") != target;
        });
    for (auto& key : keys)
    {
        const auto& id = key.at("keyId").get_ref<const std::string&>();
        if (id == kLens)
        {
            key["bindingId"] = m_Binding;
            key["sceneEntityId"] = m_SceneId;
            key["viewId"] = m_Frame.ViewId;
            key["effectiveValue"] = m_Degrees;
        }
        else if (const auto* control = FindControl(id))
        {
            key["bindingId"] = control->Token;
            key["sceneEntityId"] = control->Field.SceneId;
            key["effectiveValue"] = control->Value;
        }
    }
    nlohmann::json result{{"keys", std::move(keys)}, {"projectSessionEpoch", m_Session.Epoch()},
                           {"expectedDocumentRevision", m_Session.Pointers().DocumentRevision}, {"status", m_Status}};
    if (!m_ProjectError.empty())
        result["projectControlsError"] = m_ProjectError;
    return result;
}
} // namespace GameEngine::CreatorSession
