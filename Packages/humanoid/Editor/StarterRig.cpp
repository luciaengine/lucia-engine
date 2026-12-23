#include "ImportedPanels.h"
#include "DigitDetail.h"
#include "Sculpt.h"
#include "Tailoring.h"
#include "FabricInspection.h"
#include "StarterRig.h"
#include "CharacterDocument.h"
#include "GlbBuilder.h"
#include "Assets/ModelAsset.h"
#include "Types/StringUtils.h"

#include "Mathematics/Angle.h"
#include "Mathematics/Triangulation.h"
#include <numeric>
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector4.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace GameEngine::Humanoid
{
glm::quat SampleMotion(Motion action, std::string_view joint, float phase)
{
    const float stride = std::sin(phase);
    const auto bend = [](float angle) { return glm::angleAxis(glm::radians(angle), glm::vec3(1, 0, 0)); };
    const auto roll = [](float angle) { return glm::angleAxis(glm::radians(angle), glm::vec3(0, 0, 1)); };
    if (action == Motion::Nod && joint == "Head")
        return bend(14.f * stride);
    if (action == Motion::Wave)
    {
        if (joint == "RightUpperArm")
            return roll(-26);
        if (joint == "RightLowerArm")
            return roll(-72.f - 18.f * stride);
        if (joint == "RightHand")
            return roll(-15.f * stride);
    }
    if (action == Motion::Walk)
    {
        const float side = joint.starts_with("Right") ? 1.f : -1.f;
        if (joint.ends_with("UpperArm"))
            return bend(-side * stride * 20.f) * roll(side * 76.f);
        if (joint.ends_with("UpperLeg"))
            return bend(side * stride * 24.f);
        if (joint.ends_with("LowerLeg"))
            return bend(38.f * std::max(0.f, side * std::cos(phase)));
    }
    return glm::quat(1, 0, 0, 0);
}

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

class RigBuilder : private GlbBuilder
{
public:
    RigBuilder(const CharacterDocument* source, const Json* draft)
        : m_Source(source), m_Draft(draft), m_Cut(draft ? Tailoring::Read(*draft) : Tailoring{})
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

    bool Imported(int id, int joint, int material, const char* target)
    {
        if (!m_Draft || !m_Draft->at("asset").at("extras").contains("garmentGeometry"))
            return false;
        if (!m_Imported)
            m_Imported.emplace(m_Draft->at("asset").at("extras").at("garmentGeometry"));
        const auto& layer = m_Imported->Layers[id];
        const auto& indices = layer.Corners;
        const auto name = FabricInspection::Names[id];
        if (indices.empty())
            return false;
        std::vector<Vector3> positions, normals, primary, secondary;
        std::vector<uint8> joints;
        std::vector<Vector4> weights;
        for (const auto& point : layer.Points)
        {
            const auto* v = point.Data;
            positions.emplace_back(v[0],v[1],v[2]);
            normals.emplace_back(v[3],v[4],v[5]);
            const float t = std::clamp((Tailoring::TopY[id]-v[1])/Tailoring::Height[id],0.f,1.f);
            primary.push_back(id == 4 ? Vector3(0,-.18f*t,0) : Vector3(.04f*v[3],0,.03f*v[5]));
            secondary.emplace_back(.1f*v[3]*t,0.f,.1f*v[5]*t);
            // The starter rig is rigid per part. Map sleeves and trouser legs
            // to the corresponding chain, keeping skirts attached to the hips.
            const int role = point.Anchor < 0 ? id : point.Anchor;
            int bind = joint;
            if (point.Anchor >= 0)
            {
                // Both copies must follow the same joint even when the
                // two layers have independent fit controls.
                bind = role == 0 ? 3 : role == 1 ? 2 : 0;
                primary.back() = secondary.back() = Vector3(0,0,0);
            }
            const int side = v[0] < 0 ? 6 : 13;
            if (role == 1 && std::abs(v[0]) > .235f && v[1] > 1.05f)
                bind = side+(std::abs(v[0]) < .49f ? 1 : 2);
            else if (role == 3 && v[1] < .81f)
                bind = side+(v[1] > .46f ? 4 : 5);
            joints.insert(joints.end(),{uint8(bind),0,0,0});
            weights.emplace_back(1.f,0.f,0.f,0.f);
        }
        if (id == 1 || id == 4)
            ApplyShape(positions,secondary,1);
        AddMesh(name,material,positions,normals,joints,weights,indices,target,primary);
        if (id == 1 || id == 4)
            AddTarget(id == 1 ? "Muscle" : "Flare",secondary);
        return true;
    }

    // Subdivide in pattern space before wrapping. A single triangle spanning
    // a whole front would otherwise cut straight through the torso.
    bool Cut(int id, int joint, int material, const char* target)
    {
        if (id >= 0 && Imported(id,joint,material,target))
            return true;
        if (id < 0 || (m_Cut.Cuts[id][0].empty() && m_Cut.Cuts[id][1].empty() && m_Cut.Pieces[id].empty()))
            return false;
        std::vector<Vector3> positions, normals, primary, secondary;
        std::vector<uint16> indices;
        std::vector<uint8> joints;
        std::vector<Vector4> weights;
        const auto& pieces = m_Cut.Pieces[id];
        for (size_t panel = 0; panel < 2+pieces.size(); ++panel)
        {
            if (panel >= 2 && pieces[panel-2].Opening)
                continue;
            const int side = panel < 2 ? int(panel) : pieces[panel-2].Side;
            auto outline = panel < 2 ? m_Cut.Cuts[id][side] : pieces[panel-2].Corners;
            if (outline.empty())
                outline = {{0,0},{1,0},{1,1},{0,1}};
            std::vector<Vector2> points;
            for (auto v : outline)
                points.emplace_back(v[0],v[1]);
            std::vector<uint32> polygon(points.size()), triangles;
            std::iota(polygon.begin(),polygon.end(),0u);
            if (PolygonDoubledSignedArea(points) < 0)
                std::reverse(polygon.begin(),polygon.end());
            if (panel < 2)
            {
                std::vector<std::vector<uint32>> holes;
                for (const auto& piece : pieces)
                {
                    if (piece.Side != side || !piece.Opening)
                        continue;
                    auto& hole = holes.emplace_back();
                    const auto first = points.size();
                    for (auto corner : piece.Corners)
                    {
                        hole.push_back(uint32(points.size()));
                        points.emplace_back(corner[0],corner[1]);
                    }
                    if (PolygonDoubledSignedArea(std::span<const Vector2>(points).subspan(first)) > 0)
                        std::reverse(hole.begin(),hole.end());
                }
                auto rightmost = [&](const auto& hole) {
                    float right = 0;
                    for (auto index : hole)
                        right = std::max(right,points[index].x);
                    return right;
                };
                std::stable_sort(holes.begin(),holes.end(),[&](const auto& a,const auto& b) {
                    return rightmost(a) > rightmost(b);
                });
                for (const auto& hole : holes)
                    BridgeHole(points,polygon,hole);
            }
            EarClip(points,std::move(polygon),triangles);
            auto emit = [&](Vector2 uv) {
                auto p = m_Cut.JoinedPoint(id,int(panel),{uv.x,uv.y});
                positions.emplace_back(p.x,p.y,p.z);
                const float t = (Tailoring::TopY[id]-p.y)/Tailoring::Height[id];
                const float flare = id == 4 ? .085f*t : 0.f;
                const float width = Tailoring::Width[id]+flare, depth = Tailoring::Depth[id]+flare;
                const float x = p.x/width, z = p.z/depth;
                normals.push_back(Vector3(x/width,0,z/depth).NormalizeOrZero());
                primary.push_back(id == 4 ? Vector3(0,-.18f*t,0) : Vector3(.04f*x,0,.03f*z));
                secondary.emplace_back(.1f*x*t,0.f,.1f*z*t);
                joints.insert(joints.end(),{uint8(joint),0,0,0});
                weights.emplace_back(1.f,0.f,0.f,0.f);
            };
            for (size_t i = 2; i < triangles.size(); i += 3)
            {
                auto split = [&](auto&& self, Vector2 a, Vector2 b, Vector2 c, int level) -> void {
                    if (level > 0)
                    {
                        const auto ab = (a+b)*.5f, bc = (b+c)*.5f, ca = (c+a)*.5f;
                        self(self,a,ab,ca,level-1);
                        self(self,ab,b,bc,level-1);
                        self(self,ca,bc,c,level-1);
                        self(self,ab,bc,ca,level-1);
                        return;
                    }
                    const auto first = uint16(positions.size());
                    emit(a);
                    emit(side ? b : c);
                    emit(side ? c : b);
                    indices.insert(indices.end(),{first,uint16(first+1),uint16(first+2)});
                };
                split(split,points[triangles[i-2]],points[triangles[i-1]],points[triangles[i]],3);
            }
        }
        if (indices.empty())
            return false;
        if (id == 1 || id == 4)
            ApplyShape(positions,secondary,1);
        AddMesh(FabricInspection::Names[id],material,positions,normals,joints,weights,indices,target,primary);
        if (id == 1 || id == 4)
            AddTarget(id == 1 ? "Muscle" : "Flare",secondary);
        return true;
    }

    // One rigid skinned shell per part. The morph moves its surface in bind space.
    void Part(const std::string& name, int joint, int material, Vector3 center, Vector3 radius,
              const char* target = nullptr, Vector3 expansion = {}, Vector3 shift = {})
    {
        const int id = FabricInspection::Garment(name);
        if (id >= 0 && name == FabricInspection::Names[id] && Cut(id,joint,material,target))
            return;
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
                weights.emplace_back(1.f, 0.f, 0.f, 0.f);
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
        std::vector<Vector3> secondary;
        const char* extra = nullptr;
        if (name == "Mouth")
        {
            extra = "Smile";
            for (const auto& point : positions)
            {
                const float corner = (point.x - center.x) / radius.x;
                secondary.emplace_back(0.f, .018f * corner * corner, .005f * corner * corner);
            }
        }
        else if (name == "Face")
        {
            extra = "Jaw";
            for (const auto& point : positions)
            {
                const float bottom = std::clamp((center.y - point.y) / radius.y, 0.f, 1.f);
                secondary.emplace_back(point.x * bottom * .28f, -.024f * bottom * bottom, .01f * bottom);
            }
        }
        else if (name == "Jacket" || name == "Waist")
        {
            extra = name == "Jacket" ? "Muscle" : "Mass";
            for (const auto& point : positions)
            {
                const float h = (point.y - center.y) / radius.y;
                secondary.emplace_back((point.x - center.x) * .18f * (1.f + h), 0.f, (point.z - center.z) * .24f);
            }
        }
        else if (name.ends_with("iris") || name.ends_with("pupil") || name.ends_with("glint"))
        {
            extra = "Blink";
            for (const auto& point : positions)
                secondary.emplace_back(0.f, (1.577f - point.y) * .95f, -.033f);
        }
        if (extra)
            ApplyShape(positions, secondary, 1);
        AddMesh(name, material, positions, normals, joints, weights, indices, target, deltas);
        if (extra)
            AddTarget(extra, secondary);
    }

    // Sweep tapered locks from the crown. The length target leaves each root fixed.
    void Fringe(int head, int material)
    {
        constexpr int kLocks = 12;
        constexpr int kSegments = 12;
        constexpr int kSides = 8;
        std::vector<Vector3> positions, normals, deltas;
        std::vector<uint16> indices;
        std::vector<uint8> joints;
        std::vector<Vector4> weights;
        for (int lock = 0; lock < kLocks; ++lock)
        {
            const float across = 2.f * lock / (kLocks - 1) - 1.f;
            const float arc = across * 1.21f;
            const Vector3 outward{std::sin(arc), 0, std::cos(arc)};
            const Vector3 tangent{outward.z, 0, -outward.x};
            const float length = .147f + .043f * std::abs(across) + .014f * std::sin(lock * 3.f);
            for (int segment = 0; segment <= kSegments; ++segment)
            {
                const float t = static_cast<float>(segment) / kSegments;
                const float sweep = .046f * std::sin(2.4f * t);
                const float reach = .084f + .086f * std::sin(1.7f * t);
                const auto center = Vector3{0, 1.783f - t * length, -.009f} + outward * reach + tangent * sweep;
                const float radius = .034f * (1.f - .98f * t * t);
                const uint16 base = static_cast<uint16>(positions.size());
                for (int side = 0; side < kSides; ++side)
                {
                    const float angle = 2.f * std::numbers::pi_v<float> * side / kSides;
                    const auto normal = tangent * std::cos(angle) + outward * std::sin(angle);
                    positions.push_back(center + normal * radius);
                    normals.push_back(normal);
                    deltas.emplace_back(0.f, -.055f * t * t, 0.f);
                    joints.insert(joints.end(), {static_cast<uint8>(head), 0, 0, 0});
                    weights.emplace_back(1.f, 0.f, 0.f, 0.f);
                    if (segment == kSegments)
                        continue;
                    const uint16 a = static_cast<uint16>(base + side);
                    const uint16 b = base + (side + 1) % kSides;
                    const uint16 c = a + kSides;
                    const uint16 d = b + kSides;
                    indices.insert(indices.end(), {a, b, c, b, d, c});
                }
            }
        }
        AddMesh("Fringe", material, positions, normals, joints, weights, indices, "Length", deltas);
    }

    void SetFingerMeasurement(float reach, float offset)
    {
        m_Model["meshes"].back()["extras"]["wristToTip"] = {reach, offset};
    }

    void Skirt(int joint, int material)
    {
        if (Cut(4,joint,material,"Length"))
            return;
        constexpr int kPleats = 24;
        constexpr int kSides = kPleats * 6;
        constexpr int kRings = 8;
        std::vector<Vector3> positions, normals, length, flare;
        std::vector<uint16> indices;
        std::vector<uint8> joints;
        std::vector<Vector4> weights;
        for (int ring = 0; ring <= kRings; ++ring)
        {
            const float t = static_cast<float>(ring) / kRings;
            for (int side = 0; side < kSides; ++side)
            {
                const float angle = 2.f * std::numbers::pi_v<float> * side / kSides;
                const float fold = .012f * t * std::sin(kPleats * angle);
                const float width = .22f + .084f * t + fold;
                const float depth = .153f + .09f * t + fold;
                const float x = std::cos(angle), z = std::sin(angle);
                const float slope = .012f * t * kPleats * std::cos(kPleats * angle);
                const Vector3 along{slope * x - width * z, 0, slope * z + depth * x};
                const Vector3 down{(.084f + .012f * std::sin(kPleats * angle)) * x, -.28f,
                                   (.09f + .012f * std::sin(kPleats * angle)) * z};
                positions.emplace_back(width * x, .895f - .28f * t, depth * z);
                normals.push_back(Vector3::Cross(along, down).NormalizeOrZero());
                length.emplace_back(0.f, -.18f * t, 0.f);
                flare.emplace_back(.1f * x * t, 0.f, .1f * z * t);
                joints.insert(joints.end(), {static_cast<uint8>(joint), 0, 0, 0});
                weights.emplace_back(1.f, 0.f, 0.f, 0.f);
                if (ring == kRings)
                    continue;
                const uint16 a = static_cast<uint16>(ring * kSides + side);
                const uint16 b = static_cast<uint16>(ring * kSides + (side + 1) % kSides);
                const uint16 c = a + kSides;
                const uint16 d = b + kSides;
                indices.insert(indices.end(), {a, b, c, b, d, c});
            }
        }
        ApplyShape(positions, flare, 1);
        AddMesh("Skirt", material, positions, normals, joints, weights, indices, "Length", length);
        AddTarget("Flare", flare);
    }

private:
    void AddTarget(const char* name, const std::vector<Vector3>& deltas)
    {
        const int delta = Buffer(deltas, "VEC3", kFloat);
        Bounds(delta, deltas);
        auto& mesh = m_Model["meshes"].back();
        mesh["primitives"][0]["targets"].push_back({{"POSITION", delta}});
        mesh["extras"]["targetNames"].push_back(name);
        mesh["weights"].push_back(0.f);
    }

    void ApplyShape(std::vector<Vector3>& positions, const std::vector<Vector3>& deltas, size_t target)
    {
        if (!m_Source)
            return;
        const auto& weights = m_Source->Model["meshes"][m_Model["meshes"].size()]["weights"];
        const float amount = weights[target].get<float>();
        for (size_t i = 0; i < positions.size(); ++i)
            positions[i] = positions[i] + deltas[i] * amount;
    }

    template<class Index>
    void AddMesh(const std::string& name, int material, std::vector<Vector3>& positions,
                 const std::vector<Vector3>& normals, const std::vector<uint8>& joints,
                 const std::vector<Vector4>& weights, const std::vector<Index>& indices,
                 const char* target, const std::vector<Vector3>& deltas)
    {
        if (target)
            ApplyShape(positions, deltas, 0);
        if (m_Source && (name.ends_with("iris") || name.ends_with("pupil") || name.ends_with("glint")) &&
            m_Source->Model["asset"]["extras"].contains("gaze"))
        {
            const auto& gaze = m_Source->Model["asset"]["extras"]["gaze"];
            if (gaze.is_array() && gaze.size() == 2 && gaze[0].is_number() && gaze[1].is_number())
            {
                const glm::vec2 aim = glm::clamp(glm::vec2(gaze[0].get<float>(), gaze[1].get<float>()), -1.f, 1.f);
                for (auto& p : positions)
                    p = p + Vector3(-.011f * aim.x, -.006f * aim.y, -.002f * glm::dot(aim, aim));
            }
        }
        const bool bare = m_Source && name.ends_with(" foot") &&
            m_Source->Model["asset"]["extras"].contains("bareFootExport");
        if (m_Source && (bare || name.ends_with(" nail") || name.ends_with(" hand") ||
            name.find("finger ") != std::string::npos || name.find("toe ") != std::string::npos))
        {
            const DigitDetail detail(m_Source->Model, name);
            for (auto& position : positions)
            {
                const glm::vec3 rest(position.x,position.y,position.z);
                const auto p = bare ? detail.BareFoot(rest) : detail.Apply(rest);
                position = Vector3(p.x, p.y, p.z);
            }
        }
        const int garment = FabricInspection::Garment(name);
        if (m_Source && garment >= 0)
        {
            const auto pattern = Tailoring::Read(m_Source->Model);
            for (auto& position : positions)
            {
                const auto p = pattern.Fit(garment, {position.x, position.y, position.z});
                position = Vector3(p.x, p.y, p.z);
            }
        }
        const int position = Buffer(positions, "VEC3", kFloat);
        Bounds(position, positions);
        Json attributes = {{"POSITION", position}, {"NORMAL", Buffer(normals, "VEC3", kFloat)},
                           {"JOINTS_0", Buffer(joints, "VEC4", kUnsignedByte, 4)},
                           {"WEIGHTS_0", Buffer(weights, "VEC4", kFloat)}};
        Json primitive = {{"attributes", attributes}, {"material", material},
                          {"indices", Buffer(indices, "SCALAR", sizeof(Index) == 2 ? kUnsignedShort : 5125)}};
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

public:
    CharacterDocument Finish(int spine, int hair, const StarterSettings& motion)
    {
        m_Model["asset"]["extras"]["humanoid"] = {
            {"duration", motion.Duration}, {"lift", motion.Lift}, {"sway", motion.Sway},
            {"damping", motion.Damping}, {"skirt", motion.Skirt}, {"action", static_cast<int>(motion.Action)}};
        if (motion.Detailed)
            m_Model["asset"]["extras"]["humanoid"]["detailed"] = true;
        m_Model["skins"][0]["inverseBindMatrices"] = Buffer(m_Bind, "MAT4", kFloat);
        constexpr int kFrames = 60;
        const Vector3 rest = m_Centers[spine] - m_Centers[0];
        glm::quat hairBase(1.f, 0.f, 0.f, 0.f);
        if (m_Source && m_Source->Model.contains("nodes") && m_Source->Model["nodes"].is_array() &&
            hair >= 0 && static_cast<size_t>(hair) < m_Source->Model["nodes"].size())
        {
            const auto base = m_Source->Model["nodes"][hair].value("rotation", Json::array({0, 0, 0, 1}));
            if (base.is_array() && base.size() == 4 &&
                std::ranges::all_of(base, [](const Json& value) { return value.is_number(); }))
                hairBase = glm::quat(base[3].get<float>(), base[0].get<float>(), base[1].get<float>(), base[2].get<float>());
        }
        std::vector<float> times;
        std::vector<Vector3> offsets;
        std::vector<Vector4> rotations;
        for (int i = 0; i <= kFrames; ++i)
        {
            const float t = static_cast<float>(i) / kFrames;
            const float phase = t * 2.f * std::numbers::pi_v<float>;
            times.push_back(t * motion.Duration);
            offsets.push_back(rest + Vector3{0, motion.Lift * .5f * (1.f - std::cos(phase)), 0});
            const float swing = std::sin(phase * 2.f) * std::exp(-motion.Damping * t * 4.f);
            const auto sway = Quaternion::FromAxisAngle({1, 0, 0}, ToRadians(motion.Sway * swing));
            const auto q = hairBase * sway.GetGLM();
            rotations.emplace_back(q.x, q.y, q.z, q.w);
        }
        const int time = Buffer(times, "SCALAR", kFloat);
        m_Model["accessors"][time]["min"] = {0};
        m_Model["accessors"][time]["max"] = {motion.Duration};
        auto& idle = m_Model["animations"][0];
        idle["name"] = "Idle";
        idle["samplers"].push_back({{"input", time}, {"output", Buffer(offsets, "VEC3", kFloat)}});
        idle["samplers"].push_back({{"input", time}, {"output", Buffer(rotations, "VEC4", kFloat)}});
        idle["channels"].push_back({{"sampler", 0}, {"target", {{"node", spine}, {"path", "translation"}}}});
        idle["channels"].push_back({{"sampler", 1}, {"target", {{"node", hair}, {"path", "rotation"}}}});
        for (size_t j = 0; j < m_Bind.size(); ++j)
        {
            const auto name = m_Model["nodes"][j]["name"].get<std::string>();
            const glm::quat identity(1, 0, 0, 0);
            if (SampleMotion(motion.Action, name, 0) == identity && SampleMotion(motion.Action, name, 1) == identity &&
                SampleMotion(motion.Action, name, 3) == identity)
                continue;
            const auto base = m_Source ? m_Source->Model["nodes"][j].value("rotation", Json::array({0, 0, 0, 1}))
                                       : Json::array({0, 0, 0, 1});
            const glm::quat pose(base[3].get<float>(), base[0].get<float>(), base[1].get<float>(), base[2].get<float>());
            std::vector<Vector4> samples;
            for (float seconds : times)
            {
                const auto q = pose * SampleMotion(motion.Action, name, seconds / motion.Duration * 2 * std::numbers::pi_v<float>);
                samples.emplace_back(q.x, q.y, q.z, q.w);
            }
            const auto sampler = idle["samplers"].size();
            idle["samplers"].push_back({{"input", time}, {"output", Buffer(samples, "VEC4", kFloat)}});
            idle["channels"].push_back({{"sampler", sampler}, {"target", {{"node", j}, {"path", "rotation"}}}});
        }
        return FinishGlb();
    }

private:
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

    const CharacterDocument* m_Source;
    const Json* m_Draft;
    std::optional<ImportedPanels> m_Imported;
    Tailoring m_Cut;
    std::vector<Vector3> m_Centers;
    std::vector<Matrix4x4> m_Bind;
};

bool HasBeltMaterial(const Json& model)
{
    return model.contains("materials") && model["materials"].is_array() &&
           !model["materials"].empty() && model["materials"].back().contains("name") &&
           model["materials"].back()["name"] == "Belt";
}

CharacterDocument BuildRig(const StarterSettings& motion, const CharacterDocument* source, bool separateBelt = true,
                           const Json* draft = nullptr)
{
    RigBuilder rig(source,source ? &source->Model : draft);
    const int hips = rig.Joint("Hips", -1, {0, .84f, 0});
    const int spine = rig.Joint("Spine", hips, {0, .98f, 0});
    const int chest = rig.Joint("Chest", spine, {0, 1.18f, 0});
    const int neck = rig.Joint("Neck", chest, {0, 1.36f, 0});
    const int head = rig.Joint("Head", neck, {0, 1.43f, 0});
    const int hair = rig.Joint("Hair", head, {0, 1.68f, -.07f});
    struct Limb
    {
        int Arm;
        int Elbow;
        int Hand;
        int Thigh;
        int Knee;
        int Foot;
    };
    std::array<Limb, 2> limbs{};
    for (size_t i = 0; i < limbs.size(); ++i)
    {
        const float side = i == 0 ? -1.f : 1.f;
        const std::string prefix = i == 0 ? "Right" : "Left";
        auto& limb = limbs[i];
        const int shoulder = rig.Joint(prefix + "Shoulder", chest, {side * .11f, 1.27f, 0});
        limb.Arm = rig.Joint(prefix + "UpperArm", shoulder, {side * .23f, 1.27f, 0});
        limb.Elbow = rig.Joint(prefix + "LowerArm", limb.Arm, {side * .49f, 1.27f, 0});
        limb.Hand = rig.Joint(prefix + "Hand", limb.Elbow, {side * .72f, 1.27f, 0});
        limb.Thigh = rig.Joint(prefix + "UpperLeg", hips, {side * .11f, .84f, 0});
        limb.Knee = rig.Joint(prefix + "LowerLeg", limb.Thigh, {side * .11f, .46f, 0});
        limb.Foot = rig.Joint(prefix + "Foot", limb.Knee, {side * .11f, .12f, 0});
    }

    enum Material { Skin, Hair, Jacket, Denim, Leather, Eyes, Trim, Iris, Pupil, Lips, SkirtFabric };
    rig.Material("Skin", {.66f, .32f, .18f}, .6f);
    rig.Material("Hair", {.065f, .022f, .018f}, .48f);
    rig.Material("Jacket", {.025f, .35f, .32f}, .75f);
    rig.Material("Denim", {.045f, .07f, .13f}, .8f);
    rig.Material("Boots", {.055f, .028f, .026f}, .4f);
    rig.Material("Eyes", {.95f, .94f, .91f}, .18f);
    rig.Material("Scarf", {.95f, .24f, .055f}, .7f);

    rig.Material("Iris", {.04f, .21f, .15f}, .25f);
    rig.Material("Pupil", {.009f, .006f, .012f}, .18f);
    rig.Material("Lips", {.34f, .048f, .043f}, .45f);

    rig.Part("Face", head, Skin, {0, 1.565f, 0}, {.161f, .182f, .158f}, "Width", {.025f, 0, 0});
    rig.Part("Nose", head, Skin, {0, 1.54f, .153f}, {.024f, .019f, .018f}, "Length", {0, 0, .016f});
    rig.Part("Mouth", head, Lips, {0, 1.49f, .144f}, {.037f, .006f, .005f}, "Width", {.016f, 0, 0});
    rig.Part("Crown", head, Hair, {0, 1.67f, -.024f}, {.183f, .127f, .173f}, "Volume", {.016f, .05f, .015f});
    rig.Part("Back hair", hair, Hair, {0, 1.56f, -.108f}, {.173f, .161f, .094f},
             "Length", {0, .13f, 0}, {0, -.13f, 0});
    rig.Fringe(head, Hair);
    rig.Part("Scarf", neck, Trim, {0, 1.375f, 0}, {.153f, .073f, .138f}, "Fold", {.03f, .016f, .02f});
    rig.Part("Jacket", chest, Jacket, {0, 1.14f, 0}, {.24f, .28f, .15f}, "Chest", {.046f, 0, .04f});
    rig.Part("Waist", spine, Jacket, {0, .98f, 0}, {.205f, .181f, .146f}, "Fit", {.04f, 0, .02f});
    rig.Part("Belt", hips, separateBelt ? int(SkirtFabric) + int(motion.Skirt) + int(motion.Detailed) : int(Leather), {0, .9f, 0}, {.219f, .065f, .155f});
    rig.Part("Pants", hips, Denim, {0, .821f, 0}, {.211f, .142f, .143f}, "Hips", {.035f, 0, .024f});
    for (size_t i = 0; i < limbs.size(); ++i)
    {
        const float side = i == 0 ? -1.f : 1.f;
        const std::string prefix = i == 0 ? "Right " : "Left ";
        const auto& limb = limbs[i];
        rig.Part(prefix + "eye", head, Eyes, {side * .063f, 1.577f, .144f}, {.029f, .024f, .014f},
                 "Blink", {0, -.022f, 0});
        rig.Part(prefix + "iris", head, Iris, {side * .063f, 1.577f, .154f}, {.017f, .019f, .007f},
                 "Size", {.006f, .004f, .001f});
        rig.Part(prefix + "pupil", head, Pupil, {side * .063f, 1.577f, .159f}, {.009f, .012f, .004f},
                 "Size", {.004f, .004f, .001f});
        rig.Part(prefix + "glint", head, Eyes, {side * .063f - .005f, 1.582f, .163f}, {.003f, .003f, .002f},
                 "Shine", {.001f, .001f, 0});
        rig.Part(prefix + "brow", head, Hair, {side * .065f, 1.615f, .14f}, {.03f, .005f, .004f},
                 "Lift", {}, {0, .017f, -.004f});
        rig.Part(prefix + "ear", head, Skin, {side * .155f, 1.55f, 0}, {.034f, .045f, .031f});
        rig.Part(prefix + "sleeve", limb.Arm, Jacket, {side * .346f, 1.268f, 0}, {.189f, .099f, .099f},
                 "Puff", {0, .04f, .04f});
        rig.Part(prefix + "forearm", limb.Elbow, Jacket, {side * .589f, 1.27f, 0}, {.152f, .078f, .078f});
        rig.Part(prefix + "hand", limb.Hand, Skin, {side * .76f, 1.27f, 0}, {.066f, .034f, .058f},
                 "Width", {0, .009f, .012f});
        for (int finger = 0; finger < 4; ++finger)
        {
            const float offset = (finger - 1.5f) * .026f;
            const float length = .049f - .006f * std::abs(finger - 1.f);
            const float reach = .789f + length * 1.65f - .72f;
            rig.Part(prefix + "finger " + std::to_string(finger + 1), limb.Hand, Skin,
                     {side * (.789f + length * .65f), 1.27f, offset}, {length, .013f, .012f},
                     "Fan", {}, {0, 0, offset * .42f});
            rig.SetFingerMeasurement(reach, offset);
            if (motion.Detailed)
                rig.Part(prefix + "finger " + std::to_string(finger + 1) + " nail", limb.Hand,
                         SkirtFabric + int(motion.Skirt), {side * (.72f + reach - .011f), 1.278f, offset},
                         {.011f, .0027f, .0078f});
        }
        rig.Part(prefix + "thumb", limb.Hand, Skin, {side * .765f, 1.25f, .052f},
                 {.037f, .019f, .02f}, "Spread", {}, {0, -.01f, .012f});
        if (motion.Detailed)
            rig.Part(prefix + "thumb nail", limb.Hand, SkirtFabric + int(motion.Skirt),
                     {side * .793f, 1.263f, .052f}, {.011f, .003f, .009f});
        rig.Part(prefix + "thigh", limb.Thigh, Denim, {side * .11f, .645f, 0}, {.106f, .255f, .112f});
        rig.Part(prefix + "shin", limb.Knee, Denim, {side * .11f, .345f, 0}, {.087f, .203f, .09f});
        rig.Part(prefix + "boot", limb.Knee, Leather, {side * .11f, .184f, 0}, {.096f, .134f, .098f});
        rig.Part(prefix + "foot", limb.Foot, Leather, {side * .11f, .077f, .047f}, {.101f, .077f, .154f},
                 "Length", {0, 0, .04f}, {0, 0, .04f});
        for (int toe = 0; toe < 5; ++toe)
        {
            const float size = .021f - toe * .002f;
            rig.Part(prefix + "toe " + std::to_string(toe + 1), limb.Foot, Leather,
                     {side * (.05f + .031f * toe), .057f, .186f - toe * .006f},
                     {size, size, size * 1.4f}, "Curl", {}, {0, .02f, -.015f});
            if (motion.Detailed)
                rig.Part(prefix + "toe " + std::to_string(toe + 1) + " nail", limb.Foot,
                         SkirtFabric + int(motion.Skirt),
                         {side * (.05f + .031f * toe), .057f + size * .82f, .186f - toe * .006f + size * .8f},
                         {size * .59f, .003f, size * .58f});
        }
    }
    if (motion.Skirt)
    {
        rig.Material("Skirt", {.18f, .34f, .19f}, .82f);
        rig.Skirt(hips, SkirtFabric);
    }
    if (motion.Detailed)
        rig.Material("Nails", {.91f, .55f, .43f}, .27f);
    if (separateBelt)
        rig.Material("Belt", {.055f, .028f, .026f}, .4f);
    return rig.Finish(spine, hair, motion);
}

}

CharacterDocument MakeStarterRig(const StarterSettings& motion)
{
    return BuildRig(motion, nullptr);
}

bool ImportGarment(CharacterDocument& doc, const StarterSettings& settings, int id, std::string_view bytes)
{
    if (id < 0 || id >= (settings.Skirt ? 5 : 4))
        return false;
    auto& extras = doc.Model["asset"]["extras"];
    const auto name = FabricInspection::Names[id];
    if (extras.contains("garmentGeometry") && !extras["garmentGeometry"].is_object())
        return false;
    if (bytes.empty())
    {
        if (!extras.contains("garmentGeometry"))
            return false;
        extras["garmentGeometry"].erase(name);
        if (extras["garmentGeometry"].empty())
            extras.erase("garmentGeometry");
    }
    else
    {
        CharacterDocument source;
        std::string error;
        if (!source.Open(bytes,error))
            return false;
        ModelAsset model(GUID::Generate(),"Garment.glb");
        if (!model.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()),bytes.size()}))
            return false;
        std::vector<float> vertices;
        std::vector<uint32> indices;
        for (const auto& mesh : model.GetMeshes())
        {
            const size_t first = vertices.size()/6;
            if (first+mesh.Vertices.size() > 1000000 || indices.size()+mesh.Indices.size() > 6000000 ||
                mesh.Indices.size()%3)
                return false;
            for (const auto& v : mesh.Vertices)
            {
                for (int j = 0; j < 3; ++j)
                    if (!(std::abs(v.Position[j]) <= 5.f && std::abs(v.Normal[j]) <= 5.f))
                        return false;
                vertices.insert(vertices.end(),{-v.Position[0],v.Position[1],v.Position[2],
                                                 -v.Normal[0],v.Normal[1],v.Normal[2]});
            }
            for (size_t i = 0; i < mesh.Indices.size(); i += 3)
                for (size_t j : {i,i+2,i+1})
                {
                    if (mesh.Indices[j] >= mesh.Vertices.size())
                        return false;
                    indices.push_back(uint32(first)+mesh.Indices[j]);
                }
        }
        if (vertices.empty() || indices.empty())
            return false;
        auto encode = [](const auto& stream) {
            return Base64Encode(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(stream.data()),
                                                         stream.size()*sizeof(stream.front())));
        };
        extras["garmentGeometry"][name] = {{"vertices",encode(vertices)},{"indices",encode(indices)}};
    }
    // A replacement may reuse corner numbers with entirely different topology.
    if (extras.contains("garmentGeometry"))
        for (auto& layer : extras["garmentGeometry"])
            if (layer.contains("stitches") && layer["stitches"].is_array())
            {
                auto& list = layer["stitches"];
                list.erase(std::remove_if(list.begin(),list.end(),[id](const Json& pair) {
                    return pair.is_array() && pair.size() == 4 && pair[3] == id;
                }),list.end());
            }
    RebuildPanels(doc,settings);
    return true;
}

