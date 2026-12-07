#pragma once

#include <atomic>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::TripoStudio
{
/// The OAuth 2.0 endpoints of an MCP server's authorization server, read from the server's
/// protected-resource metadata (RFC 9728) and the authorization-server metadata (RFC 8414).
struct OAuthEndpoints
{
    /// The resource indicator (RFC 8707): the MCP server's URL.
    std::string Resource;
    std::string Authorization;
    std::string Token;
    std::string Registration;
    /// Empty when the server has no revocation endpoint.
    std::string Revocation;
    /// The scopes the resource lists, joined by spaces, with offline_access for a refresh token.
    std::string Scope;
};

/// The tokens of a signed-in account. ExpiresAt is when the access token stops working.
struct OAuthTokens
{
    std::string AccessToken;
    std::string RefreshToken;
    std::chrono::system_clock::time_point ExpiresAt;
};

/// What a sign-in starts with: a registered public client and the authorization URL the user
/// opens. The verifier and the state never leave the editor.
struct AuthorizationRequest
{
    std::string ClientId;
    std::string RedirectUri;
    std::string Verifier;
    std::string State;
    std::string Url;
};

/// An OAuth step's result: the value, or the error that says what failed for the user.
template <typename T>
struct OAuthResult
{
    T Value{};
    std::string Error;

    bool Ok() const { return Error.empty(); }
};

/// The OAuth 2.0 exchanges of a desktop MCP client: discovery, dynamic client registration
/// (RFC 7591), the authorization-code grant with PKCE S256 (RFC 7636) on a loopback redirect
/// (RFC 8252), refresh and revocation. Every call blocks on the network: run it on a blocking job.
class TripoOAuth
{
public:
    /// Reads the metadata of the MCP server at `resourceUrl`.
    static OAuthResult<OAuthEndpoints> Discover(const std::string& resourceUrl, const std::atomic<bool>* cancel);

    /// Registers a public client for `redirectUri` and builds the authorization URL.
    static OAuthResult<AuthorizationRequest> Begin(const OAuthEndpoints& endpoints, const std::string& redirectUri,
                                                   const std::atomic<bool>* cancel);

    /// Exchanges the authorization code for tokens.
    static OAuthResult<OAuthTokens> Exchange(const OAuthEndpoints& endpoints, const AuthorizationRequest& request,
                                             const std::string& code);

    /// Trades `refreshToken` for new tokens. A server that does not rotate refresh tokens keeps
    /// the old one, so the result carries it.
    static OAuthResult<OAuthTokens> Refresh(const OAuthEndpoints& endpoints, const std::string& clientId,
                                            const std::string& refreshToken);

    /// Revokes `refreshToken`. Best effort: sign-out goes on when this fails.
    static void Revoke(const OAuthEndpoints& endpoints, const std::string& clientId, const std::string& refreshToken);

    /// The protected-resource metadata URL of `resourceUrl`: the well-known path goes between the
    /// host and the resource's path (RFC 9728 §3.1).
    static std::string ProtectedResourceMetadataUrl(std::string_view resourceUrl);

    /// A random string of `bytes` bytes from the system's random source, Base64Url encoded.
    static std::string RandomToken(size_t bytes);
};
} // namespace GameEngine::TripoStudio
