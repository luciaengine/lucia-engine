#include "Logger/ConsoleVariables.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace Logger
{
namespace
{

std::string ValueToString(const CVarValue& v)
{
    if (std::holds_alternative<bool>(v))
        return std::get<bool>(v) ? "true" : "false";
    if (std::holds_alternative<int32_t>(v))
        return std::to_string(std::get<int32_t>(v));
    if (std::holds_alternative<float>(v))
    {
        char buf[64]{};
        const auto res = std::to_chars(buf, buf + sizeof(buf), std::get<float>(v));
        if (res.ec == std::errc{})
            return std::string(buf, res.ptr);
        return "0";
    }
    return std::get<std::string>(v);
}

bool ValuesEqual(const CVarValue& a, const CVarValue& b)
{
    if (a.index() != b.index())
        return false;
    if (std::holds_alternative<float>(a))
        return std::fabs(std::get<float>(a) - std::get<float>(b)) < 1e-6f;
    return a == b;
}

std::string ToLower(std::string_view s)
{
    std::string out(s);
    for (char& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string_view NextToken(std::string_view& rest)
{
    const auto isWs = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
    };
    size_t start = 0;
    while (start < rest.size() && isWs(rest[start]))
        ++start;
    rest.remove_prefix(start);
    if (rest.empty())
        return {};
    size_t end = 0;
    while (end < rest.size() && !isWs(rest[end]))
        ++end;
    const std::string_view tok = rest.substr(0, end);
    rest.remove_prefix(end);
    return tok;
}

std::string JoinLines(const std::vector<std::string>& lines)
{
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i)
    {
        if (i > 0)
            out.push_back('\n');
        out += lines[i];
    }
    return out;
}

bool ParseInt32Exact(std::string_view s, int32_t& out)
{
    if (s.empty())
        return false;
    size_t i = 0;
    bool neg = false;
    if (s[i] == '-')
    {
        neg = true;
        ++i;
    }
    else if (s[i] == '+')
    {
        ++i;
    }
    if (i == s.size())
        return false;
    int64_t val = 0;
    for (; i < s.size(); ++i)
    {
        const char c = s[i];
        if (c < '0' || c > '9')
            return false;
        val = val * 10 + (c - '0');
        if (val > static_cast<int64_t>(std::numeric_limits<int32_t>::max()) + (neg ? 1 : 0))
            return false;
    }
    out = static_cast<int32_t>(neg ? -val : val);
    return true;
}

bool ParseFloatExact(std::string_view s, float& out)
{
    if (s.empty())
        return false;
    size_t i = 0;
    bool neg = false;
    if (s[i] == '-')
    {
        neg = true;
        ++i;
    }
    else if (s[i] == '+')
    {
        ++i;
    }
    double val = 0.0;
    bool sawDigit = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
    {
        val = val * 10.0 + static_cast<double>(s[i] - '0');
        sawDigit = true;
        ++i;
    }
    if (i < s.size() && s[i] == '.')
    {
        ++i;
        double place = 0.1;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        {
            val += static_cast<double>(s[i] - '0') * place;
            place *= 0.1;
            sawDigit = true;
            ++i;
        }
    }
    if (!sawDigit)
        return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E'))
    {
        ++i;
        bool expNeg = false;
        if (i < s.size() && s[i] == '-')
        {
            expNeg = true;
            ++i;
        }
        else if (i < s.size() && s[i] == '+')
        {
            ++i;
        }
        if (i == s.size() || s[i] < '0' || s[i] > '9')
            return false;
        int exp = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        {
            exp = std::min(exp * 10 + (s[i] - '0'), 1000);
            ++i;
        }
        val *= std::pow(10.0, expNeg ? -exp : exp);
    }
    if (i != s.size() || !std::isfinite(val))
        return false;
    const float f = static_cast<float>(neg ? -val : val);
    if (!std::isfinite(f))
        return false;
    out = f;
    return true;
}

} // namespace

ConsoleVariables::Entry* ConsoleVariables::FindMutable(std::string_view name)
{
    for (auto& e : m_Entries)
    {
        if (e.Meta.Name == name)
            return &e;
    }
    return nullptr;
}

const CVarMeta* ConsoleVariables::Find(std::string_view name) const
{
    for (const auto& e : m_Entries)
    {
        if (e.Meta.Name == name)
            return &e.Meta;
    }
    return nullptr;
}

void ConsoleVariables::RegisterBool(std::string_view name, bool defaultValue, std::string_view description,
                                    CVarFlags flags, ChangeCallback onChanged)
{
    CVarMeta m{std::string(name), std::string(description), CVarType::Bool, flags, defaultValue, defaultValue, false, 0.0, 0.0, {}};
    if (auto* existing = FindMutable(name))
        existing->Meta = std::move(m), existing->OnChanged = std::move(onChanged);
    else
        m_Entries.push_back(Entry{std::move(m), std::move(onChanged)});
}

void ConsoleVariables::RegisterInt(std::string_view name, int32_t defaultValue, int32_t minValue, int32_t maxValue,
                                   std::string_view description, CVarFlags flags, ChangeCallback onChanged)
{
    CVarMeta m{std::string(name), std::string(description), CVarType::Int, flags, defaultValue, defaultValue, true,
               static_cast<double>(minValue), static_cast<double>(maxValue), {}};
    if (auto* existing = FindMutable(name))
        existing->Meta = std::move(m), existing->OnChanged = std::move(onChanged);
    else
        m_Entries.push_back(Entry{std::move(m), std::move(onChanged)});
}

void ConsoleVariables::RegisterFloat(std::string_view name, float defaultValue, float minValue, float maxValue,
                                     std::string_view description, CVarFlags flags, ChangeCallback onChanged)
{
    CVarMeta m{std::string(name), std::string(description), CVarType::Float, flags, defaultValue, defaultValue, true,
               static_cast<double>(minValue), static_cast<double>(maxValue), {}};
    if (auto* existing = FindMutable(name))
        existing->Meta = std::move(m), existing->OnChanged = std::move(onChanged);
    else
        m_Entries.push_back(Entry{std::move(m), std::move(onChanged)});
}

void ConsoleVariables::RegisterString(std::string_view name, std::string_view defaultValue, std::string_view description,
                                      std::vector<std::string> choices, CVarFlags flags, ChangeCallback onChanged)
{
    CVarMeta m{std::string(name), std::string(description), CVarType::String, flags,
               std::string(defaultValue), std::string(defaultValue), false, 0.0, 0.0, std::move(choices)};
    if (auto* existing = FindMutable(name))
        existing->Meta = std::move(m), existing->OnChanged = std::move(onChanged);
    else
        m_Entries.push_back(Entry{std::move(m), std::move(onChanged)});
}

void ConsoleVariables::SetCheatsEnabled(bool enabled)
{
    m_CheatsEnabled = enabled;
    if (!enabled)
        (void)RevertCheats();
}

size_t ConsoleVariables::RevertCheats()
{
    size_t reverted = 0;
    for (auto& e : m_Entries)
    {
        if (HasCVarFlag(e.Meta.Flags, CVarFlags::Cheat) && !ValuesEqual(e.Meta.CurrentValue, e.Meta.DefaultValue))
        {
            const CVarValue oldVal = e.Meta.CurrentValue;
            e.Meta.CurrentValue = e.Meta.DefaultValue;
            if (e.OnChanged)
                e.OnChanged(oldVal, e.Meta.CurrentValue);
            ++reverted;
        }
    }
    return reverted;
}

bool ConsoleVariables::ApplyValue(Entry& entry, const CVarValue& newValue, bool& outClamped, std::string& outMsg)
{
    outClamped = false;
    if (HasCVarFlag(entry.Meta.Flags, CVarFlags::ReadOnly))
    {
        outMsg = entry.Meta.Name + " is read-only.";
        return false;
    }
    if (HasCVarFlag(entry.Meta.Flags, CVarFlags::Cheat) && !m_CheatsEnabled)
    {
        outMsg = entry.Meta.Name + " requires cheats enabled.";
        return false;
    }

    CVarValue finalVal = newValue;
    if (entry.Meta.Type == CVarType::Int && entry.Meta.HasRange && std::holds_alternative<int32_t>(finalVal))
    {
        const int32_t raw = std::get<int32_t>(finalVal);
        const int32_t lo = static_cast<int32_t>(entry.Meta.MinValue);
        const int32_t hi = static_cast<int32_t>(entry.Meta.MaxValue);
        const int32_t clamped = std::clamp(raw, lo, hi);
        if (clamped != raw)
        {
            outClamped = true;
            finalVal = clamped;
        }
    }
    else if (entry.Meta.Type == CVarType::Float && entry.Meta.HasRange && std::holds_alternative<float>(finalVal))
    {
        const float raw = std::get<float>(finalVal);
        const float lo = static_cast<float>(entry.Meta.MinValue);
        const float hi = static_cast<float>(entry.Meta.MaxValue);
        const float clamped = std::clamp(raw, lo, hi);
        if (clamped != raw)
        {
            outClamped = true;
            finalVal = clamped;
        }
    }
    else if (entry.Meta.Type == CVarType::String && !entry.Meta.Choices.empty() && std::holds_alternative<std::string>(finalVal))
    {
        const std::string& valStr = std::get<std::string>(finalVal);
        if (std::find(entry.Meta.Choices.begin(), entry.Meta.Choices.end(), valStr) == entry.Meta.Choices.end())
        {
            outMsg = "Invalid choice '" + valStr + "' for " + entry.Meta.Name;
            return false;
        }
    }

    const CVarValue oldVal = entry.Meta.CurrentValue;
    entry.Meta.CurrentValue = finalVal;
    if (!ValuesEqual(oldVal, finalVal) && entry.OnChanged)
        entry.OnChanged(oldVal, finalVal);

    outMsg = entry.Meta.Name + " = " + ValueToString(finalVal);
    if (outClamped)
        outMsg += " (clamped)";
    return true;
}

CVarCommandResult ConsoleVariables::ExecuteCommand(std::string_view commandLine)
{
    std::string_view rest = commandLine;
    const std::string_view cmdView = NextToken(rest);
    if (cmdView.empty())
        return CVarCommandResult{false, "Empty command.", false};
    const std::string cmd(cmdView);

    if (cmd == "find")
    {
        const std::string_view prefix = NextToken(rest);
        const auto names = ListNamesByPrefix(prefix);
        return CVarCommandResult{true, JoinLines(names), false};
    }
    if (cmd == "differences")
    {
        const auto diffs = ListDifferences();
        return CVarCommandResult{true, JoinLines(diffs), false};
    }
    if (cmd == "reset")
    {
        const std::string_view targetView = NextToken(rest);
        if (targetView.empty())
            return CVarCommandResult{false, "Usage: reset <name>", false};
        const std::string target(targetView);
        auto* e = FindMutable(target);
        if (!e)
            return CVarCommandResult{false, "Unknown variable: " + target, false};
        bool clamped = false;
        std::string msg;
        const bool ok = ApplyValue(*e, e->Meta.DefaultValue, clamped, msg);
        return CVarCommandResult{ok, msg, clamped};
    }
    if (cmd == "toggle")
    {
        const std::string_view targetView = NextToken(rest);
        if (targetView.empty())
            return CVarCommandResult{false, "Usage: toggle <name>", false};
        const std::string target(targetView);
        auto* e = FindMutable(target);
        if (!e || e->Meta.Type != CVarType::Bool)
            return CVarCommandResult{false, "Boolean variable not found: " + target, false};
        bool clamped = false;
        std::string msg;
        const bool ok = ApplyValue(*e, !std::get<bool>(e->Meta.CurrentValue), clamped, msg);
        return CVarCommandResult{ok, msg, clamped};
    }

    auto* e = FindMutable(cmd);
    if (!e)
        return CVarCommandResult{false, "Unknown console variable: " + cmd, false};

    const std::string_view argView = NextToken(rest);
    if (argView.empty())
    {
        return CVarCommandResult{true, e->Meta.Name + " = " + ValueToString(e->Meta.CurrentValue), false};
    }
    const std::string arg(argView);

    bool clamped = false;
    std::string msg;
    CVarValue parsed = e->Meta.CurrentValue;
    switch (e->Meta.Type)
    {
        case CVarType::Bool:
        {
            const std::string low = ToLower(arg);
            if (low == "1" || low == "true" || low == "on")
                parsed = true;
            else if (low == "0" || low == "false" || low == "off")
                parsed = false;
            else
                return CVarCommandResult{false, "Expected bool value (true/false/1/0).", false};
            break;
        }
        case CVarType::Int:
        {
            int32_t value = 0;
            if (!ParseInt32Exact(arg, value))
                return CVarCommandResult{false, "Failed to parse value '" + arg + "'.", false};
            parsed = value;
            break;
        }
        case CVarType::Float:
        {
            float value = 0.0f;
            if (!ParseFloatExact(arg, value))
                return CVarCommandResult{false, "Failed to parse value '" + arg + "'.", false};
            parsed = value;
            break;
        }
        case CVarType::String:
            parsed = arg;
            break;
    }

    const bool ok = ApplyValue(*e, parsed, clamped, msg);
    return CVarCommandResult{ok, msg, clamped};
}

std::vector<std::string> ConsoleVariables::ListNamesByPrefix(std::string_view prefix) const
{
    std::vector<std::string> out;
    for (const auto& e : m_Entries)
    {
        if (prefix.empty() || e.Meta.Name.starts_with(prefix))
            out.push_back(e.Meta.Name);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> ConsoleVariables::ListDifferences() const
{
    std::vector<std::string> out;
    for (const auto& e : m_Entries)
    {
        if (!ValuesEqual(e.Meta.CurrentValue, e.Meta.DefaultValue))
            out.push_back(e.Meta.Name + " = " + ValueToString(e.Meta.CurrentValue) +
                          " (default " + ValueToString(e.Meta.DefaultValue) + ")");
    }
    std::sort(out.begin(), out.end());
    return out;
}

void ConsoleVariables::Clear()
{
    m_Entries.clear();
}

} // namespace Logger
