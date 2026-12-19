#pragma once

#include "GlbBuilder.h"
#include "StarterRig.h"
#include "Types/StringUtils.h"
#include <glm/gtc/type_ptr.hpp>
#include <array>
#include <cstring>
#include <cmath>

namespace GameEngine::Humanoid
{
/// Append streams to embedded GLBs without changing existing accessor indices.
class RigTools : private GlbBuilder
{
    using Json = nlohmann::json;

    explicit RigTools(const CharacterDocument& doc)
    {
        m_Model = doc.Model;
        m_Data = doc.Binary.substr(8);
    }

    static bool Embedded(const CharacterDocument& doc)
    {
        return doc.Binary.size() >= 8 && doc.Binary.substr(4, 4) == std::string("BIN\0", 4) &&
               doc.Model.contains("buffers") && doc.Model["buffers"].size() == 1 &&
               !doc.Model["buffers"][0].contains("uri");
    }

    bool Positions(const Json& primitive, std::vector<glm::vec3>& points) const
    {
        if (!primitive.contains("attributes") || !primitive["attributes"].contains("POSITION"))
            return false;
        const auto id = primitive["attributes"]["POSITION"].get<size_t>();
        if (id >= m_Model.at("accessors").size())
            return false;
        const auto& a = m_Model["accessors"][id];
        const size_t view = a.value("bufferView", size_t(-1));
        if (a.contains("sparse") || a.value("componentType", 0) != 5126 || a.value("type", "") != "VEC3" ||
            view >= m_Model.at("bufferViews").size())
            return false;
        const auto& v = m_Model["bufferViews"][view];
        const size_t stride = v.value("byteStride", size_t(12)), base = v.value("byteOffset", size_t(0));
        const size_t length = v.value("byteLength", size_t(0)), offset = a.value("byteOffset", size_t(0));
        const size_t count = a.value("count", size_t(0));
        if (!count || stride < 12 || base > m_Data.size() || length > m_Data.size() - base ||
            offset > length || length - offset < 12 || count - 1 > (length - offset - 12) / stride)
            return false;
        points.resize(count);
        for (size_t i = 0; i < count; ++i)
        {
            std::memcpy(&points[i].x, m_Data.data() + base + offset + i * stride, 12);
            if (!std::isfinite(glm::dot(points[i], points[i])))
                return false;
        }
        return true;
    }

public:
    static constexpr std::array Names{"Idle", "Nod", "Wave", "Walk"};

    static std::string Joint(std::string name)
    {
        const auto key = ToLowerAscii(name.substr(name.find_last_of(":|") + 1));
        if (key == "head" || key == "head_01")
            return "Head";
        if (key == "spine" || key == "spine_01")
            return "Spine";
        for (const std::string side : {"Left", "Right"})
        {
            const auto prefix = ToLowerAscii(side);
            const auto suffix = "_" + prefix.substr(0, 1);
            for (const auto& pair : {std::pair{"UpperArm","arm"}, {"LowerArm","forearm"}, {"Hand","hand"},
                                     {"UpperLeg","upleg"}, {"LowerLeg","leg"}, {"Foot","foot"}})
            {
                const auto part = ToLowerAscii(pair.first);
                if (key == prefix + part || key == prefix + pair.second || key == part + suffix)
                    return side + pair.first;
            }
            if (key == "thigh" + suffix)
                return side + "UpperLeg";
            if (key == "calf" + suffix)
                return side + "LowerLeg";
        }
        return {};
    }

    static CharacterDocument AddClips(const CharacterDocument& doc, std::array<bool, 4> selected, float duration)
    {
        if (!Embedded(doc) || !doc.Model.contains("skins") || !(duration > 0 && duration <= 60))
            return {};
        RigTools out(doc);
        auto& model = out.m_Model;
        std::vector<float> times;
        for (int i = 0; i <= 60; ++i)
            times.push_back(duration * i / 60.f);
        const int time = out.Buffer(times, "SCALAR", 5126);
        model["accessors"][time]["min"] = {0};
        model["accessors"][time]["max"] = {duration};
        for (size_t c = 0; c < selected.size(); ++c)
        {
            if (!selected[c])
                continue;
            Json clip{{"name", Names[c]}};
            std::vector<bool> used(model["nodes"].size());
            for (const auto& skin : model["skins"])
            {
                if (!skin.contains("joints"))
                    continue;
                for (const auto& id : skin["joints"])
                {
                    const auto index = id.get<size_t>();
                    if (index >= used.size() || used[index])
                        continue;
                    used[index] = true;
                    const auto& node = model["nodes"][index];
                    const auto name = Joint(node.value("name", ""));
                    if (node.contains("matrix") || name.empty())
                        continue;
                    const auto values = node.value("rotation", Json::array({0,0,0,1}));
                    if (values.size() != 4)
                        continue;
                    const glm::quat rest(values[3].get<float>(), values[0].get<float>(), values[1].get<float>(), values[2].get<float>());
                    std::vector<glm::vec4> samples;
                    bool moves = false;
                    for (float seconds : times)
                    {
                        const float phase = seconds / duration * 6.283185f;
                        auto delta = SampleMotion(static_cast<Motion>(c), name, phase);
                        if (!c && name == "Spine")
                            delta = glm::angleAxis(.025f * std::sin(phase), glm::vec3(1,0,0));
                        moves |= delta != glm::quat(1,0,0,0);
                        const auto q = glm::normalize(rest * delta);
                        samples.emplace_back(q.x, q.y, q.z, q.w);
                    }
                    if (!moves)
                        continue;
                    const auto sampler = clip["samplers"].size();
                    clip["samplers"].push_back({{"input", time}, {"output", out.Buffer(samples, "VEC4", 5126)}});
                    clip["channels"].push_back({{"sampler", sampler}, {"target", {{"node", index}, {"path", "rotation"}}}});
                }
            }
            if (!clip.contains("channels"))
                return {};
            model["animations"].push_back(std::move(clip));
        }
        return out.FinishGlb();
    }

