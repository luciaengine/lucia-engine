// The macOS clipboard reader over a pasteboard of the test's own (pasteboardWithUniqueName): the
// general pasteboard, which the user copies to, is never read or written.

#include "Clipboard/PasteboardImage_mac.h"

#include "Image/Decode.h"
#include "Image/Encode.h"

#import <AppKit/AppKit.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

using namespace GameEngine;

namespace
{
// A pasteboard that no other program sees, released at the end of the test.
class OwnPasteboard
{
public:
    OwnPasteboard() : m_Pasteboard([[NSPasteboard pasteboardWithUniqueName] retain]) {}
    ~OwnPasteboard()
    {
        [m_Pasteboard releaseGlobally];
        [m_Pasteboard release];
    }
    OwnPasteboard(const OwnPasteboard&) = delete;
    OwnPasteboard& operator=(const OwnPasteboard&) = delete;

    NSPasteboard* Get() const { return m_Pasteboard; }

    void Put(const std::vector<uint8_t>& bytes, NSPasteboardType type)
    {
        [m_Pasteboard clearContents];
        [m_Pasteboard setData:[NSData dataWithBytes:bytes.data() length:bytes.size()] forType:type];
    }

private:
    NSPasteboard* m_Pasteboard = nil;
};

// Two pixels, red then blue, opaque.
const std::vector<uint8_t> kPixels = {255, 0, 0, 255, 0, 0, 255, 255};

std::vector<uint8_t> TiffOf(const std::vector<uint8_t>& png)
{
    NSBitmapImageRep* bitmap = [NSBitmapImageRep imageRepWithData:[NSData dataWithBytes:png.data() length:png.size()]];
    NSData* tiff = [bitmap TIFFRepresentation];
    const auto* bytes = static_cast<const uint8_t*>(tiff.bytes);
    return {bytes, bytes + tiff.length};
}
} // namespace

TEST(PasteboardImageTests, APngIsCopiedAsItIsAndATiffBecomesAPngOfTheSamePixels)
{
    @autoreleasepool
    {
        OwnPasteboard pasteboard;
        const std::vector<uint8_t> png = Image::EncodePng(kPixels, 2, 1);
        ASSERT_FALSE(png.empty());

        pasteboard.Put(png, NSPasteboardTypePNG);
        const Platform::ClipboardImage copiedPng = Platform::Detail::ReadPasteboardImage(pasteboard.Get(), 1 << 20);
        EXPECT_EQ(copiedPng.Status, Platform::ClipboardImageStatus::Image);
        EXPECT_EQ(copiedPng.File, png);

        pasteboard.Put(TiffOf(png), NSPasteboardTypeTIFF);
        const Platform::ClipboardImage copiedTiff = Platform::Detail::ReadPasteboardImage(pasteboard.Get(), 1 << 20);
        ASSERT_EQ(copiedTiff.Status, Platform::ClipboardImageStatus::Image);
        const Image::Image8 decoded = Image::Decode8(copiedTiff.File, "pasteboard tiff", Image::DecodeChannels::Rgba);
        ASSERT_TRUE(decoded.Valid) << "the TIFF arrives as a file the Image module decodes";
        EXPECT_EQ(decoded.Width, 2u);
        EXPECT_EQ(decoded.Height, 1u);
        EXPECT_EQ(decoded.Pixels, kPixels);
    }
}

TEST(PasteboardImageTests, NoImageReadsAsNoneAndALargerImageThanTheLimitIsNotCopied)
{
    @autoreleasepool
    {
        OwnPasteboard pasteboard;
        [pasteboard.Get() clearContents];
        [pasteboard.Get() setString:@"north road" forType:NSPasteboardTypeString];
        EXPECT_EQ(Platform::Detail::ReadPasteboardImage(pasteboard.Get(), 1 << 20).Status,
                  Platform::ClipboardImageStatus::None);

        const std::vector<uint8_t> png = Image::EncodePng(kPixels, 2, 1);
        pasteboard.Put(png, NSPasteboardTypePNG);
        const Platform::ClipboardImage tooLarge = Platform::Detail::ReadPasteboardImage(pasteboard.Get(), png.size() - 1);
        EXPECT_EQ(tooLarge.Status, Platform::ClipboardImageStatus::TooLarge);
        EXPECT_TRUE(tooLarge.File.empty());

        pasteboard.Put(TiffOf(png), NSPasteboardTypeTIFF);
        EXPECT_EQ(Platform::Detail::ReadPasteboardImage(pasteboard.Get(), 8).Status,
                  Platform::ClipboardImageStatus::TooLarge);
    }
}
