#include "AbilityGraph.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace GameEngine::GameplayAbilities
{
namespace
{

std::vector<AbilityGraphPin> MakeDefaultPins(AbilityNodeKind kind)
{
    switch (kind)
    {
    case AbilityNodeKind::Entry:
        return {{"Exec", AbilityPinType::Exec, PinDirection::Output}};
    case AbilityNodeKind::ConstBool:
        return {{"Value", AbilityPinType::Bool, PinDirection::Output}};
    case AbilityNodeKind::ConstInt:
        return {{"Value", AbilityPinType::Int, PinDirection::Output}};
    case AbilityNodeKind::ConstFloat:
        return {{"Value", AbilityPinType::Float, PinDirection::Output}};
    case AbilityNodeKind::ConstString:
        return {{"Value", AbilityPinType::String, PinDirection::Output}};
    case AbilityNodeKind::ConstTag:
        return {{"Value", AbilityPinType::Tag, PinDirection::Output}};
    case AbilityNodeKind::ConstEffect:
        return {{"Value", AbilityPinType::Effect, PinDirection::Output}};
    case AbilityNodeKind::GetVariable:
        return {{"Value", AbilityPinType::Float, PinDirection::Output}};
    case AbilityNodeKind::SetVariable:
        return {
            {"Exec", AbilityPinType::Exec, PinDirection::Input},
            {"Value", AbilityPinType::Float, PinDirection::Input},
            {"Exec", AbilityPinType::Exec, PinDirection::Output}};
    case AbilityNodeKind::GetAttribute:
        return {{"Value", AbilityPinType::Float, PinDirection::Output}};
    case AbilityNodeKind::HasTag:
        return {
            {"Tag", AbilityPinType::Tag, PinDirection::Input},
            {"Result", AbilityPinType::Bool, PinDirection::Output}};
    case AbilityNodeKind::AddFloat:
    case AbilityNodeKind::SubtractFloat:
    case AbilityNodeKind::MultiplyFloat:
    case AbilityNodeKind::DivideFloat:
        return {
            {"A", AbilityPinType::Float, PinDirection::Input},
            {"B", AbilityPinType::Float, PinDirection::Input},
            {"Result", AbilityPinType::Float, PinDirection::Output}};
    case AbilityNodeKind::CompareGreaterFloat:
        return {
            {"A", AbilityPinType::Float, PinDirection::Input},
            {"B", AbilityPinType::Float, PinDirection::Input},
            {"Result", AbilityPinType::Bool, PinDirection::Output}};
    case AbilityNodeKind::Branch:
        return {
            {"Exec", AbilityPinType::Exec, PinDirection::Input},
            {"Condition", AbilityPinType::Bool, PinDirection::Input},
            {"Then", AbilityPinType::Exec, PinDirection::Output},
            {"Else", AbilityPinType::Exec, PinDirection::Output}};
    case AbilityNodeKind::ApplyEffect:
        return {
            {"Exec", AbilityPinType::Exec, PinDirection::Input},
            {"Effect", AbilityPinType::Effect, PinDirection::Input},
            {"Scale", AbilityPinType::Float, PinDirection::Input},
            {"Exec", AbilityPinType::Exec, PinDirection::Output}};
    case AbilityNodeKind::GrantTag:
        return {
            {"Exec", AbilityPinType::Exec, PinDirection::Input},
            {"Tag", AbilityPinType::Tag, PinDirection::Input},
            {"Exec", AbilityPinType::Exec, PinDirection::Output}};
    case AbilityNodeKind::LogEvent:
        return {
            {"Exec", AbilityPinType::Exec, PinDirection::Input},
            {"Message", AbilityPinType::String, PinDirection::Input},
            {"Exec", AbilityPinType::Exec, PinDirection::Output}};
    case AbilityNodeKind::ConvertIntToFloat:
        return {
            {"Value", AbilityPinType::Int, PinDirection::Input},
            {"Value", AbilityPinType::Float, PinDirection::Output}};
    case AbilityNodeKind::ConvertBoolToInt:
        return {
            {"Value", AbilityPinType::Bool, PinDirection::Input},
            {"Value", AbilityPinType::Int, PinDirection::Output}};
    case AbilityNodeKind::ConvertBoolToFloat:
        return {
            {"Value", AbilityPinType::Bool, PinDirection::Input},
            {"Value", AbilityPinType::Float, PinDirection::Output}};
    case AbilityNodeKind::ConvertFloatToIntTruncate:
    case AbilityNodeKind::ConvertFloatToIntRound:
        return {
            {"Value", AbilityPinType::Float, PinDirection::Input},
            {"Value", AbilityPinType::Int, PinDirection::Output}};
    }
    return {};
}

double AsFiniteDouble(double value, double fallback = 0.0)
{
    return std::isfinite(value) ? value : fallback;
}

double ReadNumericAsDouble(const AbilityValue& value)
{
    switch (value.Type)
    {
    case AbilityPinType::Float: return AsFiniteDouble(value.FloatValue);
    case AbilityPinType::Int: return static_cast<double>(value.IntValue);
    case AbilityPinType::Bool: return value.BoolValue ? 1.0 : 0.0;
    default: return 0.0;
    }
}

std::uint32_t FindInputLocalIndex(const AbilityGraphNode& node, std::string_view pinName)
{
    std::uint32_t localIndex = 0;
    for (const AbilityGraphPin& pin : node.Pins)
    {
        if (pin.Direction != PinDirection::Input)
            continue;
        if (pin.Name == pinName)
            return localIndex;
        ++localIndex;
    }
    return CompiledAbilityGraph::kInvalidIndex;
}

std::uint32_t FindOutputLocalIndex(const AbilityGraphNode& node, std::string_view pinName)
{
    std::uint32_t localIndex = 0;
    for (const AbilityGraphPin& pin : node.Pins)
    {
        if (pin.Direction != PinDirection::Output)
            continue;
        if (pin.Name == pinName)
            return localIndex;
        ++localIndex;
    }
    return CompiledAbilityGraph::kInvalidIndex;
}

} // namespace

// --- Labels & Conversion Classification ---

const char* AbilityPinTypeLabel(AbilityPinType type)
{
    switch (type)
    {
    case AbilityPinType::Exec: return "Exec";
    case AbilityPinType::Bool: return "Bool";
    case AbilityPinType::Int: return "Int";
    case AbilityPinType::Float: return "Float";
    case AbilityPinType::String: return "String";
    case AbilityPinType::Tag: return "Tag";
    case AbilityPinType::Effect: return "Effect";
    }
    return "Unknown";
}

const char* NumericConversionLabel(NumericConversionKind kind)
{
    switch (kind)
    {
    case NumericConversionKind::None: return "None";
    case NumericConversionKind::IntToFloat: return "Int -> Float";
    case NumericConversionKind::BoolToInt: return "Bool -> Int";
    case NumericConversionKind::BoolToFloat: return "Bool -> Float";
    case NumericConversionKind::FloatToIntTruncate: return "Float -> Int (Truncate)";
    case NumericConversionKind::FloatToIntRound: return "Float -> Int (Round)";
    }
    return "None";
}

PinConversionDecision ClassifyPinConversion(AbilityPinType fromType,
                                            AbilityPinType toType,
                                            FloatToIntMode floatToIntMode)
{
    if (fromType == toType)
        return {true, NumericConversionKind::None};

    if (fromType == AbilityPinType::Int && toType == AbilityPinType::Float)
        return {true, NumericConversionKind::IntToFloat};
    if (fromType == AbilityPinType::Bool && toType == AbilityPinType::Int)
        return {true, NumericConversionKind::BoolToInt};
    if (fromType == AbilityPinType::Bool && toType == AbilityPinType::Float)
        return {true, NumericConversionKind::BoolToFloat};
    if (fromType == AbilityPinType::Float && toType == AbilityPinType::Int)
    {
        return {true, floatToIntMode == FloatToIntMode::Round
                          ? NumericConversionKind::FloatToIntRound
                          : NumericConversionKind::FloatToIntTruncate};
    }

    return {false, NumericConversionKind::None};
}

const char* AbilityNodeKindLabel(AbilityNodeKind kind)
{
    switch (kind)
    {
    case AbilityNodeKind::Entry: return "Entry";
    case AbilityNodeKind::ConstBool: return "Const Bool";
    case AbilityNodeKind::ConstInt: return "Const Int";
    case AbilityNodeKind::ConstFloat: return "Const Float";
    case AbilityNodeKind::ConstString: return "Const String";
    case AbilityNodeKind::ConstTag: return "Const Tag";
    case AbilityNodeKind::ConstEffect: return "Const Effect";
    case AbilityNodeKind::GetVariable: return "Get Variable";
    case AbilityNodeKind::SetVariable: return "Set Variable";
    case AbilityNodeKind::GetAttribute: return "Get Attribute";
    case AbilityNodeKind::HasTag: return "Has Tag";
    case AbilityNodeKind::AddFloat: return "Add";
    case AbilityNodeKind::SubtractFloat: return "Subtract";
    case AbilityNodeKind::MultiplyFloat: return "Multiply";
    case AbilityNodeKind::DivideFloat: return "Divide";
    case AbilityNodeKind::CompareGreaterFloat: return "Greater Than";
    case AbilityNodeKind::Branch: return "Branch";
    case AbilityNodeKind::ApplyEffect: return "Apply Effect";
    case AbilityNodeKind::GrantTag: return "Grant Tag";
    case AbilityNodeKind::LogEvent: return "Log Event";
    case AbilityNodeKind::ConvertIntToFloat: return "Convert Int -> Float";
    case AbilityNodeKind::ConvertBoolToInt: return "Convert Bool -> Int";
    case AbilityNodeKind::ConvertBoolToFloat: return "Convert Bool -> Float";
    case AbilityNodeKind::ConvertFloatToIntTruncate: return "Convert Float -> Int (Trunc)";
    case AbilityNodeKind::ConvertFloatToIntRound: return "Convert Float -> Int (Round)";
    }
    return "Node";
}

bool IsConversionNodeKind(AbilityNodeKind kind)
{
    switch (kind)
    {
    case AbilityNodeKind::ConvertIntToFloat:
    case AbilityNodeKind::ConvertBoolToInt:
    case AbilityNodeKind::ConvertBoolToFloat:
    case AbilityNodeKind::ConvertFloatToIntTruncate:
    case AbilityNodeKind::ConvertFloatToIntRound:
        return true;
    default:
        return false;
    }
}

AbilityNodeKind ConversionNodeKindFor(NumericConversionKind conversion)
{
    switch (conversion)
    {
    case NumericConversionKind::IntToFloat: return AbilityNodeKind::ConvertIntToFloat;
    case NumericConversionKind::BoolToInt: return AbilityNodeKind::ConvertBoolToInt;
    case NumericConversionKind::BoolToFloat: return AbilityNodeKind::ConvertBoolToFloat;
    case NumericConversionKind::FloatToIntTruncate: return AbilityNodeKind::ConvertFloatToIntTruncate;
    case NumericConversionKind::FloatToIntRound: return AbilityNodeKind::ConvertFloatToIntRound;
    case NumericConversionKind::None:
        break;
    }
    return AbilityNodeKind::ConvertIntToFloat;
}

// --- AbilityValue ---

AbilityValue AbilityValue::MakeBool(bool value)
{
    AbilityValue v;
    v.Type = AbilityPinType::Bool;
    v.BoolValue = value;
    return v;
}

AbilityValue AbilityValue::MakeInt(std::int64_t value)
{
    AbilityValue v;
    v.Type = AbilityPinType::Int;
    v.IntValue = value;
    return v;
}

AbilityValue AbilityValue::MakeFloat(double value)
{
    AbilityValue v;
    v.Type = AbilityPinType::Float;
    v.FloatValue = AsFiniteDouble(value);
    return v;
}

AbilityValue AbilityValue::MakeString(std::string value)
{
    AbilityValue v;
    v.Type = AbilityPinType::String;
    v.StringValue = std::move(value);
    return v;
}

AbilityValue AbilityValue::MakeTag(GameplayTag tag)
{
    AbilityValue v;
    v.Type = AbilityPinType::Tag;
    v.TagValue = std::move(tag);
    return v;
}

AbilityValue AbilityValue::MakeEffect(GameplayEffect effect)
{
    AbilityValue v;
    v.Type = AbilityPinType::Effect;
    v.EffectValue = std::move(effect);
    return v;
}

// --- AbilityGraphNode / Asset ---

int AbilityGraphNode::FindPinIndex(std::string_view pinName, PinDirection direction) const
{
    for (std::size_t i = 0; i < Pins.size(); ++i)
    {
        if (Pins[i].Direction == direction && Pins[i].Name == pinName)
            return static_cast<int>(i);
    }
    return -1;
}

AbilityGraphNode& AbilityGraphAsset::AddNode(std::string id, AbilityNodeKind kind, std::string title)
{
    AbilityGraphNode node;
    node.Id = std::move(id);
    node.Kind = kind;
    node.Title = title.empty() ? std::string(AbilityNodeKindLabel(kind)) : std::move(title);
    node.Pins = MakeDefaultPins(kind);
    Nodes.push_back(std::move(node));
    return Nodes.back();
}

void AbilityGraphAsset::AddVariable(std::string name, AbilityValue initialValue)
{
    Variables.push_back({std::move(name), std::move(initialValue)});
}

void AbilityGraphAsset::AddEdge(std::string sourceNodeId,
                                std::string sourcePinName,
                                std::string targetNodeId,
                                std::string targetPinName)
{
    Edges.push_back({std::move(sourceNodeId), std::move(sourcePinName),
                     std::move(targetNodeId), std::move(targetPinName)});
}

AbilityGraphNode* AbilityGraphAsset::FindNode(std::string_view nodeId)
{
    for (AbilityGraphNode& node : Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

const AbilityGraphNode* AbilityGraphAsset::FindNode(std::string_view nodeId) const
{
    for (const AbilityGraphNode& node : Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

// --- CompiledAbilityGraph ---

std::string CompiledAbilityGraph::Summary() const
{
    if (!Success)
    {
        return ContainsCycle
            ? "Compile FAILED: cycle detected (" + std::to_string(Errors.size()) + " error(s))"
            : "Compile FAILED: " + std::to_string(Errors.size()) + " error(s)";
    }
    return "OK | " + std::to_string(Nodes.size()) + " nodes | " +
           std::to_string(InsertedConversions.size()) + " auto-coercion(s) | " +
           std::to_string(Edges.size()) + " edges";
}

// --- CompileAbilityGraph ---

CompiledAbilityGraph CompileAbilityGraph(const AbilityGraphAsset& asset)
{
    CompiledAbilityGraph compiled;
    compiled.GraphId = asset.Id;
    compiled.DisplayName = asset.DisplayName;
    compiled.Variables = asset.Variables;
    compiled.ResolverBindings = asset.ResolverBindings;
    compiled.Nodes = asset.Nodes;

    // Ensure variable nodes mirror their variable's declared pin type so numeric coercions fire accurately.
    std::unordered_map<std::string, std::int32_t> variableIndexMap;
    for (std::size_t i = 0; i < compiled.Variables.size(); ++i)
        variableIndexMap[compiled.Variables[i].Name] = static_cast<std::int32_t>(i);

    std::unordered_map<std::string, std::uint32_t> nodeIndexMap;
    for (std::size_t i = 0; i < compiled.Nodes.size(); ++i)
    {
        AbilityGraphNode& node = compiled.Nodes[i];
        if (node.Pins.empty())
            node.Pins = MakeDefaultPins(node.Kind);

        if (node.Kind == AbilityNodeKind::GetVariable || node.Kind == AbilityNodeKind::SetVariable)
        {
            const auto varIt = variableIndexMap.find(node.Key);
            if (varIt != variableIndexMap.end())
            {
                const AbilityPinType varType = compiled.Variables[static_cast<std::size_t>(varIt->second)].InitialValue.Type;
                for (AbilityGraphPin& pin : node.Pins)
                {
                    if (pin.Name == "Value")
                        pin.Type = varType;
                }
            }
            else
            {
                compiled.Errors.push_back("Node '" + node.Id + "' references unknown variable '" + node.Key + "'");
            }
        }

        if (!nodeIndexMap.emplace(node.Id, static_cast<std::uint32_t>(i)).second)
            compiled.Errors.push_back("Duplicate node ID '" + node.Id + "'");
    }

    // Validate edges and automatically insert numeric conversion nodes where compatible.
    std::uint32_t nextConversionOrdinal = 1;
    for (const AbilityGraphEdge& edge : asset.Edges)
    {
        const auto srcNodeIt = nodeIndexMap.find(edge.SourceNodeId);
        const auto dstNodeIt = nodeIndexMap.find(edge.TargetNodeId);
        if (srcNodeIt == nodeIndexMap.end())
        {
            compiled.Errors.push_back("Edge source node '" + edge.SourceNodeId + "' not found");
            continue;
        }
        if (dstNodeIt == nodeIndexMap.end())
        {
            compiled.Errors.push_back("Edge target node '" + edge.TargetNodeId + "' not found");
            continue;
        }

        const AbilityGraphNode& srcNode = compiled.Nodes[srcNodeIt->second];
        const AbilityGraphNode& dstNode = compiled.Nodes[dstNodeIt->second];
        const int srcPinIdx = srcNode.FindPinIndex(edge.SourcePinName, PinDirection::Output);
        const int dstPinIdx = dstNode.FindPinIndex(edge.TargetPinName, PinDirection::Input);
        if (srcPinIdx < 0)
        {
            compiled.Errors.push_back("Output pin '" + edge.SourcePinName + "' not found on node '" + srcNode.Id + "'");
            continue;
        }
        if (dstPinIdx < 0)
        {
            compiled.Errors.push_back("Input pin '" + edge.TargetPinName + "' not found on node '" + dstNode.Id + "'");
            continue;
        }

        const AbilityPinType srcType = srcNode.Pins[static_cast<std::size_t>(srcPinIdx)].Type;
        const AbilityPinType dstType = dstNode.Pins[static_cast<std::size_t>(dstPinIdx)].Type;
        const PinConversionDecision decision = ClassifyPinConversion(srcType, dstType, asset.FloatConversionMode);
        if (!decision.Compatible)
        {
            compiled.Errors.push_back(
                "Incompatible wire from '" + srcNode.Id + "." + edge.SourcePinName + "' (" +
                AbilityPinTypeLabel(srcType) + ") to '" + dstNode.Id + "." + edge.TargetPinName + "' (" +
                AbilityPinTypeLabel(dstType) + ")");
            continue;
        }

        if (decision.Conversion == NumericConversionKind::None)
        {
            compiled.Edges.push_back(edge);
            continue;
        }

        // Auto-insert conversion node and rewire src -> conv -> dst.
        const AbilityNodeKind convKind = ConversionNodeKindFor(decision.Conversion);
        const std::string convId = "__auto_conv_" + std::to_string(nextConversionOrdinal++);
        AbilityGraphNode convNode;
        convNode.Id = convId;
        convNode.Kind = convKind;
        convNode.Title = AbilityNodeKindLabel(convKind);
        convNode.Pins = MakeDefaultPins(convKind);
        convNode.AutoInsertedConversion = true;

        const std::uint32_t convIndex = static_cast<std::uint32_t>(compiled.Nodes.size());
        compiled.Nodes.push_back(std::move(convNode));
        nodeIndexMap[convId] = convIndex;

        compiled.Edges.push_back({edge.SourceNodeId, edge.SourcePinName, convId, "Value"});
        compiled.Edges.push_back({convId, "Value", edge.TargetNodeId, edge.TargetPinName});

        compiled.InsertedConversions.push_back({
            convId,
            edge,
            srcType,
            dstType,
            decision.Conversion});
        compiled.Warnings.push_back(
            "Inserted " + std::string(NumericConversionLabel(decision.Conversion)) +
            " adapter between '" + edge.SourceNodeId + "." + edge.SourcePinName + "' and '" +
            edge.TargetNodeId + "." + edge.TargetPinName + "'");
    }

    // Build flat node metadata and input pin lookup tables.
    const std::size_t nodeCount = compiled.Nodes.size();
    compiled.NodeMeta.resize(nodeCount);
    std::uint32_t totalInputs = 0;
    std::uint32_t totalOutputs = 0;
    std::uint32_t entryCount = 0;

    for (std::size_t i = 0; i < nodeCount; ++i)
    {
        const AbilityGraphNode& node = compiled.Nodes[i];
        CompiledNodeMeta& meta = compiled.NodeMeta[i];
        meta.InputOffset = totalInputs;
        meta.OutputOffset = totalOutputs;
        for (const AbilityGraphPin& pin : node.Pins)
        {
            if (pin.Direction == PinDirection::Input)
                ++meta.InputCount;
            else
                ++meta.OutputCount;
        }
        totalInputs += meta.InputCount;
        totalOutputs += meta.OutputCount;

        if (node.Kind == AbilityNodeKind::GetVariable || node.Kind == AbilityNodeKind::SetVariable)
        {
            const auto varIt = variableIndexMap.find(node.Key);
            if (varIt != variableIndexMap.end())
                meta.VariableIndex = varIt->second;
        }

        if (node.Kind == AbilityNodeKind::Entry)
        {
            compiled.EntryNodeIndex = static_cast<std::uint32_t>(i);
            ++entryCount;
        }
    }

    compiled.TotalInputSlots = totalInputs;
    compiled.TotalOutputSlots = totalOutputs;
    compiled.InputLinks.assign(totalInputs, CompiledPinLink{});

    // Populate adjacency for Kahn's topological sort and wire compiled execution/data links.
    std::vector<std::vector<std::uint32_t>> adjacency(nodeCount);
    std::vector<std::uint32_t> inDegree(nodeCount, 0);

    for (const AbilityGraphEdge& edge : compiled.Edges)
    {
        const auto srcIt = nodeIndexMap.find(edge.SourceNodeId);
        const auto dstIt = nodeIndexMap.find(edge.TargetNodeId);
        if (srcIt == nodeIndexMap.end() || dstIt == nodeIndexMap.end())
            continue;
        const std::uint32_t srcIdx = srcIt->second;
        const std::uint32_t dstIdx = dstIt->second;

        adjacency[srcIdx].push_back(dstIdx);
        inDegree[dstIdx] += 1;

        const AbilityGraphNode& srcNode = compiled.Nodes[srcIdx];
        const AbilityGraphNode& dstNode = compiled.Nodes[dstIdx];
        const int srcPinFull = srcNode.FindPinIndex(edge.SourcePinName, PinDirection::Output);
        const int dstPinFull = dstNode.FindPinIndex(edge.TargetPinName, PinDirection::Input);
        if (srcPinFull < 0 || dstPinFull < 0)
            continue;

        const AbilityPinType wireType = srcNode.Pins[static_cast<std::size_t>(srcPinFull)].Type;
        if (wireType == AbilityPinType::Exec)
        {
            if (srcNode.Kind == AbilityNodeKind::Branch && edge.SourcePinName == "Else")
                compiled.NodeMeta[srcIdx].ExecElseTarget = dstIdx;
            else
                compiled.NodeMeta[srcIdx].ExecOutTarget = dstIdx;
        }
        else
        {
            const std::uint32_t dstLocal = FindInputLocalIndex(dstNode, edge.TargetPinName);
            const std::uint32_t srcLocal = FindOutputLocalIndex(srcNode, edge.SourcePinName);
            if (dstLocal != CompiledAbilityGraph::kInvalidIndex &&
                srcLocal != CompiledAbilityGraph::kInvalidIndex)
            {
                const std::uint32_t slot = compiled.NodeMeta[dstIdx].InputOffset + dstLocal;
                compiled.InputLinks[slot] = {srcIdx, srcLocal};
            }
        }
    }

    // Kahn's topological sort across combined data and execution edges.
    std::queue<std::uint32_t> ready;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(nodeCount); ++i)
    {
        if (inDegree[i] == 0)
            ready.push(i);
    }

    compiled.ExecutionOrder.reserve(nodeCount);
    while (!ready.empty())
    {
        const std::uint32_t current = ready.front();
        ready.pop();
        compiled.ExecutionOrder.push_back(current);
        for (const std::uint32_t neighbor : adjacency[current])
        {
            if (inDegree[neighbor] > 0)
            {
                inDegree[neighbor] -= 1;
                if (inDegree[neighbor] == 0)
                    ready.push(neighbor);
            }
        }
    }

    if (compiled.ExecutionOrder.size() != nodeCount)
    {
        compiled.ContainsCycle = true;
        std::string cyclicNodes;
        for (std::size_t i = 0; i < nodeCount; ++i)
        {
            if (inDegree[i] > 0)
            {
                if (!cyclicNodes.empty())
                    cyclicNodes += ", ";
                cyclicNodes += compiled.Nodes[i].Id;
            }
        }
        compiled.Errors.push_back("Cycle detected involving node(s): " + cyclicNodes);
    }

    if (entryCount > 1)
        compiled.Errors.push_back("Graph defines multiple Entry nodes (" + std::to_string(entryCount) + ")");
    else if (entryCount == 0)
        compiled.Errors.push_back("Graph is missing an Entry node");

    compiled.Success = compiled.Errors.empty();
    return compiled;
}

// --- AbilityGraphVm ---

void AbilityGraphVm::Bind(const CompiledAbilityGraph& graph)
{
    m_BoundGraph = &graph;
    m_BoundNodeCount = graph.Nodes.size();
    m_BoundOutputCount = graph.TotalOutputSlots;
    m_BoundVariableCount = graph.Variables.size();
    m_OutputSlots.assign(m_BoundOutputCount, AbilityValue{});
    m_NodeEvalStamp.assign(m_BoundNodeCount, 0);
    m_Variables.resize(m_BoundVariableCount);
    m_VariableIndices.clear();
    m_VariableIndices.reserve(m_BoundVariableCount);
    for (std::size_t i = 0; i < m_BoundVariableCount; ++i)
    {
        m_Variables[i] = graph.Variables[i].InitialValue;
        m_VariableIndices[graph.Variables[i].Name] = i;
    }
    m_EvalGeneration = 0;
}

const AbilityValue* AbilityGraphVm::GetVariable(std::string_view name) const
{
    const auto it = m_VariableIndices.find(std::string(name));
    if (it == m_VariableIndices.end() || it->second >= m_Variables.size())
        return nullptr;
    return &m_Variables[it->second];
}

const AbilityValue& AbilityGraphVm::EvaluateDataInput(const CompiledAbilityGraph& graph,
                                                      std::uint32_t nodeIndex,
                                                      std::uint32_t inputLocalIndex,
                                                      const AbilitySystemComponent& asc)
{
    const CompiledNodeMeta& meta = graph.NodeMeta[nodeIndex];
    if (inputLocalIndex >= meta.InputCount)
        return m_DefaultValue;
    const CompiledPinLink link = graph.InputLinks[meta.InputOffset + inputLocalIndex];
    if (!link.IsValid())
        return m_DefaultValue;
    return EvaluateNodeOutput(graph, link.NodeIndex, link.PinIndex, asc);
}

const AbilityValue& AbilityGraphVm::EvaluateNodeOutput(const CompiledAbilityGraph& graph,
                                                       std::uint32_t nodeIndex,
                                                       std::uint32_t outputLocalIndex,
                                                       const AbilitySystemComponent& asc)
{
    const CompiledNodeMeta& meta = graph.NodeMeta[nodeIndex];
    if (outputLocalIndex >= meta.OutputCount)
        return m_DefaultValue;

    if (m_NodeEvalStamp[nodeIndex] == m_EvalGeneration)
        return m_OutputSlots[meta.OutputOffset + outputLocalIndex];

    const AbilityGraphNode& node = graph.Nodes[nodeIndex];
    AbilityValue& out = m_OutputSlots[meta.OutputOffset + outputLocalIndex];

    switch (node.Kind)
    {
    case AbilityNodeKind::ConstBool:
        out = AbilityValue::MakeBool(node.ConstantValue.BoolValue);
        break;
    case AbilityNodeKind::ConstInt:
        out = AbilityValue::MakeInt(node.ConstantValue.IntValue);
        break;
    case AbilityNodeKind::ConstFloat:
        out = AbilityValue::MakeFloat(node.ConstantValue.FloatValue);
        break;
    case AbilityNodeKind::ConstString:
        out = AbilityValue::MakeString(node.ConstantValue.StringValue);
        break;
    case AbilityNodeKind::ConstTag:
        out = AbilityValue::MakeTag(node.ConstantValue.TagValue);
        break;
    case AbilityNodeKind::ConstEffect:
        out = AbilityValue::MakeEffect(node.ConstantValue.EffectValue);
        break;
    case AbilityNodeKind::GetVariable:
        if (meta.VariableIndex >= 0 && static_cast<std::size_t>(meta.VariableIndex) < m_Variables.size())
            out = m_Variables[static_cast<std::size_t>(meta.VariableIndex)];
        else
            out = m_DefaultValue;
        break;
    case AbilityNodeKind::GetAttribute:
        out = AbilityValue::MakeFloat(static_cast<double>(asc.Attributes.GetCurrentValue(node.Key, 0.0f)));
        break;
    case AbilityNodeKind::HasTag:
    {
        const AbilityValue& tagInput = EvaluateDataInput(graph, nodeIndex, 0, asc);
        const GameplayTag query = tagInput.Type == AbilityPinType::Tag ? tagInput.TagValue : GameplayTag(node.Key);
        out = AbilityValue::MakeBool(asc.GetCombinedTags().HasTag(query));
        break;
    }
    case AbilityNodeKind::AddFloat:
    {
        const double a = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 0, asc));
        const double b = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 1, asc));
        out = AbilityValue::MakeFloat(a + b);
        break;
    }
    case AbilityNodeKind::SubtractFloat:
    {
        const double a = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 0, asc));
        const double b = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 1, asc));
        out = AbilityValue::MakeFloat(a - b);
        break;
    }
    case AbilityNodeKind::MultiplyFloat:
    {
        const double a = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 0, asc));
        const double b = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 1, asc));
        out = AbilityValue::MakeFloat(a * b);
        break;
    }
    case AbilityNodeKind::DivideFloat:
    {
        const double a = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 0, asc));
        const double b = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 1, asc));
        out = AbilityValue::MakeFloat(std::abs(b) > 1e-12 ? a / b : 0.0);
        break;
    }
    case AbilityNodeKind::CompareGreaterFloat:
    {
        const double a = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 0, asc));
        const double b = ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 1, asc));
        out = AbilityValue::MakeBool(a > b);
        break;
    }
    case AbilityNodeKind::ConvertIntToFloat:
    {
        const AbilityValue& in = EvaluateDataInput(graph, nodeIndex, 0, asc);
        out = AbilityValue::MakeFloat(static_cast<double>(in.IntValue));
        break;
    }
    case AbilityNodeKind::ConvertBoolToInt:
    {
        const AbilityValue& in = EvaluateDataInput(graph, nodeIndex, 0, asc);
        out = AbilityValue::MakeInt(in.BoolValue ? 1 : 0);
        break;
    }
    case AbilityNodeKind::ConvertBoolToFloat:
    {
        const AbilityValue& in = EvaluateDataInput(graph, nodeIndex, 0, asc);
        out = AbilityValue::MakeFloat(in.BoolValue ? 1.0 : 0.0);
        break;
    }
    case AbilityNodeKind::ConvertFloatToIntTruncate:
    {
        const AbilityValue& in = EvaluateDataInput(graph, nodeIndex, 0, asc);
        out = AbilityValue::MakeInt(static_cast<std::int64_t>(std::trunc(AsFiniteDouble(in.FloatValue))));
        break;
    }
    case AbilityNodeKind::ConvertFloatToIntRound:
    {
        const AbilityValue& in = EvaluateDataInput(graph, nodeIndex, 0, asc);
        out = AbilityValue::MakeInt(static_cast<std::int64_t>(std::llround(AsFiniteDouble(in.FloatValue))));
        break;
    }
    default:
        out = m_DefaultValue;
        break;
    }

    m_NodeEvalStamp[nodeIndex] = m_EvalGeneration;
    return out;
}

