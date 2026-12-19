#include "StarterRig.h"
#include "CharacterDocument.h"

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace GameEngine::Humanoid
{
namespace
{
using namespace Mathematics;
using Json = nlohmann::json;

constexpr int kFloat = 5126;
constexpr int kUnsignedShort = 5123;
constexpr int kUnsignedByte = 5121;

Json Coordinates(Vector3 point)
{
    return {point.x, point.y, point.z};
}

class RigBuilder
{
public:
    RigBuilder()
    {
        m_Model["asset"] = {{"version", "2.0"}, {"generator", "Lucia Humanoid"}};
        m_Model["scene"] = 0;
        m_Model["scenes"][0]["nodes"] = {0};
    }

    int Joint(const std::string& name, int parent, Vector3 position)
    {
        const int index = static_cast<int>(m_Bind.size());
        const auto offset = parent < 0 ? position : position - m_Centers[parent];
        m_Centers.push_back(position);
        m_Bind.push_back(Matrix4x4::Translation(position * -1.0f));
        m_Model["nodes"].push_back({{"name", name}, {"translation", Coordinates(offset)}});
        if (parent >= 0)
            m_Model["nodes"][parent]["children"].push_back(index);
        m_Model["skins"][0]["joints"].push_back(index);
        return index;
    }

    void Material(const char* name, ColorLinear color, float roughness)
    {
        Json pbr = {{"baseColorFactor", {color.r, color.g, color.b, color.a}},
                    {"roughnessFactor", roughness}, {"metallicFactor", 0}};
        m_Model["materials"].push_back({{"name", name}, {"pbrMetallicRoughness", pbr}});
    }

    // One rigid skinned shell per part. The morph moves its surface in bind space.
    void Part(const std::string& name, int joint, int material, Vector3 center, Vector3 radius,
              const char* target = nullptr, Vector3 expansion = {}, Vector3 shift = {})
    {
        constexpr int kRings = 16;
        constexpr int kSides = 24;
        constexpr float kStep = std::numbers::pi_v<float> / kRings;
        std::vector<Vector3> positions, normals, deltas;
        std::vector<uint16> indices;
        std::vector<uint8> joints;
        std::vector<Vector4> weights;
        for (int ring = 0; ring <= kRings; ++ring)
        {
            const float latitude = ring * kStep;
            for (int side = 0; side < kSides; ++side)
            {
                const float angle = 2 * std::numbers::pi_v<float> * side / kSides;
                const Vector3 unit{std::sin(latitude) * std::cos(angle), std::cos(latitude),
                                   std::sin(latitude) * std::sin(angle)};
                positions.push_back(center + Vector3{unit.x * radius.x, unit.y * radius.y, unit.z * radius.z});
                normals.push_back(Vector3{unit.x / radius.x, unit.y / radius.y, unit.z / radius.z}.NormalizeOrZero());
                deltas.push_back(shift + Vector3{unit.x * expansion.x, unit.y * expansion.y, unit.z * expansion.z});
                joints.insert(joints.end(), {static_cast<uint8>(joint), 0, 0, 0});
                weights.emplace_back(1, 0, 0, 0);
                if (ring == kRings)
                    continue;
                const uint16 a = static_cast<uint16>(ring * kSides + side);
                const uint16 b = static_cast<uint16>(ring * kSides + (side + 1) % kSides);
                const uint16 c = a + kSides;
                const uint16 d = b + kSides;
                if (ring > 0)
                    indices.insert(indices.end(), {a, b, c});
                if (ring + 1 < kRings)
                    indices.insert(indices.end(), {b, d, c});
            }
        }
        const int position = Buffer(positions, "VEC3", kFloat);
        Bounds(position, positions);
        Json attributes = {{"POSITION", position}, {"NORMAL", Buffer(normals, "VEC3", kFloat)},
                           {"JOINTS_0", Buffer(joints, "VEC4", kUnsignedByte, 4)},
                           {"WEIGHTS_0", Buffer(weights, "VEC4", kFloat)}};
        Json primitive = {{"attributes", attributes}, {"material", material},
                          {"indices", Buffer(indices, "SCALAR", kUnsignedShort)}};
        Json mesh = {{"name", name}};
        if (target)
        {
            const int delta = Buffer(deltas, "VEC3", kFloat);
            Bounds(delta, deltas);
            primitive["targets"].push_back({{"POSITION", delta}});
            mesh["extras"]["targetNames"] = {target};
            mesh["weights"] = {0.0f};
        }
        mesh["primitives"].push_back(std::move(primitive));
        m_Model["scenes"][0]["nodes"].push_back(m_Model["nodes"].size());
        m_Model["nodes"].push_back({{"name", name}, {"mesh", m_Model["meshes"].size()}, {"skin", 0}});
        m_Model["meshes"].push_back(std::move(mesh));
    }

    CharacterDocument Finish(int spine)
    {
        m_Model["skins"][0]["inverseBindMatrices"] = Buffer(m_Bind, "MAT4", kFloat);
        const int time = Buffer(std::vector<float>{0, 1.5f, 3}, "SCALAR", kFloat);
        m_Model["accessors"][time]["min"] = {0};
        m_Model["accessors"][time]["max"] = {3};
        const Vector3 rest = m_Centers[spine] - m_Centers[0];
        const int pose = Buffer(std::vector<Vector3>{rest, rest + Vector3{0, .009f, 0}, rest}, "VEC3", kFloat);
        auto& idle = m_Model["animations"][0];
        idle["name"] = "Idle";
        idle["samplers"].push_back({{"input", time}, {"output", pose}});
        idle["channels"].push_back({{"sampler", 0}, {"target", {{"node", spine}, {"path", "translation"}}}});
        const auto length = static_cast<uint32>(m_Data.size());
        m_Model["buffers"][0]["byteLength"] = length;
        std::string binary(reinterpret_cast<const char*>(&length), sizeof(length));
        binary.append("BIN\0", 4);
        binary += m_Data;
        return {std::move(m_Model), std::move(binary)};
    }

private:
    template<typename T>
    int Buffer(const std::vector<T>& values, const char* type, int component, size_t stride = 1)
    {
        while (m_Data.size() % 4)
            m_Data.push_back('\0');
        const size_t size = values.size() * sizeof(T);
        const int index = static_cast<int>(m_Model["accessors"].size());
        m_Model["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", m_Data.size()}, {"byteLength", size}});
        m_Model["accessors"].push_back({{"bufferView", index}, {"componentType", component},
                                        {"count", values.size() / stride}, {"type", type}});
        m_Data.append(reinterpret_cast<const char*>(values.data()), size);
        return index;
    }

    void Bounds(int index, const std::vector<Vector3>& points)
    {
        Vector3 low = points.front(), high = low;
        for (const auto& p : points)
        {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        m_Model["accessors"][index]["min"] = Coordinates(low);
        m_Model["accessors"][index]["max"] = Coordinates(high);
    }

    Json m_Model;
    std::string m_Data;
    std::vector<Vector3> m_Centers;
    std::vector<Matrix4x4> m_Bind;
};
}

