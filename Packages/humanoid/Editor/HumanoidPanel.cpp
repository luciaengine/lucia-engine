#include "ImportedOutfit.h"
#include "ImportedPanels.h"
#include "../Native/LiveFace.h"
#include "HumanoidPanel.h"
#include "StarterRig.h"
#include "PosePresets.h"
#include "RigTools.h"


#include <cstdlib>
#ifdef __APPLE__
#include <dlfcn.h>
#include <cerrno>
#include <sys/wait.h>
#endif

#include "Assets/AssetManager.h"
#include "Editor/Settings/SceneViewSettings.h"
#include "Editor/Settings/SettingsStore.h"
#include "EditorInputActions.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/UIManager.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Core/Engine.h"
#include "Core/ApplicationPaths.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "Mathematics/Quaternion.h"
#include "Platform/Shell.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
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
    if (key.find("iris") != std::string::npos || key.find("pupil") != std::string::npos ||
        key.find("glint") != std::string::npos || key.find("eye") != std::string::npos || key.find("blink") != std::string::npos)
        return "Eyes";
    if (key.find("hair") != std::string::npos || key == "crown" || key == "fringe")
        return "Hair";
    if (key.find("finger") != std::string::npos || key.find("hand") != std::string::npos ||
        key.find("thumb") != std::string::npos)
        return "Hands";
    if (key.find("toe") != std::string::npos || key.find("foot") != std::string::npos || key.find("boot") != std::string::npos)
        return "Feet";
    if (key.find("sleeve") != std::string::npos || key == "scarf" || key == "denim" ||
        key.find("shirt") != std::string::npos || key.find("skirt") != std::string::npos)
        return "Clothing";
    if (key == "lips" || key.find("brow") != std::string::npos || key.find("face") != std::string::npos || key.find("head") != std::string::npos ||
        key.find("mouth") != std::string::npos || key.find("nose") != std::string::npos ||
        key.find("jaw") != std::string::npos || key.find("smile") != std::string::npos)
        return "Face";
    return "Body";
}

std::string Name(const Json& item, const std::string& fallback)
{
    return item.contains("name") && item["name"].is_string() ? item["name"].get<std::string>() : fallback;
}

const char* GarmentMaterial(const Json& materials, int id)
{
    constexpr const char* names[] = {"Scarf", "Jacket", "Belt", "Denim", "Skirt"};
    if (id == 2 && (materials.empty() || Name(materials.back(), "") != "Belt"))
        return "Boots";
    return names[id];
}

std::string SubjectClass(std::string_view subject)
{
    std::string key = ToLowerAscii(subject.substr(0, 40));
    std::ranges::replace(key, ' ', '-');
    if (key.empty() || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != std::string::npos)
        return "humanoid-custom";
    return "humanoid-symbol-" + key;
}

UIElement& Section(UIElement& parent, const std::string& title, const char* icon = nullptr)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetHeaderIconClass(icon ? icon : SubjectClass(title));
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

}

bool HumanoidPanel::MatchesControlFilter(std::string_view label) const
{
    if (m_ControlFilter.empty())
        return true;
    auto lower = [](std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return out;
    };
    return lower(label).find(lower(m_ControlFilter)) != std::string::npos;
}

void HumanoidPanel::Control(UIElement& fields, const std::string& name, float current, std::function<void(float)> change,
             float low, float high, std::string_view icon)
{
    if (!MatchesControlFilter(name))
        return;
    auto apply = [this, change, name](float value) {
        if (m_ViewSettings)
            change(value);
        else
        {
            m_History.Begin(m_Undo, "Humanoid: " + name);
            m_History.Preview([&] { change(value); });
        }
        m_Dirty = true;
        m_InteractiveGrace = 0.16f;
    };
    auto commit = [this, apply](float value) {
        apply(value);
        m_History.Commit();
    };
    auto row = InspectorDrag::AddFloatSliderRow(&fields, name, current, std::min(low, current),
                                               std::max(high, current), apply, commit, name.c_str());
    AddPropertyIcon(*row.Label, icon.empty() ? std::string_view(name).substr(0, name.find(" / ")) : icon);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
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

namespace
{
void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

#ifdef __APPLE__
std::filesystem::path SetupScript()
{
    Dl_info info{};
    if (!dladdr(reinterpret_cast<const void*>(&SetupScript), &info) || !info.dli_fname)
        return {};
    auto root = std::filesystem::path(info.dli_fname).parent_path();
    // Binaries/Editor/<abi>/Humanoid.Editor.dylib
    const auto script = root.parent_path().parent_path().parent_path() / "Tools/setup-dna.sh";
    std::error_code error;
    return std::filesystem::is_regular_file(script, error) ? script : std::filesystem::path{};
}

std::filesystem::path LocalRigLogic()
{
    const auto* home = std::getenv("HOME");
    if (!home || SetupScript().empty())
        return {};
    std::vector<std::filesystem::path> roots;
    if (const auto* configured = std::getenv("UE_ROOT"))
        roots.emplace_back(configured);
    for (const auto* version : {"5.9", "5.8", "5.7", "5.6"})
    {
        roots.emplace_back(std::filesystem::path(home) / "GitHub" / (std::string("Unreal-") + version));
        roots.emplace_back(std::string("/Users/Shared/Epic Games/UE_") + version);
    }
    for (const auto& root : roots)
    {
        if (!root.is_absolute())
            continue;
        const auto plugin = root / "Engine/Plugins/Animation/RigLogic";
        const auto sdk = plugin / "Source/RigLogicLib";
        std::error_code error;
        if (std::filesystem::is_regular_file(sdk / "Public/dna/BinaryStreamReader.h", error) &&
            std::filesystem::is_regular_file(sdk / "Public/dna/BinaryStreamWriter.h", error) &&
            std::filesystem::is_directory(sdk / "Private/riglogic", error) &&
            std::filesystem::is_directory(sdk / "Private/dna", error) &&
            std::filesystem::is_directory(sdk / "Private/trio", error) &&
            std::filesystem::is_directory(sdk / "Private/pma", error) &&
            std::filesystem::is_directory(sdk / "Private/status", error))
            return plugin;
    }
    return {};
}
#endif

}

void HumanoidPanel::OnLayoutBound()
{
    BindTools();
    MountScrollContent(FindById<ScrollView>("HumanoidScroll"_sid).Get(),
                       FindById<UIElement>("CharacterFields"_sid).Get());
    if (m_Stage)
        MountScrollContent(m_Stage->FindById<ScrollView>("HumanoidSidebarScroll"_sid).Get(),
                           m_Stage->FindById<UIElement>("HumanoidNavigation"_sid).Get());
    if (auto* search = FindById<SearchFieldWithFilter>("HumanoidSearch"_sid).Get())
    {
        search->SetRefocusAfterClear(true);
        auto filter = [this](const std::string& value) {
            if (m_JointFilter == value)
                return;
            m_JointFilter = value;
            m_JointPage = 0;
            PostAction([this] { Refresh(); });
        };
        search->SetOnQueryChanging(filter);
        search->SetOnQueryChanged(filter);
    }
    for (const auto* page : kPages)
    {
        if (auto* button = m_Stage ? m_Stage->FindById<Button>(HashStringId(std::string("Humanoid") + page)).Get() : nullptr)
            button->SetOnClick([this, page](UIEvent&) {
                if (m_NavOverlayDrag.SuppressClick)
                {
                    m_NavOverlayDrag.SuppressClick = false;
                    return;
                }
                m_ViewSettings = false;
                m_View.Frame.clear();
                m_View.Pan = {};
                m_View.Zoom = 1;
                m_Output = false;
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
            ResetPreview();
            Refresh();
        });
    if (auto* button = FindById<Button>("OpenDNA"_sid).Get())
    {
        button->AddClass("humanoid-quiet");
        if (!ProviderPath().empty())
        {
            button->RemoveClass("humanoid-quiet");
            button->SetText("Open DNA…");
            button->SetOnClick([this](UIEvent&) { OpenDna(); });
        }
#ifdef __APPLE__
        else if (auto plugin = LocalRigLogic(); !plugin.empty())
        {
            button->SetTooltip("Build the DNA provider locally using your licensed RigLogic SDK");
            button->RemoveClass("humanoid-quiet");
            button->SetText(m_DnaSetup ? "Setting up…" : "Set up DNA");
            button->SetOnClick([this, plugin](UIEvent&) {
                if (m_DnaSetup)
                    return;
                m_DnaSetup = Platform::LaunchDetachedGetPid("/bin/bash", {SetupScript().string(), plugin.string()});
                if (auto* action = FindById<Button>("OpenDNA"_sid).Get())
                    action->SetText(m_DnaSetup ? "Setting up…" : "Set up DNA");
                Status(m_DnaSetup ? "Building the local DNA provider…" : "Could not start DNA setup.");
            });
        }
#endif
    }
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

void HumanoidPanel::OpenDna()
{
    const auto path = Platform::SelectFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Character DNA", "*.dna");
    if (path.empty())
        return;
    NativeScripting::UserModuleHandle provider(ProviderPath());
    auto read = provider.GetFunction<ReadDna>("LuciaReadDnaV1");
    if (!read || !provider.GetFunction<WriteDna>("LuciaWriteDnaV1"))
        return Status("Install a compatible local DNA provider.");
    CharacterDocument doc;
    if (!ReadFileTextShared(path, doc.Binary) || !doc.Binary.starts_with("DNA"))
        return Status("Choose a binary face DNA file.");
    std::string bytes;
    auto sidecar = [&](const char* suffix) {
        auto file = path;
        return ReadFileTextShared(file.replace_extension(suffix), bytes);
    };
    auto image = [&](const char* suffix) {
        if (!sidecar(suffix))
            return Image::Image8{};
        return Image::Decode8({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()},
                              "Face texture", Image::DecodeChannels::Rgba);
    };
    CharacterPreview preview;
    if (!preview.LoadFace(doc, read, image(".face.png")))
        return Status("This provider could not load the face geometry.");
    preview.Iris = {image(".IrisL.png"), image(".IrisR.png")};
    preview.Sclera = {image(".ScleraL.png"), image(".ScleraR.png")};
    bool strandFailed = false;
    if (sidecar(".hair.strands"))
    {
        preview.ScalpSource = std::move(bytes);
        strandFailed = !preview.FitScalp(true);
        if (strandFailed)
            preview.ScalpSource = {};
    }
    const bool browFailed = sidecar(".brows.strands") && !preview.Brows.Load(bytes, preview.Head, true, preview.Face->Eyes);
    const bool hairFailed = preview.Scalp.Empty() && sidecar(".hair.glb") && !preview.LoadHair(doc, bytes);
    auto create = provider.GetFunction<CreatePlayer>("LuciaCreatePlayerV1");
    auto destroy = provider.GetFunction<DestroyPlayer>("LuciaDestroyPlayerV1");
    auto sample = provider.GetFunction<PosePlayer>("LuciaPosePlayerV1");
    bool clipFailed = false;
    m_Player.reset();
    if (create && destroy && sample)
    {
        m_Player = {create(doc.Binary.data(), doc.Binary.size()), destroy};
        if (m_Player)
        {
            auto& clips = preview.Playback.Clips;
            if (sidecar(".faceanim.json"))
            {
                auto library = Json::parse(bytes, nullptr, false);
                if (library.is_array())
                    for (const auto& entry : library)
                    {
                        FaceClip clip;
                        if (clip.Load(entry))
                            clips.push_back(std::move(clip));
                        else
                            clipFailed = true;
                    }
                clipFailed |= clips.empty();
            }
            if (clips.empty())
            {
                // A short original expression exercise for faces without a library.
                FaceClip exercise;
                exercise.Name = "Smile and blink";
                exercise.Rate = 4;
                for (auto side : {"L", "R"})
                {
                    exercise.Names.push_back(std::string("CTRL_expressions.eyeBlink") + side);
                    exercise.Tracks.push_back({0,0,1,0,0,0,0,0,0,0,0,0});
                    exercise.Names.push_back(std::string("CTRL_expressions.mouthCornerPull") + side);
                    exercise.Tracks.push_back({0,0,0,.1f,.3f,.6f,.8f,.8f,.6f,.3f,.1f,0});
                    exercise.Names.push_back(std::string("CTRL_expressions.eyeCheekRaise") + side);
                    exercise.Tracks.push_back({0,0,0,0,.1f,.3f,.5f,.5f,.4f,.2f,0,0});
                }
                clips.push_back(std::move(exercise));
            }
        }
    }

    m_ExportFaceClip = false;
    m_CanRefit = provider.GetFunction<WriteDna>("LuciaRefitDnaV1") != nullptr;
    m_Document = std::move(doc);
    m_Starter = false;
    m_Page = "Face";
    m_Name = PathToUtf8(path.stem());
    m_FaceModule = std::move(provider);
    m_Sample = sample;
    m_View = std::move(preview);
    ResetPreview(true);
    Refresh();
    if (clipFailed)
        Status("Some facial clips could not be loaded.");
    else if (strandFailed || browFailed)
        Status("Check strand coordinates and point counts.");
    else if (hairFailed)
        Status("Could not load hair. Use an embedded GLB with baked transforms.");
}

void HumanoidPanel::SaveDna()
{
    auto path = Platform::SaveFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Character DNA", "*.dna");
    if (path.empty())
        return;
    if (!path.has_extension())
        path.replace_extension(".dna");
    std::error_code error;
    if (LowerCaseExtension(path) != ".dna" || std::filesystem::exists(path, error) || error)
        return Status("Choose a new .dna filename to keep the original.");
    struct Edit
    {
        FaceShape Shape;
        std::string Bytes;
    } edit{*m_View.Face, {}};
    m_Document.Model.at("face").get_to(edit.Shape.Weights);
    auto adjust = [](void* context, float* x, float* y, float* z) {
        const auto p = static_cast<Edit*>(context)->Shape.Apply({*x, *y, *z});
        *x = p.x;
        *y = p.y;
        *z = p.z;
    };
    auto receive = [](void* context, const void* data, size_t count) {
        static_cast<Edit*>(context)->Bytes.assign(static_cast<const char*>(data), count);
    };
    NativeScripting::UserModuleHandle provider(ProviderPath());
    auto write = provider.GetFunction<WriteDna>(m_CanRefit ? "LuciaRefitDnaV1" : "LuciaWriteDnaV1");
    const auto& original = m_Document.Binary;
    if (!write || !write(original.data(), original.size(), &edit, adjust, receive) ||
        !edit.Bytes.starts_with("DNA") || !FileSystem::ReplaceFileContents(path, edit.Bytes))
        return Status("Unable to save the edited DNA.");
    Status("Saved " + PathToUtf8(path.filename()) + (m_CanRefit ? " with refitted joints and expressions." : " with neutral face edits."));
}

CharacterDocument HumanoidPanel::BakeView(bool visibleOnly) const
{
    auto source = m_Document;
    source.Model["asset"]["extras"]["gaze"] = {m_View.Gaze.x, m_View.Gaze.y};
    if (visibleOnly && !m_View.Clothing)
        source.Model["asset"]["extras"]["bareFootExport"] = true;
    return BakeStarter(source, m_Settings);
}

CharacterDocument HumanoidPanel::SceneExport(const CharacterDocument* body) const
{
    return m_View.SceneModel(m_Document,body,.01f*m_BodyOffset,m_Player.get(),m_ExportFaceClip ? m_Sample : nullptr,m_LiveDNA);
}

void HumanoidPanel::AddOutput(UIElement& fields)
{
    const auto root = EngineCore::GetInstance().GetResolvedAssetRoot();
    auto& project = Section(fields, "Project");
    if (!m_View.Face)
    {
        Caption(project,"Project files include loaded reference images.");
        InspectorUI::AddActionButton(&project, "humanoid-template", "Open project…", [this] { Open(true); });
        InspectorUI::AddActionButton(&project, "humanoid-template", "Save project…", [this, root] {
            auto path = Platform::SaveFile(root, "Humanoid project", "*.humanoid");
            if (path.empty())
                return;
            if (LowerCaseExtension(path) != ".humanoid")
                return Status("Use the .humanoid extension.");
            auto copy = m_Starter ? BakeView() : m_Document;
            if (copy.Binary.empty())
                return Status("Could not assemble the editable character.");
            copy.Model["asset"]["extras"]["luciaProject"] = {
                {"version", 1}, {"visible", m_View.Fabric.Visible}, {"hair", m_View.Hair},
                {"clothing", m_View.Clothing}, {"exposure", m_View.Exposure},
                {"yaw", m_View.Yaw}, {"pitch", m_View.Pitch}, {"zoom", m_View.Zoom},
                {"illustrated", m_View.Illustrated}, {"gaze", {m_View.Gaze.x, m_View.Gaze.y}},
                {"view", m_View.Frame}, {"clips", m_Clips}};
            const auto drawings = m_View.SaveDrawings();
            if (drawings.is_null())
                return Status("Could not encode the reference images.");
            copy.Model["asset"]["extras"]["luciaProject"]["drawings"] = drawings;
            const auto bytes = copy.Encode();
            Status(!bytes.empty() && FileSystem::ReplaceFileContents(path, bytes) ?
                "Saved " + PathToUtf8(path.filename()) : "Could not write the project.");
        });
    }
    else
    {
        Caption(project, "Reopen the original DNA and groom before loading these edits.");
        InspectorUI::AddActionButton(&project, "humanoid-template", "Save face project…", [this,root] {
            auto path = Platform::SaveFile(root,"Face project","*.json");
            if (path.empty())
                return;
            if (LowerCaseExtension(path) != ".json")
                return Status("Choose a .json filename.");
            const auto data = m_View.FaceProject(m_Document);
            Status(!data.empty() && FileSystem::ReplaceFileContents(path,data) ?
                "Saved face and groom edits without the source assets." : "Could not save face project.");
        });
        InspectorUI::AddActionButton(&project, "humanoid-template", "Load face project…", [this,root] {
            const auto path = Platform::SelectFile(root,"Face project","*.json");
            if (path.empty())
                return;
            std::string bytes;
            if (!ReadFileTextShared(path,bytes))
                return Status("Could not read the file.");
            m_History.Begin(m_Undo,"Load face project");
            const bool loaded = m_View.RestoreFaceProject(m_Document,bytes);
            m_History.Commit();
            if (!loaded)
                return Status("Choose edits saved for this DNA and groom.");
            m_EyeMode = 0;
            m_Play = m_Turn = false;
            Refresh();
            Status("Restored face, hair and view settings.");
        });
    }
    auto& exports = Section(fields, "Export");
    auto save = [this, root](const std::string& suffix, const std::string& data) {
        if (data.empty())
            return Status("No compatible data to export.");
        auto path = Platform::SaveFile(root, "Character", ("*" + suffix).c_str());
        if (path.empty())
            return;
        if (LowerCaseExtension(path) != suffix)
            return Status("Choose a filename ending in " + suffix);
        Status(FileSystem::ReplaceFileContents(path, data) ? "Saved " + PathToUtf8(path.filename()) :
                                                            "Could not write the export.");
    };
    if (m_View.Face)
    {
        const auto& playback = m_View.Playback;
        if (m_Player && m_Sample && playback.Selected < playback.Clips.size())
        {
            auto* row = InspectorUI::AddRow(&exports);
            InspectorUI::AddLabel(row,"Include facial clip");
            InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row),m_ExportFaceClip)
                ->SetOnValueChanged([this](bool value) { m_ExportFaceClip = value; if (value) m_LiveDNA = false; Refresh(); });
            auto* live = InspectorUI::AddRow(&exports);
            InspectorUI::AddLabel(live,"Live DNA");
            InspectorUI::AddToggle(InspectorUI::AddFieldContainer(live),m_LiveDNA)
                ->SetOnValueChanged([this](bool value) { m_LiveDNA = value; if (value) m_ExportFaceClip = false; Refresh(); });
            if (m_LiveDNA)
                Caption(exports,"Set LUCIA_HUMANOID_DNA to the matching local DNA file before launching playback.");
            Caption(exports,"Selected in Animation · "+playback.Clips[playback.Selected].Name);
            InspectorUI::AddActionButton(&exports,"humanoid-template","Export head GLB…",[this,save] {
                const auto head = SceneExport();
                if (head.Binary.empty())
                    return Status("Could not sample this face clip.");
                save(".glb",head.Encode());
            });
        }
        auto& body = Section(fields,"Full body","humanoid-symbol-body");
        Caption(body,"Use a headless, rigged GLB in meters. Adjust the head offset in centimeters.");
        for (int i = 0; i < 3; ++i)
            Control(body,i == 0 ? "Horizontal" : i == 1 ? "Height" : "Depth",m_BodyOffset[i],
                    [this,i](float value) { m_BodyOffset[i] = value; },-25,25);
        InspectorUI::AddActionButton(&body,"humanoid-template","Assemble with body…",[this,root,save] {
            const auto path = Platform::SelectFile(root,"Rigged body","*.glb");
            if (path.empty())
                return;
            CharacterDocument rig;
            std::string bytes,error;
            if (!ReadFileTextShared(path,bytes) || !rig.Open(bytes,error))
                return Status("Choose a rigged GLB with embedded resources.");
            const auto result = SceneExport(&rig);
            if (result.Binary.empty())
                return Status("Check the body Head joint, inverse bind matrices and selected facial clip.");
            save(".glb",result.Encode());
        });
    }
    if (m_Starter)
        InspectorUI::AddActionButton(&exports, "humanoid-template", "Rigged visible outfit…", [this,save] {
            auto visible = m_View.VisibleRig(BakeView(true));
            if (!visible.Binary.empty())
                save(".glb", visible.Encode());
        });
    InspectorUI::AddActionButton(&exports, "humanoid-template", "Surface OBJ…", [this, save] {
        save(".obj", m_View.SurfaceObj(m_Document, m_Settings));
        m_Dirty = true;
    });
    InspectorUI::AddActionButton(&exports, "humanoid-template", "Measurements CSV…", [this, save] {
        save(".csv", m_View.MeasurementCsv(m_Document, m_Settings));
        m_Dirty = true;
    });
    InspectorUI::AddActionButton(&exports, "humanoid-template", "Texture maps to Assets", [this, root] {
        const auto folder = root / ("Maps-" + GUID::Generate().ToString().substr(0, 8));
        std::error_code error;
        if (!std::filesystem::create_directory(folder, error))
            return Status("Could not create the map folder.");
        auto write = [&folder](const std::string& name, const Image::Image8& image) {
            return Image::WritePngFile(folder / (name + ".png"), image.Pixels, image.Width, image.Height);
        };
        Status(m_View.WriteMaps(m_Document, write) ? "Saved maps in " + PathToUtf8(folder.filename()) :
                                                     "No maps or incomplete export. Check the folder.");
    });
    if (m_View.Face || !m_Document.Model.contains("skins"))
        return;
    auto& clips = Section(fields, "Animation rig", "humanoid-tool-rig");
    for (size_t i = 0; i < m_Clips.size(); ++i)
    {
        auto* row = InspectorUI::AddRow(&clips);
        InspectorUI::AddLabel(row, RigTools::Names[i]);
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Clips[i])->SetOnValueChanged(
            [this, i](bool value) { m_Clips[i] = value; });
    }
    InspectorUI::AddActionButton(&clips, "humanoid-template", "Export selected clips…", [this, save] {
        if (!std::ranges::any_of(m_Clips, [](bool value) { return value; }))
            return Status("Select at least one clip.");
        auto doc = m_Starter ? m_View.VisibleRig(BakeView(true)) : m_Document;
        doc.Model.erase("animations");
        auto result = RigTools::AddClips(doc, m_Clips, m_Settings.Duration);
        if (result.Binary.empty())
            return Status("A selected motion has no compatible joint names.");
        save(".glb", result.Encode());
    });
}

void HumanoidPanel::Open(bool project)
{
    const auto path = Platform::SelectFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Character",
                                           project ? "*.humanoid" : "*.glb");
    if (path.empty())
        return;
    (void)OpenFile(path, project);
}

std::string HumanoidPanel::OpenFile(const std::filesystem::path& path, bool project)
{
    std::string bytes, error;
    if (!ReadFileTextShared(path, bytes))
    {
        Status("Could not read the file.");
        return "Could not read the file.";
    }
    CharacterDocument doc;
    if (!doc.Open(bytes, error))
    {
        Status(error);
        return error;
    }
    CharacterPreview references;
    FabricInspection outfit;
    float exposure = 1, yaw = 0, pitch = 0, zoom = 1;
    glm::vec2 gaze{};
    bool hair = true, clothing = true, illustrated = false;
    std::array<bool, 4> clips{true, false, false, false};
    std::string frame;
    if (project)
    {
        try
        {
            auto& extras = doc.Model.at("asset").at("extras");
            const auto& data = extras.at("luciaProject");
            if (data.at("version") != 1)
            {
                Status("Unsupported project version.");
                return "Unsupported project version.";
            }
            data.at("visible").get_to(outfit.Visible);
            data.at("clips").get_to(clips);
            hair = data.at("hair").get<bool>();
            clothing = data.at("clothing").get<bool>();
            illustrated = data.at("illustrated").get<bool>();
            frame = data.at("view").get<std::string>();
            exposure = std::clamp(data.at("exposure").get<float>(), .2f, 2.f);
            yaw = std::clamp(data.at("yaw").get<float>(), -180.f, 180.f);
            pitch = std::clamp(data.at("pitch").get<float>(), -90.f, 90.f);
            zoom = std::clamp(data.at("zoom").get<float>(), .25f, 12.f);
            for (int i = 0; i < 2; ++i)
                gaze[i] = std::clamp(data.at("gaze").at(i).get<float>(), -1.f, 1.f);
            if (data.contains("drawings") && !references.LoadDrawings(data["drawings"]))
            {
                Status("Invalid drawing set. Current character kept.");
                return "Invalid drawing set. Current character kept.";
            }
            extras.erase("luciaProject");
        }
        catch (const Json::exception&)
        {
            Status("Incomplete project. Current character kept.");
            return "Incomplete project. Current character kept.";
        }
    }
    m_Document = std::move(doc);
    m_Settings = {};
    m_Starter = ReadStarterSettings(m_Document, m_Settings);
    m_Page = "Body";
    m_Name = PathToUtf8(path.stem());
    ResetPreview();
    if (m_View.ImportedFace)
    {
        auto& extras = m_Document.Model["asset"]["extras"];
        if (!extras.is_object())
            extras = Json::object();
        if (!extras.contains("luciaFace") || !extras["luciaFace"].is_array() ||
            extras["luciaFace"].size() != FaceShape::Labels.size())
            extras["luciaFace"] = std::vector<float>(FaceShape::Labels.size(), 0.f);
    }
    m_Clips = clips;
    m_View.Fabric = outfit;
    m_View.Drawings = std::move(references.Drawings);
    m_View.CalibrateDrawings = references.CalibrateDrawings;
    m_View.ProfileArms = references.ProfileArms;
    m_View.DrawingIndex = references.DrawingIndex;
    m_View.Reference = references.Reference;
    m_View.Split = references.Split;
    if (!project && m_Starter && m_Document.Model["asset"]["extras"].contains("gaze"))
    {
        const auto& aim = m_Document.Model["asset"]["extras"]["gaze"];
        if (aim.is_array() && aim.size() == 2 && aim[0].is_number() && aim[1].is_number())
            gaze = glm::clamp(glm::vec2(aim[0].get<float>(), aim[1].get<float>()), -1.f, 1.f);
    }
    m_View.Gaze = gaze;
    m_View.Frame = frame;
    m_View.Hair = hair;
    m_View.Clothing = clothing;
    m_View.Illustrated = illustrated;
    m_View.Exposure = exposure;
    m_View.Yaw = yaw;
    m_View.Pitch = pitch;
    m_View.Zoom = zoom;
    Refresh();
    return {};
}

size_t HumanoidPanel::GetSkinCount() const
{
    const auto it = m_Document.Model.find("skins");
    return (it != m_Document.Model.end() && it->is_array()) ? it->size() : 0;
}

std::vector<std::string> HumanoidPanel::GetAnimationNames() const
{
    std::vector<std::string> names;
    const auto it = m_Document.Model.find("animations");
    if (it == m_Document.Model.end() || !it->is_array())
        return names;
    for (size_t i = 0; i < it->size(); ++i)
        names.push_back((*it)[i].value("name", "Unnamed clip " + std::to_string(i + 1)));
    return names;
}

void HumanoidPanel::Save(bool create)
{
    if (m_View.Face && !create)
        return SaveDna();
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
    auto output = m_View.Face ? SceneExport() :
                  m_Starter ? BakeView() : m_Document;
    if (m_View.Face && output.Binary.empty())
        return Status("Could not export this face. Check the selected clip.");
    if (!m_View.Face && !m_Starter && !Strokes(output).empty())
    {
        if (!ApplySculpt(output))
            return Status("Sculpt needs uncompressed float positions. Export a plain GLB first.");
        output.Model["asset"]["extras"].erase("luciaSculpt");
    }
    if (!m_View.Face && !m_Starter)
        PrepareOutfit(output);
    const auto bytes = output.Encode();
    if (bytes.empty() || !FileSystem::ReplaceFileContents(path, bytes))
        return Status("Could not save the character. Check disk space and folder permissions.");
    m_Name = PathToUtf8(path.stem());
    if (auto* label = FindById<Label>("CharacterName"_sid).Get())
        label->SetText(m_Name + "  ·  " + (m_Output ? "Export" : m_ViewSettings ? "View settings" : m_Page));
    if (!engine.GetAssetManager().GetRegistry().RegisterAsset(path))
        return Status("Saved the file. Check the asset database for import errors.");
    Status("Saved " + PathToUtf8(path.filename()) + ". Drag it from Assets into a scene.");
}

