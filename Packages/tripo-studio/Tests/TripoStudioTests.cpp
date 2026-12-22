#include "Connection/McpHttpSession.h"
#include "Connection/TripoConnection.h"
#include "Connection/TripoOAuth.h"
#include "Import/TripoModelImport.h"
#include "TripoToolRequests.h"

#include "DebugServer/DebugServerReply.h"
#include "Platform/HttpClient.h"
#include "LoopbackServer.h"

#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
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

private:
    void Respond(LoopbackServer& server, SocketHandle client)
    {
        const ReadRequest request = Parse(server.LastRequest());
        {
            std::lock_guard lock(m_Mutex);
            m_Requests.push_back(request);
        }
        const std::string origin = server.Url("");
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
            const nlohmann::json answer = {
                {"jsonrpc", "2.0"},
                {"id", message["id"]},
                {"result",
                 {{"tools",
                   {{{"name", "tripo_get_model_task"},
                     {"description", "Read a task"},
                     {"inputSchema", {{"type", "object"}}},
                     {"annotations", {{"readOnlyHint", true}}}},
                    {{"name", "tripo_text_to_model"},
                     {"description", "Generate"},
                     {"inputSchema", {{"type", "object"}}}}}}}}};
            // Tripo may answer as an event stream; the answer follows an unrelated notification.
            return Reply(client, 200, "text/event-stream",
                         "event: message\ndata: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\"}\n\n"
                         "event: message\ndata: " + answer.dump() + "\n\n");
        }
        if (method == "tools/call")
        {
            const std::string name = message["params"].value("name", std::string());
            nlohmann::json content = {{"task_id", "task-1"}};
            if (name == "tripo_get_model_asset")
                content = {{"model", {{"model_url", ModelUrl}}}};
            return Reply(client, 200, "application/json",
                         nlohmann::json{{"jsonrpc", "2.0"},
                                        {"id", message["id"]},
                                        {"result",
                                         {{"content", {{{"type", "text"}, {"text", content.dump()}}}},
                                          {"isError", false}}}}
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
} // namespace GameEngine::TripoStudio
