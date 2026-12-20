#pragma once

#include "Mathematics/Geometry.h"
#include <glm/glm.hpp>
#include "Types/Types.h"
#include <vector>
#include <algorithm>

namespace GameEngine::Humanoid
{
// Separate nonadjacent samples on the same layer. Shared seam positions
// and close neighbors in the original pattern remain connected.
class ClothFoldContact
{
    struct Particle { glm::vec3 Rest, Point; };
    FastHashMap<int,std::vector<Particle>> m_Cells;
    static int Key(glm::ivec3 cell) { return cell.x + 1024*(cell.y+1024*cell.z); }

public:
    glm::vec3 Resolve(glm::vec3 rest, glm::vec3 point, float gap)
    {
        auto cell = [](glm::vec3 p) {
            return glm::ivec3(glm::clamp(glm::floor(p*100.f),-511.f,511.f));
        };
        const auto low = cell(point-gap), high = cell(point+gap);
        const auto initial = point;
        for (int z = low.z; z <= high.z; ++z)
            for (int y = low.y; y <= high.y; ++y)
                for (int x = low.x; x <= high.x; ++x)
                {
                    const auto found = m_Cells.find(Key({x,y,z}));
                    if (found == m_Cells.end())
                        continue;
                    for (const auto& neighbor : found->second)
                    {
                        const auto d = point-neighbor.Point;
                        if (glm::dot(d,d) >= gap*gap || glm::distance(rest,neighbor.Rest) < gap*3)
                            continue;
                        const float length = glm::length(d);
                        point += (gap-length)*(length > .00001f ? d/length : glm::normalize(rest-neighbor.Rest));
                    }
                }
        auto& bucket = m_Cells[Key(cell(point))];
        if (bucket.empty() || bucket.back().Rest != rest || initial != point)
            bucket.push_back({rest,point});
        return point;
    }
};

/// A broad phase over posed garment triangles, in meters. Insert inner layers first.
class LayerContact
{
    struct Triangle
    {
        int Id;
        glm::vec3 A, B, C, Normal, OldA, OldB, OldC, OldNormal;

        // The point and the moving triangle must occupy the same interval
        // on all axes at the same time. Reject swept boxes that only overlap
        // because both samples traveled in the same direction.
        bool CanMeet(glm::vec3 start, glm::vec3 end) const
        {
            float lo = 0, hi = 1;
            auto interval = [&](float from,float to) {
                if (from < 0 && to < 0)
                    return false;
                if (from < 0)
                    lo = std::max(lo,from/(from-to));
                else if (to < 0)
                    hi = std::min(hi,from/(from-to));
                return lo <= hi;
            };
            for (int k = 0; k < 3; ++k)
            {
                if (!interval(start[k]-std::min(OldA[k],std::min(OldB[k],OldC[k])),
                              end[k]-std::min(A[k],std::min(B[k],C[k]))) ||
                    !interval(std::max(OldA[k],std::max(OldB[k],OldC[k]))-start[k],
                              std::max(A[k],std::max(B[k],C[k]))-end[k]))
                    return false;
            }
            return true;
        }
    };
    std::vector<Triangle> m_Triangles;
    // A swept face can span thousands of cells during a pose change.
    // Store it once and prune whole subtrees with a segment bounds test.
    struct Bounds
    {
        glm::vec3 Low, High;
        size_t Index;
        bool Intersects(glm::vec3 low, glm::vec3 high) const
        {
            return Low.x <= high.x && High.x >= low.x && Low.y <= high.y &&
                   High.y >= low.y && Low.z <= high.z && High.z >= low.z;
        }
    };
    mutable std::vector<Bounds> m_Faces, m_Nodes;
    mutable size_t m_Built = 0;
    float m_Proximity = .025f;

    // Preorder layout. An internal node skips to the end of its subtree
    // on a miss. Leaves reference disjoint ranges of at most eight faces.
    void Build(size_t first, size_t last) const
    {
        auto box = m_Faces[first];
        for (size_t i = first+1; i < last; ++i)
        {
            box.Low = glm::min(box.Low,m_Faces[i].Low);
            box.High = glm::max(box.High,m_Faces[i].High);
        }
        const auto node = m_Nodes.size();
        box.Index = first;
        m_Nodes.push_back(box);
        if (last-first <= 8)
        {
            m_Ends.push_back(last);
            return;
        }
        m_Ends.push_back(0);
        const auto span = box.High-box.Low;
        const int axis = span.x > span.y ? (span.x > span.z ? 0 : 2) : (span.y > span.z ? 1 : 2);
        const auto mid = first+(last-first)/2;
        std::nth_element(m_Faces.begin()+first,m_Faces.begin()+mid,m_Faces.begin()+last,
            [axis](const Bounds& a,const Bounds& b) {
                return a.Low[axis]+a.High[axis] < b.Low[axis]+b.High[axis];
            });
        Build(first,mid);
        Build(mid,last);
        m_Nodes[node].Index = m_Nodes.size();
    }
    mutable std::vector<size_t> m_Ends;

