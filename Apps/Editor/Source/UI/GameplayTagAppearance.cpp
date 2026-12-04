#include "UI/StyleProperties.h"
#include "UI/GameplayTagAppearance.h"

#include "Assets/AssetRegistry.h"
#include "Components/GameplayTags.h"
#include "Core/Engine.h"
#include "Editor/Settings/SettingsStore.h"
#include "UI/UIElement.h"
#include "UI/Controls/Label.h"

namespace GameEngine
{
namespace
{
// SettingsStore merges top-level keys, so simultaneous edits to different tags need separate keys.
constexpr std::string_view kIconsOnlyKey = "componentTags.iconsOnly";
bool iconsOnly = false;
constexpr std::string_view kSettingsPrefix = "componentTagAppearance.";
std::filesystem::path loadedProject;
std::map<std::string, GameplayTagAppearance> styles;
uint64_t revision = 0;
std::map<std::string, uint32_t> previewColors;

void ReadStyles(const Editor::SettingsStore& store)
{
    styles.clear();
    for (const auto& [key, data] : store.Json().items())
    {
        if (!key.starts_with(kSettingsPrefix))
            continue;
        const auto name = key.substr(kSettingsPrefix.size());
        if (!Components::GameplayTags::IsValidName(name) || !data.is_object())
            continue;
        auto& style = styles[name];
        style.IsDefined = data.contains("defined") && data["defined"] == true;
        if (auto color = data.find("color"); color != data.end() && color->is_number_unsigned())
            style.Color = color->get<uint32_t>();
        if (auto icon = data.find("icon"); icon != data.end() && icon->is_string())
            style.Icon = GUID(icon->get<std::string>());
    }
}
}

const std::map<std::string, GameplayTagAppearance>& GameplayTagStyles::All()
{
    const auto& project = EngineCore::GetInstance().GetWorkspaceRoot();
    if (loadedProject != project)
    {
        loadedProject = project;
        previewColors.clear();
        iconsOnly = false;
        styles.clear();
        if (!project.empty())
        {
            auto store = Editor::OpenProjectSettings(project);
            if (store.Load())
            {
                ReadStyles(store);
                store.TryGetBool(kIconsOnlyKey, iconsOnly);
            }
        }
        ++revision;
    }
    return styles;
}

uint64_t GameplayTagStyles::Revision()
{
    All();
    return revision;
}

bool GameplayTagStyles::IconsOnly()
{
    All();
    return iconsOnly;
}

bool GameplayTagStyles::SaveIconsOnly(bool enabled)
{
    if (IconsOnly() == enabled)
        return true;
    if (loadedProject.empty())
        return false;
    auto store = Editor::OpenProjectSettings(loadedProject);
    if (!store.Load())
        return false;
    store.SetBool(kIconsOnlyKey, enabled);
    if (!store.Save())
        return false;
    iconsOnly = enabled;
    ++revision;
    return true;
}

void GameplayTagStyles::ApplyIconOnly(Label& pill, const std::string& name, size_t ordinal)
{
    pill.AddClass("gameplay-tag-icon-only");
    if (auto appearance = Find(name))
        appearance->Apply(pill, true);
    if (pill.HasClass("component-tag-custom-glyph"))
        return;

    pill.AddClass("gameplay-tag-icon-only-number");
    pill.SetText(std::to_string(ordinal));
}

std::optional<GameplayTagAppearance> GameplayTagStyles::Find(const std::string& name)
{
    const auto& saved = All();
    auto style = saved.find(name);
    if (auto preview = previewColors.find(name); preview != previewColors.end())
    {
        auto appearance = style == saved.end() ? GameplayTagAppearance{} : style->second;
        appearance.Color = preview->second;
        return appearance;
    }
    if (style != saved.end())
        return style->second;
    return std::nullopt;
}

void GameplayTagStyles::PreviewColor(const std::string& name, std::optional<uint32_t> color)
{
    All();
    if (color)
    {
        auto [it, inserted] = previewColors.try_emplace(name, *color);
        if (!inserted && it->second == *color)
            return;
        it->second = *color;
        ++revision;
    }
    else if (previewColors.erase(name))
        ++revision;
}

bool GameplayTagStyles::Save(const std::string& name, const GameplayTagAppearance& appearance)
{
    All();
    if (loadedProject.empty() || !Components::GameplayTags::IsValidName(name))
        return false;
    auto store = Editor::OpenProjectSettings(loadedProject);
    if (!store.Load())
        return false;
    const std::string key = std::string(kSettingsPrefix) + name;
    if (appearance.IsDefined || appearance.Color || !appearance.Icon.IsNull())
    {
        auto data = nlohmann::json::object();
        if (appearance.IsDefined)
            data["defined"] = true;
        if (appearance.Color)
            data["color"] = *appearance.Color;
        if (!appearance.Icon.IsNull())
            data["icon"] = appearance.Icon.ToString();
        store.SetJson(key, data);
    }
    else
        store.Remove(key);
    if (!store.Save())
        return false;
    ReadStyles(store);
    ++revision;
    return true;
}

bool GameplayTagStyles::ChangeName(const std::string& from, const std::string& to)
{
    All();
    auto store = Editor::OpenProjectSettings(loadedProject);
    if (loadedProject.empty() || !store.Load())
        return false;
    const auto oldKey = std::string(kSettingsPrefix) + from;
    const auto newKey = std::string(kSettingsPrefix) + to;
    if (!to.empty() && store.Contains(newKey))
        return false;
    if (!store.Contains(oldKey))
        return true;
    if (!to.empty())
    {
        const auto value = store.Json().at(oldKey);
        store.SetJson(newKey, value);
    }
    store.Remove(oldKey);
    if (!store.Save())
        return false;
    ReadStyles(store);
    ++revision;
    return true;
}

std::string GameplayTagAppearance::IconPath() const
{
    if (Icon.IsNull())
        return {};
    auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    AssetMetadata meta;
    if (assets && assets->GetRegistry().TryGetAssetMetadata(Icon, meta))
        return meta.Path.string();
    return {};
}

void GameplayTagAppearance::Apply(UIElement& pill, bool compact) const
{
    if (Color)
        pill.Style().Set(Style::BackgroundColor, *Color);
    const auto path = IconPath();
    if (!path.empty())
    {
        BackgroundImageSource source{};
        source.Kind = BackgroundImageSource::SourceKind::Path;
        source.Value = path;
        pill.AddClass(compact ? "component-tag-custom-glyph" : "component-tag-with-icon");
        pill.Style().Set(Style::BackgroundImage, source);
    }
}
}
