#pragma once

#include "GameplayAbilities.h"

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::GameplayAbilities
{

enum class AbilityPinType : std::uint8_t
{
    Exec,
    Bool,
    Int,
    Float,
    String,
    Tag,
    Effect
};

const char* AbilityPinTypeLabel(AbilityPinType type);

enum class PinDirection : std::uint8_t
{
    Input,
    Output
};

enum class FloatToIntMode : std::uint8_t
{
    Truncate,
    Round
};

enum class NumericConversionKind : std::uint8_t
{
    None,
    IntToFloat,
    BoolToInt,
    BoolToFloat,
    FloatToIntTruncate,
    FloatToIntRound
};

const char* NumericConversionLabel(NumericConversionKind kind);

struct PinConversionDecision
{
    bool Compatible = false;
    NumericConversionKind Conversion = NumericConversionKind::None;
};

// Classifies whether a wire from `fromType` to `toType` is exact, requires automatic
// numeric conversion, or is incompatible.
PinConversionDecision ClassifyPinConversion(AbilityPinType fromType,
                                            AbilityPinType toType,
                                            FloatToIntMode floatToIntMode = FloatToIntMode::Truncate);

struct AbilityValue
{
    AbilityPinType Type = AbilityPinType::Bool;
    bool BoolValue = false;
    std::int64_t IntValue = 0;
    double FloatValue = 0.0;
    std::string StringValue;
    GameplayTag TagValue;
    GameplayEffect EffectValue;

    static AbilityValue MakeBool(bool value);
    static AbilityValue MakeInt(std::int64_t value);
    static AbilityValue MakeFloat(double value);
    static AbilityValue MakeString(std::string value);
    static AbilityValue MakeTag(GameplayTag tag);
    static AbilityValue MakeEffect(GameplayEffect effect);
};

enum class AbilityNodeKind : std::uint8_t
{
    Entry,
    ConstBool,
    ConstInt,
    ConstFloat,
    ConstString,
    ConstTag,
    ConstEffect,
    GetVariable,
    SetVariable,
    GetAttribute,
    HasTag,
    AddFloat,
    SubtractFloat,
    MultiplyFloat,
    DivideFloat,
    CompareGreaterFloat,
    Branch,
    ApplyEffect,
    GrantTag,
    LogEvent,
    ConvertIntToFloat,
    ConvertBoolToInt,
    ConvertBoolToFloat,
    ConvertFloatToIntTruncate,
    ConvertFloatToIntRound
};

const char* AbilityNodeKindLabel(AbilityNodeKind kind);
bool IsConversionNodeKind(AbilityNodeKind kind);
AbilityNodeKind ConversionNodeKindFor(NumericConversionKind conversion);

struct AbilityGraphPin
{
    std::string Name;
    AbilityPinType Type = AbilityPinType::Bool;
    PinDirection Direction = PinDirection::Input;
};

struct AbilityGraphVariable
{
    std::string Name;
    AbilityValue InitialValue;
};

struct AbilityGraphNode
{
    std::string Id;
    AbilityNodeKind Kind = AbilityNodeKind::Entry;
    std::string Title;
    std::string Key; // Variable name, attribute name, or tag/message key depending on Kind.
    AbilityValue ConstantValue;
    std::vector<AbilityGraphPin> Pins;
    bool AutoInsertedConversion = false;

    int FindPinIndex(std::string_view pinName, PinDirection direction) const;
};

struct AbilityGraphEdge
{
    std::string SourceNodeId;
    std::string SourcePinName;
    std::string TargetNodeId;
    std::string TargetPinName;
};

// Serialized visual ability graph asset definition.
struct AbilityGraphAsset
{
    std::string Id;
    std::string DisplayName;
    FloatToIntMode FloatConversionMode = FloatToIntMode::Truncate;
    std::vector<AbilityGraphVariable> Variables;
    std::vector<AbilityGraphNode> Nodes;
    std::vector<AbilityGraphEdge> Edges;
    FlatMap<std::string, std::string> ResolverBindings;

    AbilityGraphNode& AddNode(std::string id, AbilityNodeKind kind, std::string title = {});
    void AddVariable(std::string name, AbilityValue initialValue);
    void AddEdge(std::string sourceNodeId,
                 std::string sourcePinName,
                 std::string targetNodeId,
                 std::string targetPinName);
    AbilityGraphNode* FindNode(std::string_view nodeId);
    const AbilityGraphNode* FindNode(std::string_view nodeId) const;
};

struct InsertedConversionInfo
{
    std::string ConversionNodeId;
    AbilityGraphEdge OriginalEdge;
    AbilityPinType SourceType = AbilityPinType::Bool;
    AbilityPinType TargetType = AbilityPinType::Bool;
    NumericConversionKind Kind = NumericConversionKind::None;
};

struct CompiledPinLink
{
    std::uint32_t NodeIndex = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t PinIndex = 0;

    bool IsValid() const { return NodeIndex != std::numeric_limits<std::uint32_t>::max(); }
};

struct CompiledNodeMeta
{
    std::uint32_t InputOffset = 0;
    std::uint32_t InputCount = 0;
    std::uint32_t OutputOffset = 0;
    std::uint32_t OutputCount = 0;
    std::int32_t VariableIndex = -1;
    std::uint32_t ExecOutTarget = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t ExecElseTarget = std::numeric_limits<std::uint32_t>::max();
};

// Compiled immutable representation ready for deterministic VM execution.
struct CompiledAbilityGraph
{
    static constexpr std::uint32_t kInvalidIndex = std::numeric_limits<std::uint32_t>::max();

    bool Success = false;
    bool ContainsCycle = false;
    std::string GraphId;
    std::string DisplayName;
    std::uint32_t EntryNodeIndex = kInvalidIndex;
    std::uint32_t TotalInputSlots = 0;
    std::uint32_t TotalOutputSlots = 0;

    std::vector<AbilityGraphNode> Nodes;
    std::vector<AbilityGraphEdge> Edges;
    std::vector<AbilityGraphVariable> Variables;
    std::vector<std::uint32_t> ExecutionOrder;
    std::vector<InsertedConversionInfo> InsertedConversions;
    std::vector<CompiledNodeMeta> NodeMeta;
    std::vector<CompiledPinLink> InputLinks;
    FlatMap<std::string, std::string> ResolverBindings;

    std::vector<std::string> Errors;
    std::vector<std::string> Warnings;

    std::string Summary() const;
};

// Validates acyclic execution/data order and automatically inserts numeric conversion nodes
// wherever compatible mismatched numeric pins are connected.
CompiledAbilityGraph CompileAbilityGraph(const AbilityGraphAsset& asset);

struct AbilityGraphExecResult
{
    bool Succeeded = false;
    std::uint32_t StepsExecuted = 0;
    std::uint32_t EffectsApplied = 0;
    std::string Error;
};

// Deterministic executor reusing pre-allocated flat slot storage after Bind().
class AbilityGraphVm
{
public:
    static constexpr std::uint32_t kMaxExecSteps = 256;

    void Bind(const CompiledAbilityGraph& graph);
    AbilityGraphExecResult Execute(const CompiledAbilityGraph& graph, AbilitySystemComponent& asc);

    const AbilityValue* GetVariable(std::string_view name) const;
    std::uint32_t GetLastEffectsApplied() const { return m_LastEffectsApplied; }

private:
    const AbilityValue& EvaluateDataInput(const CompiledAbilityGraph& graph,
                                          std::uint32_t nodeIndex,
                                          std::uint32_t inputLocalIndex,
                                          const AbilitySystemComponent& asc);
    const AbilityValue& EvaluateNodeOutput(const CompiledAbilityGraph& graph,
                                           std::uint32_t nodeIndex,
                                           std::uint32_t outputLocalIndex,
                                           const AbilitySystemComponent& asc);
    void ExecuteNodeBody(const CompiledAbilityGraph& graph,
                         std::uint32_t nodeIndex,
                         AbilitySystemComponent& asc,
                         std::uint32_t& outNextExecNode,
                         std::uint32_t& outEffectsApplied);

    const CompiledAbilityGraph* m_BoundGraph = nullptr;
    std::size_t m_BoundNodeCount = 0;
    std::size_t m_BoundOutputCount = 0;
    std::size_t m_BoundVariableCount = 0;
    std::vector<AbilityValue> m_OutputSlots;
    std::vector<std::uint32_t> m_NodeEvalStamp;
    std::vector<AbilityValue> m_Variables;
    std::unordered_map<std::string, std::size_t> m_VariableIndices;
    AbilityValue m_DefaultValue;
    std::uint32_t m_EvalGeneration = 0;
    std::uint32_t m_LastEffectsApplied = 0;
};

// Builds a showcase Fireball visual ability graph exercising automatic numeric coercion
// (Int -> Float, Bool -> Float, Float -> Int) for immediate testing and editor inspection.
AbilityGraphAsset BuildSampleFireballAbilityGraph();

} // namespace GameEngine::GameplayAbilities