namespace
{
Button* ToolButton(UIElement& row, const char* style, const std::string& text, std::function<void()> action)
{
    auto button = std::make_unique<Button>();
    button->AddClass(style);
    button->SetText(text);
    button->SetOnClick([action = std::move(action)](UIEvent&) { action(); });
    auto* raw = button.get();
    row.AddChild(std::move(button));
    return raw;
}

Button* ToolIconButton(UIElement& row, const char* style, const char* iconClass, const std::string& text,
                       std::function<void()> action)
{
    auto button = std::make_unique<Button>();
    button->AddClass(style);
    button->AddClass("humanoid-option-with-icon");
    auto icon = std::make_unique<UIElement>();
    icon->AddClass("humanoid-option-icon");
    icon->AddClass(iconClass);
    button->InsertChild(0, std::move(icon));
    button->SetText(text);
    button->SetOnClick([action = std::move(action)](UIEvent&) { action(); });
    auto* raw = button.get();
    row.AddChild(std::move(button));
    return raw;
}

UIElement& ToolRow(UIElement& parent, const char* style = "humanoid-options")
{
    auto row = std::make_unique<UIElement>();
    auto& result = *row;
    row->AddClass(style);
    parent.AddChild(std::move(row));
    return result;
}
}

namespace
{
std::filesystem::path FaceFolder(bool dna)
{
    const auto* root = std::getenv("GE_EDITOR_USER_DATA_ROOT");
    const auto base = root && *root ? std::filesystem::path(root) : ApplicationPaths::GetUserDataDirectory() / "Lucia";
    return base / "Humanoid" / (dna ? "DnaFaces" : "StarterFaces");
}

bool IsFacePart(std::string_view name)
{
    return name == "Face" || name == "Nose" || name == "Mouth" || name.ends_with("brow");
}
}

void HumanoidPanel::ApplyFace(const std::filesystem::path& path)
{
    std::string bytes;
    if (!ReadFileTextShared(path, bytes) || bytes.size() > 16384)
        return Status("Could not read the face preset.");
    const auto preset = Json::parse(bytes, nullptr, false);
    if (!preset.is_object() || !preset.contains("shape") ||
        preset.value("type", Json{}) != (m_View.Face ? "dna-face-1" : "starter-face-1"))
        return Status("Choose a face preset for this type of character.");
    const auto& shape = preset["shape"];
    auto valid = [](const Json& values, size_t count, float low) {
        return values.is_array() && values.size() == count && std::ranges::all_of(values, [low](const Json& v) {
            return v.is_number() && v >= low && v <= 1.f;
        });
    };
    if (m_View.Face)
    {
        if (!valid(shape, FaceShape::Labels.size(), -1.f))
            return Status("Invalid face controls.");
        m_History.Begin(m_Undo, "Apply face");
        m_Document.Model["face"] = shape;
    }
    else
    {
        auto& meshes = m_Document.Model["meshes"];
        for (const auto& mesh : meshes)
        {
            const auto part = Name(mesh, "");
            if (IsFacePart(part) && mesh.contains("weights") &&
                (!shape.contains(part) || !valid(shape[part], mesh["weights"].size(), 0.f)))
                return Status("This face does not match the starter controls.");
        }
        m_History.Begin(m_Undo, "Apply face");
        for (auto& mesh : meshes)
        {
            const auto part = Name(mesh, "");
            if (IsFacePart(part) && mesh.contains("weights"))
                mesh["weights"] = shape[part];
            if (PageFor(part) == "Eyes" && mesh.contains("weights") && preset.contains("eyes") &&
                preset["eyes"].contains(part) && valid(preset["eyes"][part], mesh["weights"].size(), 0.f))
                mesh["weights"] = preset["eyes"][part];
        }
        if (preset.contains("appearance"))
            for (auto& material : m_Document.Model["materials"])
            {
                const auto name = Name(material,"");
                if (!(name == "Skin" || name == "Eyes" || name == "Iris" || name == "Pupil" ||
                      name == "Lips" || name == "Hair") || !preset["appearance"].contains(name))
                    continue;
                const auto& source = preset["appearance"][name];
                auto& dest = material["pbrMetallicRoughness"];
                if (source.contains("baseColorFactor") && valid(source["baseColorFactor"], 4, 0.f))
                    dest["baseColorFactor"] = source["baseColorFactor"];
                if (source.contains("roughnessFactor") && source["roughnessFactor"].is_number() &&
                    source["roughnessFactor"] >= 0 && source["roughnessFactor"] <= 1)
                    dest["roughnessFactor"] = source["roughnessFactor"];
            }
    }
    if (preset.contains("exposure") && preset["exposure"].is_number())
        m_View.Exposure = std::clamp(preset["exposure"].get<float>(), .2f, 2.f);
    if (preset.contains("gaze") && valid(preset["gaze"], 2, -1.f))
    {
        m_EyeMode = 0;
        m_View.Gaze = {preset["gaze"][0].get<float>(), preset["gaze"][1].get<float>()};
    }
    m_History.Commit();
    Refresh();
}

void HumanoidPanel::LoadDrawing()
{
    const auto path = Platform::SelectFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Reference", "*.png");
    if (path.empty())
        return;
    std::string bytes;
    if (!ReadFileTextShared(path, bytes))
        return Status("Could not read the file.");
    auto photo = Image::Decode8({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()},
                                "Character reference", Image::DecodeChannels::Rgba);
    if (!photo.Valid)
        return Status("Choose a readable PNG reference.");
    m_View.Drawing() = {};
    m_View.Drawing().Photo = std::move(photo);
    m_View.Reference = true;
    Refresh();
}

void HumanoidPanel::UpdateToeOutlineTexture()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* ui = GetOwnerManager();
    if (!services || !ui)
        return;
    if (m_ToeOutlineTextureName.empty())
        m_ToeOutlineTextureName = "humanoid-toe-" + GUID::Generate().ToString();
    const auto f = FootFeatures::Read(m_Document.Model);
    constexpr int kW = 280, kH = 124;
    const auto pixels = RenderToeOutlineDiagram(f, kW, kH);
    const Rendering::TextureMipUploadEntry mip{pixels.data(), pixels.size(), static_cast<uint32>(kW), static_cast<uint32>(kH)};
    std::string reason;
    const auto texture = services->Textures().CreateTextureFromMips(
        Rendering::TextureFormat::RGBA8_SRGB, std::span(&mip, 1), "HumanoidToeOutline", reason);
    if (!texture.IsValid())
        return;
    ui->SetExternalTexture(m_ToeOutlineTextureName, texture, kW, kH, UI::UITextureSpace::SrgbAuthored());
    if (m_ToeOutlineTexture.IsValid())
        services->Textures().DiscardTextureDeferred(m_ToeOutlineTexture);
    m_ToeOutlineTexture = texture;
}

UIElement* HumanoidPanel::AddPreviewCard(UIElement& grid, const std::string& resourceName, const std::string& label,
                                          std::function<void()> onClick, bool twoCol, bool selected,
                                          const std::string& rightBadge, const std::string& imagePath)
{
    auto card = std::make_unique<UIElement>();
    card->AddClass("humanoid-card");
    card->AddClass(twoCol ? "humanoid-card-2" : "humanoid-card-3");
    if (selected)
        card->AddClass("humanoid-on");
    card->SetTooltip(label);

    auto thumb = std::make_unique<UIElement>();
    thumb->AddClass("humanoid-card-thumb");
    if (!resourceName.empty())
    {
        UI::Layout::SetBackgroundResourceName(*thumb, resourceName);
        thumb->Style().Set(Style::BackgroundSize, BackgroundSizeValue{BackgroundSizeMode::Cover});
    }
    else if (!imagePath.empty())
    {
        UI::Layout::SetBackgroundPath(*thumb, imagePath);
        thumb->Style().Set(Style::BackgroundSize, BackgroundSizeValue{BackgroundSizeMode::Cover});
    }
    auto frame = std::make_unique<UIElement>();
    frame->AddClass("humanoid-card-frame");
    thumb->AddChild(std::move(frame));
    card->AddChild(std::move(thumb));

    auto caption = std::make_unique<UIElement>();
    caption->AddClass("humanoid-card-caption");
    auto text = std::make_unique<Label>();
    text->AddClass("humanoid-card-label");
    text->SetText(label);
    caption->AddChild(std::move(text));
    if (!rightBadge.empty())
    {
        auto plus = std::make_unique<Label>();
        plus->AddClass("humanoid-card-plus");
        plus->SetText(rightBadge);
        caption->AddChild(std::move(plus));
    }
    card->AddChild(std::move(caption));

    auto* raw = card.get();
    card->RegisterEventHandler(kEventMouseDown, [onClick = std::move(onClick)](UIEvent& e) {
        if (e.Button != Input::kMouseButton_Left)
            return;
        if (onClick)
            onClick();
        e.Stop();
    });
    grid.AddChild(std::move(card));
    return raw;
}

void HumanoidPanel::EnsureGarmentCatalogThumbnails()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* ui = GetOwnerManager();
    if (!services || !ui)
        return;
    const auto catalog = BuiltinGarmentCatalog();
    for (size_t i = 0; i < catalog.size(); ++i)
    {
        if (m_GarmentCatalogThumbs[i].IsValid())
            continue;
        m_GarmentCatalogThumbNames[i] = "humanoid-garment-cat-" + std::to_string(i) + "-" + GUID::Generate().ToString().substr(0, 6);
        const auto pixels = RenderCatalogGarmentThumbnail(catalog[i], 216, 104);
        const Rendering::TextureMipUploadEntry mip{pixels.data(), pixels.size(), 216u, 104u};
        std::string reason;
        const auto tex = services->Textures().CreateTextureFromMips(
            Rendering::TextureFormat::RGBA8_SRGB, std::span(&mip, 1), "HumanoidGarmentThumb", reason);
        if (!tex.IsValid())
            continue;
        ui->SetExternalTexture(m_GarmentCatalogThumbNames[i], tex, 216, 104, UI::UITextureSpace::SrgbAuthored());
        m_GarmentCatalogThumbs[i] = tex;
    }
}

void HumanoidPanel::EnsureShippedFootThumbnails()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* ui = GetOwnerManager();
    if (!services || !ui)
        return;
    const auto presets = ShippedFootPresets();
    for (size_t i = 0; i < presets.size(); ++i)
    {
        if (m_ShippedFootThumbs[i].IsValid())
            continue;
        m_ShippedFootThumbNames[i] = "humanoid-foot-preset-" + std::to_string(i) + "-" + GUID::Generate().ToString().substr(0, 6);
        auto doc = MakeStarterRig();
        StarterSettings st;
        ApplyShippedFootPreset(doc, presets[i], true);
        CharacterPreview preview;
        preview.Width = 112;
        preview.Height = 76;
        preview.Frame = "Feet";
        preview.Yaw = 28.f;
        preview.Pitch = 16.f;
        if (!preview.Load(doc))
            continue;
        const auto& pixels = preview.Render(doc, st, "Feet");
        const Rendering::TextureMipUploadEntry mip{pixels.data(), pixels.size(), 112u, 76u};
        std::string reason;
        const auto tex = services->Textures().CreateTextureFromMips(
            Rendering::TextureFormat::RGBA8_SRGB, std::span(&mip, 1), "HumanoidFootThumb", reason);
        if (!tex.IsValid())
            continue;
        ui->SetExternalTexture(m_ShippedFootThumbNames[i], tex, 112, 76, UI::UITextureSpace::SrgbAuthored());
        m_ShippedFootThumbs[i] = tex;
    }
}

void HumanoidPanel::AddFeetWorkspace(UIElement& fields)
{
    auto& topActions = ToolRow(fields);
    ToolIconButton(topActions, "humanoid-option", "humanoid-icon-reset", "Reset feet", [this] {
        m_History.Begin(m_Undo, "Reset feet");
        FootFeatures def;
        def.Write(m_Document.Model);
        m_History.Commit();
        m_Dirty = true;
        Refresh();
    });
    ToolIconButton(topActions, "humanoid-option", "humanoid-icon-save", "Save", [this] {
        if (auto* btn = FindById<Button>("SaveCharacter"_sid).Get())
            btn->TriggerClick();
    });

    auto& tabs = ToolRow(fields, "inspector-subtab-row");
    constexpr const char* kFeetTabs[] = {"Shape", "Pose", "Measure"};
    for (int i = 0; i < 3; ++i)
    {
        auto* b = ToolButton(tabs, "segmented-button", kFeetTabs[i], [this, i] {
            m_FeetTab = i;
            Refresh();
        });
        b->SetId("HFeetTab_" + std::string(kFeetTabs[i]));
        if (m_FeetTab == i)
            b->AddClass("segmented-button-selected");
    }

    auto filter = std::make_unique<SearchFieldWithFilter>();
    filter->AddClass("humanoid-filter-field");
    filter->SetId("FeetControlFilter");
    filter->SetPlaceholder("Filter controls");
    filter->SetValue(m_ControlFilter);
    auto onFilter = [this](const std::string& val) {
        if (m_ControlFilter == val)
            return;
        m_ControlFilter = val;
        PostAction([this] { Refresh(); });
    };
    filter->SetOnQueryChanging(onFilter);
    filter->SetOnQueryChanged(onFilter);
    fields.AddChild(std::move(filter));

    auto f = FootFeatures::Read(m_Document.Model);
    if (m_FeetTab == 0) // Shape
    {
        auto& idSec = Section(fields, "Foot identity", "humanoid-symbol-feet");
        EnsureShippedFootThumbnails();
        const auto presets = ShippedFootPresets();
        auto& pGrid = ToolRow(idSec);
        pGrid.AddClass("humanoid-card-grid");
        for (size_t i = 0; i < presets.size(); ++i)
        {
            const auto preset = presets[i];
            AddPreviewCard(
                pGrid,
                m_ShippedFootThumbs[i].IsValid() ? m_ShippedFootThumbNames[i] : std::string{},
                preset.Name,
                [this, preset] {
                    m_History.Begin(m_Undo, std::string("Apply foot preset ") + preset.Name);
                    ApplyShippedFootPreset(m_Document, preset, FootFeatures::Read(m_Document.Model).IncludeToePose);
                    m_History.Commit();
                    m_Dirty = true;
                    Refresh();
                },
                false, false);
        }
        auto* incRow = InspectorUI::AddRow(&idSec);
        InspectorUI::AddLabel(incRow, "Include toe pose");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(incRow), f.IncludeToePose)
            ->SetOnValueChanged([this](bool on) {
                auto cur = FootFeatures::Read(m_Document.Model);
                cur.IncludeToePose = on;
                cur.Write(m_Document.Model);
            });

        auto& quickSec = Section(fields, "Quick shapes");
        auto& qRow = ToolRow(quickSec, "inspector-subtab-row");
        static constexpr const char* kQuick[] = {"Slender", "Curled", "Rounded"};
        for (int i = 0; i < 3; ++i)
        {
            const char* label = kQuick[i];
            auto* b = ToolButton(qRow, "segmented-button", label, [this, i, label] {
                auto cur = FootFeatures::Read(m_Document.Model);
                m_History.Begin(m_Undo, std::string("Foot quick shape ") + label);
                ApplyFootQuickShape(cur, i);
                cur.Write(m_Document.Model);
                m_History.Commit();
                m_Dirty = true;
                Refresh();
            });
            const bool active =
                (i == 0 && f.ForefootWidth <= 0.30f && f.ToeCurl < 0.25f) ||
                (i == 1 && f.ToeCurl >= 0.45f) ||
                (i == 2 && f.ForefootWidth >= 0.65f && f.ToeCurl < 0.25f);
            if (active)
                b->AddClass("segmented-button-selected");
        }

        auto& toeSec = Section(fields, "Toe outline");
        auto& preRow = ToolRow(toeSec, "inspector-subtab-row");
        static constexpr const char* kToePre[] = {"Tapered", "Second leads", "Level front"};
        for (int i = 0; i < 3; ++i)
        {
            const char* label = kToePre[i];
            auto* b = ToolButton(preRow, "segmented-button", label, [this, i, label] {
                auto cur = FootFeatures::Read(m_Document.Model);
                m_History.Begin(m_Undo, std::string("Toe outline ") + label);
                ApplyToeOutlinePreset(cur, i);
                cur.Write(m_Document.Model);
                m_History.Commit();
                m_Dirty = true;
                Refresh();
            });
            b->SetId("HToePreset_" + std::to_string(i));
            const float t1 = f.ToeOffsetsMm[1], t2 = f.ToeOffsetsMm[2];
            const bool active =
                (i == 0 && t1 < -2.f && t2 < -8.f) ||
                (i == 1 && t1 > 4.f) ||
                (i == 2 && std::abs(t1) <= 2.5f && std::abs(t2 + 2.f) <= 3.f);
            if (active)
                b->AddClass("segmented-button-selected");
        }

        UpdateToeOutlineTexture();
        auto pad = std::make_unique<UIElement>();
        pad->SetId("ToeOutlinePad");
        pad->AddClass("humanoid-toe-pad");
        if (!m_ToeOutlineTextureName.empty())
            UI::Layout::SetBackgroundResourceName(*pad, m_ToeOutlineTextureName);
        UIElement* padRaw = pad.get();
        toeSec.AddChild(std::move(pad));
        auto& readouts = ToolRow(toeSec, "humanoid-toe-readouts");
        std::array<Label*, 5> mmLabels{};
        for (int i = 0; i < 5; ++i)
        {
            auto lbl = std::make_unique<Label>();
            lbl->SetText(i == 0 ? "Big" : std::format("{:+.1f}", f.ToeOffsetsMm[i]));
            lbl->AddClass("humanoid-toe-mm");
            mmLabels[i] = lbl.get();
            readouts.AddChild(std::move(lbl));
        }
        for (int i = 1; i < 5; ++i)
        {
            auto dot = std::make_unique<UIElement>();
            dot->AddClass("humanoid-teeth-handle");
            dot->SetTooltip("Toe " + std::to_string(i + 1) + " offset (drag up/down in mm)");
            dot->Style()
                .Set(Style::PositionLeft, StyleLength::Percent((0.12f + 0.19f * i) * 100.f - 2.5f))
                .Set(Style::PositionTop, StyleLength::Percent(ToeOutlineNormY(f.ToeOffsetsMm[i]) * 100.f - 5.5f));
            UIElement* dotRaw = dot.get();
            Label* lblRaw = mmLabels[i];
            dot->RegisterEventHandler(kEventMouseDown, [this, i, dotRaw](UIEvent& e) {
                if (e.Button != 0)
                    return;
                m_ToeDragIndex = i;
                m_ToeDragStartY = e.Y;
                m_ToeDragStartMm = FootFeatures::Read(m_Document.Model).ToeOffsetsMm[i];
                dotRaw->AddClass("active");
                if (auto* ui = dotRaw->GetOwnerManager())
                    ui->CaptureMouse(dotRaw);
                e.Stop();
            });
            dot->RegisterEventHandler(kEventMouseMove, [this, i, padRaw, dotRaw, lblRaw](UIEvent& e) {
                if (m_ToeDragIndex != i)
                    return;
                const float h = std::max(40.f, padRaw->GetLayoutHeight());
                const float dMm = -((e.Y - m_ToeDragStartY) / h) * (35.f / 0.36f);
                const float nextMm = std::clamp(m_ToeDragStartMm + dMm, -35.f, 25.f);
                auto cur = FootFeatures::Read(m_Document.Model);
                cur.ToeOffsetsMm[i] = nextMm;
                cur.Write(m_Document.Model);
                dotRaw->Style().Set(Style::PositionTop, StyleLength::Percent(ToeOutlineNormY(nextMm) * 100.f - 5.5f));
                if (lblRaw)
                    lblRaw->SetText(std::format("{:+.1f}", nextMm));
                UpdateToeOutlineTexture();
                m_Dirty = true;
                e.Stop();
            });
            dot->RegisterEventHandler(kEventMouseUp, [this, i, dotRaw](UIEvent& e) {
                if (m_ToeDragIndex != i)
                    return;
                m_ToeDragIndex = -1;
                dotRaw->RemoveClass("active");
                if (auto* ui = dotRaw->GetOwnerManager())
                    ui->ReleaseMouseCapture();
                m_History.Commit();
                e.Stop();
            });
            padRaw->AddChild(std::move(dot));
        }
        Caption(toeSec, "Drag each tip. Values in mm from the big toe.");

        auto& shapeSec = Section(fields, "Foot shape");
        Control(shapeSec, "Arch height", f.ArchHeight, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.ArchHeight = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "feet");
        Control(shapeSec, "Instep height", f.InstepHeight, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.InstepHeight = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "feet");
        Control(shapeSec, "Forefoot width", f.ForefootWidth, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.ForefootWidth = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "feet");
        Control(shapeSec, "Toe spread", f.ToeSpread, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.ToeSpread = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "feet");

        if (m_Settings.Detailed)
            AddDigits(fields);
        AddMorphs(Section(fields, "Feet"));
        AddMaterials(fields);
    }
    else if (m_FeetTab == 1) // Pose
    {
        auto& sec = Section(fields, "Foot & toe pose");
        Control(sec, "Toe curl", f.ToeCurl, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.ToeCurl = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "feet");
        Control(sec, "Toe spread", f.ToeSpread, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.ToeSpread = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "feet");
        Control(sec, "Ankle pitch", f.AnklePitch, [this](float v) {
            auto cur = FootFeatures::Read(m_Document.Model);
            cur.AnklePitch = v;
            cur.Write(m_Document.Model);
        }, -30.f, 30.f, "feet");
        AddMorphs(Section(fields, "Feet"));
    }
    else // Measure
    {
        auto& sec = Section(fields, "Foot measurements");
        const auto m = ComputeFootMeasurements(m_Document, f);
        InspectorUI::AddReadoutRow(&sec, "Foot length", "", std::format("{:.1f} mm", m.LengthMm), nullptr);
        InspectorUI::AddReadoutRow(&sec, "Forefoot width", "", std::format("{:.1f} mm", m.ForefootWidthMm), nullptr);
        InspectorUI::AddReadoutRow(&sec, "Instep height", "", std::format("{:.1f} mm", m.InstepHeightMm), nullptr);
        InspectorUI::AddReadoutRow(&sec, "EU size", "", std::format("{:.1f}", m.EuSize), nullptr);
        InspectorUI::AddReadoutRow(&sec, "US size", "", std::format("{:.1f}", m.UsSize), nullptr);
        for (int i = 1; i < 5; ++i)
            InspectorUI::AddReadoutRow(&sec, "Toe " + std::to_string(i + 1) + " offset", "",
                                       std::format("{:+.1f} mm", m.ToeOffsetsMm[i]), nullptr);
    }
}

void HumanoidPanel::AddDigits(UIElement& fields)
{
    const bool hands = m_Page == "Hands";
    auto& section = Section(fields, hands ? "Hand details" : "Foot details");
    {
        auto& bar = ToolRow(section, "inspector-subtab-row");
        for (bool right : {false, true})
        {
            auto* button = ToolButton(bar, "segmented-button", right ? "Right" : "Left", [this,right] {
                m_View.RightHand = right;
                m_View.Frame.clear();
                m_View.Pan = {};
                Refresh();
            });
            if (right == m_View.RightHand)
                button->AddClass("segmented-button-selected");
        }
    }
    if (hands)
    {
        auto* row = InspectorUI::AddRow(&section);
        InspectorUI::AddLabel(row, "Show guide");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_View.Guide)->SetOnValueChanged([this](bool on) {
            m_View.Guide = on;
            m_Dirty = true;
        });
        Caption(section, "Rest pose guide from wrist through knuckle to tip");
    }
    const auto shape = DigitDetail::Read(m_Document.Model);
    constexpr const char* labels[] = {"Nail extension", "Nail width", "Knuckle relief"};
    for (int i = 0; i < (hands ? 3 : 2); ++i)
        Control(section, labels[i], shape[i], [this,i](float value) {
            auto d = DigitDetail::Read(m_Document.Model);
            d[i] = value;
            m_Document.Model["asset"]["extras"]["digits"] = {d.x,d.y,d.z};
        }, 0, 1, hands ? "hands" : "feet");
    InspectorUI::AddReadoutRow(&section, "Nail overlaps", "Pairs of nail bounds that intersect", "—", nullptr)
        ->SetId("NailContacts");
    Caption(section, "Nail shape and polish apply to both hands and feet.");
    auto* include = InspectorUI::AddRow(&section);
    InspectorUI::AddLabel(include, "Include pose");
    InspectorUI::AddToggle(InspectorUI::AddFieldContainer(include),m_IncludePose)->SetOnValueChanged(
        [this](bool on) { m_IncludePose = on; });
    auto& actions = ToolRow(section);
    const auto folder = FaceFolder(false).parent_path() / (hands ? "Hands" : "Feet");
    const auto page = m_Page;
    ToolIconButton(actions, "humanoid-option", "humanoid-icon-save", "Save preset…", [this,folder,page] {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        const auto path = Platform::SaveFile(folder, "Digit preset", "*.json");
        if (path.empty())
            return;
        const auto d = DigitDetail::Read(m_Document.Model);
        Json preset{{"page",page},{"digits",{d.x,d.y,d.z}}};
        const auto& extras = m_Document.Model["asset"]["extras"];
        if (extras.contains("profiles"))
            preset["profiles"] = extras["profiles"];
        for (const auto& mesh : m_Document.Model["meshes"])
            if (PageFor(Name(mesh, "")) == page && mesh.contains("weights"))
                preset["weights"][Name(mesh, "")] = mesh["weights"];
        if (!FileSystem::ReplaceFileContents(path, preset.dump()))
            Status("Could not save this preset.");
    });
    ToolIconButton(actions, "humanoid-option", "humanoid-icon-open", "Load preset…", [this,folder,page] {
        const auto path = Platform::SelectFile(folder, "Digit preset", "*.json");
        if (path.empty())
            return;
        std::string bytes;
        if (!ReadFileTextShared(path, bytes) || bytes.size() > 16384)
            return Status("Could not read the preset.");
        auto data = Json::parse(bytes, nullptr, false);
        auto valid = [](const Json& values, size_t count) {
            return values.is_array() && values.size() == count &&
                std::ranges::all_of(values, [](const Json& v) { return v.is_number() && v >= 0 && v <= 1; });
        };
        if (!data.is_object() || data["page"] != page || !valid(data["digits"], 3) || !data["weights"].is_object())
            return Status("Choose a matching preset.");
        auto& meshes = m_Document.Model["meshes"];
        for (const auto& mesh : meshes)
            if (PageFor(Name(mesh,"")) == page && mesh.contains("weights") &&
                !valid(data["weights"][Name(mesh,"")], mesh["weights"].size()))
                return Status("This preset has incompatible controls.");
        if (data.contains("profiles"))
        {
            if (!data["profiles"].is_object() || data["profiles"].size() > 32)
                return Status("Invalid digit profiles.");
            for (const auto& values : data["profiles"])
                if (!valid(values,8))
                    return Status("Invalid digit profile.");
        }
        m_History.Begin(m_Undo, "Apply digit preset");
        for (auto& mesh : meshes)
        {
            const auto part = Name(mesh,"");
            if (PageFor(part) != page)
                continue;
            if (mesh.contains("weights") && (m_IncludePose || part.ends_with(" hand") || part.ends_with(" foot")))
                mesh["weights"] = data["weights"][part];
            if (data.contains("profiles") && data["profiles"].contains(part))
            {
                auto values = data["profiles"][part];
                if (!m_IncludePose && part.find("finger ") != std::string::npos)
                    values[0] = DigitDetail::ProfileFor(m_Document.Model,part)[0];
                m_Document.Model["asset"]["extras"]["profiles"][part] = values;
            }
        }
        m_Document.Model["asset"]["extras"]["digits"] = data["digits"];
        m_History.Commit();
        Refresh();
    });
    const std::string side = m_View.RightHand ? "Right " : "Left ";
    auto& detail = Section(fields, hands ? "Finger shape" : "Toe shape");
    auto& tabs = ToolRow(detail,"inspector-subtab-row");
    constexpr const char* fingers[] = {"Little","Ring","Middle","Index","Thumb"};
    constexpr const char* toes[] = {"Big","2","3","4","5"};
    for (int i = 0; i < 5; ++i)
    {
        auto* button = ToolButton(tabs,"segmented-button",hands ? fingers[i] : toes[i],[this,i] {
            m_DigitIndex = i;
            Refresh();
        });
        if (i == m_DigitIndex)
            button->AddClass("segmented-button-selected");
    }
    const auto part = side + (hands && m_DigitIndex == 4 ? std::string("thumb") :
        (hands ? "finger " : "toe ") + std::to_string(m_DigitIndex + 1));
    auto slider = [this,hands](UIElement& panel,const std::string& name,const char* title,int index) {
        Control(panel,title,DigitDetail::ProfileFor(m_Document.Model,name)[index],[this,name,index](float v) {
            auto values = DigitDetail::ProfileFor(m_Document.Model,name);
            values[index] = v;
            m_Document.Model["asset"]["extras"]["profiles"][name] = values;
        },0,1,hands ? "hands" : "feet");
    };
    if (hands && m_DigitIndex != 4)
    {
        slider(detail,part,"Bend",0);
        slider(detail,part,"Bend location",1);
        slider(detail,part,"Shaft taper",2);
        slider(detail,part,"Joint width",3);
    }
    slider(detail,part,"Free edge",4);
    slider(detail,part,"Plate width",5);
    slider(detail,part,"Tip taper",6);
    slider(detail,part,"Curvature",7);
    InspectorUI::AddActionButton(&detail,"humanoid-template","Reset digit",[this,part] {
        m_History.Begin(m_Undo,"Reset digit");
        m_Document.Model["asset"]["extras"]["profiles"][part] = DigitDetail::Profile{};
        m_History.Commit();
        Refresh();
    });
    if (hands)
    {
        auto& surface = Section(fields,"Hand surface");
        slider(surface,side+"hand","Tendons",0);
        slider(surface,side+"hand","Veins",1);
        slider(surface,side+"hand","Warmth",2);
    }
}

