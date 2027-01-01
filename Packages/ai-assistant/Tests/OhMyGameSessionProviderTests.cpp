#include "Editor/OhMyGame/OhMyGameClient.h"
#include "Providers/CancelToken.h"
#include "Providers/OhMyGameSessionProvider.h"
#include "RecordingTurnEvents.h"

#include "LoopbackServer.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace GameEngine
{
namespace
{
using Json = nlohmann::json;

void SendJson(SocketHandle client, const char* status, const std::string& body)
{
    const std::string response = std::string("HTTP/1.1 ") + status +
                                 "\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    LoopbackServer::Send(client, response);
}

std::string ExtractRequestPath(const std::string& rawRequest)
{
    const size_t firstSpace = rawRequest.find(' ');
    if (firstSpace == std::string::npos)
        return {};
    const size_t secondSpace = rawRequest.find(' ', firstSpace + 1);
    if (secondSpace == std::string::npos)
        return {};
    return rawRequest.substr(firstSpace + 1, secondSpace - firstSpace - 1);
}

std::string ExtractRequestBody(const std::string& rawRequest)
{
    const size_t headerEnd = rawRequest.find("\r\n\r\n");
    return headerEnd == std::string::npos ? std::string() : rawRequest.substr(headerEnd + 4);
}
} // namespace

TEST(OhMyGameSessionProviderTests, ReadsValidEndpointFileAndRejectsMalformedOnes)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("ge_omg_endpoint"));
    const std::filesystem::path runDir = temp.Path() / "run";
    std::filesystem::create_directories(runDir);

    EXPECT_FALSE(Editor::OhMyGame::ReadEndpointFile(temp.Path()).has_value());

    {
        std::ofstream bad(runDir / "endpoint.json");
        bad << "{not json";
    }
    EXPECT_FALSE(Editor::OhMyGame::ReadEndpointFile(temp.Path()).has_value());

    {
        std::ofstream missingToken(runDir / "endpoint.json");
        missingToken << R"({"url":"http://127.0.0.1:4123"})";
    }
    EXPECT_FALSE(Editor::OhMyGame::ReadEndpointFile(temp.Path()).has_value());

    {
        std::ofstream valid(runDir / "endpoint.json");
        valid << R"({"protocolVersion":1,"url":"http://127.0.0.1:4123/","token":"secret-tok","pid":42,"startedAt":"2026-12-30T12:00:00Z"})";
    }
    const auto parsed = Editor::OhMyGame::ReadEndpointFile(temp.Path());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->ProtocolVersion, 1);
    EXPECT_EQ(parsed->Url, "http://127.0.0.1:4123");
    EXPECT_EQ(parsed->Token, "secret-tok");
    EXPECT_EQ(parsed->Pid, 42);
}

TEST(OhMyGameSessionProviderTests, CheckSetupPassesAgainstHealthyDaemonAndFailsWhenMissing)
{
    LoopbackServer server([](LoopbackServer& srv, SocketHandle client) {
        const std::string path = ExtractRequestPath(srv.LastRequest());
        if (path == "/v1/health")
            SendJson(client, "200 OK", R"({"ok":true})");
        else
            SendJson(client, "404 Not Found", R"({"ok":false})");
    });

    const TestUtils::ScopedTempDir emptyHome(TestUtils::MakeUniqueTempDirectory("ge_omg_missing"));
    OhMyGameSessionProvider missing(emptyHome.Path(), emptyHome.Path());
    CancelToken cancel;
    const SetupStatus missingStatus = missing.CheckSetup(cancel, SetupSurface::SettingsPage, nullptr);
    ASSERT_EQ(missingStatus.Steps.size(), 2u);
    EXPECT_EQ(missingStatus.Steps[0].State, SetupStepState::Failed);

    Editor::OhMyGame::Endpoint endpoint;
    endpoint.Url = server.Url();
    endpoint.Token = "test-token";
    OhMyGameSessionProvider live(emptyHome.Path(), endpoint);
    const SetupStatus liveStatus = live.CheckSetup(cancel, SetupSurface::SettingsPage, nullptr);
    ASSERT_EQ(liveStatus.Steps.size(), 2u);
    EXPECT_EQ(liveStatus.Steps[0].State, SetupStepState::Passed);
    EXPECT_EQ(liveStatus.Steps[1].State, SetupStepState::Passed);
}

