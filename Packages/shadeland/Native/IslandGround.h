#pragma once
// Adapted from xikhar/shadeland world/terrain.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "Island.h"
#include "IslandGrowth.h"
#include "IslandSeed.h"
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>
#include <deque>
#include <glm/glm.hpp>
#include <memory>
#include <nlohmann/json.hpp>

namespace GameEngine::Shadeland
{
class IslandGround
{
    using Json = nlohmann::json;

  public:
    static constexpr int Resolution = 1024;
    std::vector<float> Base, Heights;
    std::vector<uint8_t> BasePaint, Paint;
    glm::vec3 Eye{}, Forward{}, Up{}, Right{};
    glm::vec4 Cursor{};
    float Tangent = 0, Aspect = 1, Distance = 1, Tide = 0, Wild = 0.5f;
    World::Extent Changed;
    bool Dirty = false, PropsDirty = false;
    float SavedTide = 0;
    Json Objects = Json::array();
    std::vector<World::CliffRock> Cliffs;
    World::CliffSurvey::Cleared Cleared;

    float Height(float x, float z) const { return Sample(Heights, x, z); }
    float BaseHeight(float x, float z) const { return Sample(Base, x, z); }
    static float Sample(const std::vector<float>& field, float x, float z)
    {
        const float u = (x + 128) * 4 - .5f, v = (z + 128) * 4 - .5f;
        const int i = int(std::floor(u)), j = int(std::floor(v));
        if (i < 0 || j < 0 || i >= 1023 || j >= 1023)
            return -9.5f;
        const auto* row = field.data() + j * Resolution + i;
        return std::lerp(std::lerp(row[0], row[1], u - i), std::lerp(row[Resolution], row[Resolution + 1], u - i), v - j);
    }

    // The free camera has no orbit pivot. A center ray can go from a nearby
    // cliff to the horizon in one pixel. Use a sea-level reference plane for
    // view-wide scale and bound the grazing angle as the eye looks up.
    float FocusDistance() const
    {
        // Hiding the ocean lowers the picking plane below the seafloor.
        // Keep the remaining terrain's shading and shadows at the same scale.
        const float altitude = std::max(1.5f, std::abs(Eye.y - SavedTide));
        return std::clamp(altitude / std::max(.2f, -Forward.y), 4.f, 420.f);
    }

    float Intersect(glm::vec3 ray, float limit) const
    {
        float last = 0;
        if (ray.y < -.001f && Eye.y > Tide)
            limit = std::min(limit, (Tide - Eye.y) / ray.y);
        for (float t = 0; t < limit;)
        {
            auto pos = Eye + t * ray;
            const float gap = pos.y - Height(pos.x, pos.z);
            if (gap < 0)
            {
                for (int i = 0; i < 14; ++i)
                {
                    const float mid = (last + t) * .5f;
                    pos = Eye + mid * ray;
                    if (pos.y < Height(pos.x, pos.z))
                        t = mid;
                    else
                        last = mid;
                }
                return t;
            }
            last = t;
            t += std::max(.08f, gap * .35f);
        }
        return limit;
    }

    // A stroke touches only a few tiles of the two editable maps. Keep their
    // original bytes once, even when many overlapping dabs visit the same tile.
    uint32_t Seed = 1;
    World::Field Original;
    void Generate(uint32_t seed)
    {
        if (seed != Seed)
        {
            if (Original.empty())
                Original = Base;
            Base = seed == 1 ? Original : World::SeedMap(seed).Generate();
            Seed = seed;
        }
        Reset();
        if (seed != 1)
            World::Habitats(Surface(), Base, {0, 0, 1023, 1023}, false, Objects).Populate(seed, Cliffs);
    }
    World::Soil Surface() const { return {Heights, Paint, SavedTide}; }
    void BeginStroke()
    {
        m_Sculpt.reset();
        m_Visited.reset();
        m_Current = {};
        m_Current.FirstObject = Objects.size();
        m_Recording = true;
    }

    void CommitStroke(uint64_t parent, uint64_t revision)
    {
        Finish();
        m_Current.Parent = parent;
        m_Current.Revision = revision;
        m_Redo.clear();
        m_Undo.push_back(std::move(m_Current));
        size_t used = 0;
        for (auto& stroke : m_Undo)
            used += stroke.Bytes();
        while (m_Undo.size() > 256 || used > 64 * 1024 * 1024)
        {
            used -= m_Undo.front().Bytes();
            m_Undo.pop_front();
        }
    }

