#include "Panels/SettingsPanel.h"

#include "Assets/AssetRegistry.h"
#include "Core/Engine.h"
#include "EditorContext.h"
#include "Gameplay/GameplayTagMessages.h"
#include "Logger/Logger.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "UI/AssetField.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/CollapsibleInfoCard.h"
#include "UI/Controls/Label.h"
#include "UI/GameplayTagAppearance.h"
#include "UI/UIEvents.h"

namespace GameEngine
{
void SettingsPanel::AppendComponentTagSettings(UIElement& container)
{
    auto heading = std::make_unique<Label>();
    heading->SetText("Component Tags");
    heading->AddClass("settings-section-header");
    container.AddChild(std::move(heading));

    const auto& appearances = GameplayTagStyles::All();
    std::map<std::string, GameplayTagAppearance> componentTags = appearances;
    if (m_EditorContext && m_EditorContext->World)
        for (const auto& [id, name] : GameplayTagMessages::ForWorld(*m_EditorContext->World).Registry().Names())
            componentTags.try_emplace(name);

    container.AddChild(std::make_unique<EditorUI::CollapsibleInfoCard>(componentTags.empty()
        ? "Add a gameplay tag to an entity in the Inspector to customize it here."
        : "Choose a pill color or a texture icon for an entity tag. Its appearance is shared throughout this project."));
    const auto project = EngineCore::GetInstance().GetWorkspaceRoot();
    for (const auto& [name, appearance] : componentTags)
    {
        auto row = std::make_unique<UIElement>();
        row->AddClass("settings-row");
        auto caption = std::make_unique<Label>();
        caption->SetText(name);
        caption->SetTooltip(name);
        caption->AddClass("settings-row-label");
        row->AddChild(std::move(caption));

        auto save = [this, name = name, project](GameplayTagAppearance value) {
            PostAction([this, name, project, value] {
                if (project != EngineCore::GetInstance().GetWorkspaceRoot())
                    return;
                if (!GameplayTagStyles::Save(name, value))
                {
                    Logger::Log::Error("Could not save component tag appearance for {}", name);
                    return;
                }
                ShowCategoryContent(SettingsCategory::Tags);
            });
        };
        auto swatch = std::make_unique<UIElement>();
        InspectorUI::StyleColorSwatch(swatch.get(), appearance.Color.value_or(0xFF304158u));
        swatch->SetTooltip("Choose pill color for " + name);
        swatch->RegisterEventHandler(kEventMouseDown, [this, appearance = appearance, save](UIEvent& event) {
            if (event.Button != 0)
                return;
            event.Stop();
            OpenColorPicker(appearance.Color.value_or(0xFF304158u), [appearance, save](uint32_t color) mutable {
                appearance.Color = color;
                save(appearance);
            }, [] {});
        });
        row->AddChild(std::move(swatch));

        auto icon = std::make_unique<AssetField>();
        icon->AddClass("settings-row-field");
        icon->AddClass("component-tag-icon-field");
        icon->SetEmptyText("Choose icon…");
        if (m_EditorContext)
            icon->SetThumbnailProvider(m_EditorContext->Thumbnails);
        icon->SetAcceptedTypes({AssetType::Texture});
        icon->SetAssetRegistry(&EngineCore::GetInstance().GetAssetManager().GetRegistry());
        icon->SetTooltip("Choose a texture for the " + name + " icon");
        icon->SetValue(appearance.Icon);
        icon->SetOnValueChanged([appearance = appearance, save](const GUID& guid) mutable {
            appearance.Icon = guid;
            save(appearance);
        });
        row->AddChild(std::move(icon));

        if (appearance.Color || !appearance.Icon.IsNull())
        {
            auto reset = std::make_unique<Button>();
            reset->SetText("Reset");
            reset->AddClass("small");
            reset->SetTooltip("Restore the default color and icon for " + name);
            reset->RegisterEventHandler(kEventButtonClick, [save](UIEvent&) { save({}); });
            row->AddChild(std::move(reset));
        }
        container.AddChild(std::move(row));
    }
}
}
