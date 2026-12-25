#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace GameEngine::DialogueAndCutscenes
{

enum class DialogueValueType : std::uint8_t
{
    Bool,
    Int,
    Float,
    String
};

struct DialogueValue
{
    std::variant<bool, std::int64_t, double, std::string> Data = false;

    static DialogueValue FromBool(bool value);
    static DialogueValue FromInt(std::int64_t value);
    static DialogueValue FromFloat(double value);
    static DialogueValue FromString(std::string value);

    DialogueValueType GetType() const;
    bool IsBool() const;
    bool IsInt() const;
    bool IsFloat() const;
    bool IsNumber() const;
    bool IsString() const;

    bool AsBool() const;
    std::int64_t AsInt() const;
    double AsFloat() const;
    const std::string& AsString() const;
    std::string ToDisplayString() const;

    bool operator==(const DialogueValue& other) const;
};

using DialogueVariableMap = std::unordered_map<std::string, DialogueValue>;

struct DialogueParseError
{
    int Line = 0;
    std::string Message;
};

struct DialogueExpressionResult
{
    bool Ok = false;
    DialogueValue Value;
    std::string Error;
};

// Parses and evaluates a single standalone expression against `variables`.
// Supports bool/int/float/string literals, identifiers, unary !/-, parentheses,
// &&, ||, ==, !=, <, <=, >, >=, +, -, *, /.
// Never throws exceptions; floating-point parsing uses locale-safe manual/strtod parsing.
DialogueExpressionResult EvaluateDialogueExpression(std::string_view expression,
                                                    const DialogueVariableMap& variables);

struct DialogueChoiceOption
{
    std::size_t AvailableIndex = 0;
    std::string Text;
    std::string TargetNode;
    int LineNumber = 0;
};

struct DialogueLine
{
    std::string NodeName;
    std::string Speaker;
    std::string Text;
    std::string RawText;
    int LineNumber = 0;
};

struct DialogueCommandEvent
{
    std::string Name;
    std::string Payload;
    std::string NodeName;
    int LineNumber = 0;
};

enum class DialogueLogKind : std::uint8_t
{
    EnterNode,
    ShowLine,
    ChoiceSelected,
    SetVariable,
    Command,
    Jump,
    End,
    Error
};

const char* DialogueLogKindLabel(DialogueLogKind kind);

struct DialogueLogEntry
{
    DialogueLogKind Kind = DialogueLogKind::EnterNode;
    std::string NodeName;
    std::string Detail;
    int LineNumber = 0;
};

// Clean-room branching dialogue script parser and runtime virtual machine.
//
// Script syntax (one directive per line):
//   // comment                         (or # comment)
//   === node_name ===                  define a dialogue node label
//   set var = <expr>                   declare or update a variable (global if before first node)
//   cmd <name> [payload]               emit a line command / event
//   if <expr> goto <node_name>         conditional jump
//   goto <node_name>                   unconditional jump
//   * <choice text> [if <expr>] -> <node_name>   conditional or unconditional choice
//   end                                terminate the conversation
//   Speaker: <text>                    spoken line (supports {var} interpolation)
//   <text>                             narration line without speaker prefix
class DialogueVm
{
public:
    using CommandCallback = std::function<void(const DialogueCommandEvent&)>;

    static constexpr int kMaxExpressionDepth = 64;
    static constexpr int kMaxSilentSteps = 256;

    bool LoadScript(std::string_view source, std::vector<DialogueParseError>& outErrors);
    bool IsScriptLoaded() const { return !m_Nodes.empty(); }

    bool Start(std::string_view entryNode = {});
    bool Reset();

    // Advances past the current dialogue line when no choice selection is required.
    // Returns true if the VM progressed to a new line, choice set, or end state.
    bool Advance();

    // Selects one of the currently available choices by index into GetAvailableChoices().
    bool Choose(std::size_t availableChoiceIndex);

    bool IsFinished() const { return m_Finished; }
    bool HasCurrentLine() const { return m_HasCurrentLine; }
    bool HasChoices() const { return !m_AvailableChoices.empty(); }

    const std::string& GetCurrentNode() const { return m_CurrentNodeName; }
    const DialogueLine& GetCurrentLine() const { return m_CurrentLine; }
    const std::vector<DialogueChoiceOption>& GetAvailableChoices() const { return m_AvailableChoices; }

    std::size_t GetVisitCount(std::string_view nodeName) const;
    const std::unordered_map<std::string, std::size_t>& GetAllVisitCounts() const { return m_VisitCounts; }

    const DialogueValue* GetVariable(std::string_view name) const;
    void SetVariable(std::string name, DialogueValue value);
    void RefreshAvailableChoices();
    const DialogueVariableMap& GetVariables() const { return m_Variables; }

    const std::vector<DialogueLogEntry>& GetExecutionLog() const { return m_ExecutionLog; }
    const std::vector<DialogueCommandEvent>& GetCommandLog() const { return m_CommandLog; }
    void SetCommandCallback(CommandCallback callback) { m_CommandCallback = std::move(callback); }

    std::vector<std::string> GetNodeNames() const;

private:
    enum class StatementKind : std::uint8_t
    {
        Line,
        Set,
        Command,
        Jump,
        ConditionalJump,
        Choice,
        End
    };

    struct Statement
    {
        StatementKind Kind = StatementKind::Line;
        int LineNumber = 0;
        std::string Primary;
        std::string Secondary;
        std::string Expression;
    };

    struct Node
    {
        std::string Name;
        int LineNumber = 0;
        std::vector<Statement> Statements;
    };

    void ClearRuntimeState();
    bool EnterNode(std::size_t nodeIndex, bool logJump);
    void PumpStatements();
    void CollectFollowingChoices(std::size_t nodeIndex, std::size_t startIndex);
    std::string InterpolateText(std::string_view raw) const;
    void AppendLog(DialogueLogKind kind, std::string detail, int lineNumber);

    std::vector<Node> m_Nodes;
    std::unordered_map<std::string, std::size_t> m_NodeLookup;
    std::vector<std::pair<std::string, std::string>> m_InitialAssignments;
    std::vector<int> m_InitialAssignmentLines;

    DialogueVariableMap m_Variables;
    std::unordered_map<std::string, std::size_t> m_VisitCounts;
    std::vector<DialogueLogEntry> m_ExecutionLog;
    std::vector<DialogueCommandEvent> m_CommandLog;
    std::vector<DialogueChoiceOption> m_AvailableChoices;
    DialogueLine m_CurrentLine;

    std::size_t m_CurrentNodeIndex = 0;
    std::size_t m_NextStatementIndex = 0;
    std::size_t m_ChoiceBlockStartIndex = 0;
    std::size_t m_ChoiceBlockEndIndex = 0;
    std::string m_CurrentNodeName;
    bool m_HasCurrentLine = false;
    bool m_Finished = true;
    bool m_Started = false;

    CommandCallback m_CommandCallback;
};

} // namespace GameEngine::DialogueAndCutscenes
