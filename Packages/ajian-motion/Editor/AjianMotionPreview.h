#pragma once

#include "AjianMotionBridge.h"
#include "Animation/HumanBone.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine::AjianMotion::Preview
{

struct RigJointDef
{
    Animation::HumanBone Bone = Animation::HumanBone::None;
    const char* Name = "";
    int Parent = -1;
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
};

// Right is -X and Left is +X in glTF right-handed +Z-forward coordinates.
inline constexpr std::array<RigJointDef, 22> kRigJoints = {{
    {Animation::HumanBone::Hips, "Hips", -1, 0.0f, 0.96f, 0.0f},
    {Animation::HumanBone::Spine, "Spine", 0, 0.0f, 1.06f, 0.0f},
    {Animation::HumanBone::Chest, "Chest", 1, 0.0f, 1.24f, 0.0f},
    {Animation::HumanBone::UpperChest, "UpperChest", 2, 0.0f, 1.36f, 0.0f},
    {Animation::HumanBone::Neck, "Neck", 3, 0.0f, 1.51f, 0.0f},
    {Animation::HumanBone::Head, "Head", 4, 0.0f, 1.61f, 0.0f},

    {Animation::HumanBone::LeftShoulder, "LeftShoulder", 3, 0.05f, 1.46f, 0.0f},
    {Animation::HumanBone::LeftUpperArm, "LeftUpperArm", 6, 0.18f, 1.46f, 0.0f},
    {Animation::HumanBone::LeftLowerArm, "LeftLowerArm", 7, 0.46f, 1.46f, 0.0f},
    {Animation::HumanBone::LeftHand, "LeftHand", 8, 0.73f, 1.46f, 0.0f},

    {Animation::HumanBone::RightShoulder, "RightShoulder", 3, -0.05f, 1.46f, 0.0f},
    {Animation::HumanBone::RightUpperArm, "RightUpperArm", 10, -0.18f, 1.46f, 0.0f},
    {Animation::HumanBone::RightLowerArm, "RightLowerArm", 11, -0.46f, 1.46f, 0.0f},
    {Animation::HumanBone::RightHand, "RightHand", 12, -0.73f, 1.46f, 0.0f},

    {Animation::HumanBone::LeftUpperLeg, "LeftUpperLeg", 0, 0.10f, 0.96f, 0.0f},
    {Animation::HumanBone::LeftLowerLeg, "LeftLowerLeg", 14, 0.10f, 0.51f, 0.0f},
    {Animation::HumanBone::LeftFoot, "LeftFoot", 15, 0.10f, 0.06f, 0.0f},
    {Animation::HumanBone::LeftToes, "LeftToes", 16, 0.10f, 0.02f, 0.11f},

    {Animation::HumanBone::RightUpperLeg, "RightUpperLeg", 0, -0.10f, 0.96f, 0.0f},
    {Animation::HumanBone::RightLowerLeg, "RightLowerLeg", 18, -0.10f, 0.51f, 0.0f},
    {Animation::HumanBone::RightFoot, "RightFoot", 19, -0.10f, 0.06f, 0.0f},
    {Animation::HumanBone::RightToes, "RightToes", 20, -0.10f, 0.02f, 0.11f},
}};

class MinimalGlbBuilder
{
  public:
    MinimalGlbBuilder()
    {
        m_Model["asset"] = {{"version", "2.0"}, {"generator", "Lucia Ajian Motion"}};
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
                : std::array<float, 3>{x - m_Centers[parent][0],
                                       y - m_Centers[parent][1],
                                       z - m_Centers[parent][2]};
        m_Centers.push_back(pos);
        // Column-major inverse bind matrix = Translation(-x, -y, -z).
        m_InverseBind.push_back({1.0f, 0.0f, 0.0f, 0.0f,
                                 0.0f, 1.0f, 0.0f, 0.0f,
                                 0.0f, 0.0f, 1.0f, 0.0f,
                                 -x, -y, -z, 1.0f});
        m_Model["nodes"].push_back({{"name", name}, {"translation", {offset[0], offset[1], offset[2]}}});
        if (parent >= 0)
            m_Model["nodes"][parent]["children"].push_back(idx);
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

    void AddAnimationClip(const std::string& name,
                          const std::vector<float>& times,
                          const std::vector<std::array<float, 3>>& hipsTranslations,
                          const std::array<std::vector<std::array<float, 4>>, kRigJoints.size()>& jointRotations)
    {
        if (times.size() < 2u || hipsTranslations.size() != times.size())
            return;

        const int timeAcc = PushBuffer(times, "SCALAR", 5126);
        m_Model["accessors"][timeAcc]["min"] = {times.front()};
        m_Model["accessors"][timeAcc]["max"] = {times.back()};

        nlohmann::json samplers = nlohmann::json::array();
        nlohmann::json channels = nlohmann::json::array();

        const int transAcc = PushBuffer(hipsTranslations, "VEC3", 5126);
        const int transSampler = static_cast<int>(samplers.size());
        samplers.push_back({{"input", timeAcc}, {"output", transAcc}, {"interpolation", "LINEAR"}});
        channels.push_back({{"sampler", transSampler}, {"target", {{"node", 0}, {"path", "translation"}}}});

        for (std::size_t j = 0; j < kRigJoints.size(); ++j)
        {
            if (jointRotations[j].size() != times.size())
                continue;
            const int rotAcc = PushBuffer(jointRotations[j], "VEC4", 5126);
            const int rotSampler = static_cast<int>(samplers.size());
            samplers.push_back({{"input", timeAcc}, {"output", rotAcc}, {"interpolation", "LINEAR"}});
            channels.push_back({{"sampler", rotSampler}, {"target", {{"node", static_cast<int>(j)}, {"path", "rotation"}}}});
        }

        m_Model["animations"].push_back({
            {"name", name.empty() ? std::string("Motion") : name},
            {"samplers", std::move(samplers)},
            {"channels", std::move(channels)},
        });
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
        AppendU32(glb, 0x46546C67u); // "glTF"
        AppendU32(glb, 2u);
        AppendU32(glb, totalLen);
        AppendU32(glb, jsonLen);
        AppendU32(glb, 0x4E4F534Au); // "JSON"
        glb.insert(glb.end(), jsonStr.begin(), jsonStr.end());
        AppendU32(glb, binLen);
        AppendU32(glb, 0x004E4942u); // "BIN\0"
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
            {"buffer", 0},
            {"byteOffset", byteOffset},
            {"byteLength", byteLength},
        });
        const int accIdx = static_cast<int>(m_Model["accessors"].size());
        m_Model["accessors"].push_back({
            {"bufferView", viewIdx},
            {"componentType", componentType},
            {"count", values.size() / stride},
            {"type", type},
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
                lo[c] = std::min(lo[c], p[c]);
                hi[c] = std::max(hi[c], p[c]);
            }
        }
        m_Model["accessors"][accIdx]["min"] = {lo[0], lo[1], lo[2]};
        m_Model["accessors"][accIdx]["max"] = {hi[0], hi[1], hi[2]};
    }

    nlohmann::json m_Model;
    std::vector<std::uint8_t> m_Bin;
    std::vector<std::array<float, 3>> m_Centers;
    std::vector<std::array<float, 16>> m_InverseBind;
};

