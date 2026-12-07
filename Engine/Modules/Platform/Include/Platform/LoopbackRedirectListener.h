#pragma once

#include "Types/FlatMap.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace GameEngine::Platform
{

/// How LoopbackRedirectListener::WaitForRedirect ended.
enum class LoopbackRedirectStatus : uint8_t
{
    /// The expected request came in; Query holds its parameters.
    Received,
    /// The deadline passed first.
    TimedOut,
    /// The cancellation flag was set first.
    Cancelled,
    /// The listener is not open, or a socket call failed; Error says which.
    Failed,
};

/// The end of a wait. Query is empty unless Status is Received.
struct LoopbackRedirectResult
{
    LoopbackRedirectStatus Status = LoopbackRedirectStatus::Failed;
    /// The decoded query parameters of the request ('+' is a space, %XX is a byte). When a name
    /// occurs more than once, the last value is kept.
    FlatMap<std::string, std::string> Query;
    std::string Error;
};

/// Receives one OAuth 2.0 authorization-code redirect for a desktop client on the loopback
/// interface (RFC 8252, section 7.3). Open binds 127.0.0.1 on a port the system picks, never
/// another address. The caller sends the browser to `http://127.0.0.1:<Port()><path>`, then
/// calls WaitForRedirect on a worker thread. Desktop builds only.
class LoopbackRedirectListener
{
public:
    LoopbackRedirectListener() = default;
    ~LoopbackRedirectListener();

    LoopbackRedirectListener(const LoopbackRedirectListener&) = delete;
    LoopbackRedirectListener& operator=(const LoopbackRedirectListener&) = delete;

    /// Binds a TCP socket to 127.0.0.1 on a free port and starts to listen.
    /// @return True when the socket listens. False when it does not, with the reason in `error`.
    bool Open(std::string& error);

    /// The port Open bound, or 0 when the listener is not open.
    uint16_t Port() const { return m_Port; }

    /// Blocks until a GET request for `path` (no query, for example "/callback") comes in, and
    /// returns its query parameters. That request gets `responseHtml` as a 200 page; a request
    /// for another path (the browser asks for /favicon.ico) gets 404 and the wait continues.
    /// A request head over 8 KiB gets 431, and a connection that sends no full head in 5 s is
    /// closed. The wait reads `cancellation` at least every 250 ms. On every return the listener
    /// is closed, so a second wait gives Failed.
    LoopbackRedirectResult WaitForRedirect(std::string_view path, std::string_view responseHtml,
                                           std::chrono::steady_clock::time_point deadline,
                                           const std::atomic<bool>& cancellation);

private:
    void Close();

    /// The listening socket handle: a SOCKET on Windows, a file descriptor elsewhere.
    intptr_t m_Socket = -1;
    uint16_t m_Port = 0;
};

} // namespace GameEngine::Platform
