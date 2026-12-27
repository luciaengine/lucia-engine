#include "MonitorCacheTests.h"

#import <AppKit/AppKit.h>

using GameEngine::Platform::EnumerateMonitors;
using GameEngine::Tests::AnyMonitorForcedHdr;
using GameEngine::Tests::MonitorCacheTests;

// AppKit posts this notification on the main thread when a display changes its
// resolution, arrangement or refresh rate, or connects or disconnects.
TEST_F(MonitorCacheTests, DisplayChangeNotificationQueriesThemAgain)
{
    [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidChangeScreenParametersNotification
                                                        object:NSApp];
    EXPECT_TRUE(AnyMonitorForcedHdr(EnumerateMonitors()));
}

// A screen can change its output capabilities without changing its monitor index.
TEST_F(MonitorCacheTests, DisplayChangeReevaluatesTheSameMonitorOnce)
{
    GameEngine::Platform::Window window;
    GameEngine::Platform::WindowDesc desc;
    desc.Title = "Display change";
    desc.Width = 320;
    desc.Height = 200;
    desc.StartHidden = true;
    desc.FocusOnShow = false;
    ASSERT_TRUE(window.Create(desc));
    GameEngine::Platform::Window::PollEvents();
    const int initialMonitor = window.GetActiveMonitorIndex();
    ASSERT_GE(initialMonitor, 0);
    int refreshes = 0;
    window.SetMonitorChangedHandler([&](int monitor) {
        EXPECT_EQ(monitor, initialMonitor);
        ++refreshes;
    });
    [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidChangeScreenParametersNotification
                                                        object:NSApp];
    GameEngine::Platform::Window::PollEvents();
    GameEngine::Platform::Window::PollEvents();
    EXPECT_EQ(refreshes, 1);
    window.SetMonitorChangedHandler({});
}
