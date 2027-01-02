#pragma once

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Engine/Rendering/ModelEntityFactory.h"
#include "NekoAnimator.h"
#include "NekoAnimatorComponent.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine::NekoAnimator
{

struct NekoDemoSpawnReport
{
    ECS::EntityHandle RootEntity{};
    std::uint32_t BoneCount = 0u;
    std::uint32_t PartCount = 0u;
    std::string Message;
};

namespace Detail
{

class MinimalGlbBuilder
{
  public:
    MinimalGlbBuilder()
    {
        m_Model["asset"] = {{"version", "2.0"}, {"generator", "Lucia Neko Animator"}};
        m_Model["scene"] = 0;
        m_Model["scenes"][0]["nodes"] = nlohmann::json::array({0});
    }

    int AddJoint(const std::string& name, int parent, float x, float y, float z)
    {
        const int idx = static_cast<int>(m_Centers.size());
        const std::array<float, 3> pos{x, y, z};
        const std::array<float, 3> offset =
            (parent < 0)
                ? pos
                : std::array<float, 3>{x - m_Centers[static_cast<std::size_t>(parent)][0],
                                       y - m_Centers[static_cast<std::size_t>(parent)][1],
                                       z - m_Centers[static_cast<std::size_t>(parent)][2]};
        m_Centers.push_back(pos);
        m_InverseBind.push_back({1.0f, 0.0f, 0.0f, 0.0f,
                                 0.0f, 1.0f, 0.0f, 0.0f,
                                 0.0f, 0.0f, 1.0f, 0.0f,
                                 -x, -y, -z, 1.0f});
        m_Model["nodes"].push_back({{"name", name}, {"translation", {offset[0], offset[1], offset[2]}}});
        if (parent >= 0)
            m_Model["nodes"][static_cast<std::size_t>(parent)]["children"].push_back(idx);
        m_Model["skins"][0]["joints"].push_back(idx);
        return idx;
    }

    int AddMaterial(const char* name, float r, float g, float b, float roughness, float metallic = 0.08f)
    {
        const int idx = static_cast<int>(m_Model["materials"].size());
        m_Model["materials"].push_back({
            {"name", name},
            {"pbrMetallicRoughness", {
                {"baseColorFactor", {r, g, b, 1.0f}},
                {"roughnessFactor", roughness},
                {"metallicFactor", metallic},
            }},
        });
        return idx;
    }

    void AddEllipsoidPart(const std::string& name, int joint, int material,
                          float cx, float cy, float cz, float rx, float ry, float rz)
    {
        constexpr int kRings = 10;
        constexpr int kSides = 14;
        constexpr float kPi = std::numbers::pi_v<float>;

        std::vector<std::array<float, 3>> positions;
        std::vector<std::array<float, 3>> normals;
        std::vector<std::array<float, 2>> uvs;
        std::vector<std::uint8_t> joints;
        std::vector<std::array<float, 4>> weights;
        std::vector<std::uint16_t> indices;

        for (int r = 0; r <= kRings; ++r)
        {
            const float v = static_cast<float>(r) / static_cast<float>(kRings);
            const float lat = v * kPi;
            for (int s = 0; s <= kSides; ++s)
            {
                const float u = static_cast<float>(s) / static_cast<float>(kSides);
                const float lon = u * 2.0f * kPi;
                const float ux = std::sin(lat) * std::cos(lon);
                const float uy = std::cos(lat);
                const float uz = std::sin(lat) * std::sin(lon);
                positions.push_back({cx + ux * rx, cy + uy * ry, cz + uz * rz});
                const float nx = ux / rx;
                const float ny = uy / ry;
                const float nz = uz / rz;
                const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                const float invLen = (len > 1e-6f) ? (1.0f / len) : 1.0f;
                normals.push_back({nx * invLen, ny * invLen, nz * invLen});
                uvs.push_back({u, v});
                joints.push_back(static_cast<std::uint8_t>(joint));
                joints.push_back(0u);
                joints.push_back(0u);
                joints.push_back(0u);
                weights.push_back({1.0f, 0.0f, 0.0f, 0.0f});
            }
        }

        const int stride = kSides + 1;
        for (int r = 0; r < kRings; ++r)
        {
            for (int s = 0; s < kSides; ++s)
            {
                const auto a = static_cast<std::uint16_t>(r * stride + s);
                const auto b = static_cast<std::uint16_t>(a + 1);
                const auto c = static_cast<std::uint16_t>(a + stride);
                const auto d = static_cast<std::uint16_t>(c + 1);
                indices.push_back(a);
                indices.push_back(b);
                indices.push_back(c);
                indices.push_back(b);
                indices.push_back(d);
                indices.push_back(c);
            }
        }

        const int posAcc = PushBuffer(positions, "VEC3", 5126);
        SetVec3Bounds(posAcc, positions);
        const int normAcc = PushBuffer(normals, "VEC3", 5126);
        const int uvAcc = PushBuffer(uvs, "VEC2", 5126);
        const int jAcc = PushBuffer(joints, "VEC4", 5121, 4u);
        const int wAcc = PushBuffer(weights, "VEC4", 5126);
        const int idxAcc = PushBuffer(indices, "SCALAR", 5123);

        const std::size_t meshIdx = m_Model["meshes"].size();
        m_Model["meshes"].push_back({
            {"name", name},
            {"primitives", {{
                {"attributes", {
                    {"POSITION", posAcc},
                    {"NORMAL", normAcc},
                    {"TEXCOORD_0", uvAcc},
                    {"JOINTS_0", jAcc},
                    {"WEIGHTS_0", wAcc},
                }},
                {"indices", idxAcc},
                {"material", material},
            }}},
        });

        const std::size_t nodeIdx = m_Model["nodes"].size();
        m_Model["nodes"].push_back({{"name", name}, {"mesh", meshIdx}, {"skin", 0}});
        m_Model["scenes"][0]["nodes"].push_back(nodeIdx);
    }

    void AddBoxPart(const std::string& name, int joint, int material,
                    float cx, float cy, float cz, float hx, float hy, float hz)
    {
        struct Face { std::array<float, 3> N; std::array<std::array<float, 3>, 4> C; };
        const std::array<Face, 6> faces = {{
            {{0, 0, 1},  {{{cx - hx, cy - hy, cz + hz}, {cx + hx, cy - hy, cz + hz}, {cx + hx, cy + hy, cz + hz}, {cx - hx, cy + hy, cz + hz}}}},
            {{0, 0, -1}, {{{cx + hx, cy - hy, cz - hz}, {cx - hx, cy - hy, cz - hz}, {cx - hx, cy + hy, cz - hz}, {cx + hx, cy + hy, cz - hz}}}},
            {{1, 0, 0},  {{{cx + hx, cy - hy, cz + hz}, {cx + hx, cy - hy, cz - hz}, {cx + hx, cy + hy, cz - hz}, {cx + hx, cy + hy, cz + hz}}}},
            {{-1, 0, 0}, {{{cx - hx, cy - hy, cz - hz}, {cx - hx, cy - hy, cz + hz}, {cx - hx, cy + hy, cz + hz}, {cx - hx, cy + hy, cz - hz}}}},
            {{0, 1, 0},  {{{cx - hx, cy + hy, cz + hz}, {cx + hx, cy + hy, cz + hz}, {cx + hx, cy + hy, cz - hz}, {cx - hx, cy + hy, cz - hz}}}},
            {{0, -1, 0}, {{{cx - hx, cy - hy, cz - hz}, {cx + hx, cy - hy, cz - hz}, {cx + hx, cy - hy, cz + hz}, {cx - hx, cy - hy, cz + hz}}}},
        }};

        std::vector<std::array<float, 3>> positions;
        std::vector<std::array<float, 3>> normals;
        std::vector<std::array<float, 2>> uvs;
        std::vector<std::uint8_t> joints;
        std::vector<std::array<float, 4>> weights;
        std::vector<std::uint16_t> indices;

        for (std::size_t f = 0; f < faces.size(); ++f)
        {
            const auto base = static_cast<std::uint16_t>(f * 4u);
            constexpr std::array<std::array<float, 2>, 4> kQuadUvs = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
            for (int v = 0; v < 4; ++v)
            {
                positions.push_back(faces[f].C[static_cast<std::size_t>(v)]);
                normals.push_back(faces[f].N);
                uvs.push_back(kQuadUvs[static_cast<std::size_t>(v)]);
                joints.push_back(static_cast<std::uint8_t>(joint));
                joints.push_back(0u);
                joints.push_back(0u);
                joints.push_back(0u);
                weights.push_back({1.0f, 0.0f, 0.0f, 0.0f});
            }
            indices.push_back(base);
            indices.push_back(static_cast<std::uint16_t>(base + 1u));
            indices.push_back(static_cast<std::uint16_t>(base + 2u));
            indices.push_back(base);
            indices.push_back(static_cast<std::uint16_t>(base + 2u));
            indices.push_back(static_cast<std::uint16_t>(base + 3u));
        }

        const int posAcc = PushBuffer(positions, "VEC3", 5126);
        SetVec3Bounds(posAcc, positions);
        const int normAcc = PushBuffer(normals, "VEC3", 5126);
        const int uvAcc = PushBuffer(uvs, "VEC2", 5126);
        const int jAcc = PushBuffer(joints, "VEC4", 5121, 4u);
        const int wAcc = PushBuffer(weights, "VEC4", 5126);
        const int idxAcc = PushBuffer(indices, "SCALAR", 5123);

        const std::size_t meshIdx = m_Model["meshes"].size();
        m_Model["meshes"].push_back({
            {"name", name},
            {"primitives", {{
                {"attributes", {
                    {"POSITION", posAcc},
                    {"NORMAL", normAcc},
                    {"TEXCOORD_0", uvAcc},
                    {"JOINTS_0", jAcc},
                    {"WEIGHTS_0", wAcc},
                }},
                {"indices", idxAcc},
                {"material", material},
            }}},
        });

        const std::size_t nodeIdx = m_Model["nodes"].size();
        m_Model["nodes"].push_back({{"name", name}, {"mesh", meshIdx}, {"skin", 0}});
        m_Model["scenes"][0]["nodes"].push_back(nodeIdx);
    }

    std::vector<std::uint8_t> FinishGlb()
    {
        m_Model["skins"][0]["skeleton"] = 0;
        m_Model["skins"][0]["inverseBindMatrices"] = PushBuffer(m_InverseBind, "MAT4", 5126);

        while ((m_Bin.size() % 4u) != 0u)
            m_Bin.push_back(0u);
        m_Model["buffers"][0]["byteLength"] = m_Bin.size();

        std::string jsonStr = m_Model.dump();
        while ((jsonStr.size() % 4u) != 0u)
            jsonStr.push_back(' ');

        const auto jsonLen = static_cast<std::uint32_t>(jsonStr.size());
        const auto binLen = static_cast<std::uint32_t>(m_Bin.size());
        const std::uint32_t totalLen = 12u + 8u + jsonLen + 8u + binLen;

        std::vector<std::uint8_t> glb;
        glb.reserve(totalLen);
        AppendU32(glb, 0x46546C67u);
        AppendU32(glb, 2u);
        AppendU32(glb, totalLen);
        AppendU32(glb, jsonLen);
        AppendU32(glb, 0x4E4F534Au);
        glb.insert(glb.end(), jsonStr.begin(), jsonStr.end());
        AppendU32(glb, binLen);
        AppendU32(glb, 0x004E4942u);
        glb.insert(glb.end(), m_Bin.begin(), m_Bin.end());
        return glb;
    }

    std::uint32_t JointCount() const { return static_cast<std::uint32_t>(m_Centers.size()); }
    std::uint32_t MeshCount() const { return static_cast<std::uint32_t>(m_Model["meshes"].size()); }

  private:
    static void AppendU32(std::vector<std::uint8_t>& out, std::uint32_t value)
    {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
        out.insert(out.end(), bytes, bytes + 4);
    }

    template <typename T>
    int PushBuffer(const std::vector<T>& values, const char* type, int componentType, std::size_t stride = 1u)
    {
        while ((m_Bin.size() % 4u) != 0u)
            m_Bin.push_back(0u);
        const std::size_t byteOffset = m_Bin.size();
        const std::size_t byteLength = values.size() * sizeof(T);
        const auto* raw = reinterpret_cast<const std::uint8_t*>(values.data());
        m_Bin.insert(m_Bin.end(), raw, raw + byteLength);

        const int viewIdx = static_cast<int>(m_Model["bufferViews"].size());
        m_Model["bufferViews"].push_back({
            {"buffer", 0}, {"byteOffset", byteOffset}, {"byteLength", byteLength},
        });
        const int accIdx = static_cast<int>(m_Model["accessors"].size());
        m_Model["accessors"].push_back({
            {"bufferView", viewIdx}, {"componentType", componentType},
            {"count", values.size() / stride}, {"type", type},
        });
        return accIdx;
    }

    void SetVec3Bounds(int accIdx, const std::vector<std::array<float, 3>>& pts)
    {
        if (pts.empty())
            return;
        std::array<float, 3> lo = pts[0];
        std::array<float, 3> hi = pts[0];
        for (const auto& p : pts)
        {
            for (int c = 0; c < 3; ++c)
            {
                lo[static_cast<std::size_t>(c)] = std::min(lo[static_cast<std::size_t>(c)], p[static_cast<std::size_t>(c)]);
                hi[static_cast<std::size_t>(c)] = std::max(hi[static_cast<std::size_t>(c)], p[static_cast<std::size_t>(c)]);
            }
        }
        m_Model["accessors"][static_cast<std::size_t>(accIdx)]["min"] = {lo[0], lo[1], lo[2]};
        m_Model["accessors"][static_cast<std::size_t>(accIdx)]["max"] = {hi[0], hi[1], hi[2]};
    }

    nlohmann::json m_Model;
    std::vector<std::uint8_t> m_Bin;
    std::vector<std::array<float, 3>> m_Centers;
    std::vector<std::array<float, 16>> m_InverseBind;
};

inline std::vector<std::uint8_t> BuildNekoCharacterGlb(Components::NekoCharacterPreset preset,
                                                       Components::NekoPropPreset prop,
                                                       std::uint32_t& outBones,
                                                       std::uint32_t& outParts)
{
    MinimalGlbBuilder b;
    const int hips = b.AddJoint("Hips", -1, 0.0f, 0.96f, 0.0f);
    const int spine = b.AddJoint("Spine", hips, 0.0f, 1.06f, 0.0f);
    const int chest = b.AddJoint("Chest", spine, 0.0f, 1.24f, 0.0f);
    const int upperChest = b.AddJoint("UpperChest", chest, 0.0f, 1.36f, 0.0f);
    const int neck = b.AddJoint("Neck", upperChest, 0.0f, 1.51f, 0.0f);
    const int head = b.AddJoint("Head", neck, 0.0f, 1.61f, 0.0f);

    const int lShoulder = b.AddJoint("LeftShoulder", upperChest, 0.05f, 1.46f, 0.0f);
    const int lUpperArm = b.AddJoint("LeftUpperArm", lShoulder, 0.18f, 1.46f, 0.0f);
    const int lLowerArm = b.AddJoint("LeftLowerArm", lUpperArm, 0.46f, 1.46f, 0.0f);
    const int lHand = b.AddJoint("LeftHand", lLowerArm, 0.73f, 1.46f, 0.0f);

    const int rShoulder = b.AddJoint("RightShoulder", upperChest, -0.05f, 1.46f, 0.0f);
    const int rUpperArm = b.AddJoint("RightUpperArm", rShoulder, -0.18f, 1.46f, 0.0f);
    const int rLowerArm = b.AddJoint("RightLowerArm", rUpperArm, -0.46f, 1.46f, 0.0f);
    const int rHand = b.AddJoint("RightHand", rLowerArm, -0.73f, 1.46f, 0.0f);

    const int lUpperLeg = b.AddJoint("LeftUpperLeg", hips, 0.10f, 0.96f, 0.0f);
    const int lLowerLeg = b.AddJoint("LeftLowerLeg", lUpperLeg, 0.10f, 0.51f, 0.0f);
    const int lFoot = b.AddJoint("LeftFoot", lLowerLeg, 0.10f, 0.06f, 0.0f);
    const int lToes = b.AddJoint("LeftToes", lFoot, 0.10f, 0.02f, 0.11f);

    const int rUpperLeg = b.AddJoint("RightUpperLeg", hips, -0.10f, 0.96f, 0.0f);
    const int rLowerLeg = b.AddJoint("RightLowerLeg", rUpperLeg, -0.10f, 0.51f, 0.0f);
    const int rFoot = b.AddJoint("RightFoot", rLowerLeg, -0.10f, 0.06f, 0.0f);
    const int rToes = b.AddJoint("RightToes", rFoot, -0.10f, 0.02f, 0.11f);

    int matPrimary = 0;
    int matSecondary = 0;
    int matAccent = 0;
    float headScaleX = 1.0f;
    float headScaleY = 1.0f;
    float headScaleZ = 1.0f;
    float torsoScale = 1.0f;

    switch (preset)
    {
    case Components::NekoCharacterPreset::Mannequin:
        matPrimary = b.AddMaterial("NekoCoral", 0.72f, 0.34f, 0.31f, 0.55f, 0.08f);
        matSecondary = b.AddMaterial("NekoSlate", 0.16f, 0.18f, 0.24f, 0.48f, 0.20f);
        matAccent = b.AddMaterial("NekoPinGold", 0.92f, 0.76f, 0.36f, 0.28f, 0.35f);
        break;
    case Components::NekoCharacterPreset::Ninja:
        matPrimary = b.AddMaterial("NinjaGarb", 0.11f, 0.13f, 0.19f, 0.62f, 0.12f);
        matSecondary = b.AddMaterial("NinjaArmor", 0.20f, 0.22f, 0.28f, 0.38f, 0.42f);
        matAccent = b.AddMaterial("NinjaCrimson", 0.78f, 0.14f, 0.18f, 0.45f, 0.10f);
        torsoScale = 0.94f;
        break;
    case Components::NekoCharacterPreset::Pumpkin:
        matPrimary = b.AddMaterial("PumpkinGourd", 0.88f, 0.40f, 0.08f, 0.52f, 0.05f);
        matSecondary = b.AddMaterial("PumpkinVest", 0.22f, 0.17f, 0.14f, 0.68f, 0.06f);
        matAccent = b.AddMaterial("PumpkinStem", 0.20f, 0.52f, 0.22f, 0.58f, 0.05f);
        headScaleX = 1.65f;
        headScaleY = 1.38f;
        headScaleZ = 1.65f;
        torsoScale = 1.08f;
        break;
    }

    b.AddEllipsoidPart("PelvisMesh", hips, matSecondary, 0.0f, 0.96f, 0.0f, 0.155f * torsoScale, 0.09f, 0.105f * torsoScale);
    b.AddEllipsoidPart("SpineMesh", spine, matPrimary, 0.0f, 1.12f, 0.0f, 0.135f * torsoScale, 0.12f, 0.095f * torsoScale);
    b.AddEllipsoidPart("ChestMesh", chest, matPrimary, 0.0f, 1.32f, 0.0f, 0.175f * torsoScale, 0.155f, 0.118f * torsoScale);
    b.AddEllipsoidPart("NeckMesh", neck, matSecondary, 0.0f, 1.53f, 0.0f, 0.052f, 0.07f, 0.052f);
    b.AddEllipsoidPart("HeadMesh", head, matPrimary, 0.0f, 1.68f, 0.0f,
                       0.112f * headScaleX, 0.126f * headScaleY, 0.115f * headScaleZ);

    if (preset == Components::NekoCharacterPreset::Pumpkin)
    {
        b.AddEllipsoidPart("PumpkinStemMesh", head, matAccent, 0.0f, 1.86f, 0.0f, 0.036f, 0.055f, 0.036f);
        b.AddEllipsoidPart("PumpkinLeftEye", head, matSecondary, 0.055f, 1.70f, 0.165f, 0.028f, 0.024f, 0.024f);
        b.AddEllipsoidPart("PumpkinRightEye", head, matSecondary, -0.055f, 1.70f, 0.165f, 0.028f, 0.024f, 0.024f);
    }
    else if (preset == Components::NekoCharacterPreset::Ninja)
    {
        b.AddEllipsoidPart("HeadbandMesh", head, matAccent, 0.0f, 1.73f, 0.0f, 0.118f, 0.025f, 0.120f);
        b.AddEllipsoidPart("WaistSashMesh", hips, matAccent, 0.0f, 0.99f, 0.0f, 0.160f, 0.032f, 0.115f);
    }
    else
    {
        b.AddEllipsoidPart("VisorMesh", head, matAccent, 0.0f, 1.68f, 0.098f, 0.076f, 0.028f, 0.032f);
    }

    b.AddEllipsoidPart("LeftUpperArmMesh", lUpperArm, matPrimary, 0.32f, 1.46f, 0.0f, 0.148f, 0.055f, 0.055f);
    b.AddEllipsoidPart("LeftLowerArmMesh", lLowerArm, matSecondary, 0.595f, 1.46f, 0.0f, 0.138f, 0.046f, 0.046f);
    b.AddEllipsoidPart("LeftHandMesh", lHand, matAccent, 0.78f, 1.46f, 0.0f, 0.062f, 0.034f, 0.044f);

    b.AddEllipsoidPart("RightUpperArmMesh", rUpperArm, matPrimary, -0.32f, 1.46f, 0.0f, 0.148f, 0.055f, 0.055f);
    b.AddEllipsoidPart("RightLowerArmMesh", rLowerArm, matSecondary, -0.595f, 1.46f, 0.0f, 0.138f, 0.046f, 0.046f);
    b.AddEllipsoidPart("RightHandMesh", rHand, matAccent, -0.78f, 1.46f, 0.0f, 0.062f, 0.034f, 0.044f);

    b.AddEllipsoidPart("LeftUpperLegMesh", lUpperLeg, matPrimary, 0.10f, 0.735f, 0.0f, 0.075f, 0.238f, 0.078f);
    b.AddEllipsoidPart("LeftLowerLegMesh", lLowerLeg, matSecondary, 0.10f, 0.285f, 0.0f, 0.060f, 0.228f, 0.065f);
    b.AddEllipsoidPart("LeftFootMesh", lFoot, matAccent, 0.10f, 0.055f, 0.05f, 0.060f, 0.050f, 0.112f);
    b.AddEllipsoidPart("LeftToesMesh", lToes, matSecondary, 0.10f, 0.030f, 0.135f, 0.050f, 0.024f, 0.046f);

    b.AddEllipsoidPart("RightUpperLegMesh", rUpperLeg, matPrimary, -0.10f, 0.735f, 0.0f, 0.075f, 0.238f, 0.078f);
    b.AddEllipsoidPart("RightLowerLegMesh", rLowerLeg, matSecondary, -0.10f, 0.285f, 0.0f, 0.060f, 0.228f, 0.065f);
    b.AddEllipsoidPart("RightFootMesh", rFoot, matAccent, -0.10f, 0.055f, 0.05f, 0.060f, 0.050f, 0.112f);
    b.AddEllipsoidPart("RightToesMesh", rToes, matSecondary, -0.10f, 0.030f, 0.135f, 0.050f, 0.024f, 0.046f);

    if (prop == Components::NekoPropPreset::Sword)
    {
        const int matBlade = b.AddMaterial("SwordSteel", 0.80f, 0.84f, 0.90f, 0.18f, 0.92f);
        const int matGuard = b.AddMaterial("SwordGuard", 0.84f, 0.66f, 0.24f, 0.28f, 0.75f);
        const int matGrip = b.AddMaterial("SwordGrip", 0.18f, 0.12f, 0.10f, 0.75f, 0.05f);
        b.AddBoxPart("SwordGripMesh", rHand, matGrip, -0.78f, 1.46f, 0.02f, 0.018f, 0.018f, 0.11f);
        b.AddBoxPart("SwordGuardMesh", rHand, matGuard, -0.78f, 1.46f, 0.14f, 0.085f, 0.016f, 0.016f);
        b.AddBoxPart("SwordBladeMesh", rHand, matBlade, -0.78f, 1.46f, 0.56f, 0.024f, 0.008f, 0.42f);
    }

    outBones = b.JointCount();
    outParts = b.MeshCount();
    return b.FinishGlb();
}

} // namespace Detail

inline NekoDemoSpawnReport SpawnNekoDemoEntity(ECS::World& world,
                                               const Components::Transform& rootTransform = {},
                                               const Components::NekoAnimator& initialComp = {},
                                               ECS::EntityHandle parentEntity = {})
{
    NekoDemoSpawnReport report;
    auto* rs = EngineCore::GetInstance().GetRenderServices();
    if (!rs)
    {
        report.Message = "RenderServices unavailable; cannot spawn rigged character.";
        return report;
    }

    const std::vector<std::uint8_t> glbBytes = Detail::BuildNekoCharacterGlb(
        initialComp.CharacterPreset, initialComp.PropPreset, report.BoneCount, report.PartCount);
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::string fileName =
        std::string("neko_") + NekoCharacterPresetName(initialComp.CharacterPreset) + "_" +
        NekoPropPresetName(initialComp.PropPreset) + ".glb";
    const std::filesystem::path glbPath =
        am.GetAssetRoot() / "AnimationDemos" / "NekoAnimator" / fileName;

    std::error_code ec;
    std::filesystem::create_directories(glbPath.parent_path(), ec);
    {
        std::ofstream out(glbPath, std::ios::binary | std::ios::trunc);
        if (out.is_open())
            out.write(reinterpret_cast<const char*>(glbBytes.data()),
                      static_cast<std::streamsize>(glbBytes.size()));
    }
    Editor::EditorSceneCommands::Get().RegisterImportedAssets({glbPath});
    const GUID modelGuid = am.GetRegistry().GetOrCreateAssetGUID(glbPath);

    auto model = std::make_shared<ModelAsset>(modelGuid, glbPath);
    if (!model->LoadFromData(std::span<const uint8>(glbBytes.data(), glbBytes.size())) || !model->IsLoaded())
    {
        report.Message = "Failed to load generated Neko Animator GLB rig.";
        return report;
    }

    Engine::Renderer::ModelEntityFactoryOptions opts{};
    opts.SpawnImportedCameras = false;
    opts.SpawnImportedLights = false;
    opts.SpawnImportedHelperNodes = false;

    const std::string rigName =
        std::string("Neko Animator (") + NekoCharacterPresetName(initialComp.CharacterPreset) + ")";
    const Engine::Renderer::ModelEntityResult spawned =
        Engine::Renderer::ModelEntityFactory::CreateFromModel(
            *rs, world, *model, modelGuid, rigName, opts);
    if (!spawned.IsValid())
    {
        report.Message = "ModelEntityFactory returned an invalid entity.";
        return report;
    }

    world.AddComponentImmediate(spawned.rootEntity, Components::MakeName(rigName));
    world.AddComponentImmediate(spawned.rootEntity, rootTransform);
    world.AddComponentImmediate(spawned.rootEntity, initialComp);
    if (parentEntity.IsValid() && world.IsValid(parentEntity))
        world.AddComponentImmediate(spawned.rootEntity, Components::Parent{parentEntity});

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(spawned.rootEntity);

    report.RootEntity = spawned.rootEntity;
    report.Message = "Spawned " + rigName + " (" + std::to_string(report.BoneCount) +
                     " bones, " + std::to_string(report.PartCount) + " segments).";
    return report;
}

inline NekoDemoSpawnReport SwitchNekoCharacterRig(ECS::World& world,
                                                  ECS::EntityHandle existingRoot,
                                                  Components::NekoCharacterPreset character,
                                                  Components::NekoPropPreset prop)
{
    Components::Transform savedXf{};
    Components::NekoAnimator savedComp{};
    ECS::EntityHandle savedParent{};

    if (existingRoot.IsValid() && world.IsValid(existingRoot))
    {
        if (const auto* xf = world.GetComponent<Components::Transform>(existingRoot))
            savedXf = *xf;
        if (const auto* c = world.GetComponent<Components::NekoAnimator>(existingRoot))
            savedComp = *c;
        if (const auto* p = world.GetComponent<Components::Parent>(existingRoot))
            savedParent = p->Entity;
        Components::DestroySubtree(world, existingRoot);
    }
    savedComp.CharacterPreset = character;
    savedComp.PropPreset = prop;
    return SpawnNekoDemoEntity(world, savedXf, savedComp, savedParent);
}

} // namespace GameEngine::NekoAnimator
