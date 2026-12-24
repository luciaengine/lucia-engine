#include "Sprite2D/SpriteFrames.h"

#include "Sprite2D/SpritePlayback.h"
#include "FileSystem/SharedFileRead.h"
#include "Logger/Logger.h"
#include "Serialization/JsonRead.h"
#include <format>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>

namespace GameEngine
{
namespace Sprite2D
{

namespace
{
using json = nlohmann::json;

} // namespace

bool SpriteFrames::Load()
{
    SetState(AssetState::Loading);
    String text;
    if (!ReadFileTextShared(GetPath(), text))
    {
        Logger::Log::Error("SpriteFrames: cannot open '{}'", GetPath().string());
        SetState(AssetState::Failed);
        return false;
    }
    return ParseJson(text);
}

bool SpriteFrames::LoadFromData(std::span<const uint8> data)
{
    SetState(AssetState::Loading);
    const std::string text(reinterpret_cast<const char*>(data.data()), data.size());
    return ParseJson(text);
}

void SpriteFrames::Unload()
{
    m_Animations.clear();
    SetState(AssetState::Unloaded);
}

bool SpriteFrames::SaveToData(Vector<uint8>& outData) const
{
    const std::string serialized = SerializeJson();
    outData.assign(serialized.begin(), serialized.end());
    return true;
}

bool SpriteFrames::SaveToFile(const std::filesystem::path& path) const
{
    if (path.empty())
        return false;
    if (const auto parent = path.parent_path(); !parent.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec)
        {
            Logger::Log::Error("SpriteFrames: cannot create directory '{}': {}", parent.string(), ec.message());
            return false;
        }
    }
    Vector<uint8> data;
    if (!SaveToData(data))
        return false;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        Logger::Log::Error("SpriteFrames: cannot open '{}' for writing", path.string());
        return false;
    }
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.flush();
    return out.good();
}

const SpriteFrameAnimation* SpriteFrames::FindAnimation(const std::string& name) const
{
    for (const auto& animation : m_Animations)
    {
        if (animation.Name == name)
            return &animation;
    }
    return nullptr;
}

SpriteFrameAnimation* SpriteFrames::FindAnimation(const std::string& name)
{
    for (auto& animation : m_Animations)
    {
        if (animation.Name == name)
            return &animation;
    }
    return nullptr;
}

SpriteFrameAnimation& SpriteFrames::AddOrReplaceAnimation(SpriteFrameAnimation animation)
{
    if (auto* existing = FindAnimation(animation.Name))
    {
        *existing = std::move(animation);
        return *existing;
    }
    m_Animations.push_back(std::move(animation));
    return m_Animations.back();
}

bool SpriteFrames::RemoveAnimation(const std::string& name)
{
    const auto it = std::find_if(m_Animations.begin(), m_Animations.end(),
                                 [&name](const SpriteFrameAnimation& anim) { return anim.Name == name; });
    if (it == m_Animations.end())
        return false;
    m_Animations.erase(it);
    return true;
}

bool SpriteFrames::SetFramePivot(const std::string& animationName, size_t frameIndex, float32 pivotX, float32 pivotY)
{
    auto* anim = FindAnimation(animationName);
    if (!anim || frameIndex >= anim->Frames.size())
        return false;
    SpriteFrame& frame = anim->Frames[frameIndex];
    frame.HasPivot = true;
    frame.PivotX = pivotX;
    frame.PivotY = pivotY;
    return true;
}

bool SpriteFrames::ClearFramePivot(const std::string& animationName, size_t frameIndex)
{
    auto* anim = FindAnimation(animationName);
    if (!anim || frameIndex >= anim->Frames.size())
        return false;
    SpriteFrame& frame = anim->Frames[frameIndex];
    frame.HasPivot = false;
    frame.PivotX = 0.5f;
    frame.PivotY = 0.5f;
    return true;
}

bool SpriteFrames::SetFrameDuration(const std::string& animationName, size_t frameIndex, float32 durationSeconds)
{
    auto* anim = FindAnimation(animationName);
    if (!anim || frameIndex >= anim->Frames.size())
        return false;
    anim->Frames[frameIndex].DurationSeconds = std::max(0.0f, durationSeconds);
    return true;
}

