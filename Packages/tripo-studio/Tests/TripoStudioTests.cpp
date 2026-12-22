#include "Connection/McpHttpSession.h"
#include "Connection/TripoConnection.h"
#include "Connection/TripoOAuth.h"
#include "Import/TripoImageUpload.h"
#include "Import/TripoModelImport.h"
#include "TripoToolRequests.h"
#include "Workflow/TripoCanvasModelProvider.h"

#include "DebugServer/DebugServerReply.h"
#include "Platform/HttpClient.h"
#include "LoopbackServer.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
// One request as the fake server read it.
struct ReadRequest
{
    std::string Method;
    std::string Path;
    std::string Head;
    std::string Body;
};

ReadRequest Parse(const std::string& raw)
{
    ReadRequest request;
    const size_t lineEnd = raw.find("\r\n");
    const std::string line = raw.substr(0, lineEnd);
    const size_t space = line.find(' ');
    request.Method = line.substr(0, space);
    request.Path = line.substr(space + 1, line.find(' ', space + 1) - space - 1);
    const size_t headEnd = raw.find("\r\n\r\n");
    request.Head = raw.substr(0, headEnd);
    request.Body = headEnd == std::string::npos ? std::string() : raw.substr(headEnd + 4);
    return request;
}

void Reply(SocketHandle client, int status, std::string_view contentType, std::string_view body,
           std::string_view extraHeaders = {})
{
    std::string head = "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: " + std::string(contentType) +
                       "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n" +
                       std::string(extraHeaders) + "\r\n";
    LoopbackServer::Send(client, head + std::string(body));
}

// Tripo's OAuth and MCP endpoints on one loopback origin. The server accepts the access token
// it issued last and refuses older ones, so a test can expire a token by issuing a new one.
class FakeTripo
{
public:
    FakeTripo() : m_Server([this](LoopbackServer& server, SocketHandle client) { Respond(server, client); }) {}

    std::string McpUrl() const { return m_Server.Url("/mcp"); }

    std::vector<ReadRequest> Requests() const
    {
        std::lock_guard lock(m_Mutex);
        return m_Requests;
    }

    std::vector<std::string> McpMethods() const
    {
        std::vector<std::string> methods;
        for (const ReadRequest& request : Requests())
            if (request.Path == "/mcp")
                methods.push_back(nlohmann::json::parse(request.Body).value("method", std::string()));
        return methods;
    }

    /// The next MCP request is refused with 401, as for a token that expired at Tripo.
    void ExpireAccessToken()
    {
        std::lock_guard lock(m_Mutex);
        m_AcceptedToken = "expired";
    }

    /// The next MCP request on the open session is answered 404, as for a session Tripo ended.
    void EndSession()
    {
        std::lock_guard lock(m_Mutex);
        m_SessionEnded = true;
    }

    std::string ModelUrl;
    std::string NegotiatedProtocolVersion = "2025-06-18";
    bool RejectInitializeProtocolHeader = false;
    std::vector<std::string> ProtectedResourceScopes = {"mcp"};
    bool AdvertiseWorkflowTools = false;
    bool UseUnsafeUploadUrl = false;
    int TaskPollsBeforeSuccess = 1;
    std::string LastUploadedBody;
    std::string LastUploadedHead;
    std::vector<std::string> CalledTools;
    std::unordered_map<std::string, nlohmann::json> LastArgumentsByTool;

private:
    void Respond(LoopbackServer& server, SocketHandle client)
    {
        const ReadRequest request = Parse(server.LastRequest());
        {
            std::lock_guard lock(m_Mutex);
            m_Requests.push_back(request);
        }
        const std::string origin = server.Url("");
        if (request.Path == "/upload/ref-1" && request.Method == "PUT")
        {
            std::lock_guard lock(m_Mutex);
            LastUploadedHead = request.Head;
            LastUploadedBody = request.Body;
            return Reply(client, 200, "application/json", "{}");
        }
        if (request.Path == "/.well-known/oauth-protected-resource/mcp")
            return Reply(client, 200, "application/json",
                         nlohmann::json{{"resource", origin + "/mcp"},
                                        {"authorization_servers", {origin}},
                                        {"scopes_supported", ProtectedResourceScopes}}
                             .dump());
        if (request.Path == "/.well-known/oauth-authorization-server")
            return Reply(client, 200, "application/json",
                         nlohmann::json{{"issuer", origin},
                                        {"authorization_endpoint", origin + "/authorize"},
                                        {"token_endpoint", origin + "/token"},
                                        {"registration_endpoint", origin + "/register"},
                                        {"revocation_endpoint", origin + "/revoke"}}
                             .dump());
        if (request.Path == "/register")
            return Reply(client, 201, "application/json", R"({"client_id":"client-1"})");
        if (request.Path == "/token")
            return Token(client, request);
        if (request.Path == "/revoke")
            return Reply(client, 200, "application/json", "{}");
        if (request.Path == "/mcp")
            return Mcp(client, request);
        Reply(client, 404, "text/plain", "not found");
    }

    void Token(SocketHandle client, const ReadRequest& request)
    {
        std::lock_guard lock(m_Mutex);
        const bool code = request.Body.find("grant_type=authorization_code") != std::string::npos &&
                          request.Body.find("code=code-1") != std::string::npos &&
                          request.Body.find("code_verifier=") != std::string::npos;
        const bool refresh = request.Body.find("grant_type=refresh_token") != std::string::npos &&
                             request.Body.find("refresh_token=refresh-1") != std::string::npos;
        if (!code && !refresh)
            return Reply(client, 400, "application/json", R"({"error":"invalid_grant"})");
        m_AcceptedToken = "access-" + std::to_string(++m_IssuedTokens);
        Reply(client, 200, "application/json",
              nlohmann::json{{"access_token", m_AcceptedToken}, {"refresh_token", "refresh-1"}, {"expires_in", 3600}}
                  .dump());
    }

