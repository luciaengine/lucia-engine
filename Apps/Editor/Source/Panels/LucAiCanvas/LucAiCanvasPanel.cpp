#include "LucAiCanvasPanel.h"

#include "LucAiGraphNode.h"

#include "Core/Engine.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Graph/GraphCanvas.h"
#include "Graph/GraphNode/GraphNodeRegistry.h"
#include "JobSystem/JobChannel.h"
#include "Platform/HttpClient.h"
#include "Platform/Shell.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/ElementBuilder.h"
#include "UI/InspectorSection.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr auto kTitle = "LucAI Canvas";
constexpr auto kLayoutPath = "UI/panels/LucAiCanvas/LucAiCanvas.uxml";
constexpr auto kStylePath = "UI/panels/LucAiCanvas/LucAiCanvas.css";
constexpr auto kName = "title";
constexpr auto kWorkflowFile = "LucAiCanvas.graph";
constexpr float kNodeGap = GraphCanvas::kNodeWidth + 4.0f * GraphCanvas::kGridSizeGraph;
constexpr auto kAssetSource = "editor";
const std::vector<std::string> kRatios{kDefaultRatio, "3:2", "2:3", "4:3", "3:4", "16:9", "9:16"};

using Graph::PortDirection;

void RegisterNodeTypes()
{
    auto& registry = GraphNodeRegistry::Get();
    registry.Register(kGraphKind, {.TypeId = kPrompt, .DisplayName = "Prompt", .Category = "Input",
        .Ports = {{.Id = kPromptPort, .Direction = PortDirection::Out, .DataType = "prompt", .DisplayName = "Prompt"}}});
    registry.Register(kGraphKind, {.TypeId = kReference, .DisplayName = "Reference Image", .Category = "Input",
        .Ports = {{.Id = kImagePort, .Direction = PortDirection::Out, .DataType = "image", .DisplayName = "Image"}}});
    registry.Register(kGraphKind, {.TypeId = kGenerate, .DisplayName = "Generate Image", .Category = "Image",
        .Ports = {
            {.Id = kPromptPort, .Direction = PortDirection::In, .DataType = "prompt", .DisplayName = "Prompt"},
            {.Id = kReferencePort, .Direction = PortDirection::In, .DataType = "image", .DisplayName = "Reference"},
            {.Id = kImagePort, .Direction = PortDirection::Out, .DataType = "image", .DisplayName = "Image"}}});
}

const bool s_Registered = [] {
    EditorPanelRegistry::Get().RegisterPanelType({
        .TypeKey = "LucAiCanvasPanel",
        .Factory = [] { return std::make_unique<LucAiCanvasPanel>(); },
        .DefaultAnchorPanelId = "SceneView"
    });
    return true;
}();

std::string NodeName(const Graph::Node& node)
{
    const auto name = Parameter(node, kName);
    if (!name.empty())
        return name;
    const auto* meta = GraphNodeRegistry::Get().Find(kGraphKind, node.TypeId);
    return meta ? meta->DisplayName : node.TypeId;
}

Graph::Node MakeNode(const Graph::Model& graph, const char* type, float x)
{
    return GraphNodeRegistry::Get().CreateNode(kGraphKind, type, graph.GenerateNodeId(), x, 0.0f);
}

std::string InputsSummary(const Graph::Model& graph, const std::string& id)
{
    std::string detail;
    for (const auto& link : graph.Links)
    {
        if (link.TargetNodeId != id)
            continue;
        if (const auto* source = graph.FindNode(link.SourceNodeId))
        {
            if (!detail.empty())
                detail += " · ";
            detail += (link.TargetPortId == kPromptPort ? "Prompt from " : "Reference from ") + NodeName(*source);
        }
    }
    return detail.empty() ? "Connect a prompt in Graph view" : detail;
}

void Show(UIElement* element, bool visible)
{
    if (!element)
        return;
    if (visible)
        element->RemoveClass("hidden");
    else
        element->AddClass("hidden");
}

const char* TaskIcon(const Graph::Node& node)
{
    if (node.TypeId == kPrompt)
        return "lucai-icon-prompt";
    if (node.TypeId == kReference)
        return "lucai-icon-image";
    return "lucai-icon-generate";
}

const char* TaskStateClass(std::string_view state)
{
    if (state == "Done" || state == "Image saved" || state == "Ready")
        return "state-done";
    if (state == "Running")
        return "state-busy";
    if (state == "Failed")
        return "state-failed";
    if (state == "Needs input" || state == "Blocked")
        return "state-attention";
    return "state-waiting";
}

