#include "Connection/McpHttpSession.h"

#include "Logger/Logger.h"
#include "Platform/HttpClient.h"
#include "Platform/SseParser.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cctype>
#include <chrono>

namespace GameEngine::TripoStudio
{
namespace
{
constexpr const char* kProtocolVersion = "2025-06-18";
constexpr const char* kClientName = "Lucia Editor";
// A Tripo call submits or reads a task; generation itself runs on Tripo's side.
constexpr std::chrono::seconds kRequestTimeout{120};
// A tool list with schemas, or a model asset with its signed links, is far below this.
constexpr size_t kMaxAnswerBytes = 8 * 1024 * 1024;

// Header names arrive in the server's case (lower case over HTTP/2).
std::string Header(const HttpClient::HttpResponse& response, std::string_view name)
{
    for (const auto& [key, value] : response.headers)
        if (EqualsIgnoreCase(key, name))
            return value;
    return {};
}

std::string JsonString(const nlohmann::json& obj, const char* key)
{
    if (!obj.is_object())
        return {};
    const auto it = obj.find(key);
    return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

std::string RpcError(const nlohmann::json& error)
{
    const std::string message = JsonString(error, "message");
    return message.empty() ? "Tripo returned an error without a message." : "Tripo: " + message;
}

std::string HttpErrorDetail(const HttpClient::HttpResponse& response)
{
    if (response.body.empty())
        return {};
    const nlohmann::json body = nlohmann::json::parse(response.body, nullptr, false);
    if (body.is_object())
    {
        if (const auto errIt = body.find("error"); errIt != body.end())
        {
            if (errIt->is_object())
            {
                const std::string msg = JsonString(*errIt, "message");
                if (!msg.empty())
                    return msg;
            }
            else if (errIt->is_string())
            {
                const std::string desc = JsonString(body, "error_description");
                if (!desc.empty())
                    return desc;
                if (!errIt->get_ref<const std::string&>().empty())
                    return errIt->get<std::string>();
            }
        }
        for (const char* key : {"message", "detail"})
        {
            const std::string val = JsonString(body, key);
            if (!val.empty())
                return val;
        }
    }
    std::string text = TrimWhitespace(response.body);
    constexpr size_t kMaxDetailLen = 240;
    if (text.size() > kMaxDetailLen)
        text.resize(kMaxDetailLen);
    return text;
}
} // namespace

McpHttpSession::McpHttpSession(std::string url) : m_Url(std::move(url)) {}

nlohmann::json McpHttpSession::FindMessage(std::string_view contentType, std::string_view body, int64_t id)
{
    const auto matches = [id](const nlohmann::json& message) {
        return message.is_object() && message.contains("id") && message["id"] == id;
    };
    if (!StartsWithIgnoreCase(contentType, "text/event-stream"))
    {
        nlohmann::json message = nlohmann::json::parse(body, nullptr, false);
        return matches(message) ? message : nlohmann::json();
    }
    nlohmann::json found;
    const SseParser::EventCallback take = [&found, &matches](const SseEvent& event) {
        if (!found.is_null() || event.Type != "message")
            return;
        nlohmann::json message = nlohmann::json::parse(event.Data, nullptr, false);
        if (matches(message))
            found = std::move(message);
    };
    SseParser parser;
    parser.Feed(body, take);
    // A stream that ends without a blank line still completes its last event.
    parser.Feed("\n\n", take);
    return found;
}

McpHttpSession::Posted McpHttpSession::Post(const nlohmann::json& message, const std::string& accessToken,
                                            const std::string& sessionId, std::string_view protocolVersion,
                                            const std::atomic<bool>* cancel)
{
    std::unordered_map<std::string, std::string> headers = {
        {"Accept", "application/json, text/event-stream"},
        {"Authorization", "Bearer " + accessToken},
    };
    if (!protocolVersion.empty())
        headers["MCP-Protocol-Version"] = std::string(protocolVersion);
    if (!sessionId.empty())
        headers["Mcp-Session-Id"] = sessionId;
    const HttpClient::HttpResponse response = HttpClient::PostJson(
        m_Url, headers, message.dump(),
        {.Timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kRequestTimeout),
         .MaxResponseBytes = kMaxAnswerBytes,
         .Cancellation = cancel});
    Posted posted;
    posted.Status = response.statusCode;
    posted.SessionId = Header(response, "Mcp-Session-Id");
    if (response.cancelled)
        posted.Error = "The Tripo request was cancelled.";
    else if (response.statusCode == 0)
        posted.Error = "Tripo did not answer: " + response.error;
    else if (message.contains("id") && response.statusCode / 100 == 2)
        posted.Message = FindMessage(Header(response, "Content-Type"), response.body, message["id"].get<int64_t>());
    else if (response.statusCode / 100 != 2)
    {
        const std::string methodName = message.value("method", std::string());
        const std::string detail = HttpErrorDetail(response);
        if (!detail.empty())
        {
            posted.Error = ": " + detail;
            Logger::Log::Warning("Tripo Studio MCP: {} returned HTTP {}: {}", methodName, response.statusCode, detail);
        }
        else
        {
            Logger::Log::Warning("Tripo Studio MCP: {} returned HTTP {} with empty body", methodName,
                                 response.statusCode);
        }
    }
    return posted;
}

McpAnswer McpHttpSession::Open(const std::string& accessToken, const std::atomic<bool>* cancel)
{
    const int64_t id = m_NextId++;
    const nlohmann::json initialize = {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", "initialize"},
        {"params",
         {{"protocolVersion", kProtocolVersion},
          {"capabilities", nlohmann::json::object()},
          {"clientInfo", {{"name", kClientName}, {"version", "1"}}}}},
    };
    // MCP Streamable HTTP specifies protocolVersion in the initialize body;
    // the MCP-Protocol-Version header belongs only on subsequent requests.
    const Posted opened = Post(initialize, accessToken, {}, {}, cancel);
    if (opened.Status == 401)
        return {.Unauthorized = true};
    if (opened.Status != 0 && opened.Message.is_null())
    {
        return {.Error = "Tripo answered the session start with HTTP " + std::to_string(opened.Status) +
                         (opened.Error.empty() ? "." : opened.Error)};
    }
    if (!opened.Error.empty())
        return {.Error = opened.Error};
    if (opened.Message.contains("error"))
        return {.Error = RpcError(opened.Message["error"])};

    const nlohmann::json& result = opened.Message["result"];
    m_Instructions = JsonString(result, "instructions");
    std::string negotiatedVersion = JsonString(result, "protocolVersion");
    m_ProtocolVersion = negotiatedVersion.empty() ? std::string(kProtocolVersion) : std::move(negotiatedVersion);
    m_SessionId = opened.SessionId;
    const nlohmann::json initialized = {{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}};
    const Posted notified = Post(initialized, accessToken, m_SessionId, m_ProtocolVersion, cancel);
    if (notified.Status != 0 && notified.Status / 100 != 2)
        return {.Error = "Tripo answered notifications/initialized with HTTP " + std::to_string(notified.Status) +
                         (notified.Error.empty() ? "." : notified.Error)};
    if (!notified.Error.empty())
        return {.Error = notified.Error};
    m_Open = true;
    return {};
}

McpAnswer McpHttpSession::Request(std::string_view method, const nlohmann::json& params,
                                  const std::string& accessToken, const std::atomic<bool>* cancel)
{
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::string sessionId;
        std::string protocolVersion;
        {
            std::lock_guard lock(m_Mutex);
            if (!m_Open)
                if (McpAnswer opened = Open(accessToken, cancel); !opened.Ok())
                    return opened;
            sessionId = m_SessionId;
            protocolVersion = m_ProtocolVersion;
        }
        const int64_t id = m_NextId++;
        const nlohmann::json request = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
        const Posted posted = Post(request, accessToken, sessionId, protocolVersion, cancel);
        if (posted.Status == 401)
            return {.Unauthorized = true};
        if (posted.Status == 404 && !sessionId.empty() && attempt == 0)
        {
            // The server ended the session: open a new one and send the request again.
            Reset();
            continue;
        }
        if (posted.Status != 0 && posted.Message.is_null())
        {
            return {.Error = "Tripo answered " + std::string(method) + " with HTTP " +
                             std::to_string(posted.Status) + (posted.Error.empty() ? "." : posted.Error)};
        }
        if (!posted.Error.empty())
            return {.Error = posted.Error};
        if (posted.Message.contains("error"))
            return {.Error = RpcError(posted.Message["error"])};
        return {.Result = posted.Message["result"]};
    }
    return {.Error = "Tripo ended the session twice in a row."};
}

std::string McpHttpSession::Instructions() const
{
    std::lock_guard lock(m_Mutex);
    return m_Instructions;
}

void McpHttpSession::Reset()
{
    std::lock_guard lock(m_Mutex);
    m_Open = false;
    m_SessionId.clear();
    m_ProtocolVersion.clear();
    m_Instructions.clear();
}
} // namespace GameEngine::TripoStudio
