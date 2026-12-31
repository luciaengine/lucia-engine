#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor::OhMyGame
{
struct Endpoint
{
    int ProtocolVersion = 1;
    std::string Url;
    std::string Token;
    int64_t Pid = 0;
    std::string StartedAt;
};

struct CallResult
{
    bool Ok = false;
    bool Cancelled = false;
    int StatusCode = 0;
    std::string Text;
    std::string JobId;
    std::string JobStatus;
    std::string ErrorCode;
    std::string ErrorMessage;
    std::string DataJson;
    std::vector<std::string> Files;
};

/// Default OhMyGame state directory: honors OMG_HOME when set, else ~/.ohmygame.
std::filesystem::path DefaultHomeDirectory();

/// Strips trailing slashes and surrounding whitespace from an OhMyGame daemon URL.
std::string NormalizeBaseUrl(std::string_view url);

/// Reads `<homeDir>/run/endpoint.json` (using DefaultHomeDirectory() when empty).
/// Returns nullopt when missing, malformed, or lacking a valid http(s) url or token.
std::optional<Endpoint> ReadEndpointFile(const std::filesystem::path& homeDir = {});

/// Returns true when GET `<baseUrl>/v1/health` responds with HTTP 200.
bool CheckHealth(const std::string& baseUrl,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds(2000),
                 const std::atomic<bool>* cancel = nullptr);

/// Reads the endpoint file and checks that the daemon answers `/v1/health`.
std::optional<Endpoint> ResolveRunningEndpoint(const std::filesystem::path& homeDir = {},
                                               const std::atomic<bool>* cancel = nullptr);

/// Invokes POST `<url>/v1/call/<entryName>?wait=<waitMs>[&yes=1]`.
CallResult CallEntry(const Endpoint& endpoint,
                     std::string_view entryName,
                     std::string_view inputJson,
                     const std::filesystem::path& projectRoot,
                     bool approveYes = false,
                     std::chrono::milliseconds waitMs = std::chrono::milliseconds(45000),
                     const std::atomic<bool>* cancel = nullptr);

/// Polls GET `<url>/v1/jobs/<jobId>?wait=<pollWaitMs>` until completion, timeout, or cancel.
/// When cancelled, sends a best-effort POST `/v1/jobs/<jobId>/cancel`.
CallResult WaitForJob(const Endpoint& endpoint,
                      std::string_view jobId,
                      std::chrono::milliseconds pollWaitMs,
                      std::chrono::milliseconds totalTimeout,
                      const std::atomic<bool>* cancel = nullptr);

/// Calls CallEntry and, if the daemon returns a running job, polls WaitForJob.
CallResult CallAndWait(const Endpoint& endpoint,
                       std::string_view entryName,
                       std::string_view inputJson,
                       const std::filesystem::path& projectRoot,
                       bool approveYes,
                       std::chrono::milliseconds totalTimeout,
                       const std::atomic<bool>* cancel = nullptr);

/// Sends a best-effort POST `<url>/v1/jobs/<jobId>/cancel`.
bool CancelJob(const Endpoint& endpoint, std::string_view jobId);
} // namespace GameEngine::Editor::OhMyGame
