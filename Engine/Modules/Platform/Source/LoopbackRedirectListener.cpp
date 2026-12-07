#include "Platform/LoopbackRedirectListener.h"

#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace GameEngine::Platform
{
namespace
{

using Clock = std::chrono::steady_clock;

constexpr size_t kMaxHeadBytes = size_t{8} * 1024;
constexpr size_t kReceiveChunkBytes = 4096;
constexpr std::chrono::milliseconds kPollInterval{250};
constexpr std::chrono::seconds kConnectionReadTimeout{5};
// A browser can open a spare connection beside the one that carries the request.
constexpr size_t kMaxConnections = 8;
constexpr int kListenBacklog = 8;

constexpr std::string_view kHeadTerminator = "\r\n\r\n";
constexpr std::string_view kNotFoundReply = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
constexpr std::string_view kBadRequestReply = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
constexpr std::string_view kHeadTooLargeReply =
    "HTTP/1.1 431 Request Header Fields Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";

#ifdef _WIN32
using SocketHandle = SOCKET;
using PollDescriptor = WSAPOLLFD;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
constexpr int kShutdownSend = SD_SEND;
constexpr int kSendFlags = 0;

int LastSocketError()
{
    return WSAGetLastError();
}

bool IsRetryable(int error)
{
    return error == WSAEWOULDBLOCK || error == WSAEINTR;
}

int PollSockets(PollDescriptor* descriptors, size_t count, int timeoutMilliseconds)
{
    return WSAPoll(descriptors, static_cast<ULONG>(count), timeoutMilliseconds);
}

void CloseSocket(SocketHandle socketHandle)
{
    closesocket(socketHandle);
}

// The socket is not inherited by a child process.
SocketHandle CreateSocket()
{
    return WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
}

bool ConfigureSocket(SocketHandle socketHandle)
{
    u_long nonBlocking = 1;
    return ioctlsocket(socketHandle, FIONBIO, &nonBlocking) == 0;
}
#else
using SocketHandle = int;
using PollDescriptor = pollfd;
constexpr SocketHandle kInvalidSocket = -1;
constexpr int kShutdownSend = SHUT_WR;
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

int LastSocketError()
{
    return errno;
}

bool IsRetryable(int error)
{
    return error == EAGAIN || error == EWOULDBLOCK || error == EINTR;
}

int PollSockets(PollDescriptor* descriptors, size_t count, int timeoutMilliseconds)
{
    return poll(descriptors, static_cast<nfds_t>(count), timeoutMilliseconds);
}

void CloseSocket(SocketHandle socketHandle)
{
    close(socketHandle);
}

SocketHandle CreateSocket()
{
    return socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
}

// Non-blocking, closed in a child process at exec, and on Apple no SIGPIPE when the peer is gone.
bool ConfigureSocket(SocketHandle socketHandle)
{
#ifdef SO_NOSIGPIPE
    const int on = 1;
    if (setsockopt(socketHandle, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on)) != 0)
        return false;
#endif
    const int statusFlags = fcntl(socketHandle, F_GETFL, 0);
    const int descriptorFlags = fcntl(socketHandle, F_GETFD, 0);
    return statusFlags != -1 && descriptorFlags != -1 && fcntl(socketHandle, F_SETFL, statusFlags | O_NONBLOCK) != -1 &&
           fcntl(socketHandle, F_SETFD, descriptorFlags | FD_CLOEXEC) != -1;
}
#endif

std::string DescribeSocketError(std::string_view action, int error)
{
    return "Could not " + std::string(action) + " on 127.0.0.1: " + std::system_category().message(error) + " (" +
           std::to_string(error) + ").";
}

struct Connection
{
    SocketHandle Socket = kInvalidSocket;
    std::string Head;
    Clock::time_point ReadDeadline;
};

enum class ReadOutcome : uint8_t
{
    Pending,
    Closed,
    HeadComplete,
    HeadTooLarge,
};

ReadOutcome ReadHead(Connection& connection)
{
    char buffer[kReceiveChunkBytes];
    const int received = recv(connection.Socket, buffer, static_cast<int>(sizeof(buffer)), 0);
    if (received == 0)
        return ReadOutcome::Closed;
    if (received < 0)
        return IsRetryable(LastSocketError()) ? ReadOutcome::Pending : ReadOutcome::Closed;

    const size_t searchFrom = connection.Head.size() >= 3 ? connection.Head.size() - 3 : 0;
    connection.Head.append(buffer, static_cast<size_t>(received));
    const size_t terminator = connection.Head.find(kHeadTerminator, searchFrom);
    if (terminator != std::string::npos && terminator + kHeadTerminator.size() <= kMaxHeadBytes)
    {
        connection.Head.resize(terminator);
        return ReadOutcome::HeadComplete;
    }
    if (terminator != std::string::npos || connection.Head.size() >= kMaxHeadBytes)
        return ReadOutcome::HeadTooLarge;
    return ReadOutcome::Pending;
}

// Sends all of `bytes`, or stops at the connection's read deadline or on cancellation.
void SendAll(const Connection& connection, std::string_view bytes, const std::atomic<bool>& cancellation)
{
    while (!bytes.empty())
    {
        const int sent = send(connection.Socket, bytes.data(), static_cast<int>(bytes.size()), kSendFlags);
        if (sent > 0)
        {
            bytes.remove_prefix(static_cast<size_t>(sent));
            continue;
        }
        const Clock::time_point now = Clock::now();
        if (sent == 0 || !IsRetryable(LastSocketError()) || now >= connection.ReadDeadline ||
            cancellation.load(std::memory_order_relaxed))
            return;
        PollDescriptor descriptor{};
        descriptor.fd = connection.Socket;
        descriptor.events = POLLOUT;
        const auto wait = std::min(std::chrono::ceil<std::chrono::milliseconds>(connection.ReadDeadline - now),
                                   kPollInterval);
        PollSockets(&descriptor, 1, static_cast<int>(wait.count()));
    }
}

void ReplyAndClose(const Connection& connection, std::string_view reply, const std::atomic<bool>& cancellation)
{
    SendAll(connection, reply, cancellation);
    shutdown(connection.Socket, kShutdownSend);
    CloseSocket(connection.Socket);
}

// '+' is a space and %XX is the byte XX; a '%' without two hex digits stays as it is.
std::string DecodeQueryComponent(std::string_view text)
{
    std::string decoded;
    decoded.reserve(text.size());
    for (size_t index = 0; index < text.size(); ++index)
    {
        const char character = text[index];
        if (character == '+')
        {
            decoded += ' ';
            continue;
        }
        if (character == '%' && index + 2 < text.size())
        {
            if (const std::optional<uint64_t> byte = ParseUnsigned(text.substr(index + 1, 2), 16))
            {
                decoded += static_cast<char>(*byte);
                index += 2;
                continue;
            }
        }
        decoded += character;
    }
    return decoded;
}

FlatMap<std::string, std::string> DecodeQuery(std::string_view query)
{
    FlatMap<std::string, std::string> parameters;
    for (const std::string_view field : Split(query, '&'))
    {
        if (field.empty())
            continue;
        const size_t equals = field.find('=');
        std::string value = equals == std::string_view::npos ? std::string() : DecodeQueryComponent(field.substr(equals + 1));
        parameters.InsertOrAssign(DecodeQueryComponent(field.substr(0, equals)), std::move(value));
    }
    return parameters;
}

struct RequestLine
{
    std::string_view Method;
    std::string_view Path;
    std::string_view Query;
};

// "GET /callback?code=1 HTTP/1.1" in origin form; nullopt for anything else.
std::optional<RequestLine> ParseRequestLine(std::string_view head)
{
    const std::string_view line = head.substr(0, head.find("\r\n"));
    const std::vector<std::string_view> parts = Split(line, ' ');
    if (parts.size() != 3 || parts[0].empty() || !parts[1].starts_with('/') || !parts[2].starts_with("HTTP/1."))
        return std::nullopt;
    const std::string_view target = parts[1];
    const size_t question = target.find('?');
    if (question == std::string_view::npos)
        return RequestLine{parts[0], target, {}};
    return RequestLine{parts[0], target.substr(0, question), target.substr(question + 1)};
}

std::string OkReply(std::string_view html)
{
    return "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: " +
           std::to_string(html.size()) + "\r\nConnection: close\r\n\r\n" + std::string(html);
}

// Removes connections[index] and does not keep the order. The caller has closed its socket.
void RemoveConnection(std::vector<Connection>& connections, size_t index)
{
    if (index + 1 != connections.size())
        connections[index] = std::move(connections.back());
    connections.pop_back();
}

// Accepts every pending connection. Past kMaxConnections a connection is closed at once, so the
// listener does not stay readable.
void AcceptConnections(SocketHandle listener, std::vector<Connection>& connections, Clock::time_point now)
{
    for (;;)
    {
        const SocketHandle accepted = accept(listener, nullptr, nullptr);
        if (accepted == kInvalidSocket)
            return;
        if (connections.size() >= kMaxConnections || !ConfigureSocket(accepted))
        {
            CloseSocket(accepted);
            continue;
        }
        connections.push_back({accepted, {}, now + kConnectionReadTimeout});
    }
}

} // namespace

