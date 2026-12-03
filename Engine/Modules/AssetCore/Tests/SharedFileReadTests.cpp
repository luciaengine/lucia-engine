// Tests for ReadFileBytesShared and ReadFileTextShared: a whole-file read reports every failure
// as false and empty output, including a buffer it cannot allocate for the file.

#include "AssetCore/SharedFileRead.h"
#include "Memory/Testing/ScopedAllocationFault.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using GameEngine::ByteBuffer;
using GameEngine::ReadFileBytesShared;
using GameEngine::ReadFileTextShared;
namespace Testing = GameEngine::Memory::Testing;

// A size no path or stream buffer of the read allocates, so the fault matches only the file buffer.
constexpr std::size_t kFileBytes = 40'961;

class SharedFileReadTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Dir = std::filesystem::temp_directory_path() / ("ge_shared_file_read_" + std::to_string(stamp));
        std::filesystem::create_directories(m_Dir);
        m_File = m_Dir / "payload.bin";
        std::vector<char> bytes(kFileBytes);
        for (std::size_t i = 0; i < bytes.size(); ++i)
            bytes[i] = static_cast<char>(i * 31u);
        std::ofstream out(m_File, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    void TearDown() override
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Dir, ec);
    }

    std::filesystem::path m_Dir;
    std::filesystem::path m_File;
};

TEST_F(SharedFileReadTests, ReadsTheWholeFile)
{
    ByteBuffer bytes;
    ASSERT_TRUE(ReadFileBytesShared(m_File, bytes));
    ASSERT_EQ(bytes.Size(), kFileBytes);
    EXPECT_EQ(bytes.Data()[kFileBytes - 1], static_cast<std::uint8_t>((kFileBytes - 1) * 31u));
}

TEST_F(SharedFileReadTests, ReturnsFalseWhenTheFileBufferCannotBeAllocated)
{
    ByteBuffer bytes = ByteBuffer::CopyOf(std::vector<std::uint8_t>{1, 2, 3});
    bool read = true;
    {
        Testing::ScopedAllocationFault fault{kFileBytes, 1, Testing::FaultRepeat::Once};
        read = ReadFileBytesShared(m_File, bytes);
        EXPECT_TRUE(fault.Fired());
    }
    EXPECT_FALSE(read);
    EXPECT_EQ(bytes.Size(), 0u);

    // The failure leaves nothing behind: the next read of the same file succeeds.
    ASSERT_TRUE(ReadFileBytesShared(m_File, bytes));
    EXPECT_EQ(bytes.Size(), kFileBytes);
}

TEST_F(SharedFileReadTests, TextReadReturnsFalseWhenTheFileBufferCannotBeAllocated)
{
    std::string text = "stale";
    bool read = true;
    bool fired = false;
    {
        // The text buffer's size depends on the standard library, so deny the first allocation of
        // any size: opening the file and taking its size allocate nothing before it.
        Testing::ScopedAllocationFault fault{0, 1, Testing::FaultRepeat::Once};
        read = ReadFileTextShared(m_File, text);
        fired = fault.Fired();
    }
    EXPECT_TRUE(fired);
    EXPECT_FALSE(read);
    EXPECT_TRUE(text.empty());

    ASSERT_TRUE(ReadFileTextShared(m_File, text));
    EXPECT_EQ(text.size(), kFileBytes);
}

} // namespace
