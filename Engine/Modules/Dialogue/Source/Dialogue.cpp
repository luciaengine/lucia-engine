// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Dialogue graph, expression evaluator, variable store, and runner adapted in design
// from Arakuma-Studio/JasperEngine engine/core/dialogue.

#include "Dialogue/Dialogue.h"

#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cmath>

namespace GameEngine::Dialogue
{
namespace
{

bool ValueToBool(const DialogueValue& v)
{
    if (std::holds_alternative<bool>(v))
        return std::get<bool>(v);
    if (std::holds_alternative<int64>(v))
        return std::get<int64>(v) != 0;
    if (std::holds_alternative<float64>(v))
        return std::get<float64>(v) != 0.0;
    if (std::holds_alternative<std::string>(v))
        return !std::get<std::string>(v).empty();
    return false;
}

float64 ValueToNumber(const DialogueValue& v)
{
    if (std::holds_alternative<float64>(v))
        return std::get<float64>(v);
    if (std::holds_alternative<int64>(v))
        return static_cast<float64>(std::get<int64>(v));
    if (std::holds_alternative<bool>(v))
        return std::get<bool>(v) ? 1.0 : 0.0;
    return 0.0;
}

bool ValuesEqual(const DialogueValue& a, const DialogueValue& b)
{
    if (std::holds_alternative<std::string>(a) || std::holds_alternative<std::string>(b))
    {
        if (std::holds_alternative<std::string>(a) && std::holds_alternative<std::string>(b))
            return std::get<std::string>(a) == std::get<std::string>(b);
        return false;
    }
    if (std::holds_alternative<std::monostate>(a) && std::holds_alternative<std::monostate>(b))
        return true;
    return std::fabs(ValueToNumber(a) - ValueToNumber(b)) < 1e-9;
}

class ExprParser
{
  public:
    ExprParser(std::string_view src, const DialogueVariables& vars)
        : m_Src(src), m_Vars(vars) {}

    bool Parse(DialogueValue& out, std::string* outError)
    {
        out = ParseOr();
        SkipWs();
        if (!m_Error.empty())
        {
            if (outError)
                *outError = m_Error;
            return false;
        }
        if (m_Pos < m_Src.size())
        {
            if (outError)
                *outError = "Unexpected trailing token in dialogue expression.";
            return false;
        }
        return true;
    }

  private:
    void SkipWs()
    {
        const std::string_view trimmed = TrimWhitespaceView(m_Src.substr(m_Pos));
        m_Pos = m_Src.size() - trimmed.size();
    }

    bool Match(std::string_view token)
    {
        SkipWs();
        if (m_Src.substr(m_Pos, token.size()) == token)
        {
            m_Pos += token.size();
            return true;
        }
        return false;
    }

    DialogueValue ParseOr()
    {
        DialogueValue lhs = ParseAnd();
        while (Match("||"))
        {
            const DialogueValue rhs = ParseAnd();
            lhs = ValueToBool(lhs) || ValueToBool(rhs);
        }
        return lhs;
    }

    DialogueValue ParseAnd()
    {
        DialogueValue lhs = ParseEquality();
        while (Match("&&"))
        {
            const DialogueValue rhs = ParseEquality();
            lhs = ValueToBool(lhs) && ValueToBool(rhs);
        }
        return lhs;
    }

    DialogueValue ParseEquality()
    {
        DialogueValue lhs = ParseRelational();
        while (true)
        {
            if (Match("=="))
                lhs = ValuesEqual(lhs, ParseRelational());
            else if (Match("!="))
                lhs = !ValuesEqual(lhs, ParseRelational());
            else
                break;
        }
        return lhs;
    }

    DialogueValue ParseRelational()
    {
        DialogueValue lhs = ParseAdditive();
        while (true)
        {
            if (Match("<="))
                lhs = ValueToNumber(lhs) <= ValueToNumber(ParseAdditive());
            else if (Match(">="))
                lhs = ValueToNumber(lhs) >= ValueToNumber(ParseAdditive());
            else if (Match("<"))
                lhs = ValueToNumber(lhs) < ValueToNumber(ParseAdditive());
            else if (Match(">"))
                lhs = ValueToNumber(lhs) > ValueToNumber(ParseAdditive());
            else
                break;
        }
        return lhs;
    }

