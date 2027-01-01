#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace GameEngine::CreatorSession::CreatorPlaytests
{
nlohmann::json List(const std::filesystem::path& project, const nlohmann::json& request);
nlohmann::json Save(const std::filesystem::path& project, const nlohmann::json& request);

/// Inline encounters get the digest of their serialized plan. A saved encounter
/// must match the exact bytes that were reviewed, including the deadline.
std::string Resolve(const std::filesystem::path& project, const nlohmann::json& request,
                    nlohmann::json& plan, std::string& digest);
void Record(const std::filesystem::path& project, nlohmann::json& result);
nlohmann::json Reports(const std::filesystem::path& project, const nlohmann::json& request);
} // namespace GameEngine::CreatorSession::CreatorPlaytests
