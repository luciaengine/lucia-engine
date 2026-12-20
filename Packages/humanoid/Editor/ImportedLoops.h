#pragma once

#include "GlbBuilder.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Humanoid
{
/// Bake corrections once into private sampler streams so every player sees the same keys.
class ImportedLoops : private GlbBuilder
{
    using Json = nlohmann::json;
    using Quaternion = Mathematics::Quaternion;

    // glTF permits any JSON value in extras. Leave a non-object root intact.
    static auto& MetadataOwner(auto& model)
    {
        if (model.contains("extras") && !model.at("extras").is_object() &&
            model.contains("asset") && model.at("asset").is_object())
            return model.at("asset");
        return model;
    }

    // Accumulate across moving channels so a single reversing joint at the
    // top of its swing does not decide the direction of the whole pose.
    struct Seam
    {
        double Range = 0;
        double Gap = 0;
        double Incoming = 0;
        double Outgoing = 0;
        double Alignment = 0;

        bool Continuous() const
        {
            // Require a near return, visible movement on both sides and
            // directions within 60 degrees. A return to rest is not enough.
            return Gap < .04 * Range && Incoming > .0025 * Range && Outgoing > .0025 * Range &&
                   Alignment > .5 * std::sqrt(Incoming * Outgoing);
        }
    };

    struct Track
    {
        size_t Sampler = 0;
        std::string Type;
        std::vector<float> Times;
        std::vector<float> Values;
        size_t Width = 0;
        bool Rotation = false;
        bool Cubic = false;
        bool Translation = false;

        size_t Stride() const { return Width * (Cubic ? 3 : 1); }
        size_t Offset(size_t key) const { return key * Stride() + (Cubic ? Width : 0); }

        Quaternion Orientation(size_t key) const
        {
            const float* p = Values.data() + Offset(key);
            return Quaternion(p[3], p[0], p[1], p[2]).Normalized();
        }

        float Distance(size_t a, size_t b) const
        {
            const float* x = Values.data() + Offset(a);
            const float* y = Values.data() + Offset(b);
            float difference = 0, opposite = 0;
            for (size_t c = 0; c < Width; ++c)
            {
                difference = std::max(difference, std::abs(x[c] - y[c]));
                if (Rotation)
                    opposite = std::max(opposite, std::abs(x[c] + y[c]));
            }
            return Rotation ? std::min(difference, opposite) : difference;
        }

        // A displacement that carries the character across the scene must
        // survive the wrap. Preserve directed travel even on unnamed roots.
        bool Travels() const
        {
            if (!Translation)
                return false;
            const size_t last = Times.size() - 1;
            for (size_t c = 0; c < Width; ++c)
            {
                float path = 0;
                for (size_t i = 1; i <= last; ++i)
                    path += std::abs(Values[Offset(i) + c] - Values[Offset(i - 1) + c]);
                if (std::abs(Values[Offset(last) + c] - Values[Offset(0) + c]) > std::max(.00001f, .5f * path))
                    return true;
            }
            return false;
        }

        enum class CycleEvidence { Inconclusive, Repeating, DifferentEndPose };

        void MeasureSeam(Seam& seam, float peak) const
        {
            const size_t last = Times.size() - 1;
            const float span = .05f * (Times.back() - Times.front());
            // Use elapsed time rather than key indices for unevenly sampled clips.
            const auto displacement = [&](size_t end, float time, size_t c) {
                const auto it = std::lower_bound(Times.begin() + 1, Times.end(), time);
                const size_t b = it - Times.begin();
                const size_t a = b - 1;
                const float t = (time - Times[a]) / (Times[b] - Times[a]);
                const auto value = [&](size_t key) {
                    const bool flip = Rotation && glm::dot(Orientation(0).GetGLM(), Orientation(key).GetGLM()) < 0.f;
                    return (flip ? -1.f : 1.f) * Values[Offset(key) + c];
                };
                return std::lerp(value(a), value(b), t) - value(end);
            };
            const double gap = Distance(0, last);
            seam.Range += double(peak) * peak;
            seam.Gap += gap * gap;
            if (Times.size() < 5)
                return;
            for (size_t c = 0; c < Width; ++c)
            {
                const double incoming = -displacement(last, Times.back() - span, c);
                const double outgoing = displacement(0, Times.front() + span, c);
                seam.Incoming += incoming * incoming;
                seam.Outgoing += outgoing * outgoing;
                seam.Alignment += incoming * outgoing;
            }
        }

        CycleEvidence AssessMotion(Seam& seam) const
        {
            if (Travels())
                return CycleEvidence::Inconclusive;

            // Require a second complete excursion, not just a return to rest.
            const size_t half = Times.size() / 2;
            float peak = 0, mismatch = 0;
            for (size_t i = 0; i < half; ++i)
            {
                peak = std::max(peak, Distance(0, i));
                mismatch = std::max(mismatch, Distance(i, i + half));
            }
            if (Times.size() >= 9 && peak > .001f && mismatch < .15f * peak)
                return CycleEvidence::Repeating;

            // An isolated repeating limb cannot establish a cycle if another
            // joint ends more than halfway through its range from the start.
            for (size_t i = half; i < Times.size(); ++i)
                peak = std::max(peak, Distance(0, i));
            if (peak > .001f && Distance(0, Times.size() - 1) > .5f * peak)
                return CycleEvidence::DifferentEndPose;
            if (peak > .001f)
                MeasureSeam(seam, peak);
            return CycleEvidence::Inconclusive;
        }

        // A stitched cycle can reset facing inside the clip as well as at
        // its ends. Require an isolated turn over 90 degrees in one short
        // sample, with much slower motion on either side.
        bool HasCut(size_t key) const
        {
            if (!Rotation || Times[key] - Times[key - 1] > .08f)
                return false;
            const auto before = Orientation(key - 1);
            const auto after = Orientation(key);
            return std::abs(glm::dot(before.GetGLM(), after.GetGLM())) < .707107f &&
                   std::abs(glm::dot(before.GetGLM(), Orientation(key - 2).GetGLM())) > .98f &&
                   std::abs(glm::dot(after.GetGLM(), Orientation(key + 1).GetGLM())) > .98f;
        }

        void Blend(size_t left, size_t right, float window)
        {
            const auto delta = Rotation ? Orientation(right) * Orientation(left).Conjugated() : Quaternion::Identity();
            const auto* a = Values.data() + Offset(left);
            const auto* b = Values.data() + Offset(right);
            std::vector<float> difference(Width);
            for (size_t c = 0; c < Width; ++c)
                difference[c] = b[c] - a[c];
            const bool wrap = right == 0;
            const float halfStep = wrap ? 0.f : .5f * (Times[right] - Times[left]);
            const auto begin = std::lower_bound(Times.begin(), Times.end(), Times[left] - window);
            const size_t first = wrap ? 0 : static_cast<size_t>(begin - Times.begin());
            for (size_t i = first; i < Times.size(); ++i)
            {
                const bool before = wrap ? Times[i] > (Times.back() + Times.front()) * .5f : i <= left;
                const float distance = (before ? Times[left] - Times[i] : Times[i] - Times[right]) + halfStep;
                if (distance >= window)
                {
                    if (!wrap && !before)
                        break;
                    continue;
                }
                const float weight = Math::SmoothStep(-window, window, -distance);
                float* key = Values.data() + Offset(i);
                if (Rotation)
                {
                    const auto adjustment = Quaternion::Slerp(Quaternion::Identity(),
                                                              before ? delta : delta.Conjugated(), weight);
                    SetRotation(i, (adjustment * Orientation(i)).Normalized());
                }
                else
                {
                    for (size_t c = 0; c < Width; ++c)
                        key[c] += (before ? weight : -weight) * difference[c];
                }
            }
        }

        void SetRotation(size_t key, const Quaternion& value)
        {
            const auto& q = value.GetGLM();
            float* output = Values.data() + Offset(key);
            output[0] = q.x;
            output[1] = q.y;
            output[2] = q.z;
            output[3] = q.w;
        }

        bool RepairHold(size_t key, float window)
        {
            if (Translation)
            {
                const float adjacent = std::max(Distance(key - 2, key - 1), Distance(key, key + 1));
                if (Distance(key - 1, key) <= std::max(.001f, 2.f * adjacent))
                    return false;
                Blend(key - 1, key, window);
                return true;
            }
            if (!Rotation || Distance(key - 1, key) > .001f)
                return false;
            const auto from = Orientation(key - 2);
            const auto to = Orientation(key + 1);
            const float span = Times[key + 1] - Times[key - 2];
            for (size_t i : {key - 1, key})
                SetRotation(i, Quaternion::Slerp(from, to, (Times[i] - Times[key - 2]) / span));
            return true;
        }

        bool Close(const std::vector<float>& cuts, const std::vector<size_t>& holds)
        {
            if (Travels())
                return false;
            const size_t last = Times.size() - 1;
            const float window = std::min(.28f, (Times.back() - Times.front()) * .25f);
            bool changed = false;
            for (size_t key : holds)
                changed |= RepairHold(key, window);
            for (float time : cuts)
            {
                const auto it = std::lower_bound(Times.begin(), Times.end(), time);
                if (it == Times.end() || *it != time || it == Times.begin())
                    continue;
                const size_t key = it - Times.begin();
                if (Distance(key - 1, key) <= 1.e-5f || Times[key] - Times[key - 1] > .08f)
                    continue;
                Blend(key - 1, key, window);
                changed = true;
            }
            if (Distance(0, last) <= 1.e-5f)
                return changed;
            Blend(last, 0, window);
            // Cubic values sit between their incoming and outgoing tangents.
            // At the seam both tangents must describe one velocity.
            if (Cubic)
            {
                const float sign = Rotation && glm::dot(Orientation(0).GetGLM(), Orientation(last).GetGLM()) < 0.f
                                       ? -1.f : 1.f;
                for (size_t c = 0; c < Width; ++c)
                {
                    auto& incoming = Values[last * Stride() + c];
                    auto& outgoing = Values[2 * Width + c];
                    outgoing = (sign * incoming + outgoing) * .5f;
                    incoming = sign * outgoing;
                }
            }
            return true;
        }
    };

    static bool Cycle(const Json& clip, const std::vector<Track>& tracks)
    {
        if (clip.contains("extras"))
        {
            const auto& extras = clip.at("extras");
            if (extras.contains("loop") && extras.at("loop").is_boolean())
                return extras.at("loop").get<bool>();
        }
        const auto name = clip.value("name", "");
        const auto lower = ToLowerAscii(name);
        // A transition can mention two cycles and contain a repeating limb.
        // Classify it before either signal can trigger a loop correction.
        if (lower.find("->") != std::string::npos || lower.find("=>") != std::string::npos ||
            lower.find("→") != std::string::npos)
            return false;

        std::string words;
        // Split camel case and acronym boundaries such as IdleToRun and IDLEToRun.
        for (size_t i = 0; i < name.size(); ++i)
        {
            if (i && name[i] != lower[i] &&
                (name[i - 1] == lower[i - 1] ||
                 (i + 1 < name.size() && IsAsciiLetter(name[i + 1]) && name[i + 1] == lower[i + 1])))
                words.push_back(' ');
            if (name[i] == '2' && i && i + 1 < name.size() &&
                !IsAsciiDigit(name[i - 1]) && !IsAsciiDigit(name[i + 1]))
                words += " 2 ";
            else
                words.push_back(IsAsciiLetter(name[i]) ? lower[i] : ' ');
        }
        bool recognized = false;
        bool previousMotion = false;
        bool numericLink = false;
        for (const auto word : Split(words, ' '))
        {
            if (word.empty())
                continue;
            if (word == "to")
                return false;
            if (word == "2")
            {
                numericLink = previousMotion;
                continue;
            }
            for (const char* action : {"attack", "jump", "land", "death", "die", "hit", "sit", "stand", "start",
                                       "stop", "end", "enter", "exit", "throw", "punch", "kick", "reload", "oneshot",
                                       "transition", "shot", "rise", "fall", "open", "close", "turn"})
                if (word.starts_with(action))
                    return false;
            // Only treat 2 as a connector between motions. Walk_02 and Run_2_Loop
            // are common ways of numbering takes.
            previousMotion = false;
            for (const char* motion : {"walk", "walking", "run", "running", "jog", "jogging", "sprint", "idle",
                                       "swim", "strafe", "breathe", "trot", "gallop", "crawl", "walkjog"})
                previousMotion |= word == motion;
            if (numericLink && previousMotion)
                return false;
            numericLink = false;
            recognized |= previousMotion || word == "cycle" || word == "loop" || word == "looping" ||
                          word == "locomotion";
        }
        if (recognized)
            return true;
        Seam seam;
        bool repeats = false;
        for (const auto& track : tracks)
        {
            const auto motion = track.AssessMotion(seam);
            if (motion == Track::CycleEvidence::DifferentEndPose)
                return false;
            repeats |= motion == Track::CycleEvidence::Repeating;
        }
        return repeats || seam.Continuous();
    }

    bool Read(const Json& accessor, size_t components, std::vector<float>& values) const
    {
        if (accessor.at("componentType") != 5126 || accessor.contains("sparse"))
            return false;
        const auto& view = m_Model.at("bufferViews").at(accessor.at("bufferView").get<size_t>());
        if (view.value("buffer", 0u) != 0 || view.contains("extensions"))
            return false;
        const size_t start = view.value("byteOffset", size_t{0});
        const size_t length = view.at("byteLength").get<size_t>();
        const size_t offset = accessor.value("byteOffset", size_t{0});
        const size_t bytes = components * sizeof(float);
        const size_t stride = view.value("byteStride", bytes);
        const size_t count = accessor.at("count").get<size_t>();
        if (start > m_Data.size() || length > m_Data.size() - start || stride < bytes || !count ||
            offset > length || length - offset < bytes || count - 1 > (length - offset - bytes) / stride)
            return false;
        values.resize(count * components);
        for (size_t i = 0; i < count; ++i)
            std::memcpy(values.data() + i * components, m_Data.data() + start + offset + i * stride, bytes);
        return std::ranges::all_of(values, [](float x) { return std::isfinite(x); });
    }

    bool Load(const Json& sampler, const std::string& path, Track& track) const
    {
        const auto interpolation = sampler.value("interpolation", "LINEAR");
        if (interpolation != "LINEAR" && interpolation != "CUBICSPLINE")
            return false;
        const auto& accessors = m_Model.at("accessors");
        const auto& input = accessors.at(sampler.at("input").get<size_t>());
        const auto& output = accessors.at(sampler.at("output").get<size_t>());
        track.Cubic = interpolation == "CUBICSPLINE";
        track.Rotation = path == "rotation";
        track.Translation = path == "translation";
        if (!track.Rotation && !track.Translation && path != "scale" && path != "weights")
            return false;
        track.Type = path == "weights" ? "SCALAR" : track.Rotation ? "VEC4" : "VEC3";
        const size_t components = path == "weights" ? 1 : track.Rotation ? 4 : 3;
        if (input.at("type") != "SCALAR" || output.at("type") != track.Type ||
            !Read(input, 1, track.Times) || track.Times.size() < 3 ||
            !Read(output, components, track.Values))
            return false;
        const size_t samples = track.Times.size() * (track.Cubic ? 3 : 1);
        track.Width = track.Values.size() / samples;
        if (!track.Width || track.Values.size() % samples || (path != "weights" && track.Width != components))
            return false;
        for (size_t i = 0; i < track.Times.size(); ++i)
        {
            if (i && track.Times[i] <= track.Times[i - 1])
                return false;
            if (track.Rotation && !std::isfinite(track.Orientation(i).GetGLM().w))
                return false;
        }
        return true;
    }

    // Distinguish an isolated repeated pose from a planted limb, an
    // authored hold, or a pause on a single curve. A turning root may
    // continue moving while the rest of the pose stalls for one key.
    static bool RepeatedPose(const std::vector<Track>& tracks, size_t key)
    {
        const auto& times = tracks.front().Times;
        if (times[key + 1] - times[key - 2] > .24f)
            return false;
        int stalled = 0, moving = 0;
        for (const auto& track : tracks)
        {
            if (!track.Rotation)
                continue;
            if (track.Distance(key - 1, key) > .001f)
                ++moving;
            else if (track.Distance(key - 2, key - 1) > .003f && track.Distance(key, key + 1) > .003f)
                ++stalled;
        }
        return stalled >= 4 && moving <= 1;
    }

    void Correct(Json& clip, size_t clipIndex)
    {
        std::vector<Track> tracks;
        auto& samplers = clip.at("samplers");
        std::vector<bool> seen(samplers.size());
        std::vector<size_t> travelingNodes;
        bool synchronized = true;
        bool canTrim = true;
        for (const auto& channel : clip.at("channels"))
        {
            Track track;
            track.Sampler = channel.at("sampler").get<size_t>();
            if (track.Sampler >= seen.size() || seen[track.Sampler])
                continue;
            seen[track.Sampler] = true;
            const auto& target = channel.at("target");
            if (!Load(samplers.at(track.Sampler), target.at("path").get<std::string>(), track))
            {
                synchronized = false;
                continue;
            }
            const size_t last = track.Times.size() - 1;
            if (track.Travels())
                travelingNodes.push_back(target.at("node").get<size_t>());
            synchronized &= tracks.empty() || track.Times == tracks.front().Times;
            canTrim &= last >= 3 &&
                       track.Times[last] - track.Times[last - 1] <= 1.1f * (track.Times[last - 1] - track.Times[last - 2]) &&
                       track.Distance(last, last - 1) <= 1.e-6f &&
                       track.Distance(0, last) <= 1.e-5f;
            tracks.push_back(std::move(track));
        }
        if (tracks.empty() || !Cycle(clip, tracks))
            return;

        // Keep the heading of a traveling root, including samplers shared
        // with another node. Leave the clip clock intact in this case.
        if (!travelingNodes.empty())
        {
            for (const auto& channel : clip.at("channels"))
            {
                const auto& target = channel.at("target");
                if (target.at("path") == "rotation" &&
                    std::ranges::find(travelingNodes, target.at("node").get<size_t>()) != travelingNodes.end())
                {
                    const size_t sampler = channel.at("sampler").get<size_t>();
                    std::erase_if(tracks, [sampler](const Track& track) { return track.Sampler == sampler; });
                }
            }
            canTrim = false;
        }

        // Only remove a single duplicate terminal sample on a common clock.
        // Leave intentional holds and unsynchronized tracks alone.
        canTrim &= synchronized && std::ranges::any_of(tracks, [](const Track& track) {
            const size_t last = track.Times.size() - 1;
            return track.Distance(last - 2, last - 1) > 1.e-5f;
        });
        std::vector<float> cuts;
        for (const auto& track : tracks)
            for (size_t key = 2; key + 1 < track.Times.size(); ++key)
                if (track.HasCut(key))
                    cuts.push_back(track.Times[key]);
        std::ranges::sort(cuts);
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        std::vector<size_t> holds;
        if (synchronized)
        {
            const size_t count = tracks.front().Times.size() - (canTrim ? 1 : 0);
            for (size_t key = 2; key + 1 < count; ++key)
                if (RepeatedPose(tracks, key))
                    holds.push_back(key);
        }
        int time = -1;
        for (auto& track : tracks)
        {
            auto& sampler = samplers.at(track.Sampler);
            const auto sourceInput = sampler.at("input");
            const auto sourceOutput = sampler.at("output");
            if (canTrim)
            {
                track.Times.pop_back();
                track.Values.resize(track.Values.size() - track.Stride());
                if (time < 0)
                {
                    time = Buffer(track.Times, "SCALAR", 5126);
                    auto& accessor = m_Model["accessors"][time];
                    accessor["min"] = {track.Times.front()};
                    accessor["max"] = {track.Times.back()};
                }
                sampler["input"] = time;
            }
            if (!track.Close(cuts, holds) && !canTrim)
                continue;
            sampler["output"] = Buffer(track.Values, track.Type.c_str(), 5126,
                                       track.Type == "SCALAR" ? 1 : track.Width);
            // Keep both streams in the GLB. Undo only needs the JSON bindings,
            // and switching back never re-samples the already corrected keys.
            MetadataOwner(m_Model)["extras"]["luciaLoopStreams"].push_back(
                {clipIndex, track.Sampler, sourceInput, sourceOutput, sampler.at("input"), sampler.at("output")});
            m_Changed = true;
        }
    }

    bool m_Changed = false;

public:
    static bool Enabled(const Json& model)
    {
        const auto& owner = MetadataOwner(model);
        const auto extras = owner.find("extras");
        return extras == owner.end() || !extras->contains("luciaAutoFixLoops") ||
               extras->at("luciaAutoFixLoops") != false;
    }

    static bool Switch(CharacterDocument& doc, bool enabled)
    {
        const auto& owner = MetadataOwner(doc.Model);
        if (owner.contains("extras") && !owner.at("extras").is_object())
            return false;
        ImportedLoops out;
        out.m_Model = doc.Model;
        auto& extras = MetadataOwner(out.m_Model)["extras"];
        if (extras.contains("luciaLoopStreams"))
        {
            out.m_Data = doc.Binary.substr(8);
            try
            {
                const auto& streams = extras.at("luciaLoopStreams");
                if (!streams.is_array())
                    return false;
                for (const auto& pair : streams)
                {
                    if (!pair.is_array() || pair.size() != 6)
                        return false;
                    auto& clip = out.m_Model.at("animations").at(pair[0].get<size_t>());
                    auto& sampler = clip.at("samplers").at(pair[1].get<size_t>());
                    const size_t from = enabled ? 2 : 4;
                    const size_t to = enabled ? 4 : 2;
                    if (sampler.at("input") != pair[from] || sampler.at("output") != pair[from + 1])
                        return false;
                    sampler["input"] = pair[to];
                    sampler["output"] = pair[to + 1];
                    const auto& channels = clip.at("channels");
                    const auto channel = std::ranges::find_if(channels, [&](const Json& value) {
                        return value.at("sampler") == pair[1];
                    });
                    Track track;
                    if (channel == channels.end() ||
                        !out.Load(sampler, channel->at("target").at("path").get<std::string>(), track))
                        return false;
                }
            }
            catch (const Json::exception&)
            {
                return false;
            }
        }
        if (enabled)
            extras.erase("luciaAutoFixLoops");
        else
            extras["luciaAutoFixLoops"] = false;
        doc.Model = std::move(out.m_Model);
        return true;
    }

    static void Apply(CharacterDocument& doc)
    {
        const auto& owner = MetadataOwner(doc.Model);
        if (owner.contains("extras") && (!owner.at("extras").is_object() ||
                                         owner.at("extras").contains("luciaLoopStreams")))
            return;
        if (!doc.Model.contains("buffers") || !doc.Model.at("buffers").is_array() ||
            !doc.Model.contains("animations") || doc.Binary.size() < 8 ||
            doc.Binary.compare(4, 4, "BIN\0", 4) != 0 || doc.Model.at("buffers").size() != 1 ||
            doc.Model.at("buffers")[0].contains("uri"))
            return;
        ImportedLoops out;
        out.m_Model = doc.Model;
        out.m_Data = doc.Binary.substr(8);
        try
        {
            auto& clips = out.m_Model.at("animations");
            for (size_t i = 0; i < clips.size(); ++i)
                out.Correct(clips.at(i), i);
        }
        catch (const Json::exception&)
        {
            return;
        }
        if (out.m_Changed)
            doc = out.FinishGlb();
    }
};
}
