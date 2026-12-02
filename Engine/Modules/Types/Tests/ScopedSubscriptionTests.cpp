#include "Types/ScopedSubscription.h"

#include <gtest/gtest.h>

using GameEngine::ScopedSubscription;

TEST(ScopedSubscriptionTests, ResetInsideCleanupUnregistersOnce)
{
    auto broker = std::make_shared<int>(0);
    int calls = 0;
    ScopedSubscription handle;
    handle = ScopedSubscription(broker, [&] {
        if (++calls == 1)
            handle.Reset();
    });
    handle.Reset();
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(handle);
}

TEST(ScopedSubscriptionTests, ResetPreservesARegistrationInstalledDuringCleanup)
{
    auto broker = std::make_shared<int>(0);
    int replacementCalls = 0;
    ScopedSubscription handle;
    handle = ScopedSubscription(broker, [&] {
        if (!handle)
            handle = ScopedSubscription(broker, [&] { ++replacementCalls; });
    });
    handle.Reset();
    EXPECT_TRUE(handle);
    handle.Reset();
    EXPECT_EQ(replacementCalls, 1);
}

TEST(ScopedSubscriptionTests, MoveAssignmentReleasesAnIncomingHandleResetDuringCleanup)
{
    auto broker = std::make_shared<int>(0);
    int incomingCalls = 0;
    ScopedSubscription handle;
    handle = ScopedSubscription(broker, [&] {
        if (handle)
            handle.Reset();
    });
    ScopedSubscription incoming(broker, [&] { ++incomingCalls; });
    handle = std::move(incoming);
    EXPECT_FALSE(handle);
    EXPECT_FALSE(incoming);
    EXPECT_EQ(incomingCalls, 1);
}
