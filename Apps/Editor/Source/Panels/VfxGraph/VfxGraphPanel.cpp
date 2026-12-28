#include "Panels/VfxGraph/VfxGraphPanel.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "Graph/GraphModel.h"
#include "Graph/GraphNode/GraphAutoLayout.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphNode/GraphNodeRegistry.h"
#include "Graph/GraphTypeRegistry.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"
#include "UI/ActivateOnRelease.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{

constexpr const char* kVfxGraphStylePath = "UI/panels/VfxGraph/VfxGraphPanel.css";
constexpr const char* kHiddenClass = "vfx-graph-hidden";

constexpr std::array<Particles::VfxNodeType, 14> kAllVfxNodeTypes = {
    Particles::VfxNodeType::SpawnRate,
    Particles::VfxNodeType::SpawnBurst,
    Particles::VfxNodeType::InitPositionSphere,
    Particles::VfxNodeType::InitPositionBox,
    Particles::VfxNodeType::InitVelocity,
    Particles::VfxNodeType::InitLifetime,
    Particles::VfxNodeType::ForceGravity,
    Particles::VfxNodeType::ForceCurlNoise,
    Particles::VfxNodeType::ForceDrag,
    Particles::VfxNodeType::ColorOverLife,
    Particles::VfxNodeType::SizeOverLife,
    Particles::VfxNodeType::BillboardOutput,
    Particles::VfxNodeType::RibbonOutput,
    Particles::VfxNodeType::MeshOutput,
};

const char* IconStemForNodeType(Particles::VfxNodeType nodeType) noexcept
{
    switch (nodeType)
    {
    case Particles::VfxNodeType::SpawnRate:
        return "time";
    case Particles::VfxNodeType::SpawnBurst:
        return "random";
    case Particles::VfxNodeType::InitPositionSphere:
    case Particles::VfxNodeType::InitPositionBox:
        return "position";
    case Particles::VfxNodeType::InitVelocity:
        return "setvelocity";
    case Particles::VfxNodeType::InitLifetime:
        return "time";
    case Particles::VfxNodeType::ForceGravity:
        return "addforce";
    case Particles::VfxNodeType::ForceCurlNoise:
        return "wind";
    case Particles::VfxNodeType::ForceDrag:
        return "fade";
    case Particles::VfxNodeType::ColorOverLife:
        return "color";
    case Particles::VfxNodeType::SizeOverLife:
        return "curve";
    case Particles::VfxNodeType::BillboardOutput:
        return "billboard";
    case Particles::VfxNodeType::RibbonOutput:
        return "curve";
    case Particles::VfxNodeType::MeshOutput:
        return "output";
    }
    return "output";
}

Graph::GraphValue ToGraphValue(const Particles::VfxValue& value)
{
    if (const auto* scalar = std::get_if<float>(&value))
        return Graph::GraphValue(*scalar);
    if (const auto* vec2 = std::get_if<Mathematics::Vector2>(&value))
        return Graph::GraphValue(FormatFloat(vec2->x) + ", " + FormatFloat(vec2->y));
    if (const auto* vec3 = std::get_if<Mathematics::Vector3>(&value))
        return Graph::GraphValue(FormatFloat(vec3->x) + ", " + FormatFloat(vec3->y) + ", " + FormatFloat(vec3->z));
    if (const auto* vec4 = std::get_if<Mathematics::Vector4>(&value))
    {
        return Graph::GraphValue(FormatFloat(vec4->x) + ", " + FormatFloat(vec4->y) + ", " +
                                 FormatFloat(vec4->z) + ", " + FormatFloat(vec4->w));
    }
    if (const auto* color = std::get_if<ColorLinear>(&value))
    {
        return Graph::GraphValue(FormatFloat(color->r) + ", " + FormatFloat(color->g) + ", " +
                                 FormatFloat(color->b) + ", " + FormatFloat(color->a));
    }
    return Graph::GraphValue(0.0f);
}

