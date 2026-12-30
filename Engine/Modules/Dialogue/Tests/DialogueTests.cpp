#include "Dialogue/Dialogue.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Dialogue;

TEST(DialogueTests, BranchingChoicesExpressionsAndSerialization)
{
    DialogueProgram prog{};
    prog.Title = "Gatekeeper";
    prog.StartNodeId = "intro";

    DialogueNode intro{};
    intro.Id = "intro";
    intro.Speaker = "Guard";
    intro.Text = "State your business.";
    intro.Choices.push_back(DialogueChoice{"Show pass", "dlg.pass", "hasPass == true && gold >= 5", "allow",
                                           {DialogueAction{"gold", "gold - 5", "play_stamp"}}});
    intro.Choices.push_back(DialogueChoice{"Leave", "dlg.leave", "", "bye", {}});

    DialogueNode allow{};
    allow.Id = "allow";
    allow.Speaker = "Guard";
    allow.Text = "Enter.";

    DialogueNode bye{};
    bye.Id = "bye";
    bye.Speaker = "Guard";
    bye.Text = "Move along.";

    prog.Nodes = {intro, allow, bye};

    DialogueProgram loaded{};
    std::string err;
    ASSERT_TRUE(DialogueProgram::FromJsonString(prog.ToJsonString(), loaded, &err)) << err;

    DialogueVariables vars;
    vars.Set("hasPass", true);
    vars.Set("gold", int64{10});

    std::string firedCmd;
    DialogueRunner runner;
    runner.SetCommandCallback([&](const std::string& cmd) { firedCmd = cmd; });

    ASSERT_TRUE(runner.Start(&loaded, &vars));
    ASSERT_EQ(runner.CurrentView().AvailableChoices.size(), 2u);
    ASSERT_TRUE(runner.Choose(0));
    EXPECT_EQ(runner.CurrentView().NodeId, "allow");
    EXPECT_EQ(vars.GetInt("gold"), 5);
    EXPECT_EQ(firedCmd, "play_stamp");
    EXPECT_EQ(runner.GetVisitCount("intro"), 1);
    EXPECT_FALSE(runner.Advance());
    EXPECT_FALSE(runner.IsActive());
}
