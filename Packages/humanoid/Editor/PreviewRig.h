#pragma once

#include "CharacterDocument.h"
#include "StarterRig.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstring>
#include <vector>

namespace GameEngine::Humanoid
{
/// Poses all skin palettes in a GLB, including separate body and facial skeletons.
struct PreviewRig
{
    std::vector<std::vector<glm::mat4>> Palettes;
    std::vector<size_t> MeshSkins;
    std::vector<std::pair<glm::vec3, glm::vec3>> Bones;
    std::vector<size_t> BoneNodes;
    std::vector<glm::mat4> World;

    static glm::mat4 Local(const nlohmann::json& node, size_t i, const StarterSettings* settings, float phase)
    {
        if (node.contains("matrix") && node["matrix"].size() == 16)
            return glm::make_mat4(node["matrix"].get<std::vector<float>>().data());
        glm::vec3 t(0), s(1);
        glm::quat rotation(1, 0, 0, 0);
        if (node.contains("translation") && node["translation"].size() == 3)
            t = glm::make_vec3(node["translation"].get<std::vector<float>>().data());
        if (node.contains("scale") && node["scale"].size() == 3)
            s = glm::make_vec3(node["scale"].get<std::vector<float>>().data());
        if (node.contains("rotation") && node["rotation"].size() == 4)
        {
            const auto& r = node["rotation"];
            rotation = glm::quat(r[3].get<float>(), r[0].get<float>(), r[1].get<float>(), r[2].get<float>());
        }
        if (settings)
            rotation *= SampleMotion(settings->Action, node.value("name", ""), phase);
        if (settings && i == 1)
            t.y += settings->Lift * .5f * (1.f - std::cos(phase));
        if (settings && i == 5)
            rotation *= glm::angleAxis(glm::radians(settings->Sway) * std::sin(phase * 2.f) *
                std::exp(-settings->Damping * phase * .63662f), glm::vec3(1, 0, 0));
        return glm::translate(glm::mat4(1), t) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1), s);
    }

    void Evaluate(const CharacterDocument& doc, const StarterSettings* settings, float phase, bool lowerArms = false)
    {
        const auto& model = doc.Model;
        if (!model.contains("nodes") || !model.contains("skins"))
            return;
        const auto& nodes = model["nodes"];
        const size_t count = nodes.size();
        MeshSkins.resize(model["meshes"].size(), model["skins"].size());
        std::vector<size_t> parents(count, count), order;
        for (size_t i = 0; i < count; ++i)
        {
            const auto& node = nodes[i];
            if (node.contains("children"))
                for (const auto& child : node["children"])
                    if (child.is_number_integer() && child.get<size_t>() < count)
                        parents[child.get<size_t>()] = i;
            const size_t mesh = node.value("mesh", MeshSkins.size());
            if (mesh < MeshSkins.size())
                MeshSkins[mesh] = node.value("skin", model["skins"].size());
        }
        std::vector<glm::mat4> world(count, glm::mat4(1));
        for (size_t i = 0; i < count; ++i)
            if (parents[i] == count)
                order.push_back(i);
        for (size_t j = 0; j < order.size() && j < count; ++j)
        {
            const auto i = order[j];
            world[i] = Local(nodes[i], i, settings, phase);
            if (lowerArms)
            {
                const auto name = nodes[i].value("name","");
                if (name.ends_with("UpperArm") || name.ends_with("LowerArm"))
                {
                    const float tilt = name.ends_with("LowerArm") ? 0.f : name.starts_with("Right") ? 82.f : -82.f;
                    world[i] = glm::rotate(glm::translate(glm::mat4(1),glm::vec3(world[i][3])),
                                           glm::radians(tilt),glm::vec3(0,0,1));
                }
            }
            if (parents[i] < count)
                world[i] = world[parents[i]] * world[i];
            if (nodes[i].contains("children"))
                for (const auto& child : nodes[i]["children"])
                    if (child.is_number_integer() && child.get<size_t>() < count && parents[child.get<size_t>()] == i)
                        order.push_back(child.get<size_t>());
        }
        World = world;
        // The GLB loader mirrors X on vertices. These transforms come from
        // raw glTF, so express their inputs and outputs in the same frame.
        glm::mat4 mirror(1);
        mirror[0][0] = -1.f;
        for (const auto& skin : model["skins"])
        {
            auto& palette = Palettes.emplace_back();
            if (!skin.contains("joints"))
                continue;
            const auto& ids = skin["joints"];
            const char* matrices = nullptr;
            if (skin.contains("inverseBindMatrices") && model.contains("accessors") && model.contains("bufferViews"))
            {
                const auto a = skin["inverseBindMatrices"].get<size_t>();
                if (a >= model["accessors"].size())
                    continue;
                const auto& accessor = model["accessors"][a];
                const size_t b = accessor.value("bufferView", model["bufferViews"].size());
                if (b >= model["bufferViews"].size() || accessor.value("type", "") != "MAT4" ||
                    accessor.value("componentType", 0) != 5126 || accessor.value("count", size_t{}) < ids.size())
                    continue;
                const auto& view = model["bufferViews"][b];
                const size_t offset = view.value("byteOffset", size_t{});
                const size_t start = accessor.value("byteOffset", size_t{});
                if (view.value("buffer", -1) != 0 || view.value("byteStride", 64) != 64 || doc.Binary.size() < 8 ||
                    offset > doc.Binary.size() - 8 || start > doc.Binary.size() - 8 - offset ||
                    ids.size() > (doc.Binary.size() - 8 - offset - start) / 64)
                    continue;
                matrices = doc.Binary.data() + 8 + offset + start;
            }
            for (const auto& id : ids)
            {
                const size_t i = id.get<size_t>();
                glm::mat4 bind(1);
                if (matrices)
                    std::memcpy(glm::value_ptr(bind), matrices + palette.size() * 64, 64);
                palette.push_back(i < count ? mirror * world[i] * bind * mirror : glm::mat4(1));
                if (i < count && parents[i] < count)
                {
                    Bones.emplace_back(mirror * world[parents[i]][3], mirror * world[i][3]);
                    BoneNodes.push_back(i);
                }
            }
        }
    }
};
}
