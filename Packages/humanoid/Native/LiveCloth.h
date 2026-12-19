#pragma once

#include "LayerContact.h"
#include "Assets/ModelAsset.h"
#include <glm/gtc/type_ptr.hpp>
#include <span>

namespace GameEngine::Humanoid
{
inline void SurfaceNormals(const Mesh& mesh,Vector<Vertex>& out)
{
    std::vector<glm::vec3> sum(out.size(),glm::vec3(0));
    for (size_t i = 2; i < mesh.Indices.size(); i+=3)
    {
        const auto a = mesh.Indices[i-2], b = mesh.Indices[i-1], c = mesh.Indices[i];
        const auto p = glm::make_vec3(out[a].Position);
        auto n = glm::cross(glm::make_vec3(out[b].Position)-p,glm::make_vec3(out[c].Position)-p);
        if (glm::dot(n,glm::make_vec3(mesh.Vertices[a].Normal)) < 0)
            n = -n;
        for (auto v : {a,b,c})
            sum[v] += n;
    }
    for (size_t i = 0; i < sum.size(); ++i)
        if (glm::dot(sum[i],sum[i]) > 1.e-18f)
        {
            const auto normal = glm::normalize(sum[i]);
            std::copy_n(glm::value_ptr(normal),3,out[i].Normal);
        }
}

class ClothContacts : public LayerContact
{
    FastHashMap<uint64,glm::vec3> m_Junctions;

public:
    ClothContacts() : LayerContact(.006f) {}

    // A cut has duplicate vertices at triangle, UV and panel boundaries.
    // Share their posed location across the whole outfit for this step.
    glm::vec3 Weld(glm::vec3 bind,glm::vec3 posed)
    {
        if (!glm::all(glm::lessThan(glm::abs(bind),glm::vec3(10.f))))
            return posed;
        const auto key = glm::ivec3(glm::round(bind*100000.f))+1048576;
        const uint64 packed = uint64(key.x) | (uint64(key.y)<<21) | (uint64(key.z)<<42);
        return m_Junctions.try_emplace(packed,posed).first->second;
    }

};

// Triangle garments have arbitrary connectivity. Simulate in posed model
// space and return the displacement through the inverse blended skin so
// the normal render pass can skin the character once.
class LiveCloth
{
    using Point = glm::vec3;
    std::vector<Point> m_Current, m_Previous, m_Target, m_Bind, m_Start;
    std::vector<glm::mat3> m_Inverse;
    std::vector<float> m_Free;
    struct Edge { uint32 A, B; float Length; };
    std::vector<Edge> m_Edges, m_ContactEdges;

    void Init(const Mesh& mesh)
    {
        const size_t n = mesh.Vertices.size();
        m_Target.resize(n);
        m_Inverse.resize(n);
        m_Free.resize(n);
        float top = -1.e6f, low = 1.e6f;
        for (const auto& v : mesh.Vertices)
        {
            const auto p = glm::make_vec3(v.Position);
            m_Bind.push_back(p);
            top = std::max(top,p.y);
            low = std::min(low,p.y);
        }
        for (size_t i = 0; i < n; ++i)
            m_Free[i] = glm::smoothstep(.04f,.42f,(top-m_Bind[i].y)/std::max(top-low,.00001f));
        FastHashMap<uint64,bool> seen;
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
            for (size_t j = 0; j < 3; ++j)
            {
                const auto a = mesh.Indices[i-2+j], b = mesh.Indices[i-2+(j+1)%3];
                const float length = glm::distance(m_Bind[a],m_Bind[b]);
                m_Edges.push_back({a,b,length});
                const uint64 key = (uint64(std::min(a,b))<<32) | std::max(a,b);
                if (length >= .018f && seen.try_emplace(key,true).second)
                    m_ContactEdges.push_back({a,b,length});
            }
    }