void HumanoidPanel::UpdateTeethDiagramTexture()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* ui = GetOwnerManager();
    if (!services || !ui)
        return;
    if (m_TeethTextureName.empty())
        m_TeethTextureName = "humanoid-teeth-" + GUID::Generate().ToString();
    const auto ff = FaceFeatures::Read(m_Document.Model);
    constexpr int kW = 280, kH = 148;
    const auto pixels = RenderTeethArchDiagram(ff, kW, kH);
    const Rendering::TextureMipUploadEntry mip{pixels.data(), pixels.size(), static_cast<uint32>(kW), static_cast<uint32>(kH)};
    std::string reason;
    const auto texture = services->Textures().CreateTextureFromMips(
        Rendering::TextureFormat::RGBA8_SRGB, std::span(&mip, 1), "HumanoidTeeth", reason);
    if (!texture.IsValid())
        return;
    ui->SetExternalTexture(m_TeethTextureName, texture, kW, kH, UI::UITextureSpace::SrgbAuthored());
    if (m_TeethTexture.IsValid())
        services->Textures().DiscardTextureDeferred(m_TeethTexture);
    m_TeethTexture = texture;
}

void HumanoidPanel::EnsureShippedFaceThumbnails()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* ui = GetOwnerManager();
    if (!services || !ui)
        return;
    const std::string modelKey = m_Starter ? std::string("starter") : (m_Name + ":" + std::to_string(m_View.MeshCount()));
    if (m_FaceThumbModelKey != modelKey)
    {
        for (size_t i = 0; i < m_ShippedFaceThumbs.size(); ++i)
        {
            if (!m_ShippedFaceThumbNames[i].empty())
            {
                ui->RemoveExternalTexture(m_ShippedFaceThumbNames[i]);
                m_ShippedFaceThumbNames[i].clear();
            }
            if (m_ShippedFaceThumbs[i].IsValid())
            {
                services->Textures().DiscardTextureDeferred(m_ShippedFaceThumbs[i]);
                m_ShippedFaceThumbs[i] = {};
            }
        }
        m_FaceThumbModelKey = modelKey;
    }
    const auto presets = ShippedFacePresets();
    const bool useActiveImported = !m_Starter && m_View.ImportedFace && !m_View.Face;
    const int savedW = m_View.Width, savedH = m_View.Height;
    const float savedExp = m_View.Exposure, savedYaw = m_View.Yaw, savedPitch = m_View.Pitch, savedZoom = m_View.Zoom;
    const glm::vec2 savedPan = m_View.Pan;
    const std::string savedFrame = m_View.Frame;
    Json savedModel;
    if (useActiveImported)
        savedModel = m_Document.Model;
    for (size_t i = 0; i < presets.size(); ++i)
    {
        if (m_ShippedFaceThumbs[i].IsValid())
            continue;
        m_ShippedFaceThumbNames[i] = "humanoid-face-preset-" + std::to_string(i) + "-" + GUID::Generate().ToString().substr(0, 6);
        uint32 thumbW = 112u, thumbH = 76u;
        std::vector<uint8> pixels;
        if (useActiveImported)
        {
            thumbW = 80u;
            thumbH = 56u;
            m_Document.Model = savedModel;
            float exp = 1.f;
            ApplyShippedFacePreset(m_Document, presets[i], true, exp);
            m_View.Width = int(thumbW);
            m_View.Height = int(thumbH);
            m_View.Exposure = exp;
            m_View.Yaw = 0.f;
            m_View.Pitch = 0.f;
            m_View.Zoom = 1.f;
            m_View.Pan = {};
            m_View.Frame = "Face";
            pixels = m_View.Render(m_Document, m_Settings, "Face", nullptr, EngineCore::GetInstance().FindJobSystem());
        }
        else
        {
            auto doc = MakeStarterRig();
            StarterSettings st;
            float exp = 1.f;
            ApplyShippedFacePreset(doc, presets[i], true, exp);
            CharacterPreview preview;
            preview.Width = int(thumbW);
            preview.Height = int(thumbH);
            preview.Exposure = exp;
            preview.Frame = "Face";
            if (!preview.Load(doc))
                continue;
            pixels = preview.Render(doc, st, "Face");
        }
        const Rendering::TextureMipUploadEntry mip{pixels.data(), pixels.size(), thumbW, thumbH};
        std::string reason;
        const auto tex = services->Textures().CreateTextureFromMips(
            Rendering::TextureFormat::RGBA8_SRGB, std::span(&mip, 1), "HumanoidFaceThumb", reason);
        if (!tex.IsValid())
            continue;
        ui->SetExternalTexture(m_ShippedFaceThumbNames[i], tex, int(thumbW), int(thumbH), UI::UITextureSpace::SrgbAuthored());
        m_ShippedFaceThumbs[i] = tex;
    }
    if (useActiveImported)
    {
        m_Document.Model = std::move(savedModel);
        m_View.Width = savedW;
        m_View.Height = savedH;
        m_View.Exposure = savedExp;
        m_View.Yaw = savedYaw;
        m_View.Pitch = savedPitch;
        m_View.Zoom = savedZoom;
        m_View.Pan = savedPan;
        m_View.Frame = savedFrame;
    }
}

void HumanoidPanel::AddFaceWorkspace(UIElement& fields)
{
    // Top reset/save header row
    auto& topActions = ToolRow(fields);
    ToolIconButton(topActions, "humanoid-option", "humanoid-icon-reset", "Reset face", [this] {
        m_History.Begin(m_Undo, "Reset face");
        FaceFeatures neutral;
        neutral.Write(m_Document.Model);
        if (m_View.Face && m_Document.Model.contains("face"))
            m_Document.Model["face"] = std::vector<float>(FaceShape::Labels.size(), 0.f);
        else if (!m_Starter && m_View.ImportedFace)
            m_Document.Model["asset"]["extras"]["luciaFace"] = std::vector<float>(FaceShape::Labels.size(), 0.f);
        else if (m_Starter)
        {
            for (auto& mesh : m_Document.Model["meshes"])
                if (IsFacePart(Name(mesh, "")) && mesh.contains("weights"))
                    mesh["weights"] = std::vector<float>(mesh["weights"].size(), 0.f);
        }
        m_History.Commit();
        Refresh();
    });
    ToolIconButton(topActions, "humanoid-option", "humanoid-icon-save", "Save", [this] {
        if (auto* btn = FindById<Button>("SaveCharacter"_sid).Get())
            btn->TriggerClick();
    });

    // 2x4 subtab grid matching upstream Face workflow
    static constexpr const char* kFaceTabs[] = {
        "Shape", "Precision", "Transform", "Sculpt", "Blend", "Features", "Expression", "Measure"};
    static constexpr const char* kFaceTabIcons[] = {
        "humanoid-icon-tab-shape", "humanoid-icon-tab-precision", "humanoid-icon-tab-transform",
        "humanoid-icon-tab-sculpt", "humanoid-icon-tab-blend", "humanoid-icon-tab-features",
        "humanoid-icon-tab-expression", "humanoid-icon-tab-measure"};
    auto& grid = ToolRow(fields, "humanoid-subtab-grid");
    for (int i = 0; i < 8; ++i)
    {
        auto* btn = ToolIconButton(grid, "segmented-button", kFaceTabIcons[i], kFaceTabs[i], [this, i] {
            m_FaceTab = i;
            if (i == 5 && m_FaceFeatureTab == 0 && m_Starter)
                m_View.Frame = "Mouth";
            else if (i != 5 && m_View.Frame == "Mouth")
                m_View.Frame = "Face";
            Refresh();
        });
        btn->AddClass("humanoid-subtab-btn");
        btn->SetId("HFaceTab_" + std::string(kFaceTabs[i]));
        btn->SetTooltip(kFaceTabs[i]);
        if (m_FaceTab == i)
            btn->AddClass("segmented-button-selected");
    }

    // Filter controls input (available across Face subtabs)
    auto filter = std::make_unique<SearchFieldWithFilter>();
    filter->AddClass("humanoid-filter-field");
    filter->SetId("FaceControlFilter");
    filter->SetPlaceholder("Filter controls");
    filter->SetValue(m_ControlFilter);
    auto onFilter = [this](const std::string& val) {
        if (m_ControlFilter == val)
            return;
        m_ControlFilter = val;
        PostAction([this] { Refresh(); });
    };
    filter->SetOnQueryChanging(onFilter);
    filter->SetOnQueryChanged(onFilter);
    fields.AddChild(std::move(filter));

    if (m_FaceTab == 0)
        AddFaceShapeTab(fields);
    else if (m_FaceTab == 5)
        AddFaceFeaturesTab(fields);
    else
        AddFaceOtherTabs(fields);
}

void HumanoidPanel::AddFaceShapeTab(UIElement& fields)
{
    if (m_View.Face || m_Starter || m_View.ImportedFace)
    {
        auto& library = Section(fields, "Face presets", "humanoid-symbol-face");
        auto& actions = ToolRow(library);
        const auto folder = FaceFolder(bool(m_View.Face));
        ToolIconButton(actions, "humanoid-option", "humanoid-icon-open", "Import face…", [this, folder] {
            auto path = Platform::SelectFile(folder, "Humanoid face", "*.json");
            if (!path.empty())
                ApplyFace(path);
        });
        ToolIconButton(actions, "humanoid-option", "humanoid-icon-save", "Save current", [this, folder] {
            Json shape;
            if (m_View.Face)
                shape = m_Document.Model.at("face");
            else if (m_Starter)
            {
                for (const auto& mesh : m_Document.Model["meshes"])
                    if (IsFacePart(Name(mesh, "")) && mesh.contains("weights"))
                        shape[Name(mesh, "")] = mesh["weights"];
            }
            else if (m_Document.Model.contains("asset") && m_Document.Model["asset"].is_object() &&
                     m_Document.Model["asset"].contains("extras") && m_Document.Model["asset"]["extras"].is_object())
                shape = m_Document.Model["asset"]["extras"].value("luciaFace", Json::array());
            Json data{{"type", m_View.Face ? "dna-face-1" : "starter-face-1"}, {"shape", shape},
                      {"exposure", m_View.Exposure}, {"gaze", {m_View.Gaze.x, m_View.Gaze.y}}};
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            const auto key = GUID::Generate().ToString();
            if (error || !FileSystem::ReplaceFileContents(folder / (key + ".json"), data.dump()))
                return Status("Could not write the local face preset.");
            const auto& pixels = m_View.Render(m_Document, m_Settings, "Face");
            (void)Image::WritePngFile(folder / (key + ".png"), pixels, m_View.Width, m_View.Height);
            Refresh();
        });

        EnsureShippedFaceThumbnails();
        const auto presets = ShippedFacePresets();
        auto& presetGrid = ToolRow(library);
        presetGrid.AddClass("humanoid-card-grid");
        for (size_t i = 0; i < presets.size(); ++i)
        {
            const auto preset = presets[i];
            AddPreviewCard(
                presetGrid,
                m_ShippedFaceThumbs[i].IsValid() ? m_ShippedFaceThumbNames[i] : std::string{},
                preset.Name,
                [this, preset] {
                    m_History.Begin(m_Undo, std::string("Apply face preset ") + preset.Name);
                    ApplyShippedFacePreset(m_Document, preset, m_IncludeSavedLighting, m_View.Exposure);
                    m_History.Commit();
                    m_Dirty = true;
                    Refresh();
                },
                false, false);
        }
        std::error_code error;
        for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        {
            const auto path = it->path();
            if (path.extension() != ".json" || !it->is_regular_file(error))
                continue;
            const auto key = PathToUtf8(path.stem());
            auto image = path;
            image.replace_extension(".png");
            AddPreviewCard(
                presetGrid,
                std::string{},
                "#" + key.substr(0, 4),
                [this, path] { ApplyFace(path); },
                false, false, {},
                std::filesystem::is_regular_file(image, error) ? PathToUtf8(image) : std::string{});
        }

        auto* lightRow = InspectorUI::AddRow(&library);
        InspectorUI::AddLabel(lightRow, "Include saved lighting");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(lightRow), m_IncludeSavedLighting)
            ->SetOnValueChanged([this](bool on) { m_IncludeSavedLighting = on; });
    }

    auto ff = FaceFeatures::Read(m_Document.Model);
    auto& balance = Section(fields, "Face balance", "humanoid-symbol-face");
    auto* balRow = InspectorUI::AddRow(&balance);
    InspectorUI::AddLabel(balRow, "Face balance");
    InspectorUI::AddToggle(InspectorUI::AddFieldContainer(balRow), ff.FaceBalance)
        ->SetOnValueChanged([this](bool on) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.FaceBalance = on;
            m_History.Begin(m_Undo, "Toggle face balance");
            cur.Write(m_Document.Model);
            m_History.Commit();
            m_Dirty = true;
        });
    auto& regGrid = ToolRow(balance, "humanoid-region-grid");
    for (int i = 0; i < 6; ++i)
    {
        auto* btn = ToolButton(regGrid, "humanoid-region-btn", FaceFeatures::RegionLabels[i], [this, i] {
            m_FaceRegion = i;
            Refresh();
        });
        if (m_FaceRegion == i)
            btn->AddClass("humanoid-on");
    }
    Control(balance, FaceFeatures::RegionLabels[m_FaceRegion], ff.Regions[m_FaceRegion], [this](float v) {
        auto cur = FaceFeatures::Read(m_Document.Model);
        cur.Regions[m_FaceRegion] = v;
        cur.Write(m_Document.Model);
    }, -1.f, 1.f, "Face");
    Control(balance, "Surface smoothing", ff.SurfaceSmoothing, [this](float v) {
        auto cur = FaceFeatures::Read(m_Document.Model);
        cur.SurfaceSmoothing = v;
        cur.Write(m_Document.Model);
    }, 0.f, 1.f, "Face");

    auto& neck = Section(fields, "Neck fit");
    Control(neck, "Neck length", ff.NeckLength, [this](float v) {
        auto cur = FaceFeatures::Read(m_Document.Model);
        cur.NeckLength = v;
        cur.Write(m_Document.Model);
    }, -1.f, 1.f, "Face");
    Control(neck, "Neck width", ff.NeckWidth, [this](float v) {
        auto cur = FaceFeatures::Read(m_Document.Model);
        cur.NeckWidth = v;
        cur.Write(m_Document.Model);
    }, -1.f, 1.f, "Face");

    auto& headParams = Section(fields, "Head parameters");
    Control(headParams, "Head scale", ff.HeadScale, [this](float v) {
        auto cur = FaceFeatures::Read(m_Document.Model);
        cur.HeadScale = v;
        cur.Write(m_Document.Model);
    }, -1.f, 1.f, "Face");

    if (m_View.Face)
    {
        auto& section = Section(fields, "Face");
        for (size_t i = 0; i < FaceShape::Labels.size(); ++i)
            Control(section, FaceShape::Labels[i], m_Document.Model.at("face")[i].get<float>(),
                    [this, i](float value) { m_Document.Model["face"][i] = value; }, -1.f, 1.f, "Face");
    }
    else if (!m_Starter && m_View.ImportedFace)
    {
        auto& extras = m_Document.Model["asset"]["extras"];
        if (!extras.is_object())
            extras = Json::object();
        if (!extras.contains("luciaFace") || !extras["luciaFace"].is_array() ||
            extras["luciaFace"].size() != FaceShape::Labels.size())
            extras["luciaFace"] = std::vector<float>(FaceShape::Labels.size(), 0.f);
        auto& section = Section(fields, "Face");
        for (size_t i = 0; i < FaceShape::Labels.size(); ++i)
        {
            const float value = extras["luciaFace"][i].is_number() ? extras["luciaFace"][i].get<float>() : 0.f;
            Control(section, FaceShape::Labels[i], value,
                    [this, i](float v) { m_Document.Model["asset"]["extras"]["luciaFace"][i] = v; },
                    -1.f, 1.f, "Face");
        }
        AddMaterials(fields);
    }
    else
    {
        AddMorphs(Section(fields, "Face"));
        AddMaterials(fields);
    }
}

