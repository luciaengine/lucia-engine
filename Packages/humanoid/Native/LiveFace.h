#pragma once

#include "FacePlayback.h"
#include "Assets/ModelAsset.h"
#include "FileSystem/SharedFileRead.h"
#include "NativeScripting/UserModuleHandle.h"
#include <glm/gtc/type_ptr.hpp>
#include <cstdlib>
#include <memory>
#include <span>

namespace GameEngine::Humanoid
{
inline std::filesystem::path ProviderPath()
{
    std::filesystem::path path;
    if (const auto* configured = std::getenv("LUCIA_HUMANOID_DNA_PROVIDER"))
        path = configured;
#ifdef __APPLE__
    else if (const auto* home = std::getenv("HOME"))
        path = std::filesystem::path(home) / "Library/Application Support/Lucia/Humanoid/FaceDNA.dylib";
#endif
    std::error_code error;
    return path.is_absolute() && std::filesystem::is_regular_file(path,error) ? path : std::filesystem::path{};
}

// The application selects trusted local inputs. Mesh names never supply a
// library or filesystem path. A player owns one mutable rig per character.
class LiveFace
{
    NativeScripting::UserModuleHandle m_Module;
    std::string m_Bytes;
    std::unique_ptr<void,DestroyPlayer> m_Player{nullptr,nullptr};
    PosePlayer m_Sample = nullptr;
    FacePlayback m_Pose;
    std::array<std::vector<DnaPoint>,4> m_Rest;
    std::vector<std::string> m_Names;
    std::vector<float> m_Last;
    bool m_Tried = false;

    bool Open(const Mesh& mesh)
    {
        m_Tried = true;
        const auto* file = std::getenv("LUCIA_HUMANOID_DNA");
        const auto library = ProviderPath();
        if (!file || library.empty() || !std::filesystem::path(file).is_absolute() ||
            !ReadFileTextShared(file,m_Bytes) || !m_Bytes.starts_with("DNA"))
            return false;
        m_Module = NativeScripting::UserModuleHandle(library);
        if (!m_Module.IsValid())
            return false;
        auto create = m_Module.GetFunction<CreatePlayer>("LuciaCreatePlayerV1");
        auto destroy = m_Module.GetFunction<DestroyPlayer>("LuciaDestroyPlayerV1");
        m_Sample = m_Module.GetFunction<PosePlayer>("LuciaPosePlayerV1");
        if (!create || !destroy || !m_Sample)
            return false;
        constexpr std::string_view prefix = "Humanoid.Time.";
        const auto& channel = mesh.MorphTargets[1].Name;
        if (mesh.MorphTargets.size() == 2 && channel.starts_with(prefix))
        {
            std::string bytes;
            if (!ReadFileTextShared(std::filesystem::path(file).replace_extension(".faceanim.json"),bytes))
                return false;
            const auto libraryData = nlohmann::json::parse(bytes,nullptr,false);
            if (!libraryData.is_array())
                return false;
            for (const auto& entry : libraryData)
            {
                FaceClip clip;
                if (clip.Load(entry) && clip.Name == channel.substr(prefix.size()))
                {
                    m_Pose.Clips.push_back(std::move(clip));
                    break;
                }
            }
            if (m_Pose.Clips.empty())
                return false;
            m_Names = m_Pose.Clips[0].Names;
        }
        else
            for (size_t i = 1; i < mesh.MorphTargets.size(); ++i)
                m_Names.push_back(mesh.MorphTargets[i].Name);
        m_Player = {create(m_Bytes.data(),m_Bytes.size()),destroy};
        if (!m_Player)
            return false;
        std::vector<float> zero(m_Names.size(),0);
        if (!Evaluate(zero))
        {
            m_Player.reset();
            return false;
        }
        m_Rest = m_Pose.Pose;
        return true;
    }

    bool Evaluate(std::span<const float> values)
    {
        if (std::ranges::equal(values,m_Last))
            return true;
        if (values.size() != m_Names.size())
            return false;
        std::vector<const char*> names;
        for (const auto& name : m_Names)
            names.push_back(name.c_str());
        FacePlayback next;
        auto receive = [](void* context,size_t part,const DnaPoint* points,size_t n) {
            if (!points || !n || part >= 4 || n > 1000000)
                return false;
            static_cast<FacePlayback*>(context)->Pose[part].assign(points,points+n);
            return true;
        };
        if (!m_Sample(m_Player.get(),names.data(),values.data(),names.size(),&next,receive))
            return false;
        m_Pose.Pose.swap(next.Pose);
        m_Last.assign(values.begin(),values.end());
        return true;
    }

public:
    static bool ApplyPose(const Mesh& mesh,float weight,std::span<const DnaPoint> neutral,
                          std::span<const DnaPoint> pose,Vector<Vertex>& out)
    {
        if (mesh.MorphTargets.empty() || !std::isfinite(weight))
            return false;
        const auto& map = mesh.MorphTargets[0];
        if (!map.Name.starts_with("Humanoid.DNA.") || map.Name.size() != 14 ||
            map.Name.back() < '0' || map.Name.back() > '4' ||
            map.VertexIndices.size() != mesh.Vertices.size() ||
            map.PositionDeltas.size() != mesh.Vertices.size()*3)
            return false;
        if (pose.size() != neutral.size() || (map.Name.back() != '4' && pose.size() != mesh.Vertices.size()))
            return false;
        out = mesh.Vertices;
        for (size_t i = 0; i < out.size(); ++i)
        {
            const float encoded = map.PositionDeltas[i*3+1]*1.e10f;
            if (!(encoded >= .5f && encoded < float(pose.size())+.5f))
                return false;
            const auto j = size_t(std::round(encoded))-1;
            const auto& p = pose[j];
            const auto& r = neutral[j];
            const auto d = glm::vec3(r.X-p.X,p.Y-r.Y,p.Z-r.Z)*(.01f*weight);
            if (!std::isfinite(glm::dot(d,d)))
                return false;
            if (map.VertexIndices[i] >= out.size())
                return false;
            auto& v = out[map.VertexIndices[i]];
            const auto moved = glm::make_vec3(v.Position)+d;
            std::copy_n(glm::value_ptr(moved),3,v.Position);
        }
        return true;
    }

    bool Apply(const Mesh& mesh,std::span<const float> weights,Vector<Vertex>& out)
    {
        if (weights.size() < 2 || weights.size() != mesh.MorphTargets.size())
            return false;
        const auto& map = mesh.MorphTargets[0];
        if (!map.Name.starts_with("Humanoid.DNA.") || map.Name.size() != 14 ||
            map.Name.back() < '0' || map.Name.back() > '4' ||
            map.VertexIndices.size() != mesh.Vertices.size() ||
            map.PositionDeltas.size() != mesh.Vertices.size()*3)
            return false;
        if ((!m_Tried && !Open(mesh)) || !m_Player)
            return false;
        for (auto v : weights)
            if (!std::isfinite(v))
                return false;
        if (m_Pose.Clips.empty())
        {
            if (!Evaluate(weights.subspan(1)))
                return false;
        }
        else if (!Evaluate(m_Pose.Clips[0].Sample(std::clamp(weights[1],0.f,m_Pose.Clips[0].Duration()))))
            return false;
        const int part = map.Name.back() == '4' ? 0 : map.Name.back()-'0';
        return ApplyPose(mesh,weights[0],m_Rest[part],m_Pose.Pose[part],out);
    }
};
}
