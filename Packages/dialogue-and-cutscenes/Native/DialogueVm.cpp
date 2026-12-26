#include "DialogueVm.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <locale>
#include <sstream>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

std::string_view TrimLeft(std::string_view view)
{
    while (!view.empty() && std::isspace(static_cast<unsigned char>(view.front())))
        view.remove_prefix(1);
    return view;
}

std::string_view TrimRight(std::string_view view)
{
    while (!view.empty() && std::isspace(static_cast<unsigned char>(view.back())))
        view.remove_suffix(1);
    return view;
}

std::string_view Trim(std::string_view view)
{
    return TrimRight(TrimLeft(view));
}

bool IsIdentStart(char ch)
{
    return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_';
}

bool IsIdentChar(char ch)
{
    return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_';
}

bool IsValidIdentifier(std::string_view name)
{
    if (name.empty() || !IsIdentStart(name.front()))
        return false;
    for (std::size_t i = 1; i < name.size(); ++i)
    {
        if (!IsIdentChar(name[i]))
            return false;
    }
    return true;
}

bool StartsWithKeyword(std::string_view line, std::string_view keyword)
{
    if (line.size() < keyword.size() || line.substr(0, keyword.size()) != keyword)
        return false;
    if (line.size() == keyword.size())
        return true;
    return std::isspace(static_cast<unsigned char>(line[keyword.size()])) != 0;
}

std::string FormatDoubleCompact(double value)
{
    if (!std::isfinite(value))
        return "0";
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream.precision(6);
    stream << value;
    return stream.str();
}

enum class TokenKind : std::uint8_t
{
    End,
    BoolLiteral,
    IntLiteral,
    FloatLiteral,
    StringLiteral,
    Identifier,
    LParen,
    RParen,
    Not,
    And,
    Or,
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Plus,
    Minus,
    Star,
    Slash
};

struct Token
{
    TokenKind Kind = TokenKind::End;
    std::string Text;
    bool BoolValue = false;
    std::int64_t IntValue = 0;
    double FloatValue = 0.0;
};

struct TokenizeResult
{
    bool Ok = false;
    std::vector<Token> Tokens;
    std::string Error;
};

TokenizeResult TokenizeExpression(std::string_view input)
{
    TokenizeResult result;
    std::size_t pos = 0;
    const std::size_t len = input.size();

    while (pos < len)
    {
        const char ch = input[pos];
        if (std::isspace(static_cast<unsigned char>(ch)))
        {
            ++pos;
            continue;
        }

        if (ch == '(')
        {
            result.Tokens.push_back({TokenKind::LParen, "(", false, 0, 0.0});
            ++pos;
            continue;
        }
        if (ch == ')')
        {
            result.Tokens.push_back({TokenKind::RParen, ")", false, 0, 0.0});
            ++pos;
            continue;
        }
        if (ch == '+')
        {
            result.Tokens.push_back({TokenKind::Plus, "+", false, 0, 0.0});
            ++pos;
            continue;
        }
        if (ch == '-')
        {
            result.Tokens.push_back({TokenKind::Minus, "-", false, 0, 0.0});
            ++pos;
            continue;
        }
        if (ch == '*')
        {
            result.Tokens.push_back({TokenKind::Star, "*", false, 0, 0.0});
            ++pos;
            continue;
        }
        if (ch == '/')
        {
            result.Tokens.push_back({TokenKind::Slash, "/", false, 0, 0.0});
            ++pos;
            continue;
        }

        if (ch == '!')
        {
            if (pos + 1 < len && input[pos + 1] == '=')
            {
                result.Tokens.push_back({TokenKind::NotEqual, "!=", false, 0, 0.0});
                pos += 2;
            }
            else
            {
                result.Tokens.push_back({TokenKind::Not, "!", false, 0, 0.0});
                ++pos;
            }
            continue;
        }
        if (ch == '=')
        {
            if (pos + 1 < len && input[pos + 1] == '=')
            {
                result.Tokens.push_back({TokenKind::Equal, "==", false, 0, 0.0});
                pos += 2;
                continue;
            }
            result.Error = "Unexpected '=' in expression (did you mean '=='?).";
            return result;
        }
        if (ch == '<')
        {
            if (pos + 1 < len && input[pos + 1] == '=')
            {
                result.Tokens.push_back({TokenKind::LessEqual, "<=", false, 0, 0.0});
                pos += 2;
            }
            else
            {
                result.Tokens.push_back({TokenKind::Less, "<", false, 0, 0.0});
                ++pos;
            }
            continue;
        }
        if (ch == '>')
        {
            if (pos + 1 < len && input[pos + 1] == '=')
            {
                result.Tokens.push_back({TokenKind::GreaterEqual, ">=", false, 0, 0.0});
                pos += 2;
            }
            else
            {
                result.Tokens.push_back({TokenKind::Greater, ">", false, 0, 0.0});
                ++pos;
            }
            continue;
        }
        if (ch == '&')
        {
            if (pos + 1 < len && input[pos + 1] == '&')
            {
                result.Tokens.push_back({TokenKind::And, "&&", false, 0, 0.0});
                pos += 2;
                continue;
            }
            result.Error = "Unexpected '&' in expression (did you mean '&&'?).";
            return result;
        }
        if (ch == '|')
        {
            if (pos + 1 < len && input[pos + 1] == '|')
            {
                result.Tokens.push_back({TokenKind::Or, "||", false, 0, 0.0});
                pos += 2;
                continue;
            }
            result.Error = "Unexpected '|' in expression (did you mean '||'?).";
            return result;
        }

        if (ch == '"')
        {
            ++pos;
            std::string value;
            bool closed = false;
            while (pos < len)
            {
                const char c = input[pos++];
                if (c == '\\')
                {
                    if (pos >= len)
                    {
                        result.Error = "Unterminated escape sequence in string literal.";
                        return result;
                    }
                    const char esc = input[pos++];
                    switch (esc)
                    {
                    case '"':
                        value.push_back('"');
                        break;
                    case '\\':
                        value.push_back('\\');
                        break;
                    case 'n':
                        value.push_back('\n');
                        break;
                    case 't':
                        value.push_back('\t');
                        break;
                    default:
                        result.Error = std::string("Unsupported escape sequence '\\") + esc + "'.";
                        return result;
                    }
                }
                else if (c == '"')
                {
                    closed = true;
                    break;
                }
                else
                {
                    value.push_back(c);
                }
            }
            if (!closed)
            {
                result.Error = "Unterminated string literal.";
                return result;
            }
            Token token;
            token.Kind = TokenKind::StringLiteral;
            token.Text = std::move(value);
            result.Tokens.push_back(std::move(token));
            continue;
        }

        if (std::isdigit(static_cast<unsigned char>(ch)))
        {
            const std::size_t start = pos;
            bool isFloat = false;
            while (pos < len && std::isdigit(static_cast<unsigned char>(input[pos])))
                ++pos;
            if (pos < len && input[pos] == '.')
            {
                isFloat = true;
                ++pos;
                if (pos >= len || !std::isdigit(static_cast<unsigned char>(input[pos])))
                {
                    result.Error = "Malformed floating-point literal.";
                    return result;
                }
                while (pos < len && std::isdigit(static_cast<unsigned char>(input[pos])))
                    ++pos;
            }
            const std::string text(input.substr(start, pos - start));
            if (isFloat)
            {
                errno = 0;
                char* endPtr = nullptr;
                const double parsed = std::strtod(text.c_str(), &endPtr);
                if (errno == ERANGE || endPtr != text.c_str() + text.size() || !std::isfinite(parsed))
                {
                    result.Error = "Invalid floating-point literal '" + text + "'.";
                    return result;
                }
                Token token;
                token.Kind = TokenKind::FloatLiteral;
                token.Text = text;
                token.FloatValue = parsed;
                result.Tokens.push_back(std::move(token));
            }
            else
            {
                errno = 0;
                char* endPtr = nullptr;
                const long long parsed = std::strtoll(text.c_str(), &endPtr, 10);
                if (errno == ERANGE || endPtr != text.c_str() + text.size())
                {
                    result.Error = "Integer literal out of range '" + text + "'.";
                    return result;
                }
                Token token;
                token.Kind = TokenKind::IntLiteral;
                token.Text = text;
                token.IntValue = static_cast<std::int64_t>(parsed);
                result.Tokens.push_back(std::move(token));
            }
            continue;
        }

        if (IsIdentStart(ch))
        {
            const std::size_t start = pos;
            while (pos < len && IsIdentChar(input[pos]))
                ++pos;
            const std::string ident(input.substr(start, pos - start));
            if (ident == "true")
            {
                result.Tokens.push_back({TokenKind::BoolLiteral, ident, true, 0, 0.0});
            }
            else if (ident == "false")
            {
                result.Tokens.push_back({TokenKind::BoolLiteral, ident, false, 0, 0.0});
            }
            else
            {
                result.Tokens.push_back({TokenKind::Identifier, ident, false, 0, 0.0});
            }
            continue;
        }

        result.Error = std::string("Unexpected character '") + ch + "' in expression.";
        return result;
    }

    result.Tokens.push_back({TokenKind::End, "", false, 0, 0.0});
    result.Ok = true;
    return result;
}

