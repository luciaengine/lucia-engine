#include "AssetCore/SharedFileRead.h"
#include "Assets/AssetCreation.h"
#include "Assets/AssetManager.h"
#include "Assets/MaterialAsset.h"
#include "Core/Engine.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Inspectors/MaterialInspectorSections.h"
#include "Rendering/Materials/UserKeyword.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/TextField.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
void AddButton(UIElement* content, const std::string& label, std::function<void()> action)
{
    auto button = std::make_unique<Button>();
    button->AddClass("rp-single-line-button");
    button->SetText(label);
    button->RegisterEventHandler(kEventButtonClick, [action = std::move(action)](UIEvent&) { action(); });
    content->AddChild(std::move(button));
}
}

void AddMaterialInheritanceSection(UIElement* root, MaterialAsset& material, UndoRedoService* undo,
                                   std::function<void(const std::filesystem::path&)> select,
                                   std::function<bool(const std::string&)> save)
{
    const auto path = material.GetPath();
    if (!material.IsLoaded() || LowerCaseExtension(path) != ".material")
        return;
    const auto& chain = material.GetParentChain();
    auto section = MakeMaterialSection("Material Inheritance", !chain.empty());
    auto* content = section->GetContentContainer();
    root->AddChild(std::move(section));
    AddButton(content, "Create Child Material", [path, undo, select] {
        auto result = CreateAssetFile(path.parent_path(), PathToUtf8(path.stem()) + " Child", ".material",
            [path](const std::string& name) {
                return nlohmann::json{{"schemaVersion", 3}, {"materialName", name},
                                      {"parent", PathToUtf8(path.filename())}}.dump(2);
            }, "Create Child Material", undo, &EngineCore::GetInstance().GetAssetManager());
        if (select && !result.path.empty())
            select(result.path);
    });

    // Read the current source for each edit so multiple controls never write an earlier edit back.
    auto change = [path, save, content](const std::function<void(nlohmann::json&)>& modify) {
        std::string text;
        if (!ReadFileTextShared(path, text))
            return;
        auto local = nlohmann::json::parse(text, nullptr, false);
        if (!local.is_object())
            return;
        modify(local);
        const std::string updated = local.dump(2);
        MaterialAsset trial(GUID::Null(), path);
        if (!trial.LoadFromData({reinterpret_cast<const uint8*>(updated.data()), updated.size()}))
        {
            AddMaterialWarning(content, trial.GetErrors().empty() ? "Invalid material." : trial.GetErrors().front());
            return;
        }
        if (!save(updated))
            AddMaterialWarning(content, "Could not save the material.");
    };

    auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    if (!chain.empty())
    {
        InspectorUI::AddAssetFieldRow(content, "Parent", registry.GetAssetGUID(chain.front()), {AssetType::Material},
            &registry, [path, change, &registry](const GUID& guid) {
                AssetMetadata meta;
                if (!registry.TryGetAssetMetadata(guid, meta))
                    return;
                change([&](nlohmann::json& local) {
                    local["parent"] = PathToUtf8(meta.Path.lexically_relative(path.parent_path()));
                });
            });
        const auto& local = *material.GetAuthoredOverrides();
        for (const char* group : {"properties", "textures", "staticSwitches"})
        {
            auto overrides = local.find(group);
            if (overrides == local.end() || !overrides->is_object())
                continue;
            for (const auto& entry : overrides->items())
            {
                const auto name = entry.key();
                AddButton(content, "Inherit " + name, [change, group, name] {
                    change([&](nlohmann::json& source) { source[group].erase(name); });
                });
            }
        }
    }

    const auto& enabled = material.GetDocument().keywords;
    for (const std::string& name : material.GetStaticSwitchNames())
        InspectorDrag::AddToggleRow(content, name, std::find(enabled.begin(), enabled.end(), name) != enabled.end(),
            [change, name](bool value) {
                change([&](nlohmann::json& local) { local["staticSwitches"][name] = value; });
            });
    auto* name = InspectorUI::AddTextRow(content, "Static Switch Name", "");
    AddButton(content, "Add Static Switch", [change, content, name] {
        const auto keyword = Rendering::SanitizeUserKeyword(name->GetValue());
        if (!keyword)
        {
            AddMaterialWarning(content, "Enter a shader keyword name.");
            return;
        }
        change([&](nlohmann::json& local) { local["staticSwitches"][*keyword] = true; });
    });
}
}
