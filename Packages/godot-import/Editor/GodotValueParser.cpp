#include "GodotValueParser.h"

#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <cctype>
#include <string>
#include <vector>

namespace GameEngine::GodotImport
{
namespace
{

class ValueReader
{
public:
    explicit ValueReader(std::string_view input) : m_Input(input) {}

    void SkipWhitespaceAndComments()
    {
        while (m_Pos < m_Input.size())
        {
            const char ch = m_Input[m_Pos];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
            {
                ++m_Pos;
                continue;
            }
            if (ch == ';')
            {
                while (m_Pos < m_Input.size() && m_Input[m_Pos] != '\n')
                    ++m_Pos;
                continue;
            }
            break;
        }
    }

    bool AtEnd() const { return m_Pos >= m_Input.size(); }
    char Peek() const { return AtEnd() ? '\0' : m_Input[m_Pos]; }
    char Consume() { return AtEnd() ? '\0' : m_Input[m_Pos++]; }

    bool Match(char expected)
    {
        SkipWhitespaceAndComments();
        if (Peek() == expected)
        {
            ++m_Pos;
            return true;
        }
        return false;
    }

    bool ReadString(std::string& out)
    {
        SkipWhitespaceAndComments();
        if (Peek() != '"')
            return false;
        ++m_Pos;
        out.clear();
        while (!AtEnd())
        {
            const char ch = Consume();
            if (ch == '"')
                return true;
            if (ch == '\\' && !AtEnd())
            {
                const char esc = Consume();
                switch (esc)
                {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(esc); break;
                }
                continue;
            }
            out.push_back(ch);
        }
        return false;
    }

    std::string_view ReadIdentifier()
    {
        SkipWhitespaceAndComments();
        const size_t start = m_Pos;
        while (!AtEnd())
        {
            const unsigned char ch = static_cast<unsigned char>(m_Input[m_Pos]);
            if (std::isalnum(ch) || ch == '_' || ch == '.')
                ++m_Pos;
            else
                break;
        }
        return m_Input.substr(start, m_Pos - start);
    }

    void SkipBalanced(char openCh, char closeCh)
    {
        int depth = 1;
        while (!AtEnd() && depth > 0)
        {
            const char ch = Consume();
            if (ch == '"')
            {
                while (!AtEnd())
                {
                    const char sc = Consume();
                    if (sc == '\\' && !AtEnd())
                    {
                        Consume();
                        continue;
                    }
                    if (sc == '"')
                        break;
                }
                continue;
            }
            if (ch == openCh)
                ++depth;
            else if (ch == closeCh)
                --depth;
        }
    }

    bool ParseNumber(GodotValue& out)
    {
        SkipWhitespaceAndComments();
        const size_t start = m_Pos;
        if (Peek() == '-' || Peek() == '+')
            ++m_Pos;
        bool isFloat = false;
        size_t digits = 0;
        while (!AtEnd() && std::isdigit(static_cast<unsigned char>(Peek())))
        {
            ++m_Pos;
            ++digits;
        }
        if (Peek() == '.')
        {
            isFloat = true;
            ++m_Pos;
            while (!AtEnd() && std::isdigit(static_cast<unsigned char>(Peek())))
            {
                ++m_Pos;
                ++digits;
            }
        }
        if (digits == 0)
        {
            m_Pos = start;
            return false;
        }
        if (Peek() == 'e' || Peek() == 'E')
        {
            isFloat = true;
            ++m_Pos;
            if (Peek() == '-' || Peek() == '+')
                ++m_Pos;
            while (!AtEnd() && std::isdigit(static_cast<unsigned char>(Peek())))
                ++m_Pos;
        }
        const std::string_view token = m_Input.substr(start, m_Pos - start);
        if (isFloat)
        {
            size_t consumed = 0;
            double value = 0.0;
            if (GameEngine::ParseDouble(token, value, consumed) != ParseNumberStatus::Ok)
            {
                m_Pos = start;
                return false;
            }
            out = GodotValue::MakeFloat(value);
            return true;
        }
        const auto parsedInt = GameEngine::ParseInt(token);
        if (parsedInt)
        {
            out = GodotValue::MakeInt(*parsedInt);
            return true;
        }
        size_t consumed = 0;
        double fallback = 0.0;
        if (GameEngine::ParseDouble(token, fallback, consumed) == ParseNumberStatus::Ok)
        {
            out = GodotValue::MakeFloat(fallback);
            return true;
        }
        m_Pos = start;
        return false;
    }

    bool ParseArgList(std::vector<GodotValue>& outArgs, std::string* outError)
    {
        outArgs.clear();
        SkipWhitespaceAndComments();
        if (Match(')'))
            return true;
        while (!AtEnd())
        {
            GodotValue item;
            if (!Parse(item, outError))
                return false;
            outArgs.push_back(std::move(item));
            SkipWhitespaceAndComments();
            if (Match(','))
            {
                if (Match(')'))
                    return true;
                continue;
            }
            if (Match(')'))
                return true;
            if (outError)
                *outError = "Expected ',' or ')' in Godot constructor argument list";
            return false;
        }
        if (outError)
            *outError = "Unterminated Godot constructor argument list";
        return false;
    }

