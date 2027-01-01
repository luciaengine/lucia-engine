#pragma once

#include "ECS/Entity.h"
#include "Mathematics/Vector3.h"
#include "PluginAPI/EnginePlugin.h"

#include <array>
#include <string>
#include <string_view>

namespace GameEngine::Shadeland
{
// Parameter names, ranges and defaults from xikhar/shadeland (MIT, Shikhar 2026).
struct Parameter
{
    const char* Key;
    const char* Label;
    const char* Group;
    float Default;
    float Minimum;
    float Maximum;
};

inline constexpr Parameter kParameters[] = {
    {"tide", "Tide", "Water", 0, -1.2f, 2},
    {"waveSize", "Wave size", "Water", 1, 0, 2.2f},
    {"wavePeriod", "Wave period", "Water", 5.4f, 3, 11},
    {"breakers", "Breakers", "Water", 1, 0, 2},
    {"foam", "Foam", "Water", 1, 0, 2},
    {"caustics", "Caustics", "Water", 1, 0, 2},
    {"clarity", "Clarity", "Water", 1, 0.3f, 2.5f},
    {"sunAzimuth", "Sun direction", "Light", 312, 0, 360},
    {"sunElevation", "Sun height", "Light", 54, 12, 88},
    {"clouds", "Clouds", "Light", 1, 0, 2},
    {"wind", "Wind", "Light", 1, 0, 2.5f},
    {"ink", "Ink lines", "Paint", 1, 0, 2},
    {"wash", "Brush wash", "Paint", 1, 0, 2},
    {"grain", "Paper grain", "Paint", 1, 0, 2},
    {"resolution", "Resolution", "Paint", 1, 0.5f, 2},
    {"wild", "Wild growth", "World", 0.5f, 0, 1},
    {"highlands", "Highlands", "World", 0, 0, 1},
    {"snowLine", "Snow line", "Climate", 38, 4, 38},
    {"lakes", "Lake fill", "Climate", 0, 0, 1},
    {"baseBearing", "Dune bearing", "World", 0, -3.142f, 3.142f},
    {"baseTide", "Initial tide", "World", 0, -1.2f, 2},
    {"look", "Lighting look", "Lighting", 0, 0, 8},
    {"mist", "Mist", "Lighting", 0, 0, 1},
};

namespace Setting
{
inline constexpr size_t Wild = 15, Highlands = 16, SnowLine = 17, Lakes = 18, BaseBearing = 19,
                        BaseTide = 20, Look = 21, Mist = 22;
static_assert(Mist + 1 == std::size(kParameters));
}

// Palette and sea settings from xikhar/shadeland #2 (MIT, Shikhar 2026).
struct LightingLook
{
    const char* Name;
    float Hour, Mist = 0, Clouds = 1, Waves = 1, Rain = 0, Azimuth = 312, Elevation = 54;
};
inline constexpr LightingLook kLooks[] = {
    {"Scene", 12},
    {"Noon", 12},
    {"Rose dawn", 6.4f, .3f, 1.3f, .8f, 0, 308, 16},
    {"Golden hour", 17.4f, .12f, 1.2f, 1, 0, 322, 20},
    {"Sunset", 18.5f, .1f, 1.6f, 1, 0, 336, 13},
    {"Blue hour", 19.55f, 0, 1.1f, .8f, 0, 320, 24},
    {"Moonlight", 22.5f, 0, .7f, .75f, 0, 25, 34},
    {"Sea mist", 7.6f, .9f, 1, .55f, 0, 70, 28},
    {"Storm", 14, .22f, 2, 1.8f, 1, 100, 44},
};

// The terrain evaluates the cursor in the render view. The editor owns any
// library entities it places at these island-local coordinates.
struct PresetDab
{
    Mathematics::Vector3 Position;
    float Radius = 0;
    float Scale = 1;
    float Yaw = 0;
    bool Erase = false;
};

struct Brush
{
    const char* Tool = "raise";
    float Size = 0.58f;
    float Strength = 0.45f;
    float Density = 0.5f;
    float CliffHeight = 6;
    float Seconds = .06f;
    float Spacing = 1;
    PresetDab* Placement = nullptr; // Optional synchronous result of Paint.
};

struct IslandPlugin : Plugins::IEnginePlugin
{
    virtual uint64_t Erode(uint64_t parent, float tide, float wild) = 0;
    virtual uint64_t Paint(uint64_t world, ECS::EntityHandle entity, uint32_t view, uint64_t revision,
                           const Brush& brush, const char* phase, float x, float y, bool shift) = 0;
};

void RegisterScene();
uint64_t AppendStroke(uint64_t parent, std::string stroke);
std::string SerializeStrokes(uint64_t revision);
bool ParseStrokes(std::string_view text, uint64_t& revision);
}

namespace GameEngine::Components
{
// Separate scene components share the parameter definitions with legacy islands.
struct ShadelandOcean
{
    static constexpr size_t First = 0;
    std::array<float, 7> Values = [] {
        std::array<float, 7> values{};
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = Shadeland::kParameters[First + i].Default;
        return values;
    }();
};

struct ShadelandSky
{
    static constexpr size_t First = 9;
    std::array<float, 1> Values{Shadeland::kParameters[First].Default};
};

struct ShadelandIsland
{
    uint32_t Seed = 1;
    // Version zero stores the complete environment on one entity.
    uint32_t Layout = 0;
    uint64_t Revision = 0;
    std::array<float, std::size(Shadeland::kParameters)> Values = [] {
        std::array<float, std::size(Shadeland::kParameters)> values{};
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = Shadeland::kParameters[i].Default;
        return values;
    }();
    bool operator==(const ShadelandIsland&) const = default;
};
}
