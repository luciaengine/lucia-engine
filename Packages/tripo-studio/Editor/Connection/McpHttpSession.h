#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
/// The answer of one MCP request: the JSON-RPC result, or the error that says what failed.
struct McpAnswer
{
    nlohmann::json Result;
    std::string Error;
    /// True when the server answered 401: it refuses the access token.
    bool Unauthorized = false;

    bool Ok() const { return Error.empty() && !Unauthorized; }
};

/// A client session with one MCP server over the Streamable HTTP transport (MCP 2025-06-18):
/// each JSON-RPC request is a POST whose answer is JSON or a text/event-stream. The session
/// initializes on its first request and keeps the server's Mcp-Session-Id. Thread-safe: requests
/// from several jobs share one session. Every call blocks on the network.
class McpHttpSession
{
public:
    explicit McpHttpSession(std::string url);

    /// Sends `method` with `params` and returns its result. Opens the session first when none is
    /// open, and opens a new one once when the server says the session expired (HTTP 404).
    McpAnswer Request(std::string_view method, const nlohmann::json& params, const std::string& accessToken,
                      const std::atomic<bool>* cancel);

    /// The server's instructions from its initialize answer; empty until a session opens.
    std::string Instructions() const;

    /// Forgets the session, so the next request opens a new one (after a sign-out).
    void Reset();

    /// The JSON-RPC message with `id` in an answer `body` of `contentType`: the body itself for
    /// JSON, or the data of the event that carries it for an event stream. Null when none does.
    static nlohmann::json FindMessage(std::string_view contentType, std::string_view body, int64_t id);

private:
    struct Posted
    {
        int Status = 0;
        nlohmann::json Message;
        std::string SessionId;
        std::string Error;
    };

    Posted Post(const nlohmann::json& message, const std::string& accessToken, const std::string& sessionId,
                std::string_view protocolVersion, const std::atomic<bool>* cancel);
    McpAnswer Open(const std::string& accessToken, const std::atomic<bool>* cancel);

    const std::string m_Url;
    mutable std::mutex m_Mutex;
    std::string m_SessionId;
    std::string m_ProtocolVersion;
    std::string m_Instructions;
    bool m_Open = false;
    std::atomic<int64_t> m_NextId{1};
};
} // namespace GameEngine::TripoStudio
