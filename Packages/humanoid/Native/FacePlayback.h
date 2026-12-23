#pragma once

#include "DnaProvider.h"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <string_view>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine::Humanoid
{
struct FaceClip
{
    std::string Name;
    float Rate = 30;
    std::vector<std::string> Names;
    std::vector<std::vector<float>> Tracks;

    bool Load(const nlohmann::json& clip)
    {
        if (!clip.is_object() || !clip.contains("name") || !clip["name"].is_string() ||
            !clip.contains("fps") || !clip["fps"].is_number() || !clip.contains("tracks") ||
            !clip["tracks"].is_object() || clip["tracks"].empty() || clip["tracks"].size() > 1024)
            return false;
        FaceClip next;
        next.Name = clip["name"].get<std::string>();
        next.Rate = clip["fps"].get<float>();
        if (next.Name.empty() || next.Name.size() > 96 || !(next.Rate >= 1 && next.Rate <= 240))
            return false;
        for (const auto& [name, values] : clip["tracks"].items())
        {
            if (name.empty() || !values.is_array() || values.empty() || values.size() > 216000 ||
                (!next.Tracks.empty() && values.size() != next.Tracks.front().size()))
                return false;
            auto& track = next.Tracks.emplace_back();
            for (const auto& v : values)
            {
                if (!v.is_number() || !(std::abs(v.get<float>()) <= 4.f))
                    return false;
                track.push_back(v.get<float>());
            }
            next.Names.push_back(name);
        }
        *this = std::move(next);
        return true;
    }

    std::vector<size_t> KeyFrames(size_t capacity) const
    {
        if (Tracks.empty() || Tracks.front().empty() || capacity < 2)
            return {};
        const size_t count = Tracks.front().size();
        std::vector<size_t> keys{0};
        if (count > 1)
            keys.push_back(count-1);
        // Subdivide the interval whose linear reconstruction misses the
        // largest control excursion. Recompute only the two new intervals.
        struct Interval { size_t First, Last, Peak; float Error; };
        std::vector<Interval> intervals;
        auto inspect = [&](size_t a,size_t b) {
            if (b <= a+1)
                return;
            Interval interval{a,b,a,0};
            for (const auto& track : Tracks)
                for (size_t i = a+1; i < b; ++i)
                {
                    const float t = float(i-a)/float(b-a);
                    const float error = std::abs(track[i]-std::lerp(track[a],track[b],t));
                    if (error > interval.Error)
                    {
                        interval.Peak = i;
                        interval.Error = error;
                    }
                }
            if (interval.Error > .00001f)
                intervals.push_back(interval);
        };
        if (count <= capacity)
        {
            keys.resize(count);
            for (size_t i = 0; i < count; ++i)
                keys[i] = i;
            return keys;
        }
        inspect(0,count-1);
        while (!intervals.empty() && keys.size() < capacity)
        {
            const auto peak = std::max_element(intervals.begin(),intervals.end(),
                [](auto a,auto b) { return a.Error < b.Error; });
            const auto range = *peak;
            intervals.erase(peak);
            keys.push_back(range.Peak);
            inspect(range.First,range.Peak);
            inspect(range.Peak,range.Last);
        }
        std::sort(keys.begin(),keys.end());
        return keys;
    }

    float Duration() const { return Tracks.empty() ? 0.f : float(Tracks.front().size()) / Rate; }

    std::vector<float> Sample(float time) const
    {
        std::vector<float> result;
        if (Tracks.empty() || Tracks.front().empty() || Tracks.size() != Names.size() ||
            !std::isfinite(time) || !(Rate > 0.f))
            return result;
        const size_t count = Tracks.front().size();
        for (const auto& track : Tracks)
            if (track.size() != count)
                return result;
        const auto last = count - 1;
        const float frame = std::clamp(time * Rate, 0.f, float(last));
        const auto index = size_t(frame);
        // Opposing facial actions have separate unipolar weights. Extrapolating
        // a negative sticky-lip or blink curve drives the opposite action twice.
        constexpr std::string_view prefix = "ctrl_expressions";
        for (size_t i = 0; i < Tracks.size(); ++i)
        {
            const auto& track = Tracks[i];
            const float value = std::lerp(track[index], track[std::min(index + 1, last)], frame - float(index));
            const auto& name = Names[i];
            const bool expression = name.size() > prefix.size() &&
                (name[prefix.size()] == '.' || name[prefix.size()] == '_') &&
                std::equal(prefix.begin(), prefix.end(), name.begin(),
                           [](char a, unsigned char b) { return a == std::tolower(b); });
            result.push_back(expression ? std::clamp(value, 0.f, 1.f) : value);
        }
        return result;
    }
};

struct FacePlayback
{
    std::vector<FaceClip> Clips;
    size_t Selected = 0;
    float Time = 0;
    float Speed = 1.f;
    std::array<std::vector<DnaPoint>, 4> Pose;
    bool Active = false;

    bool Evaluate(void* player, PosePlayer sample)
    {
        if (!player || !sample || Selected >= Clips.size())
            return false;
        const auto& clip = Clips[Selected];
        auto values = clip.Sample(Time);
        if (values.empty() || values.size() != clip.Names.size())
        {
            Active = false;
            return false;
        }
        std::vector<const char*> names;
        for (const auto& name : clip.Names)
            names.push_back(name.c_str());
        auto receive = [](void* context, size_t mesh, const DnaPoint* points, size_t count) {
            auto& pose = static_cast<FacePlayback*>(context)->Pose;
            if (mesh >= pose.size() || !points || !count || count > 1000000)
                return false;
            pose[mesh].assign(points, points + count);
            return true;
        };
        Active = sample(player, names.data(), values.data(), values.size(), this, receive);
        return Active;
    }
};
}
