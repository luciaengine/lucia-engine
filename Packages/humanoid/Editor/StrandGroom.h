#pragma once

#include "GroomMotion.h"
#include "GroomContact.h"
#include <optional>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>
#include <type_traits>

namespace GameEngine::Humanoid
{
// Bind in character space once. A strand follows its root, with local surface
// displacement near the cheeks and temples to keep hair outside the face.
class StrandGroom : public GroomMotion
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
        float Shade, Flexibility;
        size_t Guide;
    };
    std::vector<Point> m_Points;
    std::vector<Strand> m_Strands;
    bool m_Brows = false;
    glm::vec3 m_Eyes{};
    float m_Radius = 0.f;
    GroomContact m_Contact;

    struct Edit
    {
        glm::vec3 Comb{};
        float Length = 1.f;
        uint32_t Tint = 0;
    };
    std::vector<Edit> m_Edits;
    std::vector<uint32_t> m_Picks;
    int m_PickWidth = 0;

    Point Sample(const Strand& strand, const Edit& edit, float t) const
    {
        const auto last = strand.End - 1;
        const float u = t * edit.Length * float(last - strand.Begin);
        const size_t j = std::min(last, strand.Begin + size_t(u));
        auto p = m_Points[j];
        if (j < last)
            p.Rest = glm::mix(p.Rest, m_Points[j + 1].Rest, u - std::floor(u));
        p.Rest += edit.Comb * (t * t);
        return p;
    }