void AbilityGraphVm::ExecuteNodeBody(const CompiledAbilityGraph& graph,
                                     std::uint32_t nodeIndex,
                                     AbilitySystemComponent& asc,
                                     std::uint32_t& outNextExecNode,
                                     std::uint32_t& outEffectsApplied)
{
    const AbilityGraphNode& node = graph.Nodes[nodeIndex];
    const CompiledNodeMeta& meta = graph.NodeMeta[nodeIndex];
    outNextExecNode = meta.ExecOutTarget;

    // Input slot 0 on exec nodes is the Exec pin; data inputs begin at local index 1.
    switch (node.Kind)
    {
    case AbilityNodeKind::Entry:
        break;
    case AbilityNodeKind::SetVariable:
        if (meta.VariableIndex >= 0 && static_cast<std::size_t>(meta.VariableIndex) < m_Variables.size())
            m_Variables[static_cast<std::size_t>(meta.VariableIndex)] = EvaluateDataInput(graph, nodeIndex, 1, asc);
        break;
    case AbilityNodeKind::Branch:
    {
        const AbilityValue& condition = EvaluateDataInput(graph, nodeIndex, 1, asc);
        outNextExecNode = condition.BoolValue ? meta.ExecOutTarget : meta.ExecElseTarget;
        break;
    }
    case AbilityNodeKind::ApplyEffect:
    {
        const AbilityValue& effectVal = EvaluateDataInput(graph, nodeIndex, 1, asc);
        GameplayEffect effect = effectVal.Type == AbilityPinType::Effect ? effectVal.EffectValue : node.ConstantValue.EffectValue;
        const CompiledPinLink scaleLink = graph.InputLinks[meta.InputOffset + 2];
        const double scale = scaleLink.IsValid()
            ? AsFiniteDouble(ReadNumericAsDouble(EvaluateDataInput(graph, nodeIndex, 2, asc)), 1.0)
            : 1.0;
        if (std::abs(scale - 1.0) > 1e-9)
        {
            for (AttributeModifier& mod : effect.Modifiers)
            {
                if (mod.Operation == AttributeModifierOp::Add)
                    mod.Magnitude = static_cast<float>(static_cast<double>(mod.Magnitude) * scale);
            }
        }
        if (asc.ApplyGameplayEffect(effect) != 0)
            outEffectsApplied += 1;
        break;
    }
    case AbilityNodeKind::GrantTag:
    {
        const AbilityValue& tagVal = EvaluateDataInput(graph, nodeIndex, 1, asc);
        const GameplayTag tag = tagVal.Type == AbilityPinType::Tag ? tagVal.TagValue : GameplayTag(node.Key);
        if (tag.IsValid())
        {
            asc.OwnedTags.AddTag(tag);
            asc.RecordEvent(AbilityEventKind::TagChanged, tag.GetName(), "Granted by graph node '" + node.Id + "'");
        }
        break;
    }
    case AbilityNodeKind::LogEvent:
    {
        const AbilityValue& msgVal = EvaluateDataInput(graph, nodeIndex, 1, asc);
        const std::string msg = msgVal.Type == AbilityPinType::String ? msgVal.StringValue : node.Key;
        asc.RecordEvent(AbilityEventKind::GraphExecuted, graph.GraphId, msg);
        break;
    }
    default:
        break;
    }
}