TEST(OhMyGameSessionProviderTests, RunTurnSendsBearerTokenAndCwdAndEmitsSessionAndText)
{
    std::mutex mu;
    std::string capturedRequest;
    LoopbackServer server([&](LoopbackServer& srv, SocketHandle client) {
        const std::string raw = srv.LastRequest();
        const std::string path = ExtractRequestPath(raw);
        if (path == "/v1/health")
        {
            SendJson(client, "200 OK", R"({"ok":true})");
            return;
        }
        {
            std::lock_guard lock(mu);
            capturedRequest = raw;
        }
        const Json reply = {
            {"ok", true},
            {"result", {
                {"text", "Scene ready."},
                {"data", {{"chat", "chat-123"}, {"model", "pi/default"}, {"inputTokens", 12}, {"outputTokens", 4}}},
            }},
        };
        SendJson(client, "200 OK", reply.dump());
    });

    Editor::OhMyGame::Endpoint endpoint;
    endpoint.Url = server.Url();
    endpoint.Token = "abc-token";
    const std::filesystem::path projectRoot = "/tmp/my-lucia-project";
    OhMyGameSessionProvider provider(projectRoot, endpoint);

    AgentTurnRequest request;
    request.UserText = "Build a forest clearing";
    request.SessionId = "chat-prev";
    request.Model = "pi/default";

    RecordingTurnEvents events;
    CancelToken cancel;
    provider.RunTurn(request, events, cancel);

    ASSERT_EQ(events.FinishedCount, 1);
    EXPECT_EQ(events.Result.Outcome, TurnOutcome::Succeeded);
    EXPECT_EQ(events.Result.Text, "Scene ready.");
    EXPECT_EQ(events.Result.Model, "pi/default");
    EXPECT_EQ(events.Result.InputTokens, 12u);
    EXPECT_EQ(events.Result.OutputTokens, 4u);
    ASSERT_GE(events.Log.size(), 3u);
    EXPECT_EQ(events.Log[0], "session:chat-123");
    EXPECT_EQ(events.Log[1], "delta:Scene ready.");
    EXPECT_EQ(events.Log[2], "finished:Scene ready.");

    std::lock_guard lock(mu);
    EXPECT_NE(capturedRequest.find("POST /v1/call/chat_send?"), std::string::npos);
    EXPECT_NE(capturedRequest.find("Bearer abc-token"), std::string::npos);
    EXPECT_NE(capturedRequest.find("x-omg-cwd:"), std::string::npos);
    const Json sent = Json::parse(ExtractRequestBody(capturedRequest), nullptr, false);
    ASSERT_TRUE(sent.is_object());
    EXPECT_EQ(sent["text"], "Build a forest clearing");
    EXPECT_EQ(sent["chat"], "chat-prev");
    EXPECT_EQ(sent["model"], "pi/default");
}

TEST(OhMyGameSessionProviderTests, RunTurnPollsAsyncJobUntilSucceeded)
{
    std::atomic<int> pollCount{0};
    LoopbackServer server([&](LoopbackServer& srv, SocketHandle client) {
        const std::string path = ExtractRequestPath(srv.LastRequest());
        if (path == "/v1/health")
        {
            SendJson(client, "200 OK", R"({"ok":true})");
            return;
        }
        if (path.starts_with("/v1/call/chat_send"))
        {
            SendJson(client, "202 Accepted", R"({"ok":true,"job":{"id":"job-99","status":"running"}})");
            return;
        }
        if (path.starts_with("/v1/jobs/job-99"))
        {
            if (++pollCount == 1)
            {
                SendJson(client, "200 OK", R"({"ok":true,"job":{"id":"job-99","status":"running"}})");
                return;
            }
            const Json done = {
                {"ok", true},
                {"job", {
                    {"id", "job-99"},
                    {"status", "succeeded"},
                    {"result", {{"text", "Finished async."}, {"data", {{"chatId", "chat-async"}}}}},
                }},
            };
            SendJson(client, "200 OK", done.dump());
            return;
        }
        SendJson(client, "404 Not Found", R"({"ok":false})");
    });

    Editor::OhMyGame::Endpoint endpoint{1, server.Url(), "tok", 1, ""};
    OhMyGameSessionProvider provider("/tmp/proj", endpoint);
    AgentTurnRequest request;
    request.UserText = "Long turn";
    RecordingTurnEvents events;
    CancelToken cancel;
    provider.RunTurn(request, events, cancel);

    EXPECT_EQ(pollCount.load(), 2);
    ASSERT_EQ(events.FinishedCount, 1);
    EXPECT_EQ(events.Result.Outcome, TurnOutcome::Succeeded);
    EXPECT_EQ(events.Result.Text, "Finished async.");
    EXPECT_EQ(events.Log[0], "session:chat-async");
}