void RebuildPanels(CharacterDocument& doc, const StarterSettings& settings)
{
    const auto oldName =
        (doc.Model.contains("animations") && doc.Model["animations"].is_array() &&
         !doc.Model["animations"].empty() && doc.Model["animations"][0].contains("name"))
            ? doc.Model["animations"][0]["name"]
            : Json{};
    auto base = BuildRig(settings,nullptr,HasBeltMaterial(doc.Model),&doc.Model);
    for (const char* key : {"buffers","bufferViews","accessors","animations"})
        doc.Model[key] = std::move(base.Model[key]);
    if (!oldName.is_null() && doc.Model["animations"].is_array() && !doc.Model["animations"].empty())
        doc.Model["animations"][0]["name"] = oldName;
    for (size_t i = 0; i < base.Model["meshes"].size(); ++i)
        doc.Model["meshes"][i]["primitives"] = std::move(base.Model["meshes"][i]["primitives"]);
    doc.Binary = std::move(base.Binary);
}

void SetSkirt(CharacterDocument& doc, StarterSettings& settings, bool enabled)
{
    if (settings.Skirt == enabled)
        return;
    settings.Skirt = enabled;
    auto next = BuildRig(settings, nullptr, HasBeltMaterial(doc.Model), &doc.Model);
    auto& extras = next.Model["asset"]["extras"];
    for (const auto& [key, value] : doc.Model["asset"]["extras"].items())
        if (key != "humanoid")
            extras[key] = value;
    for (auto& material : next.Model["materials"])
        for (const auto& previous : doc.Model["materials"])
            if (previous["name"] == material["name"])
                material = previous;
    for (const auto& joint : next.Model["skins"][0]["joints"])
    {
        const auto i = joint.get<size_t>();
        if (doc.Model["nodes"][i].contains("rotation"))
            next.Model["nodes"][i]["rotation"] = doc.Model["nodes"][i]["rotation"];
    }
    for (size_t i = 0; i < std::min(doc.Model["meshes"].size(), next.Model["meshes"].size()); ++i)
        if (doc.Model["meshes"][i].contains("weights"))
            next.Model["meshes"][i]["weights"] = doc.Model["meshes"][i]["weights"];
    next.Model["animations"][0]["name"] = doc.Model["animations"][0]["name"];
    if (!enabled)
    {
        auto fit = Tailoring::Read(next.Model);
        std::erase_if(fit.Stitches, [](const auto& seam) { return seam.From == 4 || seam.To == 4; });
        std::rotate(fit.Order.begin() + fit.Layer(4), fit.Order.begin() + fit.Layer(4) + 1, fit.Order.end());
        fit.Store(next.Model);
    }
    doc = std::move(next);
}

