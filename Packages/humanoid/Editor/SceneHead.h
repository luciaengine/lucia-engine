#pragma once

#include "GlbBuilder.h"
#include "FaceShape.h"
#include "../Native/FacePlayback.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "StrandGroom.h"
#include "ShoulderSeam.h"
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
    ShoulderSeam m_Seam;
    glm::vec3 m_Center{};
    struct FacialPart
    {
        size_t Mesh = 0, Node = 0;
        std::vector<glm::vec3> Rest;
        std::vector<uint32_t> Indices;
    };
    std::array<FacialPart,4> m_Parts;
    size_t m_BrowMesh = 0, m_BrowNode = 0;
    std::vector<uint32_t> m_BrowRoots;
    size_t m_FirstMesh = 0;
    int m_Skin = -1;
    uint16_t m_Head = 0, m_Neck = 0;
    glm::vec3 m_Offset{}, m_Eyes{};
    struct Geometry
    {
        std::vector<glm::vec3> Positions, Normals, Left, Right;
        std::array<std::vector<glm::vec3>,4> ExtraMotion;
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
        if (m_Skin >= 0)
            for (auto& point : geometry.Positions)
                point += m_Offset;
        Json attributes;
        if (m_Skin >= 0)
        {
            std::vector<std::array<uint16_t,4>> joints;
            std::vector<glm::vec4> weights;
            for (const auto& point : geometry.Positions)
            {
                const float w = id == m_FirstMesh ? glm::smoothstep(-.23f,-.115f,point.y-m_Eyes.y) : 1.f;
                joints.push_back({m_Head,m_Neck,0,0});
                weights.emplace_back(w,1.f-w,0,0);
            }
            std::vector<ShoulderSeam::Joints> extra;
            std::vector<glm::vec4> factors;
            if (id == m_FirstMesh && m_Seam.Fit(geometry.Positions,geometry.Normals,geometry.Indices,m_Center,
                                                joints,weights,extra,factors))
            {
                attributes["JOINTS_1"] = Buffer(extra,"VEC4",5123);
                attributes["WEIGHTS_1"] = Buffer(factors,"VEC4",5126);
            }
            attributes["JOINTS_0"] = Buffer(joints,"VEC4",5123);
            attributes["WEIGHTS_0"] = Buffer(weights,"VEC4",5126);
        }
        attributes["POSITION"] = Positions(geometry.Positions);
        attributes["NORMAL"] = Buffer(geometry.Normals,"VEC3",5126);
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
                surface["baseColorTexture"] = {{"index", m_Model["textures"].size()-1}};
                attributes["TEXCOORD_0"] = Buffer(geometry.UV, "VEC2", 5126);
            }
        }
        m_Model["materials"].push_back(std::move(material));
        Json primitive = {{"attributes", attributes}, {"material", m_Model["materials"].size()-1},
                          {"indices", Buffer(geometry.Indices, "SCALAR", 5125)}};
        Json mesh = {{"name", name}};
        if (motion)
        {
            const int zero = Positions(std::vector<glm::vec3>(geometry.Positions.size(), glm::vec3(0)));
            for (int target : {zero, zero, zero, Positions(geometry.Left), Positions(geometry.Right)})
                primitive["targets"].push_back({{"POSITION", target}});
            for (const auto& points : geometry.ExtraMotion)
                primitive["targets"].push_back({{"POSITION",Positions(points)}});
            mesh["weights"] = {motion->Wind, motion->Stiffness, motion->Damping, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
            mesh["extras"]["targetNames"] = HairChannels::Names;
        }
        mesh["primitives"].push_back(std::move(primitive));
        m_Model["meshes"].push_back(std::move(mesh));
        const auto node = m_Model["nodes"].size();
        if (m_Skin < 0)
            m_Model["nodes"][0]["children"].push_back(node);
        else
            m_Model["scenes"][m_Model.value("scene",0u)]["nodes"].push_back(node);
        m_Model["nodes"].push_back({{"name", name}, {"mesh", id}});
        if (m_Skin >= 0)
            m_Model["nodes"].back()["skin"] = m_Skin;
    }