    DialogueValue ParseAdditive()
    {
        DialogueValue lhs = ParseMultiplicative();
        while (true)
        {
            if (Match("+"))
            {
                const DialogueValue rhs = ParseMultiplicative();
                if (std::holds_alternative<std::string>(lhs) && std::holds_alternative<std::string>(rhs))
                    lhs = std::get<std::string>(lhs) + std::get<std::string>(rhs);
                else
                    lhs = ValueToNumber(lhs) + ValueToNumber(rhs);
            }
            else if (Match("-"))
            {
                lhs = ValueToNumber(lhs) - ValueToNumber(ParseMultiplicative());
            }
            else
                break;
        }
        return lhs;
    }

    DialogueValue ParseMultiplicative()
    {
        DialogueValue lhs = ParseUnary();
        while (true)
        {
            if (Match("*"))
                lhs = ValueToNumber(lhs) * ValueToNumber(ParseUnary());
            else if (Match("/"))
            {
                const float64 denom = ValueToNumber(ParseUnary());
                lhs = (std::fabs(denom) < 1e-12) ? 0.0 : (ValueToNumber(lhs) / denom);
            }
            else
                break;
        }
        return lhs;
    }

    DialogueValue ParseUnary()
    {
        if (Match("!"))
            return !ValueToBool(ParseUnary());
        if (Match("-"))
            return -ValueToNumber(ParseUnary());
        return ParsePrimary();
    }

    DialogueValue ParsePrimary()
    {
        SkipWs();
        if (m_Pos >= m_Src.size())
        {
            m_Error = "Unexpected end of dialogue expression.";
            return std::monostate{};
        }

        if (Match("("))
        {
            DialogueValue inner = ParseOr();
            if (!Match(")"))
                m_Error = "Missing closing parenthesis in dialogue expression.";
            return inner;
        }

        // String literal
        if (m_Src[m_Pos] == '"' || m_Src[m_Pos] == '\'')
        {
            const char quote = m_Src[m_Pos++];
            std::string str;
            while (m_Pos < m_Src.size() && m_Src[m_Pos] != quote)
                str.push_back(m_Src[m_Pos++]);
            if (m_Pos < m_Src.size())
                ++m_Pos;
            else
                m_Error = "Unterminated string literal.";
            return str;
        }

        // Number literal
        if (std::isdigit(static_cast<unsigned char>(m_Src[m_Pos])))
        {
            const size_t start = m_Pos;
            bool isFloat = false;
            while (m_Pos < m_Src.size() && (std::isdigit(static_cast<unsigned char>(m_Src[m_Pos])) || m_Src[m_Pos] == '.'))
            {
                if (m_Src[m_Pos] == '.')
                    isFloat = true;
                ++m_Pos;
            }
            const std::string_view token = m_Src.substr(start, m_Pos - start);
            if (isFloat)
            {
                double val = 0.0;
                if (ParseStrictDecimal(token, val))
                    return val;
                m_Error = "Invalid number literal in dialogue expression.";
                return std::monostate{};
            }
            if (const auto val = ParseInt(token))
                return static_cast<int64>(*val);
            m_Error = "Invalid integer literal in dialogue expression.";
            return std::monostate{};
        }

        // Identifier or keyword literal
        if (std::isalpha(static_cast<unsigned char>(m_Src[m_Pos])) || m_Src[m_Pos] == '_')
        {
            const size_t start = m_Pos;
            while (m_Pos < m_Src.size() &&
                   (std::isalnum(static_cast<unsigned char>(m_Src[m_Pos])) || m_Src[m_Pos] == '_' || m_Src[m_Pos] == '.'))
            {
                ++m_Pos;
            }
            const std::string ident(m_Src.substr(start, m_Pos - start));
            if (ident == "true")
                return true;
            if (ident == "false")
                return false;
            DialogueValue val;
            if (m_Vars.TryGet(ident, val))
                return val;
            return int64{0};
        }

        m_Error = "Unexpected character in dialogue expression.";
        ++m_Pos;
        return std::monostate{};
    }