    // Starter body volumes in the local bind frame of the attached limb.
    static Point Project(Point p,Point rest,int id)
    {
        auto body = [&](Point center,Point radius) {
            const auto delta = (p-center)/radius;
            const auto d = glm::length(delta);
            // Closed sleeve caps and hidden lining can begin inside a
            // proxy. Preserve the authored clearance on those vertices.
            const float shell = std::min(1.f,glm::length((rest-center)/radius));
            if (d < shell && d > .00001f)
                p = center+radius*delta*(shell/d);
        };
        if (std::abs(rest.x) > .235f && rest.y > 1.12f)
            body({std::copysign(.46f,rest.x),1.27f,0},{.265f,.064f,.067f});
        else
        {
            body({0,1.14f,0},{.205f,.26f,.13f});
            body({0,.84f,0},{.183f,.151f,.128f});
            body({0,1.38f,0},{.084f,.12f,.088f});
            if (id == 3 || id == 4)
                for (float x : {-.11f,.11f})
                {
                    body({x,.65f,0},{.082f,.228f,.087f});
                    body({x,.29f,0},{.061f,.19f,.069f});
                }
        }
        return p;
    }

public:
    void Step(const Mesh& mesh,std::span<const float> palette,float dt,Point wind,float stiffness,
              float damping,int id,ClothContacts& contacts,Vector<Vertex>& out)
    {
        if (m_Bind.size() != mesh.Vertices.size())
        {
            *this = {};
            Init(mesh);
        }
        const auto n = m_Bind.size();
        out = mesh.Vertices;
        dt = std::clamp(dt,0.f,.033333f);
        const bool initial = m_Current.empty();
        // Sleeves and trouser legs wrap moving limbs. Carry both Verlet
        // samples into the new joint frame, keeping only relative velocity.
        const bool fitted = mesh.IsSkinned() && (id == 1 || id == 3);
        if (!initial)
            m_Start = m_Current;
        for (size_t i = 0; i < n; ++i)
        {
            glm::mat4 skin(0);
            if (mesh.IsSkinned())
                for (size_t k = 4*i; k < 4*i+4; ++k)
                {
                    const size_t at = size_t(mesh.Joints0[k])*16;
                    if (at+16 <= palette.size() && mesh.Weights0[k] > 0)
                        skin += glm::make_mat4(palette.data()+at)*mesh.Weights0[k];
                }
            const float determinant = glm::determinant(glm::mat3(skin));
            if (!(std::abs(determinant) > .001f))
                skin = glm::mat4(1);
            const Point target(skin*glm::vec4(m_Bind[i],1));
            if (fitted && !initial)
            {
                const auto transport = glm::mat3(skin)*m_Inverse[i];
                m_Current[i] = target+transport*(m_Current[i]-m_Target[i]);
                m_Previous[i] = target+transport*(m_Previous[i]-m_Target[i]);
            }
            m_Inverse[i] = glm::inverse(glm::mat3(skin));
            m_Target[i] = target;
        }
        if (initial)
            m_Start = m_Previous = m_Current = m_Target;
        const int steps = std::clamp(int(std::ceil(dt*90)),1,3);
        const float h = dt/steps;
        const auto load = glm::clamp(wind,Point(-24),Point(24))*1.6f+Point(0,-9.81f,0);
        constexpr float gap = .0035f;
        for (int step = 0; step < steps; ++step)
        {
            for (size_t i = 0; i < n; ++i)
            {
                const auto p = m_Current[i];
                auto q = p+(p-m_Previous[i])*damping+load*h*h;
                m_Previous[i] = p;
                m_Current[i] = glm::mix(m_Target[i],q,m_Free[i]*(1.f-.12f*stiffness));
            }
            for (int iteration = 0; iteration < 4; ++iteration)
                for (auto [a,b,length] : m_Edges)
                {
                    auto d = m_Current[b]-m_Current[a];
                    float l = glm::length(d), w = m_Free[a]+m_Free[b];
                    if (l < .000001f || w < .00001f)
                        continue;
                    // Do not straighten a bent knee by forcing the posed
                    // surface back to its unbent edge lengths.
                    const float rest = fitted ? glm::distance(m_Target[a],m_Target[b]) : length;
                    d *= stiffness*(l-rest)/(l*w);
                    m_Current[a] += d*m_Free[a];
                    m_Current[b] -= d*m_Free[b];
                }
        }
        ClothFoldContact folds;
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Current[i];
            auto offset = p-m_Target[i];
            const float limit = (fitted ? gap*(1.f+3.f*(1.f-stiffness)) : .09f)*m_Free[i];
            if (glm::length(offset) > limit)
                p = m_Target[i]+glm::normalize(offset)*limit;
            p = folds.Resolve(m_Bind[i],p,gap);
            p = initial && !fitted ? contacts.Resolve(id,p,gap) : contacts.Sweep(id,m_Start[i],p,gap);
        }
        for (auto [a,b,length] : m_ContactEdges)
        {
            if (length > .06f)
                contacts.SweepEdge(id,m_Start[a],m_Start[b],m_Current[a],m_Current[b],gap);
            else
            {
                const auto p = (m_Current[a]+m_Current[b])*.5f;
                const auto d = contacts.Sweep(id,(m_Start[a]+m_Start[b])*.5f,p,gap)-p;
                m_Current[a] += d;
                m_Current[b] += d;
            }
        }
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Current[i];
            const auto offset = p-m_Target[i];
            const float reach = fitted ? gap*(2.f+3.f*(1.f-stiffness)) : .024f+.075f*m_Free[i];
            const bool limited = glm::length(offset) > reach;
            if (limited)
                p = m_Target[i]+glm::normalize(offset)*reach;
            const auto local = m_Bind[i]+m_Inverse[i]*(p-m_Target[i]);
            // The authored skin is the contact surface for a fitted
            // garment. Starter ellipsoids do not follow imported limbs.
            const auto projected = fitted ? local : Project(local,m_Bind[i],id);
            if (projected != local)
                p += glm::inverse(m_Inverse[i])*(projected-local);
            // A fast inner surface can move farther than the tether permits.
            // Recheck the constrained path and cancel the correction velocity.
            if (!initial && !fitted && (limited || projected != local))
            {
                const auto safe = contacts.Sweep(id,m_Start[i],p,gap);
                if (safe != p)
                    m_Previous[i] = p = safe;
            }
            // The belt closes over the jacket, pants and skirt. Keep
            // this stitched band on the animated waist, fading out toward
            // the loose fabric. Contact must not pry its layers apart.
            if (fitted && limited)
                m_Previous[i] = p;
            if (id > 0)
            {
                const float distance = std::abs(m_Bind[i].y-.905f);
                const float free = id == 2 ? 0.f : glm::smoothstep(.035f,.105f,distance);
                p = glm::mix(m_Target[i],p,free);
            }
            p = contacts.Weld(m_Bind[i],p);
            const auto joined = m_Bind[i]+m_Inverse[i]*(p-m_Target[i]);
            std::copy_n(glm::value_ptr(joined),3,out[i].Position);
        }
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
        {
            const auto a = mesh.Indices[i-2], b = mesh.Indices[i-1], c = mesh.Indices[i];
            contacts.AddMoving(id,m_Current[a],m_Current[b],m_Current[c],m_Start[a],m_Start[b],m_Start[c]);
        }
        SurfaceNormals(mesh,out);
    }
};
}
