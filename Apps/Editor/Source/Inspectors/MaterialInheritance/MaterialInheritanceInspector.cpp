#include "FileSystem/SharedFileRead.h"
#include "Assets/AssetCreation.h"
#include "Assets/AssetManager.h"
#include "Assets/MaterialAsset.h"
#include "Core/Engine.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Inspectors/MaterialInspectorSections.h"
#include "Rendering/Materials/UserKeyword.h"
#include "Types/PathUtils.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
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
    constexpr std::string_view kIds[] = {"CreateChildMaterial", "MaterialOverrideRows", "MaterialSwitchName", "AddMaterialSwitch"};
    auto layout = ControlLayoutLoader::Load("UI/inspectors/MaterialInheritance/MaterialInheritance.uxml", kIds);
    if (!layout)
        return;
    auto* create = layout->FindById<Button>(HashStringId(kIds[0])).Get();
    auto* content = layout->FindById(HashStringId(kIds[1]));
    auto* nameField = layout->FindById<TextField>(HashStringId(kIds[2])).Get();
    auto* addSwitch = layout->FindById<Button>(HashStringId(kIds[3])).Get();
    if (!create || !content || !nameField || !addSwitch)
        return;
    section->GetContentContainer()->AddChild(std::move(layout));
    root->AddChild(std::move(section));
    create->SetOnClick([path, undo, select](UIEvent&) {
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
        const auto effective = SerializeMaterialDocument(material.GetDocument());
        std::vector<Dropdown::Option> choices{{"", "Choose a value or texture"}};
        for (const char* group : {"properties", "textures"})
        {
            if (!effective.contains(group))
                continue;
            for (const auto& entry : effective.at(group).items())
            {
                if (local.contains(group) && local.at(group).contains(entry.key()))
                    continue;
                choices.push_back({std::string(group) + ':' + entry.key(), entry.key()});
            }
        }
        if (choices.size() > 1)
        {
            auto* picker = InspectorUI::AddDropdownRow(content, "Override", choices, 0,
                "Keep this value when the parent material changes.");
            picker->SetOnValueChanged([&material, change](const std::string& value) {
                const auto separator = value.find(':');
                if (separator == std::string::npos)
                    return;
                const auto group = value.substr(0, separator);
                const auto name = value.substr(separator + 1);
                const auto current = SerializeMaterialDocument(material.GetDocument());
                if (current.contains(group) && current.at(group).contains(name))
                    change([&](nlohmann::json& source) { source[group][name] = current.at(group).at(name); });
            });
        }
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
    addSwitch->SetOnClick([change, content, nameField](UIEvent&) {
        const auto keyword = Rendering::SanitizeUserKeyword(nameField->GetValue());
        if (!keyword)
        {
            AddMaterialWarning(content, "Enter a shader keyword name.");
            return;
        }
        change([&](nlohmann::json& local) { local["staticSwitches"][*keyword] = true; });
    });
}
}
