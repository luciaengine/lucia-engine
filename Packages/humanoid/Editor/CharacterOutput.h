#pragma once

#include <glm/glm.hpp>
#include <algorithm>
#include <format>
#include <string>

namespace GameEngine::Humanoid
{
/// Receives the final posed surface before projection, in meters.
struct CharacterOutput
{
    bool Measure;
    std::string Text;
    std::string Name;
    glm::vec3 Low{}, High{};
    size_t Offset = 1, Count = 0;

    explicit CharacterOutput(bool measure) : Measure(measure)
    {
        Text = measure ? "Part,Width_mm,Height_mm,Depth_mm\n" : "# Humanoid posed surface, meters\n";
    }

    void Begin(std::string name)
    {
        for (auto& c : name)
            if (static_cast<unsigned char>(c) < 32 || c == ',' || c == '"' || c == '#')
                c = '_';
        if (!name.empty() && std::string_view("=+-@").find(name.front()) != std::string_view::npos)
            name.insert(name.begin(), '_');
        Name = std::move(name);
        Count = 0;
        if (!Measure)
            Text += "o " + Name + "\n";
    }
    void Vertex(glm::vec3 p, glm::vec2 uv)
    {
        if (!Count++)
            Low = High = p;
        Low = glm::min(Low, p);
        High = glm::max(High, p);
        if (!Measure)
            Text += std::format("v {} {} {}\nvt {} {}\n", -p.x, p.y, p.z, uv.x, 1.f - uv.y);
    }
    void Triangle(size_t a, size_t b, size_t c)
    {
        if (!Measure)
            Text += std::format("f {0}/{0} {1}/{1} {2}/{2}\n", a + Offset, c + Offset, b + Offset);
    }
    void End()
    {
        if (Count && Measure)
        {
            const auto mm = 1000.f * (High - Low);
            Text += std::format("{},{:.3f},{:.3f},{:.3f}\n", Name, mm.x, mm.y, mm.z);
        }
        Offset += Count;
    }
};
}