    template<class Visitor>
    void Visit(glm::vec3 low, glm::vec3 high, Visitor visitor) const
    {
        if (m_Built < m_Faces.size())
        {
            Build(m_Built,m_Faces.size());
            m_Built = m_Faces.size();
        }
        for (size_t i = 0; i < m_Nodes.size();)
        {
            const auto& node = m_Nodes[i];
            if (!node.Intersects(low,high))
            {
                i = m_Ends[i] ? i+1 : node.Index;
                continue;
            }
            for (size_t j = node.Index; j < m_Ends[i]; ++j)
                if (m_Faces[j].Intersects(low,high))
                    visitor(m_Triangles[m_Faces[j].Index]);
            ++i;
        }
    }

public:
    explicit LayerContact(float proximity = .025f) : m_Proximity(proximity) {}

    // A garment can include several overlapping pieces (lining, pockets,
    // fasteners). Find the outermost contact in the skin normal direction.
    glm::vec3 ClearLayer(glm::vec3 p, glm::vec3 n, float gap) const
    {
        using Mathematics::Vector3;
        float lift = 0;
        const auto end = p+n*.024f;
        const auto radius = gap*2.f;
        Visit(glm::min(p,end)-radius,glm::max(p,end)+radius,[&](const Triangle& t) {
            if (glm::dot(t.Normal,n) < .35f)
                return;
            const float top = std::max({glm::dot(t.A-p,n),glm::dot(t.B-p,n),glm::dot(t.C-p,n)});
            if (top+gap <= lift)
                return;
            const auto corner = [&](glm::vec3 v) { return v-n*glm::dot(v-p,n); };
            const glm::vec3 q(Mathematics::ClosestPointOnTriangle(Vector3(p),Vector3(corner(t.A)),
                                                                   Vector3(corner(t.B)),Vector3(corner(t.C))));
            if (glm::distance(q,p) > radius)
                return;
            const float depth = glm::dot(t.A-q,t.Normal)/glm::dot(n,t.Normal);
            if (depth < .024f)
                lift = std::max(lift,depth+gap-.4f*glm::distance(q,p));
        });
        return p+lift*n;
    }

    int Nearest(glm::vec3 point, float radius, glm::vec3& closest, glm::vec3* normal = nullptr) const
    {
        using Mathematics::Vector3;
        int id = -1;
        float best = radius*radius;
        Visit(point-radius,point+radius,[&](const Triangle& t) {
            const auto d = point-glm::clamp(point,glm::min(t.A,glm::min(t.B,t.C)),
                                                  glm::max(t.A,glm::max(t.B,t.C)));
            if (glm::dot(d,d) >= best)
                return;
            const glm::vec3 q(Mathematics::ClosestPointOnTriangle(Vector3(point),Vector3(t.A),
                                                                  Vector3(t.B),Vector3(t.C)));
            const float distance = glm::dot(point-q,point-q);
            if (distance < best)
            {
                best = distance;
                closest = q;
                if (normal)
                    *normal = t.Normal;
                id = t.Id;
            }
        });
        return id;
    }

    void Add(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 motion = {})
    {
        AddMoving(id,a,b,c,a-motion,b-motion,c-motion);
    }

    void AddMoving(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c,
                   glm::vec3 oldA, glm::vec3 oldB, glm::vec3 oldC, glm::vec3 outward = {})
    {
        auto n = glm::cross(b-a,c-a);
        if (glm::dot(n,n) < 1.e-15f)
            return;
        n = glm::normalize(n);
        const auto center = (a+b+c) / 3.f;
        auto oldNormal = glm::cross(oldB-oldA,oldC-oldA);
        if (glm::dot(n, outward == glm::vec3(0) ? glm::vec3(center.x,0,center.z) : outward) < 0.f)
        {
            n = -n;
            oldNormal = -oldNormal;
        }
        const auto low = glm::min(glm::min(a,glm::min(b,c)),glm::min(oldA,glm::min(oldB,oldC)));
        const auto high = glm::max(glm::max(a,glm::max(b,c)),glm::max(oldA,glm::max(oldB,oldC)));
        m_Faces.push_back({low,high,m_Triangles.size()});
        m_Triangles.push_back({id,a,b,c,n,oldA,oldB,oldC,oldNormal});
    }

