#pragma once

#include "Platform/Clipboard.h"

#include <cstddef>

@class NSPasteboard;

namespace GameEngine::Platform::Detail
{

/// The image on `pasteboard`: its PNG data as it is, else its TIFF data converted to a PNG file.
/// Data larger than `maxBytes`, before or after the conversion, is not copied (TooLarge).
/// ReadClipboardImage reads the general pasteboard with it; a test gives a pasteboard of its own.
ClipboardImage ReadPasteboardImage(NSPasteboard* pasteboard, std::size_t maxBytes);

} // namespace GameEngine::Platform::Detail