void HumanoidPanel::AddFaceFeaturesTab(UIElement& fields)
{
    auto& sub = ToolRow(fields, "inspector-subtab-row");
    for (int i = 0; i < 2; ++i)
    {
        auto* btn = ToolButton(sub, "segmented-button", i == 0 ? "Teeth" : "Eyelashes", [this, i] {
            m_FaceFeatureTab = i;
            if (m_Starter)
                m_View.Frame = i == 0 ? "Mouth" : "Eyes";
            m_Dirty = true;
            Refresh();
        });
        btn->SetId(i == 0 ? "HFaceFeatureTeeth" : "HFaceFeatureEyelashes");
        if (m_FaceFeatureTab == i)
            btn->AddClass("segmented-button-selected");
    }

    auto ff = FaceFeatures::Read(m_Document.Model);
    auto addColorSwatches = [&](UIElement& section, const std::string& label, std::array<float, 3> curCol,
                                const std::vector<uint32>& palette, std::function<void(std::array<float, 3>)> apply) {
        auto* row = InspectorUI::AddRow(&section);
        InspectorUI::AddLabel(row, label);
        auto& strip = ToolRow(section);
        for (const uint32 shade : palette)
        {
            auto chip = std::make_unique<Button>();
            chip->AddClass("humanoid-chip");
            chip->Style().Set(Style::BackgroundColor, shade);
            const auto curRgb = InspectorUI::HdrColorToPickerState(
                ColorLinear(curCol[0], curCol[1], curCol[2], 1.f), 1.f).Argb;
            if ((shade & 0xffffffu) == (curRgb & 0xffffffu))
                chip->AddClass("chosen");
            chip->SetOnClick([this, shade, apply](UIEvent&) {
                const auto rgb = InspectorUI::PickerStateToHdrColor(shade, 1.f, 1.f);
                m_History.Begin(m_Undo, "Change feature color");
                apply({rgb.r, rgb.g, rgb.b});
                m_History.Commit();
                m_Dirty = true;
                Refresh();
            });
            strip.AddChild(std::move(chip));
        }
    };

    if (m_FaceFeatureTab == 0)
    {
        auto& teethSec = Section(fields, "Teeth", "humanoid-symbol-face");
        auto* showRow = InspectorUI::AddRow(&teethSec);
        InspectorUI::AddLabel(showRow, "Show teeth");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(showRow), ff.ShowTeeth)
            ->SetOnValueChanged([this](bool on) {
                auto cur = FaceFeatures::Read(m_Document.Model);
                cur.ShowTeeth = on;
                m_History.Begin(m_Undo, "Toggle teeth");
                cur.Write(m_Document.Model);
                m_History.Commit();
                m_Dirty = true;
            });
        InspectorUI::AddActionButton(&teethSec, "humanoid-template", "Focus mouth", [this] {
            m_View.Frame = "Mouth";
            m_View.Yaw = 0.f;
            m_View.Pitch = 0.f;
            m_View.Pan = {};
            m_View.Zoom = 1.f;
            m_Dirty = true;
            UpdateButtons();
        });

        auto& modes = ToolRow(teethSec, "inspector-subtab-row");
        constexpr const char* kPreviewNames[] = {"Inspect", "Smile", "Laugh"};
        for (int i = 0; i < 3; ++i)
        {
            auto* b = ToolButton(modes, "segmented-button", kPreviewNames[i], [this, i] {
                auto cur = FaceFeatures::Read(m_Document.Model);
                cur.Preview = static_cast<TeethPreviewMode>(i);
                cur.Write(m_Document.Model);
                m_Dirty = true;
                Refresh();
            });
            b->SetId("HExprMode_" + std::to_string(i));
            if (static_cast<int>(ff.Preview) == i)
                b->AddClass("segmented-button-selected");
        }

        Control(teethSec, "Jaw open", ff.JawOpen, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.JawOpen = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");

        // Interactive Teeth Arch Diagram
        UpdateTeethDiagramTexture();
        auto pad = std::make_unique<UIElement>();
        pad->SetId("TeethArchPad");
        pad->AddClass("humanoid-teeth-pad");
        if (!m_TeethTextureName.empty())
            UI::Layout::SetBackgroundResourceName(*pad, m_TeethTextureName);
        UIElement* padRaw = pad.get();
        const auto handles = TeethHandles();
        for (int hi = 0; hi < static_cast<int>(handles.size()); ++hi)
        {
            const auto spec = handles[hi];
            auto dot = std::make_unique<UIElement>();
            dot->AddClass("humanoid-teeth-handle");
            dot->SetTooltip(std::string(spec.Label) + (spec.Horizontal ? " (drag left/right)" : " (drag up/down)"));
            dot->Style()
                .Set(Style::PositionLeft, StyleLength::Percent(spec.NormX * 100.f - 2.5f))
                .Set(Style::PositionTop, StyleLength::Percent(spec.NormY * 100.f - 4.7f));
            UIElement* dotRaw = dot.get();
            dot->RegisterEventHandler(kEventMouseDown, [this, hi, spec, dotRaw](UIEvent& e) {
                if (e.Button != 0)
                    return;
                m_TeethDragHandle = hi;
                m_TeethDragStart = spec.Horizontal ? e.X : e.Y;
                m_TeethDragValue = spec.Get(FaceFeatures::Read(m_Document.Model));
                dotRaw->AddClass("active");
                if (auto* ui = dotRaw->GetOwnerManager())
                    ui->CaptureMouse(dotRaw);
                e.Stop();
            });
            dot->RegisterEventHandler(kEventMouseMove, [this, hi, spec, padRaw](UIEvent& e) {
                if (m_TeethDragHandle != hi)
                    return;
                const float span = std::max(40.f, spec.Horizontal ? padRaw->GetLayoutWidth() * 0.45f : padRaw->GetLayoutHeight() * 0.55f);
                const float delta = ((spec.Horizontal ? e.X : e.Y) - m_TeethDragStart) / span;
                const float next = std::clamp(m_TeethDragValue + (spec.Horizontal ? delta : -delta), 0.f, 1.f);
                auto cur = FaceFeatures::Read(m_Document.Model);
                spec.Set(cur, next);
                cur.Write(m_Document.Model);
                UpdateTeethDiagramTexture();
                m_Dirty = true;
                e.Stop();
            });
            dot->RegisterEventHandler(kEventMouseUp, [this, hi, dotRaw](UIEvent& e) {
                if (m_TeethDragHandle != hi)
                    return;
                m_TeethDragHandle = -1;
                dotRaw->RemoveClass("active");
                if (auto* ui = dotRaw->GetOwnerManager())
                    ui->ReleaseMouseCapture();
                m_History.Commit();
                e.Stop();
            });
            pad->AddChild(std::move(dot));
        }
        teethSec.AddChild(std::move(pad));

        Control(teethSec, "Worn down", ff.WornDown, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.WornDown = v;
            cur.Write(m_Document.Model);
            UpdateTeethDiagramTexture();
        }, 0.f, 1.f, "Face");
        Control(teethSec, "Central gap", ff.CentralGap, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.CentralGap = v;
            cur.Write(m_Document.Model);
            UpdateTeethDiagramTexture();
        }, 0.f, 1.f, "Face");

        auto& smileSec = Section(fields, "Smile style");
        Caption(smileSec, "Smile and Laugh preview your settings without changing the saved pose.");
        Control(smileSec, "Gum exposure", ff.GumExposure, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.GumExposure = v;
            cur.Write(m_Document.Model);
            UpdateTeethDiagramTexture();
        }, 0.f, 1.f, "Face");
        Control(smileSec, "Smile width", ff.SmileWidth, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.SmileWidth = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(smileSec, "Corner lift", ff.CornerLift, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.CornerLift = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(smileSec, "Lower teeth", ff.LowerTeeth, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LowerTeeth = v;
            cur.Write(m_Document.Model);
            UpdateTeethDiagramTexture();
        }, 0.f, 1.f, "Face");
        Control(smileSec, "Asymmetry", ff.Asymmetry, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.Asymmetry = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(smileSec, "Lip thinning", ff.LipThinning, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LipThinning = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");
        Control(smileSec, "Cheek lift", ff.CheekLift, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.CheekLift = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");

        auto& matSec = Section(fields, "Teeth material");
        Control(matSec, "Roughness", ff.TeethRoughness, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.TeethRoughness = v;
            cur.Write(m_Document.Model);
        }, 0.05f, 1.f, "Face");
        addColorSwatches(matSec, "Enamel tint", ff.TeethColor,
                         {0xfffaf7ef, 0xfff3ebd8, 0xffe8dcc0, 0xffd9c8a4, 0xffc6b38e, 0xffffffff, 0xffe6e6ea, 0xffb8a890},
                         [this](std::array<float, 3> c) {
                             auto cur = FaceFeatures::Read(m_Document.Model);
                             cur.TeethColor = c;
                             cur.Write(m_Document.Model);
                             UpdateTeethDiagramTexture();
                         });
    }
    else
    {
        auto& lashSec = Section(fields, "Eyelashes", "humanoid-symbol-eyes");
        auto* showRow = InspectorUI::AddRow(&lashSec);
        InspectorUI::AddLabel(showRow, "Show eyelashes");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(showRow), ff.ShowEyelashes)
            ->SetOnValueChanged([this](bool on) {
                auto cur = FaceFeatures::Read(m_Document.Model);
                cur.ShowEyelashes = on;
                m_History.Begin(m_Undo, "Toggle eyelashes");
                cur.Write(m_Document.Model);
                m_History.Commit();
                m_Dirty = true;
            });
        Control(lashSec, "Length", ff.LashLength, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LashLength = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Eyes");
        Control(lashSec, "Curl", ff.LashCurl, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LashCurl = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Eyes");
        Control(lashSec, "Density", ff.LashDensity, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LashDensity = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Eyes");
        Control(lashSec, "Thickness", ff.LashThickness, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LashThickness = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Eyes");
        Control(lashSec, "Lower lashes", ff.LowerLashes, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LowerLashes = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Eyes");
        addColorSwatches(lashSec, "Lash color", ff.LashColor,
                         {0xff141212, 0xff261b15, 0xff3d281c, 0xff5a3c24, 0xff7e5430, 0xff2f3542, 0xff592836, 0xff1e2d4f},
                         [this](std::array<float, 3> c) {
                             auto cur = FaceFeatures::Read(m_Document.Model);
                             cur.LashColor = c;
                             cur.Write(m_Document.Model);
                         });
    }
}

void HumanoidPanel::AddFaceOtherTabs(UIElement& fields)
{
    auto ff = FaceFeatures::Read(m_Document.Model);
    if (m_FaceTab == 1) // Precision
    {
        auto& sec = Section(fields, "Precision controls");
        auto* mirRow = InspectorUI::AddRow(&sec);
        InspectorUI::AddLabel(mirRow, "Mirror edits");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(mirRow), m_Mirror)
            ->SetOnValueChanged([this](bool on) { m_Mirror = on; });
        for (int i = 0; i < 6; ++i)
            Control(sec, FaceFeatures::RegionLabels[i], ff.Regions[i], [this, i](float v) {
                auto cur = FaceFeatures::Read(m_Document.Model);
                cur.Regions[i] = v;
                cur.Write(m_Document.Model);
            }, -0.25f, 0.25f, "Face");
        Control(sec, "Jaw open (fine)", ff.JawOpen, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.JawOpen = v;
            cur.Write(m_Document.Model);
        }, 0.f, 0.35f, "Face");
    }
    else if (m_FaceTab == 2) // Transform
    {
        auto& sec = Section(fields, "Head & neck transform");
        Control(sec, "Head scale", ff.HeadScale, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.HeadScale = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(sec, "Head pitch", ff.HeadPitch, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.HeadPitch = v;
            cur.Write(m_Document.Model);
        }, -25.f, 25.f, "Face");
        Control(sec, "Head yaw", ff.HeadYaw, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.HeadYaw = v;
            cur.Write(m_Document.Model);
        }, -35.f, 35.f, "Face");
        Control(sec, "Head roll", ff.HeadRoll, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.HeadRoll = v;
            cur.Write(m_Document.Model);
        }, -25.f, 25.f, "Face");
        Control(sec, "Neck length", ff.NeckLength, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.NeckLength = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(sec, "Neck width", ff.NeckWidth, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.NeckWidth = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
    }
    else if (m_FaceTab == 3) // Sculpt
    {
        auto& sec = Section(fields, "Direct sculpting");
        auto* markRow = InspectorUI::AddRow(&sec);
        InspectorUI::AddLabel(markRow, "Show markers");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(markRow), m_View.Markers)
            ->SetOnValueChanged([this](bool on) { m_View.Markers = on; m_Dirty = true; UpdateButtons(); });
        auto* mirRow = InspectorUI::AddRow(&sec);
        InspectorUI::AddLabel(mirRow, "Mirror strokes");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(mirRow), m_Mirror)
            ->SetOnValueChanged([this](bool on) { m_Mirror = on; });
        Control(sec, "Brush radius", m_Brush, [this](float v) { m_Brush = v; }, .005f, .25f, "Face");
        Control(sec, "Surface smoothing", ff.SurfaceSmoothing, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.SurfaceSmoothing = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");
        InspectorUI::AddActionButton(&sec, "humanoid-template", "Reset sculpt strokes", [this] {
            m_History.Begin(m_Undo, "Reset sculpt");
            if (m_Document.Model.contains("asset") && m_Document.Model["asset"].contains("extras"))
                m_Document.Model["asset"]["extras"].erase("luciaSculpt");
            m_History.Commit();
            m_Dirty = true;
            Refresh();
        });
    }
    else if (m_FaceTab == 4) // Blend
    {
        auto& sec = Section(fields, "Preset blend");
        const auto presets = ShippedFacePresets();
        for (size_t i = 0; i < presets.size(); ++i)
            Control(sec, presets[i].Name, m_FaceBlendWeights[i], [this, i](float v) {
                m_FaceBlendWeights[i] = v;
            }, 0.f, 1.f, "Face");
        auto& row = ToolRow(sec);
        ToolButton(row, "humanoid-option", "Apply blend", [this, presets] {
            float total = 0.f;
            for (float w : m_FaceBlendWeights)
                total += w;
            if (total <= 1e-4f)
                return;
            ShippedFacePreset mix;
            mix.Name = "Blend";
            mix.SkinColor = {0, 0, 0};
            mix.LipsColor = {0, 0, 0};
            mix.IrisColor = {0, 0, 0};
            mix.Exposure = 0.f;
            for (size_t i = 0; i < presets.size(); ++i)
            {
                const float k = m_FaceBlendWeights[i] / total;
                mix.FaceWidth += k * presets[i].FaceWidth;
                mix.Jaw += k * presets[i].Jaw;
                mix.NoseLength += k * presets[i].NoseLength;
                mix.MouthWidth += k * presets[i].MouthWidth;
                mix.Smile += k * presets[i].Smile;
                mix.BrowLift += k * presets[i].BrowLift;
                mix.IrisScale += k * presets[i].IrisScale;
                mix.Exposure += k * presets[i].Exposure;
                for (int c = 0; c < 3; ++c)
                {
                    mix.SkinColor[c] += k * presets[i].SkinColor[c];
                    mix.LipsColor[c] += k * presets[i].LipsColor[c];
                    mix.IrisColor[c] += k * presets[i].IrisColor[c];
                }
                for (size_t r = 0; r < 6; ++r)
                    mix.Features.Regions[r] += k * presets[i].Features.Regions[r];
            }
            m_History.Begin(m_Undo, "Apply face blend");
            ApplyShippedFacePreset(m_Document, mix, m_IncludeSavedLighting, m_View.Exposure);
            m_History.Commit();
            m_Dirty = true;
            Refresh();
        });
        ToolIconButton(row, "humanoid-option", "humanoid-icon-reset", "Reset blend", [this] {
            m_FaceBlendWeights = {1.f, 0.f, 0.f, 0.f};
            Refresh();
        });
    }
    else if (m_FaceTab == 6) // Expression
    {
        auto& sec = Section(fields, "Expression");
        auto& modes = ToolRow(sec, "inspector-subtab-row");
        constexpr const char* kPreviewNames[] = {"Inspect", "Smile", "Laugh"};
        for (int i = 0; i < 3; ++i)
        {
            auto* b = ToolButton(modes, "segmented-button", kPreviewNames[i], [this, i] {
                auto cur = FaceFeatures::Read(m_Document.Model);
                cur.Preview = static_cast<TeethPreviewMode>(i);
                cur.Write(m_Document.Model);
                m_Dirty = true;
                Refresh();
            });
            b->SetId("HExprMode_" + std::to_string(i));
            if (static_cast<int>(ff.Preview) == i)
                b->AddClass("segmented-button-selected");
        }
        Control(sec, "Jaw open", ff.JawOpen, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.JawOpen = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");
        Control(sec, "Smile width", ff.SmileWidth, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.SmileWidth = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(sec, "Corner lift", ff.CornerLift, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.CornerLift = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(sec, "Gum exposure", ff.GumExposure, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.GumExposure = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");
        Control(sec, "Asymmetry", ff.Asymmetry, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.Asymmetry = v;
            cur.Write(m_Document.Model);
        }, -1.f, 1.f, "Face");
        Control(sec, "Lip thinning", ff.LipThinning, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.LipThinning = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");
        Control(sec, "Cheek lift", ff.CheekLift, [this](float v) {
            auto cur = FaceFeatures::Read(m_Document.Model);
            cur.CheekLift = v;
            cur.Write(m_Document.Model);
        }, 0.f, 1.f, "Face");
    }
    else if (m_FaceTab == 7) // Measure
    {
        auto& sec = Section(fields, "Face measurements");
        const auto m = ComputeFaceMeasurements(m_Document, ff);
        auto readout = [&](const char* label, float mm) {
            InspectorUI::AddReadoutRow(&sec, label, "", std::format("{:.1f} mm", mm), nullptr);
        };
        readout("Inter-pupillary distance", m.IpdMm);
        readout("Face width", m.FaceWidthMm);
        readout("Nose length", m.NoseLengthMm);
        readout("Jaw width", m.JawWidthMm);
        readout("Mouth width", m.MouthWidthMm);
        readout("Head height", m.HeadHeightMm);
        readout("Neck length", m.NeckLengthMm);
    }
}

void HumanoidPanel::AddFaces(UIElement& fields)
{
    auto& library = Section(fields, "Faces", "humanoid-symbol-face");
    auto& actions = ToolRow(library);
    const auto folder = FaceFolder(bool(m_View.Face));
    ToolIconButton(actions, "humanoid-option", "humanoid-icon-open", "Import face…", [this, folder] {
        auto path = Platform::SelectFile(folder, "Humanoid face", "*.json");
        if (!path.empty())
            ApplyFace(path);
    });
    ToolIconButton(actions, "humanoid-option", "humanoid-icon-save", "Save current", [this, folder] {
        Json shape;
        if (m_View.Face)
            shape = m_Document.Model.at("face");
        else
            for (const auto& mesh : m_Document.Model["meshes"])
                if (IsFacePart(Name(mesh, "")) && mesh.contains("weights"))
                    shape[Name(mesh, "")] = mesh["weights"];
        Json data{{"type", m_View.Face ? "dna-face-1" : "starter-face-1"}, {"shape", shape},
                  {"exposure", m_View.Exposure}, {"gaze", {m_View.Gaze.x, m_View.Gaze.y}}};
        if (m_Starter)
        {
            for (const auto& material : m_Document.Model["materials"])
            {
                const auto name = Name(material, "");
                if (name == "Skin" || name == "Eyes" || name == "Iris" || name == "Pupil" ||
                    name == "Lips" || name == "Hair")
                    data["appearance"][name] = material["pbrMetallicRoughness"];
            }
            for (const auto& mesh : m_Document.Model["meshes"])
                if (PageFor(Name(mesh,"")) == "Eyes" && mesh.contains("weights"))
                    data["eyes"][Name(mesh,"")] = mesh["weights"];
        }
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        const auto key = GUID::Generate().ToString();
        if (error || !FileSystem::ReplaceFileContents(folder / (key + ".json"), data.dump()))
            return Status("Could not write the local face preset.");
        const auto& pixels = m_View.Render(m_Document, m_Settings, "Face");
        const bool saved = Image::WritePngFile(folder / (key + ".png"), pixels, m_View.Width, m_View.Height);
        Refresh();
        Status(saved ? "Saved face controls and thumbnail locally." : "Saved controls without a thumbnail.");
    });
    std::error_code error;
    auto& grid = ToolRow(library);
    grid.AddClass("humanoid-grid");
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
        const auto path = it->path();
        if (path.extension() != ".json" || !it->is_regular_file(error))
            continue;
        const auto key = PathToUtf8(path.stem());
        auto* tile = ToolButton(grid, "humanoid-face-tile", "#" + key.substr(0, 4),
            [this, path] { ApplyFace(path); });
        tile->SetTooltip(PathToUtf8(path));
        auto image = path;
        image.replace_extension(".png");
        if (std::filesystem::is_regular_file(image, error))
            UI::Layout::SetBackgroundPath(*tile, PathToUtf8(image));
    }
}

void HumanoidPanel::AddImportedPattern(UIElement& fields)
{
    const int id = m_View.Fabric.Selected;
    const auto& library = m_Document.Model["asset"]["extras"]["garmentGeometry"];
    const ImportedPanels panels(library);
    const auto& names = FabricInspection::Names;
    auto& edges = Section(fields,"Sew imported edges");
    Caption(edges,"Each triangle has three edges in index order. Choose two edges to join their endpoints.");
    auto& targets = ToolRow(edges);
    targets.AddClass("humanoid-grid");
    const int count = m_Settings.Skirt ? 5 : 4;
    if (m_SeamTarget < 0 || m_SeamTarget >= count || panels.Layers[m_SeamTarget].Corners.empty())
        m_SeamTarget = id;
    const int target = m_SeamTarget;
    for (int i = 0; i < count; ++i)
        if (!panels.Layers[i].Corners.empty())
        {
            auto* button = ToolButton(targets,"humanoid-option",names[i],[this,i] {
                m_SeamTarget = i;
                Refresh();
            });
            if (i == target)
                button->AddClass("humanoid-on");
        }
    for (int side : {0,1})
    {
        const auto& panel = panels.Layers[side ? target : id];
        const int size = int(panel.Corners.size());
        if (!size)
            return Caption(edges,"Import a valid triangle mesh in Library.");
        auto select = [this,side,size](float value) {
            m_MeshEdge[side] = std::clamp(int(std::round(value)),1,size);
        };
        select(float(m_MeshEdge[side]));
        const int edge = m_MeshEdge[side]-1;
        InspectorDrag::AddFloatSliderRow(&edges,side ? "Target edge" : "Source edge",
            float(edge+1),1.f,float(size),select,[this,select](float value) {
                select(value);
                Refresh();
            },"Edge");
        const auto a = panel.End(edge,false), b = panel.End(edge,true);
        const auto* u = panel.Points[a].Data;
        const auto* v = panel.Points[b].Data;
        Caption(edges,std::format("Triangle {} · {} → {} · {:.1f} mm",edge/3+1,a+1,b+1,
            1000.f*std::hypot(u[0]-v[0],u[1]-v[1],u[2]-v[2])));
    }
    auto* reverse = InspectorUI::AddRow(&edges);
    InspectorUI::AddLabel(reverse,"Reverse direction");
    InspectorUI::AddToggle(InspectorUI::AddFieldContainer(reverse),m_ReverseEdge)
        ->SetOnValueChanged([this](bool value) { m_ReverseEdge = value; });
    auto change = [this,id,target](int remove) {
        auto& data = m_Document.Model["asset"]["extras"]["garmentGeometry"];
        auto& layer = data[FabricInspection::Names[id]];
        Json list = layer.contains("stitches") && layer["stitches"].is_array() ?
                    layer["stitches"] : Json::array();
        if (remove == -1)
        {
            const int a = m_MeshEdge[0]-1, b = m_MeshEdge[1]-1;
            const Json seam = Json::array({a,b,m_ReverseEdge,target});
            if ((target == id && a == b) || std::find(list.begin(),list.end(),seam) != list.end())
                return Status("Choose two different, unjoined edges.");
            list.push_back(seam);
            auto candidate = data;
            candidate[FabricInspection::Names[id]]["stitches"] = list;
            if (!ImportedPanels(candidate).Valid)
                return Status("The seam would collapse a triangle. Reverse the direction or choose another edge.");
        }
        else if (remove == -2)
            list.clear();
        else if (remove >= 0 && remove < int(list.size()))
            list.erase(size_t(remove));
        m_History.Begin(m_Undo,remove == -1 ? "Sew imported edges" : "Unsew imported edges");
        if (list.empty())
            layer.erase("stitches");
        else
            layer["stitches"] = std::move(list);
        RebuildPanels(m_Document,m_Settings);
        m_History.Commit();
        m_View.Load(m_Document);
        Refresh();
    };
    auto& buttons = ToolRow(edges);
    ToolButton(buttons,"humanoid-option","Sew edges",[change] { change(-1); });
    const auto& source = library.at(names[id]);
    if (!source.contains("stitches") || !source.at("stitches").is_array())
        return;
    ToolButton(buttons,"humanoid-option","Unsew all",[change] { change(-2); });
    int index = 0;
    for (const auto& pair : source.at("stitches"))
    {
        if (pair.is_array() && pair.size() == 4 && pair[0].is_number_integer() && pair[1].is_number_integer() &&
            pair[3].is_number_integer() && pair[3] >= 0 && pair[3] < names.size())
        {
            auto& row = ToolRow(edges);
            const auto title = std::format("Unsew {} to {} {}",pair[0].get<unsigned>()+1,
                names[pair[3].get<size_t>()],pair[1].get<unsigned>()+1);
            ToolButton(row,"humanoid-option",title,[change,index] { change(index); });
        }
        ++index;
    }
}

void HumanoidPanel::AddPattern(UIElement& fields)
{
    const int id = m_View.Fabric.Selected;
    const auto fit = Tailoring::Read(m_Document.Model);
    auto& section = Section(fields, "Pattern", "humanoid-symbol-clothing");
    auto& tabs = ToolRow(section, "inspector-subtab-row");
    for (int panel = 0; panel < 2; ++panel)
    {
        auto* button = ToolButton(tabs, "segmented-button", panel ? "Back" : "Front", [this, panel] {
            m_CutLayer = -1;
            m_PanelSide = panel;
            Refresh();
        });
        if (m_PanelSide == panel)
            button->AddClass("segmented-button-selected");
    }
    auto* row = InspectorUI::AddRow(&section);
    InspectorUI::AddLabel(row, "Link panels");
    InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), fit.Linked[id])->SetOnValueChanged([this,id](bool value) {
        auto pattern = Tailoring::Read(m_Document.Model);
        m_History.Begin(m_Undo, "Link garment panels");
        pattern.Linked[id] = value;
        if (value)
            pattern.Panels[id][1 - m_PanelSide] = pattern.Panels[id][m_PanelSide];
        pattern.Store(m_Document.Model);
        m_History.Commit();
        m_Dirty = true;
    });
    auto& cut = ToolRow(section);
    auto apply = [this,id](const Tailoring::Outline& points) {
        auto draft = Tailoring::Read(m_Document.Model);
        if (!points.empty() && !Tailoring::ValidOutline(points))
            return Status("Use at least three corners without crossing edges.");
        if (m_CutLayer == id && m_DraftMode != DraftMode::Outline)
        {
            if (points.empty())
                return Status("Draw a closed outline first.");
            draft.Pieces[id].push_back({m_PanelSide,m_DraftMode == DraftMode::Opening,points});
        }
        else
        {
            draft.Join[id].clear();
            draft.ClearSeams(id);
            draft.Cuts[id][m_PanelSide] = points;
            if (draft.Linked[id])
                draft.Cuts[id][1-m_PanelSide] = points;
            if (points.empty())
                std::erase_if(draft.Pieces[id],[&](const auto& piece) {
                    return draft.Linked[id] || piece.Side == m_PanelSide;
                });
        }
        if (!draft.ValidPieces(id))
            return Status("Keep openings separate and inside the panel. Simplify dense outlines.");
        m_History.Begin(m_Undo,"Cut garment");
        draft.Store(m_Document.Model);
        RebuildPanels(m_Document,m_Settings);
        m_History.Commit();
        m_View.Load(m_Document);
        m_CutLayer = -1;
        Refresh();
    };
    if (m_CutLayer == id)
    {
        ToolButton(cut,"humanoid-option","Apply cut",[this,apply] { apply(m_CutPoints); });
        ToolButton(cut,"humanoid-option","Back",[this] {
            if (!m_CutPoints.empty())
                m_CutPoints.pop_back();
            UpdatePattern();
        });
        ToolButton(cut,"humanoid-option","Cancel",[this] { m_CutLayer = -1; Refresh(); });
        Caption(section,"Click corners in order. The last corner connects to the first.");
        auto canvas = std::make_unique<UIElement>();
        auto* pad = canvas.get();
        pad->SetId("CutPad");
        pad->AddClass("humanoid-draft");
        const bool overlay = m_DraftMode != DraftMode::Outline;
        for (int i = 0; i < (overlay ? 96 : 48)*10; ++i)
        {
            auto dot = std::make_unique<UIElement>();
            dot->AddClass(i%10 || i >= 480 ? "humanoid-draft-line" : "humanoid-draft-edge");
            pad->AddChild(std::move(dot));
        }
        pad->RegisterEventHandler(kEventMouseDown,[this,pad](UIEvent& e) {
            const auto bounds = pad->GetWindowRect();
            auto unit = [](float p,float span) {
                return std::clamp((p-5.f)/std::max(1.f,span-10.f),0.f,1.f);
            };
            if (m_CutPoints.size() < 48)
                m_CutPoints.push_back({unit(e.WindowX-bounds.X,bounds.Width),unit(e.WindowY-bounds.Y,bounds.Height)});
            UpdatePattern();
            e.Stop();
        });
        section.AddChild(std::move(canvas));
        return;
    }
    ToolButton(cut,"humanoid-option","Draw cut",[this,id] {
        m_DraftMode = DraftMode::Outline;
        m_CutLayer = id;
        m_CutPoints.clear();
        Refresh();
    });
    if (!fit.Cuts[id][m_PanelSide].empty())
    {
        ToolButton(cut,"humanoid-option","Edit cut",[this,id] {
            m_DraftMode = DraftMode::Outline;
            m_CutLayer = id;
            m_CutPoints = Tailoring::Read(m_Document.Model).Cuts[id][m_PanelSide];
            Refresh();
        });
        ToolButton(cut,"humanoid-option","Reset cut",[apply] { apply({}); });
    }
    if (!fit.Cuts[id][m_PanelSide].empty())
    {
        auto& shapes = ToolRow(section);
        for (auto mode : {DraftMode::Piece,DraftMode::Opening})
            ToolButton(shapes,"humanoid-option",mode == DraftMode::Piece ? "Add piece" : "Cut opening",[this,id,mode] {
                m_DraftMode = mode;
                m_CutLayer = id;
                m_CutPoints.clear();
                Refresh();
            });
        for (size_t i = 0; i < fit.Pieces[id].size(); ++i)
        {
            const auto& piece = fit.Pieces[id][i];
            if (piece.Side != m_PanelSide)
                continue;
            const auto label = std::format("Remove {} {}",piece.Opening ? "opening" : "piece",i+1);
            InspectorUI::AddActionButton(&section,"humanoid-template",label,[this,id,i] {
                auto draft = Tailoring::Read(m_Document.Model);
                if (i >= draft.Pieces[id].size())
                    return;
                draft.RemovePiece(id,int(i));
                m_History.Begin(m_Undo,"Remove pattern detail");
                draft.Store(m_Document.Model);
                RebuildPanels(m_Document,m_Settings);
                m_History.Commit();
                m_View.Load(m_Document);
                Refresh();
            });
        }
    }
    auto area = std::make_unique<UIElement>();
    auto* pad = area.get();
    pad->SetId("PatternPad");
    pad->AddClass("humanoid-draft");
    pad->SetTooltip("Drag either edge at the top, waist or hem. Drag the hem vertically to change length.");
    for (int line = 0; line < 41; ++line)
    {
        auto span = std::make_unique<UIElement>();
        span->AddClass(line % 20 == 0 ? "humanoid-draft-edge" : "humanoid-draft-line");
        pad->AddChild(std::move(span));
    }
    auto move = [this, id, pad](UIEvent& e) {
        if (m_DraftRow < 0)
            return;
        const auto bounds = pad->GetWindowRect();
        auto pattern = Tailoring::Read(m_Document.Model);
        auto& panel = pattern.Panels[id][m_PanelSide];
        const float u = (e.WindowX - bounds.X) / std::max(1.f,bounds.Width);
        const float width = std::clamp(std::abs(u - .5f) * 4.f - 1.f, -.4f, .7f);
        if (m_DraftRow == 0)
            panel.Top = width;
        else if (m_DraftRow == 1)
            panel.Waist = width;
        else
        {
            panel.Hem = width;
            panel.Length = std::clamp((e.WindowY - bounds.Y - 10.f) / 88.f - 1.f, -.4f, .7f);
        }
        if (pattern.Linked[id])
            pattern.Panels[id][1 - m_PanelSide] = panel;
        pattern.Store(m_Document.Model);
        m_Dirty = true;
        e.Stop();
    };
    pad->RegisterEventHandler(kEventMouseDown, [this, id, pad](UIEvent& e) {
        const auto panel = Tailoring::Read(m_Document.Model).Panels[id][m_PanelSide];
        const auto bounds = pad->GetWindowRect();
        m_DraftRow = std::clamp(int(std::round((e.WindowY - bounds.Y - 10.f) / (44.f * (1.f + panel.Length)))),0,2);
        m_History.Begin(m_Undo, "Draft garment");
        e.Capture(pad);
        e.Stop();
    });
    pad->RegisterEventHandler(kEventMouseMove, move);
    for (auto event : {kEventMouseUp,kEventMouseCancel})
        pad->RegisterEventHandler(event, [this](UIEvent&) {
            if (m_DraftRow >= 0)
            {
                m_DraftRow = -1;
                m_History.Commit();
                Refresh();
            }
        });
    section.AddChild(std::move(area));
    auto measure = [&](const char* title, float Tailoring::Panel::* key) {
        Control(section, title, 100.f * (1.f + fit.Panels[id][m_PanelSide].*key),
            [this,id,key](float value) {
                auto pattern = Tailoring::Read(m_Document.Model);
                pattern.Panels[id][m_PanelSide].*key = value / 100.f - 1.f;
                if (pattern.Linked[id])
                    pattern.Panels[id][1-m_PanelSide] = pattern.Panels[id][m_PanelSide];
                pattern.Store(m_Document.Model);
            }, 60, 170, "Clothing");
    };
    measure("Top %", &Tailoring::Panel::Top);
    measure("Waist %", &Tailoring::Panel::Waist);
    measure("Hem %", &Tailoring::Panel::Hem);
    measure("Length %", &Tailoring::Panel::Length);
    Control(section, "Seam tension", fit.Seam[id], [this,id](float value) {
        auto pattern = Tailoring::Read(m_Document.Model);
        pattern.Seam[id] = value;
        pattern.Store(m_Document.Model);
    }, 0, 1, "Clothing");
    std::array<std::vector<Tailoring::Edge>,2> choices;
    for (int offset = 0; offset < 5; ++offset)
    {
        const int layer = (id+offset)%5;
        for (int panel = 0; panel < int(fit.Pieces[layer].size())+2; ++panel)
            if (!fit.Boundary(layer,panel).empty())
            {
                if (!offset)
                    choices[0].push_back({layer,panel,0});
                choices[1].push_back({layer,panel,0});
            }
    }
    if (!choices[0].empty())
    {
        auto& edges = Section(fields,"Sew cut edges","humanoid-symbol-clothing");
        Caption(edges,"Click to cycle panels. Edge 1 starts at the first corner.");
        auto label = [&](Tailoring::Edge e) {
            const auto part = e.Panel < 2 ? std::string(e.Panel ? "Back" : "Front") :
                std::format("{} {}",fit.Pieces[e.Garment][e.Panel-2].Opening ? "Opening" : "Piece",e.Panel-1);
            return std::format("{} · {}",FabricInspection::Names[e.Garment],part);
        };
        Tailoring::Edge selected[2]{};
        for (int side = 0; side < 2; ++side)
        {
            const int size = int(choices[side].size());
            m_Boundary[side] %= size;
            auto e = selected[side] = choices[side][m_Boundary[side]];
            auto& cycle = ToolRow(edges);
            ToolButton(cycle,"humanoid-option",label(e),[this,side,size] {
                m_Boundary[side] = (m_Boundary[side]+1)%size;
                Refresh();
            });
            const int count = int(fit.Boundary(e.Garment,e.Panel).size());
            m_CutEdge[side] = std::clamp(m_CutEdge[side],1,count);
            auto select = [this,side,count](float value) {
                m_CutEdge[side] = std::clamp(int(std::round(value)),1,count);
            };
            InspectorDrag::AddFloatSliderRow(&edges,side ? "Target edge" : "Source edge",
                float(m_CutEdge[side]),1.f,float(count),select,select,"Edge");
        }
        auto* reverse = InspectorUI::AddRow(&edges);
        InspectorUI::AddLabel(reverse,"Reverse direction");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(reverse),m_ReverseEdge)
            ->SetOnValueChanged([this](bool value) { m_ReverseEdge = value; });
        auto sew = [this,id,selected](int remove) {
            auto draft = Tailoring::Read(m_Document.Model);
            if (remove == -2)
            {
                draft.ClearSeams(id);
                draft.Join[id].clear();
            }
            else if (remove >= 0)
            {
                if (remove >= int(draft.Seams.size()))
                    return;
                draft.Seams.erase(draft.Seams.begin()+remove);
            }
            else
            {
                auto from = selected[0], to = selected[1];
                from.Index = m_CutEdge[0]-1;
                to.Index = m_CutEdge[1]-1;
                if (!draft.Sew(from,to,m_ReverseEdge))
                    return Status("Choose two different edges.");
            }
            m_History.Begin(m_Undo,remove == -1 ? "Sew panels" : "Unsew panels");
            draft.Store(m_Document.Model);
            RebuildPanels(m_Document,m_Settings);
            m_History.Commit();
            m_View.Load(m_Document);
            Refresh();
        };
        auto& buttons = ToolRow(edges);
        ToolButton(buttons,"humanoid-option","Sew edges",[sew] { sew(-1); });
        ToolButton(buttons,"humanoid-option","Unsew all",[sew] { sew(-2); });
        for (size_t i = 0; i < fit.Seams.size(); ++i)
        {
            const auto& c = fit.Seams[i];
            if (c.A.Garment != id && c.B.Garment != id)
                continue;
            Caption(edges,std::format("{} {} ↔ {} {}",label(c.A),c.A.Index+1,label(c.B),c.B.Index+1));
            auto& edgeRow = ToolRow(edges);
            ToolButton(edgeRow,"humanoid-option","Unsew",[sew,i] { sew(int(i)); });
        }
    }
    auto& stitches = Section(fields, "Stitch to garment");
    Caption(stitches, "Choose a target. Each row runs from the top (0) to the hem (100).");
    auto& targets = ToolRow(stitches);
    targets.AddClass("humanoid-grid");
    for (int other = 0; other < (m_Settings.Skirt ? 5 : 4); ++other)
        if (other != id)
            ToolButton(targets, "humanoid-option", FabricInspection::Names[other], [this,id,other] {
                auto p = Tailoring::Read(m_Document.Model);
                if (p.Stitches.size() >= 16)
                    return Status("Remove a stitch before adding another.");
                const float y = std::min(Tailoring::TopY[id], Tailoring::TopY[other]);
                auto at = [y](int i) { return std::clamp((Tailoring::TopY[i]-y)/Tailoring::Height[i],0.f,1.f); };
                p.Stitches.push_back({id,other,at(id),at(other),.5f});
                m_History.Begin(m_Undo,"Stitch garments");
                p.Store(m_Document.Model);
                m_History.Commit();
                Refresh();
            });
    for (size_t i = 0; i < fit.Stitches.size(); ++i)
    {
        const auto& seam = fit.Stitches[i];
        if (seam.From != id)
            continue;
        auto adjust = [&](const char* title, float Tailoring::Stitch::*key) {
            Control(stitches,title,100.f*(seam.*key),[this,i,key](float value) {
                auto p = Tailoring::Read(m_Document.Model);
                if (i < p.Stitches.size())
                {
                    p.Stitches[i].*key = .01f * value;
                    p.Store(m_Document.Model);
                }
            },0,100,"Clothing");
        };
        adjust(FabricInspection::Names[id], &Tailoring::Stitch::Source);
        adjust(FabricInspection::Names[seam.To], &Tailoring::Stitch::Target);
        adjust("Strength", &Tailoring::Stitch::Strength);
        InspectorUI::AddActionButton(&stitches,"humanoid-template","Remove stitch",[this,i] {
            auto p = Tailoring::Read(m_Document.Model);
            if (i >= p.Stitches.size())
                return;
            m_History.Begin(m_Undo,"Remove stitch");
            p.Stitches.erase(p.Stitches.begin()+i);
            p.Store(m_Document.Model);
            m_History.Commit();
            Refresh();
        });
    }
}

void HumanoidPanel::UpdatePattern()
{
    if (auto* canvas = FindById<UIElement>("CutPad"_sid).Get())
    {
        const auto size = glm::vec2(canvas->GetLayoutWidth(),canvas->GetLayoutHeight())-10.f;
        const auto pattern = Tailoring::Read(m_Document.Model);
        const auto& outline = pattern.Cuts[m_View.Fabric.Selected][m_PanelSide];
        size_t index = 0;
        for (const auto& dot : canvas->GetChildren())
        {
            const auto& points = index < 480 ? m_CutPoints : outline;
            const auto corner = (index%480)/10;
            const float t = float(index++%10)*.1f;
            if (corner >= points.size())
            {
                UI::Layout::SetAbsolutePosition(*dot,{0,0,0,0});
                continue;
            }
            const auto& a = points[corner];
            const auto& b = points[(corner+1)%points.size()];
            const float d = t == 0 ? 8.f : 4.f;
            const auto p = 5.f + size*glm::mix(glm::vec2(a[0],a[1]),glm::vec2(b[0],b[1]),t)-.5f*d;
            UI::Layout::SetAbsolutePosition(*dot,{p.x,p.y,d,d});
        }
        return;
    }
    auto* pad = FindById<UIElement>("PatternPad"_sid).Get();
    if (!pad || pad->GetLayoutWidth() < 1)
        return;
    const auto panel = Tailoring::Read(m_Document.Model).Panels[m_View.Fabric.Selected][m_PanelSide];
    const auto width = pad->GetLayoutWidth();
    int line = 0;
    for (const auto& stripe : pad->GetChildren())
    {
        const float t = line * .05f;
        const float span = .5f * width * (1.f + (t < 1 ? glm::mix(panel.Top,panel.Waist,t) :
                                                           glm::mix(panel.Waist,panel.Hem,t-1.f)));
        UI::Layout::SetAbsolutePosition(*stripe, {.5f*(width-span), 10.f + 44.f*t*(1.f+panel.Length), span, 4.f});
        ++line;
    }
}

void HumanoidPanel::AddClothControls(UIElement& fields)
{
    auto& section = Section(fields, "Simulation", "humanoid-symbol-dynamics");
    const auto fit = Tailoring::Read(m_Document.Model);
    const int id = m_View.Fabric.Selected;
    auto& choices = ToolRow(section, "inspector-subtab-row");
    for (size_t i = 0; i < Tailoring::Fabrics.size(); ++i)
    {
        auto* button = ToolButton(choices, "segmented-button", Tailoring::Fabrics[i].Name, [this,i,id] {
            m_History.Begin(m_Undo, "Change fabric");
            auto pattern = Tailoring::Read(m_Document.Model);
            pattern.Material[id] = static_cast<int>(i);
            pattern.Store(m_Document.Model);
            const auto* dye = GarmentMaterial(m_Document.Model["materials"], id);
            for (auto& material : m_Document.Model["materials"])
                if (Name(material, "") == dye)
                    material["pbrMetallicRoughness"]["roughnessFactor"] = Tailoring::Fabrics[i].Roughness;
            m_History.Commit();
            Refresh();
        });
        if (int(i) == fit.Material[id])
            button->AddClass("segmented-button-selected");
    }
    auto& play = ToolRow(section, "inspector-subtab-row");
    for (int mode = 0; mode < 3; ++mode)
    {
        constexpr const char* names[] = {"Rest","Settle","Dynamic"};
        auto* button = ToolButton(play, "segmented-button", names[mode], [this,mode] {
            m_View.SimulateCloth = mode != 0;
            m_Flow = mode == 2;
            m_View.RuntimeCloth = m_Flow;
            m_View.ClothPhase = 0;
            Refresh();
        });
        if (mode == (m_Flow ? 2 : m_View.SimulateCloth ? 1 : 0))
            button->AddClass("segmented-button-selected");
    }
    auto wind = [this](float v) { m_View.ClothWind = v; m_Dirty = true; };
    InspectorDrag::AddFloatSliderRow(&section, "Wind", m_View.ClothWind, -1, 1, wind, wind, "Wind");
    Control(section, "Layer gap mm", 1000.f * fit.Spacing, [this](float value) {
        auto pattern = Tailoring::Read(m_Document.Model);
        pattern.Spacing = .001f * value;
        pattern.Store(m_Document.Model);
    }, 0, 15, "Clothing");
    if (m_View.SimulateCloth)
        InspectorUI::AddActionButton(&section,"humanoid-template",m_Flow ? "Keep this frame" : "Rebake drape",[this] {
            if (!m_Flow)
            {
                m_View.Cloth = {};
                m_View.PreviousCloth.clear();
            }
            m_Flow = false;
            m_View.RuntimeCloth = false;
            m_Play = false;
            Refresh();
        });
    auto* live = InspectorUI::AddRow(&section);
    InspectorUI::AddLabel(live,"Runtime cloth");
    InspectorUI::AddToggle(InspectorUI::AddFieldContainer(live),m_View.RuntimeCloth)
        ->SetOnValueChanged([this](bool value) { m_View.RuntimeCloth = value; });
    Caption(section,"Export the visible rig for scene playback. OBJ keeps the current drape.");
}

void HumanoidPanel::AddOutfit(UIElement& fields)
{
    auto& topActions = ToolRow(fields);
    ToolIconButton(topActions, "humanoid-option", "humanoid-icon-reset", "Reset to starting point", [this] {
        m_History.Begin(m_Undo, "Reset clothing tests");
        GarmentTestState::Clear(m_Document.Model);
        if (m_Document.Model.contains("asset") && m_Document.Model["asset"].is_object() &&
            m_Document.Model["asset"].contains("extras") && m_Document.Model["asset"]["extras"].is_object())
        {
            auto& extras = m_Document.Model["asset"]["extras"];
            extras.erase("activeGarmentCatalog");
            extras.erase("activeGarmentTint");
        }
        m_View.SimulateCloth = false;
        m_Flow = false;
        m_History.Commit();
        m_Dirty = true;
        Refresh();
    });
    ToolIconButton(topActions, "humanoid-option", "humanoid-icon-save", "Save", [this] {
        if (auto* btn = FindById<Button>("SaveCharacter"_sid).Get())
            btn->TriggerClick();
    });

    auto& topTabs = ToolRow(fields, "inspector-subtab-row");
    for (int i = 0; i < 2; ++i)
    {
        constexpr const char* kTop[] = {"Outfit", "Library"};
        auto* b = ToolButton(topTabs, "segmented-button", kTop[i], [this, i] {
            m_ClothingView = i;
            if (i == 1)
                m_OutfitTab = 3;
            else if (m_OutfitTab == 3)
                m_OutfitTab = 0;
            Refresh();
        });
        b->SetId(std::string("HClothingTab_") + kTop[i]);
        if (m_ClothingView == i)
            b->AddClass("segmented-button-selected");
    }

    auto filter = std::make_unique<SearchFieldWithFilter>();
    filter->AddClass("humanoid-filter-field");
    filter->SetId("ClothingControlFilter");
    filter->SetPlaceholder("Filter controls");
    filter->SetValue(m_ControlFilter);
    auto onFilter = [this](const std::string& val) {
        if (m_ControlFilter == val)
            return;
        m_ControlFilter = val;
        PostAction([this] { Refresh(); });
    };
    filter->SetOnQueryChanging(onFilter);
    filter->SetOnQueryChanged(onFilter);
    fields.AddChild(std::move(filter));

    auto& fabric = m_View.Fabric;
    const int count = m_Settings.Skirt ? 5 : 4;
    if (fabric.Selected >= count)
        fabric.Selected = 0;

    if (m_ClothingView == 1 || m_OutfitTab == 3)
    {
        m_ClothingView = 1;
        m_OutfitTab = 3;
        EnsureGarmentCatalogThumbnails();
        const auto catalog = BuiltinGarmentCatalog();
        std::string activeId;
        if (m_Document.Model.contains("asset") && m_Document.Model["asset"].is_object() &&
            m_Document.Model["asset"].contains("extras") && m_Document.Model["asset"]["extras"].is_object())
            activeId = m_Document.Model["asset"]["extras"].value("activeGarmentCatalog", std::string{});

        auto& grid = ToolRow(fields);
        grid.AddClass("humanoid-card-grid");
        for (size_t i = 0; i < catalog.size(); ++i)
        {
            const auto item = catalog[i];
            if (!MatchesControlFilter(item.Name) && !MatchesControlFilter(item.Region))
                continue;
            AddPreviewCard(
                grid,
                m_GarmentCatalogThumbs[i].IsValid() ? m_GarmentCatalogThumbNames[i] : std::string{},
                item.Name,
                [this, item] {
                    m_History.Begin(m_Undo, std::string("Apply garment ") + item.Name);
                    ApplyCatalogGarment(m_Document, m_Settings, m_View.Fabric, item, m_Starter);
                    m_History.Commit();
                    if (m_Starter)
                        m_View.Load(m_Document);
                    m_Dirty = true;
                    Refresh();
                },
                true, activeId == item.Id, "+");
        }

        const CatalogGarment* activeItem = activeId.empty() ? nullptr : FindCatalogGarment(activeId);
        auto& info = Section(fields, "Garment", "humanoid-symbol-clothing");
        if (activeItem)
        {
            InspectorUI::AddReadoutRow(&info, "Name", "Selected garment", activeItem->Name, nullptr);
            InspectorUI::AddReadoutRow(&info, "Region", "Body region", activeItem->Region, nullptr);
            InspectorUI::AddReadoutRow(&info, "Fabric", "Material profile",
                                       Tailoring::Fabrics[std::clamp(activeItem->FabricIndex, 0, int(Tailoring::Fabrics.size()) - 1)].Name,
                                       nullptr);
            const auto hex = std::format("#{:02x}{:02x}{:02x}",
                                         int(std::lround(std::clamp(activeItem->Color[0], 0.f, 1.f) * 255.f)),
                                         int(std::lround(std::clamp(activeItem->Color[1], 0.f, 1.f) * 255.f)),
                                         int(std::lround(std::clamp(activeItem->Color[2], 0.f, 1.f) * 255.f)));
            InspectorUI::AddReadoutRow(&info, "Color", "Primary dye", hex, nullptr);
            const int slot = std::clamp(activeItem->Slot, 0, 4);
            auto* visRow = InspectorUI::AddRow(&info);
            InspectorUI::AddLabel(visRow, "Visible");
            InspectorUI::AddToggle(InspectorUI::AddFieldContainer(visRow), m_View.Fabric.Visible[slot])
                ->SetOnValueChanged([this, slot](bool on) {
                    m_View.Fabric.Visible[slot] = on;
                    m_Dirty = true;
                    Refresh();
                });
        }
        else
        {
            Caption(info, "Select a garment card above to apply its fit, fabric, and dye.");
        }

        if (!m_Starter)
            return;

        auto& library = Section(fields, "Custom garment assets", "humanoid-symbol-clothing");
        InspectorUI::AddActionButton(&library, "humanoid-template",
            m_Settings.Skirt ? "Remove pleated skirt" : "Add pleated skirt", [this] {
                m_History.Begin(m_Undo, "Change skirt");
                SetSkirt(m_Document, m_Settings, !m_Settings.Skirt);
                m_View.Fabric.Selected = m_Settings.Skirt ? 4 : 0;
                m_View.Fabric.Visible[4] = true;
                m_History.Commit();
                m_View.Load(m_Document);
                Refresh();
            })->SetId("ChangeSkirt");
        const auto id = fabric.Selected;
        const auto& extras = m_Document.Model["asset"]["extras"];
        const bool imported = extras.contains("garmentGeometry") &&
                              extras["garmentGeometry"].contains(FabricInspection::Names[fabric.Selected]);
        auto& geometry = ToolRow(library);
        auto loadGarment = [this, id](const std::filesystem::path& path) {
            if (path.empty())
                return;
            std::string bytes;
            if (!ReadFileTextShared(path, bytes) || bytes.empty())
                return Status("Could not read the garment.");
            m_History.Begin(m_Undo, "Import garment mesh");
            const bool ok = ImportGarment(m_Document, m_Settings, id, bytes);
            m_History.Commit();
            if (!ok)
                return Status("Choose a triangulated garment in meters with baked transforms.");
            m_View.Fabric.Visible[id] = true;
            m_View.Load(m_Document);
            Refresh();
        };
        ToolIconButton(geometry, "humanoid-option", "humanoid-icon-open", "Import garment GLB…", [loadGarment] {
            loadGarment(Platform::SelectFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Garment", "*.glb"));
        });
        if (imported)
            ToolButton(geometry, "humanoid-option", "Restore draft", [this, id] {
                m_History.Begin(m_Undo, "Restore garment draft");
                ImportGarment(m_Document, m_Settings, id, {});
                m_History.Commit();
                m_View.Load(m_Document);
                Refresh();
            });
        Caption(library, "Import a garment fitted to the starter T-pose in meters. The layer supplies dye and fabric.");
        const auto assets = EngineCore::GetInstance().GetResolvedAssetRoot() / "Garments";
        std::error_code scanError;
        for (std::filesystem::directory_iterator it(assets, scanError), end; !scanError && it != end; it.increment(scanError))
        {
            const auto path = it->path();
            if (LowerCaseExtension(path) == ".glb" && it->is_regular_file(scanError))
                InspectorUI::AddActionButton(&library, "humanoid-template", "Import " + PathToUtf8(path.stem()),
                    [loadGarment, path] { loadGarment(path); });
        }
        const auto folder = FaceFolder(false).parent_path() / "Garments";
        auto& actions = ToolRow(library);
        ToolIconButton(actions, "humanoid-option", "humanoid-icon-save", "Save design…", [this, id, folder] {
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            auto path = Platform::SaveFile(folder, "Garment", "*.json");
            if (path.empty())
                return;
            Json data{{"garment", id}};
            Tailoring::Read(m_Document.Model).Store(data);
            auto& materials = m_Document.Model["materials"];
            for (const auto& material : materials)
                if (Name(material, "") == GarmentMaterial(materials, id))
                    data["dye"] = material["pbrMetallicRoughness"]["baseColorFactor"];
            if (!FileSystem::ReplaceFileContents(path, data.dump()))
                Status("Could not save garment.");
        });
        ToolIconButton(actions, "humanoid-option", "humanoid-icon-open", "Load design…", [this, id, folder] {
            const auto path = Platform::SelectFile(folder, "Garment", "*.json");
            if (path.empty())
                return;
            std::string bytes;
            if (!ReadFileTextShared(path, bytes) || bytes.size() > 65536)
                return Status("Could not read garment.");
            auto data = Json::parse(bytes, nullptr, false);
            if (!data.is_object() || data["garment"] != id || !data["dye"].is_array() || data["dye"].size() != 4 ||
                !std::ranges::all_of(data["dye"], [](const Json& n) { return n.is_number() && n >= 0 && n <= 1; }))
                return Status("Choose a design for the selected garment.");
            const auto saved = Tailoring::Read(data);
            Json check;
            saved.Store(check);
            if (check["asset"] != data["asset"])
                return Status("Invalid garment measurements.");
            auto current = Tailoring::Read(m_Document.Model);
            current.Panels[id] = saved.Panels[id];
            current.Cuts[id] = saved.Cuts[id];
            current.Pieces[id] = saved.Pieces[id];
            current.Join[id] = saved.Join[id];
            current.ClearSeams(id);
            for (const auto& seam : saved.Seams)
                if (seam.A.Garment == id && seam.B.Garment == id)
                    current.Sew(seam.A, seam.B, seam.Reverse);
            current.Material[id] = saved.Material[id];
            current.Linked[id] = saved.Linked[id];
            current.Seam[id] = saved.Seam[id];
            m_History.Begin(m_Undo, "Load garment");
            current.Store(m_Document.Model);
            RebuildPanels(m_Document, m_Settings);
            m_View.Load(m_Document);
            auto& materials = m_Document.Model["materials"];
            for (auto& material : materials)
                if (Name(material, "") == GarmentMaterial(materials, id))
                {
                    auto& pbr = material["pbrMetallicRoughness"];
                    pbr["baseColorFactor"] = data["dye"];
                    pbr["roughnessFactor"] = Tailoring::Fabrics[current.Material[id]].Roughness;
                }
            m_History.Commit();
            Refresh();
        });
        Caption(library, "Designs store patterns, fabric and dye. Save a project to keep imported geometry.");
        return;
    }

    if (!m_Starter)
    {
        auto& sim = Section(fields, "Viewport garment tests", "humanoid-symbol-clothing");
        Control(sim, "Cloth wind", m_View.ClothWind, [this](float v) { m_View.ClothWind = v; }, 0.f, 2.f);
        auto& testRow = ToolRow(sim);
        ToolIconButton(testRow, "humanoid-option", "humanoid-icon-play",
                       m_View.SimulateCloth ? "Stop simulation" : "Simulate cloth", [this] {
            m_View.SimulateCloth = !m_View.SimulateCloth;
            m_Flow = m_View.SimulateCloth;
            m_Dirty = true;
            UpdateButtons();
            Refresh();
        });
        ToolIconButton(testRow, "humanoid-option", "humanoid-icon-reset", "Reset all tests", [this] {
            m_History.Begin(m_Undo, "Reset all garment tests");
            GarmentTestState::Clear(m_Document.Model);
            m_History.Commit();
            m_Dirty = true;
            Refresh();
        });
        const auto tests = GarmentTestState::Read(m_Document.Model);
        InspectorUI::AddReadoutRow(&sim, "Active tests", "Pull and pin anchors",
                                   std::to_string(tests.Pins.size()), nullptr);
        Caption(sim, "Use Pull or Pin in the viewport bar to test fabric drape, or switch to Library to style garments.");
        return;
    }

    auto& outfit = Section(fields, "Outfit", "humanoid-symbol-clothing");
    const auto fit = Tailoring::Read(m_Document.Model);
    for (int i : fit.Order)
    {
        if (i >= count)
            continue;
        auto& row = ToolRow(outfit);
        const auto title = FabricInspection::Names[i];
        for (const auto& material : m_Document.Model["materials"])
        {
            const auto name = Name(material, "");
            if (name != GarmentMaterial(m_Document.Model["materials"], i))
                continue;
            if (!material.contains("pbrMetallicRoughness") || !material["pbrMetallicRoughness"].contains("baseColorFactor"))
                continue;
            const auto& c = material["pbrMetallicRoughness"]["baseColorFactor"];
            if (!c.is_array() || c.size() != 4 || !std::ranges::all_of(c, [](const Json& v) { return v.is_number(); }))
                continue;
            auto chip = std::make_unique<UIElement>();
            InspectorUI::StyleColorSwatch(chip.get(),
                InspectorUI::HdrColorToPickerState(ColorLinear(c[0], c[1], c[2], 1.f), 1.f).Argb);
            row.AddChild(std::move(chip));
        }
        auto* button = ToolButton(row, "humanoid-option", title, [this, i] {
            m_CutLayer = -1;
            m_SeamTarget = -1;
            m_View.Fabric.Selected = i;
            Refresh();
        });
        if (i == fabric.Selected)
            button->AddClass("humanoid-on");
        auto* eye = ToolButton(row, "humanoid-visibility", "", [this, i] {
            m_View.Fabric.Visible[i] = !m_View.Fabric.Visible[i];
            Refresh();
        });
        eye->AddClass("humanoid-scene-tool");
        eye->AddClass(fabric.Visible[i] ? "humanoid-tool-preview" : "humanoid-tool-hidden");
        eye->SetTooltip(fabric.Visible[i] ? "Hide in preview" : "Show in preview");
        if (fabric.Visible[i])
            eye->AddClass("humanoid-visible");
    }
    auto& layers = ToolRow(outfit);
    for (int direction : {-1, 1})
    {
        auto* button = ToolButton(layers, "humanoid-option", direction < 0 ? "Move up" : "Move down", [this, direction] {
            auto pattern = Tailoring::Read(m_Document.Model);
            const int pos = pattern.Layer(m_View.Fabric.Selected);
            const int next = pos + direction;
            if (next < 0 || next >= (m_Settings.Skirt ? 5 : 4))
                return;
            m_History.Begin(m_Undo, "Reorder outfit");
            std::swap(pattern.Order[pos], pattern.Order[next]);
            if (pattern.Spacing == 0)
                pattern.Spacing = .002f;
            pattern.Store(m_Document.Model);
            m_History.Commit();
            Refresh();
        });
        const int next = fit.Layer(fabric.Selected) + direction;
        button->SetEnabled(next >= 0 && next < count);
    }
    auto& tools = ToolRow(fields, "inspector-subtab-row");
    for (int i = 0; i < 3; ++i)
    {
        constexpr const char* pages[] = {"Fit", "Pattern", "Simulation"};
        auto* button = ToolButton(tools, "segmented-button", pages[i], [this, i] { m_OutfitTab = i; Refresh(); });
        if (m_OutfitTab == i)
            button->AddClass("segmented-button-selected");
    }
    const auto& extras = m_Document.Model["asset"]["extras"];
    const bool imported = extras.contains("garmentGeometry") &&
                          extras["garmentGeometry"].contains(FabricInspection::Names[fabric.Selected]);
    if (m_OutfitTab == 1 && imported)
        return AddImportedPattern(fields);
    if (m_OutfitTab == 1)
        return AddPattern(fields);
    if (m_OutfitTab == 2)
        return AddClothControls(fields);
    auto& inspection = Section(fields, "Fabric properties");
    auto& tabs = ToolRow(inspection, "inspector-subtab-row");
    constexpr const char* modes[] = {"Shaded", "Strain", "Contact"};
    for (int i = 0; i < 3; ++i)
    {
        auto* button = ToolButton(tabs, "segmented-button", modes[i], [this, i] {
            m_View.Fabric.Mode = i;
            m_View.Fabric.Visible[m_View.Fabric.Selected] = true;
            m_View.Clothing = true;
            m_View.Clay = m_View.Rig = m_View.Wire = false;
            Refresh();
        });
        if (i == fabric.Mode)
            button->AddClass("segmented-button-selected");
    }
    InspectorUI::AddReadoutRow(&inspection, "Peak stretch", "Largest fitted edge extension", "—", nullptr)
        ->SetId("FabricStats");
    InspectorUI::AddReadoutRow(&inspection, "Body contact", "Triangles touching fitted body volumes", "—", nullptr)
        ->SetId("FabricContact");
    if (fabric.Mode == 1)
        Caption(inspection, "Blue −25%     Green rest     Red +25%");
    if (fabric.Mode == 2)
        Caption(inspection, "Red marks estimated body contact.");
    InspectorUI::AddActionButton(&inspection, "humanoid-template", "Reset garment fit", [this] {
        m_History.Begin(m_Undo, "Reset garment fit");
        auto pattern = Tailoring::Read(m_Document.Model);
        pattern.Panels[m_View.Fabric.Selected] = {};
        pattern.Seam[m_View.Fabric.Selected] = 1;
        pattern.Store(m_Document.Model);
        for (auto& mesh : m_Document.Model["meshes"])
            if (FabricInspection::Garment(Name(mesh, "")) == m_View.Fabric.Selected && mesh.contains("weights"))
                for (auto& value : mesh["weights"])
                    value = 0.f;
        m_History.Commit();
        Refresh();
    });
}

void HumanoidPanel::AddGroomBrushes(UIElement& fields)
{
    using Brush = StrandGroom::Brush;
    auto& brushes = Section(fields, "Strands", "humanoid-symbol-hair");
    auto& bar = ToolRow(brushes, "inspector-subtab-row");
    constexpr const char* names[] = {"Orbit", "Comb", "Trim", "Tint", "Restore"};
    for (int i = 0; i < 5; ++i)
    {
        const auto mode = static_cast<Brush>(i);
        auto* button = ToolButton(bar, "segmented-button", names[i], [this, mode] {
            m_BrushMode = mode;
            m_View.Hair = true;
            m_View.Frame.clear();
            m_View.Clay = false;
            Refresh();
        });
        if (mode == m_BrushMode)
            button->AddClass("segmented-button-selected");
    }
    auto radius = [this](float v) { m_GroomRadius = std::clamp(v, 3.f, 96.f); };
    auto row = InspectorDrag::AddFloatSliderRow(&brushes, "Radius", m_GroomRadius, 3, 96, radius, radius, "Preview pixels");
    AddPropertyIcon(*row.Label, "Hair");
    if (m_BrushMode == Brush::Tint)
    {
        auto color = InspectorUI::AddColorSwatchRow(&brushes, "Accent", "Choose tint", m_Accent,
                                                    std::format("#{:06X}", m_Accent & 0xffffff));
        auto open = [this](UIEvent& e) {
            e.Stop();
            if (!m_OpenPicker)
                return;
            ColorPickerCallbacks picker;
            picker.onApply = [weak = UIElement::MakeWeakRef(this)](uint32 value, float) {
                if (auto* panel = weak.Get())
                {
                    panel->m_Accent = value | 0xff000000;
                    panel->Refresh();
                }
            };
            m_OpenPicker(m_Accent, 1, std::move(picker));
        };
        color.Swatch->RegisterEventHandler(kEventMouseDown, open);
        color.Value->RegisterEventHandler(kEventMouseDown, open);
    }
    auto& actions = ToolRow(brushes);
    ToolIconButton(actions, "humanoid-option", "humanoid-icon-open", "Load style…", [this] {
        auto path = Platform::SelectFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Groom edits", "*.json");
        if (path.empty())
            return;
        std::string bytes;
        if (!ReadFileTextShared(path, bytes) || bytes.size() > 16000000)
            return Status("Choose a readable groom style.");
        auto data = Json::parse(bytes, nullptr, false);
        if (!data.is_object() || data.value("strands", Json{}) != m_View.Scalp.Count() ||
            !data.contains("edits") || !data["edits"].is_array() || data["edits"].size() > m_View.Scalp.Count())
            return Status("Style must match the source strand count.");
        m_History.Begin(m_Undo, "Load groom edits");
        m_View.Scalp.SetEdits(data["edits"]);
        m_Document.Model["groom"] = m_View.Scalp.Edits();
        m_History.Commit();
        Refresh();
    });
    ToolIconButton(actions, "humanoid-option", "humanoid-icon-save", "Save style…", [this] {
        const auto path = Platform::SaveFile(EngineCore::GetInstance().GetResolvedAssetRoot(), "Groom edits", "*.json");
        if (path.empty())
            return;
        const Json data{{"strands", m_View.Scalp.Count()}, {"edits", m_View.Scalp.Edits()}};
        Status(LowerCaseExtension(path) == ".json" && FileSystem::ReplaceFileContents(path, data.dump()) ?
               "Saved groom edits." : "Choose a writable .json file.");
    });
    ToolButton(actions, "humanoid-option", "Clear edits", [this] {
        m_History.Begin(m_Undo, "Clear groom edits");
        m_Document.Model.erase("groom");
        m_View.Scalp.SetEdits({});
        m_History.Commit();
        Refresh();
    });
}

void HumanoidPanel::AddGaze(UIElement& fields)
{
    auto& section = Section(fields, "Eye motion", "humanoid-symbol-eyes");
    auto& modes = ToolRow(section, "inspector-subtab-row");
    constexpr const char* names[] = {"Off", "Idle", "Follow cursor"};
    for (int i = 0; i < 3; ++i)
    {
        auto* button = ToolButton(modes, "segmented-button", names[i], [this, i] {
            m_EyeMode = i;
            Refresh();
        });
        button->SetId("EyeMode" + std::to_string(i));
    }
    auto& heading = ToolRow(section);
    auto value = std::make_unique<Label>();
    value->SetId("GazeValue");
    value->AddClass("humanoid-option");
    heading.AddChild(std::move(value));
    ToolButton(heading, "humanoid-option", "Center gaze", [this] {
        m_EyeMode = 0;
        m_View.Gaze = {};
        m_Dirty = true;
    })->SetId("CenterGaze");
    auto area = std::make_unique<UIElement>();
    auto* pad = area.get();
    pad->SetId("GazePad");
    pad->AddClass("humanoid-pad");
    pad->SetTooltip("Drag to aim both eyes. Manual edits stop automatic motion.");
    for (const char* style : {"humanoid-axis-x", "humanoid-axis-y", "humanoid-dot"})
    {
        auto child = std::make_unique<UIElement>();
        child->AddClass(style);
        child->SetId(style);
        pad->AddChild(std::move(child));
    }
    auto aim = [this, pad](UIEvent& e) {
        const auto bounds = pad->GetWindowRect();
        const glm::vec2 size(std::max(1.f, bounds.Width - 16), std::max(1.f, bounds.Height - 16));
        const glm::vec2 point(e.WindowX - bounds.X - 8, e.WindowY - bounds.Y - 8);
        m_View.Gaze = glm::clamp(2.f * point / size - 1.f, -1.f, 1.f);
        m_EyeMode = 0;
        m_Dirty = true;
        e.Stop();
    };
    pad->RegisterEventHandler(kEventMouseDown, [this, pad, aim](UIEvent& e) {
        m_Aiming = true;
        e.Capture(pad);
        aim(e);
    });
    pad->RegisterEventHandler(kEventMouseMove, [this, aim](UIEvent& e) { if (m_Aiming) aim(e); });
    for (auto event : {kEventMouseUp, kEventMouseCancel})
        pad->RegisterEventHandler(event, [this](UIEvent&) { m_Aiming = false; });
    section.AddChild(std::move(area));
}

void HumanoidPanel::UpdateGaze()
{
    auto* pad = FindById<UIElement>("GazePad"_sid).Get();
    if (!pad)
        return;
    if (auto* dot = pad->FindById("humanoid-dot"_sid))
    {
        const auto size = glm::vec2(pad->GetLayoutWidth(), pad->GetLayoutHeight());
        const auto pos = (size - 16.f) * (.5f * m_View.Gaze + .5f) + 1.f;
        UI::Layout::SetAbsolutePosition(*dot, {pos.x, pos.y, 14, 14});
    }
    if (auto* value = FindById<Label>("GazeValue"_sid).Get())
        value->SetText(std::format("Gaze   {} / {}", std::lround(100 * m_View.Gaze.x), std::lround(-100 * m_View.Gaze.y)));
    for (int i = 0; i < 3; ++i)
        if (auto* button = FindById<UIElement>(HashStringId("EyeMode" + std::to_string(i))).Get())
        {
            if (i == m_EyeMode)
                button->AddClass("segmented-button-selected");
            else
                button->RemoveClass("segmented-button-selected");
        }
}

void HumanoidPanel::Refresh()
{
    m_Dirty = true;
    UpdateButtons();
    if (auto* label = FindById<Label>("CharacterName"_sid).Get())
        label->SetText(m_Name + "  ·  " + (m_Output ? "Export" : m_ViewSettings ? "View settings" : m_Page));
    if (auto* search = FindById<SearchFieldWithFilter>("HumanoidSearch"_sid).Get())
    {
        if (m_Page == "Pose" && !m_ViewSettings && !m_Output)
            search->RemoveClass("hidden");
        else
            search->AddClass("hidden");
        if (search->GetValue() != m_JointFilter)
            search->SetValue(m_JointFilter);
    }
    auto* fields = FindById<UIElement>("CharacterFields"_sid).Get();
    if (!fields)
        return;
    m_Aiming = false;
    fields->RemoveAllChildren();
    for (const auto* page : kPages)
    {
        if (auto* button = m_Stage ? m_Stage->FindById<Button>(HashStringId(std::string("Humanoid") + page)).Get() : nullptr)
        {
            const bool available = std::string_view(page) == "Face" || std::string_view(page) == "Eyes" ||
                (std::string_view(page) == "Hair" && !m_View.Scalp.Empty()) ||
                (std::string_view(page) == "Animation" && !m_View.Playback.Clips.empty());
            if (m_View.Face && !available)
                button->AddClass("humanoid-quiet");
            else
                button->RemoveClass("humanoid-quiet");
            if (m_Page == page)
                button->AddClass("humanoid-page-current");
            else
                button->RemoveClass("humanoid-page-current");
        }
    }
    if (m_Page != m_ScrollPage || m_Output != m_ScrollOutput || m_ViewSettings != m_ScrollViewSettings)
    {
        if (auto* scroll = FindById<ScrollView>("HumanoidScroll"_sid).Get())
            scroll->SetScrollY(0);
        m_ScrollPage = m_Page;
        m_ScrollOutput = m_Output;
        m_ScrollViewSettings = m_ViewSettings;
    }
    if (m_View.Face)
        Status(m_CanRefit ? "Save a copy to refit facial joints and expressions." : "Neutral face edits only. Rig refitting unavailable.");
    else
        Status("Save to Assets, then drag the model into a scene.");
    if (m_Output)
        return AddOutput(*fields);
    if (!m_ViewSettings && m_Page == "Face")
        return AddFaceWorkspace(*fields);
    if (!m_ViewSettings && m_Page == "Feet")
        return AddFeetWorkspace(*fields);
    if (m_ViewSettings)
    {
        auto& view = Section(*fields, "View settings");
        Control(view, "Exposure", m_View.Exposure, [this](float v) { m_View.Exposure = v; }, .2f, 2.f);
        if (!m_View.Face)
            Control(view, "Brush radius", m_Brush, [this](float v) { m_Brush = v; }, .005f, .25f);
        Control(view, "Yaw", m_View.Yaw, [this](float v) { m_View.Yaw = v; }, -180, 180);
        Control(view, "Pitch", m_View.Pitch, [this](float v) { m_View.Pitch = v; }, -90, 90);
        InspectorUI::AddActionButton(&view, "humanoid-template", "Reset view", [this] {
            m_View.Markers = m_Turn = false;
            m_View.Pan = {};
            m_View.Yaw = m_View.Pitch = 0;
            m_View.Zoom = 1;
            Refresh();
        });
        auto* rulerRow = InspectorUI::AddRow(&view);
        InspectorUI::AddLabel(rulerRow, "Height ruler");
        InspectorUI::AddToggle(InspectorUI::AddFieldContainer(rulerRow), m_View.ShowHeightRuler)
            ->SetOnValueChanged([this](bool on) {
                m_View.ShowHeightRuler = on;
                auto prefs = Editor::OpenEditorPreferences();
                std::string err;
                (void)prefs.Load(&err);
                prefs.SetBool("humanoid.showHeightRuler", on);
                (void)prefs.Save(&err);
                m_Dirty = true;
                UpdateButtons();
            });
        Caption(view, m_View.Face ? "Right-drag + WASD to move. Alt+drag to orbit. Space+drag to pan. Scroll to zoom. F to frame."
                                  : "Right-drag + WASD to move. Alt+drag to orbit. Space+drag to pan. Scroll to zoom. F to frame. Enable Markers and drag the surface to sculpt. Hold Shift to change depth.");
        if (!m_View.Face)
        {
            auto& bar = ToolRow(view,"inspector-subtab-row");
            constexpr const char* brushes[] = {"Move","Smooth","Restore"};
            for (int i = 0; i < 3; ++i)
            {
                auto* button = ToolButton(bar,"segmented-button",brushes[i],[this,i] {
                    m_SmoothBrush = i;
                    m_View.Markers = true;
                    Refresh();
                });
                if (i == m_SmoothBrush)
                    button->AddClass("segmented-button-selected");
            }
            if (m_SmoothBrush)
            {
                Control(view, "Strength",m_SmoothStrength,[this](float v) { m_SmoothStrength = v; }, .01f,1.f);
                InspectorUI::AddActionButton(&view,"humanoid-template","Clear smoothing",[this] {
                    m_History.Begin(m_Undo,"Clear sculpt smoothing");
                    ClearSmoothing(m_Document);
                    m_History.Commit();
                    Refresh();
                });
            }
        }
        auto& refs = Section(*fields, "Drawing references");
        auto& tabs = ToolRow(refs, "inspector-subtab-row");
        constexpr const char* names[] = {"Front", "3/4", "Profile", "Back"};
        for (int i = 0; i < 4; ++i)
        {
            auto* button = ToolButton(tabs, "segmented-button", names[i], [this,i] {
                m_Turn = false;
                m_View.SelectDrawing(i);
                Refresh();
            });
            if (m_View.DrawingIndex == i)
                button->AddClass("segmented-button-selected");
        }
        auto& actions = ToolRow(refs);
        ToolButton(actions, "humanoid-option", "Load PNG…", [this] { LoadDrawing(); });
        if (m_View.Drawing().Photo.Valid)
        {
            ToolButton(actions, "humanoid-option", "Fit silhouette", [this] { m_View.FitDrawing(); Refresh(); });
            ToolButton(actions, "humanoid-option", "Clear", [this] {
                m_View.Drawing() = {};
                m_View.Reference = false;
                Refresh();
            });
            auto alignViews = [this] {
                const auto active = m_View.DrawingIndex;
                m_Turn = false;
                for (int i = 0; i < int(m_View.Drawings.size()); ++i)
                {
                    if (!m_View.Drawings[i].Photo.Valid)
                        continue;
                    m_View.SelectDrawing(i);
                    m_View.Render(m_Document,m_Settings,m_Page);
                    m_View.FitDrawing();
                }
                m_View.SelectDrawing(active);
                Refresh();
            };
            InspectorUI::AddActionButton(&refs,"humanoid-template","Align all views",alignViews);
            if (m_Starter)
            {
                auto option = [&](const char* title, bool& value) {
                    auto* row = InspectorUI::AddRow(&refs);
                    InspectorUI::AddLabel(row,title);
                    InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row),value)->SetOnValueChanged(
                        [this,&value](bool enabled) { value = enabled; m_Dirty = true; });
                };
                option("Calibrate views",m_View.CalibrateDrawings);
                if (m_View.DrawingIndex == 2)
                    option("Lower side arms",m_View.ProfileArms);
                if (m_View.DrawingIndex == 0 || m_View.DrawingIndex == 3)
                {
                    Caption(refs,"For hidden joints, choose a pin and click its position on the drawing.");
                    auto& pins = ToolRow(refs);
                    pins.AddClass("humanoid-grid");
                    for (int i = 0; i < int(DrawingFit::Labels.size()); ++i)
                    {
                        auto* pin = ToolButton(pins,"humanoid-option",DrawingFit::Labels[i],[this,i] {
                            m_View.PinIndex = m_View.PinIndex == i ? -1 : i;
                            m_View.Reference = true;
                            Refresh();
                        });
                        if (m_View.PinIndex == i)
                            pin->AddClass("humanoid-on");
                    }
                    InspectorUI::AddActionButton(&refs,"humanoid-template","Clear joint pins",[this] {
                        m_View.Drawing().Pins = {};
                        m_View.PinIndex = -1;
                        Refresh();
                    });
                }
                auto& fit = ToolRow(refs);
                for (bool pose : {false,true})
                    ToolButton(fit,"humanoid-option",pose ? "Fit body + pose" : "Fit body",[this,pose,alignViews] {
                        m_History.Begin(m_Undo,"Fit drawings");
                        const bool success = m_View.Reconstruct(m_Document,pose);
                        m_History.Commit();
                        if (!success)
                            return Status("Use a full figure on a plain or transparent background.");
                        m_Play = false;
                        m_View.Frame = "Body";
                        if (m_View.CalibrateDrawings)
                            alignViews();
                        else
                            Refresh();
                    });
            }
            const auto& d = m_View.Drawing();
            Control(refs,"Crown %",100.f*d.Crown,[this](float v) {
                auto& view = m_View.Drawing();
                view.Crown = std::min(v*.01f,view.Floor-.051f);
            },0,94);
            Control(refs,"Floor %",100.f*d.Floor,[this](float v) {
                auto& view = m_View.Drawing();
                view.Floor = std::max(v*.01f,view.Crown+.051f);
            },6,100);
            Control(refs, "Opacity", d.Alpha, [this](float v) { m_View.Drawing().Alpha = v; });
            Control(refs, "Scale", d.Scale, [this](float v) { m_View.Drawing().Scale = v; }, .1f, 6.f);
            Control(refs, "Horizontal", d.Offset.x, [this](float v) { m_View.Drawing().Offset.x = v; }, -1, 1);
            Control(refs, "Vertical", d.Offset.y, [this](float v) { m_View.Drawing().Offset.y = v; }, -1, 1);
        }
    }
    else if (m_Page == "Eyes" && (m_View.Face || m_Starter))
    {
        Status("Drag the dot to aim both eyes in the preview.");
        AddGaze(*fields);
        if (m_Starter)
        {
            AddMorphs(Section(*fields, "Eyes"));
            AddMaterials(*fields);
        }
    }
    else if (m_View.Face && m_Page == "Hair" && !m_View.Scalp.Empty())
    {
        Status("Add to Assets saves the neutral head with fitted hair and physics controls.");
        AddGroomBrushes(*fields);
        auto& fit = Section(*fields, "Groom", "humanoid-symbol-hair");
        InspectorUI::AddActionButton(&fit, "humanoid-template",
            m_View.AutoFit ? "Use source placement" : "Auto fit to head", [this] {
                const auto edits = m_View.Scalp.Edits();
                if (!m_View.FitScalp(!m_View.AutoFit))
                    return Status("The source roots are too far from the scalp.");
                m_View.Scalp.SetEdits(edits);
                Refresh();
            })->SetId("GroomFit");
        auto& physics = Section(*fields, "Hair physics", "humanoid-symbol-dynamics");
        auto& scalp = m_View.Scalp;
        InspectorUI::AddActionButton(&physics, "humanoid-template",
            scalp.Simulate ? "Pause simulation" : "Start simulation", [this] {
                m_View.Scalp.Simulate = !m_View.Scalp.Simulate;
                Refresh();
            })->SetId("GroomPlay");
        auto setting = [&](const char* name, float& value, float low) {
            auto set = [this, &value, low](float v) {
                value = std::clamp(v, low, 1.f);
                m_Dirty = true;
            };
            auto row = InspectorDrag::AddFloatSliderRow(&physics, name, value, low, 1.f, set, set, name);
            AddPropertyIcon(*row.Label, name);
        };
        setting("Wind", scalp.Wind, -1.f);
        setting("Stiffness", scalp.Stiffness, 0.f);
        setting("Damping", scalp.Damping, 0.f);
        InspectorUI::AddActionButton(&physics, "humanoid-template", "Reset motion", [this] {
            m_View.Scalp.Simulate = false;
            m_View.Scalp.ResetMotion();
            Refresh();
        })->SetId("GroomReset");
    }
    else if (m_View.Face && m_Page == "Animation" && !m_View.Playback.Clips.empty())
    {
        Status("Select a clip to play. Drag Time to inspect a pose.");
        AddFacePlayback(*fields);
    }
    else if (m_View.Face)
    {
        auto& section = Section(*fields, "Face");
        for (size_t i = 0; i < FaceShape::Labels.size(); ++i)
            Control(section, FaceShape::Labels[i], m_Document.Model.at("face")[i].get<float>(),
                    [this, i](float value) { m_Document.Model["face"][i] = value; }, -1.f, 1.f, "Face");
    }
    else if (m_Page == "Presets")
        AddPresets(*fields);
    else if (m_Page == "Pose")
        AddPose(*fields);
    else if (m_Page == "Animation")
        AddAnimation(*fields);
    else if (m_Page == "Dynamics")
        AddDynamics(*fields);
    else if (!m_View.Face && !m_Starter && m_Page == "Face" && m_View.ImportedFace)
    {
        auto& extras = m_Document.Model["asset"]["extras"];
        if (!extras.is_object())
            extras = Json::object();
        if (!extras.contains("luciaFace") || !extras["luciaFace"].is_array() ||
            extras["luciaFace"].size() != FaceShape::Labels.size())
            extras["luciaFace"] = std::vector<float>(FaceShape::Labels.size(), 0.f);
        auto& section = Section(*fields, "Face");
        for (size_t i = 0; i < FaceShape::Labels.size(); ++i)
        {
            const float value = extras["luciaFace"][i].is_number() ? extras["luciaFace"][i].get<float>() : 0.f;
            Control(section, FaceShape::Labels[i], value,
                    [this, i](float v) { m_Document.Model["asset"]["extras"]["luciaFace"][i] = v; },
                    -1.f, 1.f, "Face");
        }
        InspectorUI::AddActionButton(&section, "humanoid-template", "Reset face", [this] {
            m_Document.Model["asset"]["extras"]["luciaFace"] = std::vector<float>(FaceShape::Labels.size(), 0.f);
            Refresh();
        });
        AddMaterials(*fields);
    }
    else
    {
        if (m_Page == "Clothing")
        {
            Status("Visibility, catalog styling, Pull/Pin tests, and fabric inspection apply to the preview.");
            AddOutfit(*fields);
            if (!m_Starter || m_OutfitTab)
                return;
        }
        if (m_Page == "Style")
            InspectorUI::AddActionButton(fields, "humanoid-template", m_View.Illustrated ? "Smooth shading" : "Illustrated shading",
                [this] { m_View.Illustrated = !m_View.Illustrated; Refresh(); });
        if (m_Starter && m_Settings.Detailed && (m_Page == "Hands" || m_Page == "Feet"))
            AddDigits(*fields);
        if (m_Page != "Style")
            AddMorphs(Section(*fields, m_Page));
        AddMaterials(*fields);
    }
}

void HumanoidPanel::AddPresets(UIElement& fields)
{
    auto& templates = Section(fields, "Presets");
    Caption(templates, "Start a new character. Save any edits first.");
    for (const std::string name : {"Starter", "Alpine", "Sunset", "Anime"})
    {
        InspectorUI::AddActionButton(&templates, "humanoid-template", name, [this, name] {
            m_Starter = true;
            m_Settings = {};
            m_Settings.Skirt = name == "Sunset" || name == "Anime";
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
                    if (name == "Anime" && (mesh["name"] == "Right iris" || mesh["name"] == "Left iris"))
                        mesh["weights"][0] = 1.f;
                    if (name == "Anime" && mesh["name"] == "Mouth")
                        mesh["weights"][1] = .65f;
                }
                for (auto& material : m_Document.Model["materials"])
                    if (material["name"] == "Jacket")
                        material["pbrMetallicRoughness"]["baseColorFactor"] =
                            alpine ? Json::array({.08, .17, .56, 1}) : Json::array({.75, .12, .08, 1});
            }
            m_Page = "Body";
            ResetPreview();
            m_View.Illustrated = name == "Anime";
            Refresh();
        });
    }
}

