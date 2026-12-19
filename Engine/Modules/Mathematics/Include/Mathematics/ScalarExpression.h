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

/// A scalar program in u and v, with forward derivatives in both coordinates.
class ScalarExpression
{
public:
    struct Sample
    {
        float Value;
        float Du;
        float Dv;
    };

    /// Parse an expression or a sequence of locals, branches and bounded repeats ending in return.
    static std::optional<ScalarExpression> Parse(std::string_view text, std::string& error)
    {
        if (text.empty() || text.size() > kMaxSourceSize)
        {
            error = "Enter a formula of 1 to " + std::to_string(kMaxSourceSize) + " characters.";
            return std::nullopt;
        }
        ScalarExpression expression;
        Parser parser{text, expression, {}, 0, 0, 1, {}};
        if (!parser.Program() || !parser.AtEnd())
        {
            error = "Formula character " + std::to_string(parser.Offset + 1) + ": ";
            error += parser.Error.empty() ? "Check the expression or statement." : parser.Error;
            return std::nullopt;
        }
        error.clear();
        return expression;
    }

    /// Evaluate the selected branches and differentiate the operations they execute.
    Sample Evaluate(float u, float v) const
    {
        std::array<Sample, kMaxInstructions> stack;
        std::array<Sample, kMaxLocals> locals;
        std::array<size_t, kMaxControlDepth> remaining;
        size_t count = 0;
        size_t loopDepth = 0;
        for (size_t pc = 0; pc < m_Code.size(); ++pc)
        {
            const Instruction& instruction = m_Code[pc];
            switch (instruction.Operation)
            {
            case Op::Literal: stack[count++] = {instruction.Number, 0, 0}; break;
            case Op::U: stack[count++] = {u, 1, 0}; break;
            case Op::V: stack[count++] = {v, 0, 1}; break;
            case Op::Load: stack[count++] = locals[instruction.Index]; break;
            case Op::Store: locals[instruction.Index] = stack[--count]; break;
            case Op::Negate:
            case Op::Sin:
            case Op::Cos:
            case Op::Exp:
                stack[count - 1] = EvaluateUnary(instruction.Operation, stack[count - 1]);
                break;
            case Op::Add:
            case Op::Subtract:
            case Op::Multiply:
            case Op::Divide:
            {
                const Sample right = stack[--count];
                if (instruction.Operation == Op::Divide && right.Value == 0.0f)
                    return {0, 0, 0};
                stack[count - 1] = EvaluateBinary(instruction.Operation, stack[count - 1], right);
                break;
            }
            case Op::If:
            {
                const float right = stack[--count].Value;
                const float left = stack[--count].Value;
                if (!Compare(instruction.Predicate, left, right))
                    pc = instruction.Index;
                break;
            }
            case Op::Else: pc = instruction.Index; break;
            case Op::EndIf: break;
            case Op::Repeat: remaining[loopDepth++] = instruction.Index; break;
            case Op::EndRepeat:
                if (--remaining[loopDepth - 1] > 0)
                    pc = instruction.Index;
                else
                    --loopDepth;
                break;
            case Op::Return:
            {
                const Sample result = stack[--count];
                if (std::isfinite(result.Value) && std::isfinite(result.Du) && std::isfinite(result.Dv))
                    return result;
                return {0, 0, 0};
            }
            }
        }
        return {0, 0, 0};
    }

    /// Append GLSL statements and return a vec3 name containing value, du and dv.
    std::string EmitGlsl(std::string& body, const std::string& prefix, const std::string& uv) const
    {
        return Emit(body, prefix, uv, false);
    }

    /// Append WGSL statements and return a vec3<f32> name containing value, du and dv.
    std::string EmitWgsl(std::string& body, const std::string& prefix, const std::string& uv) const
    {
        return Emit(body, prefix, uv, true);
    }

private:
    ScalarExpression() = default;

    enum class Op
    {
        Literal, U, V, Load, Store, Negate, Sin, Cos, Exp, Add, Subtract, Multiply, Divide,
        If, Else, EndIf, Repeat, EndRepeat, Return
    };
    enum class Comparison { Less, LessEqual, Greater, GreaterEqual, Equal, NotEqual };

    struct Instruction
    {
        Op Operation;
        float Number = 0;
        size_t Index = 0;
        Comparison Predicate = Comparison::Less;
    };

