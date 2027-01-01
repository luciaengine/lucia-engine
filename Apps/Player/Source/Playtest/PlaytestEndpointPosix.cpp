#if !defined(_WIN32) && !defined(GE_PLATFORM_MOBILE) && !defined(__EMSCRIPTEN__)

#include "Playtest/PlaytestEndpoint.h"

#include "Platform/Process.h"

#include <cerrno>
#include <cstring>
#include <format>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace GameEngine
{
namespace
{

bool PrepareSocket(int socket)
{
    return ::fcntl(socket, F_SETFD, FD_CLOEXEC) == 0 && ::fcntl(socket, F_SETFL, O_NONBLOCK) == 0;
}

bool SameUser(int socket)
{
#if defined(__APPLE__)
    uid_t user;
    gid_t group;
    return ::getpeereid(socket, &user, &group) == 0 && user == ::geteuid();
#else
    ucred credentials{};
    socklen_t length = sizeof(credentials);
    return ::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &credentials, &length) == 0 &&
           credentials.uid == ::geteuid();
#endif
}

} // namespace

PlaytestEndpoint::~PlaytestEndpoint()
{
    CloseReader();
    if (m_Listener >= 0)
        ::close(m_Listener);
    struct stat status{};
    if (!m_Path.empty() && ::lstat(m_Path.c_str(), &status) == 0 &&
        S_ISSOCK(status.st_mode) && status.st_uid == ::geteuid() &&
        static_cast<std::uint64_t>(status.st_dev) == m_Device && status.st_ino == m_Inode)
        ::unlink(m_Path.c_str());
}

bool PlaytestEndpoint::Open()
{
    // Keep the address short even when the user's home or temporary folder has a long path.
    const auto directory = std::format("/tmp/lucia-playtest-{}", ::geteuid());
    if (::mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST)
        return false;
    struct stat status{};
    if (::lstat(directory.c_str(), &status) != 0 || !S_ISDIR(status.st_mode) ||
        status.st_uid != ::geteuid() || (status.st_mode & 0777) != 0700)
        return false;

    const auto path = std::format("{}/{}.sock", directory, Platform::GetCurrentProcessId());
    sockaddr_un address{};
    if (path.size() >= sizeof(address.sun_path))
        return false;
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    // A previous process with this PID may have crashed. Never remove a link or a regular file.
    if (::lstat(path.c_str(), &status) == 0 &&
        (!S_ISSOCK(status.st_mode) || status.st_uid != ::geteuid() || ::unlink(path.c_str()) != 0))
        return false;

    m_Listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (m_Listener < 0 || !PrepareSocket(m_Listener) ||
        ::bind(m_Listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        return false;
    if (::lstat(path.c_str(), &status) != 0 || !S_ISSOCK(status.st_mode) || status.st_uid != ::geteuid())
        return false;
    m_Path = path;
    m_Device = static_cast<std::uint64_t>(status.st_dev);
    m_Inode = status.st_ino;
    constexpr int kBacklog = 8;
    return ::chmod(path.c_str(), 0600) == 0 && ::listen(m_Listener, kBacklog) == 0;
}

void PlaytestEndpoint::CloseReader()
{
    if (m_Reader >= 0)
        ::close(m_Reader);
    m_Reader = -1;
    m_Remaining.clear();
}

bool PlaytestEndpoint::HasReader()
{
    if (m_Reader >= 0)
    {
        if (std::chrono::steady_clock::now() >= m_Deadline)
            CloseReader();
        else
            Send(m_Remaining);
        return false;
    }

    m_Reader = ::accept(m_Listener, nullptr, nullptr);
    if (m_Reader < 0)
        return false;
    if (!PrepareSocket(m_Reader) || !SameUser(m_Reader))
    {
        CloseReader();
        return false;
    }
    m_Deadline = std::chrono::steady_clock::now() + kReaderTimeout;
    return true;
}

void PlaytestEndpoint::Send(std::string_view packet)
{
    if (packet.size() > kMaxPacketBytes)
    {
        CloseReader();
        return;
    }
    const ssize_t sent = ::send(m_Reader, packet.data(), packet.size(), MSG_NOSIGNAL);
    if (sent < 0 && (errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR))
        m_Remaining.assign(packet);
    else if (sent > 0 && static_cast<std::size_t>(sent) < packet.size())
        m_Remaining.assign(packet.substr(static_cast<std::size_t>(sent)));
    else
        CloseReader();
}

} // namespace GameEngine

#endif
