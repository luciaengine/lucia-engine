#pragma once

// Garment contact adapted from Humanoit (MIT), (c) 2026 Avetis Zakharyan and Humanoit contributors.
// See ../Licenses/Humanoit.txt.

#include "Assets/ModelAsset.h"
#include "LayerContact.h"
#include "JobSystem/ParallelAlgorithms.h"
#include <glm/gtc/type_ptr.hpp>
#include <span>
#include <glm/gtc/quaternion.hpp>

namespace GameEngine::Humanoid
{
// The reference frame stores rotations at float precision and applies
// them at double precision, shared by the lattice and the garment poses.
inline glm::dquat ClothRotation(const glm::dmat3& rotation)
{
    const auto trace = rotation[0][0]+rotation[1][1]+rotation[2][2];
    if (trace <= 0)
        return glm::quat(glm::quat_cast(rotation));
    const double s = .5/std::sqrt(trace+1.);
    return glm::quat(glm::dquat(.25/s,(rotation[1][2]-rotation[2][1])*s,
                               (rotation[2][0]-rotation[0][2])*s,(rotation[0][1]-rotation[1][0])*s));
}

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

struct SkinInfluence
{
    uint32 Joint = ~0u, RunnerUp = ~0u;
    float Weight = 0, Second = 0;

    static SkinInfluence At(const Mesh& mesh, size_t i)
    {
        SkinInfluence result;
        const auto accumulate = [&](const auto& joints, const auto& weights) {
            for (size_t j = 4*i; j < 4*i+4; ++j)
            {
                if (weights[j] > result.Weight)
                {
                    result.Second = result.Weight;
                    result.RunnerUp = result.Joint;
                    result.Weight = weights[j];
                    result.Joint = joints[j];
                }
                else if (weights[j] > result.Second)
                {
                    result.Second = weights[j];
                    result.RunnerUp = joints[j];
                }
            }
        };
        if (mesh.IsSkinned())
            accumulate(mesh.Joints0,mesh.Weights0);
        if (mesh.HasSkinning1())
            accumulate(mesh.Joints1,mesh.Weights1);
        return result;
    }
};

// A stable point on the skin under the garment. Binding in the rest pose
// keeps a passing hand from taking ownership of a sleeve or trouser leg.
class ClothBody
{
    using Point = glm::vec3;
    struct Sample
    {
        Point Rest, Normal, Posed, Direction;
        size_t Joint = 0;
    };
    std::vector<Sample> m_Samples;
    std::vector<glm::uvec3> m_Faces;
    LayerContact m_Rest{.025f,true}, m_Pose{.025f,true};

public:
    struct Anchor
    {
        glm::uvec3 Face{};
        Point Weights{};
        float Influence = 0;
    };

    bool Empty() const { return m_Faces.empty(); }
    size_t VertexCount() const { return m_Samples.size(); }

    // Bound outfits only read the animated samples through stable triangle
    // indices. They need no rest or posed triangle trees on subsequent frames.
    void AddSamples(const Mesh& mesh, std::span<const float> palette, std::span<const Point> contact = {})
    {
        const auto base = static_cast<uint32>(m_Samples.size());
        Append(mesh,palette,contact);
        m_Faces.reserve(m_Faces.size()+mesh.Indices.size()/3);
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
            m_Faces.push_back(glm::uvec3(mesh.Indices[i-2],mesh.Indices[i-1],mesh.Indices[i])+base);
    }

private:
    void Append(const Mesh& mesh, std::span<const float> palette, std::span<const Point> contact)
    {
        m_Samples.reserve(m_Samples.size()+mesh.Vertices.size());
        for (size_t i = 0; i < mesh.Vertices.size(); ++i)
        {
            const auto& v = mesh.Vertices[i];
            const Point p = glm::make_vec3(v.Position), n = glm::make_vec3(v.Normal);
            const auto skin = ClothSkin(mesh,i,palette);
            m_Samples.push_back({p,n,Point(skin*glm::vec4(p,1)),glm::mat3(skin)*n});
            const auto influence = SkinInfluence::At(mesh,i);
            if (influence.Weight > 0)
                m_Samples.back().Joint = influence.Joint;
            if (contact.size() == mesh.Vertices.size())
                m_Samples.back().Posed = contact[i];
        }
    }

public:
    void Clear()
    {
        m_Samples.clear();
        m_Faces.clear();
        m_Rest.Clear();
        m_Pose.Clear();
    }