void SetClass(UIElement* element, const char* name, bool enabled)
{
    if (!element)
        return;
    if (enabled)
        element->AddClass(name);
    else
        element->RemoveClass(name);
}

void ReplacePreview(UIElement& host, const std::filesystem::path& file)
{
    host.RemoveAllChildren();
    const auto& show = GetEditorAssetActions().ShowThumbnail;
    if (!show || file.empty())
        return;
    auto picture = UI::Element<UIElement>().Class("lucai-preview-picture").Build();
    if (!picture)
        return;
    auto* target = picture.get();
    host.AddChild(std::move(picture));
    show(*target, file, 512);
}

std::filesystem::path ExistingImage(const std::filesystem::path& root, const std::filesystem::path& relative)
{
    const auto file = ResolveCanvasAsset(root, relative);
    std::error_code error;
    return std::filesystem::is_regular_file(file, error) && !error ? file : std::filesystem::path{};
}

void SetLabel(Label* label, const std::string& text)
{
    if (label)
        label->SetText(text);
}
} // namespace

LucAiCanvasPanel::LucAiCanvasPanel()
    : AssetBoundDockPanel(kTitle, kAssetSource, kLayoutPath, kStylePath)
{
    static const bool registered = [] { RegisterNodeTypes(); return true; }();
    (void)registered;
}

LucAiCanvasPanel::~LucAiCanvasPanel()
{
    if (m_Cancel)
        m_Cancel->store(true);
    if (m_Job.IsValid())
        m_Job.Cancel();
    if (auto* ui = m_RefreshManager.Get(); ui && m_RefreshToken)
        ui->UnregisterPeriodicRefresh(m_RefreshToken);
}

void LucAiCanvasPanel::OnLayoutBound()
{
    LoadWorkflow();
    BindLayout();
    if (auto* ui = GetOwnerManager())
    {
        m_RefreshManager = UIManagerRef(ui);
        m_RefreshToken = ui->RegisterPeriodicRefresh([this] { Update(); });
    }
}

void LucAiCanvasPanel::OnLayoutReconciled()
{
    BindLayout();
}

