#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace GameEngine
{

/// One local reader at a time. Every connection gets one snapshot. The Player never reads from it.
class PlaytestEndpoint
{
  public:
    static constexpr std::size_t kMaxPacketBytes = 128 * 1024;
    static constexpr auto kReaderTimeout = std::chrono::seconds(2);

    PlaytestEndpoint() = default;
    PlaytestEndpoint(const PlaytestEndpoint&) = delete;
    PlaytestEndpoint& operator=(const PlaytestEndpoint&) = delete;
    ~PlaytestEndpoint();

    /// Opens a private endpoint for this process. Call once at startup.
    bool Open();
    /// Advances any pending write without waiting. True when a new reader needs a snapshot.
    bool HasReader();
    /// Starts sending a single newline-terminated JSON object to that reader.
    void Send(std::string_view packet);

  private:
    std::chrono::steady_clock::time_point m_Deadline{};
#if defined(_WIN32)
    void* m_Pipe = nullptr;
    bool m_Sent = false;
#else
    void CloseReader();

    int m_Listener = -1;
    int m_Reader = -1;
    std::string m_Path;
    std::uint64_t m_Device = 0;
    std::uint64_t m_Inode = 0;
    std::string m_Remaining;
#endif
};

} // namespace GameEngine