class ExpressionParser
{
public:
    ExpressionParser(const std::vector<Token>& tokens, const DialogueVariableMap* variables, bool evalMode)
        : m_Tokens(tokens),
          m_Variables(variables),
          m_EvalMode(evalMode)
    {
    }

    DialogueExpressionResult Parse()
    {
        if (m_Tokens.empty() || m_Tokens[0].Kind == TokenKind::End)
            return {false, DialogueValue::FromBool(false), "Expression cannot be empty."};

        DialogueExpressionResult res = ParseOr(0);
        if (!res.Ok)
            return res;
        if (Peek().Kind != TokenKind::End)
            return {false, DialogueValue::FromBool(false),
                    "Unexpected token '" + Peek().Text + "' in expression."};
        return res;
    }

private:
    const Token& Peek() const
    {
        return m_Tokens[std::min(m_Index, m_Tokens.size() - 1)];
    }

    const Token& Advance()
    {
        const Token& current = Peek();
        if (m_Index + 1 < m_Tokens.size())
            ++m_Index;
        return current;
    }

    bool CheckDepth(int depth, DialogueExpressionResult& outError) const
    {
        if (depth > DialogueVm::kMaxExpressionDepth)
        {
            outError = {false, DialogueValue::FromBool(false), "Expression nesting exceeds maximum depth."};
            return false;
        }
        return true;
    }

    DialogueExpressionResult ParseOr(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        DialogueExpressionResult left = ParseAnd(depth + 1);
        if (!left.Ok)
            return left;

        while (Peek().Kind == TokenKind::Or)
        {
            Advance();
            DialogueExpressionResult right = ParseAnd(depth + 1);
            if (!right.Ok)
                return right;
            left.Value = DialogueValue::FromBool(left.Value.AsBool() || right.Value.AsBool());
        }
        return left;
    }

    DialogueExpressionResult ParseAnd(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        DialogueExpressionResult left = ParseEquality(depth + 1);
        if (!left.Ok)
            return left;

        while (Peek().Kind == TokenKind::And)
        {
            Advance();
            DialogueExpressionResult right = ParseEquality(depth + 1);
            if (!right.Ok)
                return right;
            left.Value = DialogueValue::FromBool(left.Value.AsBool() && right.Value.AsBool());
        }
        return left;
    }

    DialogueExpressionResult ParseEquality(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        DialogueExpressionResult left = ParseComparison(depth + 1);
        if (!left.Ok)
            return left;

        while (Peek().Kind == TokenKind::Equal || Peek().Kind == TokenKind::NotEqual)
        {
            const TokenKind op = Advance().Kind;
            DialogueExpressionResult right = ParseComparison(depth + 1);
            if (!right.Ok)
                return right;
            const bool equal = (left.Value == right.Value);
            left.Value = DialogueValue::FromBool(op == TokenKind::Equal ? equal : !equal);
        }
        return left;
    }