    void Mcp(SocketHandle client, const ReadRequest& request)
    {
        std::lock_guard lock(m_Mutex);
        if (request.Head.find("Authorization: Bearer " + m_AcceptedToken + "\r\n") == std::string::npos &&
            !request.Head.ends_with("Authorization: Bearer " + m_AcceptedToken))
            return Reply(client, 401, "application/json", "{}");
        const nlohmann::json message = nlohmann::json::parse(request.Body);
        const std::string method = message.value("method", std::string());
        if (method == "initialize")
        {
            if (RejectInitializeProtocolHeader &&
                (request.Head.find("MCP-Protocol-Version:") != std::string::npos ||
                 request.Head.find("mcp-protocol-version:") != std::string::npos))
            {
                return Reply(client, 400, "application/json",
                             R"({"error":"MCP-Protocol-Version header is forbidden on initialize"})");
            }
            return Reply(client, 200, "application/json",
                         nlohmann::json{{"jsonrpc", "2.0"},
                                        {"id", message["id"]},
                                        {"result",
                                         {{"protocolVersion", NegotiatedProtocolVersion},
                                          {"instructions", "Poll tasks."}}}}
                             .dump(),
                         "Mcp-Session-Id: session-" + std::to_string(++m_Sessions) + "\r\n");
        }
        if (request.Head.find("Mcp-Session-Id: session-" + std::to_string(m_Sessions)) == std::string::npos)
            return Reply(client, 400, "application/json", "{}");
        if (m_SessionEnded)
        {
            m_SessionEnded = false;
            return Reply(client, 404, "application/json", "{}");
        }
        if (method == "notifications/initialized")
            return Reply(client, 202, "application/json", "");
        if (method == "tools/list")
        {
            nlohmann::json tools = {
                {{"name", "tripo_get_model_task"},
                 {"description", "Read a task"},
                 {"inputSchema", {{"type", "object"}, {"properties", {{"task_id", {{"type", "string"}}}}}}},
                 {"annotations", {{"readOnlyHint", true}}}},
                {{"name", "tripo_text_to_model"},
                 {"description", "Generate"},
                 {"inputSchema", {{"type", "object"}, {"properties", {{"prompt", {{"type", "string"}}}}}}}}};
            if (AdvertiseWorkflowTools)
            {
                tools.push_back({{"name", "tripo_create_image_upload_grant"},
                                 {"description", "Create upload URL"},
                                 {"inputSchema", {{"type", "object"},
                                                  {"additionalProperties", false},
                                                  {"properties", {{"content_type", {{"type", "string"}}},
                                                                  {"size_bytes", {{"type", "integer"}}}}}}}});
                tools.push_back({{"name", "tripo_upload_image"},
                                 {"description", "ChatGPT upload variant"},
                                 {"inputSchema", {{"type", "object"}, {"properties", nlohmann::json::object()}}}});
                tools.push_back({{"name", "tripo_image_to_model"},
                                 {"description", "Image to 3D"},
                                 {"inputSchema", {{"type", "object"},
                                                  {"additionalProperties", false},
                                                  {"properties", {{"idempotency_key", {{"type", "string"}}},
                                                                  {"family", {{"type", "string"}}},
                                                                  {"model_version", {{"type", "string"}}},
                                                                  {"texture", {{"type", "boolean"}}},
                                                                  {"pbr", {{"type", "boolean"}}},
                                                                  {"face_limit", {{"type", "integer"}}},
                                                                  {"image_key", {{"type", "string"}}}}}}}});
                tools.push_back({{"name", "tripo_smart_low_poly_model"},
                                 {"description", "Low poly"},
                                 {"inputSchema", {{"type", "object"},
                                                  {"additionalProperties", false},
                                                  {"properties", {{"idempotency_key", {{"type", "string"}}},
                                                                  {"source_model_id", {{"type", "string"}}},
                                                                  {"quad", {{"type", "boolean"}}},
                                                                  {"do_bake", {{"type", "boolean"}}}}}}}});
                tools.push_back({{"name", "tripo_rig_model"},
                                 {"description", "Auto rig"},
                                 {"inputSchema", {{"type", "object"},
                                                  {"additionalProperties", false},
                                                  {"properties", {{"idempotency_key", {{"type", "string"}}},
                                                                  {"source_model_id", {{"type", "string"}}},
                                                                  {"topology", {{"type", "string"}}}}}}}});
                tools.push_back({{"name", "tripo_retarget_model"},
                                 {"description", "Retarget motion"},
                                 {"inputSchema", {{"type", "object"},
                                                  {"additionalProperties", false},
                                                  {"properties", {{"idempotency_key", {{"type", "string"}}},
                                                                  {"source_model_id", {{"type", "string"}}},
                                                                  {"motion_source", {{"type", "string"}}},
                                                                  {"motion_id", {{"type", "string"}}}}}}}});
                tools.push_back({{"name", "tripo_export_model"},
                                 {"description", "Export"},
                                 {"inputSchema", {{"type", "object"},
                                                  {"additionalProperties", false},
                                                  {"properties", {{"idempotency_key", {{"type", "string"}}},
                                                                  {"source_model_id", {{"type", "string"}}},
                                                                  {"format", {{"type", "string"}}},
                                                                  {"name", {{"type", "string"}}},
                                                                  {"texture_packaging", {{"type", "string"}}},
                                                                  {"animations", {{"type", "array"}}}}}}}});
            }
            const nlohmann::json answer = {
                {"jsonrpc", "2.0"},
                {"id", message["id"]},
                {"result", {{"tools", std::move(tools)}}}};
            // Tripo may answer as an event stream; the answer follows an unrelated notification.
            return Reply(client, 200, "text/event-stream",
                         "event: message\ndata: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\"}\n\n"
                         "event: message\ndata: " + answer.dump() + "\n\n");
        }
        if (method == "tools/call")
        {
            const std::string name = message["params"].value("name", std::string());
            const nlohmann::json args = message["params"].value("arguments", nlohmann::json::object());
            CalledTools.push_back(name);
            LastArgumentsByTool[name] = args;
            nlohmann::json content = {{"task_id", "task-1"}};
            bool isError = false;
            if (name == "tripo_get_model_asset")
                content = {{"model", {{"model_url", ModelUrl}}}};
            else if (name == "tripo_get_model_export")
                content = {{"export", {{"download_url", ModelUrl}}}};
            else if (name == "tripo_create_image_upload_grant")
            {
                if (args.contains("filename") || args.contains("file_name"))
                {
                    content = {{"error", "filename is forbidden"}};
                    isError = true;
                }
                else
                {
                    content = {{"upload_grant",
                                {{"upload_url", UseUnsafeUploadUrl ? "http://evil.example/upload/ref-1" : m_Server.Url("/upload/ref-1")},
                                 {"object_key", "obj-image-42"},
                                 {"required_headers", {{"X-Upload-Sig", "sig-1"}, {"Content-Type", "image/png"}}}}}};
                }
            }
            else if (name == "tripo_get_model_task")
            {
                const std::string taskId = args.value("task_id", std::string());
                const int poll = ++m_TaskPolls;
                if (poll < TaskPollsBeforeSuccess)
                    content = {{"status", "submit"}, {"progress", 45}};
                else if (taskId == "task-export")
                    content = {{"status", "success"}, {"export_id", "exp-7"}};
                else
                    content = {{"status", "success"}, {"model_ids", {"model-" + taskId}}};
            }
            else if (name == "tripo_smart_low_poly_model")
                content = {{"task_id", "task-lowpoly"}};
            else if (name == "tripo_rig_model")
                content = {{"task_id", "task-rig"}};
            else if (name == "tripo_retarget_model")
                content = {{"task_id", "task-anim"}};
            else if (name == "tripo_export_model")
                content = {{"task_id", "task-export"}};
            return Reply(client, 200, "application/json",
                         nlohmann::json{{"jsonrpc", "2.0"},
                                        {"id", message["id"]},
                                        {"result",
                                         {{"content", {{{"type", "text"}, {"text", content.dump()}}}},
                                          {"isError", isError}}}}
                             .dump());
        }
        Reply(client, 200, "application/json",
              nlohmann::json{{"jsonrpc", "2.0"}, {"id", message["id"]}, {"error", {{"message", "no method"}}}}.dump());
    }