bool ParseComponentList(std::string_view text, size_t count, std::vector<float>& outValues)
{
    const std::vector<std::string_view> parts = Split(text, ',');
    if (parts.size() != count)
        return false;
    outValues.clear();
    outValues.reserve(count);
    for (const std::string_view part : parts)
    {
        float component = 0.0f;
        if (!ParseStrictDecimalFloat(TrimWhitespaceView(part), component))
            return false;
        outValues.push_back(component);
    }
    return true;
}

bool TryParseMatchingVfxValue(const Graph::GraphValue& rawValue,
                              const Particles::VfxValue& templateValue,
                              Particles::VfxValue& outValue)
{
    if (std::holds_alternative<float>(templateValue))
    {
        if (rawValue.IsNumber())
        {
            outValue = static_cast<float>(rawValue.AsFloat());
            return true;
        }
        float parsed = 0.0f;
        if (ParseStrictDecimalFloat(rawValue.ToString(), parsed))
        {
            outValue = parsed;
            return true;
        }
        return false;
    }

    const std::string text = rawValue.ToString();
    std::vector<float> components;
    if (std::holds_alternative<Mathematics::Vector2>(templateValue))
    {
        if (!ParseComponentList(text, 2u, components))
            return false;
        outValue = Mathematics::Vector2(components[0], components[1]);
        return true;
    }
    if (std::holds_alternative<Mathematics::Vector3>(templateValue))
    {
        if (!ParseComponentList(text, 3u, components))
            return false;
        outValue = Mathematics::Vector3(components[0], components[1], components[2]);
        return true;
    }
    if (std::holds_alternative<Mathematics::Vector4>(templateValue))
    {
        if (!ParseComponentList(text, 4u, components))
            return false;
        outValue = Mathematics::Vector4(components[0], components[1], components[2], components[3]);
        return true;
    }
    if (std::holds_alternative<ColorLinear>(templateValue))
    {
        if (!ParseComponentList(text, 4u, components))
            return false;
        outValue = ColorLinear(components[0], components[1], components[2], components[3]);
        return true;
    }
    return false;
}

void RegisterVfxGraphKind()
{
    static bool s_Registered = false;
    if (s_Registered)
        return;
    s_Registered = true;

    Graph::GraphTypeRegistry::Get().Register(
        {std::string(kKindIdVfx), "VFX Graph", ".vfxgraph"});

    GraphNodeRegistry& nodeRegistry = GraphNodeRegistry::Get();
    for (const Particles::VfxNodeType nodeType : kAllVfxNodeTypes)
    {
        const Particles::VfxNode tmpl = Particles::MakeVfxNodeTemplate(nodeType);
        NodeTypeMeta meta{};
        meta.TypeId = std::string(Particles::VfxNodeTypeToString(nodeType));
        meta.DisplayName = std::string(Particles::VfxNodeDisplayName(nodeType));
        meta.Category = std::string(Particles::VfxNodeCategory(nodeType));
        meta.IconStem = IconStemForNodeType(nodeType);

        for (const Particles::VfxSocketDesc& input : tmpl.Inputs)
        {
            meta.Ports.push_back(NodePortTemplate{
                .Id = input.Name,
                .Direction = Graph::PortDirection::In,
                .DataType = std::string(Particles::VfxSocketTypeToString(input.Type)),
                .DisplayName = IdentifierToWords(input.Name),
            });
        }
        for (const Particles::VfxSocketDesc& output : tmpl.Outputs)
        {
            meta.Ports.push_back(NodePortTemplate{
                .Id = output.Name,
                .Direction = Graph::PortDirection::Out,
                .DataType = std::string(Particles::VfxSocketTypeToString(output.Type)),
                .DisplayName = IdentifierToWords(output.Name),
            });
        }
        for (const auto& [paramName, paramValue] : tmpl.Parameters)
        {
            meta.Parameters.push_back(NodeParamSpec{
                .Id = paramName,
                .Default = ToGraphValue(paramValue),
            });
        }

        nodeRegistry.Register(kKindIdVfx, std::move(meta));
    }

    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Spawn", "category-flow");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Initialize", "category-motion");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Force", "category-physics");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Over Life", "category-color");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Output", "category-output");
}