    bool ParseConstructor(std::string_view name, GodotValue& out, std::string* outError)
    {
        if (name == "Array" && Peek() == '[')
        {
            Consume();
            SkipBalanced('[', ']');
            SkipWhitespaceAndComments();
        }
        if (!Match('('))
        {
            if (outError)
                *outError = "Expected '(' after constructor name '" + std::string(name) + "'";
            return false;
        }

        const bool isTypedArray = (name == "Array");
        const bool isKnown =
            name == "Vector2" || name == "Vector2i" ||
            name == "Vector3" || name == "Vector3i" ||
            name == "Vector4" || name == "Vector4i" ||
            name == "Color" || name == "Quaternion" ||
            name == "Basis" || name == "Transform3D" ||
            name == "ExtResource" || name == "SubResource" ||
            name == "NodePath" || name == "StringName" ||
            name == "PackedStringArray" || name == "PackedFloat32Array" ||
            name == "PackedFloat64Array" || name == "PackedInt32Array" ||
            name == "PackedInt64Array" || isTypedArray;

        if (!isKnown)
        {
            SkipBalanced('(', ')');
            out = GodotValue::MakeNull();
            return true;
        }

        std::vector<GodotValue> args;
        if (!ParseArgList(args, outError))
            return false;

        if ((name == "Vector2" || name == "Vector2i") && args.size() >= 2)
        {
            out = GodotValue::MakeVec2({args[0].AsFloat(), args[1].AsFloat()});
            return true;
        }
        if ((name == "Vector3" || name == "Vector3i") && args.size() >= 3)
        {
            out = GodotValue::MakeVec3({args[0].AsFloat(), args[1].AsFloat(), args[2].AsFloat()});
            return true;
        }
        if ((name == "Vector4" || name == "Vector4i") && args.size() >= 4)
        {
            out = GodotValue::MakeVec4({args[0].AsFloat(), args[1].AsFloat(), args[2].AsFloat(), args[3].AsFloat()});
            return true;
        }
        if (name == "Color" && args.size() >= 3)
        {
            const float a = args.size() >= 4 ? args[3].AsFloat(1.0f) : 1.0f;
            out = GodotValue::MakeColor(ColorSRGB(args[0].AsFloat(), args[1].AsFloat(), args[2].AsFloat(), a));
            return true;
        }
        if (name == "Quaternion" && args.size() >= 4)
        {
            // Godot serializes Quaternion(x, y, z, w); Mathematics::Quaternion ctor takes (w, x, y, z).
            out = GodotValue::MakeQuat(Mathematics::Quaternion(
                args[3].AsFloat(1.0f), args[0].AsFloat(), args[1].AsFloat(), args[2].AsFloat()));
            return true;
        }
        if (name == "Basis" && args.size() >= 9)
        {
            GodotBasisData b;
            for (size_t i = 0; i < 9; ++i)
                b.Rows[i] = args[i].AsFloat();
            out = GodotValue::MakeBasis(b);
            return true;
        }
        if (name == "Transform3D" && args.size() >= 12)
        {
            GodotTransform3DData xf;
            for (size_t i = 0; i < 9; ++i)
                xf.Basis.Rows[i] = args[i].AsFloat();
            xf.Origin = {args[9].AsFloat(), args[10].AsFloat(), args[11].AsFloat()};
            out = GodotValue::MakeTransform3D(xf);
            return true;
        }
        if (name == "ExtResource" && !args.empty())
        {
            if (const std::string* s = args[0].TryString())
                out = GodotValue::MakeExtRef(*s);
            else if (args[0].Type == GodotValue::Kind::Int64)
                out = GodotValue::MakeExtRef(std::to_string(args[0].AsInt()));
            else
                out = GodotValue::MakeNull();
            return true;
        }
        if (name == "SubResource" && !args.empty())
        {
            if (const std::string* s = args[0].TryString())
                out = GodotValue::MakeSubRef(*s);
            else if (args[0].Type == GodotValue::Kind::Int64)
                out = GodotValue::MakeSubRef(std::to_string(args[0].AsInt()));
            else
                out = GodotValue::MakeNull();
            return true;
        }
        if ((name == "NodePath" || name == "StringName") && !args.empty())
        {
            if (const std::string* s = args[0].TryString())
                out = GodotValue::MakeString(*s);
            else
                out = GodotValue::MakeNull();
            return true;
        }
        if (isTypedArray && args.size() == 1 && args[0].Type == GodotValue::Kind::Array)
        {
            out = std::move(args[0]);
            return true;
        }
        out = GodotValue::MakeArray(std::move(args));
        return true;
    }

