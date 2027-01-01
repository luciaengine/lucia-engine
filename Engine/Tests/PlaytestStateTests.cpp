#include "Core/PlaytestState.h"
#include "Platform/PlaytestScriptApi.h"

#include <string>

#include <gtest/gtest.h>

namespace
{
namespace Script = GameEngine::Platform::Script;

class PlaytestStateTests : public testing::Test
{
  protected:
    GameEngine::Debug::PlaytestState& State = GameEngine::Debug::PlaytestState::Get();

    void TearDown() override { State.SetEnabled(false); }
};

TEST_F(PlaytestStateTests, DisabledByDefaultAndClearsFieldsBetweenSessions)
{
    EXPECT_FALSE(Script::IsEnabled());
    EXPECT_FALSE(Script::Set("room", "lobby"));
    State.SetEnabled(true);
    EXPECT_TRUE(Script::IsEnabled());
    EXPECT_TRUE(State.Snapshot().Empty());
    ASSERT_TRUE(Script::Set("room", "garden"));
    State.SetEnabled(false);
    EXPECT_FALSE(Script::IsEnabled());
    EXPECT_FALSE(Script::Remove("room"));
    EXPECT_TRUE(State.Snapshot().Empty());
    State.SetEnabled(true);
    EXPECT_TRUE(State.Snapshot().Empty());
}

TEST_F(PlaytestStateTests, SnapshotsKeepTheirOwnValuesAcrossUpdatesAndRemovals)
{
    State.SetEnabled(true);
    ASSERT_TRUE(Script::Set("player_1.room-A", "café"));
    const auto first = State.Snapshot();
    ASSERT_TRUE(Script::Set("player_1.room-A", ""));
    const auto second = State.Snapshot();
    EXPECT_TRUE(Script::Remove("player_1.room-A"));
    EXPECT_FALSE(Script::Remove("player_1.room-A"));
    EXPECT_TRUE(State.Snapshot().Empty());
    ASSERT_TRUE(first.Contains("player_1.room-A"));
    EXPECT_EQ(*first.Find("player_1.room-A"), "café");
    ASSERT_TRUE(second.Contains("player_1.room-A"));
    EXPECT_TRUE(second.Find("player_1.room-A")->empty());
}

TEST_F(PlaytestStateTests, RejectsInvalidNamesAndTextWithoutTruncatingOrReplacing)
{
    State.SetEnabled(true);
    EXPECT_FALSE(Script::Set("", "room"));
    EXPECT_FALSE(Script::Set("bad key", "room"));
    EXPECT_FALSE(Script::Set("café", "room"));
    const std::string key(64, 'k');
    const std::string value = std::string(254, 'v') + "é";
    ASSERT_TRUE(Script::Set(key, value));
    EXPECT_FALSE(Script::Set(key + "x", "room"));
    EXPECT_FALSE(Script::Set(key, value + "x"));
    EXPECT_FALSE(Script::Set(key, "\xC3"));
    const auto snapshot = State.Snapshot();
    ASSERT_EQ(snapshot.Size(), 1u);
    ASSERT_TRUE(snapshot.Contains(key));
    EXPECT_EQ(*snapshot.Find(key), value);
}

TEST_F(PlaytestStateTests, AtCapacityExistingKeysCanChangeAndRemovalFreesSpace)
{
    State.SetEnabled(true);
    for (int i = 0; i < 64; ++i)
        ASSERT_TRUE(Script::Set(std::to_string(i), "value"));
    EXPECT_FALSE(Script::Set("new", "value"));
    EXPECT_TRUE(Script::Set("1", "updated"));
    EXPECT_TRUE(Script::Remove("0"));
    EXPECT_TRUE(Script::Set("new", "value"));
    EXPECT_EQ(State.Snapshot().Size(), 64u);
}
} // namespace
