// Parametric roof generator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/LevelRoofs.h"

#include <algorithm>

namespace GameEngine::LevelDesign
{
namespace
{

void AddPoly(PolyMesh& m, std::initializer_list<uint32> idx, uint32 mat)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(m.Corners.size());
    f.CornerCount = static_cast<uint32>(idx.size());
    f.MaterialSlot = mat;
    f.Uv.Mode = UvMode::World;
    m.Corners.insert(m.Corners.end(), idx.begin(), idx.end());
    m.Faces.push_back(f);
}

} // namespace

PolyMesh BuildRoofMesh(const LevelRoofDesc& roof)
{
    PolyMesh m;
    const float32 hw = std::max(0.1f, roof.Width * 0.5f + roof.Overhang);
    const float32 hd = std::max(0.1f, roof.Depth * 0.5f + roof.Overhang);
    const float32 h = std::max(0.05f, roof.Height);
    const float32 t = std::max(0.05f, roof.Thickness);
    const uint32 mat = roof.MaterialSlot;

    if (roof.Style == RoofStyle::Flat)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, t, -hd}, {-hw, t, -hd},
            {-hw, 0.0f, hd},  {hw, 0.0f, hd},  {hw, t, hd},  {-hw, t, hd},
        };
        AddPoly(m, {0, 3, 2, 1}, mat);
        AddPoly(m, {4, 5, 6, 7}, mat);
        AddPoly(m, {0, 1, 5, 4}, mat);
        AddPoly(m, {3, 7, 6, 2}, mat);
        AddPoly(m, {0, 4, 7, 3}, mat);
        AddPoly(m, {1, 2, 6, 5}, mat);
        return m;
    }

    if (roof.Style == RoofStyle::Shed)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, h, hd},     {-hw, h, hd},
            {-hw, -t, -hd},   {hw, -t, -hd},   {hw, h - t, hd}, {-hw, h - t, hd},
        };
        AddPoly(m, {0, 3, 2, 1}, mat); // sloped top
        AddPoly(m, {4, 5, 6, 7}, mat); // bottom
        AddPoly(m, {4, 0, 1, 5}, mat); // low fascia
        AddPoly(m, {2, 3, 7, 6}, mat); // high fascia
        AddPoly(m, {4, 7, 3, 0}, mat); // left
        AddPoly(m, {1, 2, 6, 5}, mat); // right
        return m;
    }

    if (roof.Style == RoofStyle::Pyramid)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, 0.0f, hd}, {-hw, 0.0f, hd},
            {0.0f, h, 0.0f},
        };
        AddPoly(m, {0, 1, 2, 3}, mat); // base
        AddPoly(m, {0, 4, 1}, mat);
        AddPoly(m, {1, 4, 2}, mat);
        AddPoly(m, {2, 4, 3}, mat);
        AddPoly(m, {3, 4, 0}, mat);
        return m;
    }

    if (roof.Style == RoofStyle::Gable)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, 0.0f, hd}, {-hw, 0.0f, hd}, // 0..3 base
            {0.0f, h, -hd},   {0.0f, h, hd},                                     // 4..5 ridge
        };
        AddPoly(m, {0, 1, 2, 3}, mat);
        AddPoly(m, {0, 4, 5, 3}, mat); // left slope
        AddPoly(m, {1, 2, 5, 4}, mat); // right slope
        AddPoly(m, {0, 1, 4}, mat);    // front gable
        AddPoly(m, {3, 5, 2}, mat);    // back gable
        return m;
    }

    // Hip roof: ridge inset along Z by min(hw, hd) * 0.7
    const float32 ridgeHalfD = std::max(0.1f, hd - std::min(hw, hd) * 0.7f);
    m.Positions = {
        {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, 0.0f, hd}, {-hw, 0.0f, hd},
        {0.0f, h, -ridgeHalfD}, {0.0f, h, ridgeHalfD},
    };
    AddPoly(m, {0, 1, 2, 3}, mat);
    AddPoly(m, {0, 4, 5, 3}, mat);
    AddPoly(m, {1, 2, 5, 4}, mat);
    AddPoly(m, {0, 1, 4}, mat);
    AddPoly(m, {3, 5, 2}, mat);
    return m;
}

} // namespace GameEngine::LevelDesign