public:
    SceneHead()
    {
        m_Model["asset"] = {{"version", "2.0"}, {"generator", "Lucia Humanoid"}};
        m_Model["scene"] = 0;
        m_Model["scenes"][0]["nodes"] = {0};
        m_Model["nodes"][0]["name"] = "Head";
    }

    // Append to the body's existing buffer so all of its accessor, material,
    // clip and skeleton indices remain valid. Bind space is Y-up in meters.
    bool BindHead(const CharacterDocument& body, const FaceShape& face, glm::vec3 adjustment = {})
    {
        const auto& model = body.Model;
        if (body.Binary.size() < 8 || body.Binary.substr(4,4) != std::string("BIN\0",4) ||
            !model.contains("skins") || !model.contains("scenes") || !model.contains("buffers") || model.at("buffers").size() != 1)
            return false;
        try
        {
            if (model.value("scene",0u) >= model.at("scenes").size())
                return false;
            for (size_t s = 0; s < model.at("skins").size(); ++s)
            {
                const auto& skin = model.at("skins")[s];
                if (!skin.contains("inverseBindMatrices"))
                    continue;
                const auto& joints = skin.at("joints");
                size_t head = joints.size(), neck = joints.size();
                if (joints.size() > 65535)
                    continue;
                for (size_t i = 0; i < joints.size(); ++i)
                {
                    auto name = model.at("nodes").at(joints[i].get<size_t>()).value("name","");
                    name = name.substr(name.find_last_of(":|")+1);
                    if (name == "head" || name == "Head" || name == "HEAD")
                        head = i;
                    if (name == "neck_02" || name == "Neck" || name == "neck" ||
                        (name == "neck_01" && neck == joints.size()))
                        neck = i;
                }
                if (head == joints.size())
                    continue;
                const auto& a = model.at("accessors").at(skin.at("inverseBindMatrices").get<size_t>());
                const auto& v = model.at("bufferViews").at(a.at("bufferView").get<size_t>());
                const size_t base = v.value("byteOffset",size_t{}), offset = a.value("byteOffset",size_t{});
                const size_t length = v.at("byteLength").get<size_t>();
                if (a.value("type","") != "MAT4" || a.value("componentType",0) != 5126 ||
                    a.value("count",size_t{}) < joints.size() || v.value("byteStride",64) != 64 ||
                    v.value("buffer",-1) != 0 || base > body.Binary.size()-8 ||
                    length > body.Binary.size()-8-base || offset > length || (length-offset)/64 < joints.size())
                    continue;
                glm::mat4 bind;
                std::memcpy(glm::value_ptr(bind),body.Binary.data()+8+base+offset+64*head,64);
                const auto anchor = glm::vec3(glm::inverse(bind)[3]);
                if (!std::isfinite(glm::length(anchor)))
                    continue;
                m_Eyes = anchor + face.Scale * glm::vec3(0,.045f,.075f) + adjustment;
                m_Offset = m_Eyes - .01f*face.Eyes;
                m_Skin = int(s);
                m_Head = uint16_t(head);
                m_Neck = uint16_t(neck < joints.size() ? neck : head);
                m_Model = model;
                m_FirstMesh = m_Model["meshes"].size();
                m_Data = body.Binary.substr(8);
                m_Center = {anchor.x,m_Eyes.y,anchor.z};
                if (model.at("skins").size() == 1)
                {
                    ModelAsset asset(GUID::Generate(),"Body.glb");
                    const auto bytes = body.Encode();
                    if (asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()),bytes.size()}))
                        for (const auto& mesh : asset.GetMeshes())
                            m_Seam.Read(mesh,m_Center);
                }
                return true;
            }
        }
        catch (const Json::exception&)
        {
            return false;
        }
        return false;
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
        m_Parts[index] = {m_Model["meshes"].size(),m_Model["nodes"].size(),geometry.Positions,geometry.Indices};
        Part(names[index], geometry, texture && texture->Valid ? glm::vec3(1.f) :
            index == 0 ? glm::vec3(.5f, .29f, .19f) : glm::vec3(.73f, .69f, .64f), texture);
    }

    void BindRuntime()
    {
        if (m_Skin < 0)
        {
            // A standalone expression uses an identity skin. The animation
            // system can now bind every submesh to the same runtime skeleton.
            m_Skin = 0;
            const int bind = Buffer(std::vector<glm::mat4>{glm::mat4(1)},"MAT4",5126);
            m_Model["skins"][0] = {{"joints",{0}},{"skeleton",0},{"inverseBindMatrices",bind}};
            for (auto& node : m_Model["nodes"])
            {
                if (!node.contains("mesh"))
                    continue;
                node["skin"] = 0;
                auto& mesh = m_Model["meshes"][node["mesh"].get<size_t>()];
                auto& attrs = mesh["primitives"][0]["attributes"];
                const auto n = m_Model["accessors"][attrs["POSITION"].get<size_t>()]["count"].get<size_t>();
                attrs["JOINTS_0"] = Buffer(std::vector<std::array<uint8_t,4>>(n),"VEC4",5121);
                attrs["WEIGHTS_0"] = Buffer(std::vector<glm::vec4>(n,glm::vec4(1,0,0,0)),"VEC4",5126);
            }
        }
    }

    // Animate the rig's inputs, leaving the nonlinear response to the local
    // runtime provider. The first target carries a stable DNA vertex index
    // even if the importer changes vertex order. Its displacement is subpixel.
    bool Live(const FaceClip& clip)
    {
        if (clip.Tracks.empty() || clip.Tracks.front().empty() || clip.Names.size() != clip.Tracks.size())
            return false;
        BindRuntime();
        const bool external = clip.Names.size() >= Components::MorphTargetWeights::kMaxWeights;
        std::vector<float> times, values;
        const size_t count = clip.Tracks.front().size();
        for (size_t i = 0; i <= count; ++i)
        {
            times.push_back(float(i)/clip.Rate);
            values.push_back(1.f);
            if (external)
                values.push_back(times.back());
            else
                for (const auto& track : clip.Tracks)
                    values.push_back(track[std::min(i,count-1)]);
        }
        const int input = Buffer(times,"SCALAR",5126);
        m_Model["accessors"][input]["min"] = {0.f};
        m_Model["accessors"][input]["max"] = {times.back()};
        Json animation{{"name",clip.Name}};
        animation["samplers"].push_back({{"input",input},{"output",Buffer(values,"SCALAR",5126)},{"interpolation","LINEAR"}});
        for (size_t i = 0; i < (m_BrowRoots.empty() ? 4u : 5u); ++i)
        {
            const bool brow = i == 4;
            const size_t n = brow ? m_BrowRoots.size() : m_Parts[i].Rest.size();
            if (!n)
                return false;
            auto& mesh = m_Model["meshes"][brow ? m_BrowMesh : m_Parts[i].Mesh];
            std::vector<glm::vec3> index(n,glm::vec3(0));
            for (size_t j = 0; j < n; ++j)
                index[j].y = float(1+(brow ? m_BrowRoots[j] : j))*1.e-10f;
            auto add = [&](const std::string& name,int buffer,float weight) {
                mesh["primitives"][0]["targets"].push_back({{"POSITION",buffer}});
                mesh["extras"]["targetNames"].push_back(name);
                mesh["weights"].push_back(weight);
            };
            add("Humanoid.DNA."+std::to_string(i),Positions(index),1.f);
            const int zero = Positions(std::vector<glm::vec3>(n,glm::vec3(0)));
            if (external)
                add("Humanoid.Time."+clip.Name,zero,0);
            else
                for (const auto& name : clip.Names)
                    add(name,zero,0);
            animation["channels"].push_back({{"sampler",0},{"target",{{"node",brow ? m_BrowNode : m_Parts[i].Node},{"path","weights"}}}});
        }
        m_Model["animations"].push_back(std::move(animation));
        return true;
    }

    // Export ordinary glTF weights. RigLogic runs only during authoring.
    // Key selection retains short actions such as a blink on longer clips.
    bool Animate(const FaceClip& clip, void* player, PosePlayer sample, const FaceShape& face)
    {
        if (!player || !sample || clip.Tracks.empty() || clip.Tracks.front().empty())
            return false;
        BindRuntime();
        const auto frames = clip.KeyFrames(Components::MorphTargetWeights::kMaxWeights);
        FacePlayback playback;
        playback.Clips.push_back(clip);
        std::vector<float> times, weights;
        for (size_t key = 0; key < frames.size(); ++key)
        {
            playback.Time = float(frames[key])/clip.Rate;
            if (!playback.Evaluate(player,sample))
                return false;
            times.push_back(playback.Time);
            for (size_t j = 0; j < frames.size(); ++j)
                weights.push_back(j == key ? 1.f : 0.f);
            for (size_t part = 0; part < m_Parts.size(); ++part)
            {
                const auto& base = m_Parts[part];
                const auto& pose = playback.Pose[part];
                if (pose.empty() || pose.size() != base.Rest.size())
                    return false;
                std::vector<glm::vec3> deltas;
                deltas.reserve(pose.size());
                for (const auto& v : pose)
                {
                    const glm::vec3 p(v.X,v.Y,v.Z);
                    if (!std::isfinite(glm::dot(p,p)))
                        return false;
                    deltas.push_back(.01f*(part == 0 ? face.Apply(p) : p)-base.Rest[deltas.size()]);
                }
                if (part == 0 && !m_BrowRoots.empty())
                {
                    std::vector<glm::vec3> brow;
                    brow.reserve(m_BrowRoots.size());
                    for (auto root : m_BrowRoots)
                    {
                        if (root >= deltas.size())
                            return false;
                        brow.push_back(deltas[root]);
                    }
                    auto& brows = m_Model["meshes"][m_BrowMesh];
                    brows["primitives"][0]["targets"].push_back({{"POSITION",Positions(brow)}});
                    brows["extras"]["targetNames"].push_back("Expression "+std::to_string(key+1));
                    brows["weights"].push_back(0.f);
                }
                std::vector<glm::vec3> normals(pose.size(),glm::vec3(0));
                for (size_t i = 2; i < base.Indices.size(); i += 3)
                {
                    const auto a = base.Indices[i-2], b = base.Indices[i-1], c = base.Indices[i];
                    const auto ab = base.Rest[b]-base.Rest[a], ac = base.Rest[c]-base.Rest[a];
                    const auto before = glm::cross(ab,ac);
                    const auto after = glm::cross(ab+deltas[b]-deltas[a],ac+deltas[c]-deltas[a]);
                    if (glm::length(before) < 1.e-10f || glm::length(after) < 1.e-10f)
                        continue;
                    const auto change = glm::normalize(after)-glm::normalize(before);
                    for (auto v : {a,b,c})
                        normals[v] += change;
                }
                std::vector<uint32_t> counts(pose.size());
                for (auto v : base.Indices)
                    ++counts[v];
                for (size_t v = 0; v < normals.size(); ++v)
                    normals[v] /= float(std::max(1u,counts[v]));
                auto& mesh = m_Model["meshes"][base.Mesh];
                mesh["primitives"][0]["targets"].push_back({{"POSITION",Positions(deltas)},
                    {"NORMAL",Buffer(normals,"VEC3",5126)}});
                mesh["extras"]["targetNames"].push_back("Expression "+std::to_string(key+1));
                mesh["weights"].push_back(0.f);
            }
        }
        times.push_back(clip.Duration());
        for (size_t j = 0; j < frames.size(); ++j)
            weights.push_back(j+1 == frames.size() ? 1.f : 0.f);
        const int input = Buffer(times,"SCALAR",5126);
        m_Model["accessors"][input]["min"] = {0.f};
        m_Model["accessors"][input]["max"] = {times.back()};
        const int output = Buffer(weights,"SCALAR",5126);
        Json animation{{"name",clip.Name}};
        animation["samplers"].push_back({{"input",input},{"output",output},{"interpolation","LINEAR"}});
        for (const auto& part : m_Parts)
            animation["channels"].push_back({{"sampler",0},{"target",{{"node",part.Node},{"path","weights"}}}});
        if (!m_BrowRoots.empty())
            animation["channels"].push_back({{"sampler",0},{"target",{{"node",m_BrowNode},{"path","weights"}}}});
        m_Model["animations"].push_back(std::move(animation));
        return true;
    }

    void Hair(const StrandGroom& groom, const FaceShape& face, bool brows)
    {
        Geometry geometry;
        glm::vec3 previous{};
        Image::Image8 atlas;
        atlas.Width = static_cast<uint32_t>(std::min<size_t>(3200, groom.Count()));
        atlas.Height = 1;
        atlas.Channels = 4;
        if (brows)
        {
            m_BrowMesh = m_Model["meshes"].size();
            m_BrowNode = m_Model["nodes"].size();
        }
        groom.Ribbons([&](bool root, float width, glm::vec3 rest, glm::vec3 left, glm::vec3 right, uint32_t tint,
                          const std::array<glm::vec3,4>& extra) {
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
                    for (size_t i = 0; i < extra.size(); ++i)
                        geometry.ExtraMotion[i].push_back(.01f * (face.Apply(extra[i] + offset) - point));
                    geometry.Right.push_back(.01f * (face.Apply(right + offset) - point));
                }
            }
            if (!root)
                geometry.Indices.insert(geometry.Indices.end(), {first - 2, first, first - 1, first, first + 1, first - 1});
            previous = rest;
        }, brows ? &m_BrowRoots : nullptr);
        Part(brows ? "Brows" : "Hair", geometry, atlas.Valid ? glm::vec3(1) : glm::vec3(.053f, .021f, .012f),
             atlas.Valid ? &atlas : nullptr, brows ? nullptr : &groom);
    }

    CharacterDocument Finish() { return FinishGlb(); }
};
}