void LucAiCanvasPanel::BindLayout()
{
    if (auto* host = FindById("LucAiGraphHost"_sid); host && !m_Canvas.Get())
    {
        auto canvas = std::make_unique<GraphCanvas>(nullptr);
        canvas->SetNodeFactory([root = m_ProjectRoot] { return std::make_unique<LucAiGraphNode>(root); });
        canvas->SetModel(&m_Graph);
        canvas->SetPanZoom(m_Graph.Viewport.PanX, m_Graph.Viewport.PanY, m_Graph.Viewport.Zoom);
        canvas->SetShowGrid(true);
        canvas->SetOnSelectionChanged([this](const std::string&) { m_SelectionDirty = true; });
        canvas->SetOnLinkSelected([this](const std::string&) { m_SelectionDirty = true; });
        canvas->SetOnGraphChanged([this] { OnGraphChanged(); });
        const auto initialResult = std::ranges::find_if(m_Graph.Nodes, [this](const Graph::Node& node) {
            return node.TypeId == kGenerate && !TaskImage(node).empty();
        });
        if (initialResult != m_Graph.Nodes.end())
            canvas->SetSelectedNodeId(initialResult->Id);
        m_Canvas = MakeWeakRef(canvas.get());
        host->AddChild(std::move(canvas));
    }

    auto scroll = FindById<ScrollView>("LucAiInspectorScroll"_sid).Get();
    auto* inspector = FindById("LucAiInspectorContent"_sid);
    if (scroll && inspector && inspector->GetParent() == scroll)
        scroll->AddContent(scroll->TakeChild(inspector));
    if (auto* settings = FindById("LucAiTaskSettings"_sid); inspector && settings && settings->GetParent() == inspector)
    {
        auto section = std::make_unique<InspectorSection>("Task settings");
        section->SetId("LucAiTaskSection");
        section->SetShowEnabledToggle(false);
        section->HideOptions();
        section->GetContentRoot()->AddChild(inspector->TakeChild(settings));
        inspector->AddChild(std::move(section));
    }

    auto bind = [this](StringId id, auto action) {
        if (auto button = FindById<Button>(id).Get())
            button->SetOnClick([this, action](UIEvent&) { PostSafeAction(action); });
    };
    bind("LucAiGraphView"_sid, [this] { SelectView(false); });
    bind("LucAiListView"_sid, [this] { SelectView(true); });
    bind("LucAiFit"_sid, [this] { if (m_Canvas.Get()) m_Canvas.Get()->FrameNodesToFit(); });
    bind("LucAiAddPrompt"_sid, [this] { AddNode(kPrompt); });
    bind("LucAiAddReference"_sid, [this] { AddNode(kReference); });
    bind("LucAiAddGenerator"_sid, [this] { AddNode(kGenerate); });
    bind("LucAiSave"_sid, [this] { SaveWorkflow(); });
    bind("LucAiRun"_sid, [this] { StartRun(false); });
    bind("LucAiRerun"_sid, [this] { StartRun(true); });
    bind("LucAiCompareTakes"_sid, [this] { OpenComparison(); });
    bind("LucAiCloseCompare"_sid, [this] { SelectView(m_ListExpanded); });
    bind("LucAiStop"_sid, [this] { StopRun(); });
    bind("LucAiChooseReference"_sid, [this] { ChooseReference(); });
    bind("LucAiOpenPreview"_sid, [this] { OpenPreview(); });
    bind("LucAiDelete"_sid, [this] { DeleteSelection(); });
    if (auto name = FindById<TextField>("LucAiTaskName"_sid).Get())
        name->SetOnValueChanged([this](const std::string& value) { SetParameter(kName, value); });
    if (auto prompt = FindById<TextArea>("LucAiPrompt"_sid).Get())
        prompt->SetOnValueChanged([this](const std::string& value) { SetParameter(kText, value); });
    if (auto ratio = FindById<Dropdown>("LucAiRatio"_sid).Get())
    {
        ratio->SetOptionsFromLabels(kRatios);
        ratio->SetOnValueChanged([this](const std::string& value) { SetParameter(kRatio, value); });
    }
    if (auto* left = FindById<Dropdown>("LucAiTakeLeft"_sid).Get())
        left->SetOnValueChanged([this](const std::string&) { RefreshTakePreview(true); });
    if (auto* right = FindById<Dropdown>("LucAiTakeRight"_sid).Get())
        right->SetOnValueChanged([this](const std::string&) { RefreshTakePreview(false); });
    m_PreviewPath.clear();
    m_CompareNodeId.clear();
    ApplyView();
    SetStatus(m_Status);
    RefreshRunControls();
    RefreshResults();
    RefreshSelection();
}

void LucAiCanvasPanel::LoadWorkflow()
{
    const auto paths = GetCurrentEditorProjectPaths();
    m_ProjectRoot = paths.projectRoot;
    m_WorkflowPath = paths.projectEditorRoot / kWorkflowFile;
    m_Graph.KindId = kGraphKind;

    std::error_code error;
    if (std::filesystem::exists(m_WorkflowPath, error))
    {
        std::string text;
        Graph::Model loaded;
        if (ReadFileTextShared(m_WorkflowPath, text) && Graph::FromJson(text, loaded) && loaded.KindId == kGraphKind)
            m_Graph = std::move(loaded);
        else
            m_WorkflowReadable = false;
    }
    else if (!error)
    {
        m_Graph.Viewport = {32.0f, 64.0f, 0.85f};
        m_Graph.Nodes.push_back(MakeNode(m_Graph, kPrompt, 0.0f));
        m_Graph.Nodes.push_back(MakeNode(m_Graph, kGenerate, kNodeGap));
        m_Graph.Links.push_back({m_Graph.GenerateLinkId(), m_Graph.Nodes.front().Id, kPromptPort,
                                 m_Graph.Nodes.back().Id, kPromptPort, {}});
    }
    m_WorkflowReadable = m_WorkflowReadable && !error;
    if (!m_WorkflowReadable)
        SetStatus("Could not read the project’s saved LucAI workflow.");
    else
        SetStatus("Select a Prompt to edit it. Run sends connected prompts and reference images to Gemini.");
}