Particles::VfxGraph BuildVfxGraphFromModel(const Graph::Model& model,
                                           FlatMap<uint32_t, std::string>& outGraphNodeIds,
                                           std::vector<Particles::VfxDiagnostic>& outConversionDiagnostics)
{
    Particles::VfxGraph vfxGraph;
    outGraphNodeIds.Clear();
    outConversionDiagnostics.clear();

    std::vector<const Graph::Node*> sortedNodes;
    sortedNodes.reserve(model.Nodes.size());
    for (const Graph::Node& node : model.Nodes)
        sortedNodes.push_back(&node);
    std::sort(sortedNodes.begin(), sortedNodes.end(),
              [](const Graph::Node* left, const Graph::Node* right) { return left->Id < right->Id; });

    FlatMap<std::string, uint32_t> idMap;
    for (const Graph::Node* node : sortedNodes)
    {
        Particles::VfxNodeType nodeType = Particles::VfxNodeType::SpawnRate;
        if (!Particles::TryParseVfxNodeType(node->TypeId, nodeType))
        {
            outConversionDiagnostics.push_back(Particles::VfxDiagnostic{
                .Level = Particles::VfxDiagnostic::Severity::Error,
                .NodeId = 0u,
                .Code = "VFX_UNKNOWN_NODE_TYPE",
                .Message = std::format("Node '{}' uses unknown VFX node type '{}'.", node->Id, node->TypeId),
            });
            continue;
        }

        const uint32_t assignedId =
            vfxGraph.AddNode(nodeType, Mathematics::Vector2(node->PositionX, node->PositionY), node->TypeId);
        idMap.InsertOrAssign(node->Id, assignedId);
        outGraphNodeIds.InsertOrAssign(assignedId, node->Id);

        const Particles::VfxNode tmpl = Particles::MakeVfxNodeTemplate(nodeType);
        for (const auto& [paramName, paramValue] : node->Parameters)
        {
            const Particles::VfxValue* expected = tmpl.Parameters.Find(paramName);
            if (expected == nullptr)
                continue;
            Particles::VfxValue converted;
            if (!TryParseMatchingVfxValue(paramValue, *expected, converted))
            {
                outConversionDiagnostics.push_back(Particles::VfxDiagnostic{
                    .Level = Particles::VfxDiagnostic::Severity::Warning,
                    .NodeId = assignedId,
                    .Code = "VFX_PARAM_PARSE",
                    .Message = std::format("Could not parse parameter '{}' on node '{}'; keeping default.",
                                           paramName, node->Id),
                });
                continue;
            }
            std::string paramError;
            if (!vfxGraph.SetNodeParameter(assignedId, paramName, std::move(converted), &paramError))
            {
                outConversionDiagnostics.push_back(Particles::VfxDiagnostic{
                    .Level = Particles::VfxDiagnostic::Severity::Error,
                    .NodeId = assignedId,
                    .Code = "VFX_PARAM_INVALID",
                    .Message = std::move(paramError),
                });
            }
        }
    }

    for (const Graph::Edge& link : model.Links)
    {
        const uint32_t* sourceId = idMap.Find(link.SourceNodeId);
        const uint32_t* targetId = idMap.Find(link.TargetNodeId);
        if (sourceId == nullptr || targetId == nullptr)
            continue;
        std::string linkError;
        if (!vfxGraph.AddLink(*sourceId, link.SourcePortId, *targetId, link.TargetPortId, nullptr, &linkError))
        {
            outConversionDiagnostics.push_back(Particles::VfxDiagnostic{
                .Level = Particles::VfxDiagnostic::Severity::Error,
                .NodeId = *targetId,
                .Code = "VFX_LINK_INVALID",
                .Message = std::move(linkError),
            });
        }
    }

    return vfxGraph;
}

void SetElementClass(UIElement* element, const char* className, bool enabled)
{
    if (element == nullptr)
        return;
    if (enabled)
        element->AddClass(className);
    else
        element->RemoveClass(className);
}