    /// Fit a T-pose skeleton to upright geometry with baked node transforms.
    static CharacterDocument Bind(const CharacterDocument& doc)
    {
        if (!Embedded(doc) || doc.Model.contains("skins") || !doc.Model.contains("nodes") ||
            !doc.Model.contains("scenes") || doc.Model["scenes"].size() != 1)
            return {};
        RigTools out(doc);
        auto& model = out.m_Model;
        auto& nodes = model["nodes"];
        for (const auto& node : nodes)
            if (node.contains("skin") || node.contains("matrix") || node.contains("translation") ||
                node.contains("scale") || node.contains("rotation"))
                return {};
        std::vector<glm::vec3> points;
        glm::vec3 low(1e20f), high(-low);
        for (const auto& mesh : model["meshes"])
            for (const auto& primitive : mesh.at("primitives"))
            {
                if (!out.Positions(primitive, points))
                    return {};
                for (auto p : points)
                {
                    low = glm::min(low, p);
                    high = glm::max(high, p);
                }
            }
        const float scale = (high.y - low.y) / 1.8f;
        if (!(scale > .0001f) || high.x - low.x < scale)
            return {};
        auto source = MakeStarterRig();
        auto& joints = source.Model["skins"][0]["joints"];
        const size_t first = nodes.size();
        for (auto& node : nodes)
            if (node.contains("mesh"))
                node["skin"] = 0;
        std::vector<glm::vec3> centers(joints.size());
        std::vector<glm::mat4> inverse;
        for (size_t i = 0; i < joints.size(); ++i)
        {
            auto joint = source.Model["nodes"][i];
            const auto& t = joint["translation"];
            glm::vec3 offset = scale * glm::vec3(t[0], t[1], t[2]);
            if (i == 0)
                offset += glm::vec3(.5f * (low.x + high.x), low.y, .5f * (low.z + high.z));
            centers[i] += offset;
            joint["translation"] = {offset.x, offset.y, offset.z};
            if (joint.contains("children"))
                for (auto& child : joint["children"])
                {
                    const size_t index = child.get<size_t>();
                    centers[index] = centers[i];
                    child = first + index;
                }
            nodes.push_back(std::move(joint));
            inverse.push_back(glm::translate(glm::mat4(1), -centers[i]));
            model["skins"][0]["joints"].push_back(first + i);
        }
        model["scenes"][0]["nodes"].push_back(first);
        model["skins"][0]["inverseBindMatrices"] = out.Buffer(inverse, "MAT4", 5126);
        for (auto& mesh : model["meshes"])
            for (auto& primitive : mesh["primitives"])
            {
                if (!out.Positions(primitive, points))
                    return {};
                std::vector<uint8_t> ids;
                std::vector<glm::vec4> weights;
                for (const auto p : points)
                {
                    float best = 1e30f, next = best;
                    uint8_t a = 0, b = 0;
                    for (size_t j = 0; j < centers.size(); ++j)
                    {
                        const float d = glm::distance(p, centers[j]);
                        if (d < best)
                        {
                            next = best;
                            b = a;
                            best = d;
                            a = static_cast<uint8_t>(j);
                        }
                        else if (d < next)
                        {
                            next = d;
                            b = static_cast<uint8_t>(j);
                        }
                    }
                    const float w = glm::smoothstep(0.f, .14f * scale, next - best) * .5f + .5f;
                    ids.insert(ids.end(), {a,b,0,0});
                    weights.emplace_back(w, 1.f-w, 0, 0);
                }
                auto& fields = primitive["attributes"];
                fields["JOINTS_0"] = out.Buffer(ids, "VEC4", 5121, 4);
                fields["WEIGHTS_0"] = out.Buffer(weights, "VEC4", 5126);
            }
        return out.FinishGlb();
    }
};
}
