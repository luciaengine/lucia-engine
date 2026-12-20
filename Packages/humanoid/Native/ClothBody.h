#pragma once

#include "Assets/ModelAsset.h"
#include "LayerContact.h"
#include <glm/gtc/type_ptr.hpp>
#include <span>

namespace GameEngine::Humanoid
{
inline std::string SurfaceToken(std::string_view name)
{
    while (!name.empty())
    {
        const auto split = name.find_last_of("_ -.");
        auto token = std::string(name.substr(split == std::string_view::npos ? 0 : split+1));
        for (auto& c : token)
            if (c >= 'A' && c <= 'Z')
                c = char(c-'A'+'a');
        const auto digits = std::string_view(token).substr(token.starts_with("lod") ? 3 : 0);
        if (digits.find_first_not_of("0123456789") != std::string_view::npos)
            return token;
        if (split == std::string_view::npos)
            break;
        name = name.substr(0,split);
    }
    return {};
}

inline bool IsBodySurface(const Mesh& mesh)
{
    if (!mesh.IsSkinned())
        return false;
    const auto token = SurfaceToken(mesh.Name);
    return token == "body" || token == "face" || token == "skin" ||
           token == "bodymesh" || token == "facemesh";
}

inline std::string ImportedGarment(std::string_view name)
{
    const auto token = SurfaceToken(name);
    if (token == "jeans" || token == "pants" || token == "trousers" || token == "shorts" ||
        token == "leggings" || token == "tights" || token == "socks")
        return "03";
    if (token == "turtleneck" || token == "shirt" || token == "sweater" || token == "top" || token == "hoodie" ||
        token == "blouse" || token == "tshirt" || token == "sweatshirt" || token == "vest")
        return "11";
    if (token == "jacket" || token == "coat")
        return "21";
    if (token == "skirt" || token == "dress")
        return "14";
    if (token == "boots" || token == "loafers" || token == "shoes" || token == "scarf" ||
        token == "gloves" || token == "sneakers" || token == "sleeves")
        return "20";
    if (token == "belt")
        return "22";
    return {};
}

inline glm::mat4 ClothSkin(const Mesh& mesh, size_t i, std::span<const float> palette)
{
    glm::mat4 skin(0);
    auto add = [&](const auto& joints, const auto& weights) {
        for (size_t k = 4*i; k < 4*i+4; ++k)
        {
            const size_t at = size_t(joints[k])*16;
            if (at+16 <= palette.size() && weights[k] > 0)
                skin += glm::make_mat4(palette.data()+at)*weights[k];
        }
    };
    if (mesh.IsSkinned())
        add(mesh.Joints0,mesh.Weights0);
    if (mesh.HasSkinning1())
        add(mesh.Joints1,mesh.Weights1);
    return std::abs(glm::determinant(glm::mat3(skin))) > .001f ? skin : glm::mat4(1);
}

// A stable point on the skin under the garment. Binding in the rest pose
// keeps a passing hand from taking ownership of a sleeve or trouser leg.
class ClothBody
{
    using Point = glm::vec3;
    struct Sample
    {
        Point Rest, Normal, Posed, Direction;
    };
    std::vector<Sample> m_Samples;
    std::vector<glm::uvec3> m_Faces;
    LayerContact m_Rest, m_Pose;

public:
    struct Anchor
    {
        glm::uvec3 Face{};
        Point Weights{};
        float Influence = 0;
    };

    bool Empty() const { return m_Faces.empty(); }
    size_t VertexCount() const { return m_Samples.size(); }

