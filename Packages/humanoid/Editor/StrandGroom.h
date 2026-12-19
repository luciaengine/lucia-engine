#pragma once

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace GameEngine::Humanoid
{
// Bind in character space once. A strand follows its root, with local surface
// displacement near the cheeks and temples to keep hair outside the face.
class StrandGroom
{
    struct Point
    {
        glm::vec3 Rest;
        glm::vec3 Anchor;
        uint32_t Vertex;
        float Contact;
    };
    struct Strand
    {
        size_t Begin, End;
        float Shade;
    };
    std::vector<Point> m_Points;
    std::vector<Strand> m_Strands;
    bool m_Brows = false;

public:
    bool Empty() const { return m_Strands.empty(); }
    glm::vec3 Root(size_t index, const std::vector<glm::vec3>& head) const
    {
        const auto& p = m_Points[m_Strands[index].Begin];
        return p.Rest + (head[p.Vertex] - p.Anchor);
    }

    bool Load(std::string_view bytes, const std::vector<glm::vec3>& head, bool brows)
    {
        if (head.empty() || bytes.empty() || bytes.size() > 128 * 1024 * 1024)
            return false;
        // A bounded nearest-vertex lookup per half-centimeter cell keeps loading
        // independent of the product of strand count and head vertex count.
        constexpr int side = 64;
        constexpr float cell = .5f;
        glm::vec3 low = head.front(), high = low;
        for (auto v : head)
        {
            low = glm::min(low, v);
            high = glm::max(high, v);
        }
        glm::vec3 center = (low + high) * .5f;
        // A face mesh can extend down to the shoulders. Keep the crown in the grid.
        center.y = std::max(center.y, high.y - 14.f);
        const auto grid = [center](glm::vec3 v) {
            return glm::ivec3(glm::clamp((v - center) / cell + float(side / 2), 0.f, float(side - 1)));
        };
        const auto key = [](int x, int y, int z) { return x + side * (y + side * z); };
        std::vector<int> nearest(side * side * side, -1);
        std::vector<std::vector<uint32_t>> columns(brows ? side * side : 0);
        std::vector<float> distance(nearest.size(), 4.f);
        for (size_t i = 0; i < head.size(); ++i)
        {
            const auto v = grid(head[i]);
            if (brows)
                columns[v.x + side * v.y].push_back(uint32_t(i));
            for (int z = std::max(0, v.z - 3); z <= std::min(side - 1, v.z + 3); ++z)
                for (int y = std::max(0, v.y - 3); y <= std::min(side - 1, v.y + 3); ++y)
                    for (int x = std::max(0, v.x - 3); x <= std::min(side - 1, v.x + 3); ++x)
                    {
                        const int k = key(x, y, z);
                        const auto d = center + (glm::vec3(x,y,z) - 31.5f) * cell - head[i];
                        const float squared = glm::dot(d, d);
                        if (squared < distance[k])
                        {
                            distance[k] = squared;
                            nearest[k] = int(i);
                        }
                    }
        }
        size_t count = 0;
        for (size_t offset = 0; offset < bytes.size(); ++count)
        {
            uint16_t n;
            if (bytes.size() - offset < sizeof(n))
                return false;
            std::memcpy(&n, bytes.data() + offset, sizeof(n));
            offset += sizeof(n) + size_t(n) * 12;
            if (n < 2 || offset > bytes.size())
                return false;
        }
        StrandGroom next;
        next.m_Brows = brows;
        // Keep a deterministic preview subset for dense production grooms.
        const auto stride = std::max<size_t>(1, (count + 79999) / 80000);
        for (size_t i = 0; i < count; ++i)
        {
            uint16_t n;
            std::memcpy(&n, bytes.data(), 2);
            bytes.remove_prefix(2);
            const auto data = bytes.substr(0, size_t(n) * 12);
            bytes.remove_prefix(data.size());
            if (i % stride)
                continue;
            const size_t start = next.m_Points.size();
            glm::vec3 correction{};
            for (size_t j = 0; j < n; ++j)
            {
                float xyz[3];
                std::memcpy(xyz, data.data() + 12 * j, 12);
                glm::vec3 p(xyz[0],xyz[1],xyz[2]);
                if (!(glm::length(p) < 10000.f))
                    return false;
                const auto v = grid(p);
                int id = nearest[key(v.x,v.y,v.z)];
                if (!j && brows && id >= 0)
                {
                    // Resolve the fine brow surface within the coarse cell.
                    float best = 4.f;
                    for (int y = std::max(0, v.y - 1); y <= std::min(side - 1, v.y + 1); ++y)
                        for (int x = std::max(0, v.x - 1); x <= std::min(side - 1, v.x + 1); ++x)
                            for (auto k : columns[x + side * y])
                            {
                                auto d = head[k] - p;
                                d.z *= .38f;
                                const float squared = glm::dot(d, d);
                                if (squared < best)
                                {
                                    id = int(k);
                                    best = squared;
                                }
                            }
                }
                if (!j && id < 0)
                    break;
                const uint32_t index = id < 0 ? next.m_Points[start].Vertex : uint32_t(id);
                const auto anchor = head[index];
                if (!j && brows)
                    correction.z = anchor.z - p.z + .09f;
                p += correction;
                const float weight = brows ? 0.f : 1.f - glm::smoothstep(.2f, 1.8f, glm::distance(anchor,p));
                next.m_Points.push_back({p,anchor,index,weight});
            }
            if (start != next.m_Points.size())
                next.m_Strands.push_back({start,next.m_Points.size(),.55f + float((i * 2654435761u) % 997) * .00078f});
        }
        if (next.Empty())
            return false;
        *this = std::move(next);
        return true;
    }

    template<class Project>
    void Draw(const std::vector<glm::vec3>& head, Project project, int width, int height,
              std::vector<float>& depth, std::vector<uint8_t>& pixels, bool clay, float exposure) const
    {
        const auto base = clay ? glm::vec3(155) : m_Brows ? glm::vec3(48,26,21) : glm::vec3(60,34,25);
        for (size_t i = 0; i < m_Strands.size(); ++i)
        {
            const auto& strand = m_Strands[i];
            const auto shift = Root(i, head) - m_Points[strand.Begin].Rest;
            auto a = project(m_Points[strand.Begin].Rest + shift);
            for (size_t j = strand.Begin + 1; j < strand.End; ++j)
            {
                const auto& p = m_Points[j];
                const auto pos = p.Rest + glm::mix(shift, head[p.Vertex] - p.Anchor, p.Contact);
                const auto b = project(pos);
                const auto d = b - a;
                const int steps = int(std::clamp(std::ceil(std::max(std::abs(d.x),std::abs(d.y))),1.f,512.f));
                const auto increment = d / float(steps);
                const float sheen = glm::clamp(1.f - std::abs(d.z) / (glm::length(d) + .001f),0.f,1.f);
                const auto color = base * (exposure * strand.Shade * (.71f + .46f * sheen));
                const float opacity = (m_Brows ? .7f : 2.15f) * std::min(1.f, float(strand.End - j) / 3.f);
                auto q = a;
                for (int k = 0; k < steps; ++k, q += increment)
                {
                    if (!(q.x >= 0 && q.y >= 0 && q.x < width - 1 && q.y < height - 1))
                        continue;
                    const int x = int(q.x), y = int(q.y);
                    for (int dy = 0; dy <= 1; ++dy)
                        for (int dx = 0; dx <= 1; ++dx)
                        {
                            const int index = (y + dy) * width + x + dx;
                            if (depth[index] > q.z + .45f)
                                continue;
                            const float alpha = std::min(1.f, opacity * (1 - std::abs(q.x - x - dx)) *
                                                         (1 - std::abs(q.y - y - dy)));
                            if (alpha < .025f)
                                continue;
                            // Faint edge samples must leave room for deeper strands.
                            if (alpha >= .28f)
                                depth[index] = std::max(depth[index], q.z);
                            for (int c = 0; c < 3; ++c)
                            {
                                auto& value = pixels[index * 4 + c];
                                value = uint8_t(std::clamp(value + alpha * (color[c] - value),0.f,255.f));
                            }
                        }
                }
                a = b;
            }
        }
    }
};
}