    bool Step(uint64_t from, uint64_t to)
    {
        const bool undo = from > to;
        auto& source = undo ? m_Undo : m_Redo;
        auto& target = undo ? m_Redo : m_Undo;
        if (source.empty() || m_Recording)
            return false;
        auto& stroke = source.back();
        if (stroke.Revision != (undo ? from : to) || stroke.Parent != (undo ? to : from))
            return false;
        PropsDirty |= Objects.size() != stroke.FirstObject || !stroke.Removed.empty();
        if (stroke.HasCliffs)
        {
            Cliffs.swap(stroke.Cliffs);
            std::swap(Cleared, stroke.Cleared);
            PropsDirty = true;
        }
        for (auto& tile : stroke.Tiles)
        {
            PropsDirty |= !tile.Cover;
            const int scale = tile.Cover ? 2 : 1;
            Changed.add(tile.X * scale, tile.Y * scale);
            Changed.add((tile.X + Side) * scale - 1, (tile.Y + Side) * scale - 1);
            Exchange(tile, true);
        }
        if (undo)
        {
            auto begin = Objects.begin() + stroke.FirstObject;
            for (auto it = begin; it != Objects.end(); ++it)
                stroke.Removed.push_back(std::move(*it));
            Objects.erase(begin, Objects.end());
        }
        else
        {
            for (auto& item : stroke.Removed)
                Objects.push_back(std::move(item));
            stroke.Removed.clear();
        }
        target.push_back(std::move(stroke));
        source.pop_back();
        if (undo)
            --m_Stroke;
        else
            ++m_Stroke;
        Dirty = true;
        return true;
    }

    void Reset()
    {
        m_Sculpt.reset();
        m_Stroke = 0;
        m_Undo.clear();
        m_Redo.clear();
        m_Recording = false;
        Heights = Base;
        Paint = BasePaint;
        Objects = Json::array();
        Cleared.reset();
        Cliffs = World::CliffSurvey(Surface()).Dress();
        m_Down = false;
        Changed = {0, 0, 1023, 1023};
        PropsDirty = Dirty = true;
    }

    void Finish()
    {
        ++m_Stroke;
        if (m_Sculpt)
        {
            auto area = m_Sculpt->Finish();
            m_Sculpt.reset();
            // The final slope sweep can travel outside the brush footprint.
            // Save the original bytes of every tile it reached for undo.
            Changed.merge(area);
            if (area.x1 >= 0)
            {
                Heights.swap(m_Before);
                for (int j = area.z0 / Side; j <= area.z1 / Side; j++)
                    for (int i = area.x0 / Side; i <= area.x1 / Side; i++)
                        Remember(i * Side, j * Side, false);
                Heights.swap(m_Before);
                auto dressed = World::CliffSurvey(Surface()).Dress(Cliffs, area, Cleared);
                if (dressed != Cliffs)
                {
                    if (!m_Current.HasCliffs)
                    {
                        m_Current.Cliffs = std::move(Cliffs);
                        m_Current.HasCliffs = true;
                        m_Current.Cleared = Cleared;
                    }
                    Cliffs = std::move(dressed);
                }
                World::Habitats(Surface(), m_Before, area, true, Objects).Colonize(Wild);
                Dirty = PropsDirty = true;
            }
        }
        m_Recording = false;
    }
    void Replay(const Json& stroke)
    {
        SavedTide = stroke.value("tide", 0.f);
        Wild = stroke.value("wild", .5f);
        BeginStroke();
        for (const auto& op : stroke.at("operations"))
            Apply(op);
        Finish();
    }
    void Apply(const Json& op)
    {
        const auto tool = op.at("tool").get<std::string>();
        const float x = op.at("x"), z = op.at("z");
        if (op.contains("scale") || tool == "erase")
        {
            if (tool == "erase" && (!op.contains("type") || op.at("type") == "slab"))
            {
                const double r = op.at("radius");
                const auto previous = Cleared;
                for (const auto& rock : Cliffs)
                    if (std::hypot(rock.x - x, rock.z - z) <= r)
                        Cleared.set(rock.cell);
                if (previous != Cleared)
                {
                    if (!m_Current.HasCliffs)
                    {
                        m_Current.Cliffs = Cliffs;
                        m_Current.HasCliffs = true;
                        m_Current.Cleared = previous;
                    }
                    std::erase_if(Cliffs, [&](const auto& rock)
                                  { return Cleared.test(rock.cell); });
                }
            }
            auto& item = Objects.emplace_back(op);
            if (tool != "erase")
                item["natural"] = Height(x, z) >= SavedTide + .35f && Surface().rockAt(x, z) <= .6;
            PropsDirty = Dirty = true;
            // Older native scenes recorded a single untyped erase for both layers.
            // A typed pick removes only that prop, leaving cover untouched.
            if (tool != "erase" || op.contains("type"))
                return;
        }
        const float radius = op.at("radius");
        const float amount = op.value("strength", 3.f) * op.value("dt", .05f);
        Dirty = PropsDirty = true;
        if (tool.starts_with("paint-") || tool == "clear" || tool == "erase")
        {
            const int channel = tool == "paint-sand" ? 0 : tool == "paint-grass" ? 1
                                                       : tool == "paint-rock"    ? 2
                                                       : tool == "paint-auto"    ? -1
                                                                                 : 3;
            const int covers = channel == 3 ? 0 : channel == 1 || channel < 0 ? 4
                                                                              : 3;
            const float rate = 1 - std::exp(-10 * amount);
            EachCell(x, z, radius, 512, [&](int i, int j, float q)
                     {
                Remember(i, j, true);
                auto* pixel = Paint.data() + 4*(j*512+i);
                const float goal = 255 * (1-glm::smoothstep(.55f,1.f,q));
                float room = 255-goal;
                if (channel>=0)
                {
                    auto& p = pixel[channel];
                    if (goal>p) p=uint8_t(std::min(255.f,std::ceil(std::lerp(float(p),goal,rate))));
                    room=255-p;
                }
                for (int c=0;c<covers;++c)
                    if (c!=channel && pixel[c]>room)
                        pixel[c]=uint8_t(channel<0 ? std::lerp(float(pixel[c]),room,rate) : room); });
            return;
        }
        if (!m_Sculpt)
        {
            m_Before = Heights;
            m_Sculpt = std::make_unique<World::Sculpt>(Heights, m_Before, Seed + 7 * (m_Stroke + 1), SavedTide);
        }
        const int reach = int(std::ceil((radius + 5 + std::hypot(op.at("dx").get<float>(), op.at("dz").get<float>())) * 4));
        Changed.add(int((x + 128) * 4) - reach, int((z + 128) * 4) - reach);
        Changed.add(int((x + 128) * 4) + reach, int((z + 128) * 4) + reach);
        m_Sculpt->Dab(tool, op.at("x"), op.at("z"), op.at("radius"), op.at("strength"), op.at("dt"), op.at("level"), op.at("dx"), op.at("dz"), World::Soil::sample(Heights, x, z));
    }

