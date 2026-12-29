#include "Panels/VfxGraph/VfxGraphPanel.h"
#include "Panels/VfxGraph/VfxGraphPreviewHost.h"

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
#include "Types/FlatSet.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/StringId.h"
#include "Types/StringUtils.h"
#include "UI/ActivateOnRelease.h"
#include "UI/ControlLayoutLoader.h"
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
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{

constexpr const char* kVfxGraphStylePath = "UI/panels/VfxGraph/VfxGraphPanel.css";
constexpr const char* kVfxGraphCodeDrawerLayoutPath = "UI/panels/VfxGraph/VfxGraphPanel.uxml";
constexpr const char* kVfxGraphCompileWrapLayoutPath = "UI/panels/VfxGraph/VfxGraphCompileWrap.uxml";
constexpr const char* kVfxGraphStatusLabelLayoutPath = "UI/panels/VfxGraph/VfxGraphStatusLabel.uxml";
constexpr const char* kVfxGraphDiagnosticsLayoutPath = "UI/panels/VfxGraph/VfxGraphDiagnostics.uxml";
constexpr const char* kVfxGraphDiagnosticRowLayoutPath = "UI/panels/VfxGraph/VfxGraphDiagnosticRow.uxml";
constexpr const char* kHiddenClass = "vfx-graph-hidden";

constexpr std::string_view kCompileWrapRequiredIds[] = {
    "NodeGraphCompileButton",
    "NodeGraphCompileStatusDot",
};
constexpr std::string_view kDiagnosticsRequiredIds[] = {
    "VfxGraphDiagnosticsSummary",
    "VfxGraphDiagnosticsChevron",
    "VfxGraphDiagnosticsSummaryText",
    "VfxGraphDiagnosticsList",
    "VfxGraphDiagnosticsScroll",
    "VfxGraphDiagnosticsListContent",
};
constexpr std::string_view kCodeDrawerRequiredIds[] = {
    "VfxGraphCodeGlsl",
    "VfxGraphCodeWgsl",
    "VfxGraphCodeMeta",
    "VfxGraphCodeOutput",
};

constexpr std::array<Particles::VfxNodeType, 31> kAllVfxNodeTypes = {
    Particles::VfxNodeType::SpawnRate,
    Particles::VfxNodeType::SpawnBurst,
    Particles::VfxNodeType::SpawnPeriodic,
    Particles::VfxNodeType::SpawnOnDistance,
    Particles::VfxNodeType::InitPositionSphere,
    Particles::VfxNodeType::InitPositionBox,
    Particles::VfxNodeType::InitPositionCone,
    Particles::VfxNodeType::InitPositionRing,
    Particles::VfxNodeType::InitVelocity,
    Particles::VfxNodeType::InitVelocityCone,
    Particles::VfxNodeType::InitLifetime,
    Particles::VfxNodeType::InitSize,
    Particles::VfxNodeType::InitColor,
    Particles::VfxNodeType::InitRotation,
    Particles::VfxNodeType::ForceGravity,
    Particles::VfxNodeType::ForceCurlNoise,
    Particles::VfxNodeType::ForceDrag,
    Particles::VfxNodeType::ForceVortex,
    Particles::VfxNodeType::ForcePointAttractor,
    Particles::VfxNodeType::ForceWind,
    Particles::VfxNodeType::ForceTurbulence,
    Particles::VfxNodeType::ColorOverLife,
    Particles::VfxNodeType::SizeOverLife,
    Particles::VfxNodeType::AlphaOverLife,
    Particles::VfxNodeType::VelocityOverLife,
    Particles::VfxNodeType::RotationOverLife,
    Particles::VfxNodeType::SubUvAnimation,
    Particles::VfxNodeType::CollisionPlane,
    Particles::VfxNodeType::BillboardOutput,
    Particles::VfxNodeType::RibbonOutput,
    Particles::VfxNodeType::MeshOutput,
};

const char* IconStemForNodeType(Particles::VfxNodeType nodeType) noexcept
{
    switch (nodeType)
    {
    case Particles::VfxNodeType::SpawnRate:
        return "vfx-spawn-rate";
    case Particles::VfxNodeType::SpawnBurst:
        return "vfx-spawn-burst";
    case Particles::VfxNodeType::SpawnPeriodic:
        return "vfx-spawn-periodic";
    case Particles::VfxNodeType::SpawnOnDistance:
        return "vfx-spawn-distance";
    case Particles::VfxNodeType::InitPositionSphere:
        return "vfx-init-sphere";
    case Particles::VfxNodeType::InitPositionBox:
        return "vfx-init-box";
    case Particles::VfxNodeType::InitPositionCone:
        return "vfx-init-cone";
    case Particles::VfxNodeType::InitPositionRing:
        return "vfx-init-ring";
    case Particles::VfxNodeType::InitVelocity:
        return "vfx-init-velocity";
    case Particles::VfxNodeType::InitVelocityCone:
        return "vfx-init-velocity-cone";
    case Particles::VfxNodeType::InitLifetime:
        return "vfx-init-lifetime";
    case Particles::VfxNodeType::InitSize:
        return "vfx-init-size";
    case Particles::VfxNodeType::InitColor:
        return "vfx-init-color";
    case Particles::VfxNodeType::InitRotation:
        return "vfx-init-rotation";
    case Particles::VfxNodeType::ForceGravity:
        return "vfx-force-gravity";
    case Particles::VfxNodeType::ForceCurlNoise:
        return "vfx-force-curl";
    case Particles::VfxNodeType::ForceDrag:
        return "vfx-force-drag";
    case Particles::VfxNodeType::ForceVortex:
        return "vfx-force-vortex";
    case Particles::VfxNodeType::ForcePointAttractor:
        return "vfx-force-attractor";
    case Particles::VfxNodeType::ForceWind:
        return "vfx-force-wind";
    case Particles::VfxNodeType::ForceTurbulence:
        return "vfx-force-turbulence";
    case Particles::VfxNodeType::ColorOverLife:
        return "vfx-color-over-life";
    case Particles::VfxNodeType::SizeOverLife:
        return "vfx-size-over-life";
    case Particles::VfxNodeType::AlphaOverLife:
        return "vfx-alpha-over-life";
    case Particles::VfxNodeType::VelocityOverLife:
        return "vfx-velocity-over-life";
    case Particles::VfxNodeType::RotationOverLife:
        return "vfx-rotation-over-life";
    case Particles::VfxNodeType::SubUvAnimation:
        return "vfx-subuv-animation";
    case Particles::VfxNodeType::CollisionPlane:
        return "vfx-collision-plane";
    case Particles::VfxNodeType::BillboardOutput:
        return "vfx-billboard-output";
    case Particles::VfxNodeType::RibbonOutput:
        return "vfx-ribbon-output";
    case Particles::VfxNodeType::MeshOutput:
        return "vfx-mesh-output";
    }
    return "vfx-billboard-output";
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

    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Spawn", "category-vfx-spawn");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Initialize", "category-vfx-init");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Force", "category-vfx-force");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Over Life", "category-vfx-overlife");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Collision", "category-vfx-collision");
    nodeRegistry.RegisterCategoryIcon(kKindIdVfx, "Output", "category-vfx-output");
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

} // namespace

