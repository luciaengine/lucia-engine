#include "Editor/OhMyGame/OhMyGameClient.h"

#include "Platform/HttpClient.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace GameEngine::Editor::OhMyGame
{
namespace
{
using Json = nlohmann::json;

constexpr std::chrono::milliseconds kDefaultCallWait = std::chrono::milliseconds(45000);
constexpr std::chrono::milliseconds kDefaultPollWait = std::chrono::milliseconds(2000);
constexpr size_t kMaxResponseBytes = size_t{16} * 1024 * 1024;

std::string TrimAscii(std::string_view value)
{
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0)
        value.remove_prefix(1);
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0)
        value.remove_suffix(1);
    return std::string(value);
}

bool IsHttpUrl(std::string_view url)
{
    return url.starts_with("http://") || url.starts_with("https://");
}

std::string ReadEnvString(const char* name)
{
#if defined(_WIN32)
    char* raw = nullptr;
    size_t len = 0;
    if (_dupenv_s(&raw, &len, name) != 0 || raw == nullptr)
        return {};
    std::string value(raw);
    std::free(raw);
    return value;
#else
    const char* raw = std::getenv(name);
    return raw ? std::string(raw) : std::string();
#endif
}

std::unordered_map<std::string, std::string> BuildAuthHeaders(const Endpoint& endpoint,
                                                              const std::filesystem::path& projectRoot = {})
{
    std::unordered_map<std::string, std::string> headers;
    if (!endpoint.Token.empty())
        headers["Authorization"] = "Bearer " + endpoint.Token;
    if (!projectRoot.empty())
        headers["x-omg-cwd"] = HttpClient::UrlEncode(projectRoot.generic_string());
    return headers;
}

void ApplyResultObject(const Json& resultJson, CallResult& out)
{
    if (!resultJson.is_object())
        return;
    if (auto it = resultJson.find("text"); it != resultJson.end() && it->is_string())
        out.Text = it->get<std::string>();
    if (auto it = resultJson.find("data"); it != resultJson.end() && !it->is_null())
        out.DataJson = it->dump();
    if (auto it = resultJson.find("files"); it != resultJson.end() && it->is_array())
    {
        out.Files.clear();
        for (const Json& file : *it)
        {
            if (file.is_string())
                out.Files.push_back(file.get<std::string>());
        }
    }
}

void ApplyErrorObject(const Json& errorJson, CallResult& out)
{
    if (!errorJson.is_object())
        return;
    if (auto it = errorJson.find("code"); it != errorJson.end() && it->is_string())
        out.ErrorCode = it->get<std::string>();
    if (auto it = errorJson.find("message"); it != errorJson.end() && it->is_string())
        out.ErrorMessage = it->get<std::string>();
}

void ApplyJobObject(const Json& jobJson, CallResult& out)
{
    if (!jobJson.is_object())
        return;
    if (auto it = jobJson.find("id"); it != jobJson.end() && it->is_string())
        out.JobId = it->get<std::string>();
    if (auto it = jobJson.find("status"); it != jobJson.end() && it->is_string())
        out.JobStatus = it->get<std::string>();

    if (out.JobStatus == "succeeded")
    {
        out.Ok = true;
        if (auto it = jobJson.find("result"); it != jobJson.end())
            ApplyResultObject(*it, out);
    }
    else if (out.JobStatus == "failed")
    {
        out.Ok = false;
        if (auto it = jobJson.find("error"); it != jobJson.end())
            ApplyErrorObject(*it, out);
        if (out.ErrorCode.empty())
            out.ErrorCode = "failed";
        if (out.ErrorMessage.empty())
            out.ErrorMessage = "OhMyGame job failed.";
    }
    else if (out.JobStatus == "cancelled")
    {
        out.Ok = false;
        out.Cancelled = true;
        out.ErrorCode = "cancelled";
        out.ErrorMessage = "OhMyGame job was cancelled.";
    }
}