    DialogueExpressionResult ParseComparison(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        DialogueExpressionResult left = ParseAdditive(depth + 1);
        if (!left.Ok)
            return left;

        while (Peek().Kind == TokenKind::Less ||
               Peek().Kind == TokenKind::LessEqual ||
               Peek().Kind == TokenKind::Greater ||
               Peek().Kind == TokenKind::GreaterEqual)
        {
            const TokenKind op = Advance().Kind;
            DialogueExpressionResult right = ParseAdditive(depth + 1);
            if (!right.Ok)
                return right;

            if (!m_EvalMode)
            {
                left.Value = DialogueValue::FromBool(false);
                continue;
            }

            bool result = false;
            if (left.Value.IsString() && right.Value.IsString())
            {
                const int cmp = left.Value.AsString().compare(right.Value.AsString());
                if (op == TokenKind::Less)
                    result = cmp < 0;
                else if (op == TokenKind::LessEqual)
                    result = cmp <= 0;
                else if (op == TokenKind::Greater)
                    result = cmp > 0;
                else
                    result = cmp >= 0;
            }
            else if (left.Value.IsNumber() && right.Value.IsNumber())
            {
                if (left.Value.IsInt() && right.Value.IsInt())
                {
                    const std::int64_t a = left.Value.AsInt();
                    const std::int64_t b = right.Value.AsInt();
                    if (op == TokenKind::Less)
                        result = a < b;
                    else if (op == TokenKind::LessEqual)
                        result = a <= b;
                    else if (op == TokenKind::Greater)
                        result = a > b;
                    else
                        result = a >= b;
                }
                else
                {
                    const double a = left.Value.AsFloat();
                    const double b = right.Value.AsFloat();
                    if (op == TokenKind::Less)
                        result = a < b;
                    else if (op == TokenKind::LessEqual)
                        result = a <= b;
                    else if (op == TokenKind::Greater)
                        result = a > b;
                    else
                        result = a >= b;
                }
            }
            else
            {
                return {false, DialogueValue::FromBool(false),
                        "Ordering comparison requires matching numeric or string operands."};
            }
            left.Value = DialogueValue::FromBool(result);
        }
        return left;
    }

    DialogueExpressionResult ParseAdditive(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        DialogueExpressionResult left = ParseMultiplicative(depth + 1);
        if (!left.Ok)
            return left;

        while (Peek().Kind == TokenKind::Plus || Peek().Kind == TokenKind::Minus)
        {
            const TokenKind op = Advance().Kind;
            DialogueExpressionResult right = ParseMultiplicative(depth + 1);
            if (!right.Ok)
                return right;

            if (!m_EvalMode)
                continue;

            if (op == TokenKind::Plus && (left.Value.IsString() || right.Value.IsString()))
            {
                left.Value = DialogueValue::FromString(
                    left.Value.ToDisplayString() + right.Value.ToDisplayString());
            }
            else if (left.Value.IsInt() && right.Value.IsInt())
            {
                left.Value = DialogueValue::FromInt(
                    op == TokenKind::Plus
                        ? left.Value.AsInt() + right.Value.AsInt()
                        : left.Value.AsInt() - right.Value.AsInt());
            }
            else if (left.Value.IsNumber() && right.Value.IsNumber())
            {
                left.Value = DialogueValue::FromFloat(
                    op == TokenKind::Plus
                        ? left.Value.AsFloat() + right.Value.AsFloat()
                        : left.Value.AsFloat() - right.Value.AsFloat());
            }
            else
            {
                return {false, DialogueValue::FromBool(false),
                        "Arithmetic operator requires numeric (or string '+') operands."};
            }
        }
        return left;
    }

    DialogueExpressionResult ParseMultiplicative(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        DialogueExpressionResult left = ParseUnary(depth + 1);
        if (!left.Ok)
            return left;

        while (Peek().Kind == TokenKind::Star || Peek().Kind == TokenKind::Slash)
        {
            const TokenKind op = Advance().Kind;
            DialogueExpressionResult right = ParseUnary(depth + 1);
            if (!right.Ok)
                return right;

            if (!m_EvalMode)
                continue;

            if (!left.Value.IsNumber() || !right.Value.IsNumber())
            {
                return {false, DialogueValue::FromBool(false),
                        "Multiplicative operator requires numeric operands."};
            }

            if (op == TokenKind::Star)
            {
                if (left.Value.IsInt() && right.Value.IsInt())
                    left.Value = DialogueValue::FromInt(left.Value.AsInt() * right.Value.AsInt());
                else
                    left.Value = DialogueValue::FromFloat(left.Value.AsFloat() * right.Value.AsFloat());
            }
            else
            {
                const double denom = right.Value.AsFloat();
                if (denom == 0.0)
                {
                    return {false, DialogueValue::FromBool(false), "Division by zero in expression."};
                }
                if (left.Value.IsInt() && right.Value.IsInt())
                    left.Value = DialogueValue::FromInt(left.Value.AsInt() / right.Value.AsInt());
                else
                    left.Value = DialogueValue::FromFloat(left.Value.AsFloat() / denom);
            }
        }
        return left;
    }

    DialogueExpressionResult ParseUnary(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        if (Peek().Kind == TokenKind::Not)
        {
            Advance();
            DialogueExpressionResult inner = ParseUnary(depth + 1);
            if (!inner.Ok)
                return inner;
            inner.Value = DialogueValue::FromBool(!inner.Value.AsBool());
            return inner;
        }
        if (Peek().Kind == TokenKind::Minus)
        {
            Advance();
            DialogueExpressionResult inner = ParseUnary(depth + 1);
            if (!inner.Ok)
                return inner;
            if (!m_EvalMode)
                return inner;
            if (inner.Value.IsInt())
                inner.Value = DialogueValue::FromInt(-inner.Value.AsInt());
            else if (inner.Value.IsFloat())
                inner.Value = DialogueValue::FromFloat(-inner.Value.AsFloat());
            else
                return {false, DialogueValue::FromBool(false), "Unary '-' requires a numeric operand."};
            return inner;
        }
        return ParsePrimary(depth + 1);
    }