    mutable std::mutex m_Mutex;
    std::vector<ReadRequest> m_Requests;
    std::string m_AcceptedToken = "none";
    int m_IssuedTokens = 0;
    int m_Sessions = 0;
    int m_TaskPolls = 0;
    bool m_SessionEnded = false;
    LoopbackServer m_Server;
};

// The query value `name` of `url`, without percent-decoding (the test values need none).
std::string QueryValue(const std::string& url, const std::string& name)
{
    const size_t start = url.find(name + "=");
    if (start == std::string::npos)
        return {};
    const size_t valueStart = start + name.size() + 1;
    return url.substr(valueStart, url.find('&', valueStart) - valueStart);
}

std::string Decode(std::string value)
{
    std::string decoded;
    for (size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] == '%' && i + 2 < value.size())
        {
            decoded += static_cast<char>(std::stoi(value.substr(i + 1, 2), nullptr, 16));
            i += 2;
        }
        else
            decoded += value[i];
    }
    return decoded;
}

// The system around a connection: a browser that consents at once, and a credential store in memory.
struct FakeSystem
{
    std::string Stored;
    int ReadSecretCalls = 0;
    std::string AuthorizationUrl;
    std::thread Browser;
    std::string RedirectCode = "code-1";
    bool ReturnWrongState = false;

    ~FakeSystem()
    {
        if (Browser.joinable())
            Browser.join();
    }

    TripoConnection::System Make(const std::string& serverUrl)
    {
        TripoConnection::System system;
        system.ServerUrl = serverUrl;
        system.CredentialName = "test/tripo";
        system.SignInTimeout = std::chrono::seconds(10);
        system.OpenBrowser = [this](const std::string& url) {
            AuthorizationUrl = url;
            const std::string redirect = Decode(QueryValue(url, "redirect_uri"));
            const std::string state = ReturnWrongState ? "other" : QueryValue(url, "state");
            // The listener answers only once the connection waits for it: visit from another thread.
            Browser = std::thread([redirect, state, code = RedirectCode] {
                HttpClient::Get(redirect + "?code=" + code + "&state=" + state, {}, {});
            });
            return true;
        };
        system.StoreSecret = [this](std::string_view, std::string_view value) {
            Stored = value;
            return true;
        };
        system.ReadSecret = [this](std::string_view) {
            ++ReadSecretCalls;
            return Stored;
        };
        system.DeleteSecret = [this](std::string_view) { Stored.clear(); };
        return system;
    }
};
} // namespace

TEST(TripoStudioOAuth, ProtectedResourceMetadataSitsAtTheOriginWithTheResourcePath)
{
    EXPECT_EQ(TripoOAuth::ProtectedResourceMetadataUrl("https://msapi.tripo3d.ai/mcp"),
              "https://msapi.tripo3d.ai/.well-known/oauth-protected-resource/mcp");
    EXPECT_EQ(TripoOAuth::ProtectedResourceMetadataUrl("https://example.test/"),
              "https://example.test/.well-known/oauth-protected-resource");
}