inline void PopulateNeutralHumanoid(MinimalGlbBuilder& b)
{
    for (const RigJointDef& j : kRigJoints)
        b.AddJoint(j.Name, j.Parent, j.X, j.Y, j.Z);

    constexpr int hips = 0;
    constexpr int spine = 1;
    constexpr int chest = 2;
    constexpr int neck = 4;
    constexpr int head = 5;
    constexpr int lUpperArm = 7;
    constexpr int lLowerArm = 8;
    constexpr int lHand = 9;
    constexpr int rUpperArm = 11;
    constexpr int rLowerArm = 12;
    constexpr int rHand = 13;
    constexpr int lUpperLeg = 14;
    constexpr int lLowerLeg = 15;
    constexpr int lFoot = 16;
    constexpr int lToes = 17;
    constexpr int rUpperLeg = 18;
    constexpr int rLowerLeg = 19;
    constexpr int rFoot = 20;
    constexpr int rToes = 21;

    const int matSuit = b.AddMaterial("AjianSuit", 0.14f, 0.42f, 0.48f, 0.52f, 0.15f);
    const int matJoint = b.AddMaterial("AjianJoint", 0.12f, 0.17f, 0.22f, 0.40f, 0.35f);
    const int matVisor = b.AddMaterial("AjianVisor", 0.42f, 0.85f, 0.84f, 0.22f, 0.45f);

    b.AddEllipsoidPart("PelvisMesh", hips, matJoint, 0.0f, 0.96f, 0.0f, 0.16f, 0.09f, 0.11f);
    b.AddEllipsoidPart("SpineMesh", spine, matSuit, 0.0f, 1.12f, 0.0f, 0.14f, 0.12f, 0.10f);
    b.AddEllipsoidPart("ChestMesh", chest, matSuit, 0.0f, 1.32f, 0.0f, 0.18f, 0.16f, 0.12f);
    b.AddEllipsoidPart("NeckMesh", neck, matJoint, 0.0f, 1.53f, 0.0f, 0.055f, 0.07f, 0.055f);
    b.AddEllipsoidPart("HeadMesh", head, matSuit, 0.0f, 1.67f, 0.0f, 0.105f, 0.125f, 0.115f);
    b.AddEllipsoidPart("VisorMesh", head, matVisor, 0.0f, 1.68f, 0.095f, 0.078f, 0.032f, 0.035f);

    b.AddEllipsoidPart("LeftUpperArmMesh", lUpperArm, matSuit, 0.32f, 1.46f, 0.0f, 0.15f, 0.058f, 0.058f);
    b.AddEllipsoidPart("LeftLowerArmMesh", lLowerArm, matJoint, 0.595f, 1.46f, 0.0f, 0.14f, 0.048f, 0.048f);
    b.AddEllipsoidPart("LeftHandMesh", lHand, matVisor, 0.78f, 1.46f, 0.0f, 0.065f, 0.034f, 0.046f);

    b.AddEllipsoidPart("RightUpperArmMesh", rUpperArm, matSuit, -0.32f, 1.46f, 0.0f, 0.15f, 0.058f, 0.058f);
    b.AddEllipsoidPart("RightLowerArmMesh", rLowerArm, matJoint, -0.595f, 1.46f, 0.0f, 0.14f, 0.048f, 0.048f);
    b.AddEllipsoidPart("RightHandMesh", rHand, matVisor, -0.78f, 1.46f, 0.0f, 0.065f, 0.034f, 0.046f);

    b.AddEllipsoidPart("LeftUpperLegMesh", lUpperLeg, matSuit, 0.10f, 0.735f, 0.0f, 0.078f, 0.24f, 0.082f);
    b.AddEllipsoidPart("LeftLowerLegMesh", lLowerLeg, matJoint, 0.10f, 0.285f, 0.0f, 0.062f, 0.23f, 0.068f);
    b.AddEllipsoidPart("LeftFootMesh", lFoot, matSuit, 0.10f, 0.055f, 0.05f, 0.060f, 0.050f, 0.115f);
    b.AddEllipsoidPart("LeftToesMesh", lToes, matVisor, 0.10f, 0.030f, 0.135f, 0.052f, 0.025f, 0.048f);

    b.AddEllipsoidPart("RightUpperLegMesh", rUpperLeg, matSuit, -0.10f, 0.735f, 0.0f, 0.078f, 0.24f, 0.082f);
    b.AddEllipsoidPart("RightLowerLegMesh", rLowerLeg, matJoint, -0.10f, 0.285f, 0.0f, 0.062f, 0.23f, 0.068f);
    b.AddEllipsoidPart("RightFootMesh", rFoot, matSuit, -0.10f, 0.055f, 0.05f, 0.060f, 0.050f, 0.115f);
    b.AddEllipsoidPart("RightToesMesh", rToes, matVisor, -0.10f, 0.030f, 0.135f, 0.052f, 0.025f, 0.048f);
}

