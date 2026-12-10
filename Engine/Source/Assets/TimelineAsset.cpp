#include "Assets/TimelineAsset.h"

#include "Animation/AnimationTimeline.h"
#include "Animation/TimelineSerializer.h"
#include "Logger/Logger.h"

namespace GameEngine
{
SharedPtr<const Animation::Timeline> TimelineAsset::GetPlaybackTimeline() const
{
    std::lock_guard lock(m_PlaybackMutex);
    if (!m_PlaybackParsed)
    {
        auto playback = MakeShared<Animation::Timeline>();
        try
        {
            if (Animation::LoadTimelineFromJson(m_Doc, *playback))
                m_Playback = std::move(playback);
        }
        catch (const nlohmann::json::exception& error)
        {
            Logger::Log::Warning("Timeline playback could not read {}: {}", GetPath().string(), error.what());
        }
        m_PlaybackParsed = true;
    }
    return m_Playback;
}
}