public:
    size_t Count() const { return m_Strands.size(); }

    void SetEdits(const nlohmann::json& changes)
    {
        m_Edits.assign(Count(), {});
        for (const auto& entry : changes)
        {
            if (!entry.is_array() || entry.size() != 6 || !entry[0].is_number_integer() ||
                !std::ranges::all_of(entry, [](const auto& x) { return x.is_number(); }))
                continue;
            const size_t index = entry[0].get<size_t>();
            if (index >= Count() || entry[4] < .05f || entry[4] > 1 || !entry[5].is_number_integer())
                continue;
            auto& e = m_Edits[index];
            e.Comb = glm::clamp(glm::vec3(entry[1],entry[2],entry[3]), -12.f, 12.f);
            e.Length = entry[4];
            e.Tint = entry[5].get<uint32_t>();
        }
    }

    nlohmann::json Edits() const
    {
        auto result = nlohmann::json::array();
        for (size_t i = 0; i < m_Edits.size(); ++i)
        {
            const auto& edit = m_Edits[i];
            if (edit.Length != 1.f || edit.Tint || edit.Comb != glm::vec3(0))
                result.push_back({i, edit.Comb.x, edit.Comb.y, edit.Comb.z, edit.Length, edit.Tint});
        }
        return result;
    }

    enum class Brush { Orbit, Comb, Trim, Tint, Restore };

    void Paint(glm::vec2 point, float radius, Brush brush, glm::vec3 delta, uint32_t tint)
    {
        if (m_Picks.empty() || !m_PickWidth || radius <= 0.f)
            return;
        m_Edits.resize(Count());
        std::vector<float> coverage(Count(), 0.f);
        const int height = int(m_Picks.size() / m_PickWidth);
        for (int y = std::max(0, int(point.y - radius)); y <= std::min(height - 1, int(point.y + radius)); ++y)
            for (int x = std::max(0, int(point.x - radius)); x <= std::min(m_PickWidth - 1, int(point.x + radius)); ++x)
            {
                const auto hit = m_Picks[y * m_PickWidth + x];
                if (!hit || hit > Count())
                    continue;
                auto& w = coverage[hit - 1];
                w = std::max(w, 1.f - glm::distance(point, glm::vec2(x,y)) / radius);
            }
        for (size_t i = 0; i < coverage.size(); ++i)
        {
            if (coverage[i] <= 0)
                continue;
            auto& edit = m_Edits[i];
            if (brush == Brush::Comb)
                edit.Comb = glm::clamp(edit.Comb + coverage[i] * delta, -12.f, 12.f);
            if (brush == Brush::Trim)
                edit.Length = std::max(.05f, edit.Length - .08f * coverage[i]);
            if (brush == Brush::Tint)
                edit.Tint = tint;
            if (brush == Brush::Restore)
                edit = {};
        }
    }

    bool Empty() const { return m_Strands.empty(); }
    glm::vec3 Root(size_t index, const std::vector<glm::vec3>& head) const
    {
        const auto& p = m_Points[m_Strands[index].Begin];
        return p.Rest + (head[p.Vertex] - p.Anchor);
    }

    glm::vec3 Motion(size_t strand, float t) const
    {
        return Offset(m_Strands[strand].Guide, t);
    }

    bool Load(std::string_view bytes, const std::vector<glm::vec3>& head, bool brows,
              std::optional<glm::vec3> eyes = {})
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
        glm::vec3 minimum(10000.f), maximum(-10000.f);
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
            float xyz[3];
            std::memcpy(xyz, bytes.data() + offset - size_t(n) * 12, 12);
            const glm::vec3 root(xyz[0], xyz[1], xyz[2]);
            if (!(glm::length(root) < 10000.f))
                return false;
            minimum = glm::min(minimum, root);
            maximum = glm::max(maximum, root);
        }
        StrandGroom next;
        next.m_Brows = brows;
        // A full scalp groom spans both temples. Register its crown and width
        // above the ears, excluding the neck and shoulders from the fit.
        glm::vec3 origin{}, target{};
        float scale = 1.f;
        if (eyes)
        {
            next.m_Eyes = *eyes;
            const float height = high.y - eyes->y;
            float back = high.z, front = low.z;
            for (auto v : head)
                if (v.y >= eyes->y + height * .32f)
                {
                    next.m_Radius = std::max(next.m_Radius, std::abs(v.x - eyes->x));
                    back = std::min(back, v.z);
                    front = std::max(front, v.z);
                }
            const float width = maximum.x - minimum.x;
            if (width > .01f && next.m_Radius > 0.f)
            {
                origin = .5f * (minimum + maximum);
                scale = std::clamp(next.m_Radius * (brows ? 1.36f : 2.f) / width, .5f, 2.f);
                if (brows)
                    target = *eyes + glm::vec3(0, .185f * height, .16f * height);
                else
                {
                    origin.y = maximum.y;
                    target = {eyes->x, high.y + .12f, (back + front) * .5f};
                }
            }
        }
        if (eyes && !brows)
            next.m_Contact = {*eyes, next.m_Radius / 7.75f};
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
                p = (p - origin) * scale + target;
                if (eyes && !brows)
                {
                    // Clear the temples where locks drape forward of the ears.
                    const float front = glm::smoothstep(-7.f, -1.f, p.z - eyes->z);
                    p.x += (p.x - eyes->x) * .14f * front *
                           (1.f - glm::smoothstep(-1.f, 6.f, p.y - eyes->y));
                }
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
            {
                auto sample = [&](float t) {
                    const float s = t * (n - 1);
                    const size_t k = std::min(size_t(s), size_t(n - 2));
                    return glm::mix(next.m_Points[start + k].Rest, next.m_Points[start + k + 1].Rest, s - k);
                };
                const auto tip = next.m_Points.back().Rest;
                const float length = glm::distance(tip, next.m_Points[start].Rest);
                const auto guide = brows ? 0 : next.Bind(tip - next.m_Eyes, length, sample);
                next.m_Strands.push_back({start, next.m_Points.size(),
                    .55f + float((i * 2654435761u) % 997) * .00078f, glm::smoothstep(3.f, 24.f, length), guide});
            }
        }
        if (next.Empty())
            return false;
        *this = std::move(next);
        return true;
    }

    // Export a deterministic subset as tapered, double-sided ribbons. The
    // extreme poses share the rest contact planes and keep their roots pinned.
    template<class Emit>
    void Ribbons(Emit emit, std::vector<uint32_t>* ribbonRoots = nullptr) const
    {
        const size_t budget = m_Brows ? 650 : 3200;
        const size_t count = std::min(budget, m_Strands.size());
        for (size_t i = 0; i < count; ++i)
        {
            const auto index = i * m_Strands.size() / count;
            const auto& strand = m_Strands[index];
            const Edit edit = index < m_Edits.size() ? m_Edits[index] : Edit{};
            const size_t samples = std::min<size_t>(strand.End - strand.Begin, 24);
            for (size_t j = 0; j < samples; ++j)
            {
                const float t = float(j) / (samples - 1);
                const auto p = Sample(strand, edit, t);
                const float width = (m_Brows ? .018f : .092f) * (1.f - .92f * t * t * t);
                const float freedom = m_Brows ? 0.f : t * t * strand.Flexibility * (1.f - p.Contact);
                auto pose = [&](glm::vec3 direction) {
                    const auto shift = direction * freedom;
                    return j ? m_Contact.Resolve(p.Rest - edit.Comb * (t*t), p.Rest + shift, width + .08f) : p.Rest;
                };
                if (ribbonRoots)
                    ribbonRoots->insert(ribbonRoots->end(),2,m_Points[strand.Begin].Vertex);
                const auto rest = pose(glm::vec3(0));
                const auto left = pose({-7,1.1f,-1}), right = pose({7,1.1f,1});
                if constexpr (std::is_invocable_v<Emit,bool,float,glm::vec3,glm::vec3,glm::vec3,uint32_t,
                                                  std::array<glm::vec3,4>>)
                {
                    // Let loose tips settle toward the root axis. A vertical
                    // lock already at full extension must not stretch.
                    const auto towardRoot = Sample(strand,edit,0).Rest - rest;
                    const float sag = std::min(5.f,glm::length(towardRoot)+towardRoot.y);
                    const std::array<glm::vec3,4> extra{
                        pose({towardRoot.x*.25f,-sag,towardRoot.z*.25f}),pose({0,5,0}),
                        pose({0,1,-7}),pose({0,1,7})};
                    emit(j == 0,width,rest,left,right,edit.Tint,extra);
                }
                else
                    emit(j == 0,width,rest,left,right,edit.Tint);
            }
        }
    }

    template<class Project>
    void Draw(const std::vector<glm::vec3>& head, Project project, int width, int height,
              std::vector<float>& depth, std::vector<uint8_t>& pixels, bool clay, float exposure, bool picking = false)
    {
        if (picking)
        {
            m_Picks.assign(width * height, 0);
            m_PickWidth = width;
        }
        StrandContact strands;
        const auto natural = clay ? glm::vec3(155) : m_Brows ? glm::vec3(48,26,21) : glm::vec3(60,34,25);
        for (size_t i = 0; i < m_Strands.size(); ++i)
        {
            const auto& strand = m_Strands[i];
            const Edit edit = i < m_Edits.size() ? m_Edits[i] : Edit{};
            const auto base = clay || !edit.Tint ? natural :
                glm::vec3((edit.Tint >> 16) & 255, (edit.Tint >> 8) & 255, edit.Tint & 255);
            const auto shift = Root(i, head) - m_Points[strand.Begin].Rest;
            auto a = project(m_Points[strand.Begin].Rest + shift);
            for (size_t j = strand.Begin + 1; j < strand.End; ++j)
            {
                const float t = float(j - strand.Begin) / float(strand.End - strand.Begin - 1);
                const auto p = Sample(strand, edit, t);
                auto pos = p.Rest + glm::mix(shift, head[p.Vertex] - p.Anchor, p.Contact);
                if (!m_Brows)
                {
                    const float freedom = glm::smoothstep(0.f, .75f, t) * strand.Flexibility;
                    const auto motion = HasMotion() ? Motion(i, t) * (freedom * (1.f - p.Contact)) : glm::vec3(0);
                    pos += motion;
                    if (Simulate && t > .05f)
                        pos = strands.Resolve(i, pos);
                    pos = m_Contact.Resolve(p.Rest - edit.Comb * (t*t), pos);
                }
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
                            if (picking && alpha >= .28f)
                                m_Picks[index] = static_cast<uint32_t>(i + 1);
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
