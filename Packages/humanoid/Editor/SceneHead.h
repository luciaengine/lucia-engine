#pragma once

#include "GlbBuilder.h"
#include "FaceShape.h"
#include "StrandGroom.h"
#include "../Native/HairDynamics.h"
#include "Assets/ModelAsset.h"
#include "Image/Encode.h"
#include "Image/PixelImage.h"

#include <glm/gtc/type_ptr.hpp>

namespace GameEngine::Humanoid
{
// A portable neutral head. The runtime only consumes ordinary meshes,
// embedded images and morph weights, never the source DNA or curves.
class SceneHead : private GlbBuilder
{
    using Json = nlohmann::json;
    struct Geometry
    {
        std::vector<glm::vec3> Positions, Normals, Left, Right;
        std::vector<glm::vec2> UV;
        std::vector<uint32_t> Indices;
    };

    int Positions(const std::vector<glm::vec3>& points)
    {
        const int index = Buffer(points, "VEC3", 5126);
        auto low = points.front(), high = low;
        for (auto v : points)
        {
            low = glm::min(low, v);
            high = glm::max(high, v);
        }
        m_Model["accessors"][index]["min"] = {low.x, low.y, low.z};
        m_Model["accessors"][index]["max"] = {high.x, high.y, high.z};
        return index;
    }

    void Part(const char* name, Geometry& geometry, glm::vec3 color, const Image::Image8* image,
              const StrandGroom* motion = nullptr)
    {
        if (geometry.Indices.empty())
            return;
        const size_t id = m_Model["meshes"].size();
        Json material = {{"name", name}, {"doubleSided", true}};
        auto& surface = material["pbrMetallicRoughness"];
        surface["metallicFactor"] = 0;
        surface["roughnessFactor"] = .58f;
        surface["baseColorFactor"] = {color.x, color.y, color.z, 1};
        Json attributes = {{"POSITION", Positions(geometry.Positions)},
                           {"NORMAL", Buffer(geometry.Normals, "VEC3", 5126)}};
        if (image && image->Valid)
        {
            auto png = Image::EncodePng(image->Pixels, image->Width, image->Height);
            if (!png.empty())
            {
                const size_t index = m_Model["images"].size();
                const size_t view = m_Model["bufferViews"].size();
                m_Model["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", m_Data.size()},
                                                 {"byteLength", png.size()}});
                m_Data.append(reinterpret_cast<const char*>(png.data()), png.size());
                m_Model["images"].push_back({{"bufferView", view}, {"mimeType", "image/png"}});
                m_Model["textures"].push_back({{"source", index}});
                surface["baseColorTexture"] = {{"index", index}};
                attributes["TEXCOORD_0"] = Buffer(geometry.UV, "VEC2", 5126);
            }
        }
        m_Model["materials"].push_back(std::move(material));
        Json primitive = {{"attributes", attributes}, {"material", id},
                          {"indices", Buffer(geometry.Indices, "SCALAR", 5125)}};
        Json mesh = {{"name", name}};
        if (motion)
        {
            const int zero = Positions(std::vector<glm::vec3>(geometry.Positions.size(), glm::vec3(0)));
            for (int target : {zero, zero, zero, Positions(geometry.Left), Positions(geometry.Right)})
                primitive["targets"].push_back({{"POSITION", target}});
            mesh["weights"] = {motion->Wind, motion->Stiffness, motion->Damping, 0.f, 0.f};
            mesh["extras"]["targetNames"] = HairChannels::Names;
        }
        mesh["primitives"].push_back(std::move(primitive));
        m_Model["meshes"].push_back(std::move(mesh));
        m_Model["nodes"][0]["children"].push_back(id + 1);
        m_Model["nodes"].push_back({{"name", name}, {"mesh", id}});
    }

public:
    SceneHead()
    {
        m_Model["asset"] = {{"version", "2.0"}, {"generator", "Lucia Humanoid"}};
        m_Model["scene"] = 0;
        m_Model["scenes"][0]["nodes"] = {0};
        m_Model["nodes"][0]["name"] = "Head";
    }

    void Surface(const Mesh& mesh, size_t index, const FaceShape& face, const Image::Image8* texture,
                 glm::vec3 eyeCenter = {})
    {
        static constexpr const char* names[] = {"Face", "Teeth", "Left eye", "Right eye"};
        Geometry geometry;
        geometry.Indices.assign(mesh.Indices.begin(), mesh.Indices.end());
        for (const auto& vertex : mesh.Vertices)
        {
            auto point = glm::make_vec3(vertex.Position);
            if (index == 0)
                point = face.Apply(point);
            geometry.Positions.push_back(.01f * point);
            geometry.Normals.push_back(glm::make_vec3(vertex.Normal));
            const auto eye = (point - eyeCenter) / face.Scale;
            geometry.UV.push_back(index < 2 ? glm::make_vec2(vertex.TexCoords) :
                                  .5f + glm::vec2(eye.x, -eye.y) / 3.6f);
        }
        Part(names[index], geometry, texture && texture->Valid ? glm::vec3(1.f) :
            index == 0 ? glm::vec3(.5f, .29f, .19f) : glm::vec3(.73f, .69f, .64f), texture);
    }

    void Hair(const StrandGroom& groom, const FaceShape& face, bool brows)
    {
        Geometry geometry;
        glm::vec3 previous{};
        Image::Image8 atlas;
        atlas.Width = static_cast<uint32_t>(std::min<size_t>(3200, groom.Count()));
        atlas.Height = 1;
        atlas.Channels = 4;
        groom.Ribbons([&](bool root, float width, glm::vec3 rest, glm::vec3 left, glm::vec3 right, uint32_t tint) {
            if (root)
            {
                atlas.Valid |= tint != 0;
                const auto color = tint ? tint : 0xff41281du;
                for (int shift : {16,8,0,24})
                    atlas.Pixels.push_back(static_cast<uint8_t>(color >> shift));
            }
            const auto first = static_cast<uint32_t>(geometry.Positions.size());
            const auto tangent = root ? glm::vec3(0, -1, 0) : rest - previous;
            const auto across = glm::vec3(-tangent.y, tangent.x, 0);
            const auto edge = (glm::length(across) > .0001f ? glm::normalize(across) : glm::vec3(1, 0, 0)) * width;
            for (auto offset : {-edge, edge})
            {
                geometry.UV.emplace_back((float(atlas.Pixels.size() / 4) - .5f) / atlas.Width, .5f);
                const auto point = face.Apply(rest + offset);
                geometry.Positions.push_back(.01f * point);
                const auto outward = rest - face.Eyes + glm::vec3(0, 0, 7.f);
                geometry.Normals.push_back(brows ? glm::vec3(0, 0, 1) :
                    glm::normalize(glm::vec3(outward.x, std::max(outward.y, .01f), outward.z)));
                if (!brows)
                {
                    geometry.Left.push_back(.01f * (face.Apply(left + offset) - point));
                    geometry.Right.push_back(.01f * (face.Apply(right + offset) - point));
                }
            }
            if (!root)
                geometry.Indices.insert(geometry.Indices.end(), {first - 2, first, first - 1, first, first + 1, first - 1});
            previous = rest;
        });
        Part(brows ? "Brows" : "Hair", geometry, atlas.Valid ? glm::vec3(1) : glm::vec3(.053f, .021f, .012f),
             atlas.Valid ? &atlas : nullptr, brows ? nullptr : &groom);
    }

    CharacterDocument Finish() { return FinishGlb(); }
};
}
