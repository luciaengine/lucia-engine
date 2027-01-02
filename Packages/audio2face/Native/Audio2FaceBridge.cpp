#include "Audio2FaceBridge.h"

#include "Audio2FaceFormantSolver.h"

#include "Animation/Facial/FacialChannel.h"
#include "Mathematics/Interpolation.h"
#include "Types/FormatNumber.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace GameEngine::Audio2Face
{
namespace
{

using Animation::FacialChannel;
using Animation::FacialPose;

struct JsonValue
{
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind Type = Kind::Null;
    double NumVal = 0.0;
    std::string StrVal;
    std::vector<JsonValue> ArrVal;
    std::unordered_map<std::string, JsonValue> ObjVal;

    const JsonValue* Find(const std::string& key) const
    {
        if (Type != Kind::Object) return nullptr;
        const auto it = ObjVal.find(key);
        return (it != ObjVal.end()) ? &it->second : nullptr;
    }
};

class JsonParser
{
  public:
    explicit JsonParser(std::string_view src) : m_Src(src) {}

    bool Parse(JsonValue& out, std::string* outError)
    {
        SkipWs();
        return ParseValue(out, outError);
    }

  private:
    void SkipWs()
    {
        while (m_Pos < m_Src.size() && std::isspace(static_cast<unsigned char>(m_Src[m_Pos])))
            ++m_Pos;
    }

    bool Fail(std::string* outError, const char* msg) const
    {
        if (outError) *outError = msg;
        return false;
    }

    bool ParseString(std::string& out, std::string* outError)
    {
        if (m_Pos >= m_Src.size() || m_Src[m_Pos] != '"')
            return Fail(outError, "Expected JSON string");
        ++m_Pos;
        out.clear();
        while (m_Pos < m_Src.size())
        {
            const char c = m_Src[m_Pos++];
            if (c == '"') return true;
            if (c == '\\')
            {
                if (m_Pos >= m_Src.size()) return Fail(outError, "Truncated escape");
                out.push_back(m_Src[m_Pos++]);
            }
            else
            {
                out.push_back(c);
            }
        }
        return Fail(outError, "Unterminated JSON string");
    }

    bool ParseNumber(double& out, std::string* outError)
    {
        const size_t start = m_Pos;
        if (m_Pos < m_Src.size() && (m_Src[m_Pos] == '-' || m_Src[m_Pos] == '+')) ++m_Pos;
        while (m_Pos < m_Src.size() && std::isdigit(static_cast<unsigned char>(m_Src[m_Pos]))) ++m_Pos;
        if (m_Pos < m_Src.size() && m_Src[m_Pos] == '.')
        {
            ++m_Pos;
            while (m_Pos < m_Src.size() && std::isdigit(static_cast<unsigned char>(m_Src[m_Pos]))) ++m_Pos;
        }
        if (m_Pos < m_Src.size() && (m_Src[m_Pos] == 'e' || m_Src[m_Pos] == 'E'))
        {
            ++m_Pos;
            if (m_Pos < m_Src.size() && (m_Src[m_Pos] == '-' || m_Src[m_Pos] == '+')) ++m_Pos;
            while (m_Pos < m_Src.size() && std::isdigit(static_cast<unsigned char>(m_Src[m_Pos]))) ++m_Pos;
        }
        if (m_Pos == start) return Fail(outError, "Expected number");
        try
        {
            out = std::stod(std::string(m_Src.substr(start, m_Pos - start)));
        }
        catch (...)
        {
            return Fail(outError, "Invalid number");
        }
        return true;
    }

    bool ParseValue(JsonValue& out, std::string* outError)
    {
        SkipWs();
        if (m_Pos >= m_Src.size()) return Fail(outError, "Unexpected end of JSON");
        const char ch = m_Src[m_Pos];
        if (ch == '{')
        {
            out.Type = JsonValue::Kind::Object;
            ++m_Pos;
            SkipWs();
            if (m_Pos < m_Src.size() && m_Src[m_Pos] == '}') { ++m_Pos; return true; }
            while (m_Pos < m_Src.size())
            {
                SkipWs();
                std::string key;
                if (!ParseString(key, outError)) return false;
                SkipWs();
                if (m_Pos >= m_Src.size() || m_Src[m_Pos] != ':') return Fail(outError, "Expected ':'");
                ++m_Pos;
                JsonValue val;
                if (!ParseValue(val, outError)) return false;
                out.ObjVal.emplace(std::move(key), std::move(val));
                SkipWs();
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == ',') { ++m_Pos; continue; }
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == '}') { ++m_Pos; return true; }
                return Fail(outError, "Expected ',' or '}'");
            }
            return Fail(outError, "Unterminated object");
        }
        if (ch == '[')
        {
            out.Type = JsonValue::Kind::Array;
            ++m_Pos;
            SkipWs();
            if (m_Pos < m_Src.size() && m_Src[m_Pos] == ']') { ++m_Pos; return true; }
            while (m_Pos < m_Src.size())
            {
                JsonValue elem;
                if (!ParseValue(elem, outError)) return false;
                out.ArrVal.push_back(std::move(elem));
                SkipWs();
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == ',') { ++m_Pos; continue; }
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == ']') { ++m_Pos; return true; }
                return Fail(outError, "Expected ',' or ']'");
            }
            return Fail(outError, "Unterminated array");
        }
        if (ch == '"')
        {
            out.Type = JsonValue::Kind::String;
            return ParseString(out.StrVal, outError);
        }
        if (m_Src.substr(m_Pos, 4) == "true") { out.Type = JsonValue::Kind::Bool; m_Pos += 4; return true; }
        if (m_Src.substr(m_Pos, 5) == "false") { out.Type = JsonValue::Kind::Bool; m_Pos += 5; return true; }
        if (m_Src.substr(m_Pos, 4) == "null") { out.Type = JsonValue::Kind::Null; m_Pos += 4; return true; }
        out.Type = JsonValue::Kind::Number;
        return ParseNumber(out.NumVal, outError);
    }

    std::string_view m_Src;
    size_t m_Pos = 0u;
};

} // namespace

