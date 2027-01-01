#if defined(_WIN32) && !defined(GE_PLATFORM_MOBILE)

#include "Playtest/PlaytestEndpoint.h"

#include "Platform/Process.h"

#include <cstddef>
#include <format>

#include <windows.h>

namespace GameEngine
{
namespace
{

void ResumeListening(HANDLE pipe)
{
    ::DisconnectNamedPipe(pipe);
    // The first nonblocking connect after a disconnect puts the instance back in the listening state.
    ::ConnectNamedPipe(pipe, nullptr);
}

} // namespace

PlaytestEndpoint::~PlaytestEndpoint()
{
    if (m_Pipe)
        ::CloseHandle(m_Pipe);
}

bool PlaytestEndpoint::Open()
{
    // The default pipe ACL also grants read access to other users.
    SE_TOKEN_USER user{};
    DWORD size = 0;
    if (!::GetTokenInformation(GetCurrentProcessToken(), TokenUser, &user, sizeof(user), &size))
        return false;

    alignas(DWORD) std::byte storage[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]{};
    auto* acl = reinterpret_cast<ACL*>(storage);
    SECURITY_DESCRIPTOR descriptor{};
    if (!::InitializeAcl(acl, sizeof(storage), ACL_REVISION) ||
        !::AddAccessAllowedAce(acl, ACL_REVISION, FILE_GENERIC_READ, user.User.Sid) ||
        !::InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !::SetSecurityDescriptorOwner(&descriptor, user.User.Sid, FALSE) ||
        !::SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE))
        return false;

    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
    const auto name = std::format(LR"(\\.\pipe\lucia-playtest-{})", Platform::GetCurrentProcessId());
    HANDLE pipe = ::CreateNamedPipeW(name.c_str(), PIPE_ACCESS_OUTBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                     PIPE_TYPE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                     1, kMaxPacketBytes, 0, 0, &security);
    if (pipe == INVALID_HANDLE_VALUE)
        return false;
    m_Pipe = pipe;
    return true;
}

bool PlaytestEndpoint::HasReader()
{
    // In nonblocking mode only ERROR_PIPE_CONNECTED identifies a connected client.
    if (!m_Pipe || ::ConnectNamedPipe(m_Pipe, nullptr))
        return false;
    const DWORD state = ::GetLastError();
    if (state == ERROR_PIPE_CONNECTED && !m_Sent)
        return true;

    // Leave the message queued until the client closes or its deadline expires. Flushing would wait.
    if (state == ERROR_NO_DATA || (m_Sent && std::chrono::steady_clock::now() >= m_Deadline))
    {
        ResumeListening(m_Pipe);
        m_Sent = false;
    }
    return false;
}

void PlaytestEndpoint::Send(std::string_view packet)
{
    // A nonblocking message write queues the whole packet or writes zero bytes.
    DWORD written = 0;
    if (packet.empty() || packet.size() > kMaxPacketBytes ||
        !::WriteFile(m_Pipe, packet.data(), static_cast<DWORD>(packet.size()), &written, nullptr) ||
        written != packet.size())
    {
        ResumeListening(m_Pipe);
        return;
    }
    m_Sent = true;
    m_Deadline = std::chrono::steady_clock::now() + kReaderTimeout;
}

} // namespace GameEngine

#endif