    void Add(const Mesh& mesh, std::span<const float> palette, std::span<const Point> contact = {},
             bool buildRest = true)
    {
        const auto base = static_cast<uint32>(m_Samples.size());
        Append(mesh,palette,contact);
        m_Pose.ReserveAdditional(mesh.Indices.size()/3);
        if (buildRest)
            m_Rest.ReserveAdditional(mesh.Indices.size()/3);
        m_Faces.reserve(m_Faces.size()+mesh.Indices.size()/3);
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
            if (buildRest)
                m_Rest.AddMoving(static_cast<int>(m_Faces.size()),a.Rest,b.Rest,c.Rest,
                                 a.Rest,b.Rest,c.Rest,glm::cross(b.Rest-a.Rest,c.Rest-a.Rest)*(orientation < 0 ? -1.f : 1.f));
            m_Pose.AddMoving(static_cast<int>(m_Faces.size()),a.Posed,b.Posed,c.Posed,
                             a.Posed,b.Posed,c.Posed,glm::cross(b.Posed-a.Posed,c.Posed-a.Posed)*(orientation < 0 ? -1.f : 1.f));
            m_Faces.push_back(face);
        }
    }

    JobSystem::WorkStealingThreadPool* Pool = nullptr;

    template<class Query>
    void QueryPoints(size_t count, Query query) const
    {
        // The lattice fallback can enter smoothing without a prior FitPose.
        // No worker may trigger lazy construction on the shared pose.
        m_Pose.Prepare(Pool);
        JobSystem::ParallelFor(Pool,count,[&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                query(i);
        },128,{.Helpers = 7});
    }

    void PrepareSurfaces(bool binding) const
    {
        if (binding)
            m_Rest.Prepare();
        m_Pose.Prepare(Pool);
    }

    void FitRest(std::vector<Point>& points) const { Project(m_Rest,points); }
    void FitPose(std::vector<Point>& points) const { Project(m_Pose,points); }
private:
    // Project the neighborhood of a deep fold as a single patch.
    void Project(const LayerContact& surface, std::vector<Point>& points, double clearance = .002) const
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
        surface.Prepare();
        std::vector<Support> deepSupports(points.size());
        QueryPoints(points.size(),[&](size_t i) {
            const glm::dvec3 p(points[i]);
            glm::dvec3 n;
            double gap = 0;
            const bool nearSurface = surface.Support(p,radius,n,gap);
            if (!nearSurface && (!surface.Encloses(p) || !surface.Support(p,2.,n,gap)))
                return;
            const double lift = clearance-gap;
            if (lift <= 0)
                return;
            projected[i] = Point(p+n*lift);
            if (lift > deep && (!nearSurface || surface.Encloses(p)))
                deepSupports[i] = {p,n,lift*std::min(1.,(lift-deep)/deep)};
        });
        // Preserve the serial accumulation order across worker counts.
        for (const auto& support : deepSupports)
            if (support.Lift > 0)
                supports[key(cell(support.P))].push_back(support);
        // A deep support affects only its own cell and 26 neighbors.
        // Index those cells once per support bucket in the same x,y,z
        // order as a per-vertex search to preserve accumulation ties.
        FastHashMap<int,std::vector<std::span<const Support>>> neighborhoods;
        if (!supports.empty())
            for (int x = -1; x <= 1; ++x)
                for (int y = -1; y <= 1; ++y)
                    for (int z = -1; z <= 1; ++z)
                        for (const auto& [source,bucket] : supports)
                            neighborhoods[source-key({x,y,z})].emplace_back(bucket);
        const auto& grid = neighborhoods;
        if (!grid.empty())
            QueryPoints(points.size(),[&](size_t i) {
                const glm::dvec3 p(points[i]);
                const auto found = grid.find(key(cell(p)));
                if (found == grid.end())
                    return;
                glm::dvec3 normal(0);
                double lift = 0;
                for (const auto bucket : found->second)
                    for (const auto& support : bucket)
                    {
                        const auto d = support.P-p;
                        const double height = support.Lift*(1-glm::dot(d,d)/(reach*reach));
                        if (height <= 0)
                            continue;
                        normal += support.N*(height*height*support.Lift);
                        lift = std::max(lift,height);
                    }
                if (glm::length(normal) == 0.)
                    return;
                auto candidate = p+normal*(lift/glm::length(normal));
                for (int step = 0; step < 3; ++step)
                {
                    glm::dvec3 n;
                    double gap = 0;
                    if (!surface.Support(candidate,2.,n,gap))
                        break;
                    const double remaining = clearance-gap;
                    if (remaining <= .00001f)
                        break;
                    candidate += n*remaining;
                }
                projected[i] = Point(candidate);
            });
        points.swap(projected);
    }

