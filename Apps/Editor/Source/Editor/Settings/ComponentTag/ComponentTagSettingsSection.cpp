#include "Panels/SettingsPanel.h"

#include "ComponentTagRename.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "FileSystem/ScopedFileLock.h"
#include "Panels/ConfirmActionModal.h"
#include "PlayMode/PlayModeManager.h"
#include "UI/UIManager.h"
#include "UI/ControlLayoutLoader.h"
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
#include "UI/Controls/Toggle.h"
#include "UI/GameplayTagAppearance.h"
#include "UI/UIEvents.h"

namespace GameEngine
{
void SettingsPanel::AppendComponentTagSettings(UIElement& container)
{
    auto* section = Editor::ControlLayoutLoader::Mount(container, "UI/controls/ComponentTagSettings/ComponentTagSettings.uxml");
    if (!section)
        return;
    auto* displayToggle = dynamic_cast<Toggle*>(section->FindById("component-tag-icons-only"_sid));
    auto* addButton = dynamic_cast<Button*>(section->FindById("add-component-tag"_sid));
    auto* newTag = dynamic_cast<TextField*>(section->FindById("new-component-tag"_sid));
    auto* addStatus = dynamic_cast<Label*>(section->FindById("component-tag-add-status"_sid));
    if (!displayToggle || !addButton || !newTag || !addStatus)
        return;

    auto componentTags = GameplayTagStyles::All();
    if (m_EditorContext && m_EditorContext->World)
        for (const auto& [id, name] : GameplayTagMessages::ForWorld(*m_EditorContext->World).Registry().Names())
            componentTags.GetOrInsert(name);

    const auto project = EngineCore::GetInstance().GetWorkspaceRoot();

    displayToggle->SetTooltip("Show icons or numbers on tag pills in the Inspector and Hierarchy.");
    displayToggle->SetChecked(GameplayTagStyles::IconsOnly());
    displayToggle->SetEnabled(!project.empty());
    const auto toggle = MakeWeakRef(displayToggle);
    displayToggle->SetOnValueChanged([toggle, project](const bool& enabled) {
        if (project != EngineCore::GetInstance().GetWorkspaceRoot() || !GameplayTagStyles::SaveIconsOnly(enabled))
            if (auto* control = toggle.Get())
                control->SetValueWithoutNotify(GameplayTagStyles::IconsOnly());
    });
    newTag->SetPlaceholder("New component tag");


    newTag->SetEnabled(!project.empty());
    const auto field = MakeWeakRef(newTag);

    const auto feedback = MakeWeakRef(addStatus);
    newTag->SetOnValueChanging([feedback](const std::string&) {
        if (auto* message = feedback.Get())
            message->AddClass("hidden");
    });

    const auto add = [this, field, feedback, project] {
        auto* input = field.Get();
        if (!input || project.empty() || project != EngineCore::GetInstance().GetWorkspaceRoot())
            return;
        const auto name = TrimWhitespace(input->GetValue());
        PostSafeAction([this, name, project, feedback] {
            auto* message = feedback.Get();
            if (!message || project != EngineCore::GetInstance().GetWorkspaceRoot())
                return;
            if (!Components::GameplayTags::IsValidName(name) || name.size() >= sizeof(Components::GameplayTags::Names))
                message->SetText("Enter a valid dotted tag name.");
            else
            {
                auto* world = m_EditorContext ? m_EditorContext->World : nullptr;
                if (GameplayTagStyles::All().Contains(name) ||
                    (world && GameplayTagMessages::ForWorld(*world).Registry().Names().Find(HashStringId(name))))
                    message->SetText("This component tag already exists.");
                else if (GameplayTagStyles::Save(name, {.Color = {}, .Icon = {}, .IsDefined = true}))
                {
                    ShowCategoryContent(SettingsCategory::Tags);
                    if (auto* status = dynamic_cast<Label*>(FindById("component-tag-add-status"_sid)))
                    {
                        status->SetText("Component tag added");
                        status->AddClass("component-tag-added");
                        status->RemoveClass("hidden");
                    }
                    return;
                }
                else
                    message->SetText("Could not save the component tag.");
            }
            message->RemoveClass("component-tag-added");
            message->RemoveClass("hidden");
        });
    };
    newTag->SetOnEnter(add);
    addButton->SetTooltip("Add component tag");




    addButton->SetEnabled(!project.empty());
    addButton->RegisterEventHandler(kEventButtonClick, [add](UIEvent&) { add(); });
    for (const auto& [name, appearance] : componentTags)
    {
        auto* row = Editor::ControlLayoutLoader::Mount(container, "UI/controls/ComponentTagSettings/ComponentTagRow.uxml");
        if (!row)
            continue;
        auto* caption = dynamic_cast<Label*>(row->FindById("caption"_sid));
        auto* swatch = row->FindById("swatch"_sid);
        auto* icon = dynamic_cast<AssetField*>(row->FindById("icon"_sid));
        auto* reset = dynamic_cast<Button*>(row->FindById("reset"_sid));
        auto* remove = dynamic_cast<Button*>(row->FindById("remove"_sid));
        if (!caption || !swatch || !icon || !reset || !remove)
            continue;
        caption->SetText(name);
        caption->SetTooltip("Click to rename " + name);

        caption->RegisterEventHandler(kEventMouseDown, [this, label = caption, name](UIEvent& event) {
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
                    PostSafeAction([this, name, value] { ConfirmComponentTagNameEdit(name, value); });
                });
        });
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