TEST(TripoStudioOAuth, BeginRegistersAPublicClientAndSendsAnS256Challenge)
{
    FakeTripo tripo;
    const OAuthResult<OAuthEndpoints> endpoints = TripoOAuth::Discover(tripo.McpUrl(), nullptr);
    ASSERT_TRUE(endpoints.Ok()) << endpoints.Error;
    EXPECT_EQ(endpoints.Value.Scope, "mcp offline_access");

    const OAuthResult<AuthorizationRequest> request =
        TripoOAuth::Begin(endpoints.Value, "http://127.0.0.1:5/callback", nullptr);
    ASSERT_TRUE(request.Ok()) << request.Error;
    EXPECT_EQ(request.Value.ClientId, "client-1");
    EXPECT_EQ(request.Value.Verifier.size(), 43u);
    EXPECT_NE(request.Value.Url.find("code_challenge_method=S256"), std::string::npos);
    EXPECT_EQ(request.Value.Url.find(request.Value.Verifier), std::string::npos) << "the verifier stays private";

    const ReadRequest registration = tripo.Requests().back();
    ASSERT_EQ(registration.Path, "/register");
    const nlohmann::json body = nlohmann::json::parse(registration.Body);
    EXPECT_EQ(body["token_endpoint_auth_method"], "none");
    EXPECT_EQ(body["redirect_uris"][0], "http://127.0.0.1:5/callback");
}

TEST(TripoStudioMcp, FindMessageReadsJsonAndTheMatchingEventOfAStream)
{
    EXPECT_EQ(McpHttpSession::FindMessage("application/json; charset=utf-8", R"({"id":3,"result":{}})", 3)["id"], 3);
    EXPECT_TRUE(McpHttpSession::FindMessage("application/json", R"({"id":4,"result":{}})", 3).is_null());

    const std::string stream = "event: message\ndata: {\"id\":1}\n\n"
                               "data: {\"id\":2,\n"
                               "data: \"result\":7}";
    EXPECT_EQ(McpHttpSession::FindMessage("text/event-stream", stream, 2)["result"], 7)
        << "multi-line data and an unterminated last event";
    EXPECT_TRUE(McpHttpSession::FindMessage("text/event-stream", stream, 9).is_null());
}

TEST(TripoStudioConnection, SignInSavesOnlyTheRefreshTokenAndCallsTheServer)
{
    FakeTripo tripo;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));

    connection.SignIn();
    ASSERT_EQ(connection.CurrentStatus().Current, TripoConnection::State::SignedIn)
        << connection.CurrentStatus().Message;
    EXPECT_EQ(nlohmann::json::parse(system.Stored),
              (nlohmann::json{{"client_id", "client-1"}, {"refresh_token", "refresh-1"}}));
    EXPECT_EQ(system.Stored.find("access-"), std::string::npos) << "the access token stays in the process";

    const nlohmann::json listed = TripoToolRequests::ListTools(connection);
    ASSERT_FALSE(Editor::IsRefusal(listed)) << listed.dump();
    EXPECT_EQ(listed["instructions"], "Poll tasks.");
    ASSERT_EQ(listed["tools"].size(), 2u);
    EXPECT_TRUE(listed["tools"][0]["readOnly"].get<bool>());
    EXPECT_FALSE(listed["tools"][1]["readOnly"].get<bool>());
    EXPECT_EQ(tripo.McpMethods(), (std::vector<std::string>{"initialize", "notifications/initialized", "tools/list"}));
}

TEST(TripoStudioConnection, ARedirectForAnotherSignInIsIgnored)
{
    FakeTripo tripo;
    FakeSystem system;
    system.ReturnWrongState = true;
    TripoConnection connection(system.Make(tripo.McpUrl()));

    connection.SignIn();
    const TripoConnection::Status status = connection.CurrentStatus();
    EXPECT_EQ(status.Current, TripoConnection::State::SignedOut);
    EXPECT_NE(status.Message.find("did not match"), std::string::npos) << status.Message;
    EXPECT_TRUE(system.Stored.empty());
    for (const ReadRequest& request : tripo.Requests())
        EXPECT_NE(request.Path, "/token") << "no code is exchanged for another sign-in's redirect";
}

TEST(TripoStudioConnection, ARefusedTokenIsRenewedOnceAndTheCallRepeated)
{
    FakeTripo tripo;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();
    ASSERT_TRUE(connection.Call("tools/list", nlohmann::json::object()).Ok());

    tripo.ExpireAccessToken();
    const McpAnswer answer = connection.Call("tools/list", nlohmann::json::object());
    ASSERT_TRUE(answer.Ok()) << answer.Error;
    int refreshes = 0;
    for (const ReadRequest& request : tripo.Requests())
        refreshes += request.Path == "/token" && request.Body.find("grant_type=refresh_token") != std::string::npos;
    EXPECT_EQ(refreshes, 1);
}

TEST(TripoStudioConnection, AnEndedSessionIsOpenedAgainForTheSameRequest)
{
    FakeTripo tripo;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();
    ASSERT_TRUE(connection.Call("tools/list", nlohmann::json::object()).Ok());

    tripo.EndSession();
    const McpAnswer answer = connection.Call("tools/list", nlohmann::json::object());
    ASSERT_TRUE(answer.Ok()) << answer.Error;
    EXPECT_EQ(tripo.McpMethods(),
              (std::vector<std::string>{"initialize", "notifications/initialized", "tools/list", "tools/list",
                                        "initialize", "notifications/initialized", "tools/list"}));
}

TEST(TripoStudioConnection, SignOutDeletesTheSavedSignInAndRevokesIt)
{
    FakeTripo tripo;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();
    ASSERT_FALSE(system.Stored.empty());

    connection.SignOut();
    EXPECT_EQ(connection.CurrentStatus().Current, TripoConnection::State::SignedOut);
    EXPECT_TRUE(system.Stored.empty());
    EXPECT_EQ(tripo.Requests().back().Path, "/revoke");
    EXPECT_FALSE(connection.Call("tools/list", nlohmann::json::object()).Ok());
}