const bool s_VfxGraphPanelRegistered = [] {
    Editor::EditorPanelRegistry::Get().RegisterPanelType({
        .TypeKey = "VfxGraphPanel",
        .Factory = [] { return std::make_unique<VfxGraphPanel>(); },
        .DefaultAnchorPanelId = "SceneView",
    });
    return true;
}();

} // namespace

VfxGraphPanel::VfxGraphPanel()
    : GraphPanel(kKindIdVfx)
{
    RequestSubtreeStyleAssetPath(kVfxGraphStylePath);
    Init();
    SetupUI();
    SetTitle("VFX Graph");
    Compile();
}

void VfxGraphPanel::Init()
{
    RegisterVfxGraphKind();

    GraphKindHooks hooks;
    hooks.ContributeChrome = [this](GraphPanelRegion region, UIElement& host)
    {
        ContributeChrome(region, host);
    };
    hooks.ToolbarEntries = [this]()
    {
        return ToolbarEntries();
    };
    hooks.NodeCatalog = [this]()
    {
        return NodeCatalog();
    };
    hooks.Sample.Label = "Default GPU Particle Graph";
    hooks.Sample.SearchKey = "VfxDefaultParticles";
    hooks.Sample.Build = [](Graph::Model& model)
    {
        return BuildSampleGraph(model);
    };
    hooks.DefaultSaveDirectory = [](const std::filesystem::path& assetsRoot)
    {
        return assetsRoot / "Graphs";
    };
    hooks.ShowsGlobalVariableToggle = false;

    SetKindHooks(std::move(hooks));
    Listen(GraphPanelEvent::ModelChanged, [this]() { OnModelChanged(); });
    Listen(GraphPanelEvent::Opened, [this]() { Compile(); });
}

void VfxGraphPanel::ContributeChrome(GraphPanelRegion region, UIElement& host)
{
    switch (region)
    {
    case GraphPanelRegion::StatusLabel:
        ContributeStatusLabel(host);
        break;
    case GraphPanelRegion::BelowToolbar:
        ContributeDiagnosticsStrip(host);
        break;
    case GraphPanelRegion::Body:
        ContributeCodeDrawer(host);
        break;
    case GraphPanelRegion::CanvasOverlays:
        break;
    }
}

GraphCanvas::NodeFactoryFn VfxGraphPanel::NodeCatalog()
{
    RegisterVfxGraphKind();
    return {};
}

std::vector<GraphToolbarEntry> VfxGraphPanel::ToolbarEntries()
{
    std::vector<GraphToolbarEntry> entries;

    entries.push_back({
        GraphToolbarEntry::Place::Action,
        "VfxGraphCodeToggle",
        {},
        "Code",
        "Toggle generated GLSL and WGSL compute preview",
        [this]() { ToggleCodeDrawer(); },
        {},
    });

    entries.push_back({
        GraphToolbarEntry::Place::Action,
        "NodeGraphCompileWrap",
        {},
        "",
        "",
        {},
        [this]()
        {
            auto wrap = std::make_unique<UIElement>();
            wrap->SetId("NodeGraphCompileWrap");
            wrap->AddClass("node-graph-compile-wrap");

            auto compileButton = std::make_unique<Button>();
            compileButton->SetId("NodeGraphCompileButton");
            compileButton->AddClass("small");
            compileButton->AddClass("secondary");
            compileButton->AddClass("node-graph-compile-button");
            compileButton->AddClass("needs-compile");
            compileButton->SetText("Compile");
            compileButton->SetTooltip("Compile the VFX graph into GPU compute GLSL and WGSL");
            compileButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Compile(); });
            m_CompileButton = compileButton.get();
            wrap->AddChild(std::move(compileButton));

            auto dot = std::make_unique<UIElement>();
            dot->SetId("NodeGraphCompileStatusDot");
            dot->AddClass("node-graph-compile-status-dot");
            dot->AddClass("stale");
            m_CompileStatusDot = dot.get();
            wrap->AddChild(std::move(dot));

            return wrap;
        },
    });

    return entries;
}

