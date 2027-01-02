#pragma once

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Engine/Rendering/ModelEntityFactory.h"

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

namespace GameEngine::CrayonHumans
{

struct CrayonDemoSpawnReport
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
        m_Model["asset"] = {{"version", "2.0"}, {"generator", "Lucia Crayon Humans"}};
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

    int AddMaterial(const char* name, float r, float g, float b, float roughness, float metallic = 0.04f)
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
        constexpr int kRings = 12;
        constexpr int kSides = 16;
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

inline std::vector<std::uint8_t> BuildCrayonHumanoidGlb(const Components::CrayonCharacter& comp,
                                                        std::uint32_t& outBones,
                                                        std::uint32_t& outParts)
{
    const auto styles = GetBuiltInCrayonStylePresets();
    const auto& style = styles[std::min<std::size_t>(comp.ShadingStyle, styles.size() - 1u)];
    const auto skinTones = GetBuiltInCrayonSkinTones();
    const auto& skin = skinTones[std::min<std::size_t>(comp.SkinTonePreset, skinTones.size() - 1u)];
    const auto looks = GetBuiltInCrayonOutfitLooks();
    const auto& look = looks[std::min<std::size_t>(comp.OutfitLook, looks.size() - 1u)];
    const bool clayMode = (comp.DisplayMode == static_cast<std::uint8_t>(CrayonDisplayMode::BodyClay));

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

    const int matSkin = clayMode
        ? b.AddMaterial("CrayonClay", 0.78f, 0.75f, 0.72f, 0.85f, 0.02f)
        : b.AddMaterial("CrayonSkin", skin.Color[0], skin.Color[1], skin.Color[2], style.Roughness, 0.02f);
    const int matTop = clayMode
        ? matSkin
        : b.AddMaterial("CrayonTop", look.TopColor[0], look.TopColor[1], look.TopColor[2], style.Roughness, 0.05f);
    const int matBottom = clayMode
        ? matSkin
        : b.AddMaterial("CrayonBottom", look.BottomColor[0], look.BottomColor[1], look.BottomColor[2], style.Roughness, 0.04f);
    const int matShoes = clayMode
        ? matSkin
        : b.AddMaterial("CrayonShoes", look.ShoeColor[0], look.ShoeColor[1], look.ShoeColor[2], 0.62f, 0.06f);
    const int matHair = clayMode
        ? matSkin
        : b.AddMaterial("CrayonHair", 0.18f, 0.15f, 0.13f, 0.68f, 0.04f);
    const int matEyes = b.AddMaterial("CrayonEyes", 0.12f, 0.12f, 0.15f, 0.25f, 0.08f);

    const bool barefoot = (comp.Footwear == static_cast<std::uint8_t>(CrayonFootwear::Barefoot));
    const int footMat = barefoot ? matSkin : matShoes;

    b.AddEllipsoidPart("PelvisMesh", hips, matBottom, 0.0f, 0.95f, 0.0f, 0.165f, 0.10f, 0.118f);
    b.AddEllipsoidPart("SpineMesh", spine, matTop, 0.0f, 1.12f, 0.0f, 0.142f, 0.125f, 0.108f);
    b.AddEllipsoidPart("ChestMesh", chest, matTop, 0.0f, 1.32f, 0.0f, 0.178f, 0.155f, 0.125f);
    b.AddEllipsoidPart("NeckMesh", neck, matSkin, 0.0f, 1.53f, 0.0f, 0.062f, 0.072f, 0.062f);
    b.AddEllipsoidPart("HeadMesh", head, matSkin, 0.0f, 1.69f, 0.0f, 0.132f, 0.148f, 0.132f);
    b.AddEllipsoidPart("LeftEyeMesh", head, matEyes, 0.048f, 1.70f, 0.118f, 0.018f, 0.022f, 0.014f);
    b.AddEllipsoidPart("RightEyeMesh", head, matEyes, -0.048f, 1.70f, 0.118f, 0.018f, 0.022f, 0.014f);

    const auto hairStyle = static_cast<CrayonHairStyle>(
        std::clamp<int>(comp.HairStyle, 0, static_cast<int>(kCrayonHairStyleCount) - 1));
    if (hairStyle != CrayonHairStyle::Shaved)
    {
        const float vol = 0.85f + 0.35f * std::clamp(comp.HairVolume, 0.0f, 1.0f);
        b.AddEllipsoidPart("HairCrownMesh", head, matHair, 0.0f, 1.76f, -0.012f,
                           0.138f * vol, 0.095f * vol, 0.140f * vol);
        if (hairStyle == CrayonHairStyle::HalfUpBun)
            b.AddEllipsoidPart("HairBunMesh", head, matHair, 0.0f, 1.85f, -0.095f, 0.055f, 0.052f, 0.055f);
        else if (hairStyle == CrayonHairStyle::Ponytail)
            b.AddEllipsoidPart("HairPonytailMesh", head, matHair, 0.0f, 1.68f, -0.155f, 0.048f, 0.115f, 0.052f);
        else if (hairStyle == CrayonHairStyle::Long || hairStyle == CrayonHairStyle::Bob)
        {
            const float drop = (hairStyle == CrayonHairStyle::Long) ? 0.14f : 0.07f;
            b.AddEllipsoidPart("HairBackMesh", head, matHair, 0.0f, 1.66f - drop * 0.45f, -0.085f,
                               0.135f * vol, 0.125f + drop * 0.55f, 0.085f * vol);
        }
    }

    b.AddEllipsoidPart("LeftUpperArmMesh", lUpperArm, matTop, 0.32f, 1.46f, 0.0f, 0.148f, 0.062f, 0.062f);
    b.AddEllipsoidPart("LeftLowerArmMesh", lLowerArm, matSkin, 0.595f, 1.46f, 0.0f, 0.138f, 0.052f, 0.052f);
    b.AddEllipsoidPart("LeftHandMesh", lHand, matSkin, 0.78f, 1.46f, 0.0f, 0.065f, 0.040f, 0.050f);

    b.AddEllipsoidPart("RightUpperArmMesh", rUpperArm, matTop, -0.32f, 1.46f, 0.0f, 0.148f, 0.062f, 0.062f);
    b.AddEllipsoidPart("RightLowerArmMesh", rLowerArm, matSkin, -0.595f, 1.46f, 0.0f, 0.138f, 0.052f, 0.052f);
    b.AddEllipsoidPart("RightHandMesh", rHand, matSkin, -0.78f, 1.46f, 0.0f, 0.065f, 0.040f, 0.050f);

    b.AddEllipsoidPart("LeftUpperLegMesh", lUpperLeg, matBottom, 0.10f, 0.735f, 0.0f, 0.082f, 0.24f, 0.086f);
    b.AddEllipsoidPart("LeftLowerLegMesh", lLowerLeg, matBottom, 0.10f, 0.285f, 0.0f, 0.068f, 0.23f, 0.072f);
    b.AddEllipsoidPart("LeftFootMesh", lFoot, footMat, 0.10f, 0.055f, 0.05f, 0.068f, 0.052f, 0.118f);
    b.AddEllipsoidPart("LeftToesMesh", lToes, footMat, 0.10f, 0.030f, 0.135f, 0.056f, 0.028f, 0.052f);

    b.AddEllipsoidPart("RightUpperLegMesh", rUpperLeg, matBottom, -0.10f, 0.735f, 0.0f, 0.082f, 0.24f, 0.086f);
    b.AddEllipsoidPart("RightLowerLegMesh", rLowerLeg, matBottom, -0.10f, 0.285f, 0.0f, 0.068f, 0.23f, 0.072f);
    b.AddEllipsoidPart("RightFootMesh", rFoot, footMat, -0.10f, 0.055f, 0.05f, 0.068f, 0.052f, 0.118f);
    b.AddEllipsoidPart("RightToesMesh", rToes, footMat, -0.10f, 0.030f, 0.135f, 0.056f, 0.028f, 0.052f);

    outBones = b.JointCount();
    outParts = b.MeshCount();
    return b.FinishGlb();
}

inline std::vector<std::uint8_t> BuildCrayonHumanoidGlb(std::uint8_t styleIndex,
                                                        std::uint32_t& outBones,
                                                        std::uint32_t& outParts)
{
    Components::CrayonCharacter comp{};
    comp.ShadingStyle = styleIndex;
    return BuildCrayonHumanoidGlb(comp, outBones, outParts);
}

} // namespace Detail

