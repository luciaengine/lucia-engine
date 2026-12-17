#include "Connection/TripoOAuth.h"

#include "Platform/HttpClient.h"
#include "Types/Base64.h"
#include "Types/Sha256.h"

#include <random>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
constexpr std::chrono::seconds kRequestTimeout{30};
// A metadata or token answer is a small JSON document.
constexpr size_t kMaxAnswerBytes = 256 * 1024;
// The name the user sees on the authorization page.
constexpr const char* kClientName = "Lucia Editor";
// A verifier of 32 random bytes is 43 characters, the RFC 7636 minimum length.
constexpr size_t kVerifierBytes = 32;
constexpr size_t kStateBytes = 16;

nlohmann::json ParseObject(const HttpClient::HttpResponse& response)
{
    nlohmann::json body = nlohmann::json::parse(response.body, nullptr, false);
    return body.is_object() ? body : nlohmann::json::object();
}

std::string StringField(const nlohmann::json& object, const char* name)
{
    const auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// The reason a request failed, for the user: the server's own description when it gave one.
std::string Failure(std::string_view step, const HttpClient::HttpResponse& response)
{
    if (response.statusCode == 0)
        return std::string(step) + " failed: " + (response.error.empty() ? "no answer" : response.error) + ".";
    const nlohmann::json body = ParseObject(response);
    std::string detail = StringField(body, "error_description");
    if (detail.empty())
        detail = StringField(body, "error");
    std::string text = std::string(step) + " failed with HTTP " + std::to_string(response.statusCode);
    return detail.empty() ? text + "." : text + ": " + detail + ".";
}

HttpClient::HttpResponse GetJson(const std::string& url, const std::atomic<bool>* cancel)
{
    return HttpClient::Get(url, {{"Accept", "application/json"}},
                           {.MaxResponseBytes = kMaxAnswerBytes,
                            .Timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kRequestTimeout),
                            .Cancellation = cancel});
}

std::string Origin(std::string_view url)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string_view::npos)
        return {};
    const size_t pathStart = url.find('/', scheme + 3);
    return std::string(url.substr(0, pathStart));
}

OAuthResult<OAuthTokens> ReadTokens(const HttpClient::HttpResponse& response, std::string_view step,
                                    const std::string& previousRefreshToken)
{
    if (!response.success || response.statusCode != 200)
        return {.Error = Failure(step, response)};
    const nlohmann::json body = ParseObject(response);
    OAuthTokens tokens;
    tokens.AccessToken = StringField(body, "access_token");
    tokens.RefreshToken = StringField(body, "refresh_token");
    if (tokens.RefreshToken.empty())
        tokens.RefreshToken = previousRefreshToken;
    if (tokens.AccessToken.empty())
        return {.Error = std::string(step) + " failed: the answer has no access token."};
    const auto expires = body.find("expires_in");
    const int64_t seconds = expires != body.end() && expires->is_number_integer() ? expires->get<int64_t>() : 3600;
    tokens.ExpiresAt = std::chrono::system_clock::now() + std::chrono::seconds(seconds);
    return {.Value = std::move(tokens)};
}

std::string Query(std::initializer_list<std::pair<const char*, std::string>> parameters)
{
    std::string query;
    for (const auto& [name, value] : parameters)
        query += (query.empty() ? "" : "&") + std::string(name) + "=" + HttpClient::UrlEncode(value);
    return query;
}
} // namespace

std::string TripoOAuth::ProtectedResourceMetadataUrl(std::string_view resourceUrl)
{
    const std::string origin = Origin(resourceUrl);
    std::string path(resourceUrl.substr(origin.size()));
    if (path == "/")
        path.clear();
    return origin + "/.well-known/oauth-protected-resource" + path;
}

std::string TripoOAuth::RandomToken(size_t bytes)
{
    std::random_device source;
    std::string random(bytes, '\0');
    for (char& byte : random)
        byte = static_cast<char>(source() & 0xFFu);
    return Base64UrlEncode(reinterpret_cast<const uint8_t*>(random.data()), random.size());
}