    static constexpr size_t kMaxSourceSize = 4096;
    static constexpr size_t kMaxInstructions = 256;
    static constexpr size_t kMaxExpressionDepth = 32;
    static constexpr size_t kMaxControlDepth = 8;
    static constexpr size_t kMaxLocals = 32;
    static constexpr size_t kMaxRepeatCount = 32;
    static constexpr size_t kMaxExecutedInstructions = 4096;

    static Sample EvaluateUnary(Op op, Sample a)
    {
        if (op == Op::Negate)
            return {-a.Value, -a.Du, -a.Dv};
        const float value = op == Op::Sin ? std::sin(a.Value) : op == Op::Cos ? std::cos(a.Value) : std::exp(a.Value);
        const float slope = op == Op::Sin ? std::cos(a.Value) : op == Op::Cos ? -std::sin(a.Value) : value;
        return {value, slope * a.Du, slope * a.Dv};
    }

    static Sample EvaluateBinary(Op op, Sample a, Sample b)
    {
        switch (op)
        {
        case Op::Add: return {a.Value + b.Value, a.Du + b.Du, a.Dv + b.Dv};
        case Op::Subtract: return {a.Value - b.Value, a.Du - b.Du, a.Dv - b.Dv};
        case Op::Multiply: return {a.Value * b.Value, a.Du * b.Value + a.Value * b.Du, a.Dv * b.Value + a.Value * b.Dv};
        default:
        {
            const float value = a.Value / b.Value;
            return {value, (a.Du - value * b.Du) / b.Value, (a.Dv - value * b.Dv) / b.Value};
        }
        }
    }

    static bool Compare(Comparison comparison, float left, float right)
    {
        switch (comparison)
        {
        case Comparison::Less: return left < right;
        case Comparison::LessEqual: return left <= right;
        case Comparison::Greater: return left > right;
        case Comparison::GreaterEqual: return left >= right;
        case Comparison::Equal: return left == right;
        case Comparison::NotEqual: return left != right;
        }
        return false;
    }

    static const char* ComparisonToken(Comparison comparison)
    {
        switch (comparison)
        {
        case Comparison::Less: return "<";
        case Comparison::LessEqual: return "<=";
        case Comparison::Greater: return ">";
        case Comparison::GreaterEqual: return ">=";
        case Comparison::Equal: return "==";
        case Comparison::NotEqual: return "!=";
        }
        return "<";
    }

    static std::string Literal(float value)
    {
        std::string literal = FormatFloat(value);
        if (literal.find_first_of(".eE") == std::string::npos)
            literal += ".0";
        return literal;
    }

    struct Emitter
    {
        std::string& Body;
        const std::string& Prefix;
        bool Wgsl;
        std::vector<std::string> Stack;

        const char* VectorType() const { return Wgsl ? "vec3<f32>" : "vec3"; }

        std::string Local(size_t slot) const
        {
            return Prefix + "_local" + std::to_string(slot);
        }

        void Define(const std::string& name, const char* type, const std::string& value, bool mutableValue = false)
        {
            if (Wgsl)
                Body += std::string(mutableValue ? "var " : "let ") + name + ": " + type + " = " + value + ";\n";
            else
                Body += std::string(type) + " " + name + " = " + value + ";\n";
        }

        std::string Pop()
        {
            auto value = std::move(Stack.back());
            Stack.pop_back();
            return value;
        }

        std::string Unary(Op op, const std::string& a) const
        {
            const std::string vector = VectorType();
            switch (op)
            {
            case Op::Negate: return "-" + a;
            case Op::Sin: return vector + "(sin(" + a + ".x), cos(" + a + ".x) * " + a + ".yz)";
            case Op::Cos: return vector + "(cos(" + a + ".x), -sin(" + a + ".x) * " + a + ".yz)";
            default: return "exp(" + a + ".x) * " + vector + "(1.0, " + a + ".yz)";
            }
        }

        std::string Binary(Op op, const std::string& a, const std::string& b, size_t index)
        {
            const std::string vector = VectorType();
            switch (op)
            {
            case Op::Add: return a + " + " + b;
            case Op::Subtract: return a + " - " + b;
            case Op::Multiply:
                return vector + "(" + a + ".x * " + b + ".x, " + a + ".yz * " + b + ".x + " + a + ".x * " + b + ".yz)";
            default:
            {
                const std::string quotient = Prefix + "_quotient" + std::to_string(index);
                const std::string denominator = Prefix + "_denominator" + std::to_string(index);
                const std::string nonzero = b + ".x != 0.0";
                Body += Prefix + "_valid = " + Prefix + "_valid && (" + nonzero + ");\n";
                Define(denominator, Wgsl ? "f32" : "float",
                       Wgsl ? "select(1.0, " + b + ".x, " + nonzero + ")"
                            : "(" + nonzero + " ? " + b + ".x : 1.0)");
                Define(quotient, Wgsl ? "f32" : "float", a + ".x / " + denominator);
                return vector + "(" + quotient + ", (" + a + ".yz - " + quotient + " * " + b + ".yz) / " + denominator + ")";
            }
            }
        }

