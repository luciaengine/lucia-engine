#pragma once

#include "Types/FlatSet.h"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace GameEngine::Rendering
{

// Collects the records of development runs in a text file, one line each, with no duplicates. Lines are only
// appended, under a file lock that all processes share, so an editor and a Player on one workspace keep each
// other's lines. Thread-safe: pipeline builds record from job workers.
class RecordLineWriter
{
public:
    // True for a line of this writer's record format. Other lines of the file are left alone.
    using LineFilter = bool (*)(std::string_view line);

    explicit RecordLineWriter(LineFilter isRecord) : m_IsRecord(isRecord) {}

    // Adds @p line to @p file when the file does not hold it. An empty path records nothing.
    void Record(const std::filesystem::path& file, std::string line);

private:
    void ReadAppendedLinesLocked();

    const LineFilter m_IsRecord;
    std::mutex m_Mutex;
    std::filesystem::path m_File;
    FlatSet<std::string> m_Lines;
    // The bytes of m_File that m_Lines holds; other processes append after them.
    std::uintmax_t m_ReadBytes = 0;
};

} // namespace GameEngine::Rendering