void VfxGraphPanel::ContributeStatusLabel(UIElement& toolbar)
{
    auto compileStatus = std::make_unique<Label>();
    compileStatus->SetId("NodeGraphCompileStatus");
    compileStatus->AddClass("inspector-text");
    compileStatus->SetText("");
    m_CompileStatusLabel = compileStatus.get();
    toolbar.AddChild(std::move(compileStatus));
}

void VfxGraphPanel::ContributeDiagnosticsStrip(UIElement& container)
{
    auto diagnostics = std::make_unique<UIElement>();
    diagnostics->SetId("VfxGraphDiagnostics");
    diagnostics->AddClass("node-graph-diagnostics");
    diagnostics->AddClass(kHiddenClass);

    auto summary = std::make_unique<UIElement>();
    summary->AddClass("node-graph-diagnostic-summary");
    auto chevron = std::make_unique<UIElement>();
    chevron->AddClass("node-graph-diagnostic-chevron");
    m_DiagnosticsChevron = chevron.get();
    summary->AddChild(std::move(chevron));

    auto summaryText = std::make_unique<Label>();
    summaryText->AddClass("node-graph-diagnostic-summary-text");
    m_DiagnosticsSummaryText = summaryText.get();
    summary->AddChild(std::move(summaryText));
    EditorUI::ActivateOnRelease(*summary, [this]() { ToggleDiagnosticsExpanded(); });
    m_DiagnosticsSummary = summary.get();
    diagnostics->AddChild(std::move(summary));

    auto list = std::make_unique<UIElement>();
    list->AddClass("node-graph-diagnostic-list");
    auto listScroll = std::make_unique<ScrollView>();
    listScroll->AddClass("node-graph-diagnostic-scroll");
    auto listContent = std::make_unique<UIElement>();
    listContent->AddClass("node-graph-diagnostic-list-content");
    m_DiagnosticsListContent = listContent.get();
    listScroll->AddContent(std::move(listContent));
    list->AddChild(std::move(listScroll));
    m_DiagnosticsList = list.get();
    diagnostics->AddChild(std::move(list));

    m_DiagnosticsStrip = diagnostics.get();
    container.AddChild(std::move(diagnostics));
}

void VfxGraphPanel::ContributeCodeDrawer(UIElement& body)
{
    auto drawer = std::make_unique<UIElement>();
    drawer->SetId("VfxGraphCodeDrawer");
    drawer->AddClass("vfx-graph-code-drawer");
    drawer->AddClass(kHiddenClass);

    auto header = std::make_unique<UIElement>();
    header->AddClass("vfx-graph-code-header");

    auto title = std::make_unique<Label>();
    title->AddClass("vfx-graph-code-title");
    title->SetText("COMPUTE OUTPUT");
    header->AddChild(std::move(title));

    auto glslButton = std::make_unique<Button>();
    glslButton->SetId("VfxGraphCodeGlsl");
    glslButton->AddClass("small");
    glslButton->AddClass("secondary");
    glslButton->AddClass("vfx-graph-code-target");
    glslButton->AddClass("vfx-graph-code-target-active");
    glslButton->SetText("GLSL");
    glslButton->RegisterEventHandler(kEventButtonClick,
                                     [this](UIEvent&) { SetPreviewTarget(Particles::VfxShaderTarget::GlslCompute); });
    m_GlslTabButton = glslButton.get();
    header->AddChild(std::move(glslButton));

    auto wgslButton = std::make_unique<Button>();
    wgslButton->SetId("VfxGraphCodeWgsl");
    wgslButton->AddClass("small");
    wgslButton->AddClass("secondary");
    wgslButton->AddClass("vfx-graph-code-target");
    wgslButton->SetText("WGSL");
    wgslButton->RegisterEventHandler(kEventButtonClick,
                                     [this](UIEvent&) { SetPreviewTarget(Particles::VfxShaderTarget::WgslCompute); });
    m_WgslTabButton = wgslButton.get();
    header->AddChild(std::move(wgslButton));

    drawer->AddChild(std::move(header));

    auto metaLabel = std::make_unique<Label>();
    metaLabel->AddClass("vfx-graph-code-meta");
    metaLabel->SetText("Not compiled");
    m_CodeMetaLabel = metaLabel.get();
    drawer->AddChild(std::move(metaLabel));

    auto codeArea = std::make_unique<TextArea>();
    codeArea->SetId("VfxGraphCodeOutput");
    codeArea->AddClass("vfx-graph-code-output");
    codeArea->SetReadOnly(true);
    codeArea->SetValueWithoutNotify("");
    m_CodeOutput = codeArea.get();
    drawer->AddChild(std::move(codeArea));

    m_CodeDrawer = drawer.get();
    body.AddChild(std::move(drawer));
}