CallResult ParseEnvelope(const HttpClient::HttpResponse& response)
{
    CallResult out;
    out.StatusCode = response.statusCode;
    if (response.cancelled)
    {
        out.Cancelled = true;
        out.ErrorCode = "cancelled";
        out.ErrorMessage = "Request cancelled.";
        return out;
    }

    const Json body = Json::parse(response.body, nullptr, false);
    if (!body.is_object())
    {
        out.ErrorCode = response.success ? "invalid_response" : "unavailable";
        out.ErrorMessage = !response.error.empty()
                               ? response.error
                               : ("Unexpected OhMyGame response (HTTP " + std::to_string(response.statusCode) + ").");
        return out;
    }

    if (body.contains("ok") && body["ok"].is_boolean() && body["ok"].get<bool>())
    {
        if (auto it = body.find("result"); it != body.end() && it->is_object())
        {
            out.Ok = true;
            ApplyResultObject(*it, out);
            return out;
        }
        if (auto it = body.find("job"); it != body.end() && it->is_object())
        {
            ApplyJobObject(*it, out);
            return out;
        }
        out.Ok = true;
        return out;
    }

    if (auto it = body.find("job"); it != body.end() && it->is_object() && !body.contains("error"))
    {
        ApplyJobObject(*it, out);
        return out;
    }

    if (auto it = body.find("confirm"); it != body.end() && it->is_object())
    {
        out.ErrorCode = "confirm_required";
        if (auto msg = it->find("message"); msg != it->end() && msg->is_string())
            out.ErrorMessage = msg->get<std::string>();
        else if (auto summary = it->find("summary"); summary != it->end() && summary->is_string())
            out.ErrorMessage = summary->get<std::string>();
        else
            out.ErrorMessage = "OhMyGame requires confirmation before running this action.";
        return out;
    }

    if (auto it = body.find("error"); it != body.end() && it->is_object())
    {
        ApplyErrorObject(*it, out);
        if (out.ErrorCode.empty())
            out.ErrorCode = "failed";
        if (out.ErrorMessage.empty())
            out.ErrorMessage = "OhMyGame request failed (HTTP " + std::to_string(response.statusCode) + ").";
        return out;
    }

    out.ErrorCode = "failed";
    out.ErrorMessage = !response.error.empty()
                           ? response.error
                           : ("OhMyGame request failed (HTTP " + std::to_string(response.statusCode) + ").");
    return out;
}
} // namespace

std::filesystem::path DefaultHomeDirectory()
{
    if (const std::string envHome = TrimAscii(ReadEnvString("OMG_HOME")); !envHome.empty())
        return std::filesystem::path(envHome);
#if defined(_WIN32)
    const std::string userProfile = TrimAscii(ReadEnvString("USERPROFILE"));
    if (!userProfile.empty())
        return std::filesystem::path(userProfile) / ".ohmygame";
#else
    const std::string home = TrimAscii(ReadEnvString("HOME"));
    if (!home.empty())
        return std::filesystem::path(home) / ".ohmygame";
#endif
    return std::filesystem::path(".ohmygame");
}

std::string NormalizeBaseUrl(std::string_view url)
{
    std::string normalized = TrimAscii(url);
    while (!normalized.empty() && normalized.back() == '/')
        normalized.pop_back();
    return normalized;
}

std::optional<Endpoint> ReadEndpointFile(const std::filesystem::path& homeDir)
{
    const std::filesystem::path root = homeDir.empty() ? DefaultHomeDirectory() : homeDir;
    const std::filesystem::path endpointPath = root / "run" / "endpoint.json";

    std::ifstream file(endpointPath, std::ios::binary);
    if (!file.is_open())
        return std::nullopt;

    std::ostringstream buffer;
    buffer << file.rdbuf();
    const Json parsed = Json::parse(buffer.str(), nullptr, false);
    if (!parsed.is_object())
        return std::nullopt;

    Endpoint endpoint;
    if (auto it = parsed.find("url"); it != parsed.end() && it->is_string())
        endpoint.Url = NormalizeBaseUrl(it->get<std::string>());
    if (auto it = parsed.find("token"); it != parsed.end() && it->is_string())
        endpoint.Token = TrimAscii(it->get<std::string>());
    if (!IsHttpUrl(endpoint.Url) || endpoint.Token.empty())
        return std::nullopt;

    if (auto it = parsed.find("protocolVersion"); it != parsed.end() && it->is_number_integer())
        endpoint.ProtocolVersion = it->get<int>();
    if (auto it = parsed.find("pid"); it != parsed.end() && it->is_number_integer())
        endpoint.Pid = it->get<int64_t>();
    if (auto it = parsed.find("startedAt"); it != parsed.end() && it->is_string())
        endpoint.StartedAt = it->get<std::string>();

    return endpoint;
}