    DialogueExpressionResult ParsePrimary(int depth)
    {
        DialogueExpressionResult err;
        if (!CheckDepth(depth, err))
            return err;

        const Token& tok = Peek();
        if (tok.Kind == TokenKind::BoolLiteral)
        {
            Advance();
            return {true, DialogueValue::FromBool(tok.BoolValue), {}};
        }
        if (tok.Kind == TokenKind::IntLiteral)
        {
            Advance();
            return {true, DialogueValue::FromInt(tok.IntValue), {}};
        }
        if (tok.Kind == TokenKind::FloatLiteral)
        {
            Advance();
            return {true, DialogueValue::FromFloat(tok.FloatValue), {}};
        }
        if (tok.Kind == TokenKind::StringLiteral)
        {
            Advance();
            return {true, DialogueValue::FromString(tok.Text), {}};
        }
        if (tok.Kind == TokenKind::Identifier)
        {
            Advance();
            if (!m_EvalMode)
                return {true, DialogueValue::FromBool(false), {}};
            if (m_Variables)
            {
                const auto it = m_Variables->find(tok.Text);
                if (it != m_Variables->end())
                    return {true, it->second, {}};
            }
            return {true, DialogueValue::FromBool(false), {}};
        }
        if (tok.Kind == TokenKind::LParen)
        {
            Advance();
            DialogueExpressionResult inner = ParseOr(depth + 1);
            if (!inner.Ok)
                return inner;
            if (Peek().Kind != TokenKind::RParen)
                return {false, DialogueValue::FromBool(false), "Missing closing ')' in expression."};
            Advance();
            return inner;
        }

        return {false, DialogueValue::FromBool(false),
                "Unexpected token '" + tok.Text + "' in expression."};
    }

    const std::vector<Token>& m_Tokens;
    const DialogueVariableMap* m_Variables = nullptr;
    bool m_EvalMode = true;
    std::size_t m_Index = 0;
};

bool ValidateExpressionSyntax(std::string_view expression, std::string& outError)
{
    TokenizeResult tokens = TokenizeExpression(expression);
    if (!tokens.Ok)
    {
        outError = tokens.Error;
        return false;
    }
    ExpressionParser parser(tokens.Tokens, nullptr, false);
    const DialogueExpressionResult res = parser.Parse();
    if (!res.Ok)
    {
        outError = res.Error;
        return false;
    }
    return true;
}

std::string UnescapeOrKeep(std::string_view raw)
{
    return std::string(raw);
}

} // namespace

DialogueValue DialogueValue::FromBool(bool value)
{
    DialogueValue out;
    out.Data = value;
    return out;
}

DialogueValue DialogueValue::FromInt(std::int64_t value)
{
    DialogueValue out;
    out.Data = value;
    return out;
}

DialogueValue DialogueValue::FromFloat(double value)
{
    DialogueValue out;
    out.Data = std::isfinite(value) ? value : 0.0;
    return out;
}

DialogueValue DialogueValue::FromString(std::string value)
{
    DialogueValue out;
    out.Data = std::move(value);
    return out;
}

DialogueValueType DialogueValue::GetType() const
{
    if (std::holds_alternative<bool>(Data))
        return DialogueValueType::Bool;
    if (std::holds_alternative<std::int64_t>(Data))
        return DialogueValueType::Int;
    if (std::holds_alternative<double>(Data))
        return DialogueValueType::Float;
    return DialogueValueType::String;
}

bool DialogueValue::IsBool() const
{
    return std::holds_alternative<bool>(Data);
}

bool DialogueValue::IsInt() const
{
    return std::holds_alternative<std::int64_t>(Data);
}

bool DialogueValue::IsFloat() const
{
    return std::holds_alternative<double>(Data);
}

bool DialogueValue::IsNumber() const
{
    return IsInt() || IsFloat();
}

bool DialogueValue::IsString() const
{
    return std::holds_alternative<std::string>(Data);
}

bool DialogueValue::AsBool() const
{
    if (const auto* b = std::get_if<bool>(&Data))
        return *b;
    if (const auto* i = std::get_if<std::int64_t>(&Data))
        return *i != 0;
    if (const auto* d = std::get_if<double>(&Data))
        return *d != 0.0;
    if (const auto* s = std::get_if<std::string>(&Data))
        return !s->empty();
    return false;
}

std::int64_t DialogueValue::AsInt() const
{
    if (const auto* i = std::get_if<std::int64_t>(&Data))
        return *i;
    if (const auto* d = std::get_if<double>(&Data))
        return static_cast<std::int64_t>(*d);
    if (const auto* b = std::get_if<bool>(&Data))
        return *b ? 1 : 0;
    return 0;
}

double DialogueValue::AsFloat() const
{
    if (const auto* d = std::get_if<double>(&Data))
        return *d;
    if (const auto* i = std::get_if<std::int64_t>(&Data))
        return static_cast<double>(*i);
    if (const auto* b = std::get_if<bool>(&Data))
        return *b ? 1.0 : 0.0;
    return 0.0;
}

const std::string& DialogueValue::AsString() const
{
    static const std::string kEmpty;
    if (const auto* s = std::get_if<std::string>(&Data))
        return *s;
    return kEmpty;
}

std::string DialogueValue::ToDisplayString() const
{
    if (const auto* b = std::get_if<bool>(&Data))
        return *b ? "true" : "false";
    if (const auto* i = std::get_if<std::int64_t>(&Data))
        return std::to_string(*i);
    if (const auto* d = std::get_if<double>(&Data))
        return FormatDoubleCompact(*d);
    if (const auto* s = std::get_if<std::string>(&Data))
        return *s;
    return {};
}

bool DialogueValue::operator==(const DialogueValue& other) const
{
    if (IsNumber() && other.IsNumber())
    {
        if (IsInt() && other.IsInt())
            return AsInt() == other.AsInt();
        return AsFloat() == other.AsFloat();
    }
    return Data == other.Data;
}

