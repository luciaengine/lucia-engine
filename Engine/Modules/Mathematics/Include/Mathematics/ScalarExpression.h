#pragma once

#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"

#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::Mathematics
{

/// A scalar formula in u and v, with forward derivatives in both coordinates.
class ScalarExpression
{
public:
    struct Sample
    {
        float Value;
        float Du;
        float Dv;
    };

    /// Parse finite literals, arithmetic, parentheses and sin/cos/exp.
    static std::optional<ScalarExpression> Parse(std::string_view text, std::string& error)
    {
        constexpr size_t kMaxSourceSize = 1024;
        if (text.empty() || text.size() > kMaxSourceSize)
        {
            error = "Enter an expression of 1 to 1024 characters.";
            return std::nullopt;
        }
        ScalarExpression expression;
        Parser parser{text, expression.m_Code};
        if (!parser.Sum(0) || !parser.AtEnd())
        {
            error = "Invalid expression at character " + std::to_string(parser.Offset + 1) +
                    ". Use u, v, numbers, arithmetic, sin, cos or exp.";
            return std::nullopt;
        }
        error.clear();
        return expression;
    }

    /// Evaluate the formula and its partials. Nonfinite results return zero.
    Sample Evaluate(float u, float v) const
    {
        std::array<Sample, kMaxInstructions> stack;
        size_t count = 0;
        for (const Instruction& instruction : m_Code)
        {
            switch (instruction.Operation)
            {
            case Op::Literal: stack[count++] = {instruction.Number, 0, 0}; break;
            case Op::U: stack[count++] = {u, 1, 0}; break;
            case Op::V: stack[count++] = {v, 0, 1}; break;
            case Op::Negate:
            {
                auto& a = stack[count - 1];
                a = {-a.Value, -a.Du, -a.Dv};
                break;
            }
            case Op::Sin:
            case Op::Cos:
            case Op::Exp:
            {
                auto& a = stack[count - 1];
                const float value = instruction.Operation == Op::Sin ? std::sin(a.Value) :
                    instruction.Operation == Op::Cos ? std::cos(a.Value) : std::exp(a.Value);
                const float slope = instruction.Operation == Op::Sin ? std::cos(a.Value) :
                    instruction.Operation == Op::Cos ? -std::sin(a.Value) : value;
                a = {value, slope * a.Du, slope * a.Dv};
                break;
            }
            default:
            {
                const Sample b = stack[--count];
                auto& a = stack[count - 1];
                switch (instruction.Operation)
                {
                case Op::Add: a = {a.Value + b.Value, a.Du + b.Du, a.Dv + b.Dv}; break;
                case Op::Subtract: a = {a.Value - b.Value, a.Du - b.Du, a.Dv - b.Dv}; break;
                case Op::Multiply:
                    a = {a.Value * b.Value, a.Du * b.Value + a.Value * b.Du, a.Dv * b.Value + a.Value * b.Dv};
                    break;
                case Op::Divide:
                {
                    const float value = a.Value / b.Value;
                    a = {value, (a.Du - value * b.Du) / b.Value, (a.Dv - value * b.Dv) / b.Value};
                    break;
                }
                default: break;
                }
                break;
            }
            }
        }
        const Sample result = stack[0];
        if (!std::isfinite(result.Value) || !std::isfinite(result.Du) || !std::isfinite(result.Dv))
            return {0, 0, 0};
        return result;
    }

    /// Append GLSL temporaries and return a vec3 name containing value, du and dv.
    std::string EmitGlsl(std::string& body, const std::string& prefix, const std::string& uv) const
    {
        std::vector<std::string> stack;
        const std::string coordinates = prefix + "_uv";
        body += "vec2 " + coordinates + " = " + uv + ";\n";
        size_t index = 0;
        for (const Instruction& instruction : m_Code)
        {
            std::string value;
            switch (instruction.Operation)
            {
            case Op::Literal:
            {
                std::string literal = FormatFloat(instruction.Number);
                if (literal.find_first_of(".eE") == std::string::npos)
                    literal += ".0";
                value = "vec3(" + literal + ", 0.0, 0.0)";
                break;
            }
            case Op::U: value = "vec3(" + coordinates + ".x, 1.0, 0.0)"; break;
            case Op::V: value = "vec3(" + coordinates + ".y, 0.0, 1.0)"; break;
            case Op::Negate:
            case Op::Sin:
            case Op::Cos:
            case Op::Exp:
            {
                const auto a = std::move(stack.back());
                stack.pop_back();
                switch (instruction.Operation)
                {
                case Op::Negate: value = "-" + a; break;
                case Op::Sin: value = "vec3(sin(" + a + ".x), cos(" + a + ".x) * " + a + ".yz)"; break;
                case Op::Cos: value = "vec3(cos(" + a + ".x), -sin(" + a + ".x) * " + a + ".yz)"; break;
                default: value = "exp(" + a + ".x) * vec3(1.0, " + a + ".yz)"; break;
                }
                break;
            }
            default:
            {
                const auto b = std::move(stack.back());
                stack.pop_back();
                const auto a = std::move(stack.back());
                stack.pop_back();
                switch (instruction.Operation)
                {
                case Op::Add: value = a + " + " + b; break;
                case Op::Subtract: value = a + " - " + b; break;
                case Op::Multiply:
                    value = "vec3(" + a + ".x * " + b + ".x, " + a + ".yz * " + b + ".x + " + a + ".x * " + b + ".yz)";
                    break;
                default:
                {
                    const std::string quotient = prefix + "_quotient" + std::to_string(index);
                    body += "float " + quotient + " = " + a + ".x / " + b + ".x;\n";
                    value = "vec3(" + quotient + ", (" + a + ".yz - " + quotient + " * " + b + ".yz) / " + b + ".x)";
                    break;
                }
                }
                break;
            }
            }
            stack.push_back(prefix + "_expr" + std::to_string(index++));
            body += "vec3 " + stack.back() + " = " + value + ";\n";
        }
        const auto& result = stack.back();
        body += "if (any(isnan(" + result + ")) || any(isinf(" + result + "))) " + result + " = vec3(0.0);\n";
        return result;
    }

private:
    ScalarExpression() = default;

    enum class Op { Literal, U, V, Negate, Sin, Cos, Exp, Add, Subtract, Multiply, Divide };
    struct Instruction
    {
        Op Operation;
        float Number = 0;
    };
    static constexpr size_t kMaxInstructions = 128;
    static constexpr size_t kMaxDepth = 32;

    struct Parser
    {
        std::string_view Text;
        std::vector<Instruction>& Code;
        size_t Offset = 0;

        bool Append(Op operation, float number = 0)
        {
            if (Code.size() == kMaxInstructions)
                return false;
            Code.push_back({operation, number});
            return true;
        }

        char Peek()
        {
            while (Offset < Text.size() && std::string_view(" \t\r\n").find(Text[Offset]) != std::string_view::npos)
                ++Offset;
            return Offset < Text.size() ? Text[Offset] : '\0';
        }

        bool AtEnd() { Peek(); return Offset == Text.size(); }

        bool Take(char token)
        {
            if (Peek() != token)
                return false;
            ++Offset;
            return true;
        }

        bool Sum(size_t depth)
        {
            if (!Product(depth))
                return false;
            while (Peek() == '+' || Peek() == '-')
            {
                const auto op = Text[Offset++] == '+' ? Op::Add : Op::Subtract;
                if (!Product(depth) || !Append(op))
                    return false;
            }
            return true;
        }

        bool Product(size_t depth)
        {
            if (!Atom(depth))
                return false;
            while (Peek() == '*' || Peek() == '/')
            {
                const auto op = Text[Offset++] == '*' ? Op::Multiply : Op::Divide;
                if (!Atom(depth) || !Append(op))
                    return false;
            }
            return true;
        }

        bool Atom(size_t depth)
        {
            if (depth == kMaxDepth)
                return false;
            if (Take('+'))
                return Atom(depth + 1);
            if (Take('-'))
                return Atom(depth + 1) && Append(Op::Negate);
            if (Take('('))
                return Sum(depth + 1) && Take(')');
            if (Take('u'))
                return Append(Op::U);
            if (Take('v'))
                return Append(Op::V);

            const auto remaining = Text.substr(Offset);
            const auto function = remaining.substr(0, 3);
            if (function == "sin" || function == "cos" || function == "exp")
            {
                Offset += function.size();
                const Op op = function == "sin" ? Op::Sin : function == "cos" ? Op::Cos : Op::Exp;
                return Take('(') && Sum(depth + 1) && Take(')') && Append(op);
            }
            float number = 0;
            size_t consumed = 0;
            if (ParseFloat(remaining, number, consumed) != ParseNumberStatus::Ok || !std::isfinite(number) ||
                remaining.find_first_of("xXpP") < consumed)
                return false;
            Offset += consumed;
            return Append(Op::Literal, number);
        }
    };

    std::vector<Instruction> m_Code;
};

} // namespace GameEngine::Mathematics
