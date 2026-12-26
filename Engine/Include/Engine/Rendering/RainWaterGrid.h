#pragma once

#include "Mathematics/Vector2.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{
// Shared by the water declaration and the rain pass for one view. The center
// must match GE_RainCenter, including wraparound for negative world cells.
struct RainWaterGrid
{
    static constexpr int Radius = 22;
    static constexpr int Side = 2 * Radius + 1;
    static constexpr float CellSize = 0.60f;
    static constexpr const char* Binding = "View.RainWaterContacts";

    struct Contact
    {
        float Height = 0.0f;
        float ShoreDistance = 0.0f;
        float Size = 1.0f;
        float Strength = 1.0f;
        float Probability = 1.0f;

        void SetSurface(float height, float shoreDistance, float strength = 1.0f)
        {
            if (shoreDistance > 0.0f && (ShoreDistance <= 0.0f || height > Height))
                *this = {height, shoreDistance, 1.0f, strength, 1.0f};
        }
    };
    static_assert(sizeof(Contact) == 5 * sizeof(float));
    using Contacts = std::array<Contact, Side * Side>;
    Contacts Hits{};
    std::array<Mathematics::Vector2, Side * Side> Centers{};

    static int FirstCell(double eye) { return static_cast<int>(std::floor(eye / CellSize)) - Radius; }

    static Mathematics::Vector2 Center(int x, int z)
    {
        uint32_t hash = static_cast<uint32_t>(x) * 1664525u ^ static_cast<uint32_t>(z) * 1013904223u;
        hash ^= hash >> 16u;
        return {(static_cast<float>(x) + 0.15f + 0.70f * ((hash & 65535u) / 65535.0f)) * CellSize,
                  (static_cast<float>(z) + 0.15f + 0.70f * ((hash >> 16u) / 65535.0f)) * CellSize};
    }

    RainWaterGrid(double eyeX, double eyeZ)
    {
        const int firstX = FirstCell(eyeX);
        const int firstZ = FirstCell(eyeZ);
        for (int i = 0; i < Side * Side; ++i)
        {
            const int x = firstX + i % Side;
            const int z = firstZ + i / Side;
            Centers[i] = Center(x, z);
        }
    }
};
} // namespace GameEngine::Engine::Renderer
