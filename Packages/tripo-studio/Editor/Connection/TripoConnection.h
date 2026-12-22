#pragma once

#include "Connection/McpHttpSession.h"
#include "Connection/TripoOAuth.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace JobSystem
{
class JobChannel;
}

namespace GameEngine::TripoStudio
{
/// The editor's connection to Tripo Studio's MCP server: the signed-in account, its tokens and
/// the MCP session. The refresh token is kept in the system's credential store; the access token
/// lives only in this process. Network work runs on the connection's own blocking job channel.
/// Thread-safe.
class TripoConnection
{
public:
    enum class State : uint8_t
    {
        /// The saved sign-in has not been read yet.
        Loading,
        SignedOut,
        /// The browser is open on Tripo's sign-in page.
        SigningIn,
        SignedIn,
    };

    /// What the settings page shows. Message is the last failure, or empty.
    struct Status
    {
        State Current = State::Loading;
        std::string Message;
        /// Grows at each change, so a page redraws only when it changed.
        uint64_t Version = 0;
    };

    /// The calls into the system the connection makes; Production() is the real system, a test
    /// passes its own.
    struct System
    {
        std::string ServerUrl;
        std::string CredentialName;
        std::function<bool(const std::string& url)> OpenBrowser;
        std::function<bool(std::string_view name, std::string_view value)> StoreSecret;
        /// The saved value, or empty when none is saved.
        std::function<std::string(std::string_view name)> ReadSecret;
        std::function<void(std::string_view name)> DeleteSecret;
        /// How long a sign-in waits for the browser.
        std::chrono::seconds SignInTimeout{300};
    };

    static System Production();
    /// The editor's connection.
    static TripoConnection& Get();

    explicit TripoConnection(System system);
    ~TripoConnection();
    TripoConnection(const TripoConnection&) = delete;
    TripoConnection& operator=(const TripoConnection&) = delete;

    Status CurrentStatus() const;

    /// Marks the connection ready on attach without touching the OS credential store at startup.
    void Attach();
    /// Loads the saved sign-in asynchronously once when the user opens Tripo Settings or calls Tripo.
    void EnsureLoaded();
    /// Opens Tripo's sign-in page in the browser and waits for the account's consent.
    void SignIn();
    /// Stops a sign-in that waits for the browser.
    void CancelSignIn();
    /// Revokes the sign-in and deletes it from the credential store.
    void SignOut();

    /// Runs `job` on the connection's blocking job channel. A started job always runs, also at
    /// shutdown, so whoever waits on it gets an answer.
    void Enqueue(std::function<void()> job);
    /// Runs `method` with `params` on the calling thread: renews the access token when it is
    /// about to expire, and once more when the server refuses it. Call it from a blocking job.
    McpAnswer Call(std::string_view method, const nlohmann::json& params);
    /// The server's instructions, from the session's start.
    std::string Instructions() const;
    /// The configured Tripo Studio MCP endpoint URL.
    const std::string& ServerUrl() const { return m_System.ServerUrl; }

    /// Stops the connection when the package detaches: cancels a sign-in and drops the channel
    /// after its started jobs. Attach starts it again.
    void Detach();

private:
    struct Account
    {
        std::string ClientId;
        std::string RefreshToken;
        std::string AccessToken;
        std::chrono::system_clock::time_point ExpiresAt;
    };

    JobSystem::JobChannel* Channel();
    void SetStatus(State state, std::string message);
    void EnsureLoadedSync();
    void RunSignIn();
    void RunSignOut();
    std::string AccessToken(bool renew);
    bool SaveAccount(const Account& account);
    OAuthResult<OAuthEndpoints> Endpoints(const std::atomic<bool>* cancel);

    System m_System;
    McpHttpSession m_Session;
    mutable std::mutex m_LoadMutex;
    mutable std::mutex m_Mutex;
    Status m_Status;
    Account m_Account;
    OAuthEndpoints m_Endpoints;
    bool m_Loaded = false;
    std::atomic<bool> m_LoadStarted{false};
    bool m_Detached = true;
    std::atomic<bool> m_CancelSignIn{false};
    std::unique_ptr<JobSystem::JobChannel> m_Channel;
};
} // namespace GameEngine::TripoStudio