EnvelopeLipSyncProvider::EnvelopeLipSyncProvider(float gain)
    : m_Gain((std::isfinite(gain) && gain > 0.0f) ? gain : 1.0f)
{
}

bool EnvelopeLipSyncProvider::Evaluate(const AudioPcmFrame& frame, FacialPose& outPose)
{
    outPose.Reset();
    if (frame.Samples.empty() || frame.ChannelCount == 0u || frame.SampleRateHz == 0u)
        return false;

    double sumSq = 0.0;
    size_t finiteCount = 0u;
    for (float sample : frame.Samples)
    {
        if (!std::isfinite(sample))
            continue;
        const double clamped = static_cast<double>(std::clamp(sample, -1.0f, 1.0f));
        sumSq += clamped * clamped;
        ++finiteCount;
    }

    if (finiteCount == 0u)
        return false;

    const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(finiteCount)));
    const float openness = Math::Clamp01(rms * m_Gain);
    outPose.SetWeight(FacialChannel::JawOpen, openness);
    outPose.SetWeight(FacialChannel::MouthFunnel, openness * 0.35f);
    outPose.Clamp();
    return true;
}

Audio2FaceEvaluator::Audio2FaceEvaluator(float smoothing)
    : m_Smoothing(std::isfinite(smoothing) ? Math::Clamp01(smoothing) : 0.0f)
{
    m_CurrentPose.Reset();
}

bool Audio2FaceEvaluator::Update(IAudio2FaceProvider& provider,
                                 const AudioPcmFrame& frame,
                                 FacialPose& outPose)
{
    FacialPose target;
    if (!provider.Evaluate(frame, target))
    {
        outPose = m_CurrentPose;
        return false;
    }

    target.Clamp();
    FacialPose::Blend(target, m_CurrentPose, m_Smoothing, m_CurrentPose);
    outPose = m_CurrentPose;
    return true;
}

void Audio2FaceEvaluator::Reset()
{
    m_CurrentPose.Reset();
}

std::string SerializeAudio2FaceRequestJson(const AudioPcmFrame& frame,
                                           const std::array<float, 10>& emotionWeights)
{
    std::string out;
    out.reserve(512u + std::min<size_t>(frame.Samples.size(), 2048u) * 9u);
    out += "{\"sampleRateHz\":";
    out += std::to_string(frame.SampleRateHz);
    out += ",\"channelCount\":";
    out += std::to_string(frame.ChannelCount);
    out += ",\"emotion\":{";
    for (size_t i = 0u; i < kEmotionChannelCount; ++i)
    {
        if (i > 0u)
            out += ',';
        out += '"';
        out += EmotionChannelToString(static_cast<Audio2EmotionChannel>(i));
        out += "\":";
        const float w = std::isfinite(emotionWeights[i]) ? Math::Clamp01(emotionWeights[i]) : 0.0f;
        out += FormatFixedPlaces(w, 5);
    }
    out += "},\"samples\":[";
    const size_t limit = std::min<size_t>(frame.Samples.size(), 2048u);
    for (size_t i = 0u; i < limit; ++i)
    {
        if (i > 0u)
            out += ',';
        const float s = std::isfinite(frame.Samples[i]) ? std::clamp(frame.Samples[i], -1.0f, 1.0f) : 0.0f;
        out += FormatFixedPlaces(s, 5);
    }
    out += "]}";
    return out;
}

std::string SerializeAudio2FaceRequestJson(const AudioPcmFrame& frame,
                                           const Audio2EmotionWeights& emotion)
{
    return SerializeAudio2FaceRequestJson(frame, emotion.ToArray());
}

