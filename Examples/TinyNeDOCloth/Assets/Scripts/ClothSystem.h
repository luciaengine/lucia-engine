#pragma once
#include <GameSDK/System.h>
struct TinyNedoMetalSolver;
struct ClothSurface;

struct ClothSystem : GameEngine::ECS::SystemBase
{
    void OnUpdate(GameEngine::ECS::World& world, float dt);
    void OnDestroy(GameEngine::ECS::World& world);
    struct ClothSurface* Surface = nullptr;
    TinyNedoMetalSolver* Solver = nullptr;
    double Accumulated = 0;
    unsigned Step = 0;
    bool Attempted = false;
};