public:
    // A shared 22 mm lattice follows the skin and rotates each offset
    // with its dominant joint. Coincident trim and cloth move together.
    class Lattice
    {
        struct Corner
        {
            LayerContact::Binding Contact;
            Point Position;
        };
        struct Influence { size_t Index; float Weight; };
        std::vector<Corner> m_Corners;
        std::vector<Influence> m_Weights;

    public:
        void Bind(const ClothBody& body, std::span<const Point> points)
        {
            constexpr double stride = .022;
            FastHashMap<uint64,size_t> indices;
            for (const auto& point : points)
            {
                if (!glm::all(glm::lessThan(glm::abs(point),Point(100.f))))
                    return;
                const glm::dvec3 p = glm::dvec3(point)/stride;
                const auto low = glm::floor(p);
                for (int j = 0; j < 8; ++j)
                {
                    const glm::dvec3 cell = low+glm::dvec3(j&1,(j>>1)&1,j>>2);
                    const auto k = glm::uvec3(cell+8192.);
                    const uint64 key = uint64(k.x) | (uint64(k.y)<<16) | (uint64(k.z)<<32);
                    const auto [it,added] = indices.try_emplace(key,m_Corners.size());
                    if (added)
                    {
                        glm::dvec3 normal;
                        double gap;
                        LayerContact::Binding hit;
                        if (!body.m_Rest.Support(cell*stride,2.,normal,gap,&hit))
                            return;
                        m_Corners.push_back({hit,{}});
                    }
                    const auto w = 1.-glm::abs(p-cell);
                    m_Weights.push_back({it->second,float(w.x*w.y*w.z)});
                }
            }
        }

        bool Follow(const ClothBody& body, std::span<const float> palette, std::vector<Point>& points)
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if (m_Weights.size() != points.size()*8)
                return false;
            for (auto& corner : m_Corners)
            {
                const auto& [index,w,offset] = corner.Contact;
                if (size_t(index) >= body.m_Faces.size())
                    return false;
                const auto face = body.m_Faces[index];
                const auto& a = body.m_Samples[face.x];
                const auto& b = body.m_Samples[face.y];
                const auto& c = body.m_Samples[face.z];
                const size_t at = 16*(w.x > w.y && w.x > w.z ? a : w.y > w.z ? b : c).Joint;
                const auto rotation = at+16 <= palette.size() ?
                    glm::dmat3(glm::make_mat4(palette.data()+at)) : glm::dmat3(1);
                const auto delta = Point(ClothRotation(rotation)*offset);
                corner.Position = Point(glm::dvec3(delta)+(w.x*glm::dvec3(a.Posed)+w.y*glm::dvec3(b.Posed)+w.z*glm::dvec3(c.Posed)));
            }
            for (size_t i = 0; i < points.size(); ++i)
            {
                glm::dvec3 p(0);
                for (size_t j = 8*i; j < 8*i+8; ++j)
                    p += double(m_Weights[j].Weight)*glm::dvec3(m_Corners[m_Weights[j].Index].Position);
                points[i] = Point(p);
            }
            return true;
        }
    };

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

    Point FaceCorrection(Point a, Point b, Point c, float gap, LayerContact::Candidates* cache = nullptr) const
    {
        return m_Pose.FaceCorrection(a,b,c,gap,cache);
    }

    // Compress the lining where another limb approaches from outside.
    // Keep a minimum gap on the supporting side.
    Point Compress(Point p, Point normal) const
    {
        constexpr float reach = .010f;
        Point q, other;
        if (glm::length(normal) < .9f || m_Pose.Nearest(p+reach*normal,reach,q,&other) < 0 ||
            glm::dot(normal,other) > -.6f)
            return p;
        const float pressure = glm::clamp(reach-glm::dot(q-p,normal),0.f,reach);
        return Correct(p-normal*pressure,.0015f);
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