DialogueExpressionResult EvaluateDialogueExpression(std::string_view expression,
                                                    const DialogueVariableMap& variables)
{
    TokenizeResult tokens = TokenizeExpression(expression);
    if (!tokens.Ok)
        return {false, DialogueValue::FromBool(false), std::move(tokens.Error)};
    ExpressionParser parser(tokens.Tokens, &variables, true);
    return parser.Parse();
}

const char* DialogueLogKindLabel(DialogueLogKind kind)
{
    switch (kind)
    {
    case DialogueLogKind::EnterNode:
        return "EnterNode";
    case DialogueLogKind::ShowLine:
        return "ShowLine";
    case DialogueLogKind::ChoiceSelected:
        return "ChoiceSelected";
    case DialogueLogKind::SetVariable:
        return "SetVariable";
    case DialogueLogKind::Command:
        return "Command";
    case DialogueLogKind::Jump:
        return "Jump";
    case DialogueLogKind::End:
        return "End";
    case DialogueLogKind::Error:
        return "Error";
    }
    return "Unknown";
}

bool DialogueVm::LoadScript(std::string_view source, std::vector<DialogueParseError>& outErrors)
{
    outErrors.clear();

    std::vector<Node> parsedNodes;
    std::unordered_map<std::string, std::size_t> parsedLookup;
    std::vector<std::pair<std::string, std::string>> initialAssignments;
    std::vector<int> initialAssignmentLines;

    struct PendingTargetRef
    {
        int LineNumber = 0;
        std::string Target;
    };
    std::vector<PendingTargetRef> targetRefs;

    int lineNumber = 0;
    std::size_t cursor = 0;
    bool inNode = false;

    while (cursor <= source.size())
    {
        const std::size_t newlinePos = source.find('\n', cursor);
        std::string_view rawLine = (newlinePos == std::string_view::npos)
            ? source.substr(cursor)
            : source.substr(cursor, newlinePos - cursor);
        if (!rawLine.empty() && rawLine.back() == '\r')
            rawLine.remove_suffix(1);
        ++lineNumber;

        const std::string_view line = Trim(rawLine);

        if (!line.empty() && line.substr(0, 2) != "//" && line.front() != '#')
        {
            if (line.size() >= 6 && line.substr(0, 3) == "===" && line.substr(line.size() - 3) == "===")
            {
                const std::string_view nodeName = Trim(line.substr(3, line.size() - 6));
                if (!IsValidIdentifier(nodeName))
                {
                    outErrors.push_back({lineNumber, "Invalid node label '" + std::string(nodeName) + "'."});
                }
                else if (parsedLookup.find(std::string(nodeName)) != parsedLookup.end())
                {
                    outErrors.push_back({lineNumber, "Duplicate node label '" + std::string(nodeName) + "'."});
                }
                else
                {
                    Node node;
                    node.Name = std::string(nodeName);
                    node.LineNumber = lineNumber;
                    parsedLookup.emplace(node.Name, parsedNodes.size());
                    parsedNodes.push_back(std::move(node));
                    inNode = true;
                }
            }
            else if (StartsWithKeyword(line, "set"))
            {
                const std::string_view rest = TrimLeft(line.substr(3));
                const std::size_t eqPos = rest.find('=');
                if (eqPos == std::string_view::npos)
                {
                    outErrors.push_back({lineNumber, "Expected '=' in 'set <var> = <expr>'."});
                }
                else
                {
                    const std::string_view varName = Trim(rest.substr(0, eqPos));
                    const std::string_view expr = Trim(rest.substr(eqPos + 1));
                    if (!IsValidIdentifier(varName))
                    {
                        outErrors.push_back({lineNumber, "Invalid variable name '" + std::string(varName) + "'."});
                    }
                    else
                    {
                        std::string exprError;
                        if (!ValidateExpressionSyntax(expr, exprError))
                        {
                            outErrors.push_back({lineNumber, "Invalid expression in 'set': " + exprError});
                        }
                        else if (!inNode)
                        {
                            initialAssignments.emplace_back(std::string(varName), std::string(expr));
                            initialAssignmentLines.push_back(lineNumber);
                        }
                        else
                        {
                            Statement stmt;
                            stmt.Kind = StatementKind::Set;
                            stmt.LineNumber = lineNumber;
                            stmt.Primary = std::string(varName);
                            stmt.Expression = std::string(expr);
                            parsedNodes.back().Statements.push_back(std::move(stmt));
                        }
                    }
                }
            }
            else if (!inNode)
            {
                outErrors.push_back({lineNumber, "Statement appears outside of any node (expected '=== node_name ===')."});
            }
            else if (StartsWithKeyword(line, "cmd"))
            {
                const std::string_view rest = Trim(line.substr(3));
                if (rest.empty())
                {
                    outErrors.push_back({lineNumber, "Expected command name after 'cmd'."});
                }
                else
                {
                    std::size_t split = 0;
                    while (split < rest.size() && !std::isspace(static_cast<unsigned char>(rest[split])))
                        ++split;
                    Statement stmt;
                    stmt.Kind = StatementKind::Command;
                    stmt.LineNumber = lineNumber;
                    stmt.Primary = std::string(rest.substr(0, split));
                    stmt.Secondary = std::string(Trim(rest.substr(split)));
                    parsedNodes.back().Statements.push_back(std::move(stmt));
                }
            }
            else if (StartsWithKeyword(line, "if"))
            {
                const std::string_view rest = Trim(line.substr(2));
                const std::size_t gotoPos = rest.rfind("goto");
                if (gotoPos == std::string_view::npos)
                {
                    outErrors.push_back({lineNumber, "Expected 'goto <node>' in conditional jump."});
                }
                else
                {
                    const bool validLeft = gotoPos > 0 && std::isspace(static_cast<unsigned char>(rest[gotoPos - 1]));
                    const bool validRight = gotoPos + 4 < rest.size() &&
                        std::isspace(static_cast<unsigned char>(rest[gotoPos + 4]));
                    if (!validLeft || !validRight)
                    {
                        outErrors.push_back({lineNumber, "Malformed 'if <expr> goto <node>' statement."});
                    }
                    else
                    {
                        const std::string_view expr = Trim(rest.substr(0, gotoPos));
                        const std::string_view target = Trim(rest.substr(gotoPos + 4));
                        std::string exprError;
                        if (!ValidateExpressionSyntax(expr, exprError))
                        {
                            outErrors.push_back({lineNumber, "Invalid condition in 'if': " + exprError});
                        }
                        else if (!IsValidIdentifier(target))
                        {
                            outErrors.push_back({lineNumber, "Invalid jump target '" + std::string(target) + "'."});
                        }
                        else
                        {
                            Statement stmt;
                            stmt.Kind = StatementKind::ConditionalJump;
                            stmt.LineNumber = lineNumber;
                            stmt.Primary = std::string(target);
                            stmt.Expression = std::string(expr);
                            parsedNodes.back().Statements.push_back(std::move(stmt));
                            targetRefs.push_back({lineNumber, std::string(target)});
                        }
                    }
                }
            }
            else if (StartsWithKeyword(line, "goto"))
            {
                const std::string_view target = Trim(line.substr(4));
                if (!IsValidIdentifier(target))
                {
                    outErrors.push_back({lineNumber, "Invalid jump target '" + std::string(target) + "'."});
                }
                else
                {
                    Statement stmt;
                    stmt.Kind = StatementKind::Jump;
                    stmt.LineNumber = lineNumber;
                    stmt.Primary = std::string(target);
                    parsedNodes.back().Statements.push_back(std::move(stmt));
                    targetRefs.push_back({lineNumber, std::string(target)});
                }
            }
            else if (line.front() == '*')
            {
                const std::string_view rest = Trim(line.substr(1));
                const std::size_t arrowPos = rest.rfind("->");
                if (arrowPos == std::string_view::npos)
                {
                    outErrors.push_back({lineNumber, "Expected '-> <target_node>' in choice statement."});
                }
                else
                {
                    const std::string_view left = Trim(rest.substr(0, arrowPos));
                    const std::string_view target = Trim(rest.substr(arrowPos + 2));
                    if (!IsValidIdentifier(target))
                    {
                        outErrors.push_back({lineNumber, "Invalid choice target '" + std::string(target) + "'."});
                    }
                    else
                    {
                        std::string_view choiceText = left;
                        std::string_view conditionExpr;
                        const std::size_t ifPos = left.rfind(" if ");
                        if (ifPos != std::string_view::npos)
                        {
                            choiceText = Trim(left.substr(0, ifPos));
                            conditionExpr = Trim(left.substr(ifPos + 4));
                            std::string exprError;
                            if (!ValidateExpressionSyntax(conditionExpr, exprError))
                            {
                                outErrors.push_back({lineNumber, "Invalid choice condition: " + exprError});
                                choiceText = {};
                            }
                        }
                        if (choiceText.empty())
                        {
                            if (ifPos == std::string_view::npos)
                                outErrors.push_back({lineNumber, "Choice text cannot be empty."});
                        }
                        else
                        {
                            Statement stmt;
                            stmt.Kind = StatementKind::Choice;
                            stmt.LineNumber = lineNumber;
                            stmt.Primary = UnescapeOrKeep(choiceText);
                            stmt.Secondary = std::string(target);
                            stmt.Expression = std::string(conditionExpr);
                            parsedNodes.back().Statements.push_back(std::move(stmt));
                            targetRefs.push_back({lineNumber, std::string(target)});
                        }
                    }
                }
            }
            else if (line == "end")
            {
                Statement stmt;
                stmt.Kind = StatementKind::End;
                stmt.LineNumber = lineNumber;
                parsedNodes.back().Statements.push_back(std::move(stmt));
            }
            else
            {
                Statement stmt;
                stmt.Kind = StatementKind::Line;
                stmt.LineNumber = lineNumber;
                const std::size_t colonPos = line.find(':');
                if (colonPos != std::string_view::npos && colonPos > 0)
                {
                    stmt.Primary = std::string(Trim(line.substr(0, colonPos)));
                    stmt.Secondary = std::string(Trim(line.substr(colonPos + 1)));
                }
                else
                {
                    stmt.Secondary = std::string(line);
                }
                parsedNodes.back().Statements.push_back(std::move(stmt));
            }
        }

        if (newlinePos == std::string_view::npos)
            break;
        cursor = newlinePos + 1;
    }

    if (parsedNodes.empty() && outErrors.empty())
    {
        outErrors.push_back({1, "Dialogue script defines no nodes."});
    }

    for (const PendingTargetRef& ref : targetRefs)
    {
        if (parsedLookup.find(ref.Target) == parsedLookup.end())
        {
            outErrors.push_back({ref.LineNumber, "Unknown target node '" + ref.Target + "'."});
        }
    }

    if (!outErrors.empty())
        return false;

    m_Nodes = std::move(parsedNodes);
    m_NodeLookup = std::move(parsedLookup);
    m_InitialAssignments = std::move(initialAssignments);
    m_InitialAssignmentLines = std::move(initialAssignmentLines);
    ClearRuntimeState();
    return true;
}

