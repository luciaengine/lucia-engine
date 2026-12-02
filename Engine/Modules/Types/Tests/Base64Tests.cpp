#include "Types/Base64.h"

#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>

using namespace GameEngine;

// RFC 4648 section 10 test vectors: every padding case.
TEST(Base64Tests, EncodesTheRfcVectors)
{
    EXPECT_EQ(Base64Encode(""), "");
    EXPECT_EQ(Base64Encode("f"), "Zg==");
    EXPECT_EQ(Base64Encode("fo"), "Zm8=");
    EXPECT_EQ(Base64Encode("foo"), "Zm9v");
    EXPECT_EQ(Base64Encode("foob"), "Zm9vYg==");
    EXPECT_EQ(Base64Encode("fooba"), "Zm9vYmE=");
    EXPECT_EQ(Base64Encode("foobar"), "Zm9vYmFy");
}

TEST(Base64Tests, EncodesBytesAboveSeven)
{
    const uint8_t bytes[] = {0x89, 0x50, 0x4E, 0x47, 0xFF, 0xFE};
    EXPECT_EQ(Base64Encode(bytes, sizeof(bytes)), "iVBOR//+");
}

TEST(Base64Tests, PadsOnlyTheFinalBinaryGroup)
{
    const uint8_t bytes[] = {0, 0, 0, 0xFB, 0xFF, 0xFF};
    EXPECT_EQ(Base64Encode(bytes, 4), "AAAA+w==");
    EXPECT_EQ(Base64Encode(bytes, 5), "AAAA+/8=");
    EXPECT_EQ(Base64Encode(bytes, 6), "AAAA+///");
}

TEST(Base64Tests, EncodedSizeChecksWholePaddedGroupsBeforeAllocation)
{
    EXPECT_EQ(Base64Detail::EncodedSize(0, 0), 0u);
    EXPECT_EQ(Base64Detail::EncodedSize(3, 5), 4u);
    EXPECT_THROW(Base64Detail::EncodedSize(4, 7), std::length_error);

    constexpr size_t kMax = std::numeric_limits<size_t>::max();
    constexpr size_t kLargestInput = kMax / 4 * 3;
    EXPECT_EQ(Base64Detail::EncodedSize(kLargestInput, kMax), kMax / 4 * 4);
    EXPECT_THROW(Base64Detail::EncodedSize(kLargestInput + 1, kMax), std::length_error);
    EXPECT_THROW(Base64Detail::EncodedSize(kMax, kMax), std::length_error);
}