bool LucAiCanvasPanel::SaveWorkflow()
{
    if (m_ProjectRoot.empty() || !m_WorkflowReadable)
    {
        SetStatus("The project workflow is unavailable. Check the saved file and project permissions.");
        return false;
    }
    if (m_Canvas.Get())
        m_Canvas.Get()->GetPanZoom(m_Graph.Viewport.PanX, m_Graph.Viewport.PanY, m_Graph.Viewport.Zoom);
    std::error_code error;
    std::filesystem::create_directories(m_WorkflowPath.parent_path(), error);
    if (error || !FileSystem::ReplaceFileContents(m_WorkflowPath, Graph::ToJson(m_Graph)))
    {
        SetStatus("Could not save the LucAI workflow. Check project permissions.");
        return false;
    }
    m_Dirty = false;
    SetStatus("Workflow saved.");
    return true;
}

void LucAiCanvasPanel::AddNode(const char* type)
{
    if (!m_Canvas.Get() || m_Cancel)
        return;
    auto node = MakeNode(m_Graph, type, 0.0f);
    const auto* selected = SelectedNode();
    const float x = selected ? selected->PositionX + kNodeGap : 0.0f;
    const float y = selected ? selected->PositionY : 0.0f;
    m_Canvas.Get()->FindNearestNonOverlappingPosition(node, x, y, {}, node.PositionX, node.PositionY);
    const auto id = node.Id;
    m_Graph.Nodes.push_back(std::move(node));
    m_Canvas.Get()->RebuildNodeWidgets();
    m_Canvas.Get()->SetSelectedNodeId(id);
    OnGraphChanged();
}

void LucAiCanvasPanel::DeleteSelection()
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel)
        return;
    if (!canvas->GetSelectedLinkId().empty())
        canvas->DeleteSelectedLink();
    else
        canvas->DeleteSelectedNodes();
}

void LucAiCanvasPanel::SelectView(bool list)
{
    m_ListExpanded = list;
    m_Comparing = false;
    ApplyView();
}

void LucAiCanvasPanel::ApplyView()
{
    const bool list = m_ListExpanded && !m_Comparing;
    const bool graph = !m_ListExpanded && !m_Comparing;
    Show(FindById("LucAiGraphHost"_sid), graph);
    Show(FindById("LucAiCompare"_sid), m_Comparing);
    Show(FindById("LucAiFit"_sid), graph);
    SetClass(FindById("LucAiListHost"_sid), "lucai-list-expanded", list);
    SetClass(FindById("LucAiGraphView"_sid), "lucai-view-active", graph);
    SetClass(FindById("LucAiListView"_sid), "lucai-view-active", list);
    RefreshList();
}

void LucAiCanvasPanel::OpenComparison()
{
    const auto* node = SelectedNode();
    const auto takes = node ? ImageTakes(*node) : std::vector<std::string>{};
    if (takes.size() < 2)
        return;
    m_Comparing = true;
    m_CompareNodeId.clear();
    ApplyView();
    RefreshComparison(*node, takes);
}

void LucAiCanvasPanel::RefreshComparison(const Graph::Node& node, const std::vector<std::string>& takes)
{
    SetLabel(FindById<Label>("LucAiCompareTitle"_sid).Get(), "Compare takes · " + NodeName(node));
    if (m_CompareNodeId == node.Id && m_CompareTakes == takes)
        return;

    m_CompareNodeId = node.Id;
    m_CompareTakes = takes;
    std::vector<std::string> labels;
    for (size_t index = 0; index < takes.size(); ++index)
    {
        std::string label = "Take " + std::to_string(index + 1);
        if (index + 1 == takes.size())
            label += " (Current)";
        labels.push_back(std::move(label));
    }
    const auto latest = static_cast<int>(labels.size()) - 1;
    if (auto* left = FindById<Dropdown>("LucAiTakeLeft"_sid).Get())
        left->SetOptionsFromLabels(labels, latest - 1);
    if (auto* right = FindById<Dropdown>("LucAiTakeRight"_sid).Get())
        right->SetOptionsFromLabels(labels, latest);
    RefreshTakePreview(true);
    RefreshTakePreview(false);
}

void LucAiCanvasPanel::RefreshTakePreview(bool left)
{
    auto* field = FindById<Dropdown>(left ? "LucAiTakeLeft"_sid : "LucAiTakeRight"_sid).Get();
    auto* preview = FindById(left ? "LucAiTakeLeftImage"_sid : "LucAiTakeRightImage"_sid);
    if (!field || !preview)
        return;
    const int selected = field->GetSelectedIndex();
    if (selected < 0 || static_cast<size_t>(selected) >= m_CompareTakes.size())
        return;
    const auto file = ExistingImage(m_ProjectRoot, PathFromUtf8(m_CompareTakes[static_cast<size_t>(selected)]));
    ReplacePreview(*preview, file);
    Show(FindById(left ? "LucAiTakeLeftMissing"_sid : "LucAiTakeRightMissing"_sid), file.empty());
}