TEST(TripoStudioRequests, QueryRefusesAToolThatIsNotReadOnly)
{
    FakeTripo tripo;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();

    const nlohmann::json refused =
        TripoToolRequests::QueryTool(connection, {{"name", "tripo_text_to_model"}, {"arguments", {{"prompt", "a"}}}});
    ASSERT_TRUE(Editor::IsRefusal(refused));
    for (const std::string& method : tripo.McpMethods())
        EXPECT_NE(method, "tools/call") << "a refused query reaches no tool";

    const nlohmann::json read = TripoToolRequests::QueryTool(connection, {{"name", "tripo_get_model_task"}});
    EXPECT_FALSE(Editor::IsRefusal(read)) << read.dump();
    const nlohmann::json run = TripoToolRequests::RunTool(connection, {{"name", "tripo_text_to_model"}});
    EXPECT_FALSE(Editor::IsRefusal(run)) << run.dump();
}

TEST(TripoStudioRequests, SignedLinksStayInTheEditor)
{
    FakeTripo tripo;
    tripo.ModelUrl = "https://cdn.example.test/model.glb?Expires=1&Signature=secret";
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();

    const nlohmann::json read = TripoToolRequests::RunTool(connection, {{"name", "tripo_get_model_asset"}});
    ASSERT_FALSE(Editor::IsRefusal(read)) << read.dump();
    const std::string text = read.dump();
    EXPECT_EQ(text.find("Signature=secret"), std::string::npos) << text;
    EXPECT_NE(text.find("kept in the editor"), std::string::npos) << text;
}

TEST(TripoStudioImport, ToolPayloadPrefersStructuredContentThenTheFirstTextBlock)
{
    EXPECT_EQ(TripoModelImport::ToolPayload({{"structuredContent", {{"a", 1}}},
                                             {"content", {{{"type", "text"}, {"text", R"({"a":2})"}}}}})["a"],
              1);
    EXPECT_EQ(TripoModelImport::ToolPayload({{"content", {{{"type", "text"}, {"text", R"({"a":2})"}}}}})["a"], 2);
    EXPECT_TRUE(TripoModelImport::ToolPayload({{"content", {{{"type", "text"}, {"text", "plain"}}}}}).is_null());
    EXPECT_EQ(TripoModelImport::FindString({{"x", {{{"model_url", "u"}}}}}, "model_url"), "u");
}

TEST(TripoStudioImport, FormatsAreCheckedAgainstTheFileSignature)
{
    EXPECT_EQ(TripoModelImport::CheckedFormat("glb", std::string("glTF\x02\0\0\0", 8)), "glb");
    EXPECT_EQ(TripoModelImport::CheckedFormat("glb", "<html>"), "");
    EXPECT_EQ(TripoModelImport::CheckedFormat("fbx", "Kaydara FBX Binary  \0"), "fbx");
    EXPECT_EQ(TripoModelImport::CheckedFormat("exe", "MZ"), "");
    EXPECT_EQ(TripoModelImport::ValidStem("Red Chair_2"), "Red Chair_2");
    EXPECT_EQ(TripoModelImport::ValidStem("../chair"), "");
    EXPECT_EQ(TripoModelImport::ValidStem(" chair"), "");
    EXPECT_EQ(TripoModelImport::ValidStem(std::string(81, 'a')), "");
}

TEST(TripoStudioImport, AModelLinkThatIsNotHttpsIsNotFollowed)
{
    FakeTripo tripo;
    tripo.ModelUrl = "http://127.0.0.1:1/model.glb";
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "TripoStudioImportTest";
    std::filesystem::remove_all(root);

    const ModelImportResult result = TripoModelImport::Run(connection, {{"modelId", "m-1"}}, root);
    EXPECT_NE(result.Error.find("not an https link"), std::string::npos) << result.Error;
    EXPECT_FALSE(std::filesystem::exists(root / "Tripo"));
    EXPECT_NE(TripoModelImport::Run(connection, {{"modelId", "m"}, {"exportId", "e"}}, root).Error, "");
}

TEST(TripoStudioImport, AModelThatIsNotOneSelfContainedFileIsNotDownloaded)
{
    FakeTripo tripo;
    tripo.ModelUrl = "https://127.0.0.1:1/model.obj?Signature=secret";
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "TripoStudioImportObjTest";
    std::filesystem::remove_all(root);

    const ModelImportResult result = TripoModelImport::Run(connection, {{"modelId", "m-1"}}, root);
    EXPECT_NE(result.Error.find("Export it as glb"), std::string::npos) << result.Error;
    EXPECT_EQ(result.Error.find("Signature"), std::string::npos) << "a refusal never repeats the link";
    EXPECT_FALSE(std::filesystem::exists(root / "Tripo"));
}

TEST(TripoStudioConnection, AttachDoesNotReadSecretUntilTripoIsUsed)
{
    FakeTripo tripo;
    FakeSystem system;
    system.Stored = nlohmann::json{{"client_id", "client-1"}, {"refresh_token", "refresh-1"}}.dump();
    TripoConnection connection(system.Make(tripo.McpUrl()));

    connection.Attach();
    EXPECT_EQ(system.ReadSecretCalls, 0) << "startup attach must not touch the Keychain eagerly";

    const McpAnswer answer = connection.Call("tools/list", nlohmann::json::object());
    EXPECT_TRUE(answer.Ok()) << answer.Error;
    EXPECT_EQ(system.ReadSecretCalls, 1) << "calling Tripo lazily reads the saved credential once";
    EXPECT_EQ(connection.CurrentStatus().Current, TripoConnection::State::SignedIn);
}