void HumanoidPanel::ApplyJoint(size_t index, const glm::quat& q, bool mirror)
{
    auto& nodes = m_Document.Model["nodes"];
    nodes[index]["rotation"] = {q.x, q.y, q.z, q.w};
    if (!m_Starter)
        return;
    m_Document.Model["asset"]["extras"].erase("posePreset");
    const auto name = Name(nodes[index], "");
    if (mirror && m_Mirror && (name.starts_with("Left") || name.starts_with("Right")))
    {
        const auto opposite = name.starts_with("Left") ? "Right" + name.substr(4) : "Left" + name.substr(5);
        for (auto& sibling : nodes)
            if (Name(sibling, "") == opposite)
                sibling["rotation"] = {q.x, -q.y, -q.z, q.w};
    }
}

void HumanoidPanel::SetPose(int index, float strength, bool correct)
{
    auto& model = m_Document.Model;
    auto& extras = model["asset"]["extras"];
    extras["posePreset"] = index;
    extras["poseStrength"] = strength;
    extras["poseCorrectives"] = correct;
    for (const auto& id : model["skins"][0]["joints"])
    {
        auto& node = model["nodes"][id.get<size_t>()];
        const auto rotation = Poses[index].Rotation(Name(node, ""), strength * .01f, correct);
        node["rotation"] = {rotation.x, rotation.y, rotation.z, rotation.w};
    }
    m_Play = false;
    m_View.Phase = 0;
}

