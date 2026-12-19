#pragma once

#include "Mathematics/Geometry.h"
#include <glm/glm.hpp>
#include <unordered_map>
#include <vector>

namespace GameEngine::Humanoid
{
/// A broad phase over posed garment triangles, in meters. Insert inner layers first.
class LayerContact
{
    struct Triangle
    {
        int Id;
        glm::vec3 A, B, C, Normal, Motion;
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
        auto n = glm::cross(b-a,c-a);
        if (glm::dot(n,n) < 1.e-15f)
            return;
        n = glm::normalize(n);
        const auto center = (a+b+c) / 3.f;
        if (glm::dot(n, glm::vec3(center.x,0,center.z)) < 0.f)
            n = -n;
        const auto low = Cell(glm::min(a,glm::min(b,c)) - glm::max(motion,glm::vec3(0)) - .025f);
        const auto high = Cell(glm::max(a,glm::max(b,c)) - glm::min(motion,glm::vec3(0)) + .025f);
        const auto index = m_Triangles.size();
        m_Triangles.push_back({id,a,b,c,n,motion});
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
                const auto from = start + t.Motion;
                const float a = glm::dot(from-t.A,t.Normal);
                const float b = glm::dot(end-t.A,t.Normal);
                if (a < 0 || b >= 0)
                    continue;
                const float time = a/(a-b);
                if (time >= earliest)
                    continue;
                const auto hit = glm::mix(from,end,time);
                using Mathematics::Vector3;
                const auto nearest = Mathematics::ClosestPointOnTriangle(Vector3(hit), Vector3(t.A),
                                                                          Vector3(t.B), Vector3(t.C));
                if (glm::distance(hit,static_cast<glm::vec3>(nearest)) > .0001f)
                    continue;
                earliest = time;
                result = end + (gap-b)*t.Normal;
            }
        }
        return Resolve(id,result,gap);
    }

    glm::vec3 Resolve(int id, glm::vec3 point, float gap) const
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
