#include "PromptFiles/PromptFiles.h"

#include "FileSystem/FileIdentity.h"
#include "Image/Encode.h"
#include "Image/Resample.h"
#include "Types/PathUtils.h"
#include "Video/VideoPlayer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace GameEngine
{
namespace
{
// Keep the sheet within the ordinary picture budget even for incompressible pixels.
constexpr uint32_t kColumns = 3;
constexpr uint32_t kRows = 2;
constexpr uint32_t kTileEdge = 512;
constexpr uint32_t kFrames = kColumns * kRows;
constexpr float kMaxSeconds = 120.0f;
constexpr uint64_t kMaxPixels = 4096u * 2304u;
constexpr int64_t kMaxSourceBytes = 256 * 1024 * 1024;

// Accept only a fresh frame near the requested time. A seek can complete asynchronously,
// and an inter-frame decoder can start at the preceding keyframe.
bool ReadFrame(Video::VideoPlayer& player, float position, float tolerance, std::vector<uint8_t>& rgba, float& time)
{
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    player.Seek(position);
    player.Play();
    while (Clock::now() < deadline)
    {
        const auto remaining = std::chrono::duration<float>(deadline - Clock::now()).count();
        if (remaining <= 0.0f || !player.WaitForFrame(remaining))
            break;
        size_t bytes = 0;
        const auto* pixels = player.AcquireFramePointer(&bytes);
        time = player.GetCurrentTime();
        if (!pixels || bytes != rgba.size() || !std::isfinite(time))
            return false;
        if (std::abs(time - position) > tolerance)
            continue;
        player.Pause();
        std::copy_n(pixels, bytes, rgba.data());
        if (player.GetFramePixelFormat() == Video::VideoPixelFormat::BGRA8)
            for (size_t i = 0; i < bytes; i += 4)
                std::swap(rgba[i], rgba[i + 2]);
        return true;
    }
    return false;
}
} // namespace

PromptFileLoad PromptFiles::LoadVideo(const std::filesystem::path& path, const std::string& name)
{
    const auto facts = FileSystem::ReadFileFacts(path);
    if (!facts || facts->Size <= 0 || facts->Size > kMaxSourceBytes)
        return {std::nullopt, name + " needs a readable video file up to 256 MB."};

    Video::VideoPlayer player;
    player.SetMuted(true);
    player.SetLoop(false);
    if (!player.Load(PathToUtf8(path)))
        return {std::nullopt, name + " could not open as video. Try a short H.264 MP4."};
    const int width = player.GetWidth();
    const int height = player.GetHeight();
    const float duration = player.GetDuration();
    if (width <= 0 || height <= 0 || static_cast<uint64_t>(width) * height > kMaxPixels ||
        player.GetFramePixelFormat() == Video::VideoPixelFormat::RGB10A2 ||
        !std::isfinite(duration) || duration < 0.5f || duration > kMaxSeconds)
        return {std::nullopt, name + " needs a standard color video from half a second to two minutes, up to 4K."};

    PromptFile result;
    result.Name = name;
    result.Kind = PromptFileKind::Image;
    result.MediaType = "image/png";
    const auto longEdge = std::min(static_cast<uint32_t>(std::max(width, height)), kTileEdge);
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
    std::vector<uint8_t> sheet;
    float previous = -1.0f;
    for (uint32_t index = 0; index < kFrames; ++index)
    {
        const float target = duration * (0.05f + index * 0.90f / (kFrames - 1));
        float actual = 0.0f;
        if (!ReadFrame(player, target, std::min(0.25f, duration * 0.08f), pixels, actual) || actual <= previous)
            return {std::nullopt, name + " could not supply six ordered video frames. Try another clip."};
        previous = actual;
        result.FrameTimesMs.push_back(static_cast<uint32_t>(std::lround(actual * 1000.0f)));
        const auto tile = Image::ResampleToLongEdge(pixels, width, height, longEdge, Image::ResampleColorSpace::Srgb);
        if (!tile.Valid)
            return {std::nullopt, name + " could not be resized for the video preview."};
        if (index == 0)
        {
            result.Width = tile.Width * kColumns;
            result.Height = tile.Height * kRows;
            sheet.resize(static_cast<size_t>(result.Width) * result.Height * 4);
        }
        const uint32_t x = (index % kColumns) * tile.Width;
        const uint32_t y = (index / kColumns) * tile.Height;
        for (uint32_t row = 0; row < tile.Height; ++row)
            std::copy_n(tile.Pixels.data() + row * tile.Width * 4, tile.Width * 4,
                        sheet.data() + ((row + y) * result.Width + x) * 4);
    }
    auto png = Image::EncodePng(sheet, result.Width, result.Height);
    if (png.empty() || png.size() > kMaxImageBytes || FileSystem::ReadFileFacts(path) != facts)
        return {std::nullopt, name + " changed or could not be saved as a video preview. Add it again."};
    result.Bytes.assign(reinterpret_cast<const char*>(png.data()), png.size());
    return {std::move(result), {}};
}
} // namespace GameEngine