inline std::vector<std::uint8_t> BuildAjianHumanoidGlb(std::uint32_t& outBones, std::uint32_t& outParts)
{
    MinimalGlbBuilder b;
    PopulateNeutralHumanoid(b);
    outBones = b.JointCount();
    outParts = b.MeshCount();
    return b.FinishGlb();
}

inline Mathematics::Quaternion SafeNormalizedQuat(const Mathematics::Quaternion& q)
{
    const glm::quat& g = q.GetGLM();
    const float lenSq = g.x * g.x + g.y * g.y + g.z * g.z + g.w * g.w;
    if (!std::isfinite(lenSq) || lenSq < 1e-8f)
        return Mathematics::Quaternion::Identity();
    const float inv = 1.0f / std::sqrt(lenSq);
    return Mathematics::Quaternion(g.w * inv, g.x * inv, g.y * inv, g.z * inv);
}

inline std::vector<std::uint8_t> BuildAjianAnimatedHumanoidGlb(const AjianMotionClip& clip,
                                                               const std::string& clipName)
{
    MinimalGlbBuilder b;
    PopulateNeutralHumanoid(b);

    AjianClipMotionSource source(clip);
    const float duration = std::max(source.GetDurationSeconds(), 0.05f);
    constexpr std::size_t kMaxSamples = 180u;
    const std::size_t sampleCount =
        std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(duration * 24.0f)) + 1u, 2u, kMaxSamples);

    std::vector<float> times;
    std::vector<std::array<float, 3>> hipsTranslations;
    std::array<std::vector<std::array<float, 4>>, kRigJoints.size()> jointRotations;
    times.reserve(sampleCount);
    hipsTranslations.reserve(sampleCount);
    for (auto& track : jointRotations)
        track.reserve(sampleCount);

    Animation::CanonicalHumanoidPose pose;
    for (std::size_t i = 0; i < sampleCount; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(sampleCount - 1u);
        const float t = u * duration;
        times.push_back(t);

        pose.Reset();
        source.Sample(t, pose);

        const Mathematics::Vector3 rootPos =
            pose.HasRootTranslation ? pose.RootTranslation : Mathematics::Vector3{0.0f, 0.96f, 0.0f};
        hipsTranslations.push_back({rootPos.x, rootPos.y, rootPos.z});

        for (std::size_t j = 0; j < kRigJoints.size(); ++j)
        {
            const auto slot = static_cast<std::size_t>(kRigJoints[j].Bone);
            const Mathematics::Quaternion q =
                (slot < pose.HasRotation.size() && pose.HasRotation[slot])
                    ? SafeNormalizedQuat(pose.LocalRotations[slot])
                    : Mathematics::Quaternion::Identity();
            const glm::quat& gq = q.GetGLM();
            jointRotations[j].push_back({gq.x, gq.y, gq.z, gq.w});
        }
    }

    b.AddAnimationClip(clipName.empty() ? clip.Name : clipName, times, hipsTranslations, jointRotations);
    return b.FinishGlb();
}