AbilityGraphExecResult AbilityGraphVm::Execute(const CompiledAbilityGraph& graph, AbilitySystemComponent& asc)
{
    AbilityGraphExecResult result;
    if (!graph.Success || graph.EntryNodeIndex == CompiledAbilityGraph::kInvalidIndex)
    {
        result.Error = graph.Errors.empty() ? "Graph is not compiled cleanly" : graph.Errors.front();
        return result;
    }

    if (m_BoundGraph != &graph ||
        m_BoundNodeCount != graph.Nodes.size() ||
        m_BoundOutputCount != graph.TotalOutputSlots ||
        m_BoundVariableCount != graph.Variables.size())
    {
        Bind(graph);
    }

    // Reset variables to declared initial values for deterministic repeated runs.
    for (std::size_t i = 0; i < m_BoundVariableCount; ++i)
        m_Variables[i] = graph.Variables[i].InitialValue;

    std::uint32_t current = graph.EntryNodeIndex;
    std::uint32_t steps = 0;
    std::uint32_t effectsApplied = 0;
    while (current != CompiledAbilityGraph::kInvalidIndex)
    {
        if (steps >= kMaxExecSteps)
        {
            result.Succeeded = false;
            result.StepsExecuted = steps;
            result.EffectsApplied = effectsApplied;
            result.Error = "Execution exceeded step budget";
            return result;
        }
        m_EvalGeneration += 1;
        if (m_EvalGeneration == 0)
        {
            std::fill(m_NodeEvalStamp.begin(), m_NodeEvalStamp.end(), 0u);
            m_EvalGeneration = 1;
        }
        std::uint32_t nextExec = CompiledAbilityGraph::kInvalidIndex;
        ExecuteNodeBody(graph, current, asc, nextExec, effectsApplied);
        steps += 1;
        current = nextExec;
    }

    m_LastEffectsApplied = effectsApplied;
    result.Succeeded = true;
    result.StepsExecuted = steps;
    result.EffectsApplied = effectsApplied;
    asc.RecordEvent(AbilityEventKind::GraphExecuted, graph.GraphId,
                    "Executed " + std::to_string(steps) + " step(s), " +
                        std::to_string(effectsApplied) + " effect(s) applied");
    return result;
}