void HumanoidPanel::AddPose(UIElement& fields)
{
    auto& model = m_Document.Model;
    if (!model.contains("skins") || model["skins"].empty() || !model.contains("nodes"))
    {
        auto& rig = Section(fields, "Rigging", "humanoid-tool-rig");
        Caption(rig, "Use an upright T-pose with baked transforms.");
        InspectorUI::AddActionButton(&rig, "humanoid-template", "Build rig", [this] {
            auto result = RigTools::Bind(m_Document);
            if (result.Binary.empty())
                return Status("Use uncompressed T-pose geometry with baked transforms.");
            CharacterPreview fitted;
            fitted.Starter = false;
            if (!fitted.Load(result))
                return Status("Unable to load the fitted rig.");
            m_Document = std::move(result);
            ResetPreview();
            Refresh();
            Status("Fitted rig in memory. Save a copy to keep it.");
        });
        return;
    }
    if (m_Starter)
    {
        auto& presets = Section(fields, "Pose", "humanoid-tool-rig");
        if (m_View.Skeleton)
            Status("Drag a joint or its twist ring. Shift edits one side.");
        auto& options = ToolRow(presets);
        auto toggle = [this, &options](const char* title, bool& flag) {
            auto* button = ToolButton(options, "humanoid-option", title, [this, &flag] {
                flag = !flag;
                Refresh();
            });
            if (flag)
                button->AddClass("humanoid-on");
        };
        toggle("Skeleton", m_View.Skeleton);
        toggle("Mirror edits", m_Mirror);
        const auto extras = model["asset"].value("extras", Json::object());
        const auto selected = extras.contains("posePreset") && extras["posePreset"].is_number_integer() ? extras["posePreset"].get<int>() : -1;
        auto& grid = ToolRow(presets);
        grid.AddClass("humanoid-grid");
        for (int i = 0; i < int(Poses.size()); ++i)
        {
            auto* button = ToolButton(grid, "humanoid-pose", Poses[i].Name, [this, i] {
                m_History.Begin(m_Undo, Poses[i].Name);
                SetPose(i, 100, true);
                m_History.Commit();
                Refresh();
            });
            button->AddClass("humanoid-pose-" + std::to_string(i));
            button->SetId("Pose" + std::to_string(i));
            if (i == selected)
                button->AddClass("humanoid-on");
        }
        if (selected >= 0 && selected < int(Poses.size()))
        {
            const auto strength = extras.contains("poseStrength") && extras["poseStrength"].is_number() ? std::clamp(extras["poseStrength"].get<float>(), 0.f, 100.f) : 100.f;
            const auto correct = !extras.contains("poseCorrectives") || extras["poseCorrectives"] != false;
            Control(presets, "Pose strength", strength, [this, selected, correct](float value) {
                SetPose(selected, value, correct);
            }, 0, 100, "Pose");
            auto* button = ToolButton(presets, "humanoid-option", "Pose correctives",
                [this, selected, correct, strength] {
                    m_History.Begin(m_Undo, "Pose correctives");
                    SetPose(selected, strength, !correct);
                    m_History.Commit();
                    Refresh();
                });
            button->SetTooltip("Counter-rotate the head and feet to compensate for the pose");
            if (correct)
                button->AddClass("humanoid-on");
        }
        InspectorUI::AddActionButton(&presets, "humanoid-template", "Bind last sculpt to pose", [this] {
            m_History.Begin(m_Undo, "Bind sculpt to pose");
            const bool captured = CaptureCorrective(m_Document);
            m_History.Commit();
            Refresh();
            Status(captured ? "The last sculpt fades as joints move away from this pose." :
                              "Drag a marker to sculpt the correction first.");
        });
        if (extras.contains("correctives"))
            InspectorUI::AddActionButton(&presets, "humanoid-template", "Unbind sculpt corrections", [this] {
                m_History.Begin(m_Undo, "Unbind sculpt corrections");
                m_Document.Model["asset"]["extras"].erase("correctives");
                m_History.Commit();
                Refresh();
            });
        InspectorUI::AddActionButton(&presets, "humanoid-template", "Mirror pose", [this] {
            m_History.Begin(m_Undo, "Mirror pose");
            auto& nodes = m_Document.Model["nodes"];
            const auto before = nodes;
            for (const auto& id : m_Document.Model["skins"][0]["joints"])
            {
                auto& node = nodes[id.get<size_t>()];
                const std::string name = Name(node, "");
                node.erase("rotation");
                const auto opposite = name.starts_with("Left") ? "Right" + name.substr(4) :
                    name.starts_with("Right") ? "Left" + name.substr(5) : name;
                for (const auto& source : before)
                    if (Name(source, "") == opposite && source.contains("rotation"))
                    {
                        const auto& q = source["rotation"];
                        node["rotation"] = {q[0], -q[1].get<float>(), -q[2].get<float>(), q[3]};
                        break;
                    }
            }
            m_Document.Model["asset"]["extras"].erase("posePreset");
            m_Play = false;
            m_History.Commit();
            Refresh();
        });
    }
    const auto& skins = model["skins"];
    if (!m_Starter && m_Skin < skins.size() && skins[m_Skin].contains("joints"))
    {
        auto& presets = Section(fields, "Retarget pose", "humanoid-tool-rig");
        auto& grid = ToolRow(presets);
        grid.AddClass("humanoid-grid");
        for (int i = 0; i < int(Poses.size()); ++i)
        {
            auto* button = ToolButton(grid, "humanoid-pose", Poses[i].Name, [this,i] {
                auto& doc = m_Document.Model;
                const auto& joints = doc["skins"][m_Skin]["joints"];
                m_History.Begin(m_Undo, "Retarget Humanoid pose");
                int mapped = 0;
                for (const auto& id : joints)
                {
                    if (!id.is_number_integer() || id.get<size_t>() >= doc["nodes"].size())
                        continue;
                    auto& node = doc["nodes"][id.get<size_t>()];
                    const auto canonical = RigTools::Joint(Name(node,""));
                    if (canonical.empty() || node.contains("matrix"))
                        continue;
                    const auto key = std::to_string(id.get<size_t>());
                    auto& rest = m_RestRotations[key];
                    if (rest.is_null())
                        rest = node.value("rotation", Json::array({0,0,0,1}));
                    if (!rest.is_array() || rest.size() != 4 ||
                        !std::ranges::all_of(rest, [](const Json& v) { return v.is_number(); }))
                        continue;
                    const auto q = glm::quat(rest[3].get<float>(),rest[0].get<float>(),rest[1].get<float>(),
                                              rest[2].get<float>()) * Poses[i].Rotation(canonical, 1.f, true);
                    node["rotation"] = {q.x,q.y,q.z,q.w};
                    ++mapped;
                }
                m_Play = false;
                m_History.Commit();
                Refresh();
                Status(std::format("Applied pose to {} matching joints.", mapped));
            });
            button->AddClass("humanoid-pose-" + std::to_string(i));
        }
    }
    if (skins.size() > 1)
    {
        auto selectors = std::make_unique<UIElement>();
        selectors->AddClass("humanoid-skins");
        for (size_t i = 0; i < skins.size(); ++i)
        {
            const std::string title = Name(skins[i], "Skin " + std::to_string(i + 1));
            auto* button = InspectorUI::AddActionButton(selectors.get(), "humanoid-template", title, [this, i] {
                m_Skin = i;
                m_JointPage = 0;
                Refresh();
            });
            if (button)
            {
                button->AddClass("humanoid-scene-tool");
                button->AddClass("humanoid-tool-rig");
                if (i == m_Skin)
                    button->AddClass("humanoid-on");
            }
        }
        fields.AddChild(std::move(selectors));
    }
    const auto& skin = skins[m_Skin];
    if (!skin.contains("joints"))
        return;
    constexpr size_t kPageSize = 24;
    size_t matched = 0;
    if (m_JointPage)
        InspectorUI::AddActionButton(&fields, "humanoid-template", "Previous joints", [this] { --m_JointPage; Refresh(); });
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
        const auto title = Name(node, "Joint " + std::to_string(index));
        if (ToLowerAscii(title).find(ToLowerAscii(m_JointFilter)) == std::string::npos)
            continue;
        if (matched++ < m_JointPage * kPageSize)
            continue;
        if (matched > (m_JointPage + 1) * kPageSize)
        {
            InspectorUI::AddActionButton(&fields, "humanoid-template", "Next joints", [this] { ++m_JointPage; Refresh(); });
            break;
        }
        const auto rotation = node.value("rotation", Json::array({0, 0, 0, 1}));
        if (!rotation.is_array() || rotation.size() != 4 ||
            !std::ranges::all_of(rotation, [](const Json& value) { return value.is_number(); }))
            continue;
        const Mathematics::Quaternion q(rotation[3].get<float>(), rotation[0].get<float>(),
                                        rotation[1].get<float>(), rotation[2].get<float>());
        auto angles = std::make_shared<Mathematics::Vector3>(glm::degrees(glm::eulerAngles(q.GetGLM())));
        auto& section = Section(fields, title, "humanoid-tool-rig");
        constexpr const char* kAxes[] = {"Pitch", "Yaw", "Roll"};
        for (int axis = 0; axis < 3; ++axis)
        {
            Control(section, kAxes[axis], static_cast<glm::vec3>(*angles)[axis], [this, index, angles, axis](float value) {
                auto xyz = static_cast<glm::vec3>(*angles);
                xyz[axis] = value;
                *angles = Mathematics::Vector3(xyz);
                const Mathematics::Quaternion posed(glm::quat(glm::radians(xyz)));
                const auto& r = posed.GetGLM();
                ApplyJoint(index, r, true);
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

void HumanoidPanel::AddFacePlayback(UIElement& fields)
{
    auto& playback = m_View.Playback;
    auto& clip = playback.Clips[playback.Selected];
    auto& controls = Section(fields, clip.Name, "humanoid-symbol-animation");
    auto seek = [this](float time) {
        m_Play = false;
        m_View.Playback.Time = time;
        m_View.Playback.Active = true;
        m_Dirty = true;
        UpdateButtons();
    };
    auto row = InspectorDrag::AddFloatSliderRow(&controls, "Time", playback.Time, 0.f, clip.Duration(),
                                                 seek, seek, "Time");
    AddPropertyIcon(*row.Label, "Time");
    row.Slider->SetId("FaceTime");
    row.ValueField->SetId("FaceSeconds");
    auto rate = [this](float speed) { m_View.Playback.Speed = std::clamp(speed, .1f, 2.f); };
    auto speed = InspectorDrag::AddFloatSliderRow(&controls, "Speed", playback.Speed, .1f, 2.f,
                                                   rate, rate, "Speed");
    AddPropertyIcon(*speed.Label, "Speed");
    InspectorUI::AddActionButton(&controls, "humanoid-template", "Reset to neutral", [this] {
        m_Play = m_View.Playback.Active = false;
        m_View.Playback.Time = 0;
        Refresh();
    });
    auto& library = Section(fields, "Library", "humanoid-symbol-animation");
    for (size_t i = 0; i < playback.Clips.size(); ++i)
    {
        auto* button = InspectorUI::AddActionButton(&library, "humanoid-template", playback.Clips[i].Name, [this, i] {
            m_View.Playback.Selected = i;
            m_View.Playback.Time = m_Elapsed = 0.f;
            m_View.Playback.Active = m_Play = true;
            Refresh();
        });
        if (button)
        {
            button->SetId("FaceClip" + std::to_string(i));
            button->AddClass("humanoid-scene-tool");
            button->AddClass("humanoid-tool-play");
            if (playback.Selected == i)
                button->AddClass("humanoid-on");
        }
    }
}

void HumanoidPanel::AddAnimation(UIElement& fields)
{
    auto& clips = Section(fields, "Animation");
    auto& model = m_Document.Model;
    if (!model.contains("animations") || model["animations"].empty())
        return Caption(clips, "This character has no embedded clips.");
    if (!m_Starter)
    {
        auto* row = InspectorUI::AddRow(&clips);
        InspectorUI::AddLabel(row, "Auto-fix loops");
        auto* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Document.AutoFixLoops());
        toggle->SetTooltip("Smooth imported animation loops. Turn off to use the original keys for this character.");
        toggle->SetOnValueChanged([this](bool enabled) {
            m_History.Begin(m_Undo, "Toggle Humanoid loop correction");
            const bool changed = m_Document.SetAutoFixLoops(enabled);
            m_History.Commit();
            if (!changed)
                Status("Could not switch animation keys. Reopen the original GLB.");
            PostAction([this] { Refresh(); });
        });
    }
    auto& animations = model["animations"];
    for (size_t i = 0; i < animations.size(); ++i)
    {
        auto* field = InspectorUI::AddTextRow(&clips, "Clip " + std::to_string(i + 1),
                                             Name(animations[i], "Unnamed clip"));
        field->SetOnValueChanged([this, i](const std::string& name) {
            if (!name.empty())
            {
                m_History.Begin(m_Undo, "Rename Humanoid clip");
                m_Document.Model["animations"][i]["name"] = name;
                m_History.Commit();
            }
        });
    }
    if (m_Starter)
    {
        Control(clips, "Duration", m_Settings.Duration, [this](float v) { m_Settings.Duration = v; }, .5f, 10.f);
        Control(clips, "Time", m_View.Phase * m_Settings.Duration / 6.283185f, [this](float v) {
            m_Play = false;
            m_View.Phase = v * 6.283185f / m_Settings.Duration;
            UpdateButtons();
        }, 0.f, m_Settings.Duration);
        auto& library = Section(fields, "Library");
        for (const auto& [title, action] : std::initializer_list<std::pair<std::string, Motion>>{
                 {"Idle", Motion::Idle}, {"Nod", Motion::Nod}, {"Wave", Motion::Wave}, {"Walk", Motion::Walk}})
            InspectorUI::AddActionButton(&library, "humanoid-template", title, [this, title, action] {
                m_History.Begin(m_Undo, "Select Humanoid motion");
                m_Settings.Action = action;
                m_Document.Model["animations"][0]["name"] = title;
                m_View.Phase = 0;
                m_Play = m_Show = true;
                m_History.Commit();
                Refresh();
            });
        InspectorUI::AddActionButton(&library, "humanoid-template", "Keep this frame", [this] {
            m_History.Begin(m_Undo, "Keep Humanoid pose");
            m_Play = false;
            for (auto& node : m_Document.Model["nodes"])
            {
                const auto motion = SampleMotion(m_Settings.Action, Name(node, ""), m_View.Phase);
                if (motion == glm::quat(1, 0, 0, 0))
                    continue;
                const auto r = node.value("rotation", Json::array({0, 0, 0, 1}));
                const auto q = glm::quat(r[3].get<float>(), r[0].get<float>(), r[1].get<float>(), r[2].get<float>()) * motion;
                node["rotation"] = {q.x, q.y, q.z, q.w};
            }
            m_Settings.Action = Motion::Idle;
            m_Document.Model["animations"][0]["name"] = "Idle";
            m_View.Phase = 0;
            m_History.Commit();
            m_Page = "Pose";
            Refresh();
        });
    }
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
            if (m_Starter && i == 1 && target == "Blink")
                continue;
            if (m_Starter && (m_Page == "Hands" || m_Page == "Feet") && !part.starts_with(m_View.RightHand ? "Right " : "Left "))
                continue;
            const auto targetPage = PageFor(target);
            const auto page = targetPage == "Body" ? PageFor(part) : targetPage;
            if (m_Starter && m_Page == "Clothing" ? FabricInspection::Garment(part) != m_View.Fabric.Selected : m_Page != page)
                continue;
            found = true;
            const float value = mesh.contains("weights") && mesh["weights"].is_array() &&
                i < mesh["weights"].size() && mesh["weights"][i].is_number() ? mesh["weights"][i].get<float>() : 0.f;
            std::string label = part + " / " + target;
            if (m_Starter && (part == m_Page || part == "Mouth" || part == "Nose"))
                label = target == "Smile" || part == m_Page ? target : part + " " + target;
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
                            const float chain = std::hypot(.069f, offset) + std::hypot(reach - .069f, .42f * offset * fan);
                            text->SetText(std::format("Tip {:.1f} mm   Chain {:.1f} mm", delta.Length() * 1000.f, chain * 1000.f));
                        }
                    };
                    update(value);
                }
            }
            Control(fields, label, value,
                    [this, index, i, count, update, part, target](float weight) {
                        auto& weights = m_Document.Model["meshes"][index]["weights"];
                        if (!weights.is_array())
                            weights = std::vector<float>(count, 0.f);
                        weights[i] = weight;
                        if (m_Starter && target == "Blink" && part.ends_with("eye"))
                        {
                            const auto side = part.substr(0, part.find(' ') + 1);
                            for (auto& sibling : m_Document.Model["meshes"])
                                if (sibling["name"] == side + "iris" || sibling["name"] == side + "pupil" ||
                                    sibling["name"] == side + "glint")
                                    sibling["weights"][1] = weight;
                        }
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
        if (m_Starter && m_Page == "Clothing")
        {
            if (title != GarmentMaterial(materials, m_View.Fabric.Selected))
                continue;
        }
        else if (m_Page != "Style" && m_Page != PageFor(title) &&
            !(title == "Nails" && (m_Page == "Hands" || m_Page == "Feet")) &&
            !(m_Page == "Clothing" && title == "Jacket") &&
            !(m_Page == "Face" && title == "Skin") &&
            !(!m_Starter && m_Page == "Face" && materials.size() == 1))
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
        if (!std::ranges::all_of(color, [](const Json& value) { return value.is_number(); }))
            continue;
        const ColorLinear linear(color[0].get<float>(), color[1].get<float>(), color[2].get<float>(), 1.f);
        auto row = InspectorUI::AddColorSwatchRow(&section, "Color", "Pick a material color",
            InspectorUI::HdrColorToPickerState(linear, 1.f).Argb, InspectorUI::FormatColorRgb(linear.r, linear.g, linear.b));
        AddPropertyIcon(*row.Name, "drop");
        row.Swatch->SetId("HumanoidColor" + std::to_string(index));
        auto open = [this, index, swatch = UIElement::MakeWeakRef(row.Swatch),
                     label = UIElement::MakeWeakRef(row.Value)](UIEvent& e) {
            e.Stop();
            if (!m_OpenPicker)
                return Status("The color picker requires an Editor with package picker support.");
            auto& pbr = m_Document.Model["materials"][index]["pbrMetallicRoughness"];
            const Json original = pbr.value("baseColorFactor", Json::array({1, 1, 1, 1}));
            const bool hadColor = pbr.contains("baseColorFactor");
            const ColorLinear start(original[0], original[1], original[2], 1.f);
            const auto argb = InspectorUI::HdrColorToPickerState(start, 1.f).Argb;
            auto apply = [panel = UIElement::MakeWeakRef(this), swatch, label, index, original, hadColor, argb]
                (uint32 value, bool commit) {
                auto* owner = panel.Get();
                if (!owner || !swatch.Get() || !label.Get())
                    return;
                owner->m_History.Begin(owner->m_Undo, "Change Humanoid color");
                auto& material = owner->m_Document.Model["materials"][index]["pbrMetallicRoughness"];
                const auto rgb = InspectorUI::PickerStateToHdrColor(value, 1.f, 1.f);
                if (value == argb && !hadColor)
                    material.erase("baseColorFactor");
                else
                    material["baseColorFactor"] = value == argb ? original : Json::array({rgb.r, rgb.g, rgb.b, original[3]});
                InspectorUI::StyleColorSwatch(swatch.Get(), value);
                label.Get()->SetText(std::format("#{:06X}", value & 0xffffff));
                owner->m_Dirty = true;
                if (commit)
                {
                    owner->m_History.Commit();
                    owner->Refresh();
                }
            };
            ColorPickerCallbacks callbacks;
            callbacks.onValueChanging = [apply](uint32 color, float) { apply(color, false); };
            callbacks.onApply = [apply](uint32 color, float) { apply(color, true); };
            callbacks.onCancel = [apply, argb] { apply(argb, true); };
            m_OpenPicker(argb, 1.f, std::move(callbacks));
        };
        row.Swatch->RegisterEventHandler(kEventMouseDown, open);
        row.Value->RegisterEventHandler(kEventMouseDown, open);
        constexpr std::array<uint32, 16> skin{
            0xfffce4d5, 0xffffddbf, 0xfff1c8b3, 0xffe6b28f, 0xffdaa47c, 0xffcc9579, 0xffbf8466, 0xffae7257,
            0xff9a6145, 0xff89583f, 0xff774831, 0xff673a2c, 0xff593226, 0xff48291e, 0xff391e18, 0xff291815};
        constexpr std::array<uint32, 16> hair{
            0xfff4e4cd, 0xffddbe86, 0xffb88f5a, 0xff965c32, 0xff7a462a, 0xff5d3523, 0xff37221b, 0xff171619,
            0xffc6c4bf, 0xff817871, 0xffad482d, 0xff702633, 0xffa05d84, 0xff695092, 0xff27558a, 0xff287f80};
        constexpr std::array<uint32, 16> colors{
            0xfff4ede1, 0xffd29f75, 0xff9c603d, 0xff684638, 0xff637b43, 0xff358982, 0xff5584ad, 0xff24364c,
            0xffedb842, 0xffd96939, 0xffad3d46, 0xff863760, 0xff745093, 0xff9babb4, 0xff464954, 0xff19191d};
        const auto& palette = title == "Skin" ? skin : PageFor(title) == "Hair" ? hair : colors;
        const auto current = InspectorUI::HdrColorToPickerState(linear, 1.f).Argb;
        row.Value->SetText(std::format("#{:06X}", current & 0xffffff));
        std::vector<uint32> custom;
        if (model.contains("asset") && model["asset"].contains("extras") &&
            model["asset"]["extras"].contains("palette"))
            for (const auto& shade : model["asset"]["extras"]["palette"])
                if (shade.is_number_unsigned() && shade <= 0xffffffffu && custom.size() < 16)
                    custom.push_back(shade.get<uint32>() | 0xff000000u);
        std::vector<uint32> shades(palette.begin(), palette.end());
        shades.insert(shades.end(), custom.begin(), custom.end());
        for (size_t first = 0; first < shades.size(); first += 8)
        {
            auto& strip = ToolRow(section);
            for (const uint32 shade : std::span(shades).subspan(first, std::min<size_t>(8, shades.size() - first)))
            {
                auto chip = std::make_unique<Button>();
                chip->AddClass("humanoid-chip");
                chip->Style().Set(Style::BackgroundColor, shade);
                if (shade == current)
                    chip->AddClass("chosen");
                chip->SetTooltip(std::format("#{:06X}", shade & 0xffffff));
                chip->SetOnClick([this, shade, index, alpha = color[3]](UIEvent&) {
                    auto& material = m_Document.Model["materials"][index]["pbrMetallicRoughness"];
                    const auto rgb = InspectorUI::PickerStateToHdrColor(shade, 1.f, 1.f);
                    m_History.Begin(m_Undo, "Change Humanoid color");
                    material["baseColorFactor"] = {rgb.r, rgb.g, rgb.b, alpha};
                    m_History.Commit();
                    Refresh();
                });
                strip.AddChild(std::move(chip));
            }
        }
        if (m_Page == "Style" && model.contains("asset") &&
            (!model["asset"].contains("extras") || model["asset"]["extras"].is_object()))
        {
            const bool saved = std::ranges::find(custom, current) != custom.end();
            InspectorUI::AddActionButton(&section, "humanoid-template", saved ? "Remove swatch" : "Save swatch",
                [this,index,custom,saved] {
                    const auto& c = m_Document.Model["materials"][index]["pbrMetallicRoughness"]["baseColorFactor"];
                    if (!c.is_array() || c.size() != 4)
                        return Status("Choose a color first.");
                    const auto shade = InspectorUI::HdrColorToPickerState(ColorLinear(c[0],c[1],c[2],1.f), 1.f).Argb;
                    auto list = custom;
                    if (saved && std::ranges::find(list, shade) != list.end())
                        std::erase(list, shade);
                    else if (list.size() < 16 && std::ranges::find(list, shade) == list.end())
                        list.push_back(shade);
                    else
                        return Status("Choose a new color or remove a saved swatch.");
                    m_History.Begin(m_Undo, "Edit character palette");
                    m_Document.Model["asset"]["extras"]["palette"] = list;
                    m_History.Commit();
                    Refresh();
                });
        }
    }
}
}