    void Add(const Mesh& mesh, std::span<const float> palette)
    {
        const auto base = static_cast<uint32>(m_Samples.size());
        for (size_t i = 0; i < mesh.Vertices.size(); ++i)
        {
            const auto& v = mesh.Vertices[i];
            const Point p = glm::make_vec3(v.Position), n = glm::make_vec3(v.Normal);
            const auto skin = ClothSkin(mesh,i,palette);
            m_Samples.push_back({p,n,Point(skin*glm::vec4(p,1)),glm::mat3(skin)*n});
        }
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
        {
            const auto face = glm::uvec3(mesh.Indices[i-2],mesh.Indices[i-1],mesh.Indices[i])+base;
            m_Rest.Add(static_cast<int>(m_Faces.size()),m_Samples[face.x].Rest,
                       m_Samples[face.y].Rest,m_Samples[face.z].Rest);
            m_Pose.Add(static_cast<int>(m_Faces.size()),m_Samples[face.x].Posed,
                       m_Samples[face.y].Posed,m_Samples[face.z].Posed);
            m_Faces.push_back(face);
        }
    }

    Anchor Bind(Point p) const
    {
        Point q;
        const int index = m_Rest.Nearest(p,.065f,q);
        if (index < 0)
            return {};
        const auto face = m_Faces[index];
        const Point a = m_Samples[face.x].Rest;
        const auto ab = m_Samples[face.y].Rest-a, ac = m_Samples[face.z].Rest-a;
        const auto n = glm::cross(ab,ac);
        const float u = glm::dot(n,glm::cross(q-a,ac))/glm::dot(n,n);
        const float v = glm::dot(n,glm::cross(ab,q-a))/glm::dot(n,n);
        return {face,{1-u-v,u,v},1.f-glm::smoothstep(.028f,.065f,glm::length(p-q))};
    }

    std::pair<float,float> Measure(Point center, Point normal) const
    {
        Point q;
        const int index = m_Rest.Nearest(center,.12f,q);
        if (index < 0)
            return {1,1};
        const auto f = m_Faces[index];
        const auto& a = m_Samples[f.x];
        const auto& b = m_Samples[f.y];
        const auto& c = m_Samples[f.z];
        auto n = glm::normalize(glm::cross(b.Rest-a.Rest,c.Rest-a.Rest));
        if (glm::dot(n,a.Normal+b.Normal+c.Normal) < 0)
            n = -n;
        return {glm::dot(center-q,n),glm::dot(normal,n)};
    }

    Point Outward(const Anchor& anchor) const
    {
        Point normal(0);
        for (int i = 0; i < 3; ++i)
            normal += anchor.Weights[i]*m_Samples[anchor.Face[i]].Direction;
        return glm::length(normal) > .001f ? glm::normalize(normal) : Point(0);
    }

    Point Correct(Point p, float gap) const
    {
        Point q;
        const int index = m_Pose.Nearest(p,gap+.005f,q);
        if (index < 0)
            return p;
        const auto f = m_Faces[index];
        const auto& a = m_Samples[f.x];
        const auto& b = m_Samples[f.y];
        const auto& c = m_Samples[f.z];
        auto n = glm::normalize(glm::cross(b.Posed-a.Posed,c.Posed-a.Posed));
        if (glm::dot(n,a.Direction+b.Direction+c.Direction) < 0)
            n = -n;
        const auto delta = p-q;
        const float side = glm::dot(delta,n);
        const float distance = glm::length(delta);
        if (side > 0 && distance > .0001f)
            return p+delta*(std::max(0.f,gap-distance)/distance);
        return p+n*std::min(gap-side,.008f);
    }

    Point Fit(const Anchor& anchor, Point rest, Point target, float clearance) const
    {
        if (anchor.Influence <= 0)
            return target;
        Point bind(0), normal(0), posed(0), direction(0);
        for (int i = 0; i < 3; ++i)
        {
            const auto& v = m_Samples[anchor.Face[i]];
            const float w = anchor.Weights[i];
            bind += w*v.Rest;
            normal += w*v.Normal;
            posed += w*v.Posed;
            direction += w*v.Direction;
        }
        if (glm::length(normal) < .001f || glm::length(direction) < .001f)
            return target;
        const float offset = glm::dot(rest-bind,glm::normalize(normal));
        const auto n = glm::normalize(direction);
        const auto delta = target-posed;
        const auto tangent = delta-n*glm::dot(delta,n);
        const auto surface = posed+n*(clearance+offset*(offset < 0.f ? .14f : .45f))+tangent*.5f;
        return glm::mix(target,surface,anchor.Influence);
    }
};
}
