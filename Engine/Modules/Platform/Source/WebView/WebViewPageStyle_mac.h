#pragma once

#import <Cocoa/Cocoa.h>
#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>

namespace GameEngine::Platform::Detail
{
// Keep page CSS untouched so websites render their own authored backgrounds.
// The dark fallback backdrop is applied at the WKWebView layer below (matching
// Windows' DefaultBackgroundColor and Linux's webkit_web_view_set_background_color).
inline NSString* const kPageStyleScript = @"";

inline void ApplyDefaultWebViewBackdrop(WKWebView* webView)
{
    if (!webView)
        return;

    NSColor* backdrop = [NSColor colorWithRed:39.0 / 255.0
                                        green:39.0 / 255.0
                                         blue:39.0 / 255.0
                                        alpha:1.0];
    NSView* webViewAsView = (NSView*)webView;
    webViewAsView.wantsLayer = YES;
    if (webViewAsView.layer)
        webViewAsView.layer.backgroundColor = [backdrop CGColor];

    // Keep the web content area non-opaque so the dark layer backdrop shows
    // through until the page paints (prevents white flash without mutating CSS).
    [webView setValue:@NO forKey:@"drawsBackground"];
    if (@available(macOS 12.0, *))
        [webView setUnderPageBackgroundColor:backdrop];
}

}