namespace GameEngine::Humanoid
{
HumanoidPanel::~HumanoidPanel()
{
    if (m_Stage)
        UI::DispatchDestructionDetach(m_Stage.get());
    if (m_Bottom)
        UI::DispatchDestructionDetach(m_Bottom.get());
    if (auto* ui = GetOwnerManager(); ui && !m_TextureName.empty())
        ui->RemoveExternalTexture(m_TextureName);
    if (auto* ui = GetOwnerManager(); ui && !m_TeethTextureName.empty())
        ui->RemoveExternalTexture(m_TeethTextureName);
    if (auto* ui = GetOwnerManager(); ui && !m_ToeOutlineTextureName.empty())
        ui->RemoveExternalTexture(m_ToeOutlineTextureName);
    if (auto* ui = GetOwnerManager())
    {
        for (const auto& name : m_ShippedFaceThumbNames)
            if (!name.empty())
                ui->RemoveExternalTexture(name);
        for (const auto& name : m_ShippedFootThumbNames)
            if (!name.empty())
                ui->RemoveExternalTexture(name);
        for (const auto& name : m_GarmentCatalogThumbNames)
            if (!name.empty())
                ui->RemoveExternalTexture(name);
    }
    if (auto* services = EngineCore::GetInstance().GetRenderServices())
    {
        if (m_Texture.IsValid())
            services->Textures().DiscardTextureDeferred(m_Texture);
        if (m_TeethTexture.IsValid())
            services->Textures().DiscardTextureDeferred(m_TeethTexture);
        if (m_ToeOutlineTexture.IsValid())
            services->Textures().DiscardTextureDeferred(m_ToeOutlineTexture);
        for (auto& tex : m_ShippedFaceThumbs)
            if (tex.IsValid())
                services->Textures().DiscardTextureDeferred(tex);
        for (auto& tex : m_ShippedFootThumbs)
            if (tex.IsValid())
                services->Textures().DiscardTextureDeferred(tex);
        for (auto& tex : m_GarmentCatalogThumbs)
            if (tex.IsValid())
                services->Textures().DiscardTextureDeferred(tex);
    }
}

void HumanoidPanel::ResetPreview(bool keepFace)
{
    m_History.Attach(m_Document, m_Settings, [this] {
        m_Play = m_Dragging = m_Painting = false;
        if (m_Starter)
            m_View.Load(m_Document);
        if (m_View.Face)
            m_View.Scalp.SetEdits(m_Document.Model.value("groom", Json::array()));
        m_Hit.reset();
        Refresh();
    });
    m_JointDrag.reset();
    m_Flow = false;
    m_DraftRow = -1;
    m_CutLayer = -1;
    m_OutfitTab = 0;
    m_Painting = false;
    m_BrushMode = StrandGroom::Brush::Orbit;
    m_Output = false;
    m_Clips = {true,false,false,false};
    m_EyeMode = 0;
    m_RestRotations = Json::object();
    m_Skin = m_JointPage = 0;
    m_JointFilter.clear();
    if (!keepFace)
    {
        m_Player.reset();
        m_FaceModule.Reset();
        m_Sample = nullptr;
        m_View = {};
    }
    m_View.Starter = m_Starter;
    m_Dirty = m_Show = true;
    m_Play = m_Turn = m_ViewSettings = m_Find = false;
    if (!keepFace && !m_View.Load(m_Document))
        Status("Could not load preview geometry.");
}

void HumanoidPanel::ApplyNavOverlayMode(bool floating, bool save)
{
    m_FloatingNav = floating;
    m_NavOverlayDrag = {};
    if (m_Stage)
    {
        auto* sidebar = m_Stage->FindById("HumanoidSidebar"_sid);
        auto* scroll = m_Stage->FindById<ScrollView>("HumanoidSidebarScroll"_sid).Get();
        auto* overlay = m_Stage->FindById("HumanoidNavOverlay"_sid);
        auto* nav = m_Stage->FindById("HumanoidNavigation"_sid);
        if (floating)
        {
            if (sidebar && !sidebar->HasClass("hidden"))
                sidebar->AddClass("hidden");
            if (overlay && overlay->HasClass("hidden"))
                overlay->RemoveClass("hidden");
            if (overlay)
            {
                const bool borderless = Editor::SceneViewSettings::Get().GetToolOverlayBorderless();
                if (borderless && !overlay->HasClass("borderless"))
                    overlay->AddClass("borderless");
                else if (!borderless && overlay->HasClass("borderless"))
                    overlay->RemoveClass("borderless");
            }
            if (nav && overlay && nav->GetParent() && nav->GetParent() != overlay)
            {
                if (auto owned = nav->GetParent()->TakeChild(nav))
                    overlay->AddChild(std::move(owned));
            }
        }
        else
        {
            if (sidebar && sidebar->HasClass("hidden"))
                sidebar->RemoveClass("hidden");
            if (overlay && !overlay->HasClass("hidden"))
                overlay->AddClass("hidden");
            if (nav && scroll && overlay && nav->GetParent() == overlay)
            {
                if (auto owned = overlay->TakeChild(nav))
                    scroll->AddContent(std::move(owned));
            }
        }
    }
    if (save)
    {
        auto prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);
        prefs.SetBool("humanoid.navOverlay.visible", floating);
        (void)prefs.Save(&err);
    }
    m_Dirty = true;
}

void HumanoidPanel::BindNavOverlayDrag()
{
    if (!m_Stage)
        return;
    auto* overlay = m_Stage->FindById("HumanoidNavOverlay"_sid);
    if (!overlay || overlay->HasClass("humanoid-drag-bound"))
        return;
    overlay->AddClass("humanoid-drag-bound");
    overlay->RegisterEventHandler(kEventMouseDown, [](UIEvent& e) { e.Stop(); });
    overlay->RegisterEventHandler(kEventScroll, [](UIEvent& e) { e.Stop(); });

    auto* presetsBtn = m_Stage->FindById("HumanoidPresets"_sid);
    if (!presetsBtn)
        return;
    presetsBtn->RegisterEventHandler(kEventMouseDown, [this, overlay](UIEvent& e) {
        if (!m_FloatingNav || e.Button != 0)
            return;
        m_NavOverlayDrag.Pressed = true;
        m_NavOverlayDrag.Active = false;
        m_NavOverlayDrag.SuppressClick = false;
        m_NavOverlayDrag.StartMouseX = e.X;
        m_NavOverlayDrag.StartMouseY = e.Y;
        m_NavOverlayDrag.StartOverlayX = overlay->GetLayoutX();
        m_NavOverlayDrag.StartOverlayY = overlay->GetLayoutY();
    });
    presetsBtn->RegisterEventHandler(kEventMouseMove, [this, overlay](UIEvent& e) {
        if (!m_FloatingNav || !m_NavOverlayDrag.Pressed)
            return;
        const float dx = e.X - m_NavOverlayDrag.StartMouseX;
        const float dy = e.Y - m_NavOverlayDrag.StartMouseY;
        if (!m_NavOverlayDrag.Active)
        {
            constexpr float kDragThresholdPx = 5.0f;
            if ((dx * dx + dy * dy) < (kDragThresholdPx * kDragThresholdPx))
                return;
            m_NavOverlayDrag.Active = true;
            m_NavOverlayDrag.SuppressClick = true;
        }
        float newX = m_NavOverlayDrag.StartOverlayX + dx;
        float newY = m_NavOverlayDrag.StartOverlayY + dy;
        if (UIElement* host = overlay->GetParent())
        {
            newX -= host->GetLayoutX();
            newY -= host->GetLayoutY();
            const float vh = host->GetLayoutHeight();
            if (vh > 0.0f)
            {
                const float cursorYLocal = e.Y - host->GetLayoutY();
                const bool isHorizontal = overlay->HasClass("horizontal");
                bool wantHorizontal = isHorizontal;
                if (!isHorizontal && cursorYLocal > vh * 0.80f)
                    wantHorizontal = true;
                else if (isHorizontal && cursorYLocal < vh * 0.75f)
                    wantHorizontal = false;
                if (wantHorizontal != isHorizontal)
                {
                    if (wantHorizontal)
                        overlay->AddClass("horizontal");
                    else
                        overlay->RemoveClass("horizontal");
                }
            }
            const float vw = host->GetLayoutWidth();
            const float ovw = overlay->GetLayoutWidth();
            const float ovh = overlay->GetLayoutHeight();
            newX = std::clamp(newX, 0.0f, std::max(0.0f, vw - ovw));
            newY = std::clamp(newY, 0.0f, std::max(0.0f, vh - ovh));
        }
        overlay->Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionLeft, StyleLength::Px(newX))
            .Set(Style::PositionTop, StyleLength::Px(newY));
        overlay->RequestRelayout();
        e.Stop();
    });
    presetsBtn->RegisterEventHandler(kEventMouseUp, [this, overlay](UIEvent& e) {
        if (!m_FloatingNav || e.Button != 0)
            return;
        const bool wasDragActive = m_NavOverlayDrag.Active;
        m_NavOverlayDrag.Pressed = false;
        m_NavOverlayDrag.Active = false;
        if (!wasDragActive)
            return;
        UIElement* host = overlay->GetParent();
        if (!host)
            return;
        const float localX = overlay->GetLayoutX() - host->GetLayoutX();
        const float localY = overlay->GetLayoutY() - host->GetLayoutY();
        auto prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);
        prefs.SetDouble("humanoid.navOverlay.x", static_cast<double>(localX));
        prefs.SetDouble("humanoid.navOverlay.y", static_cast<double>(localY));
        prefs.SetBool("humanoid.navOverlay.horizontal", overlay->HasClass("horizontal"));
        (void)prefs.Save(&err);
    });
}

void HumanoidPanel::UpdateButtons()
{
    if (!m_Bottom || !m_Stage)
        return;
    auto toggle = [](UIElement& root, StringId id, bool active) {
        if (auto* button = root.FindById(id))
        {
            if (active)
                button->AddClass("humanoid-on");
            else
                button->RemoveClass("humanoid-on");
        }
    };
    toggle(*m_Stage, "HHair"_sid, m_View.Hair);
    toggle(*m_Stage, "HClothes"_sid, m_View.Clothing);
    toggle(*m_Stage, "HMarkers"_sid, m_View.Markers);
    toggle(*m_Stage, "HMirror"_sid, m_Mirror);
    toggle(*m_Bottom, "HFind"_sid, m_Find);
    toggle(*m_Stage, "HExpand"_sid, m_Expanded);
    toggle(*m_Stage, "HRuler"_sid, m_View.ShowHeightRuler);
    toggle(*m_Stage, "HOverlay"_sid, m_FloatingNav);
    if (auto* garmentBar = m_Stage->FindById("HumanoidGarmentBar"_sid))
    {
        if (m_Page == "Clothing")
            garmentBar->RemoveClass("hidden");
        else
            garmentBar->AddClass("hidden");
    }
    toggle(*m_Stage, "HGarmentSelect"_sid, m_GarmentTool == GarmentToolMode::Select);
    toggle(*m_Stage, "HGarmentPull"_sid, m_GarmentTool == GarmentToolMode::Pull);
    toggle(*m_Stage, "HGarmentPin"_sid, m_GarmentTool == GarmentToolMode::Pin);
    toggle(*m_Stage, "HGarmentSimulate"_sid, m_View.SimulateCloth);
    toggle(*m_Bottom, "HClay"_sid, m_View.Clay);
    toggle(*m_Bottom, "HWire"_sid, m_View.Wire);
    toggle(*m_Bottom, "HRig"_sid, m_View.Rig);
    toggle(*m_Bottom, "HStudio"_sid, !m_View.Rig && !m_View.Wire && !m_View.Clay);
    toggle(*m_Bottom, "HRefs"_sid, m_View.Reference);
    auto show = [this](StringId id, bool visible) {
        if (auto* button = m_Bottom->FindById(id))
        {
            if (visible)
                button->RemoveClass("humanoid-quiet");
            else
                button->AddClass("humanoid-quiet");
        }
    };
    if (auto* pill = m_Stage->FindById<Label>("SceneExtensionPill"_sid).Get())
        pill->SetText(m_View.Face ? "Right-drag + WASD to move · Alt+drag to orbit · Space+drag to pan · F to frame"
                                  : "Right-drag + WASD to move · Alt+drag to orbit · Space+drag to pan · Markers sculpt");
    show("HPlay"_sid, m_Starter || m_Player);
    show("HRig"_sid, !m_View.Face);
    show("HFind"_sid, !m_View.Face);
    for (auto id : {"HFrame"_sid, "HHair"_sid, "HClothes"_sid, "HMarkers"_sid, "HMirror"_sid, "CreateCharacter"_sid})
    {
        auto* button = id == "CreateCharacter"_sid ? FindById(id) : m_Stage->FindById(id);
        if (!button)
            continue;
        if (m_View.Face && !(id == "HHair"_sid && m_View.HasHair()) &&
            id != "CreateCharacter"_sid)
            button->AddClass("humanoid-quiet");
        else
            button->RemoveClass("humanoid-quiet");
    }
    show("HSplit"_sid, m_View.Drawing().Photo.Valid);
    toggle(*m_Bottom, "HSplit"_sid, m_View.Reference && m_View.Split);
    toggle(*this, "HPreview"_sid, m_Show);
    toggle(*this, "HTurn"_sid, m_Turn);
    toggle(*this, "HSettings"_sid, m_ViewSettings);
    auto text = [](UIElement& root, StringId id, const std::string& value) {
        if (auto* button = root.FindById<Button>(id).Get())
            button->SetText(value);
    };
    text(*this, "SaveCharacter"_sid, m_View.Face ? "Save DNA as…" : "Save as…");
    text(*m_Stage, "HProjection"_sid, m_View.Perspective ? "Persp" : "Ortho");
    text(*m_Stage, "HFrame"_sid, m_View.Frame.empty() ? "Auto" : m_View.Frame == "Face" ? "Head" : m_View.Frame);
    text(*m_Bottom, "HZoom"_sid, std::to_string(int(m_View.Zoom * 100)) + "%");
    text(*m_Bottom, "HPlay"_sid, m_Play ? "Pause" : "Play");
}

