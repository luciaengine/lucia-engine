#include "Types/Base64.h"

#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace GameEngine;

namespace
{
std::string Base64UrlOf(std::string_view text)
{
    return Base64UrlEncode(reinterpret_cast<const uint8_t*>(text.data()), text.size());
}
} // namespace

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

// RFC 4648 section 10 test vectors without the padding that section 3.2 lets section 5 omit.
TEST(Base64Tests, UrlEncodesTheRfcVectorsWithoutPadding)
{
    EXPECT_EQ(Base64UrlOf(""), "");
    EXPECT_EQ(Base64UrlOf("f"), "Zg");
    EXPECT_EQ(Base64UrlOf("fo"), "Zm8");
    EXPECT_EQ(Base64UrlOf("foo"), "Zm9v");
    EXPECT_EQ(Base64UrlOf("foob"), "Zm9vYg");
    EXPECT_EQ(Base64UrlOf("fooba"), "Zm9vYmE");
    EXPECT_EQ(Base64UrlOf("foobar"), "Zm9vYmFy");
}

TEST(Base64Tests, UrlEncodesIndices62And63AsDashAndUnderscore)
{
    const uint8_t bytes[] = {0xFB, 0xFF, 0xFF};
    EXPECT_EQ(Base64UrlEncode(bytes, 1), "-w");
    EXPECT_EQ(Base64UrlEncode(bytes, 2), "-_8");
    EXPECT_EQ(Base64UrlEncode(bytes, 3), "-___");
}

// RFC 7636 Appendix B: the 32 random octets of the example code verifier.
TEST(Base64Tests, UrlEncodesThePkceExampleVerifier)
{
    const uint8_t octets[] = {116, 24, 223, 180, 151, 153, 224, 37, 79, 250, 96, 125, 216, 173, 187, 186,
                              22, 212, 37, 77, 105, 214, 191, 240, 91, 88, 5, 88, 83, 132, 141, 121};
    EXPECT_EQ(Base64UrlEncode(octets, sizeof(octets)), "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
}
