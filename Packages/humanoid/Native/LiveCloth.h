#pragma once

// Drape reprojection and contact sliding adapted from Humanoit tailored.js
// and scripts/cloth-bake/pullover.py (MIT), (c) 2026 Avetis Zakharyan and
// Humanoit contributors. See ../Licenses/Humanoit.txt.
#include "ClothBody.h"
#include "ContactRelief.h"
#include "Assets/ModelAsset.h"
#include <glm/gtc/type_ptr.hpp>
#include <span>
#include <bit>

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
    ClothBody Body;
    ClothFolds Folds;
    ContactRelief Relief;
    int Layer = 0;
    bool FittedPlayback = false;

    // The swept BVH uses radial normals for starter volumes. On a moving
    // arm or leg the outward side instead comes from the attached skin.
    glm::vec3 Separate(glm::vec3 p, float gap) const
    {
        glm::vec3 q, inner;
        if (Nearest(p,.016f,q,&inner) < 0)
            return p;
        const auto d = p-q;
        const float side = glm::dot(d,inner);
        const float distance = glm::length(d);
        if (side > 0 && distance > .0001f)
            return p+d*(std::max(0.f,gap-distance)/distance);
        return p+inner*std::min(gap-side,.015f);
    }
    ClothContacts() : LayerContact(.006f) {}

    // Keep storage across frames, never the contacts or fitted pose.
    void BeginFrame(JobSystem::WorkStealingThreadPool* pool, bool playback)
    {
        Clear();
        m_Junctions.clear();
        Body.Clear();
        Body.Pool = pool;
        Folds = {};
        Relief = {};
        Layer = 0;
        FittedPlayback = playback;
    }

    static uint64 SeamKey(glm::vec3 bind)
    {
        const auto key = glm::ivec3(glm::round(bind*100000.f))+1048576;
        return uint64(key.x) | (uint64(key.y)<<21) | (uint64(key.z)<<42);
    }

    // A cut has duplicate vertices at triangle, UV and panel boundaries.
    // Share their posed location across the whole outfit for this step.
    glm::vec3 Weld(glm::vec3 bind,glm::vec3 posed)
    {
        if (!glm::all(glm::lessThan(glm::abs(bind),glm::vec3(10.f))))
            return posed;
        return m_Junctions.try_emplace(SeamKey(bind),posed).first->second;
    }

};

// Triangle garments have arbitrary connectivity. Simulate in posed model
// space and return the displacement through the inverse blended skin so
// the normal render pass can skin the character once.
class LiveCloth
{
    using Point = glm::vec3;
    std::vector<Point> m_Current, m_Previous, m_Target, m_Skinned, m_Unsmoothed, m_Resolved, m_FittedRest, m_Bind, m_Start;
    std::vector<glm::mat3> m_Inverse;
    std::vector<float> m_Free, m_Count;
    std::vector<Point> m_Delta, m_FaceDelta;
    // Sparse passes must still process triangles in index order: adjacent
    // faces share corrections and the layer line search is sequential.
    std::vector<std::vector<uint32>> m_Incident;
    std::vector<uint64> m_FacesToCheck;
    std::vector<unsigned char> m_Touched;
    std::vector<uint32> m_Changed, m_ActiveFaces;
    std::vector<LayerContact::Candidates> m_BodyFaces, m_LayerFaces;

    void MarkFaces(uint32 vertex)
    {
        for (auto face : m_Incident[vertex])
            m_FacesToCheck[face/64] |= uint64(1) << (face%64);
    }

    template<class Visitor>
    void VisitMarked(Visitor visit)
    {
        for (size_t i = 0; i < m_FacesToCheck.size(); ++i)
        {
            auto bits = m_FacesToCheck[i];
            m_FacesToCheck[i] = 0;
            while (bits)
            {
                visit(64*i + std::countr_zero(bits));
                bits &= bits-1;
            }
        }
    }
    std::vector<ClothBody::Anchor> m_Anchors;
    bool m_Playback = false;
    size_t m_BodyVertices = 0;
    struct Edge { uint32 A, B; float Length; };
    std::vector<Edge> m_Edges, m_ContactEdges;
    std::vector<uint32> m_ConstraintOrder;

