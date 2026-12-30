#include "Logger/ConsoleVariables.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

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
        std::ostringstream oss;
        oss << std::get<float>(v);
        return oss.str();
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
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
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
    std::istringstream iss{std::string(commandLine)};
    std::string cmd;
    if (!(iss >> cmd))
        return CVarCommandResult{false, "Empty command.", false};

    if (cmd == "find")
    {
        std::string prefix;
        iss >> prefix;
        const auto names = ListNamesByPrefix(prefix);
        std::ostringstream oss;
        for (size_t i = 0; i < names.size(); ++i)
        {
            if (i > 0)
                oss << '\n';
            oss << names[i];
        }
        return CVarCommandResult{true, oss.str(), false};
    }
    if (cmd == "differences")
    {
        const auto diffs = ListDifferences();
        std::ostringstream oss;
        for (size_t i = 0; i < diffs.size(); ++i)
        {
            if (i > 0)
                oss << '\n';
            oss << diffs[i];
        }
        return CVarCommandResult{true, oss.str(), false};
    }
    if (cmd == "reset")
    {
        std::string target;
        if (!(iss >> target))
            return CVarCommandResult{false, "Usage: reset <name>", false};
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
        std::string target;
        if (!(iss >> target))
            return CVarCommandResult{false, "Usage: toggle <name>", false};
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

    std::string arg;
    if (!(iss >> arg))
    {
        return CVarCommandResult{true, e->Meta.Name + " = " + ValueToString(e->Meta.CurrentValue), false};
    }

    bool clamped = false;
    std::string msg;
    CVarValue parsed = e->Meta.CurrentValue;
    try
    {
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
                parsed = static_cast<int32_t>(std::stoi(arg));
                break;
            case CVarType::Float:
                parsed = std::stof(arg);
                break;
            case CVarType::String:
                parsed = arg;
                break;
        }
    }
    catch (...)
    {
        return CVarCommandResult{false, "Failed to parse value '" + arg + "'.", false};
    }

    const bool ok = ApplyValue(*e, parsed, clamped, msg);
    return CVarCommandResult{ok, msg, clamped};
}

std::vector<std::string> ConsoleVariables::ListNamesByPrefix(std::string_view prefix) const
{
    std::vector<std::string> out;
    for (const auto& e : m_Entries)
    {
        if (prefix.empty() || e.Meta.Name.rfind(prefix, 0) == 0)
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