namespace Detail
{

struct RgbaCanvas
{
    std::uint32_t Size = 0;
    std::vector<std::uint8_t> Pixels;

    RgbaCanvas(std::uint32_t size)
        : Size(size)
        , Pixels(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u, 0u)
    {
    }

    void BlendPixel(int x, int y, float r, float g, float b, float alpha)
    {
        if (alpha <= 0.001f || x < 0 || y < 0 || x >= static_cast<int>(Size) || y >= static_cast<int>(Size))
            return;
        const float a = std::clamp(alpha, 0.0f, 1.0f);
        const std::size_t idx =
            (static_cast<std::size_t>(y) * static_cast<std::size_t>(Size) + static_cast<std::size_t>(x)) * 4u;
        const float inv = 1.0f - a;
        Pixels[idx + 0] = static_cast<std::uint8_t>(std::clamp(r * a + static_cast<float>(Pixels[idx + 0]) * inv, 0.0f, 255.0f));
        Pixels[idx + 1] = static_cast<std::uint8_t>(std::clamp(g * a + static_cast<float>(Pixels[idx + 1]) * inv, 0.0f, 255.0f));
        Pixels[idx + 2] = static_cast<std::uint8_t>(std::clamp(b * a + static_cast<float>(Pixels[idx + 2]) * inv, 0.0f, 255.0f));
        Pixels[idx + 3] = 255u;
    }