        void BeginRepeat(size_t index, size_t iterations)
        {
            const std::string counter = Prefix + "_loop" + std::to_string(index);
            const std::string count = std::to_string(iterations) + "u";
            const std::string init = Wgsl ? "var " + counter + ": u32" : "uint " + counter;
            Body += "for (" + init + " = 0u; " + counter + " < " + count + "; " + counter + " += 1u) {\n";
        }

        void EmitInstruction(const Instruction& instruction, size_t index, const std::string& coordinates,
                             const std::string& result)
        {
            std::string value;
            const std::string vector = VectorType();
            switch (instruction.Operation)
            {
            case Op::Literal: value = vector + "(" + Literal(instruction.Number) + ", 0.0, 0.0)"; break;
            case Op::U: value = vector + "(" + coordinates + ".x, 1.0, 0.0)"; break;
            case Op::V: value = vector + "(" + coordinates + ".y, 0.0, 1.0)"; break;
            case Op::Load: value = Local(instruction.Index); break;
            case Op::Store: Body += Local(instruction.Index) + " = " + Pop() + ";\n"; return;
            case Op::Negate:
            case Op::Sin:
            case Op::Cos:
            case Op::Exp:
                value = Unary(instruction.Operation, Pop());
                break;
            case Op::Add:
            case Op::Subtract:
            case Op::Multiply:
            case Op::Divide:
            {
                const auto right = Pop();
                const auto left = Pop();
                value = Binary(instruction.Operation, left, right, index);
                break;
            }
            case Op::If:
            {
                const auto right = Pop();
                const auto left = Pop();
                Body += "if (" + left + ".x " + ComparisonToken(instruction.Predicate) + " " + right + ".x) {\n";
                return;
            }
            case Op::Else: Body += "} else {\n"; return;
            case Op::EndIf:
            case Op::EndRepeat: Body += "}\n"; return;
            case Op::Repeat: BeginRepeat(index, instruction.Index); return;
            case Op::Return: Body += result + " = " + Pop() + ";\n"; return;
            }
            Stack.push_back(Prefix + "_expr" + std::to_string(index));
            Define(Stack.back(), VectorType(), value);
        }

        void Sanitize(const std::string& result)
        {
            const std::string type = Wgsl ? "vec3<u32>" : "uvec3";
            const std::string bits = Wgsl ? "bitcast<vec3<u32>>(" + result + ")" : "floatBitsToUint(" + result + ")";
            const std::string mask = type + "(0x7f800000u)";
            const std::string exponent = result + "_exponent";
            Define(exponent, type.c_str(), bits + " & " + mask);
            const std::string nonFinite = Wgsl ? exponent + " == " + mask : "equal(" + exponent + ", " + mask + ")";
            Body += "if (!" + Prefix + "_valid || any(" + nonFinite + ")) { " + result + " = " +
                    VectorType() + "(0.0); }\n";
        }
    };

    std::string Emit(std::string& body, const std::string& prefix, const std::string& uv, bool wgsl) const
    {
        Emitter emitter{body, prefix, wgsl, {}};
        const std::string coordinates = prefix + "_uv";
        const std::string result = prefix + "_result";
        const std::string zero = std::string(emitter.VectorType()) + "(0.0)";
        emitter.Define(coordinates, wgsl ? "vec2<f32>" : "vec2", uv);
        emitter.Define(result, emitter.VectorType(), zero, true);
        emitter.Define(prefix + "_valid", "bool", "true", true);
        for (size_t slot = 0; slot < m_LocalCount; ++slot)
            emitter.Define(emitter.Local(slot), emitter.VectorType(), zero, true);
        for (size_t index = 0; index < m_Code.size(); ++index)
            emitter.EmitInstruction(m_Code[index], index, coordinates, result);
        emitter.Sanitize(result);
        return result;
    }

    struct Parser
    {
        struct Variable
        {
            std::string_view Name;
            size_t Slot;
        };