    std::string Input(const Brush& brush, std::string_view phase, float x, float y, bool shift)
    {
        if (phase == "leave" || phase == "up")
        {
            if (phase == "leave")
                Cursor = {};
            if (!m_Down)
                return {};
            m_Down = false;
            if (m_Operations.empty())
            {
                m_Recording = false;
                return {};
            }
            return Json{{"tide", SavedTide}, {"wild", Wild}, {"operations", m_Operations}}.dump();
        }
        if (Tangent <= 0)
            return {};
        const auto ray = glm::normalize(Forward + Tangent * ((x * 2 - 1) * Aspect * Right + (1 - y * 2) * Up));
        const auto hit = Eye + Intersect(ray, 900) * ray;
        const auto r = std::clamp(.04f * std::pow(15.f, brush.Size) * std::max(1.5f, Distance * Tangent), .4f, 42.f);
        if (std::abs(hit.x) > 128 || std::abs(hit.z) > 128)
        {
            Cursor = {};
            return {};
        }
        if (phase == "down")
        {
            BeginStroke();
            m_Down = true;
            m_Operations = Json::array();
            m_Last = hit;
            m_Level = hit.y;
        }
        Cursor = {hit.x, hit.z, r, m_Down ? brush.Strength : 0};
        if (!m_Down)
            return {};
        std::string tool = brush.Tool;
        const float travel = std::hypot(hit.x - m_Last.x, hit.z - m_Last.z);
        if (phase != "down" && travel < .01f && (phase != "work" || tool == "erase" || tool == "push"))
            return {};
        for (auto [name, lo, hi] : kPlace)
        {
            if (tool != name)
                continue;
            const auto scale = std::lerp(lo, hi, brush.Size);
            if (phase != "down" && travel < scale * (1.2f - brush.Density))
                return {};
            if (shift)
            {
                Emit({{"tool", "erase"}, {"type", name}, {"x", hit.x}, {"z", hit.z}, {"radius", r}});
                m_Last = hit;
                return {};
            }
            else
            {
                Emit({{"tool", tool}, {"x", hit.x}, {"z", hit.z}, {"scale", scale}, {"yaw", std::fmod(std::abs(hit.x * 19 + hit.z * 43), 6.28f)}});
                m_Last = hit;
                return {};
            }
        }
        if (shift && !tool.starts_with("paint-") && tool != "erase")
            tool = tool == "raise" ? "lower" : tool == "lower" ? "raise"
                                                               : "smooth";
        const float strength = (tool == "raise" || tool == "lower" || tool == "cliff") ? brush.Strength * std::min({3.4f * r * r, 2.7f + .75f * r, 11.f}) : tool == "push" ? .3f + .7f * brush.Strength
                                                                                                                                                                           : brush.Strength;
        const auto delta = hit - m_Last;
        const int count = std::clamp(int(std::ceil(travel / (.6f * r))), 1, 3);
        for (int i = 1; i <= count; ++i)
        {
            const auto pos = m_Last + delta * (float(i) / count);
            Json op{{"tool", tool}, {"x", pos.x}, {"z", pos.z}, {"radius", r}};
            if (tool != "erase")
                op.update({{"strength", strength}, {"dt", brush.Seconds / count}, {"level", m_Level + (tool == "cliff" ? brush.CliffHeight : 0)}, {"dx", delta.x / count}, {"dz", delta.z / count}});
            Emit(op);
        }
        m_Last = hit;
        return {};
    }