VfxGraphPanel::VfxGraphPanel()
    : GraphPanel(kKindIdVfx)
{
    RequestSubtreeStyleAssetPath(kVfxGraphStylePath);
    Init();
    SetupUI();
    SetTitle("VFX Graph");
    if (RootModel().Nodes.empty() && GetCurrentGraphPath().empty())
    {
        BuildSampleGraph(RootModel());
        RefreshGraphViewAfterModelChange();
    }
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
    hooks.OnUpdate = [this](float dt)
    {
        if (m_PreviewHost != nullptr)
            m_PreviewHost->Update(dt);
    };
    hooks.ShowsGlobalVariableToggle = false;

    SetKindHooks(std::move(hooks));
    Listen(GraphPanelEvent::ModelChanged, [this]() { OnModelChanged(); });
    Listen(GraphPanelEvent::Opened, [this]() { Compile(); });
    Listen(GraphPanelEvent::ContextChanged, [this]()
    {
        if (m_PreviewHost != nullptr)
            m_PreviewHost->SetContext(Context());
    });
    Listen(GraphPanelEvent::PostLayout, [this]()
    {
        if (m_PreviewHost != nullptr)
            m_PreviewHost->OnParentLayoutReady();
    });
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
        GraphToolbarEntry::Place::Icon,
        "VfxGraphPreviewToggle",
        {"eye-icon", "node-graph-toolbar-preview-button", "node-graph-toolbar-preview-toggle"},
        "",
        "Toggle live particle preview",
        [this]() { TogglePreview(); },
        {},
    });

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
        [this]() -> std::unique_ptr<UIElement>
        {
            std::unique_ptr<UIElement> wrap =
                Editor::ControlLayoutLoader::Load(kVfxGraphCompileWrapLayoutPath, kCompileWrapRequiredIds);
            if (!wrap)
                return {};

            if (auto* compileButton = dynamic_cast<Button*>(wrap->FindById("NodeGraphCompileButton"_sid)))
            {
                compileButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Compile(); });
                m_CompileButton = compileButton;
            }
            m_CompileStatusDot = wrap->FindById("NodeGraphCompileStatusDot"_sid);
            return wrap;
        },
    });

    return entries;
}

void VfxGraphPanel::ContributeStatusLabel(UIElement& toolbar)
{
    m_CompileStatusLabel = dynamic_cast<Label*>(
        Editor::ControlLayoutLoader::Mount(toolbar, kVfxGraphStatusLabelLayoutPath));
}

