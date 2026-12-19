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
#include "Inspectors/InspectorDragHelpers.h"
#include "UI/InspectorSection.h"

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

UIElement& Section(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    auto* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void Caption(UIElement& fields, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->SetText(text);
    label->AddClass("humanoid-info");
    fields.AddChild(std::move(label));
}

void Control(UIElement& fields, const std::string& name, float current, std::function<void(float)> change)
{
    auto row = InspectorDrag::AddFloatSliderRow(&fields, name, current, std::min(0.f, current),
                                               std::max(1.f, current), change, change, name.c_str());
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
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
    {
        path += ".glb";
        std::error_code error;
        if (std::filesystem::exists(path, error) || error)
            return Status("Choose the full .glb filename to confirm replacement.");
    }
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
    AddMorphs(Section(*fields, "Body and face"));
    AddMaterials(*fields);
    const auto& model = m_Document.Model;
    if (model.contains("animations"))
    {
        auto& clips = Section(*fields, "Animation clips");
        for (const auto& clip : model["animations"])
            Caption(clips, Name(clip, "Unnamed clip"));
    }
}

void HumanoidPanel::AddMorphs(UIElement& fields)
{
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
        auto& section = Section(fields, Name(material, "Material " + std::to_string(index + 1)));
        const auto pbr = material.value("pbrMetallicRoughness", Json::object());
        if (!pbr.is_object())
            continue;
        const float roughness = pbr.contains("roughnessFactor") && pbr["roughnessFactor"].is_number()
            ? pbr["roughnessFactor"].get<float>() : 1.f;
        Control(section, "Roughness", roughness, [this, index](float value) {
            m_Document.Model["materials"][index]["pbrMetallicRoughness"]["roughnessFactor"] = value;
        });
        const auto color = pbr.value("baseColorFactor", Json::array({1, 1, 1, 1}));
        if (!color.is_array() || color.size() != 4)
            continue;
        constexpr const char* kChannels[] = {"Red", "Green", "Blue"};
        for (size_t i = 0; i < 3; ++i)
        {
            if (!color[i].is_number())
                continue;
            Control(section, kChannels[i], color[i].get<float>(), [this, index, i](float value) {
                auto& tint = m_Document.Model["materials"][index]["pbrMetallicRoughness"]["baseColorFactor"];
                if (tint.is_null())
                    tint = {1, 1, 1, 1};
                tint[i] = value;
            });
        }
    }
}
}