TEST(OhMyGameSessionProviderTests, RunTurnCancelsRunningJobAndReportsStopped)
{
    std::atomic<bool> cancelPosted{false};
    std::atomic<bool> jobStarted{false};
    LoopbackServer server([&](LoopbackServer& srv, SocketHandle client) {
        const std::string path = ExtractRequestPath(srv.LastRequest());
        if (path == "/v1/health")
        {
            SendJson(client, "200 OK", R"({"ok":true})");
            return;
        }
        if (path.starts_with("/v1/call/chat_send"))
        {
            jobStarted.store(true);
            SendJson(client, "202 Accepted", R"({"ok":true,"job":{"id":"job-cancel","status":"running"}})");
            return;
        }
        if (path == "/v1/jobs/job-cancel/cancel")
        {
            cancelPosted.store(true);
            SendJson(client, "200 OK", R"({"ok":true})");
            return;
        }
        if (path.starts_with("/v1/jobs/job-cancel"))
        {
            SendJson(client, "200 OK", R"({"ok":true,"job":{"id":"job-cancel","status":"running"}})");
            return;
        }
        SendJson(client, "404 Not Found", R"({"ok":false})");
    });

    Editor::OhMyGame::Endpoint endpoint{1, server.Url(), "tok", 1, ""};
    OhMyGameSessionProvider provider("/tmp/proj", endpoint);
    AgentTurnRequest request;
    request.UserText = "Cancel me";
    RecordingTurnEvents events;
    CancelToken cancel;
    std::thread canceller([&] {
        while (!jobStarted.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        cancel.Cancel();
    });

    provider.RunTurn(request, events, cancel);
    canceller.join();

    ASSERT_EQ(events.FinishedCount, 1);
    EXPECT_EQ(events.Result.Outcome, TurnOutcome::Stopped);
    EXPECT_TRUE(cancelPosted.load());
}

TEST(OhMyGameSessionProviderTests, RunTurnMarksSessionNotFoundOnMissingChatError)
{
    LoopbackServer server([](LoopbackServer& srv, SocketHandle client) {
        const std::string path = ExtractRequestPath(srv.LastRequest());
        if (path == "/v1/health")
        {
            SendJson(client, "200 OK", R"({"ok":true})");
            return;
        }
        SendJson(client, "404 Not Found",
                 R"({"ok":false,"error":{"code":"not_found","message":"Chat does not exist."}})");
    });

    Editor::OhMyGame::Endpoint endpoint{1, server.Url(), "tok", 1, ""};
    OhMyGameSessionProvider provider("/tmp/proj", endpoint);
    AgentTurnRequest request;
    request.UserText = "Continue";
    request.SessionId = "missing-chat";
    RecordingTurnEvents events;
    CancelToken cancel;
    provider.RunTurn(request, events, cancel);

    ASSERT_EQ(events.FinishedCount, 1);
    EXPECT_EQ(events.Result.Outcome, TurnOutcome::Failed);
    EXPECT_TRUE(events.Result.SessionNotFound);
}

TEST(OhMyGameSessionProviderTests, RefusesAnUnrepresentableReferenceBeforeOpeningAConversation)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("ge_omg_clip"));
    OhMyGameSessionProvider provider(temp.Path(), temp.Path());
    PromptFile reference{.Name = "wake.mp4", .Kind = PromptFileKind::Image, .MediaType = "image/png",
                         .Bytes = "samples", .FrameTimesMs = {11, 12, 13, 14, 15, 16}};
    AgentTurnRequest request;
    request.Images = {&reference, 1};
    RecordingTurnEvents events;
    provider.RunTurn(request, events, CancelToken{});
    EXPECT_EQ(events.Result.Outcome, TurnOutcome::Failed);
    EXPECT_NE(events.Result.Error.find("project image"), std::string::npos) << events.Result.Error;
}
} // namespace GameEngine