        std::string_view Text;
        ScalarExpression& ProgramOutput;
        std::vector<Variable> Variables;
        size_t Offset;
        size_t ExpandedInstructions;
        size_t Multiplier;
        std::string_view Error;

        bool Fail(std::string_view message)
        {
            if (Error.empty())
                Error = message;
            return false;
        }

        bool Append(Instruction instruction)
        {
            if (ProgramOutput.m_Code.size() == kMaxInstructions ||
                Multiplier > kMaxExecutedInstructions - ExpandedInstructions)
                return Fail("Reduce the operation count or repeat nesting.");
            ExpandedInstructions += Multiplier;
            ProgramOutput.m_Code.push_back(instruction);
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

        bool Expect(char token, std::string_view error)
        {
            return Take(token) || Fail(error);
        }

        static bool IsLetter(char ch)
        {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        }

        static bool IsDigit(char ch) { return ch >= '0' && ch <= '9'; }

        std::string_view Identifier()
        {
            if (!IsLetter(Peek()))
                return {};
            const size_t start = Offset++;
            while (Offset < Text.size() && (IsLetter(Text[Offset]) || IsDigit(Text[Offset])))
                ++Offset;
            return Text.substr(start, Offset - start);
        }

        std::string_view LookAhead()
        {
            Peek();
            const size_t start = Offset;
            const auto token = Identifier();
            Offset = start;
            return token;
        }

        bool TakeWord(std::string_view word)
        {
            if (LookAhead() != word)
                return false;
            Offset += word.size();
            return true;
        }

        std::optional<size_t> FindLocal(std::string_view name) const
        {
            for (const Variable& variable : Variables)
            {
                if (variable.Name == name)
                    return variable.Slot;
            }
            return std::nullopt;
        }

        bool Program()
        {
            const auto token = LookAhead();
            const bool statements = token == "let" || token == "if" || token == "repeat" || token == "return";
            if (!statements)
                return Sum(0) && Append({Op::Return});
            while (!TakeWord("return"))
            {
                if (AtEnd())
                    return Fail("End the program with return and a value.");
                if (!Statement(0))
                    return false;
            }
            return Sum(0) && Expect(';', "End return with a semicolon.") && Append({Op::Return});
        }

        bool Statement(size_t depth)
        {
            if (TakeWord("if"))
                return Branch(depth);
            if (TakeWord("repeat"))
                return Repeat(depth);
            if (TakeWord("let"))
                return Assignment(true);
            return Assignment(false);
        }

        bool Block(size_t depth)
        {
            if (depth == kMaxControlDepth)
                return Fail("Use at most eight nested control blocks.");
            if (!Expect('{', "Start the block with an opening brace."))
                return false;
            const size_t scope = Variables.size();
            while (!Take('}'))
            {
                if (AtEnd())
                    return Fail("Close the block with a closing brace.");
                if (!Statement(depth + 1))
                    return false;
            }
            Variables.resize(scope);
            return true;
        }

        bool Assignment(bool declare)
        {
            const auto name = Identifier();
            if (name.empty())
                return Fail("Use let, assignment, if or repeat in the block.");
            const auto previous = FindLocal(name);
            if (declare && (previous || name == "u" || name == "v" || name == "sin" || name == "cos" || name == "exp" ||
                            name == "let" || name == "if" || name == "else" || name == "repeat" || name == "return"))
                return Fail("Choose an unused local name.");
            if (!declare && !previous)
                return Fail("Declare the local with let before assigning it.");
            if (declare && ProgramOutput.m_LocalCount == kMaxLocals)
                return Fail("Use at most 32 local declarations.");
            if (!Expect('=', "Put = after the local name.") || !Sum(0) ||
                !Expect(';', "End the assignment with a semicolon."))
                return false;

            const size_t slot = declare ? ProgramOutput.m_LocalCount++ : *previous;
            if (declare)
                Variables.push_back({name, slot});
            return Append({Op::Store, 0, slot});
        }

        bool TakeAdjacentEquals()
        {
            if (Offset >= Text.size() || Text[Offset] != '=')
                return false;
            ++Offset;
            return true;
        }

        std::optional<Comparison> ReadComparison()
        {
            if (Take('<'))
                return TakeAdjacentEquals() ? Comparison::LessEqual : Comparison::Less;
            if (Take('>'))
                return TakeAdjacentEquals() ? Comparison::GreaterEqual : Comparison::Greater;
            if (Take('=') && TakeAdjacentEquals())
                return Comparison::Equal;
            if (Take('!') && TakeAdjacentEquals())
                return Comparison::NotEqual;
            return std::nullopt;
        }

        bool Branch(size_t depth)
        {
            auto& code = ProgramOutput.m_Code;
            if (!Expect('(', "Put the condition in parentheses.") || !Sum(0))
                return false;
            const auto comparison = ReadComparison();
            if (!comparison)
                return Fail("Use <, <=, >, >=, == or != in the condition.");
            if (!Sum(0) || !Expect(')', "Close the condition with a parenthesis."))
                return false;

            const size_t ifIndex = code.size();
            if (!Append({Op::If, 0, 0, *comparison}) || !Block(depth))
                return false;
            const size_t afterThen = code.size();
            code[ifIndex].Index = afterThen;
            if (TakeWord("else"))
            {
                if (!Append({Op::Else}) || !Block(depth))
                    return false;
                code[afterThen].Index = code.size();
            }
            return Append({Op::EndIf});
        }

        bool Repeat(size_t depth)
        {
            auto& code = ProgramOutput.m_Code;
            Peek();
            const size_t start = Offset;
            while (Offset < Text.size() && IsDigit(Text[Offset]))
                ++Offset;
            const auto count = ParseUnsigned(Text.substr(start, Offset - start));
            if (!count || *count == 0 || *count > kMaxRepeatCount)
                return Fail("Use a literal repeat count from 1 to 32.");

            const size_t repeatIndex = code.size();
            if (!Append({Op::Repeat, 0, static_cast<size_t>(*count)}) ||
                Multiplier > kMaxExecutedInstructions / *count)
                return Fail("Reduce the repeat nesting.");
            const size_t oldMultiplier = Multiplier;
            Multiplier *= static_cast<size_t>(*count);
            if (!Block(depth) || !Append({Op::EndRepeat, 0, repeatIndex}))
                return false;
            Multiplier = oldMultiplier;
            return true;
        }

        bool Sum(size_t depth)
        {
            if (!Product(depth))
                return false;
            while (Peek() == '+' || Peek() == '-')
            {
                const auto op = Text[Offset++] == '+' ? Op::Add : Op::Subtract;
                if (!Product(depth) || !Append({op}))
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
                if (!Atom(depth) || !Append({op}))
                    return false;
            }
            return true;
        }

        bool Number()
        {
            const size_t start = Offset;
            EatDigits();
            if (Offset < Text.size() && Text[Offset] == '.')
            {
                ++Offset;
                EatDigits();
            }
            if (Offset < Text.size() && (Text[Offset] == 'e' || Text[Offset] == 'E'))
            {
                ++Offset;
                if (Offset < Text.size() && (Text[Offset] == '+' || Text[Offset] == '-'))
                    ++Offset;
                EatDigits();
            }
            float number = 0;
            const auto token = Text.substr(start, Offset - start);
            if (!ParseStrictDecimalFloat(token, number) || !std::isfinite(number))
                return Fail("Enter a finite decimal, variable or function.");
            return Append({Op::Literal, number});
        }

        void EatDigits()
        {
            while (Offset < Text.size() && IsDigit(Text[Offset]))
                ++Offset;
        }

        bool Atom(size_t depth)
        {
            if (depth == kMaxExpressionDepth)
                return Fail("Reduce expression nesting.");
            if (Take('+'))
                return Atom(depth + 1);
            if (Take('-'))
                return Atom(depth + 1) && Append({Op::Negate});
            if (Take('('))
                return Sum(depth + 1) && Expect(')', "Close the expression with a parenthesis.");

            const auto name = Identifier();
            if (name == "u")
                return Append({Op::U});
            if (name == "v")
                return Append({Op::V});
            if (name == "sin" || name == "cos" || name == "exp")
            {
                const Op op = name == "sin" ? Op::Sin : name == "cos" ? Op::Cos : Op::Exp;
                return Expect('(', "Put the function argument in parentheses.") && Sum(depth + 1) &&
                    Expect(')', "Close the function argument with a parenthesis.") && Append({op});
            }
            if (!name.empty())
            {
                if (const auto slot = FindLocal(name))
                    return Append({Op::Load, 0, *slot});
                return Fail("Use u, v or a declared local.");
            }

            return Number();
        }
    };

    std::vector<Instruction> m_Code;
    size_t m_LocalCount = 0;
};

} // namespace GameEngine::Mathematics