void VfxGraphPanel::OnModelChanged()
{
    SyncCompileStatusDot(false);
    if (NodeDragInProgress() || m_CompileScheduled)
        return;

    m_CompileScheduled = true;
    const bool posted = PostAction([this]()
    {
        m_CompileScheduled = false;
        if (!NodeDragInProgress())
            Compile();
    });
    if (!posted)
    {
        m_CompileScheduled = false;
        Compile();
    }
}

void VfxGraphPanel::Compile()
{
    FlatMap<uint32_t, std::string> graphNodeIds;
    std::vector<Particles::VfxDiagnostic> conversionDiagnostics;
    const Particles::VfxGraph vfxGraph =
        BuildVfxGraphFromModel(RootModel(), graphNodeIds, conversionDiagnostics);

    Particles::VfxGraphCompileOptions options{};
    options.Target = Particles::VfxShaderTarget::Both;
    m_LastCompile = Particles::VfxGraphCompiler::Compile(vfxGraph, options);

    std::vector<std::string> errorNodeIds;
    auto collectErrorNodes = [&graphNodeIds, &errorNodeIds](const std::vector<Particles::VfxDiagnostic>& list)
    {
        for (const Particles::VfxDiagnostic& diag : list)
        {
            if (diag.Level != Particles::VfxDiagnostic::Severity::Error)
                continue;
            if (const std::string* graphId = graphNodeIds.Find(diag.NodeId))
                errorNodeIds.push_back(*graphId);
        }
    };
    collectErrorNodes(conversionDiagnostics);
    collectErrorNodes(m_LastCompile.Diagnostics);

    ShowCompileResult(m_LastCompile, conversionDiagnostics, graphNodeIds, errorNodeIds);
    RefreshCodeDrawer();
    SyncCompileStatusDot(m_LastCompile.Success && errorNodeIds.empty());
}

