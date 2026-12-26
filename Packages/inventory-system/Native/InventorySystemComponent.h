#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

struct InventorySystem
{
    int32_t GridWidth = 8;
    int32_t GridHeight = 5;
    float MaxWeight = 25.0f;
    int32_t MaxStackOverride = 0; // 0 = use prototype max stack size
    bool AllowRotation = true;
    bool EnforceWeightLimit = true;
    bool AutoPackLargestFirst = true;
    bool SeedDefaultLoadout = true;
    bool HasPrimarySlot = true;
    bool HasSecondarySlot = true;
    bool HasTorsoSlot = true;
    bool HasUtilitySlot = true;
    bool HasOpticSlot = true;
    char DefaultPrototypeId[64] = "field-kit";
    char TagFilter[64] = "";
    char ContainerLabel[64] = "Inventory";
};

static_assert(std::is_trivially_copyable_v<InventorySystem>,
              "InventorySystem must remain trivially copyable for ECS");
static_assert(sizeof(InventorySystem) <= 512,
              "InventorySystem must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components

namespace GameEngine::InventorySystem
{

template <std::size_t N>
inline void CopyFixedString(char (&dst)[N], std::string_view src)
{
    const std::size_t len = std::min(src.size(), N - 1u);
    if (len > 0u)
        std::memcpy(dst, src.data(), len);
    dst[len] = '\0';
}

inline std::string_view ReadFixedString(const char* src, std::size_t maxLen)
{
    const void* nul = std::memchr(src, '\0', maxLen);
    return std::string_view(src, nul ? static_cast<std::size_t>(static_cast<const char*>(nul) - src) : maxLen);
}

} // namespace GameEngine::InventorySystem