    void DrawCapsule(float x0, float y0, float x1, float y1, float radius, float r, float g, float b, float alpha)
    {
        const int minX = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - radius - 1.5f)));
        const int maxX = std::min(static_cast<int>(Size) - 1, static_cast<int>(std::ceil(std::max(x0, x1) + radius + 1.5f)));
        const int minY = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - radius - 1.5f)));
        const int maxY = std::min(static_cast<int>(Size) - 1, static_cast<int>(std::ceil(std::max(y0, y1) + radius + 1.5f)));
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float segLenSq = dx * dx + dy * dy;

        for (int y = minY; y <= maxY; ++y)
        {
            const float py = static_cast<float>(y) + 0.5f;
            for (int x = minX; x <= maxX; ++x)
            {
                const float px = static_cast<float>(x) + 0.5f;
                float t = 0.0f;
                if (segLenSq > 1e-6f)
                    t = std::clamp(((px - x0) * dx + (py - y0) * dy) / segLenSq, 0.0f, 1.0f);
                const float cx = x0 + dx * t;
                const float cy = y0 + dy * t;
                const float dist = std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
                const float cov = std::clamp(radius + 0.65f - dist, 0.0f, 1.0f);
                if (cov > 0.0f)
                    BlendPixel(x, y, r, g, b, alpha * cov);
            }
        }
    }

    void DrawDisc(float cx, float cy, float radius, float r, float g, float b, float alpha)
    {
        DrawCapsule(cx, cy, cx, cy, radius, r, g, b, alpha);
    }
};

inline std::array<Mathematics::Vector3, kRigJoints.size()> EvaluateWorldJoints(
    const Animation::CanonicalHumanoidPose& pose)
{
    std::array<Mathematics::Vector3, kRigJoints.size()> worldPos{};
    std::array<Mathematics::Quaternion, kRigJoints.size()> worldRot{};

    for (std::size_t i = 0; i < kRigJoints.size(); ++i)
    {
        const RigJointDef& def = kRigJoints[i];
        const auto slot = static_cast<std::size_t>(def.Bone);
        const Mathematics::Quaternion localRot =
            (slot < pose.HasRotation.size() && pose.HasRotation[slot])
                ? SafeNormalizedQuat(pose.LocalRotations[slot])
                : Mathematics::Quaternion::Identity();

        if (def.Parent < 0)
        {
            worldPos[i] = pose.HasRootTranslation ? pose.RootTranslation : Mathematics::Vector3{def.X, def.Y, def.Z};
            worldRot[i] = localRot;
        }
        else
        {
            const RigJointDef& parentDef = kRigJoints[static_cast<std::size_t>(def.Parent)];
            const Mathematics::Vector3 localOff{def.X - parentDef.X, def.Y - parentDef.Y, def.Z - parentDef.Z};
            worldPos[i] = worldPos[static_cast<std::size_t>(def.Parent)] +
                          worldRot[static_cast<std::size_t>(def.Parent)].Rotate(localOff);
            worldRot[i] = worldRot[static_cast<std::size_t>(def.Parent)] * localRot;
        }
    }
    return worldPos;
}

} // namespace Detail