void HumanoidPanel::BindTools()
{
    if (m_TextureName.empty())
    {
        m_TextureName = "humanoid-" + GUID::Generate().ToString();
        ResetPreview();
    }
    auto take = [this](StringId id, std::unique_ptr<UIElement>& target) {
        if (auto* source = FindById(id))
        {
            if (target)
                UI::DispatchDestructionDetach(target.get());
            target = source->GetParent()->TakeChild(source);
        }
    };
    take("HumanoidBottom"_sid, m_Bottom);
    take("HumanoidStage"_sid, m_Stage);
    if (!m_Bottom || !m_Stage)
        return;
    auto bind = [this](StringId id, std::function<void()> action) {
        for (UIElement* root : std::array<UIElement*, 3>{this, m_Stage.get(), m_Bottom.get()})
            if (auto* button = root->FindById<Button>(id).Get())
            {
                button->SetOnClick([this, action](UIEvent&) {
                    action();
                    m_Dirty = true;
                    UpdateButtons();
                });
                break;
            }
    };
    bind("HOutput"_sid, [this] { m_ViewSettings = false; m_Output = !m_Output; Refresh(); });
    bind("HSettings"_sid, [this] { m_Output = false; m_ViewSettings = !m_ViewSettings; Refresh(); });
    bind("HPreview"_sid, [this] { m_Show = !m_Show; });
    bind("HFrame"_sid, [this] {
        auto& frame = m_View.Frame;
        frame = frame.empty() ? "Face" : frame == "Face" ? "Hands" : frame == "Hands" ? "Feet" :
            frame == "Feet" ? "Body" : "";
        m_View.Pan = {};
        m_View.Zoom = 1;
    });
    bind("HFront"_sid, [this] { m_View.Yaw = m_View.Pitch = 0; });
    bind("HSide"_sid, [this] { m_View.Yaw = 90; m_View.Pitch = 0; });
    bind("HBack"_sid, [this] { m_View.Yaw = 180; m_View.Pitch = 0; });
    bind("HTop"_sid, [this] { m_View.Yaw = 0; m_View.Pitch = 90; });
    bind("HProjection"_sid, [this] { m_View.Perspective = !m_View.Perspective; });
    bind("HHair"_sid, [this] { m_View.Hair = !m_View.Hair; });
    bind("HClothes"_sid, [this] { m_View.Clothing = !m_View.Clothing; });
    bind("HMarkers"_sid, [this] { m_View.Markers = !m_View.Markers; });
    bind("HMirror"_sid, [this] { m_Mirror = !m_Mirror; });
    bind("HZoom"_sid, [this] { m_View.Zoom = 1; m_View.Pan = {}; });
    bind("HTurn"_sid, [this] { m_Turn = !m_Turn; });
    bind("HPlay"_sid, [this] {
        if (m_Starter || m_Player)
        {
            m_Play = !m_Play;
            if (m_Player)
                m_View.Playback.Active = true;
        }
        else
            Status("Use Animator Preview on a placed GLB for imported clips.");
    });
    bind("HFind"_sid, [this] {
        m_Show = true;
        m_Find = !m_Find;
        if (m_Find)
            Status("Click a part of the preview to open its controls.");
        else
            Refresh();
    });
    bind("HStudio"_sid, [this] { m_View.Clay = m_View.Wire = m_View.Rig = false; });
    bind("HClay"_sid, [this] { m_View.Clay = true; m_View.Wire = m_View.Rig = false; });
    bind("HWire"_sid, [this] { m_View.Wire = true; m_View.Clay = m_View.Rig = false; });
    bind("HRig"_sid, [this] { m_View.Rig = true; m_View.Clay = m_View.Wire = false; });
    bind("HExpand"_sid, [this] {
        m_Expanded = !m_Expanded;
        if (auto* tip = m_Stage->FindById("SceneExtensionPill"_sid))
        {
            if (m_Expanded)
                tip->AddClass("humanoid-quiet");
            else
                tip->RemoveClass("humanoid-quiet");
        }
        m_View.Zoom = m_Expanded ? m_View.Zoom * 1.25f : m_View.Zoom / 1.25f;
    });
    bind("HRuler"_sid, [this] {
        m_View.ShowHeightRuler = !m_View.ShowHeightRuler;
        auto prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);
        prefs.SetBool("humanoid.showHeightRuler", m_View.ShowHeightRuler);
        (void)prefs.Save(&err);
        Status(m_View.ShowHeightRuler ? "Height ruler shown." : "Height ruler hidden.");
    });
    bind("HOverlay"_sid, [this] {
        const bool next = !m_FloatingNav;
        PostAction([this, next] {
            ApplyNavOverlayMode(next, true);
            UpdateButtons();
        });
    });
    bind("HGarmentSelect"_sid, [this] {
        m_GarmentTool = GarmentToolMode::Select;
        Status("Select mode: drag to orbit or inspect garments.");
    });
    bind("HGarmentPull"_sid, [this] {
        m_GarmentTool = GarmentToolMode::Pull;
        Status("Pull mode: drag garment surface to test fabric stretch.");
    });
    bind("HGarmentPin"_sid, [this] {
        m_GarmentTool = GarmentToolMode::Pin;
        Status("Pin mode: click garment surface to place an anchor pin.");
    });
    bind("HGarmentSimulate"_sid, [this] {
        m_View.SimulateCloth = !m_View.SimulateCloth;
        m_Flow = m_View.SimulateCloth;
        Status(m_View.SimulateCloth ? "Cloth simulation enabled." : "Cloth simulation paused.");
        if (m_Page == "Clothing")
            Refresh();
    });
    bind("HGarmentResetTests"_sid, [this] {
        m_History.Begin(m_Undo, "Reset all garment tests");
        GarmentTestState::Clear(m_Document.Model);
        m_History.Commit();
        m_ActivePullPin = -1;
        m_GarmentPulling = false;
        Status("Cleared all garment pull and pin tests.");
        Refresh();
    });
    {
        auto prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);
        bool savedFloating = false;
        (void)prefs.TryGetBool("humanoid.navOverlay.visible", savedFloating);
        bool savedRuler = true;
        if (prefs.TryGetBool("humanoid.showHeightRuler", savedRuler))
            m_View.ShowHeightRuler = savedRuler;
        bool savedHorizontal = false;
        (void)prefs.TryGetBool("humanoid.navOverlay.horizontal", savedHorizontal);
        double savedX = 0.0;
        double savedY = 0.0;
        const bool hasX = prefs.TryGetDouble("humanoid.navOverlay.x", savedX);
        const bool hasY = prefs.TryGetDouble("humanoid.navOverlay.y", savedY);
        if (auto* overlay = m_Stage->FindById("HumanoidNavOverlay"_sid))
        {
            if (savedHorizontal && !overlay->HasClass("horizontal"))
                overlay->AddClass("horizontal");
            else if (!savedHorizontal && overlay->HasClass("horizontal"))
                overlay->RemoveClass("horizontal");
            if (hasX && hasY)
            {
                overlay->Style()
                    .Set(Style::Position, PositionType::Absolute)
                    .Set(Style::PositionLeft, StyleLength::Px(static_cast<float>(savedX)))
                    .Set(Style::PositionTop, StyleLength::Px(static_cast<float>(savedY)));
            }
        }
        ApplyNavOverlayMode(savedFloating, false);
        BindNavOverlayDrag();
    }
    bind("HRefs"_sid, [this] {
        if (m_View.Reference)
        {
            m_View.Reference = m_View.Split = false;
            return;
        }
        if (m_View.Drawing().Photo.Valid)
            m_View.Reference = true;
        else
            LoadDrawing();
    });
    bind("HSplit"_sid, [this] {
        if (m_View.Drawing().Photo.Valid)
        {
            m_View.Reference = true;
            m_View.Split = !m_View.Split;
        }
        else
            Status("Load a reference image first.");
    });
    bind("HCapture"_sid, [this] {
        const auto name = "Portrait-" + GUID::Generate().ToString().substr(0, 8) + ".png";
        const auto file = EngineCore::GetInstance().GetResolvedAssetRoot() / name;
        if (Image::WritePngFile(file, m_View.Pixels(), m_View.Width, m_View.Height))
            Status("Saved " + name + " in Assets.");
        else
            Status("Could not save preview.");
    });

    auto* image = m_Stage->FindById("HImage"_sid);
    if (!image || image->HasClass("humanoid-bound"))
        return;
    image->AddClass("humanoid-bound");
    image->SetFocusable(true);
    {
        auto& settings = Editor::SceneViewSettings::Get();
        settings.Load();
        m_NavSettings.LookSensitivity = settings.GetLookSensitivity();
        m_NavSettings.InvertY = settings.GetInvertY();
        m_NavSettings.FastMoveMultiplier = settings.GetFastMoveMultiplier();
        m_NavSettings.ScrollWheelDollyEnabled = settings.GetScrollWheelDollyEnabled();
        m_NavSettings.ScrollWheelDollyReversed = settings.GetScrollWheelDollyReversed();
    }
    auto syncNavToView = [this](const Navigation::CameraState& s) {
        m_View.Yaw = s.Yaw;
        m_View.Pitch = s.Pitch;
        m_View.Pan = s.Pan;
        m_View.Zoom = s.Zoom;
        m_View.Frame = s.Frame;
    };
    auto viewToNav = [this]() -> Navigation::CameraState {
        return {m_View.Yaw, m_View.Pitch, m_View.Pan, m_View.Zoom, m_View.Frame};
    };
    image->RegisterEventHandler(kEventKeyDown,[this, syncNavToView, viewToNav](UIEvent& e) {
        if (e.Key == Input::kKeyCode_Escape && m_Hit)
        {
            auto& extras = m_Document.Model["asset"]["extras"];
            auto& strokes = extras["luciaSculpt"];
            if (strokes.size() > m_StrokeStart)
                strokes.erase(strokes.begin()+m_StrokeStart,strokes.end());
            if (strokes.empty())
                extras.erase("luciaSculpt");
            m_History.Commit();
            m_Hit.reset();
            m_Dragging = false;
        }
        else if (e.Key == Input::kKeyCode_Escape && (m_Play || m_View.Playback.Active))
        {
            m_Play = m_View.Playback.Active = false;
            m_View.Phase = 0;
        }
        else if (e.Key == Input::kKeyCode_Space && !m_CameraGesture.IsLooking())
        {
            if (!m_SpacePanHold)
            {
                m_SpacePanHold = true;
                m_SpacePanDragged = false;
            }
        }
        else if (e.Key == Input::kKeyCode_F && !m_CameraGesture.IsInteracting())
        {
            const bool onlyShift = (e.Mods & Input::kModShift) != 0 &&
                                   (e.Mods & (Input::kModControl | Input::kModAlt | Input::kModSuper)) == 0;
            if (onlyShift || e.Mods == 0)
            {
                auto nav = viewToNav();
                Navigation::ApplyFrame(nav, onlyShift);
                syncNavToView(nav);
            }
            else
                return;
        }
        else
            return;
        e.Stop();
        UpdateButtons();
        m_Dirty = true;
    });
    image->RegisterEventHandler(kEventKeyUp, [this](UIEvent& e) {
        if (e.Key != Input::kKeyCode_Space)
            return;
        const bool wasHolding = m_SpacePanHold;
        const bool dragged = m_SpacePanDragged;
        m_SpacePanHold = false;
        m_SpacePanDragged = false;
        if (wasHolding && !dragged && (m_Starter || m_Player) && !m_Dragging)
        {
            m_Play = !m_Play;
            if (m_Player)
                m_View.Playback.Active = true;
            UpdateButtons();
            m_Dirty = true;
        }
        e.Stop();
    });
    auto point = [this, image](UIEvent& e) {
        const auto bounds = image->GetWindowRect();
        const float scale = std::max(.001f, std::min(bounds.Width / m_View.Width,
                                                      bounds.Height / m_View.Height));
        return glm::vec2((e.WindowX - bounds.X - bounds.Width / 2) / scale + m_View.Width / 2,
                         (e.WindowY - bounds.Y - bounds.Height / 2) / scale + m_View.Height / 2);
    };
    image->RegisterEventHandler(kEventScroll, [this, syncNavToView, viewToNav](UIEvent& e) {
        auto nav = viewToNav();
        if (!Navigation::ApplyScrollZoom(nav, e.ScrollY, m_NavSettings))
            return;
        syncNavToView(nav);
        m_Dirty = true;
        m_InteractiveGrace = 0.16f;
        UpdateButtons();
        e.Stop();
    });
    image->RegisterEventHandler(kEventMouseDown, [this, image, point](UIEvent& e) {
        if (e.Target != image)
            return;
        if (auto* ui = image->GetOwnerManager())
            ui->FocusElement(image);
        m_Start = m_Last = point(e);
        m_LastWindow = {e.WindowX, e.WindowY};
        const bool alt = (e.Mods & Input::kModAlt) != 0;
        const bool primary = Input::IsPrimaryShortcutModifier(e.Mods);
        m_CameraGesture.BeginPress(e.Button, Mathematics::Vector2(e.WindowX, e.WindowY), alt, primary, false,
                                   m_SpacePanHold);
        if (m_SpacePanHold && e.Button == Input::kMouseButton_Left)
            m_SpacePanDragged = true;
        if (m_ViewSettings && m_Starter && m_View.PinIndex >= 0 && m_CameraGesture.ToolDrag)
        {
            if (m_View.PinDrawing(m_Start))
                Refresh();
            else
                Status("Click inside the visible drawing.");
            e.Stop();
            return;
        }
        if (m_Find && m_CameraGesture.ToolDrag)
        {
            if (auto part = m_View.Part(int(m_Start.x), int(m_Start.y)))
            {
                const auto name = Name(m_Document.Model["meshes"][*part], "Mesh");
                m_Page = PageFor(name);
                m_View.Frame.clear();
                m_ViewSettings = m_Find = false;
                Refresh();
                Status("Selected " + name);
            }
            e.Stop();
            return;
        }
        m_Dragging = true;
        m_Panning = m_CameraGesture.Panning;
        m_Hit.reset();
        if (m_CameraGesture.ToolDrag && m_View.Face && m_Page == "Hair" && m_View.Hair && !m_Output && !m_ViewSettings &&
            m_BrushMode != StrandGroom::Brush::Orbit)
        {
            m_Painting = true;
            m_History.Begin(m_Undo, "Brush groom");
            m_View.Scalp.Paint(m_Start, m_GroomRadius, m_BrushMode, {}, m_Accent);
            m_Dirty = true;
        }
        if (m_CameraGesture.ToolDrag && m_Starter && m_Page == "Pose" && m_View.Skeleton)
        {
            for (const auto& joint : m_View.Joints)
            {
                const float distance = glm::distance(m_Start, joint.Center);
                const bool ring = m_View.SelectedJoint == joint.Node && std::abs(distance - 17.f) <= 5.f;
                if (distance > 8.f && !ring)
                    continue;
                m_View.SelectedJoint = joint.Node;
                m_JointDrag = joint;
                m_Twist = ring;
                m_Play = false;
                m_History.Begin(m_Undo, "Pose joint");
                m_Dirty = true;
                break;
            }
        }
        if (m_CameraGesture.ToolDrag && m_Page == "Clothing" && m_GarmentTool != GarmentToolMode::Select)
        {
            if (auto hit = m_View.Pick(int(m_Start.x), int(m_Start.y)))
            {
                m_History.Begin(m_Undo, m_GarmentTool == GarmentToolMode::Pin ? "Pin garment" : "Pull garment");
                auto tests = GarmentTestState::Read(m_Document.Model);
                if (tests.Pins.size() < 32)
                {
                    GarmentPin pin;
                    pin.Garment = m_Starter ? m_View.Fabric.Selected : -1;
                    pin.RestPos = *hit;
                    pin.TargetPos = *hit;
                    pin.Radius = m_Starter ? 0.16f : 0.18f;
                    pin.Pinned = (m_GarmentTool == GarmentToolMode::Pin);
                    tests.Pins.push_back(pin);
                    tests.Write(m_Document.Model);
                    if (m_GarmentTool == GarmentToolMode::Pull)
                    {
                        m_GarmentPulling = true;
                        m_ActivePullPin = int(tests.Pins.size()) - 1;
                    }
                    else
                    {
                        m_History.Commit();
                        Refresh();
                    }
                    m_Dirty = true;
                    e.Capture(image);
                    e.Stop();
                    return;
                }
                else
                {
                    Status("Pin limit reached. Click Reset all tests.");
                }
            }
        }
        if (m_CameraGesture.ToolDrag && !m_JointDrag && !m_Painting && !m_View.Face && m_View.Markers)
        {
            m_Hit = m_View.Pick(int(m_Start.x), int(m_Start.y));
            if (m_Hit && Strokes(m_Document).size() >= 128)
            {
                Status("Stroke limit reached. Undo a stroke or start a new character.");
                m_Hit.reset();
            }
            if (m_Hit)
            {
                m_History.Begin(m_Undo, "Sculpt Humanoid");
                auto& strokes = m_Document.Model["asset"]["extras"]["luciaSculpt"];
                m_StrokeStart = strokes.size();
                const float strength = m_SmoothBrush == 1 ? m_SmoothStrength : m_SmoothBrush == 2 ? -m_SmoothStrength : 0.f;
                strokes.push_back({m_Hit->x,m_Hit->y,m_Hit->z,0,0,0,m_Brush,m_Mirror ? 1 : 0,strength});
                m_Dirty = true;
            }
            else
                m_Hit.reset();
        }
        e.Capture(image);
        e.Stop();
    });
    image->RegisterEventHandler(kEventMouseMove, [this, point, syncNavToView, viewToNav](UIEvent& e) {
        const glm::vec2 p = point(e);
        const glm::vec2 winPos(e.WindowX, e.WindowY);
        const glm::vec2 winDelta = winPos - m_LastWindow;
        m_LastWindow = winPos;
        if (!m_Dragging && m_EyeMode == 2)
        {
            m_View.Gaze = glm::clamp(2.f * p / glm::vec2(m_View.Width, m_View.Height) - 1.f, -1.f, 1.f);
            m_Dirty = true;
        }
        if (!m_Dragging)
        {
            if (m_View.Markers)
            {
                std::string hint = "Drag to sculpt. Hold Shift to change depth.";
                for (const auto& [pos, name] : m_View.Landmarks)
                    if (glm::distance(pos, p) < 9)
                        hint = name;
                if (auto* tip = m_Stage->FindById<Label>("SceneExtensionPill"_sid).Get())
                    tip->SetText(hint);
            }
            return;
        }
        const bool alt = (e.Mods & Input::kModAlt) != 0;
        const bool primary = Input::IsPrimaryShortcutModifier(e.Mods);
        const bool shift = (e.Mods & Input::kModShift) != 0;
        m_CameraGesture.UpdateModifiers(alt, primary, false, m_SpacePanHold);
        m_Panning = m_CameraGesture.Panning;
        if (m_GarmentPulling && m_ActivePullPin >= 0)
        {
            auto tests = GarmentTestState::Read(m_Document.Model);
            if (m_ActivePullPin < int(tests.Pins.size()))
            {
                const auto disp = (p - m_Start) / std::max(1.f, m_View.Scale);
                glm::vec3 delta(disp.x, -disp.y, shift ? -disp.y : 0.f);
                delta = glm::inverse(m_View.Rotation()) * delta;
                tests.Pins[m_ActivePullPin].TargetPos = tests.Pins[m_ActivePullPin].RestPos + delta;
                tests.Write(m_Document.Model);
            }
        }
        else if (m_Painting)
        {
            const auto v = 100.f * (p - m_Last) / m_View.Scale;
            m_View.Scalp.Paint(p, m_GroomRadius, m_BrushMode,
                glm::inverse(m_View.Rotation()) * glm::vec3(v.x, -v.y, 0), m_Accent);
        }
        else if (m_JointDrag)
        {
            auto& nodes = m_Document.Model["nodes"];
            auto& node = nodes.at(m_JointDrag->Node);
            const auto name = Name(node, "");
            const auto a = m_Last - m_JointDrag->Center;
            const auto b = p - m_JointDrag->Center;
            const float twist = std::atan2(a.y * b.x - a.x * b.y, glm::dot(a, b));
            const glm::vec3 axis = name.ends_with("Arm") || name.ends_with("Hand") ?
                glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
            const auto change = m_Twist ? glm::angleAxis(axis.x == 0 ? -twist : twist, axis) :
                glm::quat(glm::vec3(p.y - m_Last.y, 0, p.x - m_Last.x) * .012f);
            const auto r = node.value("rotation", Json::array({0, 0, 0, 1}));
            const auto q = glm::normalize(glm::quat(r[3].get<float>(), r[0].get<float>(),
                                                    r[1].get<float>(), r[2].get<float>()) * change);
            ApplyJoint(m_JointDrag->Node, q, (e.Mods & Input::kModShift) == 0);
        }
        else if (m_Hit)
        {
            const auto displacement = (p - m_Start) / m_View.Scale;
            glm::vec3 delta(displacement.x, -displacement.y, 0);
            if (shift)
                delta = {0, 0, -displacement.y};
            else if (m_Page == "Hands" || m_Page == "Feet")
                delta = {delta.x, 0, delta.y};
            delta = glm::inverse(m_View.Rotation()) * delta;
            auto& stroke = m_Document.Model["asset"]["extras"]["luciaSculpt"].back();
            if (m_SmoothBrush)
            {
                auto& strokes = m_Document.Model["asset"]["extras"]["luciaSculpt"];
                if (auto hit = m_View.Pick(int(p.x), int(p.y)); hit && strokes.size() < 128 &&
                    glm::distance(*m_Hit,*hit) >= m_Brush * .35f)
                {
                    auto dab = stroke;
                    for (int i = 0; i < 3; ++i)
                        dab[i] = (*hit)[i];
                    strokes.push_back(std::move(dab));
                    m_Hit = hit;
                }
            }
            else
            {
                stroke[3] = delta.x;
                stroke[4] = delta.y;
                stroke[5] = delta.z;
            }
        }
        else if (m_CameraGesture.Panning)
        {
            auto nav = viewToNav();
            Navigation::ApplyPanDelta(nav, p - m_Last, shift, m_View.Perspective);
            syncNavToView(nav);
        }
        else if (m_CameraGesture.Dollying)
        {
            auto nav = viewToNav();
            Navigation::ApplyDollyDelta(nav, winDelta.x);
            syncNavToView(nav);
            UpdateButtons();
        }
        else
        {
            auto nav = viewToNav();
            Navigation::ApplyOrbitDelta(nav, winDelta, m_NavSettings);
            syncNavToView(nav);
        }
        m_Last = p;
        m_Dirty = true;
        e.Stop();
    });
    auto finish = [this](UIEvent& e) {
        m_CameraGesture.EndPress(e.Button);
        m_Panning = m_CameraGesture.Panning;
        if (m_GarmentPulling)
        {
            m_GarmentPulling = false;
            m_ActivePullPin = -1;
            m_History.Commit();
            Refresh();
        }
        if (m_Painting)
        {
            m_Painting = false;
            m_Document.Model["groom"] = m_View.Scalp.Edits();
            m_History.Commit();
        }
        if (m_JointDrag)
        {
            m_JointDrag.reset();
            m_History.Commit();
            Refresh();
        }
        if (m_Hit)
        {
            if (m_Start == m_Last && !m_SmoothBrush)
            {
                auto& extras = m_Document.Model["asset"]["extras"];
                auto& strokes = extras["luciaSculpt"];
                strokes.erase(strokes.end() - 1);
                if (strokes.empty())
                    extras.erase("luciaSculpt");
            }
            m_History.Commit();
        }
        if (m_Dragging)
        {
            m_InteractiveGrace = 0.12f;
            m_Dirty = true;
        }
        m_Hit.reset();
        m_Dragging = false;
    };
    image->RegisterEventHandler(kEventMouseUp, finish);
    image->RegisterEventHandler(kEventMouseCancel, finish);
}

void HumanoidPanel::UpdateSceneTools(float delta)
{
#ifdef __APPLE__
    const auto child = m_DnaSetup ? waitpid(m_DnaSetup, nullptr, WNOHANG) : 0;
    if (child > 0 || (child < 0 && errno == ECHILD))
    {
        m_DnaSetup = 0;
        const bool ready = !ProviderPath().empty();
        if (auto* button = FindById<Button>("OpenDNA"_sid).Get())
        {
            button->SetText(ready ? "Open DNA…" : "Set up DNA");
            if (ready)
                button->SetTooltip("Open a local MetaHuman face DNA file");
            if (ready)
                button->SetOnClick([this](UIEvent&) { OpenDna(); });
        }
        Status(ready ? "DNA editing is ready." : "Setup failed. See ~/Library/Application Support/Lucia/Humanoid/setup.log.");
    }
#endif
    if (m_Page == "Clothing" && m_OutfitTab == 1)
        UpdatePattern();
    if (m_Page == "Eyes" && !m_ViewSettings)
        UpdateGaze();
    if (!m_Show || !m_Stage || !GetOwnerManager())
        return;
    auto* image = m_Stage->FindById("HImage"_sid);
    auto* services = EngineCore::GetInstance().GetRenderServices();
    if (!image || !services)
        return;
    const bool simulate = m_View.Face && m_View.Hair && m_View.Scalp.Simulate;
    const bool interactive = m_Dragging || m_CameraGesture.IsLooking() || m_Play || m_Turn || simulate ||
                             m_EyeMode == 1 || m_Flow || m_InteractiveGrace > 0.f;
    m_InteractiveGrace = std::max(0.f, m_InteractiveGrace - std::min(delta, 0.1f));
    if (m_WasInteractive && !interactive)
        m_Dirty = true;
    m_WasInteractive = interactive;
    const float prevW = float(m_View.Width);
    const float prevH = float(m_View.Height);
    const float targetMaxEdge = interactive ? 480.f : 1100.f;
    if (m_View.Resize(image->GetLayoutWidth(), image->GetLayoutHeight(), targetMaxEdge))
    {
        if (prevW > 0.f && prevH > 0.f)
        {
            const glm::vec2 scaleRatio(float(m_View.Width) / prevW, float(m_View.Height) / prevH);
            m_Start *= scaleRatio;
            m_Last *= scaleRatio;
            if (m_JointDrag)
                m_JointDrag->Center *= scaleRatio;
        }
        m_Dirty = true;
    }
    if (m_CameraGesture.IsLooking())
    {
        if (auto* input = EngineCore::GetInstance().GetInputSystem())
        {
            Navigation::FlyInput fly;
            fly.Forward = input->IsActionActive(EditorInput::kSceneViewMoveForward) ||
                          input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_W));
            fly.Backward = input->IsActionActive(EditorInput::kSceneViewMoveBackward) ||
                           input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_S));
            fly.Left = input->IsActionActive(EditorInput::kSceneViewMoveLeft) ||
                       input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_A));
            fly.Right = input->IsActionActive(EditorInput::kSceneViewMoveRight) ||
                        input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_D));
            fly.Up = input->IsActionActive(EditorInput::kSceneViewMoveUp) ||
                     input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_E));
            fly.Down = input->IsActionActive(EditorInput::kSceneViewMoveDown) ||
                       input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_Q));
            fly.Faster = input->IsActionActive(EditorInput::kSceneViewMoveFaster) ||
                         input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_LeftShift)) ||
                         input->IsKeyDown(static_cast<Input::KeyCode>(Input::kKeyCode_RightShift));
            Navigation::CameraState nav{m_View.Yaw, m_View.Pitch, m_View.Pan, m_View.Zoom, m_View.Frame};
            if (Navigation::ApplyFlyStep(nav, fly, delta, m_NavSettings))
            {
                const bool zoomChanged = nav.Zoom != m_View.Zoom;
                m_View.Pan = nav.Pan;
                m_View.Zoom = nav.Zoom;
                if (zoomChanged)
                    UpdateButtons();
                m_Dirty = true;
            }
        }
    }
    if (m_Play || m_Turn || simulate || m_EyeMode == 1 || m_Flow)
    {
        m_Elapsed += delta;
        if (m_Elapsed >= 1.f / 60)
        {
            if (m_Play && m_Player)
            {
                auto& playback = m_View.Playback;
                playback.Time = std::fmod(playback.Time + m_Elapsed * playback.Speed, playback.Clips[playback.Selected].Duration());
                if (auto* slider = FindById<Slider>("FaceTime"_sid).Get())
                    slider->SetValueWithoutNotify(playback.Time);
                if (auto* seconds = FindById<FloatField>("FaceSeconds"_sid).Get())
                    seconds->SetValueWithoutNotify(std::round(playback.Time * 100.f) / 100.f);
            }
            else if (m_Play)
                m_View.Phase = std::fmod(m_View.Phase + 6.283185f * m_Elapsed / m_Settings.Duration, 6.283185f);
            if (m_Turn)
                m_View.Yaw = std::remainder(m_View.Yaw + 30.f * m_Elapsed, 360.f);
            if (m_Flow)
                m_View.ClothPhase = std::fmod(m_View.ClothPhase + m_Elapsed * 1.256637f, 6.283185f);
            if (m_EyeMode == 1)
            {
                m_EyeTime = std::fmod(m_EyeTime + m_Elapsed, 62.83185f);
                m_View.Gaze = {.43f * std::sin(m_EyeTime * 1.7f), .19f * std::sin(m_EyeTime * 2.3f)};
            }
            if (simulate)
                m_View.Scalp.Advance(m_Elapsed, m_View.Yaw);
            m_Dirty = true;
            m_Elapsed = 0;
        }
    }
    if (!m_Dirty)
        return;
    if (m_Player && m_View.Playback.Active && !m_View.Playback.Evaluate(m_Player.get(), m_Sample))
    {
        m_Play = false;
        UpdateButtons();
        Status("This clip could not drive the loaded face.");
    }
    const auto& pixels = m_View.Render(m_Document, m_Settings, m_Page, nullptr, EngineCore::GetInstance().FindJobSystem());
    if (auto* nails = FindById<Label>("NailContacts"_sid).Get())
        nails->SetText(std::to_string(m_View.NailContacts));
    if (auto* stats = FindById<Label>("FabricStats"_sid).Get())
    {
        const auto& fit = m_View.Fabric;
        stats->SetText(fit.Faces ? std::format("{:.1f}%", 100.f * fit.Peak) : "—");
        if (auto* contact = FindById<Label>("FabricContact"_sid).Get())
            contact->SetText(fit.Faces ? std::format("{:.1f}%", 100.f * fit.Contacts / fit.Faces) : "—");
    }
    const Rendering::TextureMipUploadEntry mip{pixels.data(), pixels.size(), static_cast<uint32>(m_View.Width),
                                                static_cast<uint32>(m_View.Height)};
    std::string reason;
    auto& textures = services->Textures();
    const auto texture = textures.CreateTextureFromMips(Rendering::TextureFormat::RGBA8_SRGB,
        std::span(&mip, 1), "Humanoid", reason);
    m_Dirty = false;
    if (!texture.IsValid())
        return Status(reason);
    GetOwnerManager()->SetExternalTexture(m_TextureName, texture, m_View.Width, m_View.Height,
                                          UI::UITextureSpace::SrgbAuthored());
    UI::Layout::SetBackgroundResourceName(*image, m_TextureName);
    if (m_Texture.IsValid())
        textures.DiscardTextureDeferred(m_Texture);
    m_Texture = texture;
}
}