std::string SerializeFacialPoseJson(const FacialPose& pose, float timestampSeconds)
{
    std::string out;
    out.reserve(1400u);
    out += "{\"t\":";
    out += FormatFixedPlaces(std::isfinite(timestampSeconds) ? timestampSeconds : 0.0f, 5);
    out += ",\"blendshapes\":{";
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
    {
        if (i > 0u)
            out += ',';
        const auto ch = static_cast<FacialChannel>(i);
        out += '"';
        out += Animation::FacialChannelToString(ch);
        out += "\":";
        const float w = std::isfinite(pose.Weights[i]) ? Math::Clamp01(pose.Weights[i]) : 0.0f;
        out += FormatFixedPlaces(w, 5);
    }
    out += "}}";
    return out;
}

std::string SerializeFacialPoseStreamJson(std::span<const FacialPose> frames, float fps)
{
    const float safeFps = (std::isfinite(fps) && fps > 0.0f) ? fps : 30.0f;
    std::string out;
    out.reserve(128u + frames.size() * 1400u);
    out += "{\"fps\":";
    out += FormatFixedPlaces(safeFps, 4);
    out += ",\"channelCount\":";
    out += std::to_string(FacialPose::kChannelCount);
    out += ",\"frameCount\":";
    out += std::to_string(frames.size());
    out += ",\"frames\":[";
    for (size_t i = 0u; i < frames.size(); ++i)
    {
        if (i > 0u)
            out += ',';
        out += SerializeFacialPoseJson(frames[i], static_cast<float>(i) / safeFps);
    }
    out += "]}";
    return out;
}

std::string SerializeFacialPoseStreamCsv(std::span<const FacialPose> frames, float fps)
{
    const float safeFps = (std::isfinite(fps) && fps > 0.0f) ? fps : 30.0f;
    std::string out;
    out.reserve(1024u + frames.size() * 440u);
    out += "time";
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
    {
        out += ',';
        out += Animation::FacialChannelToString(static_cast<FacialChannel>(i));
    }
    out += '\n';

    for (size_t f = 0u; f < frames.size(); ++f)
    {
        out += FormatFixedPlaces(static_cast<float>(f) / safeFps, 5);
        for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        {
            out += ',';
            const float w = std::isfinite(frames[f].Weights[i]) ? Math::Clamp01(frames[f].Weights[i]) : 0.0f;
            out += FormatFixedPlaces(w, 5);
        }
        out += '\n';
    }
    return out;
}

bool ExportFacialPoseStreamFile(const std::filesystem::path& outputPath,
                                std::span<const FacialPose> frames,
                                float fps,
                                bool asCsv,
                                std::string* outError)
{
    if (outputPath.empty())
    {
        if (outError) *outError = "Output path is empty";
        return false;
    }

    std::error_code ec;
    if (outputPath.has_parent_path())
        std::filesystem::create_directories(outputPath.parent_path(), ec);

    const std::string payload = asCsv
        ? SerializeFacialPoseStreamCsv(frames, fps)
        : SerializeFacialPoseStreamJson(frames, fps);

    std::ofstream out(outputPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        if (outError) *outError = "Could not open output file for writing";
        return false;
    }
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    if (!out.good())
    {
        if (outError) *outError = "Failed while writing export file";
        return false;
    }
    return true;
}

bool ParseAudio2FaceResponseJson(std::string_view json,
                                 FacialPose& outPose,
                                 std::string* outError)
{
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root, outError) || root.Type != JsonValue::Kind::Object)
        return false;

    const JsonValue* mapObj = root.Find("blendshapes");
    if (!mapObj || mapObj->Type != JsonValue::Kind::Object)
        mapObj = &root;

    outPose.Reset();
    size_t matched = 0u;
    for (const auto& [name, val] : mapObj->ObjVal)
    {
        if (val.Type != JsonValue::Kind::Number)
            continue;
        if (const auto ch = Animation::FacialChannelFromStringInsensitive(name))
        {
            outPose.SetWeight(*ch, static_cast<float>(val.NumVal));
            ++matched;
        }
    }
    outPose.Clamp();
    if (matched == 0u)
    {
        if (outError) *outError = "No recognized facial blendshape channels in JSON payload";
        return false;
    }
    return true;
}

RemoteAudio2FaceProvider::RemoteAudio2FaceProvider(Audio2FaceEndpointConfig config,
                                                   IAudio2FaceProvider* fallbackProvider)
    : m_Config(std::move(config)), m_Fallback(fallbackProvider)
{
}

bool RemoteAudio2FaceProvider::Evaluate(const AudioPcmFrame& frame, FacialPose& outPose)
{
    m_UsedRemoteLastCall = false;
    if (m_Config.Enabled && !m_Config.EndpointUrl.empty() && m_Transport)
    {
        const std::string req = SerializeAudio2FaceRequestJson(frame, m_Config.Emotion);
        std::string resp;
        std::string err;
        if (m_Transport(m_Config.EndpointUrl, req, resp, err))
        {
            if (ParseAudio2FaceResponseJson(resp, outPose, &err))
            {
                m_UsedRemoteLastCall = true;
                return true;
            }
        }
    }

    IAudio2FaceProvider* local = m_Fallback ? m_Fallback : &m_DefaultFallback;
    return local->Evaluate(frame, outPose);
}

} // namespace GameEngine::Audio2Face
