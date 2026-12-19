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
        glm::vec3 A, B, C, Normal;
    };
    std::vector<Triangle> m_Triangles;
    std::unordered_map<int,std::vector<size_t>> m_Cells;

    static glm::ivec3 Cell(glm::vec3 p)
    {
        return glm::ivec3(glm::clamp(glm::floor(p * 20.f), -64.f, 63.f));
    }

    static int Key(glm::ivec3 cell) { return cell.x + 128 * (cell.y + 128 * cell.z); }

public:
    void Add(int id, glm::vec3 a, glm::vec3 b, glm::vec3 c)
    {
        auto n = glm::cross(b-a,c-a);
        if (glm::dot(n,n) < 1.e-15f)
            return;
        n = glm::normalize(n);
        const auto center = (a+b+c) / 3.f;
        if (glm::dot(n, glm::vec3(center.x,0,center.z)) < 0.f)
            n = -n;
        const auto low = Cell(glm::min(a,glm::min(b,c)) - .025f);
        const auto high = Cell(glm::max(a,glm::max(b,c)) + .025f);
        const auto index = m_Triangles.size();
        m_Triangles.push_back({id,a,b,c,n});
        for (int z = low.z; z <= high.z; ++z)
            for (int y = low.y; y <= high.y; ++y)
                for (int x = low.x; x <= high.x; ++x)
                    m_Cells[Key({x,y,z})].push_back(index);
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
