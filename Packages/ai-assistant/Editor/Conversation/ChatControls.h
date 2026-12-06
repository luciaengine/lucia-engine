#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine
{
/// Controls and restart checkpoint for the project's current assistant chat.
struct ChatControls
{
    bool Suggest = false;
    bool AutoContinue = false;
    bool GoalEnabled = false;
    std::string Objective;
    std::string Prompt;
    std::string Context;
    std::vector<std::string> Images;
    std::string Progress;
    std::string Model;
    std::string Effort;
    std::string Session;
    std::string Mode;
    unsigned GoalRounds = 0;

    void ClearCheckpoint();
    static ChatControls Load(const std::filesystem::path& project, const std::string& provider);
    void Save(const std::filesystem::path& project, const std::string& provider) const;
};
}