TEST(TripoStudioMcp, InitializeOmitsProtocolVersionHeaderAndUsesServerNegotiatedVersion)
{
    FakeTripo tripo;
    tripo.NegotiatedProtocolVersion = "2025-03-26";
    tripo.RejectInitializeProtocolHeader = true;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();

    const McpAnswer answer = connection.Call("tools/list", nlohmann::json::object());
    ASSERT_TRUE(answer.Ok()) << answer.Error;

    int initializeCount = 0;
    int followUpCount = 0;
    for (const ReadRequest& request : tripo.Requests())
    {
        if (request.Path != "/mcp")
            continue;
        const std::string method = nlohmann::json::parse(request.Body).value("method", std::string());
        if (method == "initialize")
        {
            ++initializeCount;
            EXPECT_EQ(request.Head.find("MCP-Protocol-Version:"), std::string::npos)
                << "initialize must not carry MCP-Protocol-Version header:\n" << request.Head;
        }
        else
        {
            ++followUpCount;
            EXPECT_NE(request.Head.find("MCP-Protocol-Version: 2025-03-26"), std::string::npos)
                << method << " must send the server-negotiated protocolVersion:\n" << request.Head;
        }
    }
    EXPECT_EQ(initializeCount, 1);
    EXPECT_GE(followUpCount, 2);
}

TEST(TripoStudioMcp, NonSuccessHttpErrorSurfacesServerMessage)
{
    FakeTripo tripo;
    // Trigger 400 from FakeTripo by omitting valid session id on a direct McpHttpSession error or
    // check HTTP error body formatting via ProtectedResource/Mcp endpoint:
    McpHttpSession badSession(tripo.McpUrl());
    // Send tools/list with missing session id is tested via RejectInitializeProtocolHeader in negative form;
    // here hit an unknown path on the same server? Actually initialize to 404 returns non-2xx JSON if crafted,
    // or verify TripoStudioMcp RejectInitializeProtocolHeader would surface error on 400:
    // Use FakeTripo's non-initialized rejection (Request without initialize cannot skip Open, so check invalid client_id? No:
    // check Discover/Mcp 404 on m_Server.Url("/missing") vs FakeTripo returning 400 on initialize when NegotiatedProtocolVersion="")
    tripo.NegotiatedProtocolVersion = "2025-06-18";
    // Direct check against 400 JSON body via Mismatch: FakeTripo rejects missing Mcp-Session-Id with 400;
    // or test /token invalid_grant error via TripoOAuth / direct call? Keep it pure MCP:
    // Request on a path that returns HTTP 400 {"error":"bad request detail"} -> verify detail appears in Error!
    LoopbackServer errorServer([](LoopbackServer&, SocketHandle client) {
        Reply(client, 400, "application/json", R"({"error":"bad protocol header"})");
    });
    McpHttpSession session(errorServer.Url("/mcp"));
    const McpAnswer err = session.Request("tools/list", nlohmann::json::object(), "tok", nullptr);
    EXPECT_FALSE(err.Ok());
    EXPECT_NE(err.Error.find("HTTP 400"), std::string::npos) << err.Error;
    EXPECT_NE(err.Error.find("bad protocol header"), std::string::npos) << err.Error;
}

TEST(TripoStudioOAuth, DiscoverDoesNotDuplicateOfflineAccessScope)
{
    FakeTripo tripo;
    tripo.ProtectedResourceScopes = {"asset:read", "offline_access", "task:read"};
    const OAuthResult<OAuthEndpoints> endpoints = TripoOAuth::Discover(tripo.McpUrl(), nullptr);
    ASSERT_TRUE(endpoints.Ok()) << endpoints.Error;
    const size_t first = endpoints.Value.Scope.find("offline_access");
    ASSERT_NE(first, std::string::npos) << endpoints.Value.Scope;
    EXPECT_EQ(endpoints.Value.Scope.find("offline_access", first + 1), std::string::npos)
        << "offline_access duplicated in scope: " << endpoints.Value.Scope;
}

TEST(TripoStudioMcp, NonStringErrorJsonFieldsDoNotThrow)
{
    LoopbackServer errorServer([](LoopbackServer&, SocketHandle client) {
        Reply(client, 400, "application/json",
              R"({"error":{"message":null},"message":123,"detail":["bad"]})");
    });
    McpHttpSession session(errorServer.Url("/mcp"));
    const McpAnswer err = session.Request("tools/list", nlohmann::json::object(), "tok", nullptr);
    EXPECT_FALSE(err.Ok());
    EXPECT_NE(err.Error.find("HTTP 400"), std::string::npos) << err.Error;
}

TEST(TripoStudioUpload, UploadsValidatedImageWithoutSendingBearerToken)
{
    FakeTripo tripo;
    tripo.AdvertiseWorkflowTools = true;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "TripoStudioUploadTest";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path imagePath = dir / "heroine.png";
    const std::string pngBytes("\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDRtest", 20);
    {
        std::ofstream out(imagePath, std::ios::binary);
        out.write(pngBytes.data(), static_cast<std::streamsize>(pngBytes.size()));
    }

    const nlohmann::json listed = TripoToolRequests::ListTools(connection);
    ASSERT_FALSE(Editor::IsRefusal(listed));
    std::atomic<bool> cancel{false};
    const ImageUploadResult uploaded = TripoImageUpload::Run(connection, imagePath, listed["tools"], cancel);
    EXPECT_TRUE(uploaded.Error.empty()) << uploaded.Error;
    EXPECT_EQ(uploaded.ReferenceKey, "object_key");
    EXPECT_EQ(uploaded.ReferenceValue, "obj-image-42");
    EXPECT_NE(std::find(tripo.CalledTools.begin(), tripo.CalledTools.end(), "tripo_create_image_upload_grant"),
              tripo.CalledTools.end());
    EXPECT_FALSE(tripo.LastArgumentsByTool["tripo_create_image_upload_grant"].contains("filename"));
    EXPECT_EQ(tripo.LastUploadedBody, pngBytes);
    EXPECT_EQ(tripo.LastUploadedHead.find("Authorization:"), std::string::npos)
        << "OAuth bearer token must never travel to signed upload URL:\n"
        << tripo.LastUploadedHead;
    EXPECT_NE(tripo.LastUploadedHead.find("X-Upload-Sig: sig-1"), std::string::npos);

    tripo.UseUnsafeUploadUrl = true;
    const ImageUploadResult refused = TripoImageUpload::Run(connection, imagePath, listed["tools"], cancel);
    EXPECT_NE(refused.Error.find("non-HTTPS"), std::string::npos) << refused.Error;
    std::filesystem::remove_all(dir);
}

