#pragma once

#include "AssetCore/Asset.h"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

namespace GameEngine {
namespace Animation { struct Timeline; }

// A composite timeline keeps its editable document and shares immutable tracks with runtime playback.
class TimelineAsset : public Asset
{
public:
    TimelineAsset(const GUID& guid, const std::filesystem::path& path)
        : Asset(guid, AssetType::Timeline, path) {}

    bool Load() override
    {
        std::ifstream file(GetPath());
        if (!file.is_open()) return false;
        std::stringstream ss;
        ss << file.rdbuf();
        return ParseJson(ss.str());
    }

    bool LoadFromData(std::span<const uint8> data) override
    {
        return ParseJson(std::string(reinterpret_cast<const char*>(data.data()), data.size()));
    }

    void Unload() override
    {
        SetDocument({});
    }

    const nlohmann::json& GetDocument() const { return m_Doc; }
    void SetDocument(nlohmann::json doc)
    {
        std::lock_guard lock(m_PlaybackMutex);
        m_Doc = std::move(doc);
        m_Playback.reset();
        m_PlaybackParsed = false;
    }

    /// The immutable runtime tracks for the current document. Existing readers may finish after a reload.
    SharedPtr<const Animation::Timeline> GetPlaybackTimeline() const;

private:
    bool ParseJson(const std::string& text)
    {
        try
        {
            auto doc = nlohmann::json::parse(text);
            const bool valid = doc.is_object();
            SetDocument(std::move(doc));
            return valid;
        }
        catch (const std::exception&)
        {
            SetDocument({});
            return false;
        }
    }

    nlohmann::json m_Doc;
    mutable std::mutex m_PlaybackMutex;
    mutable SharedPtr<const Animation::Timeline> m_Playback;
    mutable bool m_PlaybackParsed = false;
};

} // namespace GameEngine
