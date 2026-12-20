#pragma once

// Garment contact adapted from Humanoit (MIT), (c) 2026 Avetis Zakharyan and Humanoit contributors.
// See ../Licenses/Humanoit.txt.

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
        token == "slacks" || token == "leggings" || token == "tights" || token == "socks")
        return "03";
    if (token == "turtleneck" || token == "shirt" || token == "sweater" || token == "top" || token == "hoodie" ||
        token == "blouse" || token == "tshirt" || token == "sweatshirt" || token == "vest")
        return "11";
    if (token == "jacket" || token == "coat" || token == "blazer" || token == "croppedjacket")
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
    LayerContact m_Rest{.025f,true}, m_Pose;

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
        // Use the mesh winding consistently across folded or split normals.
        // Mirrored imports can reverse every triangle relative to the skin.
        float orientation = 0;
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
        {
            const auto& a = m_Samples[base+mesh.Indices[i-2]];
            const auto& b = m_Samples[base+mesh.Indices[i-1]];
            const auto& c = m_Samples[base+mesh.Indices[i]];
            orientation += glm::dot(glm::cross(b.Rest-a.Rest,c.Rest-a.Rest),a.Normal+b.Normal+c.Normal);
        }
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
        {
            const auto face = glm::uvec3(mesh.Indices[i-2],mesh.Indices[i-1],mesh.Indices[i])+base;
            const auto& a = m_Samples[face.x];
            const auto& b = m_Samples[face.y];
            const auto& c = m_Samples[face.z];
            m_Rest.AddMoving(static_cast<int>(m_Faces.size()),a.Rest,b.Rest,c.Rest,
                             a.Rest,b.Rest,c.Rest,glm::cross(b.Rest-a.Rest,c.Rest-a.Rest)*(orientation < 0 ? -1.f : 1.f));
            m_Pose.AddMoving(static_cast<int>(m_Faces.size()),a.Posed,b.Posed,c.Posed,
                             a.Posed,b.Posed,c.Posed,a.Direction+b.Direction+c.Direction);
            m_Faces.push_back(face);
        }
    }

    // Project once in the neutral pose. Move the entire neighbourhood
    // of a deep fold, including coincident points on separate UV islands.
    void FitRest(std::vector<Point>& points, double clearance = .002) const
    {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        constexpr double radius = .032, deep = .012, reach = .04;
        struct Support { glm::dvec3 P, N; double Lift; };
        FastHashMap<int,std::vector<Support>> supports;
        const auto key = [](glm::ivec3 cell) { return cell.x+1024*(cell.y+1024*cell.z); };
        const auto cell = [](glm::dvec3 p) {
            return glm::ivec3(glm::clamp(glm::floor(p/reach),-511.,511.));
        };
        auto projected = points;
        for (size_t i = 0; i < points.size(); ++i)
        {
            const glm::dvec3 p(points[i]);
            glm::dvec3 n;
            double gap = 0;
            const bool nearSurface = m_Rest.Support(p,radius,n,gap);
            if (!nearSurface && (!m_Rest.Encloses(p) || !m_Rest.Support(p,2.,n,gap)))
                continue;
            const double lift = clearance-gap;
            if (lift <= 0)
                continue;
            projected[i] = Point(p+n*lift);
            if (lift > deep && (!nearSurface || m_Rest.Encloses(p)))
                supports[key(cell(p))].push_back({p,n,lift*std::min(1.,(lift-deep)/deep)});
        }
        if (!supports.empty())
            for (size_t i = 0; i < points.size(); ++i)
            {
                const glm::dvec3 p(points[i]);
                const auto center = cell(p);
                glm::dvec3 normal(0);
                double lift = 0;
                for (int x = -1; x <= 1; ++x)
                    for (int y = -1; y <= 1; ++y)
                        for (int z = -1; z <= 1; ++z)
                        {
                            const auto found = supports.find(key(center+glm::ivec3(x,y,z)));
                            if (found == supports.end())
                                continue;
                            for (const auto& support : found->second)
                            {
                                const auto d = support.P-p;
                                const double height = support.Lift*(1-glm::dot(d,d)/(reach*reach));
                                if (height <= 0)
                                    continue;
                                normal += support.N*(height*height*support.Lift);
                                lift = std::max(lift,height);
                            }
                        }
                if (glm::length(normal) <= 1.e-18f)
                    continue;
                auto candidate = p+normal*(lift/glm::length(normal));
                for (int step = 0; step < 3; ++step)
                {
                    glm::dvec3 n;
                    double gap = 0;
                    if (!m_Rest.Support(candidate,2.,n,gap))
                        break;
                    const double remaining = clearance-gap;
                    if (remaining <= .00001f)
                        break;
                    candidate += n*remaining;
                }
                projected[i] = Point(candidate);
            }
        points.swap(projected);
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

    Point FaceCorrection(Point a, Point b, Point c, float gap) const
    {
        return m_Pose.FaceCorrection(a,b,c,gap);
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
