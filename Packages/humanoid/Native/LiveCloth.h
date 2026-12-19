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

// Keep one local tangent plane per occupied cell. A dense fold or a
// collapsed joint must not cause all pairs of triangles to be tested.
class ClothContacts
{
    struct Plane
    {
        glm::vec3 Center, Normal;
        int Layer;
    };
    FastHashMap<int,Plane> m_Grid;
    FastHashMap<uint64,glm::vec3> m_Junctions;

    static int Key(glm::vec3 p)
    {
        const auto c = glm::ivec3(glm::clamp(glm::floor(p*50.f),-511.f,511.f));
        return c.x+1024*(c.y+1024*c.z);
    }

public:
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

    void Add(int layer,glm::vec3 p,glm::vec3 normal)
    {
        m_Grid.insert_or_assign(Key(p),Plane{p,normal,layer});
    }

    glm::vec3 Sweep(int layer,glm::vec3 old,glm::vec3 p,float gap) const
    {
        if (m_Grid.empty())
            return p;
        const int steps = int(std::clamp(std::ceil(glm::distance(old,p)*100.f),1.f,12.f));
        for (int i = 0; i <= steps; ++i)
        {
            auto it = m_Grid.find(Key(glm::mix(old,p,float(i)/steps)));
            if (it == m_Grid.end() || it->second.Layer == layer)
                continue;
            const auto& plane = it->second;
            const float distance = glm::dot(p-plane.Center,plane.Normal);
            if (distance < gap && glm::dot(old-plane.Center,plane.Normal) >= -.012f)
                return p+plane.Normal*std::min(gap-distance,.024f);
        }
        return p;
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
    std::vector<Edge> m_Edges;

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
        for (size_t i = 2; i < mesh.Indices.size(); i+=3)
            for (size_t j = 0; j < 3; ++j)
            {
                const auto a = mesh.Indices[i-2+j], b = mesh.Indices[i-2+(j+1)%3];
                m_Edges.push_back({a,b,glm::distance(m_Bind[a],m_Bind[b])});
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
            m_Inverse[i] = glm::inverse(glm::mat3(skin));
            m_Target[i] = Point(skin*glm::vec4(m_Bind[i],1));
        }
        if (initial)
            m_Previous = m_Current = m_Target;
        m_Start = m_Current;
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
                    d *= stiffness*(l-length)/(l*w);
                    m_Current[a] += d*m_Free[a];
                    m_Current[b] -= d*m_Free[b];
                }
        }
        ClothFoldContact folds;
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Current[i];
            auto offset = p-m_Target[i];
            const float limit = .09f*m_Free[i];
            if (glm::length(offset) > limit)
                p = m_Target[i]+glm::normalize(offset)*limit;
            p = folds.Resolve(m_Bind[i],p,gap);
            p = contacts.Sweep(id,m_Start[i],p,gap);
        }
        for (auto [a,b,length] : m_Edges)
        {
            if (length < .018f)
                continue;
            const auto p = (m_Current[a]+m_Current[b])*.5f;
            const auto correction = contacts.Sweep(id,(m_Start[a]+m_Start[b])*.5f,p,gap)-p;
            m_Current[a] += correction;
            m_Current[b] += correction;
        }
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Current[i];
            const auto offset = p-m_Target[i];
            const float reach = .024f+.075f*m_Free[i];
            if (glm::length(offset) > reach)
                p = m_Target[i]+glm::normalize(offset)*reach;
            const auto local = m_Bind[i]+m_Inverse[i]*(p-m_Target[i]);
            const auto projected = Project(local,m_Bind[i],id);
            if (projected != local)
                p += glm::inverse(m_Inverse[i])*(projected-local);
            // The belt closes over the jacket, pants and skirt. Keep
            // this stitched band on the animated waist, fading out toward
            // the loose fabric. Contact must not pry its layers apart.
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
            const auto center = (m_Current[a]+m_Current[b]+m_Current[c])/3.f;
            auto normal = glm::cross(m_Current[b]-m_Current[a],m_Current[c]-m_Current[a]);
            if (glm::dot(normal,normal) < 1.e-14f)
                continue;
            normal = glm::normalize(normal);
            if (glm::dot(normal,glm::vec3(center.x,0,center.z)) < 0)
                normal = -normal;
            contacts.Add(id,center,normal);
            contacts.Add(id,m_Current[a],normal);
            contacts.Add(id,(m_Current[b]+m_Current[c])*.5f,normal);
        }
        SurfaceNormals(mesh,out);
    }
};
}
