#include "Platform/Clipboard.h"

#include "Clipboard/PasteboardImage_mac.h"

#import <AppKit/AppKit.h>

#include <cstdint>
#include <vector>

namespace GameEngine::Platform
{
namespace
{
// The bytes of `data` as the image file; TooLarge when it holds more than `maxBytes`.
ClipboardImage CopyData(NSData* data, std::size_t maxBytes)
{
    if (data.length > maxBytes)
        return {ClipboardImageStatus::TooLarge, {}};
    const auto* bytes = static_cast<const uint8_t*>(data.bytes);
    return {ClipboardImageStatus::Image, std::vector<uint8_t>(bytes, bytes + data.length)};
}
} // namespace

ClipboardImage Detail::ReadPasteboardImage(NSPasteboard* pasteboard, std::size_t maxBytes)
{
    @autoreleasepool
    {
        NSString* type = [pasteboard availableTypeFromArray:@[NSPasteboardTypePNG, NSPasteboardTypeTIFF]];
        NSData* data = type ? [pasteboard dataForType:type] : nil;
        if (data.length == 0)
            return {};
        if ([type isEqualToString:NSPasteboardTypePNG])
            return CopyData(data, maxBytes);
        if (data.length > maxBytes)
            return {ClipboardImageStatus::TooLarge, {}};
        // The decoders of the Image module do not read TIFF, so the image goes on as a PNG file.
        NSBitmapImageRep* bitmap = [NSBitmapImageRep imageRepWithData:data];
        NSData* png = bitmap ? [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] : nil;
        if (png.length == 0)
            return {ClipboardImageStatus::Unreadable, {}};
        return CopyData(png, maxBytes);
    }
}

ClipboardImage ReadClipboardImage(std::size_t maxBytes)
{
    return Detail::ReadPasteboardImage([NSPasteboard generalPasteboard], maxBytes);
}

} // namespace GameEngine::Platform