CharacterDocument BakeStarter(const CharacterDocument& source, const StarterSettings& settings)
{
    auto result = BuildRig(settings, &source, HasBeltMaterial(source.Model));
    for (const char* key : {"nodes", "materials"})
        result.Model[key] = source.Model.at(key);
    result.Model["animations"][0]["name"] = source.Model["animations"][0]["name"];
    auto& meshes = result.Model["meshes"];
    for (size_t i = 0; i < meshes.size(); ++i)
        if (meshes[i].contains("weights"))
            meshes[i]["extras"]["authoredWeights"] = source.Model["meshes"][i]["weights"];
    for (const char* key : {"garmentGeometry", "palette", "digits", "profiles", "gaze", "posePreset", "poseStrength", "poseCorrectives", "correctives"})
        if (source.Model["asset"]["extras"].contains(key))
            result.Model["asset"]["extras"][key] = source.Model["asset"]["extras"][key];
    if (source.Model["asset"]["extras"].contains("tailoring"))
        Tailoring::Read(source.Model).Store(result.Model);
    if (source.Model["asset"]["extras"].contains("luciaSculpt"))
    {
        result.Model["asset"]["extras"]["luciaSculpt"] = source.Model["asset"]["extras"]["luciaSculpt"];
        if (!ApplySculpt(result))
            return {};
    }
    return result;
}

