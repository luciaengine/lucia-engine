#pragma once

#include "DungeonGenerator.h"
#include "ProcgenDungeons.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural dungeon spawner component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct ProcgenDungeon
{
    uint8_t Mode = static_cast<uint8_t>(ProcgenDungeons::DungeonMode::PoissonRooms);
    bool MarkDoors = true;
    bool CastsShadows = true;
    uint8_t Padding0 = 0u;

    int32_t Seed = 1337;
    int32_t MapWidth = 40;
    int32_t MapHeight = 26;
    int32_t TargetRooms = 8;
    float LoopEdgeRatio = 0.25f;
    float CavernFill = 0.46f;
    int32_t CavernIterations = 4;

    float TileSize = 3.0f;
    float WallHeight = 3.5f;
    float FloorThickness = 0.25f;

    uint32_t Revision = 1u;

    bool operator==(const ProcgenDungeon&) const = default;
};

static_assert(std::is_trivially_copyable_v<ProcgenDungeon>,
              "ProcgenDungeon must remain trivially copyable.");
static_assert(sizeof(ProcgenDungeon) <= 256u,
              "ProcgenDungeon must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::ProcgenDungeons
{

inline ProcgenDungeonsSettings ToDungeonSettings(const Components::ProcgenDungeon& comp)
{
    ProcgenDungeonsSettings s{};
    s.Mode = (comp.Mode <= static_cast<uint8_t>(DungeonMode::CellularCavern))
                 ? static_cast<DungeonMode>(comp.Mode)
                 : DungeonMode::PoissonRooms;
    s.Seed = comp.Seed;
    s.MapWidth = comp.MapWidth;
    s.MapHeight = comp.MapHeight;
    s.TargetRooms = comp.TargetRooms;
    s.LoopEdgeRatio = comp.LoopEdgeRatio;
    s.CavernFill = comp.CavernFill;
    s.CavernIterations = comp.CavernIterations;
    s.MarkDoors = comp.MarkDoors;
    s.Sanitize();
    return s;
}

inline Components::ProcgenDungeon MakeDungeonComponent(const ProcgenDungeonsSettings& settings,
                                                       float tileSize = 3.0f,
                                                       float wallHeight = 3.5f)
{
    ProcgenDungeonsSettings clean = settings;
    clean.Sanitize();
    Components::ProcgenDungeon comp{};
    comp.Mode = static_cast<uint8_t>(clean.Mode);
    comp.MarkDoors = clean.MarkDoors;
    comp.CastsShadows = true;
    comp.Seed = clean.Seed;
    comp.MapWidth = clean.MapWidth;
    comp.MapHeight = clean.MapHeight;
    comp.TargetRooms = clean.TargetRooms;
    comp.LoopEdgeRatio = clean.LoopEdgeRatio;
    comp.CavernFill = clean.CavernFill;
    comp.CavernIterations = clean.CavernIterations;
    comp.TileSize = tileSize;
    comp.WallHeight = wallHeight;
    comp.FloorThickness = 0.25f;
    comp.Revision = 1u;
    return comp;
}

inline void SanitizeDungeonComponent(Components::ProcgenDungeon& comp)
{
    if (comp.Mode > static_cast<uint8_t>(DungeonMode::CellularCavern))
        comp.Mode = static_cast<uint8_t>(DungeonMode::PoissonRooms);
    const ProcgenDungeonsSettings clean = ToDungeonSettings(comp);
    comp.Seed = clean.Seed;
    comp.MapWidth = clean.MapWidth;
    comp.MapHeight = clean.MapHeight;
    comp.TargetRooms = clean.TargetRooms;
    comp.LoopEdgeRatio = clean.LoopEdgeRatio;
    comp.CavernFill = clean.CavernFill;
    comp.CavernIterations = clean.CavernIterations;
    if (comp.TileSize < 0.5f) comp.TileSize = 0.5f;
    if (comp.TileSize > 20.0f) comp.TileSize = 20.0f;
    if (comp.WallHeight < 0.5f) comp.WallHeight = 0.5f;
    if (comp.WallHeight > 20.0f) comp.WallHeight = 20.0f;
    if (comp.FloorThickness < 0.05f) comp.FloorThickness = 0.05f;
    if (comp.FloorThickness > 4.0f) comp.FloorThickness = 4.0f;
}

} // namespace GameEngine::ProcgenDungeons