void VfxGraphPanel::ContributeDiagnosticsStrip(UIElement& container)
{
    UIElement* diagnostics =
        Editor::ControlLayoutLoader::Mount(container, kVfxGraphDiagnosticsLayoutPath, kDiagnosticsRequiredIds);
    if (!diagnostics)
        return;

    m_DiagnosticsStrip = diagnostics;
    m_DiagnosticsSummary = diagnostics->FindById("VfxGraphDiagnosticsSummary"_sid);
    m_DiagnosticsChevron = diagnostics->FindById("VfxGraphDiagnosticsChevron"_sid);
    m_DiagnosticsSummaryText = dynamic_cast<Label*>(diagnostics->FindById("VfxGraphDiagnosticsSummaryText"_sid));
    m_DiagnosticsList = diagnostics->FindById("VfxGraphDiagnosticsList"_sid);
    m_DiagnosticsListContent = diagnostics->FindById("VfxGraphDiagnosticsListContent"_sid);

    if (auto* listScroll = dynamic_cast<ScrollView*>(diagnostics->FindById("VfxGraphDiagnosticsScroll"_sid));
        listScroll && m_DiagnosticsListContent && m_DiagnosticsListContent->GetParent() == listScroll)
    {
        listScroll->AddContent(listScroll->TakeChild(m_DiagnosticsListContent));
    }
    if (m_DiagnosticsSummary != nullptr)
        EditorUI::ActivateOnRelease(*m_DiagnosticsSummary, [this]() { ToggleDiagnosticsExpanded(); });
}

void VfxGraphPanel::ContributeCodeDrawer(UIElement& body)
{
    auto preview = std::make_unique<VfxGraphPreviewHost>();
    preview->SetId("VfxGraphPreview");
    m_PreviewHost = preview.get();
    m_PreviewHost->SetContext(Context());
    m_PreviewHost->SetPreviewVisible(m_PreviewOpen);
    body.AddChild(std::move(preview));

    UIElement* drawer =
        Editor::ControlLayoutLoader::Mount(body, kVfxGraphCodeDrawerLayoutPath, kCodeDrawerRequiredIds);
    if (!drawer)
        return;

    m_CodeDrawer = drawer;
    m_GlslTabButton = dynamic_cast<Button*>(drawer->FindById("VfxGraphCodeGlsl"_sid));
    m_WgslTabButton = dynamic_cast<Button*>(drawer->FindById("VfxGraphCodeWgsl"_sid));
    m_CodeMetaLabel = dynamic_cast<Label*>(drawer->FindById("VfxGraphCodeMeta"_sid));
    m_CodeOutput = dynamic_cast<TextArea*>(drawer->FindById("VfxGraphCodeOutput"_sid));

    if (auto* codeScroll = dynamic_cast<ScrollView*>(drawer->FindById("VfxGraphCodeScroll"_sid));
        codeScroll != nullptr && m_CodeOutput != nullptr && m_CodeOutput->GetParent() == codeScroll)
    {
        codeScroll->AddContent(codeScroll->TakeChild(m_CodeOutput));
    }
    if (m_GlslTabButton != nullptr)
    {
        m_GlslTabButton->RegisterEventHandler(
            kEventButtonClick, [this](UIEvent&) { SetPreviewTarget(Particles::VfxShaderTarget::GlslCompute); });
    }
    if (m_WgslTabButton != nullptr)
    {
        m_WgslTabButton->RegisterEventHandler(
            kEventButtonClick, [this](UIEvent&) { SetPreviewTarget(Particles::VfxShaderTarget::WgslCompute); });
    }
    if (m_CodeOutput != nullptr)
    {
        m_CodeOutput->SetReadOnly(true);
        m_CodeOutput->EnableClipboardContextMenu();
        m_CodeOutput->SetValueWithoutNotify("");
    }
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
    if (m_PreviewHost != nullptr)
        m_PreviewHost->SetGraph(vfxGraph, m_LastCompile.Success && errorNodeIds.empty());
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
            UIElement* row =
                Editor::ControlLayoutLoader::Mount(*m_DiagnosticsListContent, kVfxGraphDiagnosticRowLayoutPath);
            if (!row)
                continue;
            row->SetTooltip(diag.Message);
            if (!row->GetChildren().empty())
            {
                if (auto* rowText = dynamic_cast<Label*>(row->GetChildren()[0].get()))
                    rowText->SetText(std::format("[{}] {}", diag.Code, diag.Message));
            }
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
        }

        ApplyDiagnosticsExpandedState();
    }

    if (GraphCanvas* canvas = Canvas())
    {
        FlatSet<std::string> errorSet;
        errorSet.Reserve(errorNodeIds.size());
        for (const std::string& id : errorNodeIds)
            errorSet.Insert(id);
        canvas->SetErrorNodeIds(errorSet);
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

void VfxGraphPanel::TogglePreview()
{
    m_PreviewOpen = !m_PreviewOpen;
    if (m_PreviewHost != nullptr)
        m_PreviewHost->SetPreviewVisible(m_PreviewOpen);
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
        return Mathematics::Vector2{GraphNodeMetrics::GetNodeWidth(node),
                                    GraphNodeMetrics::GetNodeBaseHeight(node)};
    });
    return true;
}

} // namespace GameEngine