CharacterDocument MakeStarterRig()
{
    RigBuilder rig;
    const int hips = rig.Joint("Hips", -1, {0, .84f, 0});
    const int spine = rig.Joint("Spine", hips, {0, .98f, 0});
    const int chest = rig.Joint("Chest", spine, {0, 1.18f, 0});
    const int neck = rig.Joint("Neck", chest, {0, 1.36f, 0});
    const int head = rig.Joint("Head", neck, {0, 1.43f, 0});
    for (float side : {-1.f, 1.f})
    {
        const std::string prefix = side < 0 ? "Right" : "Left";
        const int shoulder = rig.Joint(prefix + "Shoulder", chest, {side * .11f, 1.27f, 0});
        const int arm = rig.Joint(prefix + "UpperArm", shoulder, {side * .23f, 1.27f, 0});
        const int elbow = rig.Joint(prefix + "LowerArm", arm, {side * .49f, 1.27f, 0});
        rig.Joint(prefix + "Hand", elbow, {side * .72f, 1.27f, 0});
        const int thigh = rig.Joint(prefix + "UpperLeg", hips, {side * .11f, .84f, 0});
        const int knee = rig.Joint(prefix + "LowerLeg", thigh, {side * .11f, .46f, 0});
        rig.Joint(prefix + "Foot", knee, {side * .11f, .12f, 0});
    }

    enum Material { Skin, Hair, Jacket, Denim, Leather, Eyes, Trim };
    rig.Material("Skin", {.66f, .32f, .18f}, .6f);
    rig.Material("Hair", {.065f, .022f, .018f}, .48f);
    rig.Material("Jacket", {.025f, .35f, .32f}, .75f);
    rig.Material("Denim", {.045f, .07f, .13f}, .8f);
    rig.Material("Boots", {.055f, .028f, .026f}, .4f);
    rig.Material("Eyes", {.012f, .009f, .016f}, .18f);
    rig.Material("Scarf", {.95f, .24f, .055f}, .7f);

    rig.Part("Face", head, Skin, {0, 1.565f, 0}, {.161f, .182f, .158f}, "Width", {.025f, 0, 0});
    rig.Part("Nose", head, Skin, {0, 1.54f, .153f}, {.024f, .019f, .018f}, "Length", {0, 0, .016f});
    rig.Part("Mouth", head, Hair, {0, 1.49f, .144f}, {.037f, .006f, .005f}, "Width", {.016f, 0, 0});
    rig.Part("Crown", head, Hair, {0, 1.67f, -.024f}, {.183f, .127f, .173f}, "Volume", {.016f, .05f, .015f});
    rig.Part("Back hair", head, Hair, {0, 1.56f, -.108f}, {.173f, .161f, .094f},
             "Length", {0, .13f, 0}, {0, -.13f, 0});
    rig.Part("Scarf", neck, Trim, {0, 1.375f, 0}, {.153f, .073f, .138f});
    rig.Part("Jacket", chest, Jacket, {0, 1.14f, 0}, {.24f, .28f, .15f}, "Chest", {.046f, 0, .04f});
    rig.Part("Waist", spine, Jacket, {0, .98f, 0}, {.205f, .181f, .146f}, "Fit", {.04f, 0, .02f});
    rig.Part("Belt", hips, Leather, {0, .9f, 0}, {.219f, .065f, .155f});
    rig.Part("Pants", hips, Denim, {0, .821f, 0}, {.211f, .142f, .143f}, "Hips", {.035f, 0, .024f});
    for (int i = 0; i < 2; ++i)
    {
        const float side = i == 0 ? -1.f : 1.f;
        const std::string prefix = i == 0 ? "Right " : "Left ";
        const int arm = head + 2 + i * 7;
        rig.Part(prefix + "eye", head, Eyes, {side * .063f, 1.577f, .145f}, {.017f, .029f, .013f},
                 "Blink", {0, -.026f, 0});
        rig.Part(prefix + "ear", head, Skin, {side * .155f, 1.55f, 0}, {.034f, .045f, .031f});
        rig.Part(prefix + "sleeve", arm, Jacket, {side * .346f, 1.268f, 0}, {.189f, .099f, .099f});
        rig.Part(prefix + "forearm", arm + 1, Jacket, {side * .589f, 1.27f, 0}, {.152f, .078f, .078f});
        rig.Part(prefix + "hand", arm + 2, Skin, {side * .76f, 1.27f, 0}, {.091f, .056f, .068f});
        rig.Part(prefix + "thigh", arm + 3, Denim, {side * .11f, .645f, 0}, {.106f, .255f, .112f});
        rig.Part(prefix + "shin", arm + 4, Denim, {side * .11f, .345f, 0}, {.087f, .203f, .09f});
        rig.Part(prefix + "boot", arm + 4, Leather, {side * .11f, .184f, 0}, {.096f, .134f, .098f});
        rig.Part(prefix + "foot", arm + 5, Leather, {side * .11f, .077f, .047f}, {.101f, .077f, .154f});
    }
    return rig.Finish(spine);
}
}