TEST(TripoStudioUpload, IsAllowedUploadUrlEnforcesHttpsOutsideLoopbackTests)
{
    EXPECT_TRUE(TripoImageUpload::IsAllowedUploadUrl("https://uploads.tripo3d.ai/put?sig=1", "https://msapi.tripo3d.ai/mcp"));
    EXPECT_FALSE(TripoImageUpload::IsAllowedUploadUrl("http://uploads.tripo3d.ai/put", "https://msapi.tripo3d.ai/mcp"));
    EXPECT_FALSE(TripoImageUpload::IsAllowedUploadUrl("http://127.0.0.1:9000/put", "https://msapi.tripo3d.ai/mcp"));
    EXPECT_TRUE(TripoImageUpload::IsAllowedUploadUrl("http://127.0.0.1:9000/put", "http://127.0.0.1:9001/mcp"));
}

TEST(TripoStudioWorkflow, ProviderRunsImageToModelLowPolyRigAndExportPipeline)
{
    FakeTripo tripo;
    tripo.AdvertiseWorkflowTools = true;
    tripo.TaskPollsBeforeSuccess = 2;
    tripo.ModelUrl = "http://127.0.0.1:1/heroine.fbx";
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();

    const std::filesystem::path project = std::filesystem::temp_directory_path() / "TripoStudioWorkflowTest";
    std::filesystem::remove_all(project);
    std::filesystem::create_directories(project / "Assets");
    const std::filesystem::path imagePath = project / "Assets/heroine.png";
    const std::string pngBytes("\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDRtest", 20);
    {
        std::ofstream out(imagePath, std::ios::binary);
        out.write(pngBytes.data(), static_cast<std::streamsize>(pngBytes.size()));
    }

    TripoCanvasModelProvider provider(connection);
    std::atomic<bool> cancel{false};
    Editor::ModelGenerationRequest request;
    request.Prompt = "AAA fantasy heroine";
    request.ReferenceImage = imagePath;
    request.ProjectRoot = project;
    request.AssetRoot = project / "Assets";
    request.OutputName = "Heroine";
    request.Topology = "Low-Poly";
    request.Rigging = "Auto-Rig";
    request.Animation = "Walk";
    request.Format = "FBX";

    auto started = provider.StartGeneration(request, cancel);
    ASSERT_TRUE(started.Error.empty()) << started.Error;
    EXPECT_EQ(started.Pending.TaskId, "task-1");
    EXPECT_EQ(started.Pending.Stage, "Generate");

    // First poll returns running with progress.
    auto running = provider.PollGeneration(started.Pending, project, project / "Assets", cancel);
    ASSERT_TRUE(running.Error.empty()) << running.Error;
    EXPECT_NE(running.Pending.StatusDetail.find("45%"), std::string::npos) << running.Pending.StatusDetail;

    // Second poll succeeds and advances to LowPoly.
    auto lowPoly = provider.PollGeneration(running.Pending, project, project / "Assets", cancel);
    ASSERT_TRUE(lowPoly.Error.empty()) << lowPoly.Error;
    EXPECT_EQ(lowPoly.Pending.Stage, "LowPoly");
    EXPECT_EQ(lowPoly.Pending.TaskId, "task-lowpoly");

    // Next poll succeeds LowPoly and advances to Rig.
    auto rig = provider.PollGeneration(lowPoly.Pending, project, project / "Assets", cancel);
    ASSERT_TRUE(rig.Error.empty()) << rig.Error;
    EXPECT_EQ(rig.Pending.Stage, "Rig");
    EXPECT_EQ(rig.Pending.TaskId, "task-rig");

    // Next poll succeeds Rig and advances to Animate.
    auto anim = provider.PollGeneration(rig.Pending, project, project / "Assets", cancel);
    ASSERT_TRUE(anim.Error.empty()) << anim.Error;
    EXPECT_EQ(anim.Pending.Stage, "Animate");
    EXPECT_EQ(anim.Pending.TaskId, "task-anim");

    // Next poll succeeds Animate and advances to Export.
    auto exported = provider.PollGeneration(anim.Pending, project, project / "Assets", cancel);
    ASSERT_TRUE(exported.Error.empty()) << exported.Error;
    EXPECT_EQ(exported.Pending.Stage, "Export");
    EXPECT_EQ(exported.Pending.TaskId, "task-export");

    // Final poll finishes Export and calls tripo_get_model_export (refused here because fake URL is non-HTTPS).
    auto finished = provider.PollGeneration(exported.Pending, project, project / "Assets", cancel);
    EXPECT_NE(finished.Error.find("not an https link"), std::string::npos) << finished.Error;
    EXPECT_NE(std::find(tripo.CalledTools.begin(), tripo.CalledTools.end(), "tripo_image_to_model"),
              tripo.CalledTools.end());
    EXPECT_NE(std::find(tripo.CalledTools.begin(), tripo.CalledTools.end(), "tripo_get_model_export"),
              tripo.CalledTools.end());

    const auto& genArgs = tripo.LastArgumentsByTool["tripo_image_to_model"];
    EXPECT_FALSE(genArgs.value("idempotency_key", std::string()).empty());
    EXPECT_EQ(genArgs.value("family", std::string()), "hd");
    EXPECT_EQ(genArgs.value("image_key", std::string()), "obj-image-42");
    EXPECT_FALSE(genArgs.contains("face_limit")) << "Low-Poly path relies on smart low-poly afterwards";

    const auto& lpArgs = tripo.LastArgumentsByTool["tripo_smart_low_poly_model"];
    EXPECT_FALSE(lpArgs.value("idempotency_key", std::string()).empty());
    EXPECT_EQ(lpArgs.value("source_model_id", std::string()), "model-task-1");
    EXPECT_EQ(lpArgs.value("quad", true), false);
    EXPECT_EQ(lpArgs.value("do_bake", false), true);

    const auto& rigArgs = tripo.LastArgumentsByTool["tripo_rig_model"];
    EXPECT_FALSE(rigArgs.value("idempotency_key", std::string()).empty());
    EXPECT_EQ(rigArgs.value("source_model_id", std::string()), "model-task-lowpoly");
    EXPECT_EQ(rigArgs.value("topology", std::string()), "biped");

    const auto& animArgs = tripo.LastArgumentsByTool["tripo_retarget_model"];
    EXPECT_FALSE(animArgs.value("idempotency_key", std::string()).empty());
    EXPECT_EQ(animArgs.value("source_model_id", std::string()), "model-task-rig");
    EXPECT_EQ(animArgs.value("motion_source", std::string()), "preset");
    EXPECT_EQ(animArgs.value("motion_id", std::string()), "preset:biped:walk");

    const auto& expArgs = tripo.LastArgumentsByTool["tripo_export_model"];
    EXPECT_FALSE(expArgs.value("idempotency_key", std::string()).empty());
    EXPECT_EQ(expArgs.value("source_model_id", std::string()), "model-task-rig");
    EXPECT_EQ(expArgs.value("format", std::string()), "fbx");
    EXPECT_EQ(expArgs.value("name", std::string()), "Heroine");
    EXPECT_EQ(expArgs.value("texture_packaging", std::string()), "embedded");
    EXPECT_EQ(expArgs.value("animations", nlohmann::json::array()), nlohmann::json::array({"task-anim"}));
    std::filesystem::remove_all(project);
}

