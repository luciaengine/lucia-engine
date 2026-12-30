#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Logger
{

enum class CVarType : uint8_t
{
    Bool = 0,
    Int,
    Float,
    String,
};

enum class CVarFlags : uint32_t
{
    None = 0,
    Cheat = 1u << 0,
    ReadOnly = 1u << 1,
};

inline bool HasCVarFlag(CVarFlags mask, CVarFlags flag)
{
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(flag)) != 0u;
}

using CVarValue = std::variant<bool, int32_t, float, std::string>;

struct CVarMeta
{
    std::string Name;
    std::string Description;
    CVarType Type = CVarType::Bool;
    CVarFlags Flags = CVarFlags::None;
    CVarValue DefaultValue = false;
    CVarValue CurrentValue = false;
    bool HasRange = false;
    double MinValue = 0.0;
    double MaxValue = 0.0;
    std::vector<std::string> Choices;
};

struct CVarCommandResult
{
    bool Ok = false;
    std::string Output;
    bool WasClamped = false;
};

/// Registry of typed runtime console variables with clamping, cheat-flag auto-revert,
/// prefix grouping, change callbacks, and command dispatch (`find`, `differences`, `reset`, `toggle`).
class ConsoleVariables
{
  public:
    using ChangeCallback = std::function<void(const CVarValue& oldValue, const CVarValue& newValue)>;

    void RegisterBool(std::string_view name,
                      bool defaultValue,
                      std::string_view description,
                      CVarFlags flags = CVarFlags::None,
                      ChangeCallback onChanged = nullptr);
    void RegisterInt(std::string_view name,
                     int32_t defaultValue,
                     int32_t minValue,
                     int32_t maxValue,
                     std::string_view description,
                     CVarFlags flags = CVarFlags::None,
                     ChangeCallback onChanged = nullptr);
    void RegisterFloat(std::string_view name,
                       float defaultValue,
                       float minValue,
                       float maxValue,
                       std::string_view description,
                       CVarFlags flags = CVarFlags::None,
                       ChangeCallback onChanged = nullptr);
    void RegisterString(std::string_view name,
                        std::string_view defaultValue,
                        std::string_view description,
                        std::vector<std::string> choices = {},
                        CVarFlags flags = CVarFlags::None,
                        ChangeCallback onChanged = nullptr);

    void SetCheatsEnabled(bool enabled);
    bool CheatsEnabled() const { return m_CheatsEnabled; }

    /// Executes a console command line (`find <prefix>`, `differences`, `reset <name>`, `toggle <name>`, `<name>`, `<name> <value>`).
    CVarCommandResult ExecuteCommand(std::string_view commandLine);

    const CVarMeta* Find(std::string_view name) const;
    std::vector<std::string> ListNamesByPrefix(std::string_view prefix = {}) const;
    std::vector<std::string> ListDifferences() const;
    size_t RevertCheats();
    void Clear();

  private:
    struct Entry
    {
        CVarMeta Meta;
        ChangeCallback OnChanged;
    };

    Entry* FindMutable(std::string_view name);
    bool ApplyValue(Entry& entry, const CVarValue& newValue, bool& outClamped, std::string& outMsg);

    std::vector<Entry> m_Entries;
    bool m_CheatsEnabled = true;
};

} // namespace Logger