/// Renders a crisp procedural skeleton pose-trail thumbnail for an MIT Ajian motion clip.
/// Never touches third-party character artwork.
inline bool RenderAjianMotionThumbnail(const AjianMotionClip& clip,
                                       std::uint32_t size,
                                       std::vector<std::uint8_t>& outRgba)
{
    if (size < 32u || clip.Frames.empty())
        return false;

    AjianClipMotionSource source(clip);
    const float duration = std::max(source.GetDurationSeconds(), 0.0f);

    Detail::RgbaCanvas canvas(size);
    const float fSize = static_cast<float>(size);

    // Subtle dark studio gradient background.
    for (std::uint32_t y = 0; y < size; ++y)
    {
        const float v = static_cast<float>(y) / fSize;
        const auto r = static_cast<std::uint8_t>(22.0f + (13.0f - 22.0f) * v);
        const auto g = static_cast<std::uint8_t>(27.0f + (16.0f - 27.0f) * v);
        const auto b = static_cast<std::uint8_t>(35.0f + (22.0f - 35.0f) * v);
        for (std::uint32_t x = 0; x < size; ++x)
        {
            const std::size_t idx =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)) * 4u;
            canvas.Pixels[idx + 0] = r;
            canvas.Pixels[idx + 1] = g;
            canvas.Pixels[idx + 2] = b;
            canvas.Pixels[idx + 3] = 255u;
        }
    }

    auto sampleJointsAt = [&](float u) {
        Animation::CanonicalHumanoidPose p;
        p.Reset();
        source.Sample(duration * std::clamp(u, 0.0f, 1.0f), p);
        return Detail::EvaluateWorldJoints(p);
    };

    const std::array<float, 4> kTrailU = {0.14f, 0.34f, 0.78f, 0.50f};
    std::array<std::array<Mathematics::Vector3, kRigJoints.size()>, 4> sampledPos{};
    for (std::size_t s = 0; s < kTrailU.size(); ++s)
        sampledPos[s] = sampleJointsAt(kTrailU[s]);

    // 3/4 view angle matching forward +Z toward viewer-right.
    constexpr float kYaw = 0.62f;
    constexpr float kPitch = 0.24f;
    const float cosY = std::cos(kYaw);
    const float sinY = std::sin(kYaw);
    const float cosP = std::cos(kPitch);
    const float sinP = std::sin(kPitch);

    auto projectRaw = [&](const Mathematics::Vector3& wp) -> std::array<float, 2> {
        const float rx = wp.x * cosY + wp.z * sinY;
        const float rz = -wp.x * sinY + wp.z * cosY;
        const float ry = wp.y * cosP - rz * sinP;
        return {rx, ry};
    };

    // Frame bounds cleanly across hero pose and ground underneath hero hips.
    float minX = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float minY = std::numeric_limits<float>::max();
    float maxY = std::numeric_limits<float>::lowest();
    auto expand = [&](const Mathematics::Vector3& wp) {
        const auto p = projectRaw(wp);
        minX = std::min(minX, p[0]);
        maxX = std::max(maxX, p[0]);
        minY = std::min(minY, p[1]);
        maxY = std::max(maxY, p[1]);
    };
    const auto& hero = sampledPos[3];
    for (const auto& wp : hero)
        expand(wp);
    expand({hero[0].x, 0.0f, hero[0].z});
    for (std::size_t s = 0; s < 3; ++s)
        expand(sampledPos[s][0]);

    const float spanX = std::max(maxX - minX, 0.9f);
    const float spanY = std::max(maxY - minY, 1.5f);
    const float scale = (fSize * 0.72f) / std::max(spanX, spanY);
    const float midX = 0.5f * (minX + maxX);
    const float midY = 0.5f * (minY + maxY);

    auto project = [&](const Mathematics::Vector3& wp) -> std::array<float, 2> {
        const auto p = projectRaw(wp);
        return {fSize * 0.5f + (p[0] - midX) * scale,
                fSize * 0.52f - (p[1] - midY) * scale};
    };

    // Subtle ground grid centered on hero hips XZ.
    const float gx0 = hero[0].x;
    const float gz0 = hero[0].z;
    for (int i = -3; i <= 3; ++i)
    {
        const float d = static_cast<float>(i) * 0.45f;
        const auto a0 = project({gx0 + d, 0.0f, gz0 - 1.35f});
        const auto a1 = project({gx0 + d, 0.0f, gz0 + 1.35f});
        canvas.DrawCapsule(a0[0], a0[1], a1[0], a1[1], std::max(0.55f, fSize * 0.003f), 78.0f, 96.0f, 118.0f, 0.24f);
        const auto b0 = project({gx0 - 1.35f, 0.0f, gz0 + d});
        const auto b1 = project({gx0 + 1.35f, 0.0f, gz0 + d});
        canvas.DrawCapsule(b0[0], b0[1], b1[0], b1[1], std::max(0.55f, fSize * 0.003f), 78.0f, 96.0f, 118.0f, 0.24f);
    }

    // Ground root path trajectory.
    constexpr int kPathSamples = 16;
    Mathematics::Vector3 prevGround{};
    for (int i = 0; i < kPathSamples; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(kPathSamples - 1);
        const auto jp = sampleJointsAt(u);
        const Mathematics::Vector3 gpos{jp[0].x, 0.005f, jp[0].z};
        if (i > 0)
        {
            const auto p0 = project(prevGround);
            const auto p1 = project(gpos);
            canvas.DrawCapsule(p0[0], p0[1], p1[0], p1[1], std::max(1.0f, fSize * 0.006f), 64.0f, 204.0f, 212.0f, 0.42f);
        }
        prevGround = gpos;
    }

    // Soft contact shadow ellipse under hero hips.
    const auto shadowC = project({hero[0].x, 0.0f, hero[0].z});
    canvas.DrawDisc(shadowC[0], shadowC[1], fSize * 0.095f, 6.0f, 8.0f, 12.0f, 0.32f);

    auto drawSkeleton = [&](const std::array<Mathematics::Vector3, kRigJoints.size()>& joints,
                            float r, float g, float b, float alpha, float limbRadius, bool accentExtremities) {
        for (std::size_t i = 1; i < kRigJoints.size(); ++i)
        {
            const int parent = kRigJoints[i].Parent;
            if (parent < 0)
                continue;
            const auto p0 = project(joints[static_cast<std::size_t>(parent)]);
            const auto p1 = project(joints[i]);
            canvas.DrawCapsule(p0[0], p0[1], p1[0], p1[1], limbRadius, r, g, b, alpha);
        }

        const auto headC = project(joints[5]);
        const float headRad = std::max(limbRadius * 2.25f, 0.095f * scale);
        canvas.DrawDisc(headC[0], headC[1] - headRad * 0.35f, headRad, r, g, b, alpha * 0.96f);

        if (accentExtremities)
        {
            const std::array<std::size_t, 4> extremities = {9, 13, 17, 21};
            for (const std::size_t ex : extremities)
            {
                const auto pe = project(joints[ex]);
                canvas.DrawDisc(pe[0], pe[1], limbRadius * 1.35f, 245.0f, 185.0f, 92.0f, 0.95f);
            }
            for (std::size_t i = 0; i < kRigJoints.size(); ++i)
            {
                if (i == 5)
                    continue;
                const auto pj = project(joints[i]);
                canvas.DrawDisc(pj[0], pj[1], limbRadius * 0.72f, 232.0f, 246.0f, 250.0f, 0.90f);
            }
        }
    };

    const float baseRadius = std::max(1.8f, fSize * 0.017f);
    // Ghosted motion-trail poses (early, mid-early, late).
    drawSkeleton(sampledPos[0], 78.0f, 148.0f, 168.0f, 0.16f, baseRadius * 0.72f, false);
    drawSkeleton(sampledPos[1], 88.0f, 172.0f, 190.0f, 0.24f, baseRadius * 0.78f, false);
    drawSkeleton(sampledPos[2], 102.0f, 188.0f, 204.0f, 0.20f, baseRadius * 0.75f, false);

    // Crisp hero pose at mid-clip.
    drawSkeleton(hero, 92.0f, 214.0f, 224.0f, 0.97f, baseRadius, true);

    outRgba = std::move(canvas.Pixels);
    return true;
}

} // namespace GameEngine::AjianMotion::Preview
