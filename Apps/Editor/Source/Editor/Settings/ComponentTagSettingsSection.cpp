#include "Panels/SettingsPanel.h"

#include "ComponentTagRename.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "FileSystem/ScopedFileLock.h"
#include "Panels/ConfirmActionModal.h"
#include "PlayMode/PlayModeManager.h"
#include "UI/UIManager.h"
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
        caption->SetTooltip("Click to rename " + name);
        caption->AddClass("component-tag-name");
        caption->RegisterEventHandler(kEventMouseDown, [this, label = caption.get(), name](UIEvent& event) {
            if (event.Button != 0)
                return;
            event.Stop();
            m_ComponentTagRename.Begin(label, nullptr, name, "component-tag-rename-field",
                [](const std::string& value) {
                    return Components::GameplayTags::IsValidName(value) &&
                           value.size() < sizeof(Components::GameplayTags::Names)
                        ? std::string{} : std::string("Enter a valid dotted tag name.");
                },
                [this, name](const std::string& value) {
                    PostSafeAction([this, name, value] { ConfirmComponentTagRename(name, value); });
                });
        });
        auto nameColumn = std::make_unique<UIElement>();
        nameColumn->AddClass("settings-row-label");
        nameColumn->AddClass("component-tag-name-column");
        nameColumn->AddChild(std::move(caption));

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
        const auto chip = MakeWeakRef(swatch.get());
        swatch->RegisterEventHandler(kEventMouseDown, [this, chip, name = name, project, appearance = appearance, save](UIEvent& event) {
            if (event.Button != 0)
                return;
            event.Stop();
            const auto originalColor = appearance.Color.value_or(0xFF304158u);
            const auto clear = [name, project] {
                if (project == EngineCore::GetInstance().GetWorkspaceRoot())
                    GameplayTagStyles::PreviewColor(name, std::nullopt);
            };
            m_PageColorPickers.AddCloseAction(clear);
            OpenColorPicker(originalColor, [appearance, save, clear](uint32_t color) mutable {
                appearance.Color = color;
                clear();
                save(appearance);
            }, [chip, originalColor, clear] {
                clear();
                InspectorUI::StyleColorSwatch(chip.Get(), originalColor);
            }, [chip, name, project](uint32_t color) {
                if (project != EngineCore::GetInstance().GetWorkspaceRoot())
                    return;
                InspectorUI::StyleColorSwatch(chip.Get(), color);
                GameplayTagStyles::PreviewColor(name, color);
            });
        });
        row->AddChild(std::move(swatch));
        row->AddChild(std::move(nameColumn));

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