        InspectorUI::StyleColorSwatch(swatch, appearance.Color.value_or(0xFF304158u));
        swatch->SetTooltip("Choose pill color for " + name);
        const auto chip = MakeWeakRef(swatch);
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





        icon->SetEmptyText("Choose icon…");
        if (m_EditorContext)
            icon->SetThumbnailProvider(m_EditorContext->Thumbnails);
        icon->SetAcceptedTypes({AssetType::Texture});
        icon->SetShowNoneInPicker(true);
        icon->SetAssetRegistry(&EngineCore::GetInstance().GetAssetManager().GetRegistry());
        icon->SetTooltip("Choose a texture for the " + name + " icon");
        icon->SetValue(appearance.Icon);
        icon->SetOnValueChanged([appearance = appearance, save](const GUID& guid) mutable {
            appearance.Icon = guid;
            save(appearance);
        });


        if (appearance.Color || !appearance.Icon.IsNull())
        {
            reset->RemoveClass("hidden");
            reset->SetTooltip("Restore the default color and icon for " + name);
            reset->RegisterEventHandler(kEventButtonClick, [save, defined = appearance.IsDefined](UIEvent&) {
                save({.Color = {}, .Icon = {}, .IsDefined = defined});
            });

        }





        remove->SetTooltip("Delete component tag " + name);
        remove->SetEnabled(!project.empty());
        remove->RegisterEventHandler(kEventButtonClick, [this, name = name](UIEvent&) {
            PostSafeAction([this, name] { ConfirmComponentTagNameEdit(name, {}); });
        });


    }
}