bool CheckHealth(const std::string& baseUrl,
                 std::chrono::milliseconds timeout,
                 const std::atomic<bool>* cancel)
{
    const std::string normalized = NormalizeBaseUrl(baseUrl);
    if (!IsHttpUrl(normalized) || !HttpClient::IsAvailable())
        return false;

    HttpClient::GetOptions options;
    options.Timeout = timeout;
    options.MaxResponseBytes = 64 * 1024;
    options.Cancellation = cancel;
    const HttpClient::HttpResponse response = HttpClient::Get(normalized + "/v1/health", {}, options);
    return response.success && response.statusCode == 200;
}

std::optional<Endpoint> ResolveRunningEndpoint(const std::filesystem::path& homeDir,
                                               const std::atomic<bool>* cancel)
{
    std::optional<Endpoint> endpoint = ReadEndpointFile(homeDir);
    if (!endpoint)
        return std::nullopt;
    if (!CheckHealth(endpoint->Url, std::chrono::milliseconds(2000), cancel))
        return std::nullopt;
    return endpoint;
}

CallResult CallEntry(const Endpoint& endpoint,
                     std::string_view entryName,
                     std::string_view inputJson,
                     const std::filesystem::path& projectRoot,
                     bool approveYes,
                     std::chrono::milliseconds waitMs,
                     const std::atomic<bool>* cancel)
{
    CallResult out;
    const std::string baseUrl = NormalizeBaseUrl(endpoint.Url);
    if (!IsHttpUrl(baseUrl) || endpoint.Token.empty())
    {
        out.ErrorCode = "invalid_input";
        out.ErrorMessage = "OhMyGame endpoint URL or token is missing.";
        return out;
    }
    if (!HttpClient::IsAvailable())
    {
        out.ErrorCode = "unavailable";
        out.ErrorMessage = "HTTP requests are unavailable in this build.";
        return out;
    }

    const int64_t waitMsValue = std::max<int64_t>(0, waitMs.count());
    std::string url = baseUrl + "/v1/call/" + HttpClient::UrlEncode(std::string(entryName)) +
                      "?wait=" + std::to_string(waitMsValue);
    if (approveYes)
        url += "&yes=1";

    HttpClient::PostOptions options;
    options.Timeout = std::max(waitMs + std::chrono::seconds(15), std::chrono::milliseconds(30000));
    options.MaxResponseBytes = kMaxResponseBytes;
    options.Cancellation = cancel;

    const std::string body = inputJson.empty() ? std::string("{}") : std::string(inputJson);
    const HttpClient::HttpResponse response =
        HttpClient::PostJson(url, BuildAuthHeaders(endpoint, projectRoot), body, options);
    return ParseEnvelope(response);
}

bool CancelJob(const Endpoint& endpoint, std::string_view jobId)
{
    const std::string baseUrl = NormalizeBaseUrl(endpoint.Url);
    if (!IsHttpUrl(baseUrl) || endpoint.Token.empty() || jobId.empty() || !HttpClient::IsAvailable())
        return false;

    HttpClient::PostOptions options;
    options.Timeout = std::chrono::seconds(5);
    options.MaxResponseBytes = 64 * 1024;
    const std::string url = baseUrl + "/v1/jobs/" + HttpClient::UrlEncode(std::string(jobId)) + "/cancel";
    const HttpClient::HttpResponse response =
        HttpClient::PostJson(url, BuildAuthHeaders(endpoint), "{}", options);
    return response.success && response.statusCode >= 200 && response.statusCode < 300;
}