// --- Sample Showcase Graph ---

AbilityGraphAsset BuildSampleFireballAbilityGraph()
{
    AbilityGraphAsset graph;
    graph.Id = "graph.fireball_empower";
    graph.DisplayName = "Empowered Fireball";
    graph.FloatConversionMode = FloatToIntMode::Round;

    graph.AddVariable("StacksApplied", AbilityValue::MakeInt(0));

    graph.AddNode("entry", AbilityNodeKind::Entry, "On Fireball Cast");

    auto& manaAttr = graph.AddNode("get_mana", AbilityNodeKind::GetAttribute, "Get Mana");
    manaAttr.Key = "Mana";

    auto& manaThreshold = graph.AddNode("mana_threshold", AbilityNodeKind::ConstInt, "Threshold (Int)");
    manaThreshold.ConstantValue = AbilityValue::MakeInt(30);

    graph.AddNode("has_mana", AbilityNodeKind::CompareGreaterFloat, "Mana > Threshold");

    auto& bonusFlag = graph.AddNode("bonus_flag", AbilityNodeKind::ConstBool, "Empower Flag (Bool)");
    bonusFlag.ConstantValue = AbilityValue::MakeBool(true);

    auto& baseScale = graph.AddNode("base_scale", AbilityNodeKind::ConstFloat, "Base Scale");
    baseScale.ConstantValue = AbilityValue::MakeFloat(1.5);

    graph.AddNode("scale_sum", AbilityNodeKind::AddFloat, "Effective Scale");

    auto& emberEffect = graph.AddNode("ember_effect", AbilityNodeKind::ConstEffect, "Ember Burst");
    GameplayEffect burst;
    burst.Id = "effect.ember_burst";
    burst.DisplayName = "Ember Burst";
    burst.DurationPolicy = GameplayEffectDurationPolicy::Instant;
    burst.Modifiers.push_back({"Health", AttributeModifierOp::Add, -12.0f, 0});
    emberEffect.ConstantValue = AbilityValue::MakeEffect(burst);

    graph.AddNode("branch", AbilityNodeKind::Branch, "If Empowered");
    graph.AddNode("apply_burst", AbilityNodeKind::ApplyEffect, "Apply Ember Burst");

    auto& recordStacks = graph.AddNode("set_stacks", AbilityNodeKind::SetVariable, "Store Stacks (Int)");
    recordStacks.Key = "StacksApplied";

    auto& msgNode = graph.AddNode("fallback_msg", AbilityNodeKind::ConstString, "Fallback Message");
    msgNode.ConstantValue = AbilityValue::MakeString("Low mana: base cast only");
    graph.AddNode("log_fallback", AbilityNodeKind::LogEvent, "Log Fallback");

    // Deliberately connect Int -> Float, Bool -> Float, and Float -> Int to demonstrate auto-inserted adapters.
    graph.AddEdge("entry", "Exec", "branch", "Exec");
    graph.AddEdge("get_mana", "Value", "has_mana", "A");
    graph.AddEdge("mana_threshold", "Value", "has_mana", "B");     // Auto: Int -> Float
    graph.AddEdge("has_mana", "Result", "branch", "Condition");
    graph.AddEdge("base_scale", "Value", "scale_sum", "A");
    graph.AddEdge("bonus_flag", "Value", "scale_sum", "B");         // Auto: Bool -> Float
    graph.AddEdge("branch", "Then", "apply_burst", "Exec");
    graph.AddEdge("ember_effect", "Value", "apply_burst", "Effect");
    graph.AddEdge("scale_sum", "Result", "apply_burst", "Scale");
    graph.AddEdge("apply_burst", "Exec", "set_stacks", "Exec");
    graph.AddEdge("scale_sum", "Result", "set_stacks", "Value");    // Auto: Float -> Int (Round)
    graph.AddEdge("branch", "Else", "log_fallback", "Exec");
    graph.AddEdge("fallback_msg", "Value", "log_fallback", "Message");

    return graph;
}

} // namespace GameEngine::GameplayAbilities