void SettingsPanel::ConfirmComponentTagNameEdit(std::string from, std::string to)
{
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto* world = m_EditorContext ? m_EditorContext->World : nullptr;
    if (!root || !world)
        return;

    auto* modal = ConfirmActionModal::FindOrCreate(*root, "component-tag-rename-confirm");
    if (!modal)
        return;
    const bool deleting = to.empty();
    const std::string action = deleting ? "Delete" : "Rename";
    const auto showError = [modal, action](const std::string& error) {
        modal->SetOnConfirm({});
        modal->ShowNotice({"Could Not " + action + " Tag", error, {}, {}, "OK"});
    };
    const auto editing = [this] {
        return m_EditorContext && (!m_EditorContext->PlayMode ||
            m_EditorContext->PlayMode->GetState() == Editor::PlayModeState::Edit);
    };
    if (!editing())
    {
        showError("Stop Play Mode before editing a project tag name.");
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
    const auto prompt = deleting ? "Delete " + from + " from this project?"
                                 : "Rename " + from + " to " + to + " in this project?";
    auto message = prompt + "\n" + std::to_string(files.size()) + " saved scene or prefab files will change.";
    if (deleting)
    {
        constexpr size_t previewLimit = 4;
        for (const auto& file : std::span(files).first(std::min(files.size(), previewLimit)))
        {
            auto name = file.Path.filename().string();
            constexpr size_t maxNameLength = 100;
            if (name.size() > maxNameLength)
                name = name.substr(0, maxNameLength) + "...";
            message += "\n" + name;
        }
        if (files.size() > previewLimit)
            message += "\n" + std::to_string(files.size() - previewLimit) + " more files";
    }
    modal->SetOnConfirm([handle, modal, project, assets, worldId, epoch, action, from = std::move(from),
                         to = std::move(to), files = std::move(files)] {
        if (!handle.Get())
            return;
        handle.Get()->PostSafeAction([handle, modal, project, assets, worldId, epoch, action, from, to, planned = files] {
            auto* panel = static_cast<SettingsPanel*>(handle.Get());
            if (!panel)
                return;
            const auto fail = [modal, action](const std::string& reason) {
                modal->SetOnConfirm({});
                modal->ShowNotice({"Could Not " + action + " Tag", reason, {}, {}, "OK"});
            };
            auto* context = panel->m_EditorContext;
            auto* scene = ECS::World::FindLiveWorld(worldId);
            if (project != EngineCore::GetInstance().GetWorkspaceRoot() || !scene ||
                scene->GetEntityHandleEpoch() != epoch || !context || context->World != scene ||
                (context->PlayMode && context->PlayMode->GetState() != Editor::PlayModeState::Edit))
            {
                fail("The open project or scene changed. Try the action again.");
                return;
            }

            const FileSystem::ScopedFileLock renameLock(project / ".Editor" / "ComponentTagRename.lock",
                FileSystem::ScopedFileLock::Mode::Exclusive, false);
            if (!renameLock.IsLocked())
                return fail("Could not lock the project to update the tag. " + renameLock.FailureReason());

            std::string error;
            std::vector<Editor::ComponentTagFileEdit> files;
            if (!Editor::PlanComponentTagFileEdits(assets, from, to, files, error))
                return fail(error);
            if (files != planned)
                return fail("The affected files changed. Try the action again to refresh the preview.");

            using Tags = Components::GameplayTags;
            std::vector<std::pair<ECS::EntityHandle, Tags>> changed;
            bool valid = true;
            scene->Query<ECS::Read<Tags>>().IncludeDisabled().Each([&](ECS::EntityHandle entity, const Tags& before) {
                if (before.Contains(to, true))
                    valid = false;
                if (!before.Contains(from, true))
                    return;
                Tags after = before;
                if (Editor::EditComponentTagName(after, from, to))
                    changed.emplace_back(entity, after);
                else
                    valid = false;
            });
            if (!valid)
                return fail("The new name already exists in the open scene, or an entity cannot fit it.");
            if (files.empty() && changed.empty() && !GameplayTagStyles::All().Contains(from))
                return fail("This name is a tag namespace. Select one of the assigned tags below it.");
            if (!Editor::ApplyComponentTagFileEdits(files, false, error))
                return fail(error);
            if (!GameplayTagStyles::ChangeName(from, to))
            {
                if (!Editor::ApplyComponentTagFileEdits(files, true, error))
                    return fail(error);
                return fail("Could not update the saved tag definition or appearance.");
            }

            auto& registry = GameplayTagMessages::ForWorld(*scene).Registry();
            if (!to.empty())
                registry.Register(to);
            registry.ForgetRetiredName(from);
            for (const auto& [entity, tags] : changed)
                scene->AddComponentImmediate(entity, tags);
            if (context->ChangeNotifications)
                for (const auto& change : changed)
                    context->ChangeNotifications->NotifyComponentChange<Tags>(scene, change.first, Editor::EditChangeKind::Commit);
            panel->ShowCategoryContent(SettingsCategory::Tags);
        });
    });
    modal->Show(action + " Component Tag", message, action);
}
}
