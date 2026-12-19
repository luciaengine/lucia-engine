#include "HumanoidPanel.h"
#include "StarterRig.h"

#include "Assets/AssetManager.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Core/Engine.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Mathematics/Quaternion.h"
#include "Platform/Shell.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/InspectorSection.h"

#include <algorithm>
#include <filesystem>
#include <format>

namespace GameEngine::Humanoid
{
namespace
{
using Json = nlohmann::json;
constexpr const char* kPages[] = {"Presets", "Body", "Face", "Eyes", "Hair", "Hands", "Feet",
                                  "Style", "Clothing", "Pose", "Dynamics", "Animation"};

std::string_view PageFor(std::string_view subject)
{
    const auto key = ToLowerAscii(subject);
    if (key.find("eye") != std::string::npos || key.find("blink") != std::string::npos)
        return "Eyes";
    if (key.find("hair") != std::string::npos || key == "crown" || key == "fringe")
        return "Hair";
    if (key.find("finger") != std::string::npos || key.find("hand") != std::string::npos ||
        key.find("thumb") != std::string::npos)
        return "Hands";
    if (key.find("foot") != std::string::npos || key.find("boot") != std::string::npos)
        return "Feet";
    if (key.find("sleeve") != std::string::npos || key == "scarf" || key == "denim" ||
        key.find("shirt") != std::string::npos || key.find("skirt") != std::string::npos)
        return "Clothing";
    if (key.find("face") != std::string::npos || key.find("head") != std::string::npos ||
        key.find("mouth") != std::string::npos || key.find("nose") != std::string::npos ||
        key.find("jaw") != std::string::npos || key.find("smile") != std::string::npos)
        return "Face";
    return "Body";
}

std::string Name(const Json& item, const std::string& fallback)
{
    return item.contains("name") && item["name"].is_string() ? item["name"].get<std::string>() : fallback;
}

std::string SubjectClass(std::string_view subject)
{
    std::string key = ToLowerAscii(subject.substr(0, 40));
    std::ranges::replace(key, ' ', '-');
    if (key.empty() || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != std::string::npos)
        return "humanoid-custom";
    return "humanoid-symbol-" + key;
}

UIElement& Section(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetHeaderIconClass(SubjectClass(title));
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

void Control(UIElement& fields, const std::string& name, float current, std::function<void(float)> change,
             float low = 0.f, float high = 1.f, std::string_view icon = {})
{
    auto row = InspectorDrag::AddFloatSliderRow(&fields, name, current, std::min(low, current),
                                               std::max(high, current), change, change, name.c_str());
    AddPropertyIcon(*row.Label, icon.empty() ? std::string_view(name).substr(0, name.find(" / ")) : icon);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
}
}

void AddPropertyIcon(Label& label, std::string_view subject)
{
    auto* cell = label.GetParent();
    if (!cell)
        return;
    cell->AddClass("humanoid-property");
    auto icon = std::make_unique<UIElement>();
    icon->AddClass("humanoid-glyph");
    icon->AddClass(SubjectClass(subject));
    cell->InsertChild(0, std::move(icon));
}

HumanoidPanel::HumanoidPanel()
    : AssetBoundDockPanel("Humanoid", "humanoid", kLayout, kStyle), m_Document(MakeStarterRig())
{
}

void HumanoidPanel::OnLayoutBound()
{
    for (const auto* page : kPages)
    {
        if (auto* button = FindById<Button>(HashStringId(std::string("Humanoid") + page)).Get())
            button->SetOnClick([this, page](UIEvent&) {
                m_Page = page;
                Refresh();
            });
    }
    if (auto* button = FindById<Button>("NewCharacter"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            m_Starter = true;
            m_Settings = {};
            m_Document = MakeStarterRig();
            m_Page = "Presets";
            m_Name = "Starter";
            Refresh();
        });
    if (auto* button = FindById<Button>("OpenCharacter"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Open(); });
    if (auto* button = FindById<Button>("CreateCharacter"_sid).Get())
        button->SetOnClick([this](UIEvent&) { Save(true); });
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
    m_Starter = ReadStarterSettings(m_Document, m_Settings);
    m_Page = "Body";
    m_Name = PathToUtf8(path.stem());
    Refresh();
}

void HumanoidPanel::Save(bool create)
{
    auto& engine = EngineCore::GetInstance();
    const auto& root = engine.GetResolvedAssetRoot();
    auto path = create ? root / "Humanoid.glb" : Platform::SaveFile(root, "Character", "*.glb");
    if (create)
    {
        std::error_code error;
        for (int i = 2; std::filesystem::exists(path, error); ++i)
            path = root / ("Humanoid-" + std::to_string(i) + ".glb");
        if (error)
            return Status("Could not check the Assets folder.");
    }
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
    if (m_Starter)
    {
        auto updated = MakeStarterRig(m_Settings);
        m_Document.Model["asset"]["extras"]["humanoid"] = updated.Model["asset"]["extras"]["humanoid"];
        m_Document.Binary = std::move(updated.Binary);
        m_Document.Model["accessors"] = std::move(updated.Model["accessors"]);
    }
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
    for (const auto* page : kPages)
    {
        if (auto* button = FindById<Button>(HashStringId(std::string("Humanoid") + page)).Get())
        {
            if (m_Page == page)
                button->AddClass("humanoid-page-current");
            else
                button->RemoveClass("humanoid-page-current");
        }
    }
    if (auto* scroll = FindById<ScrollView>("HumanoidScroll"_sid).Get())
        scroll->SetScrollY(0);
    Status("Save to Assets, then drag the model into a scene.");
    if (m_Page == "Presets")
        AddPresets(*fields);
    else if (m_Page == "Pose")
        AddPose(*fields);
    else if (m_Page == "Animation")
        AddAnimation(*fields);
    else if (m_Page == "Dynamics")
        AddDynamics(*fields);
    else
    {
        if (m_Page != "Style")
            AddMorphs(Section(*fields, m_Page));
        AddMaterials(*fields);
    }
}

void HumanoidPanel::AddPresets(UIElement& fields)
{
    auto& templates = Section(fields, "Presets");
    Caption(templates, "Start a new character. Save any edits first.");
    for (const std::string name : {"Starter", "Alpine", "Sunset"})
    {
        InspectorUI::AddActionButton(&templates, "humanoid-template", name, [this, name] {
            m_Starter = true;
            m_Settings = {};
            m_Settings.Skirt = name == "Sunset";
            m_Document = MakeStarterRig(m_Settings);
            m_Name = name;
            const bool alpine = name == "Alpine";
            if (name != "Starter")
            {
                for (auto& mesh : m_Document.Model["meshes"])
                {
                    if (mesh["name"] == "Back hair" || mesh["name"] == "Crown")
                        mesh["weights"][0] = alpine ? .25f : .95f;
                    if (mesh["name"] == "Jacket" || mesh["name"] == "Face")
                        mesh["weights"][0] = alpine ? .75f : .25f;
                }
                for (auto& material : m_Document.Model["materials"])
                    if (material["name"] == "Jacket")
                        material["pbrMetallicRoughness"]["baseColorFactor"] =
                            alpine ? Json::array({.08, .17, .56, 1}) : Json::array({.75, .12, .08, 1});
            }
            m_Page = "Body";
            Refresh();
        });
    }
}

void HumanoidPanel::AddPose(UIElement& fields)
{
    auto& model = m_Document.Model;
    if (!model.contains("skins") || model["skins"].empty() || !model.contains("nodes"))
        return Caption(fields, "Open a skinned model to pose joints.");
    const auto& skin = model["skins"].front();
    if (!skin.contains("joints"))
        return;
    for (const auto& joint : skin["joints"])
    {
        if (!joint.is_number_unsigned() && !joint.is_number_integer())
            continue;
        const size_t index = joint.get<size_t>();
        if (index >= model["nodes"].size())
            continue;
        auto& node = model["nodes"][index];
        if (!node.is_object() || node.contains("matrix"))
            continue;
        const auto rotation = node.value("rotation", Json::array({0, 0, 0, 1}));
        if (!rotation.is_array() || rotation.size() != 4 ||
            !std::ranges::all_of(rotation, [](const Json& value) { return value.is_number(); }))
            continue;
        const Mathematics::Quaternion q(rotation[3].get<float>(), rotation[0].get<float>(),
                                        rotation[1].get<float>(), rotation[2].get<float>());
        auto angles = std::make_shared<Mathematics::Vector3>(glm::degrees(glm::eulerAngles(q.GetGLM())));
        auto& section = Section(fields, Name(node, "Joint " + std::to_string(index)));
        constexpr const char* kAxes[] = {"Pitch", "Yaw", "Roll"};
        for (int axis = 0; axis < 3; ++axis)
        {
            Control(section, kAxes[axis], static_cast<glm::vec3>(*angles)[axis], [this, index, angles, axis](float value) {
                auto xyz = static_cast<glm::vec3>(*angles);
                xyz[axis] = value;
                *angles = Mathematics::Vector3(xyz);
                const Mathematics::Quaternion posed(glm::quat(glm::radians(xyz)));
                const auto& r = posed.GetGLM();
                m_Document.Model["nodes"][index]["rotation"] = {r.x, r.y, r.z, r.w};
            }, -180, 180);
        }
    }
}

void HumanoidPanel::AddDynamics(UIElement& fields)
{
    auto& section = Section(fields, "Dynamics");
    if (!m_Starter)
        return Caption(section, "Choose a starter preset to bake breathing and hair motion.");
    Caption(section, "Bake movement into the Idle clip when saving.");
    Control(section, "Breathing", m_Settings.Lift * 100.f, [this](float v) { m_Settings.Lift = v / 100.f; }, 0, 3);
    Control(section, "Hair sway", m_Settings.Sway, [this](float v) { m_Settings.Sway = v; }, 0, 25);
    Control(section, "Damping", m_Settings.Damping, [this](float v) { m_Settings.Damping = v; });
}

void HumanoidPanel::AddAnimation(UIElement& fields)
{
    auto& clips = Section(fields, "Animation");
    auto& model = m_Document.Model;
    if (!model.contains("animations") || model["animations"].empty())
        return Caption(clips, "This character has no embedded clips.");
    auto& animations = model["animations"];
    for (size_t i = 0; i < animations.size(); ++i)
    {
        auto* field = InspectorUI::AddTextRow(&clips, "Clip " + std::to_string(i + 1),
                                             Name(animations[i], "Unnamed clip"));
        field->SetOnValueChanged([this, i](const std::string& name) {
            if (!name.empty())
                m_Document.Model["animations"][i]["name"] = name;
        });
    }
    if (m_Starter)
        Control(clips, "Duration", m_Settings.Duration, [this](float v) { m_Settings.Duration = v; }, .5f, 10.f);
    Caption(clips, "Select the saved model in the scene. Enable Animator Preview to play its embedded clip.");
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
            const auto target = names && names->is_array() && i < names->size() && (*names)[i].is_string()
                ? (*names)[i].get<std::string>() : "Target " + std::to_string(i + 1);
            const auto part = Name(mesh, "Mesh " + std::to_string(index + 1));
            const auto targetPage = PageFor(target);
            const auto page = targetPage == "Body" ? PageFor(part) : targetPage;
            if (m_Page != page)
                continue;
            found = true;
            const float value = mesh.contains("weights") && mesh["weights"].is_array() &&
                i < mesh["weights"].size() && mesh["weights"][i].is_number() ? mesh["weights"][i].get<float>() : 0.f;
            std::string label = part + " / " + target;
            std::unique_ptr<Label> measurement;
            std::function<void(float)> update;
            if (m_Starter && (part.starts_with("Right ") || part.starts_with("Left ")))
            {
                auto detail = part.substr(part.find(' ') + 1);
                if (detail.starts_with("finger ") && detail.size() == 8 && detail.back() >= '1' && detail.back() <= '4')
                {
                    constexpr const char* kDigits[] = {"Little", "Ring", "Middle", "Index"};
                    detail = kDigits[detail.back() - '1'];
                }
                label = part.substr(0, 1) + " " + detail + " " + target;
            }
            if (m_Starter && target == "Fan" && mesh["extras"].contains("wristToTip"))
            {
                const auto& tip = mesh["extras"]["wristToTip"];
                if (tip.is_array() && tip.size() == 2 && tip[0].is_number() && tip[1].is_number())
                {
                    measurement = std::make_unique<Label>();
                    measurement->AddClass("humanoid-info");
                    update = [weak = UIElement::MakeWeakRef(measurement.get()), reach = tip[0].get<float>(),
                              offset = tip[1].get<float>()](float fan) {
                        if (auto* text = weak.Get())
                        {
                            const Mathematics::Vector3 delta{reach, 0, offset * (1.f + .42f * fan)};
                            text->SetText(std::format("Wrist to tip   {:.1f} mm", delta.Length() * 1000.f));
                        }
                    };
                    update(value);
                }
            }
            Control(fields, label, value,
                    [this, index, i, count, update](float weight) {
                        auto& weights = m_Document.Model["meshes"][index]["weights"];
                        if (!weights.is_array())
                            weights = std::vector<float>(count, 0.f);
                        weights[i] = weight;
                        if (update)
                            update(weight);
                    }, 0, 1, page == "Hands" ? "hands" : part);
            if (measurement)
                fields.AddChild(std::move(measurement));
        }
    }
    if (!found)
        Caption(fields, "No shape keys for this part. Export the corresponding morph targets to adjust it.");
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
        const auto title = Name(material, "Material " + std::to_string(index + 1));
        if (m_Page != "Style" && m_Page != PageFor(title) &&
            !(m_Page == "Clothing" && title == "Jacket") &&
            !(m_Page == "Face" && title == "Skin"))
            continue;
        auto& section = Section(fields, title);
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
