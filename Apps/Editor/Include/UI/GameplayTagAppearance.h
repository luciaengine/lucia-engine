#pragma once

#include "AssetCore/GUID.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace GameEngine
{
class UIElement;

struct GameplayTagAppearance
{
    std::optional<uint32_t> Color;
    GUID Icon;
    bool IsDefined = false;

    std::string IconPath() const;
    void Apply(UIElement& pill, bool compact) const;
};

// Editor-only presentation, shared by every use of a tag in the current project.
namespace GameplayTagStyles
{
const std::map<std::string, GameplayTagAppearance>& All();
uint64_t Revision();
std::optional<GameplayTagAppearance> Find(const std::string& name);
/// A transient color override for the editor surfaces that display this tag.
void PreviewColor(const std::string& name, std::optional<uint32_t> color);
/// Moves the saved definition and appearance. An empty destination deletes them.
bool ChangeName(const std::string& from, const std::string& to);
bool Save(const std::string& name, const GameplayTagAppearance& appearance);
}
}