OAuthResult<OAuthEndpoints> TripoOAuth::Discover(const std::string& resourceUrl, const std::atomic<bool>* cancel)
{
    const HttpClient::HttpResponse resource = GetJson(ProtectedResourceMetadataUrl(resourceUrl), cancel);
    if (!resource.success || resource.statusCode != 200)
        return {.Error = Failure("Reading Tripo's sign-in details", resource)};
    const nlohmann::json resourceBody = ParseObject(resource);
    const auto servers = resourceBody.find("authorization_servers");
    if (servers == resourceBody.end() || !servers->is_array() || servers->empty() || !servers->front().is_string())
        return {.Error = "Tripo's sign-in details name no authorization server."};

    OAuthEndpoints endpoints;
    endpoints.Resource = StringField(resourceBody, "resource");
    if (endpoints.Resource.empty())
        endpoints.Resource = resourceUrl;
    bool hasOfflineAccess = false;
    if (const auto scopes = resourceBody.find("scopes_supported"); scopes != resourceBody.end() && scopes->is_array())
    {
        for (const nlohmann::json& scope : *scopes)
        {
            if (scope.is_string())
            {
                const std::string& s = scope.get_ref<const std::string&>();
                if (s.empty())
                    continue;
                if (s == "offline_access")
                    hasOfflineAccess = true;
                if (!endpoints.Scope.empty())
                    endpoints.Scope += ' ';
                endpoints.Scope += s;
            }
        }
    }
    if (!hasOfflineAccess)
    {
        if (!endpoints.Scope.empty())
            endpoints.Scope += ' ';
        endpoints.Scope += "offline_access";
    }

    const std::string issuer = servers->front().get<std::string>();
    const HttpClient::HttpResponse server = GetJson(issuer + "/.well-known/oauth-authorization-server", cancel);
    if (!server.success || server.statusCode != 200)
        return {.Error = Failure("Reading Tripo's authorization server", server)};
    const nlohmann::json serverBody = ParseObject(server);
    endpoints.Authorization = StringField(serverBody, "authorization_endpoint");
    endpoints.Token = StringField(serverBody, "token_endpoint");
    endpoints.Registration = StringField(serverBody, "registration_endpoint");
    endpoints.Revocation = StringField(serverBody, "revocation_endpoint");
    if (endpoints.Authorization.empty() || endpoints.Token.empty() || endpoints.Registration.empty())
        return {.Error = "Tripo's authorization server does not list the endpoints a desktop sign-in needs."};
    return {.Value = std::move(endpoints)};
}

OAuthResult<AuthorizationRequest> TripoOAuth::Begin(const OAuthEndpoints& endpoints, const std::string& redirectUri,
                                                    const std::atomic<bool>* cancel)
{
    const nlohmann::json registration = {
        {"client_name", kClientName},
        {"redirect_uris", nlohmann::json::array({redirectUri})},
        {"grant_types", nlohmann::json::array({"authorization_code", "refresh_token"})},
        {"response_types", nlohmann::json::array({"code"})},
        {"token_endpoint_auth_method", "none"},
        {"scope", endpoints.Scope},
    };
    const HttpClient::HttpResponse response =
        HttpClient::PostJson(endpoints.Registration, {{"Accept", "application/json"}}, registration.dump(),
                             {.Timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kRequestTimeout),
                              .MaxResponseBytes = kMaxAnswerBytes,
                              .Cancellation = cancel});
    if (!response.success || (response.statusCode != 200 && response.statusCode != 201))
        return {.Error = Failure("Registering the editor with Tripo", response)};

    AuthorizationRequest request;
    request.ClientId = StringField(ParseObject(response), "client_id");
    if (request.ClientId.empty())
        return {.Error = "Tripo registered the editor but returned no client id."};
    request.RedirectUri = redirectUri;
    request.Verifier = RandomToken(kVerifierBytes);
    request.State = RandomToken(kStateBytes);
    const std::array<uint8_t, 32> digest = Hashing::Sha256(request.Verifier);
    request.Url = endpoints.Authorization + "?" +
                  Query({{"response_type", "code"},
                         {"client_id", request.ClientId},
                         {"redirect_uri", redirectUri},
                         {"scope", endpoints.Scope},
                         {"state", request.State},
                         {"code_challenge", Base64UrlEncode(digest.data(), digest.size())},
                         {"code_challenge_method", "S256"},
                         {"resource", endpoints.Resource}});
    return {.Value = std::move(request)};
}

OAuthResult<OAuthTokens> TripoOAuth::Exchange(const OAuthEndpoints& endpoints, const AuthorizationRequest& request,
                                              const std::string& code)
{
    const HttpClient::HttpResponse response = HttpClient::PostForm(endpoints.Token,
                                                                   {{"grant_type", "authorization_code"},
                                                                    {"code", code},
                                                                    {"redirect_uri", request.RedirectUri},
                                                                    {"client_id", request.ClientId},
                                                                    {"code_verifier", request.Verifier},
                                                                    {"resource", endpoints.Resource}},
                                                                   {{"Accept", "application/json"}});
    return ReadTokens(response, "Signing in to Tripo", {});
}

OAuthResult<OAuthTokens> TripoOAuth::Refresh(const OAuthEndpoints& endpoints, const std::string& clientId,
                                             const std::string& refreshToken)
{
    const HttpClient::HttpResponse response = HttpClient::PostForm(endpoints.Token,
                                                                   {{"grant_type", "refresh_token"},
                                                                    {"refresh_token", refreshToken},
                                                                    {"client_id", clientId},
                                                                    {"resource", endpoints.Resource}},
                                                                   {{"Accept", "application/json"}});
    return ReadTokens(response, "Renewing the Tripo sign-in", refreshToken);
}

void TripoOAuth::Revoke(const OAuthEndpoints& endpoints, const std::string& clientId, const std::string& refreshToken)
{
    if (endpoints.Revocation.empty() || refreshToken.empty())
        return;
    HttpClient::PostForm(endpoints.Revocation,
                         {{"token", refreshToken}, {"token_type_hint", "refresh_token"}, {"client_id", clientId}});
}
} // namespace GameEngine::TripoStudio