void LucAiCanvasPanel::RefreshList()
{
    auto scroll = FindById<ScrollView>("LucAiTasks"_sid).Get();
    if (!scroll || !scroll->GetViewport())
        return;
    const float offset = scroll->GetScrollY();
    scroll->GetViewport()->RemoveAllChildren();
    SetLabel(FindById<Label>("LucAiListHeading"_sid).Get(), "All tasks (" + std::to_string(m_Graph.Nodes.size()) + ")");
    const auto* selected = SelectedNode();
    for (const auto& node : m_Graph.Nodes)
    {
        const auto* status = m_TaskStatus.Find(node.Id);
        std::string detail;
        std::string label = "Pending";
        if (node.TypeId == kGenerate)
        {
            detail = status && !status->Detail.empty() ? status->Detail : InputsSummary(m_Graph, node.Id);
            label = status ? status->Label : Parameter(node, kResult).empty() ? "Pending" : "Image saved";
        }
        else
        {
            detail = Parameter(node, node.TypeId == kPrompt ? kText : kFile);
            label = detail.empty() ? "Needs input" : "Ready";
        }
        const auto name = NodeName(node);
        auto copy = UI::Element<UIElement>().Class("lucai-task-copy")
            .Children(
                UI::Element<Label>().Class("lucai-task-name").Set(&Label::SetText, name),
                UI::Element<Label>().Class("lucai-task-state", "inspector-state-pill", TaskStateClass(label))
                    .Set(&Label::SetText, label));
        if (m_ListExpanded && !m_Comparing && !detail.empty())
            copy.Children(UI::Element<Label>().Class("lucai-task-detail").Set(&Label::SetText, detail));

        auto row = UI::Element<Button>()
            .Id("LucAiTask:" + node.Id)
            .Class("lucai-button", "lucai-task-row")
            .Set(&UIElement::SetTooltip, detail.empty() ? name : name + " · " + detail)
            .Children(UI::Element<UIElement>().Class("lucai-icon", TaskIcon(node)), std::move(copy))
            .Build();
        if (!row)
            continue;
        SetClass(row.get(), "lucai-view-active", selected == &node);
        row->SetOnClick([this, id = node.Id](UIEvent&) { SelectTask(id); });
        scroll->AddContent(std::move(row));
    }
    scroll->SetScrollY(offset);
    m_ListDirty = false;
}

void LucAiCanvasPanel::RefreshResults()
{
    auto* gallery = FindById("LucAiResults"_sid);
    if (!gallery)
        return;
    gallery->RemoveAllChildren();
    bool hasResults = false;
    for (const auto& node : m_Graph.Nodes)
    {
        if (node.TypeId != kGenerate)
            continue;
        const auto image = TaskImage(node);
        if (image.empty())
            continue;
        auto button = UI::Element<Button>().Id("LucAiResult:" + node.Id)
            .Class("lucai-button", "lucai-result-tile")
            .Set(&UIElement::SetTooltip, NodeName(node))
            .Build();
        if (!button)
            continue;
        button->SetOnClick([this, id = node.Id](UIEvent&) { SelectTask(id); });
        auto* tile = button.get();
        gallery->AddChild(std::move(button));
        if (const auto& show = GetEditorAssetActions().ShowThumbnail)
            show(*tile, image, 128);
        hasResults = true;
    }
    Show(gallery, hasResults);
    m_ResultsDirty = false;
}

void LucAiCanvasPanel::SelectTask(const std::string& id)
{
    if (auto* canvas = m_Canvas.Get())
        canvas->SetSelectedNodeId(id);
    m_SelectionDirty = true;
}

Graph::Node* LucAiCanvasPanel::SelectedNode()
{
    return m_Canvas.Get() ? m_Graph.FindNode(m_Canvas.Get()->GetSelectedNodeId()) : nullptr;
}