const SpriteFrame* SpriteFrames::Sample(const std::string& animationName, float32 timeSeconds) const
{
    const auto* animation = FindAnimation(animationName);
    if (!animation)
        return nullptr;

    const std::size_t index = SpriteFrameIndexAt(*animation, timeSeconds);
    if (index == kInvalidSpriteFrameIndex)
        return nullptr;
    return &animation->Frames[index];
}

bool SpriteFrames::ParseJson(const std::string& text)
{
    json doc;
    std::string parseError;
    if (!Serialization::ParseJson(text, doc, parseError))
        return Refuse(std::format("it is not JSON ({}); fix the text at that place", parseError));
    if (!doc.is_object())
        return Refuse("its JSON is not an object; write it as an object holding an \"animations\" array");

    m_Animations.clear();
    Serialization::JsonFieldReader reader;
    if (doc.contains("animations") && doc["animations"].is_array())
    {
        const json& animations = doc["animations"];
        for (size_t animationIndex = 0; animationIndex < animations.size(); ++animationIndex)
        {
            const json& animJson = animations[animationIndex];
            const std::string context = std::format("animations[{}].", animationIndex);
            reader.SetContext(context);
            SpriteFrameAnimation animation;
            reader.Read(animJson, "name", animation.Name);
            reader.Read(animJson, "loop", animation.Loop);
            if (animJson.is_object() && animJson.contains("frames") && animJson["frames"].is_array())
            {
                const json& frames = animJson["frames"];
                for (size_t frameIndex = 0; frameIndex < frames.size(); ++frameIndex)
                {
                    const json& frameJson = frames[frameIndex];
                    reader.SetContext(std::format("{}frames[{}].", context, frameIndex));
                    SpriteFrame frame;
                    reader.Read(frameJson, "name", frame.Name);
                    reader.Read(frameJson, "durationSeconds", frame.DurationSeconds);
                    frame.DurationSeconds = std::max(0.0f, frame.DurationSeconds);
                    if (frameJson.is_object() && frameJson.contains("textureGuid") && frameJson["textureGuid"].is_string())
                        frame.TextureGuid = GUID(frameJson["textureGuid"].get<std::string>());
                    reader.Read(frameJson, "u0", frame.U0);
                    reader.Read(frameJson, "v0", frame.V0);
                    reader.Read(frameJson, "u1", frame.U1);
                    reader.Read(frameJson, "v1", frame.V1);
                    frame.HasPivot = frameJson.contains("pivotX") || frameJson.contains("pivotY");
                    reader.Read(frameJson, "pivotX", frame.PivotX);
                    reader.Read(frameJson, "pivotY", frame.PivotY);
                    animation.Frames.push_back(std::move(frame));
                }
            }
            if (!animation.Name.empty())
                m_Animations.push_back(std::move(animation));
        }
    }
    if (reader.Refused())
        return Refuse(reader.Refusal());

    SetState(AssetState::Loaded);
    return true;
}

bool SpriteFrames::Refuse(std::string_view reason)
{
    Logger::Log::Error("SpriteFrames: '{}' is not loaded: {}", GetPath().generic_string(), reason);
    m_Animations.clear();
    SetState(AssetState::Failed);
    return false;
}

std::string SpriteFrames::SerializeJson() const
{
    json doc;
    doc["schemaVersion"] = kSchemaVersion;
    doc["assetType"] = "SpriteFrames";
    json animations = json::array();
    for (const auto& animation : m_Animations)
    {
        json animJson;
        animJson["name"] = animation.Name;
        animJson["loop"] = animation.Loop;
        json frames = json::array();
        for (const auto& frame : animation.Frames)
        {
            json frameJson{
                {"name", frame.Name},
                {"textureGuid", frame.TextureGuid.ToString()},
                {"durationSeconds", frame.DurationSeconds},
                {"u0", frame.U0},
                {"v0", frame.V0},
                {"u1", frame.U1},
                {"v1", frame.V1}
            };
            // Written only when authored, so an untrimmed sheet stays free of
            // per-frame pivot noise and keeps deferring to the component.
            if (frame.HasPivot)
            {
                frameJson["pivotX"] = frame.PivotX;
                frameJson["pivotY"] = frame.PivotY;
            }
            frames.push_back(std::move(frameJson));
        }
        animJson["frames"] = std::move(frames);
        animations.push_back(std::move(animJson));
    }
    doc["animations"] = std::move(animations);
    return doc.dump(2);
}

} // namespace Sprite2D
} // namespace GameEngine