void VfxGraphPanel::ShowCompileResult(const Particles::VfxGraphCompileResult& result,
                                      const std::vector<Particles::VfxDiagnostic>& extraDiagnostics,
                                      const FlatMap<uint32_t, std::string>& graphNodeIds,
                                      const std::vector<std::string>& errorNodeIds)
{
    std::vector<Particles::VfxDiagnostic> visibleDiagnostics;
    size_t errorCount = 0u;
    for (const Particles::VfxDiagnostic& diag : extraDiagnostics)
    {
        if (diag.Level == Particles::VfxDiagnostic::Severity::Error)
            ++errorCount;
        visibleDiagnostics.push_back(diag);
    }
    for (const Particles::VfxDiagnostic& diag : result.Diagnostics)
    {
        if (diag.Level == Particles::VfxDiagnostic::Severity::Error)
            ++errorCount;
        visibleDiagnostics.push_back(diag);
    }

    if (m_CompileStatusLabel != nullptr)
    {
        if (errorCount == 0u && result.Success)
        {
            m_CompileStatusLabel->SetText("OK");
            m_CompileStatusLabel->SetTooltip(std::format("Compiled {} nodes ({} pruned)",
                                                         result.ExecutionOrder.size(),
                                                         result.PrunedNodeIds.size()));
            m_CompileStatusLabel->RemoveClass("error-text");
        }
        else
        {
            const std::string label =
                errorCount == 1u ? std::string("1 error") : std::format("{} errors", errorCount);
            m_CompileStatusLabel->SetText(label);
            m_CompileStatusLabel->SetTooltip(
                visibleDiagnostics.empty() ? std::string("Compile failed") : visibleDiagnostics.front().Message);
            m_CompileStatusLabel->AddClass("error-text");
        }
    }

    if (m_DiagnosticsStrip != nullptr && m_DiagnosticsSummaryText != nullptr && m_DiagnosticsListContent != nullptr)
    {
        m_DiagnosticsListContent->RemoveAllChildren();
        const bool showStrip = !visibleDiagnostics.empty();
        SetElementClass(m_DiagnosticsStrip, kHiddenClass, !showStrip);
        m_DiagnosticsExpandable = showStrip;
        if (showStrip)
        {
            const std::string summary =
                errorCount > 0u
                    ? std::format("{} error(s) — {}", errorCount, visibleDiagnostics.front().Message)
                    : std::format("{} note(s) — {}", visibleDiagnostics.size(), visibleDiagnostics.front().Message);
            m_DiagnosticsSummaryText->SetText(summary);
            m_DiagnosticsSummaryText->SetTooltip(visibleDiagnostics.front().Message);
        }
        else
        {
            m_DiagnosticsSummaryText->SetText("");
            m_DiagnosticsSummaryText->SetTooltip({});
        }

        for (const Particles::VfxDiagnostic& diag : visibleDiagnostics)
        {
            auto row = std::make_unique<UIElement>();
            row->AddClass("node-graph-diagnostic-row");
            row->SetTooltip(diag.Message);
            auto rowText = std::make_unique<Label>();
            rowText->AddClass("node-graph-diagnostic-row-text");
            rowText->SetText(std::format("[{}] {}", diag.Code, diag.Message));
            row->AddChild(std::move(rowText));
            if (const std::string* graphNodeId = graphNodeIds.Find(diag.NodeId))
            {
                const std::string nodeId = *graphNodeId;
                EditorUI::ActivateOnRelease(*row, [this, nodeId]()
                {
                    if (GraphCanvas* canvas = Canvas())
                    {
                        canvas->SetSelectedNodeId(nodeId);
                        canvas->MarkDirty(VisualDirty);
                    }
                });
            }
            else
            {
                row->AddClass("graph-scoped");
            }
            m_DiagnosticsListContent->AddChild(std::move(row));
        }

        ApplyDiagnosticsExpandedState();
    }

    if (GraphCanvas* canvas = Canvas())
    {
        std::unordered_set<std::string> errorSet(errorNodeIds.begin(), errorNodeIds.end());
        canvas->SetErrorNodes(errorSet);
    }
}

void VfxGraphPanel::ToggleDiagnosticsExpanded()
{
    if (!m_DiagnosticsExpandable)
        return;
    m_DiagnosticsExpanded = !m_DiagnosticsExpanded;
    ApplyDiagnosticsExpandedState();
}

void VfxGraphPanel::ApplyDiagnosticsExpandedState()
{
    if (m_DiagnosticsStrip == nullptr)
        return;
    const bool expanded = m_DiagnosticsExpanded && m_DiagnosticsExpandable;
    SetElementClass(m_DiagnosticsList, "expanded", expanded);
    SetElementClass(m_DiagnosticsChevron, "expanded", expanded);
    SetElementClass(m_DiagnosticsChevron, "no-toggle", !m_DiagnosticsExpandable);
    SetElementClass(m_DiagnosticsSummary, "no-toggle", !m_DiagnosticsExpandable);
    SetElementClass(m_DiagnosticsSummaryText, "no-toggle", !m_DiagnosticsExpandable);
    m_DiagnosticsStrip->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
}

void VfxGraphPanel::ToggleCodeDrawer()
{
    m_CodeDrawerOpen = !m_CodeDrawerOpen;
    SetElementClass(m_CodeDrawer, kHiddenClass, !m_CodeDrawerOpen);
    RefreshCodeDrawer();
}