void DialogueVm::ClearRuntimeState()
{
    m_Variables.clear();
    m_VisitCounts.clear();
    m_ExecutionLog.clear();
    m_CommandLog.clear();
    m_AvailableChoices.clear();
    m_CurrentLine = {};
    m_CurrentNodeIndex = 0;
    m_NextStatementIndex = 0;
    m_ChoiceBlockStartIndex = 0;
    m_ChoiceBlockEndIndex = 0;
    m_CurrentNodeName.clear();
    m_HasCurrentLine = false;
    m_Finished = true;
    m_Started = false;

    for (std::size_t i = 0; i < m_InitialAssignments.size(); ++i)
    {
        const DialogueExpressionResult res =
            EvaluateDialogueExpression(m_InitialAssignments[i].second, m_Variables);
        if (res.Ok)
        {
            m_Variables[m_InitialAssignments[i].first] = res.Value;
        }
        else
        {
            AppendLog(DialogueLogKind::Error,
                      "Initial set failed for '" + m_InitialAssignments[i].first + "': " + res.Error,
                      m_InitialAssignmentLines[i]);
        }
    }
}

bool DialogueVm::Start(std::string_view entryNode)
{
    if (m_Nodes.empty())
        return false;

    ClearRuntimeState();

    std::size_t targetIndex = 0;
    if (!entryNode.empty())
    {
        const auto it = m_NodeLookup.find(std::string(entryNode));
        if (it == m_NodeLookup.end())
        {
            AppendLog(DialogueLogKind::Error, "Entry node '" + std::string(entryNode) + "' not found.", 0);
            return false;
        }
        targetIndex = it->second;
    }

    m_Started = true;
    m_Finished = false;
    EnterNode(targetIndex, false);
    PumpStatements();
    return true;
}