    bool ParseArray(GodotValue& out, std::string* outError)
    {
        if (!Match('['))
            return false;
        GodotValue::ArrayStorage items;
        if (Match(']'))
        {
            out = GodotValue::MakeArray(std::move(items));
            return true;
        }
        while (!AtEnd())
        {
            GodotValue item;
            if (!Parse(item, outError))
                return false;
            items.push_back(std::move(item));
            if (Match(','))
            {
                if (Match(']'))
                {
                    out = GodotValue::MakeArray(std::move(items));
                    return true;
                }
                continue;
            }
            if (Match(']'))
            {
                out = GodotValue::MakeArray(std::move(items));
                return true;
            }
            if (outError)
                *outError = "Expected ',' or ']' in Godot array";
            return false;
        }
        if (outError)
            *outError = "Unterminated Godot array";
        return false;
    }

    bool ParseDict(GodotValue& out, std::string* outError)
    {
        if (!Match('{'))
            return false;
        GodotValue::DictStorage entries;
        if (Match('}'))
        {
            out = GodotValue::MakeDict(std::move(entries));
            return true;
        }
        while (!AtEnd())
        {
            GodotValue keyVal;
            if (!Parse(keyVal, outError))
                return false;
            std::string key;
            if (const std::string* ks = keyVal.TryString())
                key = *ks;
            else if (keyVal.Type == GodotValue::Kind::Int64)
                key = std::to_string(keyVal.AsInt());
            if (!Match(':'))
            {
                if (outError)
                    *outError = "Expected ':' in Godot dictionary";
                return false;
            }
            GodotValue value;
            if (!Parse(value, outError))
                return false;
            entries.emplace_back(std::move(key), std::move(value));
            if (Match(','))
            {
                if (Match('}'))
                {
                    out = GodotValue::MakeDict(std::move(entries));
                    return true;
                }
                continue;
            }
            if (Match('}'))
            {
                out = GodotValue::MakeDict(std::move(entries));
                return true;
            }
            if (outError)
                *outError = "Expected ',' or '}' in Godot dictionary";
            return false;
        }
        if (outError)
            *outError = "Unterminated Godot dictionary";
        return false;
    }

    bool Parse(GodotValue& out, std::string* outError)
    {
        SkipWhitespaceAndComments();
        if (AtEnd())
        {
            out = GodotValue::MakeNull();
            return true;
        }
        const char ch = Peek();
        if (ch == '"')
        {
            std::string s;
            if (!ReadString(s))
            {
                if (outError)
                    *outError = "Unterminated Godot string literal";
                return false;
            }
            out = GodotValue::MakeString(std::move(s));
            return true;
        }
        if (ch == '&' || ch == '^')
        {
            ++m_Pos;
            std::string s;
            if (ReadString(s))
            {
                out = GodotValue::MakeString(std::move(s));
                return true;
            }
            if (outError)
                *outError = "Expected quoted string after '&' or '^'";
            return false;
        }
        if (ch == '[')
            return ParseArray(out, outError);
        if (ch == '{')
            return ParseDict(out, outError);
        if (std::isdigit(static_cast<unsigned char>(ch)) || ch == '-' || ch == '+')
            return ParseNumber(out);

        const std::string_view ident = ReadIdentifier();
        if (ident.empty())
        {
            if (outError)
                *outError = "Unexpected character in Godot value";
            return false;
        }
        if (ident == "true")
        {
            out = GodotValue::MakeBool(true);
            return true;
        }
        if (ident == "false")
        {
            out = GodotValue::MakeBool(false);
            return true;
        }
        if (ident == "null")
        {
            out = GodotValue::MakeNull();
            return true;
        }
        if (ident == "inf" || ident == "nan")
        {
            out = GodotValue::MakeFloat(0.0);
            return true;
        }
        SkipWhitespaceAndComments();
        if (Peek() == '(' || Peek() == '[')
            return ParseConstructor(ident, out, outError);

        out = GodotValue::MakeString(std::string(ident));
        return true;
    }

private:
    std::string_view m_Input;
    size_t m_Pos = 0;
};

} // namespace

bool ParseGodotValue(std::string_view text, GodotValue& outValue, std::string* outError)
{
    ValueReader reader(text);
    GodotValue parsed;
    if (!reader.Parse(parsed, outError))
        return false;
    outValue = std::move(parsed);
    return true;
}

bool ParseGodotQuotedString(std::string_view text, std::string& outString)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    if (trimmed.empty())
    {
        outString.clear();
        return false;
    }
    if (trimmed.front() == '"' || trimmed.front() == '&' || trimmed.front() == '^')
    {
        GodotValue value;
        if (!ParseGodotValue(trimmed, value))
            return false;
        if (const std::string* s = value.TryString())
        {
            outString = *s;
            return true;
        }
        return false;
    }
    outString.assign(trimmed);
    return true;
}

} // namespace GameEngine::GodotImport