inline std::vector<std::uint8_t> BuildCrayonCharacterGlbBytes(const Components::CrayonCharacter& comp)
{
    std::uint32_t bones = 0u;
    std::uint32_t parts = 0u;
    return Detail::BuildCrayonHumanoidGlb(comp, bones, parts);
}

inline CrayonDemoSpawnReport SpawnCrayonDemoEntity(ECS::World& world,
                                                   const Components::Transform& rootTransform = {},
                                                   const Components::CrayonCharacter& initialComp = {},
                                                   ECS::EntityHandle parentEntity = {})
{
    CrayonDemoSpawnReport report;
    auto* rs = EngineCore::GetInstance().GetRenderServices();
    if (!rs)
    {
        report.Message = "RenderServices unavailable; cannot spawn stylized character.";
        return report;
    }

    const std::vector<std::uint8_t> glbBytes =
        Detail::BuildCrayonHumanoidGlb(initialComp, report.BoneCount, report.PartCount);
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path glbPath =
        am.GetAssetRoot() / "AnimationDemos" / "CrayonHumans" / "crayon_stylized_character.glb";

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
        report.Message = "Failed to load generated Crayon Humans GLB rig.";
        return report;
    }

    Engine::Renderer::ModelEntityFactoryOptions opts{};
    opts.SpawnImportedCameras = false;
    opts.SpawnImportedLights = false;
    opts.SpawnImportedHelperNodes = false;

    const Engine::Renderer::ModelEntityResult spawned =
        Engine::Renderer::ModelEntityFactory::CreateFromModel(
            *rs, world, *model, modelGuid, "Crayon Character", opts);
    if (!spawned.IsValid())
    {
        report.Message = "ModelEntityFactory returned an invalid entity.";
        return report;
    }

    world.AddComponentImmediate(spawned.rootEntity, Components::MakeName("Crayon Character"));
    world.AddComponentImmediate(spawned.rootEntity, rootTransform);
    if (parentEntity.IsValid() && world.IsValid(parentEntity))
        world.AddComponentImmediate(spawned.rootEntity, Components::Parent{parentEntity});

    Components::MorphTargetWeights morph{};
    morph.weightCount = static_cast<uint32>(Animation::FacialPose::kChannelCount);
    world.AddComponentImmediate(spawned.rootEntity, morph);
    world.AddComponentImmediate(spawned.rootEntity, initialComp);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(spawned.rootEntity);

    report.RootEntity = spawned.rootEntity;
    report.Message = "Spawned stylized Crayon Character (" + std::to_string(report.BoneCount) +
                     " bones, " + std::to_string(report.PartCount) + " segments).";
    return report;
}

} // namespace GameEngine::CrayonHumans
