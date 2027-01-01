#include "SubtitleTrack.h"

#include "FileSystem/SharedFileRead.h"
#include "Types/FlatMap.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "Video/VideoPlayer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <system_error>

namespace GameEngine::Editor::LucAi
{
namespace
{
std::string ToLowerAscii(std::string_view text)
{
    std::string out(text);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string StripMarkup(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    bool inTag = false;
    for (char ch : text)
    {
        if (ch == '\r')
            continue;
        if (ch == '<')
        {
            inTag = true;
            continue;
        }
        if (inTag)
        {
            if (ch == '>')
                inTag = false;
            continue;
        }
        out.push_back(ch);
    }
    return std::string(TrimWhitespaceView(out));
}

bool ParseTimestamp(std::string_view raw, float& outSeconds)
{
    raw = TrimWhitespaceView(raw);
    if (raw.empty())
        return false;
    // Strip trailing cue settings (e.g. WebVTT "align:middle").
    if (const size_t space = raw.find(' '); space != std::string_view::npos)
        raw = raw.substr(0, space);

    std::array<double, 3> parts{};
    size_t partCount = 0;
    size_t start = 0;
    while (start <= raw.size() && partCount < 3)
    {
        const size_t colon = raw.find(':', start);
        const std::string_view token = colon == std::string_view::npos
            ? raw.substr(start)
            : raw.substr(start, colon - start);
        std::string normalized(token);
        std::replace(normalized.begin(), normalized.end(), ',', '.');
        char* endPtr = nullptr;
        const double val = std::strtod(normalized.c_str(), &endPtr);
        if (endPtr == normalized.c_str() || val < 0.0)
            return false;
        parts[partCount++] = val;
        if (colon == std::string_view::npos)
            break;
        start = colon + 1;
    }

    if (partCount == 3)
        outSeconds = static_cast<float>(parts[0] * 3600.0 + parts[1] * 60.0 + parts[2]);
    else if (partCount == 2)
        outSeconds = static_cast<float>(parts[0] * 60.0 + parts[1]);
    else
        return false;
    return true;
}

bool ParseCueTimingLine(std::string_view line, float& outStart, float& outEnd)
{
    const size_t arrow = line.find("-->");
    if (arrow == std::string_view::npos)
        return false;
    return ParseTimestamp(line.substr(0, arrow), outStart) &&
           ParseTimestamp(line.substr(arrow + 3), outEnd) &&
           outEnd >= outStart;
}

struct CachedTrackSet
{
    std::uintmax_t MediaSize = 0;
    std::filesystem::file_time_type::rep MediaTicks = 0;
    bool IncludedEmbedded = false;
    SubtitleTrackSet Set;
};
} // namespace

const SubtitleTrack* SubtitleTrackSet::FindByLanguage(std::string_view language) const
{
    if (Tracks.empty() || language == "off" || language == "Off")
        return nullptr;
    if (language.empty())
        return &Tracks.front();
    const std::string target = ToLowerAscii(language);
    for (const auto& track : Tracks)
    {
        if (ToLowerAscii(track.Language) == target || ToLowerAscii(track.Label) == target)
            return &track;
    }
    return nullptr;
}

std::string_view SubtitleTrackSet::ActiveText(std::string_view language, float timeSeconds) const
{
    const SubtitleTrack* track = FindByLanguage(language);
    return track ? FindActiveCueText(*track, timeSeconds) : std::string_view{};
}

std::vector<SubtitleCue> ParseSubtitleText(std::string_view content)
{
    // Skip UTF-8 BOM if present.
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF)
    {
        content = content.substr(3);
    }

    std::vector<std::string_view> lines;
    size_t pos = 0;
    while (pos <= content.size())
    {
        const size_t nl = content.find('\n', pos);
        std::string_view line = nl == std::string_view::npos ? content.substr(pos) : content.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        lines.push_back(line);
        if (nl == std::string_view::npos)
            break;
        pos = nl + 1;
    }

    std::vector<SubtitleCue> cues;
    size_t i = 0;
    if (!lines.empty() && TrimWhitespaceView(lines[0]).starts_with("WEBVTT"))
        i = 1;

    while (i < lines.size())
    {
        float start = 0.0f;
        float end = 0.0f;
        if (!ParseCueTimingLine(lines[i], start, end))
        {
            ++i;
            continue;
        }
        ++i;
        std::string text;
        while (i < lines.size() && !TrimWhitespaceView(lines[i]).empty())
        {
            const std::string cleaned = StripMarkup(lines[i]);
            if (!cleaned.empty())
            {
                if (!text.empty())
                    text.push_back('\n');
                text += cleaned;
            }
            ++i;
        }
        if (!text.empty())
            cues.push_back({start, end, std::move(text)});
    }

