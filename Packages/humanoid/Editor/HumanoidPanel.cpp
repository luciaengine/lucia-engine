#include "HumanoidPanel.h"
#include "StarterRig.h"

#include "Assets/AssetManager.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Core/Engine.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/Shell.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"

#include <algorithm>
#include <filesystem>

namespace GameEngine::Humanoid
{
namespace
{
using Json = nlohmann::json;

std::string Name(const Json& item, const std::string& fallback)
{
    return item.contains("name") && item["name"].is_string() ? item["name"].get<std::string>() : fallback;
}

void Caption(UIElement& fields, const std::string& text, bool heading = false)
{
    auto label = std::make_unique<Label>();
    label->SetText(text);
    label->AddClass(heading ? "humanoid-heading" : "humanoid-info");
    fields.AddChild(std::move(label));
}

void Control(UIElement& fields, const std::string& name, float current, std::function<void(float)> change)
{
    Caption(fields, name);
    auto slider = std::make_unique<Slider>();
    slider->AddClass("humanoid-slider");
    slider->SetMin(std::min(0.f, current));
    slider->SetMax(std::max(1.f, current));
    slider->SetShowValueBubble(true);
    slider->SetValueWithoutNotify(current);
    slider->SetOnValueChanged(std::move(change));
    fields.AddChild(std::move(slider));
}
}

HumanoidPanel::HumanoidPanel()
    : AssetBoundDockPanel("Humanoid", "humanoid", kLayout, kStyle), m_Document(MakeStarterRig())
{
}

void HumanoidPanel::OnLayoutBound()
{
    if (auto* button = FindById<Button>("NewCharacter"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            m_Document = MakeStarterRig();
            m_Name = "Starter";
            Refresh();
        });
    if (auto* button = FindById<Button>("OpenCharacter"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Open(); });
    if (auto* button = FindById<Button>("SaveCharacter"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Save(); });
    Refresh();
}

void HumanoidPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void HumanoidPanel::Status(const std::string& message)
{
    if (auto* label = FindById<Label>("CharacterStatus"_sid).Get())
        label->SetText(message);
}

void HumanoidPanel::Open()
{
    const auto path = Platform::SelectFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Character", "*.glb");
    if (path.empty())
        return;
    std::string bytes, error;
    if (!ReadFileTextShared(path, bytes))
        return Status("Could not read the file. Check its location and permissions.");
    if (!m_Document.Open(bytes, error))
        return Status(error);
    m_Name = PathToUtf8(path.stem());
    Refresh();
}

void HumanoidPanel::Save()
{
    auto& engine = EngineCore::GetInstance();
    const auto& root = engine.GetResolvedAssetRoot();
    auto path = Platform::SaveFile(root, "Character", "*.glb");
    if (path.empty())
        return;
    if (!path.has_extension())
        path += ".glb";
    if (LowerCaseExtension(path) != ".glb" || RelativePathUnderRoot(path, root).empty())
        return Status("Choose a .glb file inside the project's Assets folder.");
    const auto bytes = m_Document.Encode();
    if (bytes.empty() || !FileSystem::ReplaceFileContents(path, bytes))
        return Status("Could not save the character. Check disk space and folder permissions.");
    m_Name = PathToUtf8(path.stem());
    if (auto* label = FindById<Label>("CharacterName"_sid).Get())
        label->SetText(m_Name);
    if (!engine.GetAssetManager().GetRegistry().RegisterAsset(path))
        return Status("Saved the file. Check the asset database for import errors.");
    Status("Saved " + PathToUtf8(path.filename()) + ". Drag it from Assets into a scene.");
}

void HumanoidPanel::Refresh()
{
    if (auto* label = FindById<Label>("CharacterName"_sid).Get())
        label->SetText(m_Name);
    auto* fields = FindById<UIElement>("CharacterFields"_sid).Get();
    if (!fields)
        return;
    fields->RemoveAllChildren();
    Status("Save to Assets, then drag the model into a scene.");
    AddMorphs(*fields);
    AddMaterials(*fields);
    const auto& model = m_Document.Model;
    if (model.contains("animations"))
    {
        Caption(*fields, "Animation clips", true);
        for (const auto& clip : model["animations"])
            Caption(*fields, Name(clip, "Unnamed clip"));
    }
}

void HumanoidPanel::AddMorphs(UIElement& fields)
{
    Caption(fields, "Body and face", true);
    auto& model = m_Document.Model;
    auto& meshes = model["meshes"];
    bool found = false;
    for (size_t index = 0; index < meshes.size(); ++index)
    {
        const auto& mesh = meshes[index];
        if (!mesh.contains("primitives") || mesh["primitives"].empty())
            continue;
        const auto& primitive = mesh["primitives"].front();
        if (!primitive.contains("targets"))
            continue;
        const size_t count = primitive["targets"].size();
        const auto* names = mesh.contains("extras") && mesh["extras"].contains("targetNames")
            ? &mesh["extras"]["targetNames"] : nullptr;
        for (size_t i = 0; i < count && i < Components::MorphTargetWeights::kMaxWeights; ++i)
        {
            found = true;
            const auto target = names && names->is_array() && i < names->size() && (*names)[i].is_string()
                ? (*names)[i].get<std::string>() : "Target " + std::to_string(i + 1);
            const float value = mesh.contains("weights") && mesh["weights"].is_array() &&
                i < mesh["weights"].size() && mesh["weights"][i].is_number() ? mesh["weights"][i].get<float>() : 0.f;
            Control(fields, Name(mesh, "Mesh " + std::to_string(index + 1)) + " / " + target, value,
                    [this, index, i, count](float weight) {
                        auto& weights = m_Document.Model["meshes"][index]["weights"];
                        if (!weights.is_array())
                            weights = std::vector<float>(count, 0.f);
                        weights[i] = weight;
                    });
        }
    }
    if (!found)
        Caption(fields, "This model has no shape keys. Export morph targets to edit its shape.");
}

void HumanoidPanel::AddMaterials(UIElement& fields)
{
    auto& model = m_Document.Model;
    if (!model.contains("materials") || !model["materials"].is_array())
        return;
    auto& materials = model["materials"];
    for (size_t index = 0; index < materials.size(); ++index)
    {
        const auto& material = materials[index];
        if (!material.is_object())
            continue;
        Caption(fields, Name(material, "Material " + std::to_string(index + 1)) + " · Linear tint", true);
        const auto pbr = material.value("pbrMetallicRoughness", Json::object());
        if (!pbr.is_object())
            continue;
        const auto color = pbr.value("baseColorFactor", Json::array({1, 1, 1, 1}));
        if (!color.is_array() || color.size() != 4)
            continue;
        constexpr const char* kChannels[] = {"Red", "Green", "Blue"};
        for (size_t i = 0; i < 3; ++i)
        {
            if (!color[i].is_number())
                continue;
            Control(fields, kChannels[i], color[i].get<float>(), [this, index, i](float value) {
                auto& tint = m_Document.Model["materials"][index]["pbrMetallicRoughness"]["baseColorFactor"];
                if (tint.is_null())
                    tint = {1, 1, 1, 1};
                tint[i] = value;
            });
        }
    }
}
}