bool DialogueVm::Reset()
{
    if (m_Nodes.empty())
        return false;
    return Start();
}

bool DialogueVm::Advance()
{
    if (!m_Started || m_Finished)
        return false;

    if (!m_AvailableChoices.empty())
        return false;

    if (m_ChoiceBlockEndIndex > m_NextStatementIndex)
        m_NextStatementIndex = m_ChoiceBlockEndIndex;
    m_ChoiceBlockStartIndex = 0;
    m_ChoiceBlockEndIndex = 0;
    m_HasCurrentLine = false;
    PumpStatements();
    return true;
}

bool DialogueVm::Choose(std::size_t availableChoiceIndex)
{
    if (!m_Started || m_Finished)
        return false;
    if (availableChoiceIndex >= m_AvailableChoices.size())
        return false;

    const DialogueChoiceOption chosen = m_AvailableChoices[availableChoiceIndex];
    AppendLog(DialogueLogKind::ChoiceSelected,
              chosen.Text + " -> " + chosen.TargetNode,
              chosen.LineNumber);

    const auto it = m_NodeLookup.find(chosen.TargetNode);
    if (it == m_NodeLookup.end())
    {
        AppendLog(DialogueLogKind::Error,
                  "Choice target '" + chosen.TargetNode + "' not found.",
                  chosen.LineNumber);
        m_Finished = true;
        return false;
    }

    m_AvailableChoices.clear();
    m_ChoiceBlockStartIndex = 0;
    m_ChoiceBlockEndIndex = 0;
    m_HasCurrentLine = false;
    EnterNode(it->second, true);
    PumpStatements();
    return true;
}

std::size_t DialogueVm::GetVisitCount(std::string_view nodeName) const
{
    const auto it = m_VisitCounts.find(std::string(nodeName));
    if (it == m_VisitCounts.end())
        return 0;
    return it->second;
}

const DialogueValue* DialogueVm::GetVariable(std::string_view name) const
{
    const auto it = m_Variables.find(std::string(name));
    if (it == m_Variables.end())
        return nullptr;
    return &it->second;
}

void DialogueVm::SetVariable(std::string name, DialogueValue value)
{
    m_Variables[std::move(name)] = std::move(value);
}

void DialogueVm::RefreshAvailableChoices()
{
    if (!m_Started || m_Finished || m_ChoiceBlockEndIndex <= m_ChoiceBlockStartIndex)
        return;
    CollectFollowingChoices(m_CurrentNodeIndex, m_ChoiceBlockStartIndex);
}

std::vector<std::string> DialogueVm::GetNodeNames() const
{
    std::vector<std::string> names;
    names.reserve(m_Nodes.size());
    for (const Node& node : m_Nodes)
        names.push_back(node.Name);
    return names;
}

bool DialogueVm::EnterNode(std::size_t nodeIndex, bool logJump)
{
    if (nodeIndex >= m_Nodes.size())
        return false;

    const Node& node = m_Nodes[nodeIndex];
    m_CurrentNodeIndex = nodeIndex;
    m_NextStatementIndex = 0;
    m_ChoiceBlockStartIndex = 0;
    m_ChoiceBlockEndIndex = 0;
    m_CurrentNodeName = node.Name;
    m_VisitCounts[node.Name] += 1;

    if (logJump)
        AppendLog(DialogueLogKind::Jump, node.Name, node.LineNumber);
    AppendLog(DialogueLogKind::EnterNode, node.Name, node.LineNumber);
    return true;
}

void DialogueVm::CollectFollowingChoices(std::size_t nodeIndex, std::size_t startIndex)
{
    m_AvailableChoices.clear();
    m_ChoiceBlockStartIndex = startIndex;
    m_ChoiceBlockEndIndex = startIndex;

    const Node& node = m_Nodes[nodeIndex];
    std::size_t idx = startIndex;
    while (idx < node.Statements.size() && node.Statements[idx].Kind == StatementKind::Choice)
    {
        const Statement& stmt = node.Statements[idx];
        bool eligible = true;
        if (!stmt.Expression.empty())
        {
            const DialogueExpressionResult res = EvaluateDialogueExpression(stmt.Expression, m_Variables);
            if (!res.Ok)
            {
                AppendLog(DialogueLogKind::Error,
                          "Choice condition error: " + res.Error,
                          stmt.LineNumber);
                eligible = false;
            }
            else
            {
                eligible = res.Value.AsBool();
            }
        }
        if (eligible)
        {
            DialogueChoiceOption opt;
            opt.AvailableIndex = m_AvailableChoices.size();
            opt.Text = stmt.Primary;
            opt.TargetNode = stmt.Secondary;
            opt.LineNumber = stmt.LineNumber;
            m_AvailableChoices.push_back(std::move(opt));
        }
        ++idx;
    }
    m_ChoiceBlockEndIndex = idx;
}