bool ReadStarterSettings(CharacterDocument& document, StarterSettings& motion)
{
    const auto& model = document.Model;
    if (!model.contains("asset") || !model["asset"].contains("extras") ||
        !model["asset"]["extras"].contains("humanoid"))
        return false;
    const auto& saved = model["asset"]["extras"]["humanoid"];
    if (!saved.contains("skirt") || !saved["skirt"].is_boolean())
        return false;
    for (const char* key : {"duration", "lift", "sway", "damping"})
        if (!saved.contains(key) || !saved[key].is_number())
            return false;
    if (!saved.contains("action") || !saved["action"].is_number_integer() || saved["action"] < 0 ||
        saved["action"] > 3 || !model.contains("animations") || !model["animations"].is_array() ||
        model["animations"].empty() || !model["animations"][0].contains("name"))
        return false;
    StarterSettings settings{saved["duration"].get<float>(), saved["lift"].get<float>(),
                                 saved["sway"].get<float>(), saved["damping"].get<float>(),
                                 saved["skirt"].get<bool>(), static_cast<Motion>(saved["action"].get<int>())};
    settings.Detailed = saved.contains("detailed") && saved["detailed"] == true;
    if (settings.Duration < .5f || settings.Duration > 10.f || settings.Lift < 0.f || settings.Lift > .03f ||
        settings.Sway < 0.f || settings.Sway > 25.f || settings.Damping < 0.f || settings.Damping > 1.f)
        return false;
    auto editable = BuildRig(settings, nullptr, HasBeltMaterial(model), &model);
    auto& meshes = editable.Model["meshes"];
    if (!model.contains("meshes") || model["meshes"].size() != meshes.size())
        return false;
    for (size_t i = 0; i < meshes.size(); ++i)
    {
        const auto& mesh = model["meshes"][i];
        if (!meshes[i].contains("weights"))
            continue;
        if (!mesh.contains("extras") || !mesh["extras"].contains("authoredWeights"))
            continue;
        const auto& values = mesh["extras"]["authoredWeights"];
        if (!values.is_array() || values.size() != meshes[i]["weights"].size() ||
            !std::ranges::all_of(values, [](const Json& v) { return v.is_number() && v >= 0 && v <= 1; }))
            return false;
        meshes[i]["weights"] = values;
    }
    for (const char* key : {"nodes", "materials", "animations"})
    {
        if (!model.contains(key) || !model[key].is_array())
            return false;
        if (std::string_view(key) == "nodes")
        {
            if (model[key].size() != editable.Model[key].size())
                return false;
            for (size_t i = 0; i < model[key].size(); ++i)
            {
                auto node = model[key][i];
                if (node.contains("rotation"))
                {
                    if (!node["rotation"].is_array() || node["rotation"].size() != 4 ||
                        !std::ranges::all_of(node["rotation"], [](const Json& v) { return v.is_number(); }))
                        return false;
                    node.erase("rotation");
                }
                if (node != editable.Model[key][i])
                    return false;
            }
        }
        editable.Model[key] = model[key];
    }
    for (const char* key : {"garmentGeometry", "palette", "digits", "profiles", "gaze", "posePreset", "poseStrength", "poseCorrectives", "correctives"})
        if (model["asset"]["extras"].contains(key))
            editable.Model["asset"]["extras"][key] = model["asset"]["extras"][key];
    if (model["asset"]["extras"].contains("tailoring"))
        Tailoring::Read(model).Store(editable.Model);
    if (model["asset"]["extras"].contains("luciaSculpt"))
        editable.Model["asset"]["extras"]["luciaSculpt"] = model["asset"]["extras"]["luciaSculpt"];
    const auto rebuilt = BakeStarter(editable, settings);
    auto expected = rebuilt.Model;
    for (auto& mesh : expected["meshes"])
        if (mesh.contains("extras"))
            mesh["extras"].erase("authoredWeights");
    if ((model != rebuilt.Model && model != expected) || document.Binary != rebuilt.Binary)
        return false;
    document = std::move(editable);
    motion = settings;
    return true;
}
}
