#include "Connection/TripoConnection.h"

#include "Core/Engine.h"
#include "JobSystem/JobChannel.h"
#include "Logger/Logger.h"
#include "Platform/LoopbackRedirectListener.h"
#include "Platform/SecretStore.h"
#include "Platform/Shell.h"

namespace GameEngine::TripoStudio
{
namespace
{
constexpr const char* kServerUrl = "https://msapi.tripo3d.ai/mcp";
constexpr const char* kCredentialName = "GameEngine/Editor/tripo-studio/oauth";
constexpr const char* kRedirectPath = "/callback";
// A sign-in and a call can run at once; Tripo itself limits running tasks per plan.
constexpr uint32_t kMaxRunningJobs = 2;
// The access token is renewed this long before it expires, so a call never starts with a token
// that runs out on its way.
constexpr std::chrono::seconds kRenewMargin{60};

constexpr const char* kSignedInPage =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>Lucia</title></head>"
    "<body style=\"font-family:system-ui;margin:4rem\"><h1>Signed in to Tripo Studio</h1>"
    "<p>You can close this tab and go back to the Lucia editor.</p></body></html>";

std::string SavedValue(const std::string& clientId, const std::string& refreshToken)
{
    return nlohmann::json{{"client_id", clientId}, {"refresh_token", refreshToken}}.dump();
}
} // namespace

TripoConnection::System TripoConnection::Production()
{
    System system;
    system.ServerUrl = kServerUrl;
    system.CredentialName = kCredentialName;
    system.OpenBrowser = [](const std::string& url) { return Platform::OpenUrl(url); };
    system.StoreSecret = [](std::string_view name, std::string_view value) {
        return Platform::StoreSecret(name, value) == Platform::SecretStoreStatus::Done;
    };
    system.ReadSecret = [](std::string_view name) {
        Platform::SecretReadResult read = Platform::ReadSecret(name);
        return read.Status == Platform::SecretStoreStatus::Done ? std::move(read.Value) : std::string();
    };
    system.DeleteSecret = [](std::string_view name) { Platform::DeleteSecret(name); };
    return system;
}

TripoConnection& TripoConnection::Get()
{
    static TripoConnection s_Connection(Production());
    return s_Connection;
}

TripoConnection::TripoConnection(System system) : m_System(std::move(system)), m_Session(m_System.ServerUrl) {}

TripoConnection::~TripoConnection()
{
    Detach();
}

TripoConnection::Status TripoConnection::CurrentStatus() const
{
    std::lock_guard lock(m_Mutex);
    return m_Status;
}

void TripoConnection::SetStatus(State state, std::string message)
{
    std::lock_guard lock(m_Mutex);
    m_Status.Current = state;
    m_Status.Message = std::move(message);
    ++m_Status.Version;
}

JobSystem::JobChannel* TripoConnection::Channel()
{
    std::lock_guard lock(m_Mutex);
    if (!m_Channel && !m_Detached)
    {
        if (auto* jobs = EngineCore::GetInstance().FindJobSystem())
            m_Channel = std::make_unique<JobSystem::JobChannel>(
                *jobs, JobSystem::JobChannelDesc{.Name = "TripoStudio", .MaxRunning = kMaxRunningJobs});
    }
    return m_Channel.get();
}

void TripoConnection::Enqueue(std::function<void()> job)
{
    // Enqueue, never Submit: a started sign-in or call must end and answer even at shutdown.
    // A detached connection runs the job here, so a caller that waits on it still gets an answer.
    if (JobSystem::JobChannel* channel = Channel())
        channel->Enqueue(std::move(job));
    else
        job();
}

void TripoConnection::Attach()
{
    std::lock_guard lock(m_Mutex);
    m_Detached = false;
}

void TripoConnection::EnsureLoaded()
{
    {
        std::lock_guard lock(m_Mutex);
        if (m_Loaded || m_LoadStarted.exchange(true))
            return;
    }
    Enqueue([this] { EnsureLoadedSync(); });
}

void TripoConnection::EnsureLoadedSync()
{
    std::lock_guard loadLock(m_LoadMutex);
    {
        std::lock_guard lock(m_Mutex);
        if (m_Loaded)
            return;
        m_LoadStarted = true;
    }
    const nlohmann::json saved = nlohmann::json::parse(m_System.ReadSecret(m_System.CredentialName), nullptr, false);
    const std::string clientId = saved.is_object() ? saved.value("client_id", std::string()) : std::string();
    const std::string refreshToken = saved.is_object() ? saved.value("refresh_token", std::string()) : std::string();
    std::lock_guard lock(m_Mutex);
    if (m_Loaded)
        return;
    m_Loaded = true;
    if (clientId.empty() || refreshToken.empty())
    {
        m_Status.Current = State::SignedOut;
        m_Status.Message.clear();
        ++m_Status.Version;
        return;
    }
    m_Account = {.ClientId = clientId, .RefreshToken = refreshToken};
    m_Status.Current = State::SignedIn;
    m_Status.Message.clear();
    ++m_Status.Version;
}

void TripoConnection::SignIn()
{
    {
        std::lock_guard lock(m_Mutex);
        if (m_Status.Current == State::SigningIn)
            return;
        m_Loaded = true;
        m_LoadStarted = true;
    }
    m_CancelSignIn = false;
    SetStatus(State::SigningIn, {});
    Enqueue([this] { RunSignIn(); });
}

void TripoConnection::CancelSignIn()
{
    m_CancelSignIn = true;
}

OAuthResult<OAuthEndpoints> TripoConnection::Endpoints(const std::atomic<bool>* cancel)
{
    {
        std::lock_guard lock(m_Mutex);
        if (!m_Endpoints.Token.empty())
            return {.Value = m_Endpoints};
    }
    OAuthResult<OAuthEndpoints> discovered = TripoOAuth::Discover(m_System.ServerUrl, cancel);
    if (discovered.Ok())
    {
        std::lock_guard lock(m_Mutex);
        m_Endpoints = discovered.Value;
    }
    return discovered;
}

void TripoConnection::RunSignIn()
{
    const auto fail = [this](std::string message) {
        Logger::Log::Warning("Tripo Studio: {}", message);
        SetStatus(State::SignedOut, std::move(message));
    };
    const OAuthResult<OAuthEndpoints> endpoints = Endpoints(&m_CancelSignIn);
    if (!endpoints.Ok())
        return fail(endpoints.Error);

    Platform::LoopbackRedirectListener listener;
    std::string error;
    if (!listener.Open(error))
        return fail("The editor could not receive Tripo's answer: " + error);
    const std::string redirectUri = "http://127.0.0.1:" + std::to_string(listener.Port()) + kRedirectPath;
    const OAuthResult<AuthorizationRequest> request = TripoOAuth::Begin(endpoints.Value, redirectUri, &m_CancelSignIn);
    if (!request.Ok())
        return fail(request.Error);
    if (!m_System.OpenBrowser(request.Value.Url))
        return fail("The editor could not open the browser for Tripo's sign-in page.");

    const Platform::LoopbackRedirectResult redirect =
        listener.WaitForRedirect(kRedirectPath, kSignedInPage,
                                 std::chrono::steady_clock::now() + m_System.SignInTimeout, m_CancelSignIn);
    switch (redirect.Status)
    {
    case Platform::LoopbackRedirectStatus::Received:
        break;
    case Platform::LoopbackRedirectStatus::Cancelled:
        return SetStatus(State::SignedOut, {});
    case Platform::LoopbackRedirectStatus::TimedOut:
        return fail("The sign-in timed out: the browser did not come back from Tripo's page. Sign in again.");
    case Platform::LoopbackRedirectStatus::Failed:
        return fail("The editor stopped waiting for Tripo's answer: " + redirect.Error);
    }

    const auto value = [&redirect](const char* name) {
        const std::string* found = redirect.Query.Find(name);
        return found ? *found : std::string();
    };
    if (value("state") != request.Value.State)
        return fail("Tripo's answer did not match this sign-in, so it was ignored. Sign in again.");
    if (const std::string denied = value("error"); !denied.empty())
    {
        const std::string detail = value("error_description");
        return fail("Tripo did not sign the editor in: " + (detail.empty() ? denied : detail) + ".");
    }
    const OAuthResult<OAuthTokens> tokens = TripoOAuth::Exchange(endpoints.Value, request.Value, value("code"));
    if (!tokens.Ok())
        return fail(tokens.Error);

    const Account account{.ClientId = request.Value.ClientId,
                          .RefreshToken = tokens.Value.RefreshToken,
                          .AccessToken = tokens.Value.AccessToken,
                          .ExpiresAt = tokens.Value.ExpiresAt};
    std::string note;
    if (account.RefreshToken.empty() || !SaveAccount(account))
        note = "The sign-in lasts until the editor closes: the system's credential store did not keep it.";
    {
        std::lock_guard lock(m_Mutex);
        m_Account = account;
    }
    m_Session.Reset();
    SetStatus(State::SignedIn, std::move(note));
}

bool TripoConnection::SaveAccount(const Account& account)
{
    return m_System.StoreSecret(m_System.CredentialName, SavedValue(account.ClientId, account.RefreshToken));
}

void TripoConnection::SignOut()
{
    {
        std::lock_guard lock(m_Mutex);
        m_Loaded = true;
        m_LoadStarted = true;
    }
    CancelSignIn();
    Enqueue([this] { RunSignOut(); });
}

void TripoConnection::RunSignOut()
{
    Account account;
    {
        std::lock_guard lock(m_Mutex);
        account = std::exchange(m_Account, {});
    }
    m_Session.Reset();
    m_System.DeleteSecret(m_System.CredentialName);
    if (const OAuthResult<OAuthEndpoints> endpoints = Endpoints(nullptr); endpoints.Ok())
        TripoOAuth::Revoke(endpoints.Value, account.ClientId, account.RefreshToken);
    SetStatus(State::SignedOut, {});
}

std::string TripoConnection::AccessToken(bool renew)
{
    Account account;
    {
        std::lock_guard lock(m_Mutex);
        account = m_Account;
    }
    if (account.RefreshToken.empty() && account.AccessToken.empty())
        return {};
    if (!renew && !account.AccessToken.empty() &&
        std::chrono::system_clock::now() + kRenewMargin < account.ExpiresAt)
        return account.AccessToken;
    if (account.RefreshToken.empty())
        return {};

    const OAuthResult<OAuthEndpoints> endpoints = Endpoints(nullptr);
    if (!endpoints.Ok())
        return {};
    const OAuthResult<OAuthTokens> tokens = TripoOAuth::Refresh(endpoints.Value, account.ClientId, account.RefreshToken);
    if (!tokens.Ok())
    {
        Logger::Log::Warning("Tripo Studio: {}", tokens.Error);
        {
            std::lock_guard lock(m_Mutex);
            m_Account = {};
        }
        m_System.DeleteSecret(m_System.CredentialName);
        SetStatus(State::SignedOut, "Tripo ended the sign-in. Sign in again in Settings > Tripo Studio.");
        return {};
    }
    account.AccessToken = tokens.Value.AccessToken;
    account.ExpiresAt = tokens.Value.ExpiresAt;
    if (tokens.Value.RefreshToken != account.RefreshToken)
    {
        account.RefreshToken = tokens.Value.RefreshToken;
        SaveAccount(account);
    }
    std::lock_guard lock(m_Mutex);
    m_Account = account;
    return account.AccessToken;
}

McpAnswer TripoConnection::Call(std::string_view method, const nlohmann::json& params)
{
    EnsureLoadedSync();
    if (CurrentStatus().Current != State::SignedIn)
        return {.Error = "The editor is not signed in to Tripo Studio: ask the user to sign in under "
                         "Settings > Tripo Studio."};
    for (bool renew : {false, true})
    {
        const std::string token = AccessToken(renew);
        if (token.empty())
            return {.Error = "The editor's Tripo sign-in ended: ask the user to sign in again under "
                             "Settings > Tripo Studio."};
        McpAnswer answer = m_Session.Request(method, params, token, nullptr);
        if (!answer.Unauthorized)
            return answer;
    }
    return {.Error = "Tripo refused the renewed sign-in: ask the user to sign in again under "
                     "Settings > Tripo Studio."};
}

std::string TripoConnection::Instructions() const
{
    return m_Session.Instructions();
}

void TripoConnection::Detach()
{
    m_CancelSignIn = true;
    std::unique_ptr<JobSystem::JobChannel> channel;
    {
        std::lock_guard lock(m_Mutex);
        m_Detached = true;
        channel = std::move(m_Channel);
    }
    // The channel hands its queued jobs to the blocking threads; each ends on its own timeout.
    channel.reset();
}
} // namespace GameEngine::TripoStudio