void LucAiCanvasPanel::RefreshSelection()
{
    const auto* node = SelectedNode();
    const bool prompt = node && node->TypeId == kPrompt;
    const bool reference = node && node->TypeId == kReference;
    const bool generate = node && node->TypeId == kGenerate;
    const auto takes = generate ? ImageTakes(*node) : std::vector<std::string>{};
    if (auto* compare = FindById<Button>("LucAiCompareTakes"_sid).Get())
    {
        Show(compare, takes.size() > 1);
        if (takes.size() > 1)
            compare->SetText("Compare takes (" + std::to_string(takes.size()) + ")");
    }
    if (m_Comparing)
    {
        if (takes.size() > 1)
            RefreshComparison(*node, takes);
        else
            SelectView(m_ListExpanded);
    }
    Show(FindById("LucAiRerun"_sid), generate && !m_Cancel);
    Show(FindById("LucAiTaskSection"_sid), node != nullptr);

    for (const auto& task : m_Graph.Nodes)
    {
        SetClass(FindById(HashStringId("LucAiTask:" + task.Id)), "lucai-view-active", &task == node);
        SetClass(FindById(HashStringId("LucAiResult:" + task.Id)), "lucai-result-selected", &task == node);
    }
    SetLabel(FindById<Label>("LucAiSelected"_sid).Get(), node ? NodeName(*node) : "Select a task");
    Show(FindById("LucAiNameGroup"_sid), node != nullptr);
    Show(FindById("LucAiPromptGroup"_sid), prompt);
    Show(FindById("LucAiReferenceGroup"_sid), reference);
    Show(FindById("LucAiGenerationGroup"_sid), generate);
    Show(FindById("LucAiDelete"_sid), node != nullptr || (m_Canvas.Get() && !m_Canvas.Get()->GetSelectedLinkId().empty()));
    if (node)
    {
        if (auto name = FindById<TextField>("LucAiTaskName"_sid).Get())
            name->SetValueWithoutNotify(Parameter(*node, kName));
    }
    if (prompt)
    {
        if (auto field = FindById<TextArea>("LucAiPrompt"_sid).Get())
            field->SetValueWithoutNotify(Parameter(*node, kText));
    }
    if (reference)
    {
        const auto file = Parameter(*node, kFile);
        SetLabel(FindById<Label>("LucAiReferenceName"_sid).Get(), file.empty() ? "Choose an image under Assets." : file);
    }
    if (generate)
    {
        if (auto ratio = FindById<Dropdown>("LucAiRatio"_sid).Get())
        {
            const auto value = Parameter(*node, kRatio);
            const auto option = std::ranges::find(kRatios, value);
            ratio->SetSelectedIndexWithoutNotify(option == kRatios.end() ? 0 : static_cast<int>(option - kRatios.begin()));
        }
    }
    const auto preview = SelectedImage();
    Show(FindById("LucAiPreviewGroup"_sid), !preview.empty());
    if (preview != m_PreviewPath)
    {
        if (auto* image = FindById("LucAiPreviewImage"_sid))
            ReplacePreview(*image, preview);
        m_PreviewPath = preview;
    }
    m_SelectionDirty = false;
}

void LucAiCanvasPanel::OnGraphChanged()
{
    m_TaskStatus.EraseIf([this](const std::string& id, const TaskStatus&) { return !m_Graph.FindNode(id); });
    m_ListDirty = m_SelectionDirty = m_ResultsDirty = true;
    if (!m_Dirty)
    {
        m_Dirty = true;
        SetStatus("Workflow has unsaved changes.");
    }
}

void LucAiCanvasPanel::SetParameter(const char* key, const std::string& value)
{
    if (auto* node = SelectedNode(); node && !m_Cancel)
    {
        node->Parameters[key] = value;
        m_ListDirty = true;
        if (!m_Dirty)
        {
            m_Dirty = true;
            SetStatus("Workflow has unsaved changes.");
        }
        if (key == kName && m_Canvas.Get())
        {
            m_Canvas.Get()->RefreshBoundNodeValues();
            m_ResultsDirty = true;
            SetLabel(FindById<Label>("LucAiSelected"_sid).Get(), NodeName(*node));
        }
    }
}

void LucAiCanvasPanel::ChooseReference()
{
    auto* node = SelectedNode();
    if (!node || node->TypeId != kReference || m_Cancel)
        return;
    const auto file = Platform::SelectFile(m_ProjectRoot / "Assets", "Images", "*.png;*.jpg;*.jpeg;*.webp");
    if (file.empty())
        return;
    const auto relative = RelativePathUnderRoot(file, m_ProjectRoot);
    const auto extension = LowerCaseExtension(file);
    if (ResolveCanvasAsset(m_ProjectRoot, relative).empty() ||
        (extension != ".png" && extension != ".jpg" && extension != ".jpeg" && extension != ".webp"))
    {
        SetStatus("Choose a PNG, JPEG, or WebP under this project’s Assets folder.");
        return;
    }
    SetParameter(kFile, PathToUtf8(relative));
    if (auto* canvas = m_Canvas.Get())
    {
        canvas->ResolveAllNodeOverlaps();
        canvas->RebuildNodeWidgets();
    }
    m_SelectionDirty = true;
}

