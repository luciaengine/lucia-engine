#pragma once
// Adapted from xikhar/shadeland world/terrain.js (MIT, Shikhar 2026). See ../Licenses/LICENSE.txt.
#include "Island.h"
#include "IslandCascades.h"
#include "IslandGrowth.h"
#include "IslandHighlands.h"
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
    bool Alpine = false;
    float Bearing = 0, BaseBearing = 0, BaseTide = 0;
    std::vector<uint8_t> OriginalPaint;
    std::vector<World::Stream> Streams;
    bool WaterDirty = true, LakesDirty = true;
    int DuneStrokes = 0;
    bool Authored() const { return Seed == 1 && !Alpine; }
    void Generate(uint32_t seed, bool alpine = false, float bearing = 0, float tide = 0)
    {
        if (seed != Seed || Alpine != alpine || (alpine && (BaseBearing != bearing || BaseTide != tide)))
        {
            if (Original.empty())
            {
                Original = Base;
                OriginalPaint = BasePaint;
            }
            Seed = seed;
            Alpine = alpine;
            BaseBearing = bearing;
            BaseTide = tide;
            if (alpine)
                World::Highlands(Base, BasePaint, seed, bearing, tide);
            else
            {
                Base = seed == 1 ? Original : World::SeedMap(seed).Generate();
                BasePaint = OriginalPaint;
            }
        }
        SavedTide = tide;
        Reset();
        if (!Authored())
            World::Habitats(Surface(), Base, {0, 0, 1023, 1023}, false, Objects).Populate(seed + (alpine ? 1000000 : 0), Cliffs);
        if (alpine)
        {
            World::Drainage map(Heights);
            map.Basins(Paint);
            Objects.erase(std::remove_if(Objects.begin(), Objects.end(), [&](const Json& item)
                                         {
                const auto& kind=item.at("tool");
                if(kind=="palm")return true;
                if(kind!="tree"&&kind!="plant"&&kind!="bush")return false;
                float x=item.at("x"),z=item.at("z");
                int i=std::clamp(int(x+128),0,255),j=std::clamp(int(z+128),0,255);
                return map.Wet[j*256+i]||Height(x,z)>17||Paint[4*(j*1024+i*2)]>70; }),
                          Objects.end());
        }
    }
    World::Soil Surface() const { return {Heights, Paint, SavedTide}; }
    void BeginStroke()
    {
        m_Sculpt.reset();
        m_Visited.reset();
        m_Current = {};
        m_RouteArea.reset();
        m_Pouring = false;
        m_OldPaint.clear();
        m_Eroding = false;
        m_WindSand = true;
        m_StrokeBearing = Bearing;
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
        if (stroke.HasStreams)
            Streams.swap(stroke.Streams);
        if (stroke.Dunes)
            DuneStrokes += undo ? -1 : 1;
        LakesDirty |= !stroke.Tiles.empty();
        WaterDirty |= stroke.HasStreams || LakesDirty;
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
        Dirty |= !target.back().Tiles.empty() || PropsDirty;
        return true;
    }

    void Reset()
    {
        m_Sculpt.reset();
        m_Stroke = 0;
        DuneStrokes = 0;
        m_Undo.clear();
        m_Redo.clear();
        m_Recording = false;
        Streams.clear();
        WaterDirty = LakesDirty = true;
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
        if (!m_OldPaint.empty())
        {
            m_Before = Heights;
            m_Current.Dunes = true;
            ++DuneStrokes;
            World::Dunes(Heights, Seed, m_StrokeBearing, Paint, m_OldPaint);
        }
        if (m_Sculpt || m_Eroding || !m_OldPaint.empty())
        {
            World::Extent area;
            if (m_Sculpt)
                area = m_Sculpt->Finish();
            else
                for (int i = 0; i < Resolution * Resolution; ++i)
                    if (Heights[i] != m_Before[i])
                        area.add(i % Resolution, i / Resolution);
            WaterDirty = LakesDirty = true;
            m_Sculpt.reset();
            // The final slope sweep can travel outside the brush footprint.
            // Save the original bytes of every tile it reached for undo.
            Changed.merge(area);
            m_RouteArea.merge(area);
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
        RefreshWaterfalls();
        LakesDirty |= !m_Current.Tiles.empty();
        WaterDirty |= LakesDirty;
        m_Recording = false;
    }
    void Replay(const Json& stroke)
    {
        SavedTide = stroke.value("tide", 0.f);
        Wild = stroke.value("wild", .5f);
        BeginStroke();
        // Older sand strokes only changed cover. Do not reshape those beaches on load.
        m_WindSand = stroke.contains("bearing");
        m_StrokeBearing = stroke.value("bearing", BaseBearing);
        const size_t existing = Streams.size();
        for (const auto& op : stroke.at("operations"))
            Apply(op);
        // Keep authored bends on load unless an older channel crosses sand.
        // This only changes the derived geometry, never the saved operations.
        for (size_t i = existing; i < Streams.size(); ++i)
        {
            auto& stream = Streams[i];
            auto& path = stream.Points;
            if (path.empty() || Height(path.front().x, path.front().y) <= SavedTide)
                continue;
            if (Surface().beachAt(path.front().x, path.front().y) ||
                std::adjacent_find(path.begin(), path.end(), [&](auto a, auto b) { return CrossesBeach(a, b); }) != path.end())
            {
                path = TraceWaterfall(path.front());
                stream.Downhill = true;
            }
        }
        Finish();
    }
    void Apply(const Json& op)
    {
        const auto tool = op.at("tool").get<std::string>();
        const float x = op.at("x"), z = op.at("z");
        if (tool == "erode")
        {
            if (!m_Eroding)
            {
                m_Before = Heights;
                World::Drainage(Heights).Erode(Heights, SavedTide);
                m_Eroding = true;
            }
            return;
        }
        if (tool == "waterfall")
        {
            RememberStreams();
            double radius = op.at("radius");
            if (op.at("remove").get<bool>())
                std::erase_if(Streams, [&](const auto& path)
                {
                    if (!path.Intersects({x, z}, radius))
                        return false;
                    // Preserve terrain sculpted since this channel was cut.
                    for (const auto& cell : path.Bed)
                        if (Heights[cell.Index] == cell.After)
                            SetBed(cell.Index, cell.Before);
                    return true;
                });
            else
            {
                if (op.at("start").get<bool>())
                {
                    m_Pouring = Streams.size() < 24;
                    if (!m_Pouring)
                        return;
                    Streams.push_back({radius * 2, {}, op.value("downhill", false)});
                }
                if (m_Pouring && Streams.back().Points.size() < 256)
                {
                    auto& stream = Streams.back();
                    stream.Points.emplace_back(x, z);
                    if (stream.Downhill && stream.Points.size() >= 2 && op.value("channel", false))
                        CutInlet(stream);
                }
            }
            WaterDirty = true;
            return;
        }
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
            if (m_WindSand && tool == "paint-sand" && m_OldPaint.empty())
                m_OldPaint = Paint;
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
                if (channel != 3)
                    m_RouteArea.add(i * 2, j * 2);
                auto* pixel = Paint.data() + 4*(j*512+i);
                const float goal = 255 * (1-glm::smoothstep(.55f,1.f,q));
                float room = 255-goal;
                if (channel>=0)
                {
                    auto& p = pixel[channel];
                    if (goal>p) p=uint8_t(std::min(255.f,std::ceil(std::lerp(float(p),goal,rate))));
                    room = static_cast<float>(255 - p);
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
        const int i = int((x + 128) * 4), j = int((z + 128) * 4);
        const World::Extent area{i - reach, j - reach, i + reach, j + reach};
        Changed.merge(area);
        m_RouteArea.merge(area);
        m_Sculpt->Dab(tool, op.at("x"), op.at("z"), op.at("radius"), op.at("strength"), op.at("dt"), op.at("level"), op.at("dx"), op.at("dz"), World::Soil::sample(Heights, x, z));
    }

    std::string Input(const Brush& brush, std::string_view phase, float x, float y, bool shift)
    {
        if (brush.Placement)
            *brush.Placement = {};
        if (phase == "leave" || phase == "up")
        {
            if (phase == "up" && m_Down && std::string_view(brush.Tool) == "waterfall")
                Input(brush, "release", x, y, shift);
            if (phase == "leave")
                Cursor = {};
            if (!m_Down)
                return {};
            m_Down = false;
            if (m_Current.HasStreams && !m_Operations.empty() && m_Operations.front()["tool"] == "waterfall" &&
                (Streams == m_Current.Streams || (!m_Remove && m_Operations.size() < 2)))
            {
                Streams.swap(m_Current.Streams);
                WaterDirty = true;
                m_Operations.clear();
            }
            if (m_Operations.empty())
            {
                m_Recording = false;
                return {};
            }
            Json stroke{{"tide", SavedTide}, {"wild", Wild}, {"operations", m_Operations}};
            if (!m_OldPaint.empty())
                stroke["bearing"] = m_StrokeBearing;
            return stroke.dump();
        }
        if (Tangent <= 0)
            return {};
        const auto ray = glm::normalize(Forward + Tangent * ((x * 2 - 1) * Aspect * Right + (1 - y * 2) * Up));
        const auto hit = Eye + Intersect(ray, 900) * ray;
        const bool falls = std::string_view(brush.Tool) == "waterfall";
        const auto r = falls ? .4f * std::pow(15.f, brush.Size) : std::clamp(.04f * std::pow(15.f, brush.Size) * std::max(1.5f, Distance * Tangent), .4f, 42.f);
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
            m_Remove = shift;
            m_Width = r * 2;
        }
        Cursor = {hit.x, hit.z, r, m_Down ? brush.Strength : 0};
        if (!m_Down)
            return {};
        std::string tool = brush.Tool;
        const float travel = std::hypot(hit.x - m_Last.x, hit.z - m_Last.z);
        if (falls)
        {
            if (m_Remove)
            {
                if (phase != "down" && travel < .01f)
                    return {};
                Emit({{"tool", tool}, {"x", hit.x}, {"z", hit.z}, {"radius", m_Width * .5f}, {"start", phase == "down"}, {"remove", true}});
            }
            else if (phase == "down" || Height(m_Last.x, m_Last.z) <= SavedTide)
                PaintSource(hit.x, hit.z);
            else if (Height(hit.x, hit.z) > SavedTide)
            {
                // Sample along the lip at brush spacing, independent of how
                // many pointer events arrive. Never bridge two banks.
                const float spacing = m_Width * .95f;
                if (travel < spacing)
                    return {};
                const auto step = (hit - m_Last) * (spacing / travel);
                const int count = int(travel / spacing);
                for (int i = 0; i < count && Streams.size() < 24; ++i)
                {
                    m_Last += step;
                    PaintSource(m_Last.x, m_Last.z);
                }
                return {};
            }
            m_Last = hit;
            return {};
        }
        if (phase != "down" && travel < .01f && (phase != "work" || tool == "erase" || tool == "push"))
            return {};
        if (tool == "preset")
        {
            const float scale = std::exp2(3.f * (brush.Size - Brush{}.Size));
            const float spacing = shift ? .6f * r : brush.Spacing * scale * (1.2f - brush.Density);
            if (phase != "down" && travel < spacing)
                return {};
            const float height = Height(hit.x, hit.z);
            if (brush.Placement && (shift || (height >= Tide && std::abs(hit.y - height) < .1f)))
            {
                const float yaw = std::fmod(std::abs(hit.x * 19 + hit.z * 43), 6.28f);
                *brush.Placement = {{hit.x, height, -hit.z}, r, scale, yaw, shift};
                m_Last = hit;
            }
            return {};
        }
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
        if (brush.Placement && tool == "erase")
            *brush.Placement = {{hit.x, hit.y, -hit.z}, r, 1, 0, true};
        for (int i = 1; i <= count; ++i)
        {
            const auto pos = m_Last + delta * (float(i) / count);
            Json op{{"tool", tool}, {"x", pos.x}, {"z", pos.z}, {"radius", r}};
            if (tool != "erase")
                op.update({{"strength", strength}, {"dt", brush.Seconds / count}, {"level", m_Level + (tool == "cliff" ? brush.CliffHeight : 0)}, {"dx", delta.x / count}, {"dz", delta.z / count}});
            Emit(op);
        }
        RefreshWaterfalls();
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
        bool HasStreams = false, Dunes = false;
        std::vector<World::Stream> Streams;
        bool HasCliffs = false;
        std::vector<World::CliffRock> Cliffs;
        World::CliffSurvey::Cleared Cleared;
        size_t Bytes() const
        {
            auto bytes = Tiles.capacity() * sizeof(Tile) + Cliffs.capacity() * sizeof(World::CliffRock);
            for (const auto& path : Streams)
                bytes += (path.Points.capacity() + path.Inlet.capacity()) * sizeof(glm::dvec2) +
                         path.Bed.capacity() * sizeof(World::Stream::Cut);
            return bytes;
        }
    };
    bool m_Pouring = false;
    bool m_Remove = false, m_Eroding = false, m_WindSand = false;
    float m_Width = 0, m_StrokeBearing = 0;
    std::vector<uint8_t> m_OldPaint;
    Delta m_Current;
    World::Extent m_RouteArea;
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
    // Inside a height texel the bilinear surface along a straight segment is
    // quadratic. Its derivative is linear, so checking both ends of each
    // interval catches even a narrow ridge between two downhill samples.
    bool Descends(glm::dvec2 from, glm::dvec2 to) const
    {
        const auto delta = to - from;
        double start = 0;
        auto at = [&](double t) {
            const auto p = from + t * delta;
            return World::Soil::sample(Heights, p.x, p.y);
        };
        double h = at(0);
        const auto grid = (from + 128.) * 4. - .5;
        auto crossing = [&](int axis) {
            const double speed = delta[axis] * 4.;
            if (speed == 0.)
                return 1.;
            const double edge = speed > 0 ? std::floor(grid[axis]) + 1. : std::ceil(grid[axis]) - 1.;
            return (edge - grid[axis]) / speed;
        };
        double x = crossing(0), z = crossing(1);
        while (start < 1.)
        {
            const double end = std::min({1., x, z});
            const double mid = at((start + end) * .5), next = at(end);
            if (4 * mid > 3 * h + next + 1e-9 || 4 * mid < h + 3 * next - 1e-9)
                return false;
            if (end == 1.)
                break;
            if (end == x)
                x += .25 / std::abs(delta.x);
            if (end == z)
                z += .25 / std::abs(delta.y);
            h = next;
            start = end;
        }
        return true;
    }

    void SetBed(int index, float value)
    {
        Remember(index % Resolution, index / Resolution, false);
        Heights[index] = value;
        Dirty = PropsDirty = WaterDirty = true;
    }

    size_t WetReach(const World::Stream& stream) const
    {
        auto previous = stream.Points.front();
        size_t count = 0;
        for (auto p : stream.Inlet)
        {
            if (CrossesBeach(previous, p) || !Descends(p, previous))
                break;
            previous = p;
            ++count;
        }
        return count;
    }

    // Follow the ridge behind the painted lip. Prefer a long shallow run
    // with room for both banks over building an embankment across a valley.
    void CutInlet(World::Stream& stream)
    {
        const auto lip = stream.Points.front();
        const auto back = lip - stream.Points[1];
        const auto soil = Surface();
        const double level = soil.heightAt(lip.x, lip.y);
        if (glm::length(back) < .01 || level < SavedTide + 2.2 || soil.beachAt(lip.x, lip.y, .1))
            return;
        const double width = stream.BrookRadius();
        const int length = int(4 * (3.7 + 3.2 * width));
        // Each earlier bed owns its edited cells until erased. A wide dab
        // can add another outlet without stacking earthworks on that bed.
        auto occupied = [&](glm::dvec2 p, int index)
        {
            for (const auto& other : Streams)
            {
                if (&other == &stream)
                    continue;
                if (other.Intersects(p, .36) ||
                    std::ranges::binary_search(other.Bed, index, {}, &World::Stream::Cut::Index))
                    return true;
            }
            return false;
        };
        const double heading = std::atan2(back.y, back.x);
        const double bend = World::hash2(int(lip.x * 8), int(lip.y * 8), 37) < .5 ? -.33 : .33;
        auto turn = [&](double s) { return bend * width * std::sin(s * 1.21) * World::smoothstep(0., 1., s); };
        double best = 0.;
        glm::dvec2 axis{};
        int count = 0;
        for (int k = -10; k <= 10; ++k)
        {
            const double angle = heading + k * World::Tau / 48;
            const glm::dvec2 along(std::cos(angle), std::sin(angle)), side(along.y, -along.x);
            double cost = .09 * std::abs(k) + (width < .45 ? .34 * std::abs(k) : 0.);
            for (int i = 1; i <= length; ++i)
            {
                const double s = i * .25;
                const auto p = lip + s * along + turn(s) * side;
                const double h = soil.heightAt(p.x, p.y);
                if (occupied(p, -1) || h < std::max(SavedTide + 2.15, level - 1.6) || h > level + s * 1.15 + .7 ||
                    soil.beachAt(p.x, p.y, .1) || soil.beachAt(p.x + width * side.x, p.y + width * side.y, .1) ||
                    soil.beachAt(p.x - width * side.x, p.y - width * side.y, .1))
                    break;
                cost += .08 * std::abs(h - level - .32 * s);
                if (s - cost > best)
                {
                    best = s - cost;
                    count = i;
                    axis = along;
                }
            }
        }
        if (count < 10)
            return;
        const glm::dvec2 side(axis.y, -axis.x);
        const double run = count * .25;
        for (int i = 1; i <= count; ++i)
            stream.Inlet.push_back(lip + (i * .25) * axis + turn(i * .25) * side);
        const auto spring = stream.Inlet.back();
        const double rise = World::clamp(soil.heightAt(spring.x, spring.y) - level - .18, run * .24, run);
        // Keep the shelves uneven and pitch them toward the next drop.
        // A flat shelf can trap the downhill tracer after a later sculpt.
        const double first = run * .29, second = run * .68;
        const auto center = lip + .5 * run * axis;
        const auto uphill = glm::normalize(back);
        // EachCell visits in increasing index order for the overlap search.
        EachCell(center.x, center.y, run * .5 + width * 2 + 1.5, Resolution, [&](int x, int z, float)
        {
            const glm::dvec2 p(x * .25 - 127.875, z * .25 - 127.875);
            const double s = glm::dot(p - lip, axis);
            const bool edge = glm::length(p - lip) < .36;
            if ((!edge && s <= 0.) || s > run + 1.35)
                return;
            const double d = std::abs(glm::dot(p - lip, side) - turn(s));
            const double bank = width * (.94 + .10 * std::sin(2.3 * (run - s)));
            const double weight = (1. - World::smoothstep(bank + .32, bank + 1.27, d)) *
                                  (1. - World::smoothstep(run + .34, run + 1.35, s));
            if (weight <= 0. || soil.heightAt(p.x, p.y) <= SavedTide + 2.1 || soil.beachAt(p.x, p.y, .1))
                return;
            const double profile = .14 * s / run + .49 * World::smoothstep(first - .17, first + .15, s) +
                                   .37 * World::smoothstep(second - .16, second + .19, s);
            const double shoulder = World::smoothstep(bank * .64, bank + .32, d);
            // At a bend one height texel can support both sides of the
            // lip. Keep the shared edge level and feather the outer shoulder.
            const double upstream = glm::dot(p - lip, uphill);
            const double target = level + (rise * profile + shoulder * (.42 + .08 * std::sin(4.1 * s))) *
                                            World::smoothstep(-.05, .32, upstream);
            const int index = z * Resolution + x;
            if (occupied(p, index))
                return;
            const float before = Heights[index];
            // Do not turn the low side of a cliff into a vertical wall.
            const float after = edge && s <= 0. ? std::min(before, float(level)) :
                before + World::clamp(target - before, -2.6, 2.6) * weight * World::smoothstep(-.8, -.25, upstream);
            if (before == after)
                return;
            stream.Bed.push_back({index, before, after});
            SetBed(index, after);
        });
        // Bilinear sampling can pick up a changed neighbor even across the
        // lip. Keep the original route if there is no safe room to cut.
        stream.Wet = WetReach(stream);
        if (stream.Wet < 8 || std::adjacent_find(stream.Points.begin(), stream.Points.end(),
                [&](auto a, auto b) { return !Descends(a, b) || CrossesBeach(a, b); }) != stream.Points.end())
        {
            for (const auto& cell : stream.Bed)
                Heights[cell.Index] = cell.Before;
            stream.Inlet.clear();
            stream.Bed.clear();
            stream.Wet = 0;
        }
    }

    void RememberStreams()
    {
        if (!m_Current.HasStreams)
        {
            m_Current.Streams = Streams;
            m_Current.HasStreams = true;
        }
    }

    void RefreshWaterfalls()
    {
        if (m_RouteArea.x0 > m_RouteArea.x1 || Streams.empty())
            return;
        // Test the original route throughout the stroke. Preview dabs can
        // divert it outside the brush before the final slope sweep settles.
        const glm::dvec2 low = glm::dvec2(m_RouteArea.x0, m_RouteArea.z0) * .25 - 128.;
        const glm::dvec2 high = glm::dvec2(m_RouteArea.x1, m_RouteArea.z1) * .25 - 128.;
        for (size_t i = 0; i < Streams.size(); ++i)
        {
            auto& stream = Streams[i];
            const auto& original = m_Current.HasStreams ? m_Current.Streams[i] : stream;
            if (original.Points.empty())
                continue;
            // Include the longest routing probe and cover filtering around
            // each point, so opening a blocked outlet also wakes the source.
            const double reach = 6.75 + .5 * original.Width + original.Inlet.size() * .25;
            if (std::ranges::none_of(original.Points, [&](auto p) {
                    return p.x >= low.x - reach && p.x <= high.x + reach &&
                           p.y >= low.y - reach && p.y <= high.y + reach;
                }))
                continue;
            auto next = TraceWaterfall(original.Points.front());
            WaterDirty = true;
            const auto wet = WetReach(original);
            if (next != stream.Points || wet != stream.Wet)
            {
                RememberStreams();
                stream.Wet = wet;
                stream.Points = std::move(next);
                stream.Downhill = true;
            }
        }
    }

    bool CrossesBeach(glm::dvec2 from, glm::dvec2 to) const
    {
        const auto soil = Surface();
        // The procedural turf edge has finer detail than the painted map.
        // Check it at higher resolution only when descending into the shore.
        const int density = soil.heightAt(to.x, to.y) < SavedTide + 2.1 ? 64 : 16;
        const int steps = std::max(1, int(std::ceil(glm::length(to - from) * density)));
        for (int i = 1; i <= steps; ++i)
        {
            const auto p = glm::mix(from, to, double(i) / steps);
            if (soil.heightAt(p.x, p.y) < SavedTide)
                break;
            if (soil.beachAt(p.x, p.y, .1))
                return true;
        }
        return false;
    }

    void PaintSource(float x, float z)
    {
        if (Streams.size() >= 24 || Height(x, z) <= SavedTide)
            return;
        // Resolve submillimeter ray error at a crest to the sample line.
        auto snap = [](float p) {
            const float line = std::round(p * 4.f - .5f) * .25f + .125f;
            return std::abs(line - p) < .001f ? line : p;
        };
        const glm::dvec2 center(snap(x), snap(z));
        const auto covered = [&](glm::dvec2 p) {
            return std::ranges::any_of(Streams, [&](const auto& stream) { return stream.Intersects(p, .42 * m_Width); });
        };
        if (covered(center) || Surface().beachAt(center.x, center.y))
            return;

        auto path = TraceWaterfall(center);
        const auto height = [&](glm::dvec2 p) { return World::Soil::sample(Heights, p.x, p.y); };
        const double level = height(center);
        const double radius = m_Width * .5;
        // A small divot under the cursor can hide a spillway still inside
        // the painted area. Keep the center unless its flow stalls at the lip.
        if (height(path.back()) > SavedTide + .001 && level - height(path.back()) < .25 &&
            glm::length(center - path.back()) < radius)
        {
            double best = .25;
            for (int i = 0; i < 16; ++i)
            {
                const double angle = World::Tau * i / 16;
                const glm::dvec2 source = glm::vec2(center + .5 * radius * glm::dvec2(std::cos(angle), std::sin(angle)));
                if (std::abs(height(source) - level) > .35 || height(source) <= SavedTide || covered(source))
                    continue;
                auto outlet = TraceWaterfall(source);
                const double drop = height(source) - height(outlet.back());
                if (drop > best)
                {
                    path = std::move(outlet);
                    best = drop;
                }
            }
        }
        if (path.size() < 2)
            return;
        Emit({{"tool", "waterfall"}, {"x", path.front().x}, {"z", path.front().y}, {"radius", radius},
              {"start", true}, {"remove", false}, {"downhill", true}});
        for (size_t i = 1; i < path.size(); ++i)
        {
            Json operation{{"tool", "waterfall"}, {"x", path[i].x}, {"z", path[i].y}, {"radius", radius}, {"start", false}, {"remove", false}};
            // Deform only after the whole course is known. A bend may double
            // back into the area behind the lip.
            if (i + 1 == path.size())
                operation["channel"] = true;
            Emit(operation);
        }
    }

    std::vector<glm::dvec2> TraceWaterfall(glm::dvec2 from) const
    {
        std::vector<glm::dvec2> path{from};
        if (Surface().beachAt(from.x, from.y, .1))
            return path;
        // Follow the fall line of the edited surface. Prefer a continuous
        // current on similar slopes, but allow a ravine to turn the flow.
        const auto height = [&](glm::dvec2 p) { return World::Soil::sample(Heights, p.x, p.y); };
        glm::dvec2 previous{};
        for (int point = 1; point < 256; ++point)
        {
            const double level = height(from);
            if (level <= SavedTide + 1e-5)
                break;
            glm::dvec2 best{};
            double bestScore = 0.;
            const auto consider = [&](glm::dvec2 candidate) {
                // Use the precision of the saved stroke for routing too.
                const glm::dvec2 p = glm::vec2(candidate);
                if (std::max(std::abs(p.x), std::abs(p.y)) >= 127.875)
                    return;
                const double drop = level - height(p);
                if (drop <= 1e-6)
                    return;
                const double score = drop * (1. + .4 * glm::dot(previous, glm::normalize(p - from)));
                if (score > bestScore && Descends(from, p) && !CrossesBeach(from, p))
                {
                    bestScore = score;
                    best = p;
                }
            };
            // Longer probes find the edge of a flat shelf. Shorter ones
            // follow bends. Every intervening texel must be level or downhill.
            for (double step : {1.5, 3., 6., .75, .375, .1875})
            {
                for (int i = 0; i < 48; ++i)
                {
                    const double angle = World::Tau * i / 48;
                    consider(from + glm::dvec2(std::cos(angle), std::sin(angle)) * step);
                }
                if (bestScore > 0.)
                    break;
            }
            if (bestScore == 0.)
            {
                // A narrow gully can turn exactly at a texel boundary.
                // Reach its edges and corners without overshooting the bed.
                const auto cell = glm::floor(from * 4. - .5) * .25 + .125;
                for (double u : {cell.x, from.x, cell.x + .25})
                    for (double v : {cell.y, from.y, cell.y + .25})
                        consider({u, v});
            }
            if (bestScore == 0.)
                break;
            const bool sea = height(best) <= SavedTide;
            if (sea)
            {
                auto above = from;
                for (int i = 0; i < 20; ++i)
                {
                    const auto mid = .5 * (above + best);
                    if (height(mid) > SavedTide)
                        above = mid;
                    else
                        best = mid;
                }
                best = glm::vec2(best);
            }
            if (glm::length(best - from) < 1e-5)
                break;
            path.push_back(best);
            if (sea)
                break;
            previous = glm::normalize(best - from);
            from = best;
        }
        return path;
    }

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
