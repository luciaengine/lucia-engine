#pragma once

#include <glm/glm.hpp>
#include <array>
#include <string_view>

namespace GameEngine::Humanoid
{
struct FabricInspection
{
    static constexpr std::array Names{"Scarf", "Jacket", "Belt", "Pants", "Skirt"};
    std::array<bool, Names.size()> Visible{true, true, true, true, true};
    int Selected = 0, Mode = 0;
    float Peak = 0;
    int Faces = 0, Contacts = 0;

    static int Garment(std::string_view name)
    {
        if (name == "Waist" || name.ends_with("sleeve") || name.ends_with("forearm"))
            return 1;
        if (name.ends_with("thigh") || name.ends_with("shin"))
            return 3;
        for (size_t i = 0; i < Names.size(); ++i)
            if (name == Names[i])
                return static_cast<int>(i);
        return -1;
    }

    // Starter fitting volumes in bind space. Contact indicates a face
    // touching a body proxy, independent of the viewing direction.
    static bool Touches(glm::vec3 p)
    {
        p.x = std::abs(p.x);
        auto inside = [p](glm::vec3 center, glm::vec3 radii) {
            const auto v = (p - center) / radii;
            return glm::dot(v, v) <= 1.f;
        };
        return inside({0, 1.14f, 0}, {.214f, .27f, .135f}) ||
               inside({0, .84f, 0}, {.194f, .16f, .135f}) ||
               inside({0, 1.38f, 0}, {.092f, .14f, .093f}) ||
               inside({.11f, .65f, 0}, {.09f, .24f, .098f}) ||
               inside({.4f, 1.27f, 0}, {.25f, .082f, .083f});
    }

    glm::vec3 Inspect(const std::array<glm::vec3, 3>& rest, const std::array<glm::vec3, 3>& fitted,
                      glm::vec3 shaded)
    {
        float strain = 0;
        bool contact = false;
        for (int i = 0; i < 3; ++i)
        {
            const int j = (i + 1) % 3;
            contact |= Touches(fitted[i]);
            const float length = glm::distance(rest[i], rest[j]);
            if (length < .00001f)
                continue;
            const float change = glm::distance(fitted[i], fitted[j]) / length - 1.f;
            Peak = std::max(Peak, change);
            if (std::abs(change) > std::abs(strain))
                strain = change;
        }
        ++Faces;
        Contacts += contact;
        if (Mode == 2)
            return contact ? glm::vec3(1, .14f, .04f) : glm::vec3(.06f, .4f, .54f);
        if (Mode == 1)
            return glm::mix(glm::vec3(.1f, .74f, .42f),
                            strain < 0 ? glm::vec3(.04f, .24f, 1) : glm::vec3(1, .12f, .02f),
                            std::min(1.f, std::abs(strain) * 4.f));
        return shaded;
    }
};
}
