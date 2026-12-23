#include "Graph/GameLogicGraphExecutor.h"

#include "Graph/GameLogicActionCatalog.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace GameEngine
{

namespace
{

using EvalValue = std::variant<std::monostate, bool, int, float, GameLogicVec3, GameLogicEntityId, std::string>;

bool ParseBoolText(std::string_view text)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    return EqualsIgnoreCase(trimmed, "true") || trimmed == "1" || EqualsIgnoreCase(trimmed, "yes") ||
           EqualsIgnoreCase(trimmed, "on");
}

float ParseFloatText(std::string_view text, float fallback = 0.0f)
{
    const std::string trimmed = TrimWhitespace(std::string(text));
    if (trimmed.empty())
        return fallback;
    char* end = nullptr;
    const float value = std::strtof(trimmed.c_str(), &end);
    return (end && *end == '\0') ? value : fallback;
}

int ParseIntText(std::string_view text, int fallback = 0)
{
    const std::string trimmed = TrimWhitespace(std::string(text));
    if (trimmed.empty())
        return fallback;
    char* end = nullptr;
    const long value = std::strtol(trimmed.c_str(), &end, 10);
    if (end && *end == '\0')
        return static_cast<int>(value);
    return static_cast<int>(ParseFloatText(trimmed, static_cast<float>(fallback)));
}

GameLogicVec3 ParseVec3Text(std::string_view text, GameLogicVec3 fallback = {})
{
    std::string normalized(text);
    for (char& c : normalized)
    {
        if (c == ',' || c == ';' || c == '(' || c == ')')
            c = ' ';
    }
    std::istringstream in(normalized);
    float x = fallback.X;
    float y = fallback.Y;
    float z = fallback.Z;
    if (!(in >> x))
        return fallback;
    (void)(in >> y);
    (void)(in >> z);
    return {x, y, z};
}

std::string FormatFloatCompact(float value)
{
    std::ostringstream out;
    out << std::setprecision(6) << value;
    return out.str();
}

std::string FormatVec3Compact(GameLogicVec3 v)
{
    std::ostringstream out;
    out << std::setprecision(6) << v.X << ", " << v.Y << ", " << v.Z;
    return out.str();
}

bool ToBool(const EvalValue& value)
{
    if (const auto* b = std::get_if<bool>(&value))
        return *b;
    if (const auto* i = std::get_if<int>(&value))
        return *i != 0;
    if (const auto* f = std::get_if<float>(&value))
        return *f != 0.0f;
    if (const auto* e = std::get_if<GameLogicEntityId>(&value))
        return *e != 0;
    if (const auto* s = std::get_if<std::string>(&value))
        return ParseBoolText(*s);
    return false;
}

float ToFloat(const EvalValue& value)
{
    if (const auto* f = std::get_if<float>(&value))
        return *f;
    if (const auto* i = std::get_if<int>(&value))
        return static_cast<float>(*i);
    if (const auto* b = std::get_if<bool>(&value))
        return *b ? 1.0f : 0.0f;
    if (const auto* s = std::get_if<std::string>(&value))
        return ParseFloatText(*s, 0.0f);
    return 0.0f;
}

int ToInt(const EvalValue& value)
{
    if (const auto* i = std::get_if<int>(&value))
        return *i;
    if (const auto* f = std::get_if<float>(&value))
        return static_cast<int>(*f);
    if (const auto* b = std::get_if<bool>(&value))
        return *b ? 1 : 0;
    if (const auto* s = std::get_if<std::string>(&value))
        return ParseIntText(*s, 0);
    return 0;
}

GameLogicVec3 ToVec3(const EvalValue& value)
{
    if (const auto* v = std::get_if<GameLogicVec3>(&value))
        return *v;
    if (const auto* s = std::get_if<std::string>(&value))
        return ParseVec3Text(*s);
    if (const auto* f = std::get_if<float>(&value))
        return {*f, *f, *f};
    return {};
}

std::string ToString(const EvalValue& value)
{
    if (const auto* s = std::get_if<std::string>(&value))
        return *s;
    if (const auto* b = std::get_if<bool>(&value))
        return *b ? "true" : "false";
    if (const auto* i = std::get_if<int>(&value))
        return std::to_string(*i);
    if (const auto* f = std::get_if<float>(&value))
        return FormatFloatCompact(*f);
    if (const auto* v = std::get_if<GameLogicVec3>(&value))
        return FormatVec3Compact(*v);
    if (const auto* e = std::get_if<GameLogicEntityId>(&value))
        return std::to_string(*e);
    return {};
}

class RuntimeEvaluator
{
public:
    RuntimeEvaluator(const Graph::Model& model, GameLogicRuntimeContext& ctx, GameLogicExecutionTrace* trace,
                     int& sharedSteps, int depth = 0)
        : m_Model(model), m_Ctx(ctx), m_Trace(trace), m_StepsExecuted(sharedSteps), m_Depth(depth)
    {
        for (const Graph::Edge& link : model.Links)
        {
            m_IncomingByTarget[link.TargetNodeId + "\x1f" + link.TargetPortId] = &link;
            m_OutgoingBySource[link.SourceNodeId + "\x1f" + link.SourcePortId].push_back(&link);
        }
    }

    bool Run()
    {
        const Graph::Node* entry = nullptr;
        for (const Graph::Node& node : m_Model.Nodes)
        {
            if (node.TypeId == "Entry")
            {
                entry = &node;
                break;
            }
        }
        if (!entry)
            return false;

        RecordNode(entry->Id);
        FollowOutput(*entry, "out");
        return true;
    }

private:
    void RecordNode(const std::string& nodeId)
    {
        if (!m_Trace)
            return;
        m_Trace->ExecutedNodeIds.push_back(nodeId);
    }

    void RecordLink(const std::string& linkId)
    {
        if (!m_Trace || linkId.empty())
            return;
        m_Trace->ExecutedLinkIds.push_back(linkId);
    }

    const Graph::Edge* IncomingLink(const Graph::Node& node, std::string_view portId) const
    {
        const auto it = m_IncomingByTarget.find(node.Id + "\x1f" + std::string(portId));
        return it == m_IncomingByTarget.end() ? nullptr : it->second;
    }

    const std::vector<const Graph::Edge*>* OutgoingLinks(const Graph::Node& node, std::string_view portId) const
    {
        const auto it = m_OutgoingBySource.find(node.Id + "\x1f" + std::string(portId));
        return it == m_OutgoingBySource.end() ? nullptr : &it->second;
    }

    std::string Param(const Graph::Node& node, const std::string& key, const std::string& fallback = {}) const
    {
        if (const auto it = node.Parameters.find(key); it != node.Parameters.end())
            return it->second.ToString();
        if (const GameLogicActionSpec* spec = FindGameLogicActionSpec(node.TypeId))
        {
            for (const GameLogicActionParameter& param : spec->Parameters)
            {
                if (param.Id == key)
                    return param.DefaultValue;
            }
        }
        return fallback;
    }

    EvalValue EvalInput(const Graph::Node& node, const std::string& portId, const std::string& type,
                        const std::string& fallbackKey = {})
    {
        if (const Graph::Edge* link = IncomingLink(node, portId))
        {
            if (const Graph::Node* source = m_Model.FindNode(link->SourceNodeId))
                return EvalOutput(*source, link->SourcePortId, type);
        }
        const std::string raw = Param(node, fallbackKey.empty() ? portId : fallbackKey);
        if (type == "bool")
            return ParseBoolText(raw);
        if (type == "float")
            return ParseFloatText(raw, 0.0f);
        if (type == "int")
            return ParseIntText(raw, 0);
        if (type == "float3")
            return ParseVec3Text(raw);
        if (type == "entity")
        {
            if (TrimWhitespaceView(raw).empty() || raw == "self")
                return m_Ctx.Self();
            return m_Ctx.FindEntityByName(raw);
        }
        return raw;
    }

    GameLogicEntityId EvalEntity(const Graph::Node& node, const std::string& portId)
    {
        const EvalValue val = EvalInput(node, portId, "entity", portId);
        if (const auto* id = std::get_if<GameLogicEntityId>(&val))
            return *id;
        if (const auto* s = std::get_if<std::string>(&val))
        {
            if (TrimWhitespaceView(*s).empty() || *s == "self")
                return m_Ctx.Self();
            return m_Ctx.FindEntityByName(*s);
        }
        return 0;
    }

    EvalValue EvalOutput(const Graph::Node& source, const std::string& portId, const std::string& expectedType)
    {
        // GetVariable adapts to the requested target type, so cache with target type for that node.
        const std::string key = source.Id + "\x1f" + portId +
                                (source.TypeId == "GetVariable" ? ("\x1f" + expectedType) : std::string{});
        if (const auto cached = m_ValueCache.find(key); cached != m_ValueCache.end())
            return cached->second;

        if (!m_ActiveValueEval.insert(key).second)
            return {};

        EvalValue result = ComputeOutput(source, portId, expectedType);
        m_ActiveValueEval.erase(key);
        m_ValueCache.emplace(key, result);
        return result;
    }

    EvalValue ComputeOutput(const Graph::Node& source, const std::string& portId, const std::string& expectedType)
    {
        if (source.TypeId == "GetVariable")
        {
            const std::string name = Param(source, "variableName", "value");
            if (expectedType == "bool")
                return m_Ctx.GetBoolVariable(name);
            if (expectedType == "float")
                return m_Ctx.GetFloatVariable(name);
            if (expectedType == "int")
                return static_cast<int>(m_Ctx.GetFloatVariable(name));
            if (expectedType == "float3")
                return m_Ctx.GetVector3Variable(name);
            return m_Ctx.GetStringVariable(name);
        }
        if (source.TypeId == "FindEntityByName")
            return m_Ctx.FindEntityByName(ToString(EvalInput(source, "name", "string", "name")));
        if (source.TypeId == "GetPosition")
            return m_Ctx.GetPosition(EvalEntity(source, "entity"));
        if (source.TypeId == "GetInputAction")
            return m_Ctx.GetInputAction(ToString(EvalInput(source, "action", "string", "action")));
        if (source.TypeId == "GetInputAxis")
            return m_Ctx.GetInputAxis(ToString(EvalInput(source, "axis", "string", "axis")));
        if (source.TypeId == "GetPointerWorldPos")
        {
            const GameLogicPointerState state = m_Ctx.GetPointerWorldPos(
                Param(source, "planeAxis", "XY"),
                ToFloat(EvalInput(source, "planeOffset", "float", "planeOffset")));
            if (portId == "leftClick")
                return state.LeftClick;
            if (portId == "rightClick")
                return state.RightClick;
            if (portId == "leftDown")
                return state.LeftDown;
            if (portId == "rightDown")
                return state.RightDown;
            if (portId == "leftRelease")
                return state.LeftRelease;
            return state.WorldPosition;
        }
        if (source.TypeId == "IsKeyPressed")
            return m_Ctx.IsKeyPressed(ToString(EvalInput(source, "key", "string", "key")),
                                      Param(source, "mode", "pressed"));
        if (source.TypeId == "GetGamepadAxis")
            return m_Ctx.GetGamepadAxis(ToInt(EvalInput(source, "gamepad", "int", "gamepad")),
                                        Param(source, "axis", "LeftX"));
        if (source.TypeId == "IsGamepadButton")
            return m_Ctx.IsGamepadButtonPressed(ToInt(EvalInput(source, "gamepad", "int", "gamepad")),
                                                Param(source, "button", "A"),
                                                Param(source, "mode", "pressed"));
        if (source.TypeId == "BoolOperator")
            return m_Ctx.BoolOperator(ToBool(EvalInput(source, "a", "bool", "a")),
                                      ToBool(EvalInput(source, "b", "bool", "b")),
                                      Param(source, "operation", "and"));
        if (source.TypeId == "BoolNot")
            return m_Ctx.BoolNot(ToBool(EvalInput(source, "value", "bool", "value")));
        if (source.TypeId == "FloatOperator")
            return m_Ctx.FloatOperator(ToFloat(EvalInput(source, "a", "float", "a")),
                                       ToFloat(EvalInput(source, "b", "float", "b")),
                                       Param(source, "operation", "add"));
        if (source.TypeId == "FloatClamp")
            return m_Ctx.FloatClamp(ToFloat(EvalInput(source, "value", "float", "value")),
                                    ToFloat(EvalInput(source, "min", "float", "min")),
                                    ToFloat(EvalInput(source, "max", "float", "max")));
        if (source.TypeId == "FloatLerp")
            return m_Ctx.FloatLerp(ToFloat(EvalInput(source, "a", "float", "a")),
                                   ToFloat(EvalInput(source, "b", "float", "b")),
                                   ToFloat(EvalInput(source, "t", "float", "t")));
        if (source.TypeId == "FloatAbs")
            return m_Ctx.FloatAbs(ToFloat(EvalInput(source, "value", "float", "value")));
        if (source.TypeId == "FloatRound")
            return m_Ctx.FloatRound(ToFloat(EvalInput(source, "value", "float", "value")));
        if (source.TypeId == "FloatSign")
            return m_Ctx.FloatSign(ToFloat(EvalInput(source, "value", "float", "value")));
        if (source.TypeId == "RandomFloat")
            return m_Ctx.RandomFloat(ToFloat(EvalInput(source, "min", "float", "min")),
                                     ToFloat(EvalInput(source, "max", "float", "max")));
        if (source.TypeId == "IntOperator")
            return m_Ctx.IntOperator(ToInt(EvalInput(source, "a", "int", "a")),
                                     ToInt(EvalInput(source, "b", "int", "b")),
                                     Param(source, "operation", "add"));
        if (source.TypeId == "RandomInt")
            return m_Ctx.RandomInt(ToInt(EvalInput(source, "min", "int", "min")),
                                   ToInt(EvalInput(source, "max", "int", "max")));
        if (source.TypeId == "MakeVector3")
            return m_Ctx.MakeVector3(ToFloat(EvalInput(source, "x", "float", "x")),
                                     ToFloat(EvalInput(source, "y", "float", "y")),
                                     ToFloat(EvalInput(source, "z", "float", "z")));
        if (source.TypeId == "GetVector3XYZ")
        {
            const GameLogicVec3 v = ToVec3(EvalInput(source, "vector", "float3", "vector"));
            if (portId == "x")
                return v.X;
            if (portId == "y")
                return v.Y;
            return v.Z;
        }
        if (source.TypeId == "Vector3Operator")
            return m_Ctx.Vector3Operator(ToVec3(EvalInput(source, "a", "float3", "a")),
                                         ToVec3(EvalInput(source, "b", "float3", "b")),
                                         Param(source, "operation", "add"));
        if (source.TypeId == "Vector3Scale")
            return m_Ctx.Vector3Scale(ToVec3(EvalInput(source, "vector", "float3", "vector")),
                                      ToFloat(EvalInput(source, "scale", "float", "scale")));
        if (source.TypeId == "Vector3Normalize")
            return m_Ctx.Vector3Normalize(ToVec3(EvalInput(source, "vector", "float3", "vector")));
        if (source.TypeId == "Vector3Magnitude")
            return m_Ctx.Vector3Magnitude(ToVec3(EvalInput(source, "vector", "float3", "vector")));
        if (source.TypeId == "Vector3Distance")
            return m_Ctx.Vector3Distance(ToVec3(EvalInput(source, "a", "float3", "a")),
                                         ToVec3(EvalInput(source, "b", "float3", "b")));
        if (source.TypeId == "Vector3Dot")
            return m_Ctx.Vector3Dot(ToVec3(EvalInput(source, "a", "float3", "a")),
                                    ToVec3(EvalInput(source, "b", "float3", "b")));
        if (source.TypeId == "Vector3Cross")
            return m_Ctx.Vector3Cross(ToVec3(EvalInput(source, "a", "float3", "a")),
                                      ToVec3(EvalInput(source, "b", "float3", "b")));
        if (source.TypeId == "Vector3Lerp")
            return m_Ctx.Vector3Lerp(ToVec3(EvalInput(source, "a", "float3", "a")),
                                     ToVec3(EvalInput(source, "b", "float3", "b")),
                                     ToFloat(EvalInput(source, "t", "float", "t")));
        if (source.TypeId == "GetTime")
            return m_Ctx.GetTime();
        if (source.TypeId == "GetDeltaTime")
            return m_Ctx.GetDeltaTime();
        if (source.TypeId == "WasUIButtonClicked")
            return m_Ctx.WasUIButtonClicked(ToString(EvalInput(source, "element", "string", "element")));
        if (source.TypeId == "FormatText")
            return m_Ctx.FormatText(ToString(EvalInput(source, "prefix", "string", "prefix")),
                                    ToFloat(EvalInput(source, "value", "float", "value")),
                                    ToString(EvalInput(source, "suffix", "string", "suffix")),
                                    ToInt(EvalInput(source, "decimals", "int", "decimals")));
        return Param(source, portId);
    }

    void FollowOutput(const Graph::Node& node, std::string_view portId)
    {
        if (m_Finished || m_StepLimitReached)
            return;
        const auto* links = OutgoingLinks(node, portId);
        if (!links)
            return;
        for (const Graph::Edge* link : *links)
        {
            if (m_Finished || m_StepLimitReached)
                return;
            if (const Graph::Node* target = m_Model.FindNode(link->TargetNodeId))
            {
                RecordLink(link->Id);
                ExecuteFlowNode(*target);
            }
        }
    }

    void ExecuteSequence(const Graph::Node& node)
    {
        constexpr std::string_view kPrefix = "out";
        std::vector<std::pair<int, std::string>> outputs;
        for (const Graph::Port& port : node.Ports)
        {
            if (port.Direction != Graph::PortDirection::Out || !port.Id.starts_with(kPrefix))
                continue;
            const std::string suffix = port.Id.substr(kPrefix.size());
            if (suffix.empty() || !std::ranges::all_of(suffix, IsAsciiDigit))
                continue;
            outputs.emplace_back(std::atoi(suffix.c_str()), port.Id);
        }
        std::ranges::sort(outputs);
        for (const auto& [_, portId] : outputs)
        {
            if (m_Finished || m_StepLimitReached)
                return;
            FollowOutput(node, portId);
        }
    }

    void ExecuteFlowNode(const Graph::Node& node)
    {
        if (m_StepsExecuted >= GameLogicGraphExecutor::kMaxFlowSteps)
        {
            m_StepLimitReached = true;
            if (m_Trace)
                m_Trace->StepLimitReached = true;
            return;
        }
        ++m_StepsExecuted;
        if (m_Trace)
            m_Trace->StepsExecuted = m_StepsExecuted;
        RecordNode(node.Id);

        const std::string& type = node.TypeId;
        if (type == "Sequence")
        {
            ExecuteSequence(node);
            return;
        }
        if (type == "Branch")
        {
            const bool cond = ToBool(EvalInput(node, "condition", "bool", "condition"));
            FollowOutput(node, cond ? "true" : "false");
            return;
        }
        if (type == "CompareFloat")
        {
            const bool pass = m_Ctx.CompareFloat(ToFloat(EvalInput(node, "a", "float", "a")),
                                                 ToFloat(EvalInput(node, "b", "float", "b")),
                                                 Param(node, "comparison", "greater"));
            FollowOutput(node, pass ? "true" : "false");
            return;
        }
        if (type == "CompareBool")
        {
            const bool expected = ParseBoolText(Param(node, "expected", "true"));
            const bool pass = ToBool(EvalInput(node, "value", "bool", "value")) == expected;
            FollowOutput(node, pass ? "true" : "false");
            return;
        }
        if (type == "CompareInt")
        {
            const bool pass = m_Ctx.CompareInt(ToInt(EvalInput(node, "a", "int", "a")),
                                               ToInt(EvalInput(node, "b", "int", "b")),
                                               Param(node, "comparison", "equal"));
            FollowOutput(node, pass ? "true" : "false");
            return;
        }
        if (type == "Raycast")
        {
            const bool hit = m_Ctx.Raycast(ToVec3(EvalInput(node, "origin", "float3", "origin")),
                                           ToVec3(EvalInput(node, "direction", "float3", "direction")),
                                           ToFloat(EvalInput(node, "distance", "float", "distance")));
            FollowOutput(node, hit ? "hit" : "miss");
            return;
        }
        if (type == "CollisionEvent")
        {
            const bool hit = m_Ctx.CollisionEvent(EvalEntity(node, "entity"),
                                                  Param(node, "phase", "enter"),
                                                  ToString(EvalInput(node, "tag", "string", "tag")));
            FollowOutput(node, hit ? "hit" : "miss");
            return;
        }
        if (type == "TriggerEvent")
        {
            const bool entered = m_Ctx.TriggerEvent(EvalEntity(node, "entity"),
                                                    Param(node, "phase", "enter"),
                                                    ToString(EvalInput(node, "tag", "string", "tag")));
            FollowOutput(node, entered ? "entered" : "miss");
            return;
        }
        if (type == "MoveToward")
        {
            const bool arrived = m_Ctx.MoveToward(EvalEntity(node, "entity"),
                                                  ToVec3(EvalInput(node, "target", "float3", "target")),
                                                  ToFloat(EvalInput(node, "speed", "float", "speed")),
                                                  ToFloat(EvalInput(node, "arrivalRadius", "float", "arrivalRadius")));
            FollowOutput(node, arrived ? "arrived" : "moving");
            return;
        }
        if (type == "Finish")
        {
            m_Finished = true;
            return;
        }
        if (type == "Group")
        {
            if (m_Depth < 8)
            {
                if (const auto extIt = node.Extensions.find("subgraph"); extIt != node.Extensions.end())
                {
                    if (const std::string* json = extIt->second.TryString(); json && !json->empty())
                    {
                        Graph::Model subModel;
                        if (Graph::FromJson(*json, subModel) && subModel.KindId == Graph::kKindIdGameLogic)
                        {
                            RuntimeEvaluator subEval(subModel, m_Ctx, m_Trace, m_StepsExecuted, m_Depth + 1);
                            (void)subEval.Run();
                            if (subEval.m_StepLimitReached)
                                m_StepLimitReached = true;
                            m_ValueCache.clear();
                        }
                    }
                }
            }
            FollowOutput(node, "out");
            return;
        }
        if (type == "State" || type == "AnyState" || type == "Transition")
            return;

        ExecuteAction(node);
        FollowOutput(node, "out");
    }

    void ExecuteAction(const Graph::Node& node)
    {
        const std::string& type = node.TypeId;
        if (type == "Delay")
            m_Ctx.Delay(ToFloat(EvalInput(node, "seconds", "float", "seconds")));
        else if (type == "SendEvent")
            m_Ctx.SendEvent(ToString(EvalInput(node, "eventName", "string", "eventName")));
        else if (type == "SetVariable")
        {
            const std::string varName = Param(node, "variableName", "value");
            std::string valueType = "string";
            if (const Graph::Edge* link = IncomingLink(node, "value"))
            {
                if (const Graph::Node* source = m_Model.FindNode(link->SourceNodeId))
                {
                    for (const Graph::Port& p : source->Ports)
                    {
                        if (p.Id == link->SourcePortId && p.Direction == Graph::PortDirection::Out)
                        {
                            valueType = p.DataType;
                            break;
                        }
                    }
                }
            }
            const EvalValue val = EvalInput(node, "value", valueType, "value");
            if (valueType == "float3")
                m_Ctx.SetVector3Variable(varName, ToVec3(val));
            else
                m_Ctx.SetVariable(varName, ToString(val));
            // Subsequent flow steps in the same frame must observe the updated variable
            // and any expressions derived from it (e.g. health bars updated after damage).
            m_ValueCache.clear();
        }
        else if (type == "PlaySound")
            m_Ctx.PlaySound(ToString(EvalInput(node, "clipGuid", "string", "clipGuid")),
                            ToFloat(EvalInput(node, "volume", "float", "volume")),
                            ToFloat(EvalInput(node, "pitch", "float", "pitch")),
                            ToBool(EvalInput(node, "loop", "bool", "loop")),
                            ToBool(EvalInput(node, "spatialized", "bool", "spatialized")),
                            ToVec3(EvalInput(node, "position", "float3", "position")),
                            ParseIntText(Param(node, "worldId", "0"), 0),
                            ParseIntText(Param(node, "bus", "2"), 2));
        else if (type == "StopAllSounds")
            m_Ctx.StopAllSounds();
        else if (type == "SetBusVolume")
            m_Ctx.SetBusVolume(ToInt(EvalInput(node, "bus", "int", "bus")),
                               ToFloat(EvalInput(node, "volume", "float", "volume")));
        else if (type == "CreateEntity")
            (void)m_Ctx.CreateEntity(ToString(EvalInput(node, "name", "string", "name")));
        else if (type == "SpawnPrefab")
            (void)m_Ctx.SpawnPrefab(ToString(EvalInput(node, "prefab", "string", "prefab")),
                                    ToVec3(EvalInput(node, "position", "float3", "position")),
                                    ToVec3(EvalInput(node, "rotation", "float3", "rotation")));
        else if (type == "DestroyEntity")
            m_Ctx.DestroyEntity(EvalEntity(node, "entity"));
        else if (type == "SetEntityEnabled")
            m_Ctx.SetEntityEnabled(EvalEntity(node, "entity"), ToBool(EvalInput(node, "enabled", "bool", "enabled")));
        else if (type == "SetPosition")
            m_Ctx.SetPosition(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "position", "float3", "position")));
        else if (type == "Translate")
            m_Ctx.Translate(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "delta", "float3", "delta")));
        else if (type == "SetScale")
            m_Ctx.SetScale(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "scale", "float3", "scale")));
        else if (type == "SetSpriteTint")
            m_Ctx.SetSpriteTint(EvalEntity(node, "entity"),
                                ToVec3(EvalInput(node, "color", "float3", "color")),
                                ToFloat(EvalInput(node, "alpha", "float", "alpha")));
        else if (type == "SetSpriteFlip")
            m_Ctx.SetSpriteFlip(EvalEntity(node, "entity"),
                                ToBool(EvalInput(node, "flipX", "bool", "flipX")),
                                ToBool(EvalInput(node, "flipY", "bool", "flipY")));
        else if (type == "Rotate")
            m_Ctx.Rotate(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "euler", "float3", "euler")));
        else if (type == "LookAt")
            m_Ctx.LookAt(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "target", "float3", "target")));
        else if (type == "AddForce")
            m_Ctx.AddForce(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "force", "float3", "force")));
        else if (type == "SetVelocity")
            m_Ctx.SetVelocity(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "velocity", "float3", "velocity")));
        else if (type == "LoadScene")
            m_Ctx.LoadScene(ToString(EvalInput(node, "scene", "string", "scene")));
        else if (type == "ReloadScene")
            m_Ctx.ReloadScene();
        else if (type == "SetTimeScale")
            m_Ctx.SetTimeScale(ToFloat(EvalInput(node, "scale", "float", "scale")));
        else if (type == "QuitApplication")
            m_Ctx.QuitApplication();
        else if (type == "SetSkyTimeOfDay")
            m_Ctx.SetSkyTimeOfDay(ToFloat(EvalInput(node, "hours", "float", "hours")),
                                  ToBool(EvalInput(node, "animate", "bool", "animate")),
                                  ToFloat(EvalInput(node, "cycleSeconds", "float", "cycleSeconds")));
        else if (type == "ShowPanel")
            m_Ctx.ShowPanel(ToString(EvalInput(node, "panel", "string", "panel")));
        else if (type == "HidePanel")
            m_Ctx.HidePanel(ToString(EvalInput(node, "panel", "string", "panel")));
        else if (type == "SetText")
            m_Ctx.SetText(ToString(EvalInput(node, "element", "string", "element")),
                          ToString(EvalInput(node, "text", "string", "text")));
        else if (type == "SetProgress")
            m_Ctx.SetProgress(ToString(EvalInput(node, "element", "string", "element")),
                              ToFloat(EvalInput(node, "value", "float", "value")));
        else if (type == "SetElementClass")
            m_Ctx.SetElementClass(ToString(EvalInput(node, "element", "string", "element")),
                                  ToString(EvalInput(node, "className", "string", "className")),
                                  ToBool(EvalInput(node, "enabled", "bool", "enabled")));
        else if (type == "SetLightIntensity")
            m_Ctx.SetLightIntensity(EvalEntity(node, "entity"),
                                    ToFloat(EvalInput(node, "intensity", "float", "intensity")));
        else if (type == "SetCameraActive")
            m_Ctx.SetCameraActive(EvalEntity(node, "entity"),
                                  ToBool(EvalInput(node, "active", "bool", "active")));
        else if (type == "ThirdPersonCameraFollow")
            m_Ctx.ThirdPersonCameraFollow(
                EvalEntity(node, "camera"), EvalEntity(node, "target"),
                ToVec3(EvalInput(node, "offset", "float3", "offset")),
                ToVec3(EvalInput(node, "lookOffset", "float3", "lookOffset")),
                ToFloat(EvalInput(node, "positionSmoothing", "float", "positionSmoothing")),
                ToFloat(EvalInput(node, "rotationSmoothing", "float", "rotationSmoothing")));
        else if (type == "MoveTo")
            m_Ctx.MoveTo(EvalEntity(node, "entity"), ToVec3(EvalInput(node, "target", "float3", "target")));
        else if (type == "StopMove")
            m_Ctx.StopMove(EvalEntity(node, "entity"));
        else if (type == "Log")
            m_Ctx.Log(ToString(EvalInput(node, "message", "string", "message")));
        else if (type == "DrawDebugLine")
            m_Ctx.DrawDebugLine(ToVec3(EvalInput(node, "from", "float3", "from")),
                                ToVec3(EvalInput(node, "to", "float3", "to")),
                                ParseFloatText(Param(node, "duration", "0"), 0.0f));
        else
            m_Ctx.TraceAction(type);
    }

    const Graph::Model& m_Model;
    GameLogicRuntimeContext& m_Ctx;
    GameLogicExecutionTrace* m_Trace = nullptr;
    std::unordered_map<std::string, const Graph::Edge*> m_IncomingByTarget;
    std::unordered_map<std::string, std::vector<const Graph::Edge*>> m_OutgoingBySource;
    std::unordered_map<std::string, EvalValue> m_ValueCache;
    std::unordered_set<std::string> m_ActiveValueEval;
    int& m_StepsExecuted;
    int m_Depth = 0;
    bool m_Finished = false;
    bool m_StepLimitReached = false;
};

} // namespace

bool GameLogicGraphExecutor::Execute(const Graph::Model& model,
                                     GameLogicRuntimeContext& ctx,
                                     GameLogicExecutionTrace* outTrace) const
{
    if (outTrace)
        *outTrace = {};
    if (model.KindId != Graph::kKindIdGameLogic)
        return false;

    int stepsExecuted = 0;
    RuntimeEvaluator evaluator(model, ctx, outTrace, stepsExecuted, 0);
    return evaluator.Run();
}

} // namespace GameEngine