  private:
    static constexpr int Side = 16;
    static constexpr int HeightTiles = Resolution * Resolution / (Side * Side);
    struct Tile
    {
        int X, Y;
        bool Cover;
        std::array<uint8_t, Side * Side * 4> Bytes;
    };
    struct Delta
    {
        uint64_t Parent = 0, Revision = 0;
        size_t FirstObject = 0;
        std::vector<Tile> Tiles;
        std::vector<Json> Removed;
        bool HasCliffs = false;
        std::vector<World::CliffRock> Cliffs;
        World::CliffSurvey::Cleared Cleared;
        size_t Bytes() const { return Tiles.capacity() * sizeof(Tile) + Cliffs.capacity() * sizeof(World::CliffRock); }
    };
    Delta m_Current;
    uint32_t m_Stroke = 0;
    World::Field m_Before;
    std::unique_ptr<World::Sculpt> m_Sculpt;
    std::deque<Delta> m_Undo, m_Redo;
    std::bitset<HeightTiles + HeightTiles / 4> m_Visited;
    bool m_Recording = false;

    void Exchange(Tile& tile, bool swap)
    {
        auto* map = tile.Cover ? Paint.data() : reinterpret_cast<uint8_t*>(Heights.data());
        const int stride = tile.Cover ? 512 : Resolution;
        for (int row = 0; row < Side; ++row)
        {
            auto* data = map + ((tile.Y + row) * stride + tile.X) * 4;
            auto* saved = tile.Bytes.data() + row * Side * 4;
            if (swap)
                std::swap_ranges(data, data + Side * 4, saved);
            else
                std::memcpy(saved, data, Side * 4);
        }
    }
    void Remember(int x, int y, bool cover)
    {
        Changed.add(cover ? x * 2 : x, cover ? y * 2 : y);
        if (!m_Recording)
            return;
        const auto id = (cover ? HeightTiles : 0) + (y / Side) * ((cover ? 512 : Resolution) / Side) + x / Side;
        if (m_Visited.test(id))
            return;
        m_Visited.set(id);
        auto& tile = m_Current.Tiles.emplace_back();
        tile.X = x / Side * Side;
        tile.Y = y / Side * Side;
        tile.Cover = cover;
        Exchange(tile, false);
    }

    struct Placement
    {
        std::string_view Name;
        float Small, Large;
    };
    static constexpr Placement kPlace[] = {{"tree", 3.5f, 8.5f}, {"palm", 5, 11}, {"bush", .8f, 3.2f}, {"plant", .6f, 1.5f}, {"rock", .4f, 5}, {"stack", 3.8f, 12}, {"shell", .12f, .34f}};
    glm::vec3 m_Last{};
    bool m_Down = false;
    float m_Level = 0;
    Json m_Operations = Json::array();
    void Emit(const Json& operation)
    {
        m_Operations.push_back(operation);
        Apply(operation);
    }
    template <class F>
    static void EachCell(float x, float z, float radius, int size, F visit)
    {
        const float k = size / 256.f, u = (x + 128) * k - .5f, v = (z + 128) * k - .5f, r = radius * k;
        for (int j = std::max(0, int(v - r)); j <= std::min(size - 1, int(v + r + 1)); ++j)
            for (int i = std::max(0, int(u - r)); i <= std::min(size - 1, int(u + r + 1)); ++i)
            {
                const float q = std::hypot(i - u, j - v) / r;
                if (q < 1)
                    visit(i, j, q);
            }
    }
};
} // namespace GameEngine::Shadeland