    // Sweep relative to each moving face. Remove inward travel after the
    // earliest intersection and keep the remaining tangential displacement.
    glm::vec3 Sweep(int id, glm::vec3 start, glm::vec3 end, float gap) const
    {
        float earliest = 1.f;
        auto result = end;
        Visit(glm::min(start,end)-.0001f,glm::max(start,end)+.0001f,[&](const Triangle& t) {
            if (id == t.Id)
                return;
            const float b = glm::dot(end-t.A,t.Normal);
            if (b >= 0 || glm::dot(start-t.OldA,t.OldNormal) < 0)
                return;
            // Solve the signed volume at impact, interpolating all three
            // corners independently so a rotating triangle can catch a fold.
            if (t.OldA == t.A && t.OldB == t.B && t.OldC == t.C)
            {
                const float a = glm::dot(start-t.A,t.Normal);
                const float time = a/(a-b);
                if (time >= earliest)
                    return;
                const auto hit = glm::mix(start,end,time);
                using Mathematics::Vector3;
                const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit),
                    Vector3(t.A),Vector3(t.B),Vector3(t.C));
                if (glm::distance(hit,static_cast<glm::vec3>(nearest)) < .0001f)
                {
                    earliest = time;
                    result = end+(gap-b)*t.Normal;
                }
                return;
            }
            if (!t.CanMeet(start,end))
                return;
            const bool reversed = glm::dot(glm::cross(t.B-t.A,t.C-t.A),t.Normal) < 0;
            float lo = 0, hi = 1;
            for (int iteration = 0; iteration < 16; ++iteration)
            {
                const float u = (lo+hi)*.5f;
                const auto p = glm::mix(t.OldA,t.A,u);
                const auto n = glm::cross(glm::mix(t.OldB,t.B,u)-p,glm::mix(t.OldC,t.C,u)-p);
                const float volume = glm::dot(glm::mix(start,end,u)-p,n);
                if ((reversed ? -volume : volume) >= 0)
                    lo = u;
                else
                    hi = u;
            }
            const float time = (lo+hi)*.5f;
            if (time >= earliest)
                return;
            const auto hit = glm::mix(start,end,time);
            using Mathematics::Vector3;
            const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit),
                Vector3(glm::mix(t.OldA,t.A,time)),Vector3(glm::mix(t.OldB,t.B,time)),
                Vector3(glm::mix(t.OldC,t.C,time)));
            if (glm::distance(hit,static_cast<glm::vec3>(nearest)) > .0001f)
                return;
            earliest = time;
            result = end + (gap-b)*t.Normal;
        });
        return LocalContact(id,result,gap);
    }

    // Sweep intermediate material points too. A thin obstacle can pass
    // between both endpoints. Distribute its correction by barycentric weight.
    void SweepEdge(int id,glm::vec3 oldA,glm::vec3 oldB,glm::vec3& a,glm::vec3& b,float gap) const
    {
        if (m_Triangles.empty())
            return;
        const float span = std::max(glm::distance(oldA,oldB),glm::distance(a,b));
        if (!(span > .012f))
            return;
        const int steps = 2*int(std::clamp(std::ceil(span/.024f),1.f,16.f));
        for (int i = 1; i < steps; ++i)
        {
            const float t = float(i)/steps;
            const auto p = glm::mix(a,b,t);
            const auto d = Sweep(id,glm::mix(oldA,oldB,t),p,gap)-p;
            const auto correction = d/((1-t)*(1-t)+t*t);
            a += (1-t)*correction;
            b += t*correction;
        }
    }

    glm::vec3 Resolve(int id, glm::vec3 point, float gap) const
    {
        // At first settle there is no previous vertex. Cast inward along
        // the panel radius to find an enclosing layer beyond the local grid.
        const glm::vec3 radius(point.x,0,point.z);
        const float r = glm::length(radius);
        if (m_Triangles.empty() || r < .04f || r > .34f)
            return LocalContact(id,point,gap);
        return Sweep(id,point+radius*(.15f/r),point,gap);
    }

private:
    glm::vec3 LocalContact(int id, glm::vec3 point, float gap) const
    {
        using Mathematics::Vector3;
        float best = m_Proximity * m_Proximity;
        glm::vec3 result = point;
        Visit(point-m_Proximity,point+m_Proximity,[&](const Triangle& t) {
            if (t.Id == id)
                return;
            const float distanceToPlane = glm::dot(point-t.A,t.Normal);
            if (distanceToPlane*distanceToPlane >= best)
                return;
            const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(point), Vector3(t.A),
                                                                       Vector3(t.B), Vector3(t.C));
            const auto delta = point - static_cast<glm::vec3>(nearest);
            const float distance = glm::dot(delta,delta);
            if (distance < best)
            {
                best = distance;
                result = point + t.Normal * std::max(0.f, gap - glm::dot(delta, t.Normal));
            }
        });
        return result;
    }
};
}