LoopbackRedirectListener::~LoopbackRedirectListener()
{
    Close();
}

bool LoopbackRedirectListener::Open(std::string& error)
{
    Close();
#ifdef _WIN32
    WSADATA data{};
    if (const int started = WSAStartup(MAKEWORD(2, 2), &data); started != 0)
    {
        error = DescribeSocketError("start Winsock", started);
        return false;
    }
#endif
    const SocketHandle listener = CreateSocket();
    if (listener == kInvalidSocket)
    {
        error = DescribeSocketError("create a socket", LastSocketError());
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }
    m_Socket = static_cast<intptr_t>(listener);

#ifdef _WIN32
    // No other socket can bind this port while the listener holds it.
    const BOOL exclusive = TRUE;
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    socklen_t length = sizeof(address);
    if (bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        error = DescribeSocketError("bind a port", LastSocketError());
    else if (listen(listener, kListenBacklog) != 0)
        error = DescribeSocketError("listen", LastSocketError());
    else if (getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
        error = DescribeSocketError("read the bound port", LastSocketError());
    else if (!ConfigureSocket(listener))
        error = DescribeSocketError("configure the socket", LastSocketError());
    else
    {
        m_Port = ntohs(address.sin_port);
        return true;
    }
    Close();
    return false;
}

LoopbackRedirectResult LoopbackRedirectListener::WaitForRedirect(std::string_view path, std::string_view responseHtml,
                                                                 std::chrono::steady_clock::time_point deadline,
                                                                 const std::atomic<bool>& cancellation)
{
    LoopbackRedirectResult result;
    if (m_Port == 0)
    {
        result.Error = "The loopback redirect listener is not open. Call Open first.";
        return result;
    }
    const SocketHandle listener = static_cast<SocketHandle>(m_Socket);
    std::vector<Connection> connections;
    std::vector<PollDescriptor> descriptors;
    for (;;)
    {
        if (cancellation.load(std::memory_order_relaxed))
        {
            result.Status = LoopbackRedirectStatus::Cancelled;
            break;
        }
        const Clock::time_point now = Clock::now();
        if (now >= deadline)
        {
            result.Status = LoopbackRedirectStatus::TimedOut;
            break;
        }

        Clock::time_point wake = std::min(deadline, now + kPollInterval);
        for (size_t index = connections.size(); index-- > 0;)
        {
            if (connections[index].ReadDeadline <= now)
            {
                CloseSocket(connections[index].Socket);
                RemoveConnection(connections, index);
                continue;
            }
            wake = std::min(wake, connections[index].ReadDeadline);
        }

        descriptors.assign(connections.size() + 1, PollDescriptor{});
        descriptors[0].fd = listener;
        descriptors[0].events = POLLIN;
        for (size_t index = 0; index < connections.size(); ++index)
        {
            descriptors[index + 1].fd = connections[index].Socket;
            descriptors[index + 1].events = POLLIN;
        }
        const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(wake - now);
        if (PollSockets(descriptors.data(), descriptors.size(), static_cast<int>(timeout.count())) < 0)
        {
            const int error = LastSocketError();
            if (IsRetryable(error))
                continue;
            result.Error = DescribeSocketError("wait for a connection", error);
            break;
        }

        for (size_t index = connections.size(); index-- > 0;)
        {
            if (descriptors[index + 1].revents == 0)
                continue;
            Connection& connection = connections[index];
            const ReadOutcome outcome = ReadHead(connection);
            if (outcome == ReadOutcome::Pending)
                continue;

            if (outcome == ReadOutcome::HeadTooLarge)
                ReplyAndClose(connection, kHeadTooLargeReply, cancellation);
            else if (outcome == ReadOutcome::Closed)
                CloseSocket(connection.Socket);
            else if (const std::optional<RequestLine> request = ParseRequestLine(connection.Head); !request)
                ReplyAndClose(connection, kBadRequestReply, cancellation);
            else if (request->Method != "GET" || request->Path != path)
                ReplyAndClose(connection, kNotFoundReply, cancellation);
            else
            {
                result.Query = DecodeQuery(request->Query);
                result.Status = LoopbackRedirectStatus::Received;
                ReplyAndClose(connection, OkReply(responseHtml), cancellation);
            }
            RemoveConnection(connections, index);
            if (result.Status == LoopbackRedirectStatus::Received)
                break;
        }
        if (result.Status == LoopbackRedirectStatus::Received)
            break;

        if ((descriptors[0].revents & POLLIN) != 0)
            AcceptConnections(listener, connections, Clock::now());
    }

    for (const Connection& connection : connections)
        CloseSocket(connection.Socket);
    Close();
    return result;
}

void LoopbackRedirectListener::Close()
{
    if (m_Socket == static_cast<intptr_t>(kInvalidSocket))
        return;
    CloseSocket(static_cast<SocketHandle>(m_Socket));
    m_Socket = static_cast<intptr_t>(kInvalidSocket);
    m_Port = 0;
#ifdef _WIN32
    WSACleanup();
#endif
}

} // namespace GameEngine::Platform
