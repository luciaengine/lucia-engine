#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace GameEngine
{
class IThumbnailProvider;
class UIElement;

namespace Editor
{

/// EditorAssetActions::ShowThumbnail over `thumbnails`: `asset`'s thumbnail as `element`'s background,
/// drawn for window `windowId`. UI thread.
void ShowThumbnail(IThumbnailProvider& thumbnails, uint64_t windowId, UIElement& element,
                   const std::filesystem::path& asset, int sizePx);

/// EditorAssetActions::ShowImage over `thumbnails`: `image` at about its display size as `element`'s
/// background. UI thread.
void ShowImage(IThumbnailProvider& thumbnails, UIElement& element, const std::filesystem::path& image);

/// EditorAssetActions::RequestThumbnailPath over `thumbnails`: returns a ready downscaled thumbnail
/// path (never a full-size source stand-in or live "engine:" render), or schedules async generation
/// and posts `onReady(path)` to `postTarget`'s UI thread.
std::string RequestThumbnailPath(IThumbnailProvider& thumbnails,
                                 UIElement& postTarget,
                                 const std::filesystem::path& asset,
                                 int sizePx,
                                 std::function<void(const std::string&)> onReady);

} // namespace Editor
} // namespace GameEngine
