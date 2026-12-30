#include "Logger/ConsoleVariables.h"
#include "Logger/DebugOverlayModel.h"

#include <gtest/gtest.h>

using namespace Logger;

TEST(ConsoleVariablesTests, ClampingCommandsAndCheatRevert)
{
    ConsoleVariables cvars;
    int callbackCalls = 0;
    cvars.RegisterFloat("r.exposure", 1.0f, 0.25f, 4.0f, "Exposure scale", CVarFlags::None,
                        [&](const CVarValue&, const CVarValue&) { ++callbackCalls; });
    cvars.RegisterBool("g.godmode", false, "Invincibility", CVarFlags::Cheat);
    cvars.RegisterString("r.mode", "auto", "Quality mode", {"auto", "low", "high"});

    const auto clamped = cvars.ExecuteCommand("r.exposure 99");
    EXPECT_TRUE(clamped.Ok);
    EXPECT_TRUE(clamped.WasClamped);
    EXPECT_FLOAT_EQ(std::get<float>(cvars.Find("r.exposure")->CurrentValue), 4.0f);
    EXPECT_EQ(callbackCalls, 1);

    EXPECT_TRUE(cvars.ExecuteCommand("toggle g.godmode").Ok);
    EXPECT_TRUE(std::get<bool>(cvars.Find("g.godmode")->CurrentValue));
    EXPECT_EQ(cvars.ListDifferences().size(), 2u);

    cvars.SetCheatsEnabled(false);
    EXPECT_FALSE(std::get<bool>(cvars.Find("g.godmode")->CurrentValue));
    EXPECT_FALSE(cvars.ExecuteCommand("g.godmode true").Ok);

    EXPECT_TRUE(cvars.ExecuteCommand("reset r.exposure").Ok);
    EXPECT_FLOAT_EQ(std::get<float>(cvars.Find("r.exposure")->CurrentValue), 1.0f);
    EXPECT_FALSE(cvars.ExecuteCommand("r.mode ultra").Ok);
    EXPECT_TRUE(cvars.ExecuteCommand("r.mode high").Ok);
    EXPECT_EQ(cvars.ListNamesByPrefix("r.").size(), 2u);
}

TEST(ConsoleVariablesTests, RemoteConsoleTokenAuthAndOverlayStats)
{
    ConsoleVariables cvars;
    cvars.RegisterBool("ui.fps", false, "Show FPS");
    RemoteConsoleSession remote(cvars, "secret-token-123");

    EXPECT_FALSE(remote.HandleRequest("wrong", "toggle ui.fps").Ok);
    EXPECT_TRUE(remote.HandleRequest("secret-token-123", "toggle ui.fps").Ok);
    EXPECT_TRUE(std::get<bool>(cvars.Find("ui.fps")->CurrentValue));

    DebugOverlayModel overlay(4);
    overlay.RecordFrameTimeMs(10.0);
    overlay.RecordFrameTimeMs(20.0);
    const auto stats = overlay.ComputeFrameStats();
    EXPECT_NEAR(stats.AvgFrameMs, 15.0, 1e-4);
    EXPECT_NEAR(stats.Fps, 1000.0 / 15.0, 1e-3);
}
