#pragma once

#include "Mathematics/Geometry.h"
#include <glm/glm.hpp>
#include <unordered_map>
#include <vector>

namespace GameEngine::Humanoid
{
// Separate nonadjacent samples on the same layer. Shared seam positions
// and close neighbors in the original pattern remain connected.
class ClothFoldContact
{
    struct Particle { glm::vec3 Rest, Point; };
    std::unordered_map<int,std::vector<Particle>> m_Cells;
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
    };
    std::vector<Triangle> m_Triangles;
    std::unordered_map<int,std::vector<size_t>> m_Cells;

    static glm::ivec3 Cell(glm::vec3 p)
    {
        return glm::ivec3(glm::clamp(glm::floor(p * 20.f), -64.f, 63.f));
    }

    static int Key(glm::ivec3 cell) { return cell.x + 128 * (cell.y + 128 * cell.z); }

public:
    void Add(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 motion = {})
    {
        AddMoving(id,a,b,c,a-motion,b-motion,c-motion);
    }

    void AddMoving(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c,
                   glm::vec3 oldA, glm::vec3 oldB, glm::vec3 oldC)
    {
        auto n = glm::cross(b-a,c-a);
        if (glm::dot(n,n) < 1.e-15f)
            return;
        n = glm::normalize(n);
        const auto center = (a+b+c) / 3.f;
        auto oldNormal = glm::cross(oldB-oldA,oldC-oldA);
        if (glm::dot(n, glm::vec3(center.x,0,center.z)) < 0.f)
        {
            n = -n;
            oldNormal = -oldNormal;
        }
        const auto low = Cell(glm::min(glm::min(a,glm::min(b,c)),glm::min(oldA,glm::min(oldB,oldC))) - .025f);
        const auto high = Cell(glm::max(glm::max(a,glm::max(b,c)),glm::max(oldA,glm::max(oldB,oldC))) + .025f);
        const auto index = m_Triangles.size();
        m_Triangles.push_back({id,a,b,c,n,oldA,oldB,oldC,oldNormal});
        for (int z = low.z; z <= high.z; ++z)
            for (int y = low.y; y <= high.y; ++y)
                for (int x = low.x; x <= high.x; ++x)
                    m_Cells[Key({x,y,z})].push_back(index);
    }

    // Sweep relative to each moving face. Remove inward travel after the
    // earliest intersection and keep the remaining tangential displacement.
    glm::vec3 Sweep(int id, glm::vec3 start, glm::vec3 end, float gap) const
    {
        const auto first = Cell(start), last = Cell(end);
        const auto cells = glm::abs(last-first);
        const int steps = std::max({cells.x,cells.y,cells.z}) * 2 + 1;
        float earliest = 1.f;
        auto result = end;
        int previous = -1;
        for (int i = 0; i <= steps; ++i)
        {
            const int key = Key(Cell(glm::mix(start,end,float(i)/steps)));
            if (i && previous == key)
                continue;
            previous = key;
            const auto found = m_Cells.find(key);
            if (found == m_Cells.end())
                continue;
            for (auto index : found->second)
            {
                const auto& t = m_Triangles[index];
                if (id == t.Id)
                    continue;
                const float b = glm::dot(end-t.A,t.Normal);
                if (b >= 0 || glm::dot(start-t.OldA,t.OldNormal) < 0)
                    continue;
                // Solve the signed volume at impact, interpolating all three
                // corners independently so a rotating triangle can catch a fold.
                if (t.OldA == t.A && t.OldB == t.B && t.OldC == t.C)
                {
                    const float a = glm::dot(start-t.A,t.Normal);
                    const float time = a/(a-b);
                    if (time >= earliest)
                        continue;
                    const auto hit = glm::mix(start,end,time);
                    using Mathematics::Vector3;
                    const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit),
                        Vector3(t.A),Vector3(t.B),Vector3(t.C));
                    if (glm::distance(hit,static_cast<glm::vec3>(nearest)) < .0001f)
                    {
                        earliest = time;
                        result = end+(gap-b)*t.Normal;
                    }
                    continue;
                }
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
                    continue;
                const auto hit = glm::mix(start,end,time);
                using Mathematics::Vector3;
                const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit),
                    Vector3(glm::mix(t.OldA,t.A,time)),Vector3(glm::mix(t.OldB,t.B,time)),
                    Vector3(glm::mix(t.OldC,t.C,time)));
                if (glm::distance(hit,static_cast<glm::vec3>(nearest)) > .0001f)
                    continue;
                earliest = time;
                result = end + (gap-b)*t.Normal;
            }
        }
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
        const auto it = m_Cells.find(Key(Cell(point)));
        if (it == m_Cells.end())
            return point;
        float best = .025f * .025f;
        glm::vec3 result = point;
        for (auto index : it->second)
        {
            const auto& t = m_Triangles[index];
            if (t.Id == id)
                continue;
            const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(point), Vector3(t.A),
                                                                       Vector3(t.B), Vector3(t.C));
            const auto delta = point - static_cast<glm::vec3>(nearest);
            const float distance = glm::dot(delta,delta);
            if (distance < best)
            {
                best = distance;
                result = point + t.Normal * std::max(0.f, gap - glm::dot(delta, t.Normal));
            }
        }
        return result;
    }
};
}