std::filesystem::path LucAiCanvasPanel::SelectedImage()
{
    const auto* node = SelectedNode();
    return node ? TaskImage(*node) : std::filesystem::path{};
}

std::filesystem::path LucAiCanvasPanel::TaskImage(const Graph::Node& node) const
{
    return ResolveCanvasAsset(m_ProjectRoot, PathFromUtf8(ImageParameter(node)));
}

void LucAiCanvasPanel::OpenPreview()
{
    const auto file = SelectedImage();
    if (const auto& preview = GetEditorAssetActions().Preview; preview && !file.empty())
        preview(file);
}

void LucAiCanvasPanel::SetStatus(const std::string& status)
{
    m_Status = status;
    SetLabel(FindById<Label>("LucAiStatus"_sid).Get(), m_Status);
}

void LucAiCanvasPanel::RefreshRunControls()
{
    const bool running = m_Cancel != nullptr;
    Show(FindById("LucAiStop"_sid), running);
    Show(FindById("LucAiRun"_sid), !running);
    const auto* selected = SelectedNode();
    Show(FindById("LucAiRerun"_sid), !running && selected && selected->TypeId == kGenerate);
    const StringId editControls[] = {
        "LucAiGraphHost"_sid, "LucAiTaskName"_sid, "LucAiPrompt"_sid, "LucAiChooseReference"_sid, "LucAiRatio"_sid,
        "LucAiDelete"_sid, "LucAiAddPrompt"_sid, "LucAiAddReference"_sid, "LucAiAddGenerator"_sid, "LucAiSave"_sid
    };
    for (const auto id : editControls)
    {
        if (auto* control = FindById(id))
            control->SetEnabled(!running);
    }

    if (auto progress = FindById<ProgressBar>("LucAiProgress"_sid).Get())
    {
        Show(progress, !m_Tasks.empty());
        if (!m_Tasks.empty())
        {
            progress->SetMax(static_cast<float>(m_Tasks.size()));
            progress->SetValue(static_cast<float>(m_Completed));
        }
    }
}

void LucAiCanvasPanel::StartRun(bool selectedOnly)
{
    if (m_Cancel)
        return;
    if (m_ProjectRoot.empty() || !m_WorkflowReadable)
    {
        SetStatus("Open a project with an accessible LucAI workflow first.");
        return;
    }

    const auto* selected = SelectedNode();
    if (selectedOnly && (!selected || selected->TypeId != kGenerate))
    {
        SetStatus("Select a Generate Image task to rerun it.");
        return;
    }

    auto run = PlanRun(m_Graph, selectedOnly ? selected->Id : std::string{});

    if (!run.Error.empty())
    {
        SetStatus(run.Error);
        return;
    }
    if (selectedOnly && !run.Tasks.front().Reference.empty() &&
        ExistingImage(m_ProjectRoot, run.Tasks.front().Reference).empty())
    {
        SetStatus("Restore the selected task’s reference or rerun its upstream image task.");
        return;
    }
    const char* key = std::getenv("GEMINI_API_KEY");
    if (!key || !*key || !HttpClient::IsAvailable())
    {
        SetStatus(HttpClient::IsAvailable() ? "Set GEMINI_API_KEY in the editor environment to run this workflow." :
                                             "Image generation requires a desktop editor with HTTP support.");
        return;
    }
    if (!SaveWorkflow())
        return;

    if (!m_Channel)
        m_Channel = std::make_unique<JobSystem::JobChannel>(EngineCore::GetInstance().GetJobSystem(),
                        JobSystem::JobChannelDesc{.Name = "LucAI Canvas image generation", .MaxRunning = 1});
    m_Tasks = std::move(run.Tasks);
    m_RerunningSelection = selectedOnly;
    if (!selectedOnly)
        m_TaskStatus.Clear();
    m_RunImages.Clear();
    m_NextTask = m_Completed = m_Succeeded = 0;
    for (const auto& task : m_Tasks)
        m_TaskStatus.InsertOrAssign(task.NodeId, {"Queued", {}});
    m_Cancel = std::make_shared<std::atomic<bool>>(false);
    m_ListDirty = true;
    RefreshRunControls();
    StartNextTask();
}

