#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor::LucAi
{
struct SubtitleCue
{
    float StartSeconds = 0.0f;
    float EndSeconds = 0.0f;
    std::string Text;
};

struct SubtitleTrack
{
    std::string Language; // e.g. "default", "en", "es", "fr", "und"
    std::string Label;    // Human-readable name for UI dropdowns
    bool Embedded = false;
    std::vector<SubtitleCue> Cues;
};

struct SubtitleTrackSet
{
    std::vector<SubtitleTrack> Tracks;

    bool Empty() const { return Tracks.empty(); }
    const SubtitleTrack* FindByLanguage(std::string_view language) const;
    std::string_view ActiveText(std::string_view language, float timeSeconds) const;
};

/// Parses an SRT or WebVTT document string into time-sorted cues with HTML tags stripped.
std::vector<SubtitleCue> ParseSubtitleText(std::string_view content);

/// Parses a single `.srt` or `.vtt` file on disk.
std::vector<SubtitleCue> LoadSubtitleFile(const std::filesystem::path& file);

/// Maps an ISO 639-1/639-2 code or stem suffix into a display label (e.g. "en" -> "English").
std::string FormatSubtitleLanguageLabel(std::string_view language);

/// Discovers sidecar subtitle files next to `mediaPath`:
///   `<stem>.srt` / `<stem>.vtt` (language "default")
///   `<stem>.<lang>.srt` / `<stem>.<lang>.vtt` (language "<lang>")
/// When `includeEmbedded` is true, also reads embedded text subtitle streams via FFmpeg.
/// Results are cached by file path, size, and modification time.
SubtitleTrackSet LoadSubtitlesForMedia(const std::filesystem::path& mediaPath,
                                       bool includeEmbedded = true);

/// Looks up the active cue text in a single track at `timeSeconds`.
std::string_view FindActiveCueText(const SubtitleTrack& track, float timeSeconds);
} // namespace GameEngine::Editor::LucAi