    std::stable_sort(cues.begin(), cues.end(), [](const SubtitleCue& a, const SubtitleCue& b) {
        return a.StartSeconds < b.StartSeconds;
    });
    return cues;
}

std::vector<SubtitleCue> LoadSubtitleFile(const std::filesystem::path& file)
{
    std::string text;
    if (!ReadFileTextShared(file, text))
        return {};
    return ParseSubtitleText(text);
}

std::string FormatSubtitleLanguageLabel(std::string_view language)
{
    const std::string lower = ToLowerAscii(language);
    if (lower.empty() || lower == "default")
        return "Default";
    if (lower == "en" || lower == "eng" || lower.starts_with("en-"))
        return "English";
    if (lower == "es" || lower == "spa" || lower.starts_with("es-"))
        return "Spanish";
    if (lower == "fr" || lower == "fra" || lower == "fre" || lower.starts_with("fr-"))
        return "French";
    if (lower == "de" || lower == "deu" || lower == "ger" || lower.starts_with("de-"))
        return "German";
    if (lower == "nl" || lower == "nld" || lower == "dut" || lower.starts_with("nl-"))
        return "Dutch";
    if (lower == "ja" || lower == "jpn")
        return "Japanese";
    if (lower == "zh" || lower == "zho" || lower == "chi" || lower.starts_with("zh-"))
        return "Chinese";
    if (lower == "ko" || lower == "kor")
        return "Korean";
    if (lower == "pt" || lower == "por" || lower.starts_with("pt-"))
        return "Portuguese";
    if (lower == "it" || lower == "ita")
        return "Italian";
    if (lower == "und")
        return "Track";
    std::string upper(language);
    for (char& ch : upper)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return upper;
}

SubtitleTrackSet LoadSubtitlesForMedia(const std::filesystem::path& mediaPath, bool includeEmbedded)
{
    if (mediaPath.empty())
        return {};

    std::error_code ec;
    const bool exists = std::filesystem::is_regular_file(mediaPath, ec) && !ec;
    if (!exists)
        return {};
    const auto mediaSize = std::filesystem::file_size(mediaPath, ec);
    const auto safeSize = ec ? std::uintmax_t{0} : mediaSize;
    ec.clear();
    const auto mediaMtime = std::filesystem::last_write_time(mediaPath, ec);
    const auto safeTicks = ec ? std::filesystem::file_time_type::rep{0} : mediaMtime.time_since_epoch().count();
    ec.clear();

    static std::mutex s_Mutex;
    static FlatMap<std::string, CachedTrackSet> s_Cache;

    const std::string key = PathToUtf8(mediaPath);
    if (!includeEmbedded)
    {
        // Do not return stale embedded-excluded entries if sidecars change frequently.
    }
    else
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (const CachedTrackSet* cached = s_Cache.Find(key);
            cached && cached->MediaSize == safeSize && cached->MediaTicks == safeTicks && cached->IncludedEmbedded)
            return cached->Set;
    }

    SubtitleTrackSet result;
    const auto parentDir = mediaPath.parent_path();
    const std::string stemLower = ToLowerAscii(PathToUtf8(mediaPath.stem()));
    std::vector<std::filesystem::path> sidecars;
    if (!parentDir.empty() && std::filesystem::is_directory(parentDir, ec) && !ec)
    {
        for (const auto& entry : std::filesystem::directory_iterator(parentDir, ec))
        {
            if (ec)
                break;
            if (!entry.is_regular_file(ec) || ec)
            {
                ec.clear();
                continue;
            }
            const auto ext = LowerCaseExtension(entry.path());
            if (ext != ".srt" && ext != ".vtt")
                continue;
            const std::string candidateStem = ToLowerAscii(PathToUtf8(entry.path().stem()));
            if (candidateStem == stemLower ||
                (candidateStem.size() > stemLower.size() + 1 &&
                 candidateStem.starts_with(stemLower) &&
                 candidateStem[stemLower.size()] == '.'))
            {
                sidecars.push_back(entry.path());
            }
        }
    }
    std::sort(sidecars.begin(), sidecars.end());

    for (const auto& file : sidecars)
    {
        auto cues = LoadSubtitleFile(file);
        if (cues.empty())
            continue;
        const std::string candidateStem = PathToUtf8(file.stem());
        std::string lang = "default";
        if (candidateStem.size() > stemLower.size() + 1)
            lang = candidateStem.substr(stemLower.size() + 1);
        SubtitleTrack track;
        track.Language = lang;
        track.Label = FormatSubtitleLanguageLabel(lang);
        track.Embedded = false;
        track.Cues = std::move(cues);
        result.Tracks.push_back(std::move(track));
    }

    if (includeEmbedded && LowerCaseExtension(mediaPath) == ".mp4")
    {
        std::vector<Video::VideoSubtitleTrack> embedded;
        if (Video::VideoPlayer::ExtractEmbeddedSubtitles(key, embedded))
        {
            for (auto& src : embedded)
            {
                SubtitleTrack track;
                track.Language = src.Language.empty() ? ("track" + std::to_string(result.Tracks.size() + 1)) : src.Language;
                track.Label = !src.Title.empty() ? src.Title : FormatSubtitleLanguageLabel(track.Language);
                track.Embedded = true;
                track.Cues.reserve(src.Cues.size());
                for (auto& cue : src.Cues)
                    track.Cues.push_back({cue.StartSeconds, cue.EndSeconds, std::move(cue.Text)});
                result.Tracks.push_back(std::move(track));
            }
        }
    }

    if (includeEmbedded)
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (s_Cache.Size() > 1024)
            s_Cache.Clear();
        s_Cache.InsertOrAssign(key, CachedTrackSet{
            .MediaSize = safeSize,
            .MediaTicks = safeTicks,
            .IncludedEmbedded = true,
            .Set = result
        });
    }
    return result;
}

std::string_view FindActiveCueText(const SubtitleTrack& track, float timeSeconds)
{
    if (track.Cues.empty())
        return {};
    for (const auto& cue : track.Cues)
    {
        if (timeSeconds < cue.StartSeconds)
            break;
        if (timeSeconds >= cue.StartSeconds && timeSeconds <= cue.EndSeconds)
            return cue.Text;
    }
    return {};
}
} // namespace GameEngine::Editor::LucAi