void LucAiCanvasPanel::StopRun()
{
    if (!m_Cancel)
        return;
    m_Cancel->store(true);
    SetStatus("Stopping image generation…");
}

void LucAiCanvasPanel::StartNextTask()
{
    while (m_NextTask < m_Tasks.size() && !m_Cancel->load())
    {
        auto task = m_Tasks[m_NextTask];
        if (!task.UpstreamImageId.empty())
        {
            const auto* upstream = m_RunImages.Find(task.UpstreamImageId);
            if (!upstream)
            {
                m_TaskStatus.InsertOrAssign(task.NodeId, {"Blocked", "The upstream task did not produce an image."});
                ++m_Completed;
                ++m_NextTask;
                continue;
            }
            task.Reference = *upstream;
        }

        const auto id = task.NodeId;
        m_Job = m_Channel->Submit([task = std::move(task), root = m_ProjectRoot, cancel = m_Cancel] {
            return GenerateCanvasImage(task, root, *cancel);
        });
        if (!m_Job.IsValid())
        {
            m_TaskStatus.InsertOrAssign(id, {"Failed", "The job system stopped before the request started."});
            ++m_Completed;
            ++m_NextTask;
            continue;
        }
        m_TaskStatus.InsertOrAssign(id, {"Running", {}});
        SetStatus("Generating image " + std::to_string(m_NextTask + 1) + " of " + std::to_string(m_Tasks.size()) + "…");
        m_ListDirty = true;
        RefreshRunControls();
        return;
    }
    FinishRun();
}

void LucAiCanvasPanel::FinishTask()
{
    const auto& id = m_Tasks[m_NextTask].NodeId;
    ImageResult result;
    if (!m_Job.TryGetResult(result))
        result.Error = "The image job did not return a result.";

    if (!result.File.empty())
    {
        m_RunImages.InsertOrAssign(id, result.File);
        if (auto* node = m_Graph.FindNode(id))
        {
            RecordImageTake(*node, PathToUtf8(result.File));
            m_Dirty = true;
        }
        m_TaskStatus.InsertOrAssign(id, {"Done", PathToUtf8(result.File)});
        ++m_Succeeded;
        m_ResultsDirty = true;
        if (auto* canvas = m_Canvas.Get())
        {
            canvas->ResolveAllNodeOverlaps();
            canvas->RebuildNodeWidgets();
        }
    }
    else
        m_TaskStatus.InsertOrAssign(id, {m_Cancel->load() ? "Stopped" : "Failed", result.Error});

    ++m_Completed;
    ++m_NextTask;
    m_Job = {};
    m_ListDirty = m_SelectionDirty = true;
    StartNextTask();
}

void LucAiCanvasPanel::FinishRun()
{
    const bool stopped = m_Cancel->load();
    for (; m_NextTask < m_Tasks.size(); ++m_NextTask)
        m_TaskStatus.InsertOrAssign(m_Tasks[m_NextTask].NodeId, {"Stopped", {}});
    m_Cancel.reset();

    const bool saved = m_Succeeded == 0 || SaveWorkflow();
    std::string summary = stopped ? "Stopped. " : "";
    summary += std::to_string(m_Succeeded) + " of " + std::to_string(m_Tasks.size()) + " images saved.";
    if (!saved)
        summary += " Could not save the workflow.";
    if (m_Succeeded < m_Tasks.size())
        summary += " See Workflow List for task details.";
    SetStatus(summary);
    m_ListDirty = m_SelectionDirty = true;
    RefreshRunControls();
    const auto* selected = SelectedNode();
    if (m_RerunningSelection && m_Succeeded == 1 && selected && selected->Id == m_Tasks.front().NodeId)
        OpenComparison();
}

void LucAiCanvasPanel::Update()
{
    if (m_Canvas.Get())
        m_Canvas.Get()->FlushDeferredModelMutation();
    if (m_Job.IsValid() && m_Job.IsDone())
        FinishTask();
    if (m_ListDirty)
        RefreshList();
    if (m_ResultsDirty)
    {
        RefreshResults();
        m_SelectionDirty = true;
    }
    if (m_SelectionDirty)
        RefreshSelection();
}
} // namespace GameEngine::Editor::LucAi
