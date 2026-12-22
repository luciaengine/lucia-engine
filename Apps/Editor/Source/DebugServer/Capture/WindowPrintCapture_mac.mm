#include "DebugServer/Capture/WindowPrintCapture.h"

#if defined(__APPLE__)

#include "Platform/Window.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>

#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <cmath>

namespace GameEngine
{
namespace
{
using WindowListCreateImageFn = CGImageRef (*)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption);

WindowListCreateImageFn ResolveWindowListCreateImage()
{
    static WindowListCreateImageFn s_Fn = nullptr;
    static bool s_Resolved = false;
    if (!s_Resolved)
    {
        s_Resolved = true;
        void* cgHandle = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_LAZY);
        if (cgHandle)
            s_Fn = reinterpret_cast<WindowListCreateImageFn>(dlsym(cgHandle, "CGWindowListCreateImage"));
    }
    return s_Fn;
}

bool DrawCGImageToRGBA8(CGImageRef image,
                        uint32_t width,
                        uint32_t height,
                        std::vector<uint8_t>& outRgba8)
{
    if (!image || width == 0 || height == 0)
        return false;
    outRgba8.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
    if (!colorSpace)
    {
        outRgba8.clear();
        return false;
    }
    const size_t bytesPerRow = static_cast<size_t>(width) * 4u;
    CGContextRef ctx = CGBitmapContextCreate(outRgba8.data(),
                                             width,
                                             height,
                                             8,
                                             bytesPerRow,
                                             colorSpace,
                                             static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) |
                                                 static_cast<uint32_t>(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(colorSpace);
    if (!ctx)
    {
        outRgba8.clear();
        return false;
    }
    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextDrawImage(ctx, CGRectMake(0, 0, static_cast<CGFloat>(width), static_cast<CGFloat>(height)), image);
    CGContextRelease(ctx);

    // Match the Win32 path: compositor alpha is unreliable, so force opaque pixels.
    for (size_t i = 3; i < outRgba8.size(); i += 4)
        outRgba8[i] = 0xFF;
    return true;
}
} // namespace

bool HasHostedNativeSubviews(Platform::Window* window)
{
    if (!window)
        return false;
    GLFWwindow* glfwWin = window->GetGLFWHandle();
    if (!glfwWin)
        return false;
    @autoreleasepool
    {
        NSWindow* nsWindow = glfwGetCocoaWindow(glfwWin);
        if (!nsWindow)
            return false;
        NSView* contentView = [nsWindow contentView];
        if (!contentView)
            return false;
        for (NSView* sub in [contentView subviews])
        {
            if (![sub isHidden] && sub.frame.size.width > 1.0 && sub.frame.size.height > 1.0)
                return true;
        }
    }
    return false;
}

bool CaptureWindowClientAreaRGBA8(Platform::Window* window,
                                  std::vector<uint8_t>& outRgba8,
                                  uint32_t& outWidth,
                                  uint32_t& outHeight)
{
    outRgba8.clear();
    outWidth = 0;
    outHeight = 0;

    if (!window)
        return false;
    GLFWwindow* glfwWin = window->GetGLFWHandle();
    if (!glfwWin)
        return false;

    @autoreleasepool
    {
        NSWindow* nsWindow = glfwGetCocoaWindow(glfwWin);
        if (!nsWindow)
            return false;
        NSView* contentView = [nsWindow contentView];
        if (!contentView)
            return false;

        const NSRect backing = [contentView convertRectToBacking:contentView.bounds];
        const int clientW = static_cast<int>(std::lround(backing.size.width));
        const int clientH = static_cast<int>(std::lround(backing.size.height));
        if (clientW <= 0 || clientH <= 0)
            return false;

        // Primary path: single-window capture scoped strictly to this Editor NSWindow.
        if (WindowListCreateImageFn createImage = ResolveWindowListCreateImage())
        {
            const CGWindowID windowId = static_cast<CGWindowID>([nsWindow windowNumber]);
            CGImageRef fullImg = createImage(CGRectNull,
                                             kCGWindowListOptionIncludingWindow,
                                             windowId,
                                             kCGWindowImageBoundsIgnoreFraming);
            if (fullImg)
            {
                const size_t fullW = CGImageGetWidth(fullImg);
                const size_t fullH = CGImageGetHeight(fullImg);
                CGImageRef targetImg = fullImg;
                CGImageRef cropped = nullptr;
                if (fullW > 0 && fullH > 0)
                {
                    const double scaleX = static_cast<double>(fullW) / static_cast<double>(clientW);
                    const size_t expectedClientH = static_cast<size_t>(std::lround(static_cast<double>(clientH) * scaleX));
                    if (fullH > expectedClientH && expectedClientH > 0)
                    {
                        const CGFloat cropY = static_cast<CGFloat>(fullH - expectedClientH);
                        const CGRect cropRect = CGRectMake(0, cropY, static_cast<CGFloat>(fullW), static_cast<CGFloat>(expectedClientH));
                        cropped = CGImageCreateWithImageInRect(fullImg, cropRect);
                        if (cropped)
                            targetImg = cropped;
                    }
                    const bool ok = DrawCGImageToRGBA8(targetImg,
                                                       static_cast<uint32_t>(clientW),
                                                       static_cast<uint32_t>(clientH),
                                                       outRgba8);
                    if (cropped)
                        CGImageRelease(cropped);
                    CGImageRelease(fullImg);
                    if (ok)
                    {
                        outWidth = static_cast<uint32_t>(clientW);
                        outHeight = static_cast<uint32_t>(clientH);
                        return true;
                    }
                }
                else
                {
                    CGImageRelease(fullImg);
                }
            }
        }

        // Fallback path: in-process AppKit display cache for the content view.
        NSBitmapImageRep* rep = [contentView bitmapImageRepForCachingDisplayInRect:contentView.bounds];
        if (!rep)
            return false;
        [contentView cacheDisplayInRect:contentView.bounds toBitmapImageRep:rep];
        CGImageRef repImage = [rep CGImage];
        if (!DrawCGImageToRGBA8(repImage,
                                static_cast<uint32_t>(clientW),
                                static_cast<uint32_t>(clientH),
                                outRgba8))
            return false;
        outWidth = static_cast<uint32_t>(clientW);
        outHeight = static_cast<uint32_t>(clientH);
        return true;
    }
}

} // namespace GameEngine

#endif // __APPLE__