CallResult WaitForJob(const Endpoint& endpoint,
                      std::string_view jobId,
                      std::chrono::milliseconds pollWaitMs,
                      std::chrono::milliseconds totalTimeout,
                      const std::atomic<bool>* cancel)
{
    CallResult out;
    const std::string baseUrl = NormalizeBaseUrl(endpoint.Url);
    if (!IsHttpUrl(baseUrl) || endpoint.Token.empty() || jobId.empty())
    {
        out.ErrorCode = "invalid_input";
        out.ErrorMessage = "OhMyGame endpoint or job ID is missing.";
        return out;
    }

    const auto deadline = std::chrono::steady_clock::now() + totalTimeout;
    const std::string encodedId = HttpClient::UrlEncode(std::string(jobId));
    const auto headers = BuildAuthHeaders(endpoint);

    while (true)
    {
        if (cancel && cancel->load(std::memory_order_relaxed))
        {
            CancelJob(endpoint, jobId);
            out.Cancelled = true;
            out.JobId = std::string(jobId);
            out.JobStatus = "cancelled";
            out.ErrorCode = "cancelled";
            out.ErrorMessage = "OhMyGame job cancelled.";
            return out;
        }

        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0)
        {
            out.JobId = std::string(jobId);
            out.JobStatus = "running";
            out.ErrorCode = "timeout";
            out.ErrorMessage = "Timed out waiting for OhMyGame job " + std::string(jobId) + ".";
            return out;
        }

        const auto waitChunk = std::min(std::max<std::chrono::milliseconds>(pollWaitMs, std::chrono::milliseconds(100)),
                                        remaining);
        const std::string url = baseUrl + "/v1/jobs/" + encodedId + "?wait=" + std::to_string(waitChunk.count());

        HttpClient::GetOptions options;
        options.Timeout = waitChunk + std::chrono::seconds(10);
        options.MaxResponseBytes = kMaxResponseBytes;
        options.Cancellation = cancel;

        const HttpClient::HttpResponse response = HttpClient::Get(url, headers, options);
        if (response.cancelled || (cancel && cancel->load(std::memory_order_relaxed)))
        {
            CancelJob(endpoint, jobId);
            out.Cancelled = true;
            out.JobId = std::string(jobId);
            out.JobStatus = "cancelled";
            out.ErrorCode = "cancelled";
            out.ErrorMessage = "OhMyGame job cancelled.";
            return out;
        }

        out = ParseEnvelope(response);
        if (out.JobId.empty())
            out.JobId = std::string(jobId);
        if (out.Ok || out.Cancelled || out.JobStatus == "failed" || out.JobStatus == "cancelled" ||
            out.JobStatus != "running")
        {
            return out;
        }
    }
}

CallResult CallAndWait(const Endpoint& endpoint,
                       std::string_view entryName,
                       std::string_view inputJson,
                       const std::filesystem::path& projectRoot,
                       bool approveYes,
                       std::chrono::milliseconds totalTimeout,
                       const std::atomic<bool>* cancel)
{
    const auto start = std::chrono::steady_clock::now();
    const auto initialWait = std::min(kDefaultCallWait, totalTimeout);
    CallResult result = CallEntry(endpoint, entryName, inputJson, projectRoot, approveYes, initialWait, cancel);
    if (result.Cancelled && !result.JobId.empty())
    {
        CancelJob(endpoint, result.JobId);
        return result;
    }
    if (result.JobStatus == "running" && !result.JobId.empty())
    {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        const auto remaining = totalTimeout - elapsed;
        if (remaining.count() <= 0)
        {
            result.ErrorCode = "timeout";
            result.ErrorMessage = "Timed out waiting for OhMyGame job " + result.JobId + ".";
            return result;
        }
        return WaitForJob(endpoint, result.JobId, kDefaultPollWait, remaining, cancel);
    }
    return result;
}
} // namespace GameEngine::Editor::OhMyGame
