#pragma once

#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace GameEngine::Humanoid
{
/// Editable GLB metadata. Geometry, skins, animation samples and embedded images stay binary.
class CharacterDocument
{
public:
    bool Open(std::string_view bytes, std::string& error);
    std::string Encode() const;
    bool AutoFixLoops() const;
    bool SetAutoFixLoops(bool enabled);

    nlohmann::json Model;
    std::string Binary;
};
}