void DialogueVm::PumpStatements()
{
    int silentSteps = 0;
    while (!m_Finished)
    {
        if (m_CurrentNodeIndex >= m_Nodes.size())
        {
            m_Finished = true;
            m_HasCurrentLine = false;
            m_AvailableChoices.clear();
            AppendLog(DialogueLogKind::End, "conversation ended", 0);
            return;
        }

        const Node& node = m_Nodes[m_CurrentNodeIndex];
        if (m_NextStatementIndex >= node.Statements.size())
        {
            m_Finished = true;
            m_HasCurrentLine = false;
            m_AvailableChoices.clear();
            AppendLog(DialogueLogKind::End, "reached end of node " + node.Name, node.LineNumber);
            return;
        }

        const Statement& stmt = node.Statements[m_NextStatementIndex];
        if (stmt.Kind == StatementKind::Line)
        {
            m_CurrentLine.NodeName = node.Name;
            m_CurrentLine.Speaker = stmt.Primary;
            m_CurrentLine.RawText = stmt.Secondary;
            m_CurrentLine.Text = InterpolateText(stmt.Secondary);
            m_CurrentLine.LineNumber = stmt.LineNumber;
            m_HasCurrentLine = true;
            ++m_NextStatementIndex;

            const std::string detail = m_CurrentLine.Speaker.empty()
                ? m_CurrentLine.Text
                : (m_CurrentLine.Speaker + ": " + m_CurrentLine.Text);
            AppendLog(DialogueLogKind::ShowLine, detail, stmt.LineNumber);

            if (m_NextStatementIndex < node.Statements.size() &&
                node.Statements[m_NextStatementIndex].Kind == StatementKind::Choice)
            {
                CollectFollowingChoices(m_CurrentNodeIndex, m_NextStatementIndex);
            }
            else
            {
                m_AvailableChoices.clear();
                m_ChoiceBlockStartIndex = 0;
                m_ChoiceBlockEndIndex = 0;
            }
            return;
        }

        if (stmt.Kind == StatementKind::Choice)
        {
            CollectFollowingChoices(m_CurrentNodeIndex, m_NextStatementIndex);
            if (!m_AvailableChoices.empty())
            {
                return;
            }
            // All choices in this block were filtered out; fall through past the block.
            m_NextStatementIndex = m_ChoiceBlockEndIndex;
            m_ChoiceBlockStartIndex = 0;
            m_ChoiceBlockEndIndex = 0;
            continue;
        }

        if (++silentSteps > kMaxSilentSteps)
        {
            AppendLog(DialogueLogKind::Error,
                      "Exceeded maximum consecutive silent steps (possible jump loop).",
                      stmt.LineNumber);
            m_Finished = true;
            m_HasCurrentLine = false;
            m_AvailableChoices.clear();
            return;
        }

        if (stmt.Kind == StatementKind::Set)
        {
            const DialogueExpressionResult res = EvaluateDialogueExpression(stmt.Expression, m_Variables);
            if (res.Ok)
            {
                m_Variables[stmt.Primary] = res.Value;
                AppendLog(DialogueLogKind::SetVariable,
                          stmt.Primary + " = " + res.Value.ToDisplayString(),
                          stmt.LineNumber);
            }
            else
            {
                AppendLog(DialogueLogKind::Error,
                          "Failed to evaluate 'set " + stmt.Primary + "': " + res.Error,
                          stmt.LineNumber);
            }
            ++m_NextStatementIndex;
            continue;
        }

        if (stmt.Kind == StatementKind::Command)
        {
            DialogueCommandEvent event;
            event.Name = stmt.Primary;
            event.Payload = InterpolateText(stmt.Secondary);
            event.NodeName = node.Name;
            event.LineNumber = stmt.LineNumber;
            m_CommandLog.push_back(event);
            AppendLog(DialogueLogKind::Command,
                      event.Payload.empty() ? event.Name : (event.Name + " " + event.Payload),
                      stmt.LineNumber);
            if (m_CommandCallback)
                m_CommandCallback(event);
            ++m_NextStatementIndex;
            continue;
        }

        if (stmt.Kind == StatementKind::Jump)
        {
            const auto it = m_NodeLookup.find(stmt.Primary);
            if (it == m_NodeLookup.end())
            {
                AppendLog(DialogueLogKind::Error,
                          "Jump target '" + stmt.Primary + "' not found.",
                          stmt.LineNumber);
                m_Finished = true;
                return;
            }
            EnterNode(it->second, true);
            continue;
        }

        if (stmt.Kind == StatementKind::ConditionalJump)
        {
            const DialogueExpressionResult res = EvaluateDialogueExpression(stmt.Expression, m_Variables);
            if (!res.Ok)
            {
                AppendLog(DialogueLogKind::Error,
                          "Conditional jump error: " + res.Error,
                          stmt.LineNumber);
                ++m_NextStatementIndex;
                continue;
            }
            if (res.Value.AsBool())
            {
                const auto it = m_NodeLookup.find(stmt.Primary);
                if (it == m_NodeLookup.end())
                {
                    AppendLog(DialogueLogKind::Error,
                              "Jump target '" + stmt.Primary + "' not found.",
                              stmt.LineNumber);
                    m_Finished = true;
                    return;
                }
                EnterNode(it->second, true);
                continue;
            }
            ++m_NextStatementIndex;
            continue;
        }

        if (stmt.Kind == StatementKind::End)
        {
            m_Finished = true;
            m_HasCurrentLine = false;
            m_AvailableChoices.clear();
            AppendLog(DialogueLogKind::End, "end", stmt.LineNumber);
            return;
        }
    }
}

std::string DialogueVm::InterpolateText(std::string_view raw) const
{
    std::string out;
    out.reserve(raw.size());
    std::size_t pos = 0;
    while (pos < raw.size())
    {
        if (raw[pos] == '{')
        {
            const std::size_t close = raw.find('}', pos + 1);
            if (close != std::string_view::npos)
            {
                const std::string_view key = Trim(raw.substr(pos + 1, close - pos - 1));
                if (IsValidIdentifier(key))
                {
                    const auto it = m_Variables.find(std::string(key));
                    if (it != m_Variables.end())
                        out += it->second.ToDisplayString();
                    else
                        out += "false";
                    pos = close + 1;
                    continue;
                }
            }
        }
        out.push_back(raw[pos]);
        ++pos;
    }
    return out;
}

void DialogueVm::AppendLog(DialogueLogKind kind, std::string detail, int lineNumber)
{
    DialogueLogEntry entry;
    entry.Kind = kind;
    entry.NodeName = m_CurrentNodeName;
    entry.Detail = std::move(detail);
    entry.LineNumber = lineNumber;
    m_ExecutionLog.push_back(std::move(entry));
}

} // namespace GameEngine::DialogueAndCutscenes
