#include "WebView/WebViewPageStyle_mac.h"

#include <gtest/gtest.h>

#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

#include <chrono>

namespace
{
TEST(WebViewPageStyle, PreservesPageBackgroundWhileProvidingDarkBackdrop)
{
    @autoreleasepool
    {
        WKUserContentController* controller = [[WKUserContentController alloc] init];
        if (GameEngine::Platform::Detail::kPageStyleScript.length > 0)
        {
            WKUserScript* style = [[WKUserScript alloc]
                initWithSource:GameEngine::Platform::Detail::kPageStyleScript
                injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                forMainFrameOnly:YES];
            [controller addUserScript:style];
        }
        WKWebViewConfiguration* configuration = [[WKWebViewConfiguration alloc] init];
        configuration.userContentController = controller;
        configuration.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
        WKWebView* view = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, 320, 200) configuration:configuration];
        GameEngine::Platform::Detail::ApplyDefaultWebViewBackdrop(view);
        EXPECT_FALSE([[view valueForKey:@"drawsBackground"] boolValue]);
        EXPECT_NE(view.layer.backgroundColor, nullptr);

        [view loadHTMLString:@"<!doctype html><html><head><style>body { background: #100e14; }</style></head>"
            "<body><script>window.initialBackground = getComputedStyle(document.body).backgroundColor;</script></body></html>"
            baseURL:nil];

        __block bool finished = false;
        __block NSString* background = nil;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!finished && std::chrono::steady_clock::now() < deadline)
        {
            if (!view.loading)
            {
                [view evaluateJavaScript:@"window.initialBackground" completionHandler:^(id result, NSError* error)
                {
                    if (!error && [result isKindOfClass:[NSString class]])
                    {
                        background = result;
                        finished = true;
                    }
                }];
            }
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
        [view stopLoading];
        ASSERT_TRUE(finished) << "The off-screen WKWebView did not finish its probe.";
        EXPECT_STREQ([background UTF8String], "rgb(16, 14, 20)");
    }
}
}