    std::string_view m_Src;
    const DialogueVariables& m_Vars;
    size_t m_Pos = 0;
    std::string m_Error;
};

} // namespace

void DialogueVariables::Set(std::string_view name, DialogueValue value)
{
    m_Values.InsertOrAssign(std::string(name), std::move(value));
}

bool DialogueVariables::TryGet(std::string_view name, DialogueValue& outValue) const
{
    const DialogueValue* found = m_Values.Find(std::string(name));
    if (!found)
        return false;
    outValue = *found;
    return true;
}

bool DialogueVariables::GetBool(std::string_view name, bool defaultValue) const
{
    DialogueValue v;
    return TryGet(name, v) ? ValueToBool(v) : defaultValue;
}

int64 DialogueVariables::GetInt(std::string_view name, int64 defaultValue) const
{
    DialogueValue v;
    if (!TryGet(name, v))
        return defaultValue;
    if (std::holds_alternative<int64>(v))
        return std::get<int64>(v);
    return static_cast<int64>(std::llround(ValueToNumber(v)));
}

float64 DialogueVariables::GetNumber(std::string_view name, float64 defaultValue) const
{
    DialogueValue v;
    return TryGet(name, v) ? ValueToNumber(v) : defaultValue;
}

std::string DialogueVariables::GetString(std::string_view name, std::string_view defaultValue) const
{
    DialogueValue v;
    if (TryGet(name, v) && std::holds_alternative<std::string>(v))
        return std::get<std::string>(v);
    return std::string(defaultValue);
}

bool DialogueVariables::Contains(std::string_view name) const
{
    return m_Values.Contains(std::string(name));
}

void DialogueVariables::Clear()
{
    m_Values.Clear();
}

bool DialogueExpression::Evaluate(std::string_view expression,
                                  const DialogueVariables& vars,
                                  DialogueValue& outResult,
                                  std::string* outError)
{
    if (expression.empty())
    {
        outResult = true;
        return true;
    }
    ExprParser parser(expression, vars);
    return parser.Parse(outResult, outError);
}

bool DialogueExpression::EvaluateBool(std::string_view expression,
                                      const DialogueVariables& vars,
                                      bool defaultOnError,
                                      std::string* outError)
{
    DialogueValue result;
    if (!Evaluate(expression, vars, result, outError))
        return defaultOnError;
    return ValueToBool(result);
}

const DialogueNode* DialogueProgram::FindNode(std::string_view nodeId) const
{
    for (const auto& node : Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

std::string DialogueProgram::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["title"] = Title;
    doc["startNodeId"] = StartNodeId;

    nlohmann::json nodesJson = nlohmann::json::array();
    for (const auto& n : Nodes)
    {
        nlohmann::json jn;
        jn["id"] = n.Id;
        jn["speaker"] = n.Speaker;
        jn["text"] = n.Text;
        if (!n.LocalizationKey.empty())
            jn["locKey"] = n.LocalizationKey;
        if (!n.NextNodeId.empty())
            jn["next"] = n.NextNodeId;

        if (!n.OnEnterActions.empty())
        {
            nlohmann::json actionsJson = nlohmann::json::array();
            for (const auto& a : n.OnEnterActions)
                actionsJson.push_back({{"var", a.VariableName}, {"expr", a.ValueExpression}, {"cmd", a.Command}});
            jn["onEnter"] = std::move(actionsJson);
        }

        if (!n.Choices.empty())
        {
            nlohmann::json choicesJson = nlohmann::json::array();
            for (const auto& c : n.Choices)
            {
                nlohmann::json jc;
                jc["text"] = c.Text;
                if (!c.LocalizationKey.empty())
                    jc["locKey"] = c.LocalizationKey;
                if (!c.Condition.empty())
                    jc["condition"] = c.Condition;
                jc["next"] = c.NextNodeId;
                if (!c.Actions.empty())
                {
                    nlohmann::json actArr = nlohmann::json::array();
                    for (const auto& a : c.Actions)
                        actArr.push_back({{"var", a.VariableName}, {"expr", a.ValueExpression}, {"cmd", a.Command}});
                    jc["actions"] = std::move(actArr);
                }
                choicesJson.push_back(std::move(jc));
            }
            jn["choices"] = std::move(choicesJson);
        }
        nodesJson.push_back(std::move(jn));
    }
    doc["nodes"] = std::move(nodesJson);
    return doc.dump(2);
}

bool DialogueProgram::FromJsonString(std::string_view jsonText,
                                     DialogueProgram& outProgram,
                                     std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    if (!doc.is_object() || !doc.contains("nodes") || !doc["nodes"].is_array())
    {
        if (outError)
            *outError = "Dialogue program requires a JSON object with a 'nodes' array.";
        return false;
    }

    DialogueProgram p{};
    p.Title = doc.value("title", std::string{});
    p.StartNodeId = doc.value("startNodeId", std::string{});

    auto parseActions = [](const nlohmann::json& arr) {
        std::vector<DialogueAction> out;
        for (const auto& ja : arr)
        {
            if (ja.is_object())
            {
                out.push_back(DialogueAction{
                    ja.value("var", std::string{}),
                    ja.value("expr", std::string{}),
                    ja.value("cmd", std::string{}),
                });
            }
        }
        return out;
    };

    for (const auto& jn : doc["nodes"])
    {
        if (!jn.is_object())
            continue;
        DialogueNode n{};
        n.Id = jn.value("id", std::string{});
        n.Speaker = jn.value("speaker", std::string{});
        n.Text = jn.value("text", std::string{});
        n.LocalizationKey = jn.value("locKey", std::string{});
        n.NextNodeId = jn.value("next", std::string{});
        if (jn.contains("onEnter") && jn["onEnter"].is_array())
            n.OnEnterActions = parseActions(jn["onEnter"]);
        if (jn.contains("choices") && jn["choices"].is_array())
        {
            for (const auto& jc : jn["choices"])
            {
                if (!jc.is_object())
                    continue;
                DialogueChoice c{};
                c.Text = jc.value("text", std::string{});
                c.LocalizationKey = jc.value("locKey", std::string{});
                c.Condition = jc.value("condition", std::string{});
                c.NextNodeId = jc.value("next", std::string{});
                if (jc.contains("actions") && jc["actions"].is_array())
                    c.Actions = parseActions(jc["actions"]);
                n.Choices.push_back(std::move(c));
            }
        }
        p.Nodes.push_back(std::move(n));
    }

    outProgram = std::move(p);
    return true;
}

bool DialogueRunner::Start(const DialogueProgram* program, DialogueVariables* variables)
{
    Stop();
    if (!program || !variables || program->StartNodeId.empty())
        return false;
    m_Program = program;
    m_Variables = variables;
    m_Active = true;
    return EnterNode(program->StartNodeId);
}

void DialogueRunner::ExecuteActions(const std::vector<DialogueAction>& actions)
{
    if (!m_Variables)
        return;
    for (const auto& action : actions)
    {
        if (!action.VariableName.empty())
        {
            DialogueValue val;
            if (DialogueExpression::Evaluate(action.ValueExpression, *m_Variables, val))
                m_Variables->Set(action.VariableName, std::move(val));
        }
        if (!action.Command.empty() && m_OnCommand)
            m_OnCommand(action.Command);
    }
}

bool DialogueRunner::EnterNode(std::string_view nodeId)
{
    if (!m_Program || !m_Variables)
    {
        Stop();
        return false;
    }

    const DialogueNode* node = m_Program->FindNode(nodeId);
    if (!node)
    {
        Stop();
        return false;
    }

    m_CurrentNodeId = node->Id;
    int32& visits = m_VisitCounts.GetOrInsert(m_CurrentNodeId);
    ++visits;

    ExecuteActions(node->OnEnterActions);

    m_View = DialogueStepView{};
    m_View.Finished = false;
    m_View.NodeId = node->Id;
    m_View.Speaker = node->Speaker;
    m_View.Text = node->Text;
    m_View.LocalizationKey = node->LocalizationKey;
    for (const auto& choice : node->Choices)
    {
        if (choice.Condition.empty() || DialogueExpression::EvaluateBool(choice.Condition, *m_Variables))
            m_View.AvailableChoices.push_back(choice);
    }
    return true;
}

bool DialogueRunner::Advance()
{
    if (!m_Active || !m_Program)
        return false;
    if (!m_View.AvailableChoices.empty())
        return false;
    const DialogueNode* node = m_Program->FindNode(m_CurrentNodeId);
    if (!node || node->NextNodeId.empty())
    {
        Stop();
        return false;
    }
    return EnterNode(node->NextNodeId);
}

bool DialogueRunner::Choose(size_t visibleChoiceIndex)
{
    if (!m_Active || visibleChoiceIndex >= m_View.AvailableChoices.size())
        return false;
    const DialogueChoice choice = m_View.AvailableChoices[visibleChoiceIndex];
    ExecuteActions(choice.Actions);
    if (choice.NextNodeId.empty())
    {
        Stop();
        return true;
    }
    return EnterNode(choice.NextNodeId);
}

void DialogueRunner::Stop()
{
    m_Active = false;
    m_CurrentNodeId.clear();
    m_View = DialogueStepView{};
    m_View.Finished = true;
}

int32 DialogueRunner::GetVisitCount(std::string_view nodeId) const
{
    const int32* v = m_VisitCounts.Find(std::string(nodeId));
    return v ? *v : 0;
}

} // namespace GameEngine::Dialogue