    // Preserve each vertex's original sequence of writes. Edges at the
    // same depth are independent, breaking long chains of adjacent loads.
    void OrderConstraints()
    {
        std::vector<size_t> depth(m_Free.size());
        std::vector<size_t> offsets;
        m_ConstraintOrder.resize(m_Edges.size());
        for (size_t i = 0; i < m_Edges.size(); ++i)
        {
            const auto& edge = m_Edges[i];
            const auto level = std::max(depth[edge.A],depth[edge.B]);
            depth[edge.A] = depth[edge.B] = level+1;
            if (level == offsets.size())
                offsets.push_back(0);
            ++offsets[level];
            m_ConstraintOrder[i] = static_cast<uint32>(level);
        }
        for (size_t i = 1; i < offsets.size(); ++i)
            offsets[i] += offsets[i-1];
        std::vector<uint32> order(m_Edges.size());
        for (size_t i = m_Edges.size(); i > 0; --i)
            order[--offsets[m_ConstraintOrder[i-1]]] = static_cast<uint32>(i-1);
        m_ConstraintOrder.swap(order);
    }

    std::vector<std::pair<size_t,size_t>> m_Seams;
    ClothBody::Lattice m_Lattice;

    void Init(const Mesh& mesh)
    {
        const size_t n = mesh.Vertices.size();
        m_Target.resize(n);
        m_Unsmoothed.resize(n);
        m_Skinned.resize(n);
        m_Inverse.resize(n);
        m_Free.resize(n);
        m_Count.resize(n);
        m_Delta.resize(n);
        FastHashMap<uint64,size_t> first;
        for (size_t i = 0; i < n; ++i)
        {
            const auto v = glm::make_vec3(mesh.Vertices[i].Position);
            if (!glm::all(glm::lessThan(glm::abs(v),Point(10.f))))
                continue;
            const auto [it,added] = first.try_emplace(ClothContacts::SeamKey(v),i);
            if (!added)
                m_Seams.emplace_back(it->second,i);
        }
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
                m_Count[a]++;
                m_Count[b]++;
                const uint64 key = (uint64(std::min(a,b))<<32) | std::max(a,b);
                if (length >= .018f && seen.try_emplace(key,true).second)
                    m_ContactEdges.push_back({a,b,length});
            }
    }

    // Diffuse displacement, not positions, so cuffs and sewn details keep
    // their shape even where neighbouring samples chose different triangles.
    void SmoothFit(const ClothBody& body)
    {
        for (int pass = 0; pass < 5; ++pass)
        {
            if (pass == 3)
                body.QueryPoints(m_Target.size(),[&](size_t i) {
                    m_Target[i] = body.Correct(m_Target[i],.006f);
                });
            std::fill(m_Delta.begin(),m_Delta.end(),Point(0));
            for (const auto& edge : m_Edges)
            {
                const auto a = edge.A, b = edge.B;
                m_Delta[a] += m_Target[b]-m_Skinned[b];
                m_Delta[b] += m_Target[a]-m_Skinned[a];
            }
            for (size_t i = 0; i < m_Target.size(); ++i)
                if (m_Count[i] > 0)
                    m_Target[i] = glm::mix(m_Target[i],m_Skinned[i]+m_Delta[i]/m_Count[i],.67f);
        }
    }

    // Keep the projection out of the velocity history. A passing limb can
    // pinch the fabric for one frame without imparting a kick on release.
    void ClearFaces(const Mesh& mesh, const ClothContacts& contacts)
    {
        if (m_Incident.empty())
        {
            m_Touched.resize(m_Resolved.size());
            m_Incident.resize(m_Resolved.size());
            m_FacesToCheck.resize((mesh.Indices.size()/3+63)/64);
            for (size_t i = 0; i < mesh.Indices.size()/3*3; ++i)
                m_Incident[mesh.Indices[i]].push_back(static_cast<uint32>(i/3));
        }
        std::fill(m_FacesToCheck.begin(),m_FacesToCheck.end(),0);
        std::fill(m_Delta.begin(),m_Delta.end(),Point(0));
        m_FaceDelta.resize(mesh.Indices.size()/3);
        for (auto [a,b] : m_Seams)
            m_Resolved[b] = m_Resolved[a];
        const bool slide = contacts.Layer > 0;
        m_BodyFaces.resize(m_FaceDelta.size());
        for (auto& entry : m_BodyFaces)
            entry.Valid = false;
        if (slide)
        {
            m_LayerFaces.resize(m_FaceDelta.size());
            for (auto& entry : m_LayerFaces)
                entry.Valid = false;
        }
        for (int pass = 0; pass < (slide ? 64 : 20); ++pass)
        {
            m_Changed.clear();
            const auto touch = [&](uint32 v) {
                if (!m_Touched[v])
                {
                    m_Touched[v] = 1;
                    m_Unsmoothed[v] = Point(0);
                    m_Changed.push_back(v);
                }
            };
            const auto resolve = [&](size_t face) {
                const size_t t = face*3+2;
                const auto a = mesh.Indices[t-2], b = mesh.Indices[t-1], c = mesh.Indices[t];
                auto d = contacts.Body.FaceCorrection(m_Resolved[a],m_Resolved[b],m_Resolved[c],.001f,
                                                      pass ? &m_BodyFaces[face] : nullptr);
                const bool onBody = d != Point(0);
                if (!onBody && contacts.Layer > 0)
                    d = contacts.FaceCorrection(m_Resolved[a],m_Resolved[b],m_Resolved[c],.001f,
                                                pass ? &m_LayerFaces[face] : nullptr);
                if (d == Point(0))
                    return Point(0);
                const auto normal = contacts.Body.Outward(m_Anchors[a])+contacts.Body.Outward(m_Anchors[b])+
                                    contacts.Body.Outward(m_Anchors[c]);
                // In a knee fold the opposite face can point into the leg.
                // Keep the inner layer on its original side of the skin.
                if (onBody && glm::dot(d,normal) < glm::length(d))
                {
                    if (glm::length(normal) < .25f)
                        return Point(0);
                    if (slide)
                    {
                        // Remove the inward component at a loaded contact.
                        // Small steps let a fold turn along its supporting skin.
                        const auto outward = glm::normalize(normal);
                        d -= outward*std::min(0.f,glm::dot(outward,d));
                        const float length = glm::length(d);
                        if (length < 1.e-8f)
                            return Point(0);
                        d *= std::min(1.f,.0007f/length);
                    }
                    else
                        d = glm::normalize(normal)*.003f;
                }
                return d;
            };
            // Share only the independent contact tests. Collect in mesh
            // order so tied corrections and the layer line search agree
            // with a single-threaded solve.
            m_ActiveFaces.clear();
            if (pass)
                VisitMarked([&](size_t face) { m_ActiveFaces.push_back(static_cast<uint32>(face)); });
            const auto count = pass ? m_ActiveFaces.size() : m_FaceDelta.size();
            const auto faceAt = [&](size_t i) { return pass ? size_t(m_ActiveFaces[i]) : i; };
            JobSystem::ParallelFor(contacts.Body.Pool,count,[&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                {
                    const auto face = faceAt(i);
                    m_FaceDelta[face] = resolve(face);
                }
            },32,{.Helpers = 6});
            for (size_t i = 0; i < count; ++i)
            {
                const auto face = faceAt(i);
                const auto d = m_FaceDelta[face];
                if (d == Point(0))
                    continue;
                const size_t t = face*3;
                const auto a = mesh.Indices[t], b = mesh.Indices[t+1], c = mesh.Indices[t+2];
                for (auto v : {a,b,c})
                {
                    touch(v);
                    if (glm::dot(d,d) > glm::dot(m_Delta[v],m_Delta[v]))
                        m_Delta[v] = d;
                }
            }
            if (m_Changed.empty())
                return;

            // Diffusion reaches one edge beyond each corrected vertex.
            // Every omitted edge would add zero to both endpoints.
            for (auto v : m_Changed)
                MarkFaces(v);
            VisitMarked([&](size_t face) {
                for (size_t i = 3*face; i < 3*face+3; ++i)
                {
                    const auto& edge = m_Edges[i];
                    touch(edge.A);
                    touch(edge.B);
                    m_Unsmoothed[edge.A] += m_Delta[edge.B];
                    m_Unsmoothed[edge.B] += m_Delta[edge.A];
                }
            });
            for (auto i : m_Changed)
            {
                m_Delta[i] = glm::mix(m_Delta[i],m_Unsmoothed[i]/std::max(1.f,m_Count[i]),.5f);
                if (slide && m_Delta[i] != Point(0))
                    MarkFaces(i);
            }
            if (slide)
                VisitMarked([&](size_t face) {
                    const size_t t = face*3;
                    const auto a = mesh.Indices[t], b = mesh.Indices[t+1], c = mesh.Indices[t+2];
                    if (m_Delta[a] == Point(0) && m_Delta[b] == Point(0) && m_Delta[c] == Point(0))
                        return;
                    // Take the largest safe fraction of the correction so a
                    // tight outer layer can still move away from the skin.
                    for (int step = 0; step < 5; ++step)
                    {
                        if (contacts.FaceCorrection(m_Resolved[a]+m_Delta[a],m_Resolved[b]+m_Delta[b],
                                                    m_Resolved[c]+m_Delta[c],.001f,&m_LayerFaces[face]) == Point(0))
                            break;
                        if (!step && contacts.FaceCorrection(m_Resolved[a],m_Resolved[b],m_Resolved[c],.001f,&m_LayerFaces[face]) != Point(0))
                            break;
                        for (auto v : {a,b,c})
                            m_Delta[v] *= step == 4 ? 0.f : .5f;
                    }
                });
            for (auto [a,b] : m_Seams)
                if (glm::dot(m_Delta[b],m_Delta[b]) > glm::dot(m_Delta[a],m_Delta[a]))
                {
                    touch(static_cast<uint32>(a));
                    m_Delta[a] = m_Delta[b];
                }
            for (auto [a,b] : m_Seams)
                if (m_Touched[a])
                {
                    touch(static_cast<uint32>(b));
                    m_Delta[b] = m_Delta[a];
                }
            for (auto i : m_Changed)
            {
                if (m_Delta[i] != Point(0))
                {
                    m_Resolved[i] += m_Delta[i];
                    MarkFaces(i);
                }
                m_Delta[i] = Point(0);
                m_Touched[i] = 0;
            }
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
    bool Bound(size_t vertices, size_t bodyVertices) const
    {
        return Attached(vertices,bodyVertices,true);
    }

    bool Attached(size_t vertices, size_t bodyVertices, bool playback) const
    {
        return m_Playback == playback && !m_Anchors.empty() && m_Anchors.size() == vertices && m_BodyVertices == bodyVertices;
    }

    void Step(const Mesh& mesh,std::span<const float> palette,float dt,Point wind,float stiffness,
              float damping,int id,ClothContacts& contacts,Vector<Vertex>& out)
    {
        const bool initial = Prepare(mesh,palette,dt,wind,stiffness,damping,id,contacts.Layer,contacts,out);
        Finish(mesh,stiffness,id,initial,contacts,out);
    }

    // Attachment and integration read the body but no other garment.
    bool Prepare(const Mesh& mesh, std::span<const float> palette, float dt, Point wind,
                 float stiffness, float damping, int id, int layer,
                 const ClothContacts& contacts, Vector<Vertex>& out)
    {
        if (m_Playback != contacts.FittedPlayback || m_Bind.size() != mesh.Vertices.size() ||
            m_BodyVertices != contacts.Body.VertexCount())
        {
            *this = {};
            m_BodyVertices = contacts.Body.VertexCount();
            m_Playback = contacts.FittedPlayback;
            Init(mesh);
            OrderConstraints();
        }
        const auto n = m_Bind.size();
        out = mesh.Vertices;
        dt = std::clamp(dt,0.f,.033333f);
        const bool initial = m_Current.empty();
        // Carry both Verlet samples into the new joint frame, keeping relative velocity.
        const bool conform = mesh.IsSkinned() && !contacts.Body.Empty();
        const bool fitted = conform || (mesh.IsSkinned() && (id == 1 || id == 3));
        if (conform && m_Anchors.empty())
        {
            // Preserve a stitch's original attachment on shallow projections.
            // Only a displaced fold can change the support across a crease.
            m_Lattice.Bind(contacts.Body,m_Bind);
            m_FittedRest = m_Bind;
            contacts.Body.FitRest(m_FittedRest);
            for (size_t i = 0; i < n; ++i)
            {
                const auto p = glm::distance(m_Bind[i],m_FittedRest[i]) > .012f ? m_FittedRest[i] : m_Bind[i];
                m_Anchors.push_back(contacts.Body.Bind(p));
            }
        }
        const bool bound = conform && m_Lattice.Follow(contacts.Body,palette,m_Unsmoothed);
        if (bound)
        {
            contacts.Body.QueryPoints(n,[&](size_t i) {
                m_Unsmoothed[i] = contacts.Folds.Apply(mesh,i,id,m_Bind[i],m_Unsmoothed[i]);
            });
            if (!m_Playback)
                contacts.Body.FitPose(m_Unsmoothed);
        }
        if (!initial)
            m_Start = m_Current;
        contacts.Body.QueryPoints(n,[&](size_t i) {
            const auto skin = ClothSkin(mesh,i,palette);
            Point target(skin*glm::vec4(m_Bind[i],1));
            m_Skinned[i] = target;
            if (conform)
            {
                const Point fittedTarget = bound ? m_Unsmoothed[i] :
                    contacts.Folds.Apply(mesh,i,id,m_Bind[i],Point(skin*glm::vec4(m_FittedRest[i],1)));
                target = contacts.Body.Fit(m_Anchors[i],m_Bind[i],fittedTarget,.006f+.009f*layer);
            }
            if (fitted && !initial)
            {
                const auto transport = glm::mat3(skin)*m_Inverse[i];
                m_Current[i] = target+transport*(m_Current[i]-m_Target[i]);
                m_Previous[i] = target+transport*(m_Previous[i]-m_Target[i]);
            }
            m_Inverse[i] = glm::inverse(glm::mat3(skin));
            m_Target[i] = target;
        });
        if (conform && !m_Playback)
        {
            m_Unsmoothed = m_Target;
            SmoothFit(contacts.Body);
            // Smoothing displaces the projected cut. Restore the fabric
            // clearance before transporting both samples to the new target.
            contacts.Body.FitPose(m_Target);
            if (!initial)
                for (size_t i = 0; i < n; ++i)
                {
                    m_Current[i] += m_Target[i]-m_Unsmoothed[i];
                    m_Previous[i] += m_Target[i]-m_Unsmoothed[i];
                }
        }
        if (initial)
            m_Start = m_Previous = m_Current = m_Target;
        const int steps = std::clamp(int(std::ceil(dt*90)),1,3);
        const float h = dt/steps;
        const auto load = glm::clamp(wind,Point(-24),Point(24))*1.6f+Point(0,-9.81f,0);
        // The fitted target is fixed across all constraint iterations.
        // Keep the original edge lengths for unbound simulation.
        if (fitted && !m_Playback)
            for (auto& edge : m_Edges)
                edge.Length = glm::distance(m_Target[edge.A],m_Target[edge.B]);
        for (int step = 0; step < steps; ++step)
        {
            for (size_t i = 0; i < n; ++i)
            {
                const auto p = m_Current[i];
                auto q = p+(p-m_Previous[i])*damping+load*h*h;
                m_Previous[i] = p;
                m_Current[i] = glm::mix(m_Target[i],q,m_Free[i]*(1.f-.12f*stiffness));
            }
            for (int iteration = 0; iteration < (m_Playback ? 1 : 4); ++iteration)
                for (auto index : m_ConstraintOrder)
                {
                    const auto [a,b,length] = m_Edges[index];
                    auto d = m_Current[b]-m_Current[a];
                    float l = glm::length(d), w = m_Free[a]+m_Free[b];
                    if (l < .000001f || w < .00001f)
                        continue;
                    // Do not straighten a bent knee by forcing the posed
                    // surface back to its unbent edge lengths.
                    const float rest = fitted && m_Playback ? glm::distance(m_Target[a],m_Target[b]) : length;
                    d *= stiffness*(l-rest)/(l*w);
                    m_Current[a] += d*m_Free[a];
                    m_Current[b] -= d*m_Free[b];
                }
        }
        if (conform && m_Playback)
            return initial;
        constexpr float gap = .0035f;
        ClothFoldContact folds;
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Current[i];
            auto offset = p-m_Target[i];
            const float limit = (fitted ? gap*(1.f+3.f*(1.f-stiffness)) : .09f)*m_Free[i];
            if (glm::length(offset) > limit)
                p = m_Target[i]+glm::normalize(offset)*limit;
            p = folds.Resolve(m_Bind[i],p,gap);
        }
        return initial;
    }

    // Resolve against inner garments in layer order, then publish the
    // welded surface for the next garment.
    void Finish(const Mesh& mesh, float stiffness, int id, bool initial,
                ClothContacts& contacts, Vector<Vertex>& out, bool publish = true)
    {
        constexpr float gap = .0035f;
        const auto n = m_Bind.size();
        const bool conform = mesh.IsSkinned() && !contacts.Body.Empty();
        const bool fitted = conform || (mesh.IsSkinned() && (id == 1 || id == 3));
        if (conform && m_Playback)
        {
            // The spring moves relative to its fitted triangle. Limit inward
            // travel along its posed normal, retaining tangential wind motion.
            for (size_t i = 0; i < n; ++i)
            {
                const auto normal = contacts.Body.Outward(m_Anchors[i]);
                auto offset = m_Current[i]-m_Target[i];
                const float reach = gap*(1.f+3.f*(1.f-stiffness))*m_Free[i];
                const float length = glm::length(offset);
                if (length > reach)
                    offset *= reach/length;
                offset -= normal*std::min(0.f,glm::dot(offset,normal)+.001f);
                m_Current[i] = m_Target[i]+offset;
                auto p = contacts.Weld(m_Bind[i],m_Current[i]);
                if (contacts.Relief.Loaded())
                    p = contacts.Relief.Separate(contacts.Folds,SkinInfluence::At(mesh,i).Joint,p,id);
                const auto joined = m_Bind[i]+m_Inverse[i]*(p-m_Skinned[i]);
                std::copy_n(glm::value_ptr(joined),3,out[i].Position);
            }
            SurfaceNormals(mesh,out);
            return;
        }
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Current[i];
            if (conform && m_Anchors[i].Influence > 0)
                continue;
            p = initial && !fitted ? contacts.Resolve(id,p,gap) : contacts.Sweep(id,m_Start[i],p,gap);
        }
        if (!fitted && !initial)
            LayerContact::SeparateFolds(mesh.Indices,m_Current,m_Start,m_Bind,m_Free,gap);
        for (auto [a,b,length] : m_ContactEdges)
        {
            if (conform && (m_Anchors[a].Influence > 0 || m_Anchors[b].Influence > 0))
                continue;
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
        contacts.Prepare(contacts.Body.Pool);
        contacts.Body.QueryPoints(n,[&](size_t i) {
            auto& p = m_Current[i];
            const auto offset = p-m_Target[i];
            const float reach = fitted ? gap*(2.f+3.f*(1.f-stiffness)) : .024f+.075f*m_Free[i];
            const bool limited = glm::length(offset) > reach;
            if (limited)
                p = m_Target[i]+glm::normalize(offset)*reach;
            const auto local = m_Bind[i]+m_Inverse[i]*(p-m_Skinned[i]);
            // Body contacts are resolved in posed space after the tether.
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
            if (!conform && id > 0)
            {
                const float distance = std::abs(m_Bind[i].y-.905f);
                const float free = id == 2 ? 0.f : glm::smoothstep(.035f,.105f,distance);
                p = glm::mix(m_Target[i],p,free);
            }
            if (conform)
            {
                p = contacts.Body.Correct(p,gap*.8f);
                if (contacts.Layer == 0)
                    p = contacts.Body.Compress(p,contacts.Body.Outward(m_Anchors[i]));
                const auto beforeLayers = p;
                if (contacts.Layer > 0)
                {
                    const auto n = contacts.Body.Outward(m_Anchors[i]);
                    p = contacts.ClearLayer(p,n,gap*1.6f);
                    p = contacts.ClearLayer(p,-n,gap*1.6f);
                }
                p = contacts.Separate(p,gap*1.5f);
                if (beforeLayers != p)
                {
                    p = contacts.Body.Correct(p,gap*.7f);
                    // A body projection can push the fabric back through a passing limb.
                    // Restore clearance on the opposing side before welding the seam.
                    if (contacts.Layer > 0)
                        p = contacts.ClearLayer(p,-contacts.Body.Outward(m_Anchors[i]),gap*0.6f);
                }
            }
        });
        m_Resolved = m_Current;
        if (conform)
            ClearFaces(mesh,contacts);
        for (size_t i = 0; i < n; ++i)
        {
            auto& p = m_Resolved[i];
            p = contacts.Weld(m_Bind[i],p);
            if (conform && contacts.Relief.Loaded())
                p = contacts.Relief.Separate(contacts.Folds,SkinInfluence::At(mesh,i).Joint,p,id);
            if (!conform)
                m_Current[i] = p;
            const auto joined = m_Bind[i]+m_Inverse[i]*(p-m_Skinned[i]);
            std::copy_n(glm::value_ptr(joined),3,out[i].Position);
        }
        if (publish)
        {
            contacts.ReserveAdditional(mesh.Indices.size()/3);
            for (size_t i = 2; i < mesh.Indices.size(); i+=3)
            {
                const auto a = mesh.Indices[i-2], b = mesh.Indices[i-1], c = mesh.Indices[i];
                if (conform)
                    contacts.AddMoving(id,m_Resolved[a],m_Resolved[b],m_Resolved[c],
                                       m_Resolved[a],m_Resolved[b],m_Resolved[c],
                                       contacts.Body.Outward(m_Anchors[a])+contacts.Body.Outward(m_Anchors[b])+
                                       contacts.Body.Outward(m_Anchors[c]));
                else
                    contacts.AddMoving(id,m_Resolved[a],m_Resolved[b],m_Resolved[c],m_Start[a],m_Start[b],m_Start[c]);
            }
        }
        SurfaceNormals(mesh,out);
    }
};
}
