#include "AfntcCodec.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine::Afntc
{
namespace
{

TEST(AfntcCodecTests, Float16RoundTrip)
{
    const std::vector<float> values{0.0f, 1.0f, -1.0f, 0.5f, 3.140625f, -0.0009765625f, 65504.0f};
    for (float v : values)
    {
        const std::uint16_t h = Float32ToFloat16(v);
        const float out = Float16ToFloat32(h);
        EXPECT_NEAR(out, v, 1e-3f);
    }
    EXPECT_TRUE(std::isnan(Float16ToFloat32(Float32ToFloat16(std::numeric_limits<float>::quiet_NaN()))));
    EXPECT_TRUE(std::isinf(Float16ToFloat32(Float32ToFloat16(std::numeric_limits<float>::infinity()))));
}

TEST(AfntcCodecTests, BitpackRoundTrip)
{
    std::string err;
    for (std::uint32_t bits = 4; bits <= 8; ++bits)
    {
        const std::uint8_t mask = static_cast<std::uint8_t>((1U << bits) - 1U);
        std::vector<std::uint8_t> src(37);
        for (std::size_t i = 0; i < src.size(); ++i)
        {
            src[i] = static_cast<std::uint8_t>((i * 19U + bits * 7U) & mask);
        }
        std::vector<std::uint8_t> packed;
        ASSERT_TRUE(PackBitsU8(src, bits, packed, &err)) << err;
        EXPECT_EQ(packed.size(), (src.size() * bits + 7U) / 8U);

        std::vector<std::uint8_t> unpacked;
        ASSERT_TRUE(UnpackBitsU8(packed, src.size(), bits, unpacked, &err)) << err;
        EXPECT_EQ(unpacked, src);
    }
}

TEST(AfntcCodecTests, PlanarResidualCodersRoundTrip)
{
    constexpr std::uint32_t kH = 8;
    constexpr std::uint32_t kW = 10;
    constexpr std::uint32_t kC = 4;
    const std::vector<std::uint32_t> chBits{7, 6, 5, 4};

    std::vector<std::uint8_t> src(kH * kW * kC);
    for (std::uint32_t y = 0; y < kH; ++y)
    {
        for (std::uint32_t x = 0; x < kW; ++x)
        {
            for (std::uint32_t c = 0; c < kC; ++c)
            {
                const std::uint8_t mask = static_cast<std::uint8_t>((1U << chBits[c]) - 1U);
                src[(y * kW + x) * kC + c] =
                    static_cast<std::uint8_t>((x * 3U + y * 5U + c * 11U + ((x ^ y) & 3U)) & mask);
            }
        }
    }

    std::string err;
    std::vector<std::uint8_t> medEnc;
    std::vector<std::uint8_t> medDec;
    ASSERT_TRUE(EncodePlanarMedU8(src, kH, kW, kC, chBits, medEnc, &err)) << err;
    ASSERT_TRUE(DecodePlanarMedU8(medEnc, kH, kW, kC, chBits, medDec, &err)) << err;
    EXPECT_EQ(medDec, src);

    std::vector<std::uint8_t> avgSrc(src.size());
    for (std::size_t i = 0; i < src.size(); ++i)
    {
        avgSrc[i] = static_cast<std::uint8_t>(src[i] & 0x3fU);
    }
    std::vector<std::uint8_t> avgEnc;
    std::vector<std::uint8_t> avgDec;
    ASSERT_TRUE(EncodePlanarAvgU8(avgSrc, kH, kW, kC, 6, avgEnc, &err)) << err;
    ASSERT_TRUE(DecodePlanarAvgU8(avgEnc, kH, kW, kC, 6, avgDec, &err)) << err;
    EXPECT_EQ(avgDec, avgSrc);
}

TEST(AfntcCodecTests, SerializeParseAndEvaluateRoundTrip)
{
    EncodeInput input{};
    AfntcHeader& hdr = input.Header;
    hdr.MaterialId = "synthetic_test";
    hdr.GenId = "unit_test";
    hdr.BaseRes = 8;
    hdr.PyrRes = 4;
    hdr.PyrChannels = 4;
    hdr.AuxRes = 8;
    hdr.AuxChannels = 1;
    hdr.QuantBits = 7;
    hdr.AuxQuantBits = 6;
    hdr.PyrChannelBits = {7, 7, 7, 7};
    hdr.AuxChannelBits = {6};
    hdr.MipU8Full = true;
    hdr.Entropy = EntropyMode::PlanarMed;
    hdr.Storage = MipStorage::BaseOnly;
    hdr.PyrNumMips = 3;
    hdr.AuxNumMips = 4;
    hdr.TapCount = 4;
    hdr.AuxTapCount = 2;
    hdr.TapScheme = "gauss_legendre";
    auto [tOff, tWt] = ComputeTapOffsetsAndWeights(4, "gauss_legendre");
    auto [aOff, aWt] = ComputeTapOffsetsAndWeights(2, "uniform");
    hdr.TapOffsets = std::move(tOff);
    hdr.TapWeights = std::move(tWt);
    hdr.AuxOffsets = std::move(aOff);
    hdr.AuxWeights = std::move(aWt);
    hdr.SpanScale = 1.0f;
    hdr.AuxSpanScale = 0.9f;
    hdr.LodBiasShift = -0.1f;
    hdr.Cond = CondMode::Trig6;
    hdr.MlpHidden = 4;
    hdr.MlpLayers = 2;
    hdr.Act = Activation::Gelu;
    hdr.UseSkip = true;
    hdr.UseFilm = true;
    hdr.DirectSkip = true;
    hdr.WeightQuant = WeightDtype::Fp16;

    MipLevel pyr{};
    pyr.Width = 4;
    pyr.Height = 4;
    pyr.Channels = 4;
    pyr.Data.resize(4 * 4 * 4);
    for (std::size_t i = 0; i < pyr.Data.size(); ++i)
    {
        pyr.Data[i] = static_cast<std::uint8_t>((i * 5U + 17U) & 127U);
    }
    input.PyramidQuantLevels.push_back(std::move(pyr));

    MipLevel aux{};
    aux.Width = 8;
    aux.Height = 8;
    aux.Channels = 1;
    aux.Data.resize(8 * 8);
    for (std::size_t i = 0; i < aux.Data.size(); ++i)
    {
        aux.Data[i] = static_cast<std::uint8_t>((i * 3U + 5U) & 63U);
    }
    input.AuxQuantLevels.push_back(std::move(aux));

    auto addTensor = [&](const std::string& name, std::vector<std::uint32_t> shape, bool isFilmBias) {
        std::size_t numel = 1;
        for (std::uint32_t d : shape)
        {
            numel *= d;
        }
        std::vector<float> vals(numel, 0.0f);
        for (std::size_t i = 0; i < numel; ++i)
        {
            vals[i] = isFilmBias ? (i < 4 ? 1.0f : 0.0f)
                                 : (static_cast<float>(static_cast<int>(i % 7) - 3) * 0.05f);
        }
        input.Weights.InsertOrAssign(name, std::move(vals));
        input.WeightShapes.InsertOrAssign(name, std::move(shape));
        input.WeightOrder.push_back(name);
    };

    addTensor("hidden.0.weight", {4, 11}, false);
    addTensor("hidden.0.bias", {4}, false);
    addTensor("hidden.1.weight", {4, 4}, false);
    addTensor("hidden.1.bias", {4}, false);
    addTensor("out.weight", {8, 4}, false);
    addTensor("out.bias", {8}, false);
    addTensor("direct.weight", {8, 5}, false);
    addTensor("film.0.weight", {8, 6}, false);
    addTensor("film.0.bias", {8}, true);
    addTensor("film.1.weight", {8, 6}, false);
    addTensor("film.1.bias", {8}, true);

    std::vector<std::uint8_t> bytes;
    std::string err;
    ASSERT_TRUE(SerializeAfntc(input, bytes, nullptr, &err)) << err;
    ASSERT_GT(bytes.size(), 10U);

    AfntcAsset parsed{};
    ASSERT_TRUE(ParseAfntc(bytes, parsed, &err)) << err;
    EXPECT_EQ(parsed.PyramidLevels.size(), 3U);
    EXPECT_EQ(parsed.AuxLevels.size(), 4U);
    EXPECT_GT(parsed.WeightVec4Count, 0U);

    DecodedPbr pbr{};
    ASSERT_TRUE(EvaluateAfntc(parsed, 0.35f, 0.62f, 0.5f, 4.0f, 0.7f, pbr, &err)) << err;
    for (float ch : pbr.Albedo)
    {
        EXPECT_GE(ch, 0.0f);
        EXPECT_LE(ch, 1.0f);
    }
    EXPECT_GE(pbr.Roughness, 0.0f);
    EXPECT_LE(pbr.Roughness, 1.0f);
    EXPECT_GE(pbr.Metallic, 0.0f);
    EXPECT_LE(pbr.Metallic, 1.0f);
    EXPECT_GE(pbr.AoHeight, 0.0f);
    EXPECT_LE(pbr.AoHeight, 1.0f);
}

TEST(AfntcCodecTests, FootprintAndCostMatchChampionSpec)
{
    const Footprint fp = ComputeAnisotropicFootprint({4.0f / 1024.0f, 0.0f}, {0.0f, 1.0f / 1024.0f}, 1024.0f);
    EXPECT_NEAR(fp.MinorLod, 0.0f, 1e-4f);
    EXPECT_NEAR(fp.Aspect, 4.0f, 1e-4f);
    EXPECT_NEAR(fp.Theta, 0.0f, 1e-4f);

    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Raw3).size(), 3U);
    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Trig4).size(), 4U);
    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Jacobian4).size(), 4U);
    EXPECT_EQ(EncodeFootprint(1.0f, 4.0f, 0.3f, CondMode::Trig6).size(), 6U);

    AfntcHeader champ{};
    champ.LevelBlend = LevelBlendMode::Trilinear;
    champ.TapCount = 4;
    champ.AuxRes = 1024;
    champ.AuxChannels = 1;
    champ.AuxTapCount = 2;
    champ.Agg = AggMode::Mean;
    champ.PyrChannels = 4;
    champ.Cond = CondMode::Trig6;
    champ.MlpLayers = 3;
    champ.MlpHidden = 48;
    champ.UseFilm = true;
    champ.DirectSkip = true;
    const WgslCost cost = ComputeWgslCost(champ);
    EXPECT_EQ(cost.Taps, 6U);
    EXPECT_EQ(cost.Macs, 7576U);
}

} // namespace
} // namespace GameEngine::Afntc
