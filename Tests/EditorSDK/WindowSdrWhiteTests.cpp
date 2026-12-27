#include "Display/WindowSdrWhite.h"

#include <gtest/gtest.h>

#include <array>

namespace
{
using GameEngine::Editor::WindowSdrWhite;
using GameEngine::Platform::MonitorInfo;

TEST(WindowSdrWhite, SecondarySliderRefreshesOnlyWindowsOnThatMonitor)
{
    std::array<MonitorInfo, 2> monitors{};
    monitors[0].index = 5;
    monitors[0].primary = true;
    monitors[0].sdrWhiteLevelNits = 120.0f;
    monitors[1].index = 2;
    monitors[1].sdrWhiteLevelNits = 203.0f;

    WindowSdrWhite main;
    WindowSdrWhite floating;
    main.Update(monitors, 5);
    floating.Update(monitors, 2);
    EXPECT_FLOAT_EQ(floating.Nits(), 203.0f);

    monitors[1].sdrWhiteLevelNits = 240.0f;
    EXPECT_TRUE(floating.Update(monitors, 2));
    EXPECT_FLOAT_EQ(floating.Nits(), 240.0f);
    EXPECT_FALSE(main.Update(monitors, 5));
    EXPECT_FLOAT_EQ(main.Nits(), 120.0f);

    EXPECT_TRUE(floating.Update(monitors, 5));
    EXPECT_FLOAT_EQ(floating.Nits(), 120.0f);
}

TEST(WindowSdrWhite, RefreshesOnBothEdgesOfAnUnavailableReading)
{
    std::array<MonitorInfo, 1> monitors{};
    monitors[0].index = 0;
    monitors[0].primary = true;
    WindowSdrWhite white;
    EXPECT_FALSE(white.Update(monitors, 0));
    monitors[0].sdrWhiteLevelNits = 160.0f;
    EXPECT_TRUE(white.Update(monitors, 0));
    EXPECT_FALSE(white.Update(monitors, 0));
    monitors[0].sdrWhiteLevelNits = 0.0f;
    EXPECT_TRUE(white.Update(monitors, 0));
    EXPECT_FLOAT_EQ(white.Nits(), 0.0f);

    monitors[0].sdrWhiteLevelNits = 203.0f;
    EXPECT_TRUE(white.Update(monitors, 0));
    EXPECT_TRUE(white.Update(monitors, -1));
    EXPECT_FLOAT_EQ(white.Nits(), 0.0f);
}
} // namespace