void SettingsPanel::ConfirmComponentTagRename(std::string from, std::string to)
{
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto* world = m_EditorContext ? m_EditorContext->World : nullptr;
    if (!root || !world)
        return;

    constexpr auto modalId = "component-tag-rename-confirm"_sid;
    auto* modal = dynamic_cast<ConfirmActionModal*>(root->FindById(modalId));
    if (!modal)
    {
        auto child = std::make_unique<ConfirmActionModal>();
        child->SetId("component-tag-rename-confirm");
        modal = child.get();
        root->AddChild(std::move(child));
    }
    const auto showError = [modal](const std::string& error) {
        modal->SetOnConfirm({});
        modal->ShowNotice({"Could Not Rename Tag", error, {}, {}, "OK"});
    };
    const auto editing = [this] {
        return m_EditorContext && (!m_EditorContext->PlayMode ||
            m_EditorContext->PlayMode->GetState() == Editor::PlayModeState::Edit);
    };
    if (!editing())
    {
        showError("Stop Play Mode before renaming a project tag.");
        return;
    }

    auto& engine = EngineCore::GetInstance();
    const auto project = engine.GetWorkspaceRoot();
    const auto assets = engine.GetResolvedAssetRoot();
    std::string error;
    std::vector<Editor::ComponentTagFileEdit> files;
    if (!Editor::PlanComponentTagFileEdits(assets, from, to, files, error))
    {
        showError(error);
        return;
    }
    const auto handle = MakeWeakRef(this);
    const auto worldId = world->GetWorldId();
    const auto epoch = world->GetEntityHandleEpoch();
    const auto message = "Rename " + from + " to " + to + " in this project?\n" +
        std::to_string(files.size()) + " saved scene or prefab files will change.";
    modal->SetOnConfirm([handle, modal, project, assets, worldId, epoch, from = std::move(from),
                         to = std::move(to), files = std::move(files)] {
        if (!handle.Get())
            return;
        handle.Get()->PostSafeAction([handle, modal, project, assets, worldId, epoch, from, to, planned = files] {
            auto* panel = static_cast<SettingsPanel*>(handle.Get());
            if (!panel)
                return;
            const auto fail = [modal](const std::string& reason) {
                modal->SetOnConfirm({});
                modal->ShowNotice({"Could Not Rename Tag", reason, {}, {}, "OK"});
            };
            auto* context = panel->m_EditorContext;
            auto* scene = ECS::World::FindLiveWorld(worldId);
            if (project != EngineCore::GetInstance().GetWorkspaceRoot() || !scene ||
                scene->GetEntityHandleEpoch() != epoch || !context || context->World != scene ||
                (context->PlayMode && context->PlayMode->GetState() != Editor::PlayModeState::Edit))
            {
                fail("The open project or scene changed. Start the rename again.");
                return;
            }

            const FileSystem::ScopedFileLock renameLock(project / ".Editor" / "ComponentTagRename.lock",
                FileSystem::ScopedFileLock::Mode::Exclusive, false);
            if (!renameLock.IsLocked())
                return fail("Could not lock the project for renaming. " + renameLock.FailureReason());

            std::string error;
            std::vector<Editor::ComponentTagFileEdit> files;
            if (!Editor::PlanComponentTagFileEdits(assets, from, to, files, error))
                return fail(error);
            if (files != planned)
                return fail("The affected files changed. Start the rename again to refresh the preview.");

            using Tags = Components::GameplayTags;
            std::vector<std::pair<ECS::EntityHandle, Tags>> changed;
            bool valid = true;
            scene->Query<ECS::Read<Tags>>().IncludeDisabled().Each([&](ECS::EntityHandle entity, const Tags& before) {
                if (before.Contains(to, true))
                    valid = false;
                if (!before.Contains(from, true))
                    return;
                Tags after = before;
                if (Editor::RenameComponentTag(after, from, to))
                    changed.emplace_back(entity, after);
                else
                    valid = false;
            });
            if (!valid)
                return fail("The new name already exists in the open scene, or an entity cannot fit it.");
            if (files.empty() && changed.empty() && !GameplayTagStyles::All().contains(from))
                return fail("This name is a tag namespace. Rename one of the assigned tags below it.");
            if (!Editor::ApplyComponentTagFileEdits(files, false, error))
                return fail(error);
            if (!GameplayTagStyles::Rename(from, to))
            {
                if (!Editor::ApplyComponentTagFileEdits(files, true, error))
                    return fail(error);
                return fail("Could not move the tag appearance. Check whether the new name is already in Settings.");
            }

            auto& registry = GameplayTagMessages::ForWorld(*scene).Registry();
            registry.Register(to);
            registry.ForgetRetiredName(from);
            for (const auto& [entity, tags] : changed)
                scene->AddComponentImmediate(entity, tags);
            if (context->ChangeNotifications)
                for (const auto& [entity, tags] : changed)
                    context->ChangeNotifications->NotifyComponentChange<Tags>(scene, entity, Editor::EditChangeKind::Commit);
            panel->ShowCategoryContent(SettingsCategory::Tags);
        });
    });
    modal->Show("Rename Component Tag", message, "Rename");
}
}
