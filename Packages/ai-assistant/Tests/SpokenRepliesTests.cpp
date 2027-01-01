#include "SpokenReplies.h"

#include "Providers/IAgentProvider.h"

#include <gtest/gtest.h>

using namespace GameEngine;

namespace
{
Conversation::TurnId Ask(Conversation& history)
{
    auto id = history.AddTurn("Change the speed", {}, {}, "local", "", "", {});
    history.Start(id);
    return id;
}

void Complete(Conversation& history, Conversation::TurnId id, std::string answer)
{
    TurnResult result;
    result.Outcome = TurnOutcome::Succeeded;
    result.Text = std::move(answer);
    history.Finish(id, result);
}
} // namespace

TEST(SpokenReplies, OptInSkipsHistoryPartialTextFailuresAndDictationThenReadsANewAnswerOnce)
{
    Conversation history;
    SpokenReplies reader;
    auto first = Ask(history);
    Complete(history, first, "A previous reply.");
    EXPECT_TRUE(reader.Update(history, false).empty());
    reader.Follow(true, history);
    EXPECT_TRUE(reader.Update(history, false).empty());
    EXPECT_EQ(reader.Last(history), "A previous reply.");
    auto failed = Ask(history);
    history.Finish(failed, TurnResult{});
    EXPECT_TRUE(reader.Update(history, false).empty());
    auto second = Ask(history);
    history.AppendReply(second, "In progress", {}, {});
    EXPECT_TRUE(reader.Update(history, false).empty());
    Complete(history, second, "The **key** is aboard.");
    EXPECT_EQ(reader.Update(history, false), "The key is aboard.");
    EXPECT_TRUE(reader.Update(history, false).empty());
    auto third = Ask(history);
    Complete(history, third, "Recording in progress.");
    EXPECT_TRUE(reader.Update(history, true).empty());
    EXPECT_TRUE(reader.Update(history, false).empty());
    EXPECT_EQ(reader.Last(history), "Recording in progress.");
    reader.Follow(false, history);
    auto fourth = Ask(history);
    Complete(history, fourth, "Quiet.");
    EXPECT_TRUE(reader.Update(history, false).empty());
    history.Clear();
    EXPECT_TRUE(reader.Last(history).empty());
}
