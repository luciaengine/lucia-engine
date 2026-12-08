#pragma once
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Mathematics/Geometry.h"
#include <array>

struct ClothSurface
{
    static constexpr int Side = 13;
    static constexpr int Count = Side * Side;
    std::array<glm::vec3, Count> Previous, Current, Displayed, Normals;
    GameEngine::Mesh Mesh;
    GameEngine::GUID Id = GameEngine::GUID::Generate();
    GameEngine::Rendering::MeshGPUHandle Handle;
    GameEngine::Mathematics::BoundingBox Bounds;
    ClothSurface();
    void Read(const float* positions);
    void Upload(float blend);
    void Release();
};
