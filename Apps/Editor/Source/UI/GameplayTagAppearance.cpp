#include "UI/StyleProperties.h"
#include "UI/GameplayTagAppearance.h"

#include "Assets/AssetRegistry.h"
#include "Components/GameplayTags.h"
#include "Core/Engine.h"
#include "Editor/Settings/SettingsStore.h"
#include "UI/UIElement.h"

namespace GameEngine
{
namespace
{
constexpr auto kSettingsKey = "componentTagAppearance";
std::filesystem::path loadedProject;
std::map<std::string, GameplayTagAppearance> styles;
uint64_t revision = 0;

void ReadStyles(const Editor::SettingsStore& store)
{
    styles.clear();
    auto entries = store.Json().find(kSettingsKey);
    if (entries == store.Json().end() || !entries->is_object())
        return;
    for (const auto& [name, data] : entries->items())
    {
        if (!Components::GameplayTags::IsValidName(name) || !data.is_object())
            continue;
        auto& style = styles[name];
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
        styles.clear();
        if (!project.empty())
        {
            auto store = Editor::OpenProjectSettings(project);
            if (store.Load())
                ReadStyles(store);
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

bool GameplayTagStyles::Save(const std::string& name, const GameplayTagAppearance& appearance)
{
    All();
    if (loadedProject.empty() || !Components::GameplayTags::IsValidName(name))
        return false;
    auto store = Editor::OpenProjectSettings(loadedProject);
    if (!store.Load())
        return false;
    auto& entries = store.Json()[kSettingsKey];
    if (entries.is_null())
        entries = nlohmann::json::object();
    if (!entries.is_object())
        return false;
    if (appearance.Color || !appearance.Icon.IsNull())
    {
        auto data = nlohmann::json::object();
        if (appearance.Color)
            data["color"] = *appearance.Color;
        if (!appearance.Icon.IsNull())
            data["icon"] = appearance.Icon.ToString();
        entries[name] = std::move(data);
    }
    else
        entries.erase(name);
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