TEST(TripoStudioWorkflow, GlbExportRunsWithoutTexturePackagingAndCapsRigFaceLimit)
{
    FakeTripo tripo;
    tripo.AdvertiseWorkflowTools = true;
    tripo.TaskPollsBeforeSuccess = 1;
    tripo.ModelUrl = "http://127.0.0.1:1/heroine.glb";
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    connection.SignIn();

    const std::filesystem::path project = std::filesystem::temp_directory_path() / "TripoStudioWorkflowGlbTest";
    std::filesystem::remove_all(project);
    std::filesystem::create_directories(project / "Assets");
    const std::filesystem::path imagePath = project / "Assets/heroine.png";
    const std::string pngBytes("\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDRtest", 20);
    {
        std::ofstream out(imagePath, std::ios::binary);
        out.write(pngBytes.data(), static_cast<std::streamsize>(pngBytes.size()));
    }

    TripoCanvasModelProvider provider(connection);
    std::atomic<bool> cancel{false};
    Editor::ModelGenerationRequest request;
    request.ReferenceImage = imagePath;
    request.ProjectRoot = project;
    request.AssetRoot = project / "Assets";
    request.OutputName = "Fantasy Heroine 3D";
    request.Topology = "Standard";
    request.Rigging = "Auto-Rig";
    request.Animation = "Walk";
    request.Format = "GLB";

    auto started = provider.StartGeneration(request, cancel);
    ASSERT_TRUE(started.Error.empty()) << started.Error;
    EXPECT_EQ(tripo.LastArgumentsByTool["tripo_image_to_model"].value("face_limit", 0), 100000);

    auto rig = provider.PollGeneration(started.Pending, project, project / "Assets", cancel);
    ASSERT_EQ(rig.Pending.Stage, "Rig");
    auto anim = provider.PollGeneration(rig.Pending, project, project / "Assets", cancel);
    ASSERT_EQ(anim.Pending.Stage, "Animate");
    auto exported = provider.PollGeneration(anim.Pending, project, project / "Assets", cancel);
    ASSERT_EQ(exported.Pending.Stage, "Export");

    const auto& expArgs = tripo.LastArgumentsByTool["tripo_export_model"];
    EXPECT_EQ(expArgs.value("format", std::string()), "glb");
    EXPECT_FALSE(expArgs.contains("texture_packaging")) << "GLB exports must omit texture_packaging";
    EXPECT_EQ(expArgs.value("animations", nlohmann::json::array()), nlohmann::json::array({"task-anim"}));
    std::filesystem::remove_all(project);
}

TEST(TripoStudioWorkflow, ProviderRefusesSignedOutAccountWithSettingsGuidance)
{
    FakeTripo tripo;
    FakeSystem system;
    TripoConnection connection(system.Make(tripo.McpUrl()));
    TripoCanvasModelProvider provider(connection);
    std::atomic<bool> cancel{false};
    Editor::ModelGenerationRequest request;
    request.Prompt = "Wooden chair";
    const auto started = provider.StartGeneration(request, cancel);
    EXPECT_NE(started.Error.find("Settings > Tripo Studio"), std::string::npos) << started.Error;
}
} // namespace GameEngine::TripoStudio