void VfxGraphPanel::SetPreviewTarget(Particles::VfxShaderTarget target)
{
    m_PreviewTarget = target;
    SetElementClass(m_GlslTabButton, "vfx-graph-code-target-active",
                    target == Particles::VfxShaderTarget::GlslCompute);
    SetElementClass(m_WgslTabButton, "vfx-graph-code-target-active",
                    target == Particles::VfxShaderTarget::WgslCompute);
    RefreshCodeDrawer();
}

void VfxGraphPanel::RefreshCodeDrawer()
{
    if (m_CodeMetaLabel == nullptr || m_CodeOutput == nullptr)
        return;
    if (!m_LastCompile.Success)
    {
        m_CodeMetaLabel->SetText("Fix graph errors to emit compute code.");
        m_CodeOutput->SetValueWithoutNotify("");
        return;
    }

    m_CodeMetaLabel->SetText(std::format("{} nodes | {} pruned | {} uniform(s) | hash {:016x}",
                                         m_LastCompile.ExecutionOrder.size(),
                                         m_LastCompile.PrunedNodeIds.size(),
                                         m_LastCompile.Uniforms.size(),
                                         m_LastCompile.ContentHash));
    const std::string& source =
        m_PreviewTarget == Particles::VfxShaderTarget::WgslCompute
            ? m_LastCompile.WgslSource
            : m_LastCompile.GlslSource;
    m_CodeOutput->SetValueWithoutNotify(source);
}

void VfxGraphPanel::SyncCompileStatusDot(bool upToDate)
{
    SetElementClass(m_CompileStatusDot, "up-to-date", upToDate);
    SetElementClass(m_CompileStatusDot, "stale", !upToDate);
    SetElementClass(m_CompileButton, "needs-compile", !upToDate);
}

bool VfxGraphPanel::BuildSampleGraph(Graph::Model& model)
{
    RegisterVfxGraphKind();

    const Particles::VfxGraph sample = Particles::MakeDefaultVfxGraph();
    model = Graph::Model{};
    model.KindId = std::string(kKindIdVfx);
    model.Version = Graph::kModelFormatVersion;

    FlatMap<uint32_t, std::string> idMap;
    for (const Particles::VfxNode& vfxNode : sample.Nodes())
    {
        const std::string graphNodeId = std::format("vfx_{}", vfxNode.Id);
        const std::string typeName = std::string(Particles::VfxNodeTypeToString(vfxNode.Type));
        Graph::Node node = GraphNodeRegistry::Get().CreateNode(
            kKindIdVfx, typeName, graphNodeId, vfxNode.Position.x, vfxNode.Position.y);
        for (const auto& [paramName, paramValue] : vfxNode.Parameters)
            node.Parameters.emplace(paramName, ToGraphValue(paramValue));
        idMap.InsertOrAssign(vfxNode.Id, graphNodeId);
        model.Nodes.push_back(std::move(node));
    }

    for (const Particles::VfxLink& vfxLink : sample.Links())
    {
        const std::string* sourceId = idMap.Find(vfxLink.SourceNodeId);
        const std::string* targetId = idMap.Find(vfxLink.TargetNodeId);
        if (sourceId == nullptr || targetId == nullptr)
            continue;
        Graph::Edge edge{};
        edge.Id = std::format("link_{}", vfxLink.Id);
        edge.SourceNodeId = *sourceId;
        edge.SourcePortId = vfxLink.SourceSocket;
        edge.TargetNodeId = *targetId;
        edge.TargetPortId = vfxLink.TargetSocket;
        model.Links.push_back(std::move(edge));
    }

    GraphAutoLayout::Apply(model, [](const Graph::Node& node) {
        return std::pair<float, float>{GraphNodeMetrics::GetNodeWidth(node),
                                       GraphNodeMetrics::GetNodeBaseHeight(node)};
    });
    return true;
}

} // namespace GameEngine
