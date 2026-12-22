#include "Assets/ExtendedImageDecoders.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine
{
namespace
{

uint16 ReadLe16(const uint8* p)
{
    return static_cast<uint16>(p[0]) | (static_cast<uint16>(p[1]) << 8u);
}

uint32 ReadLe24(const uint8* p)
{
    return static_cast<uint32>(p[0]) | (static_cast<uint32>(p[1]) << 8u) | (static_cast<uint32>(p[2]) << 16u);
}

uint32 ReadLe32(const uint8* p)
{
    return static_cast<uint32>(p[0]) | (static_cast<uint32>(p[1]) << 8u) |
           (static_cast<uint32>(p[2]) << 16u) | (static_cast<uint32>(p[3]) << 24u);
}

uint64 ReadLe64(const uint8* p)
{
    return static_cast<uint64>(ReadLe32(p)) | (static_cast<uint64>(ReadLe32(p + 4)) << 32u);
}

void WriteLe16(std::vector<uint8>& out, uint16 v)
{
    out.push_back(static_cast<uint8>(v & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
}

void WriteLe32(std::vector<uint8>& out, uint32 v)
{
    out.push_back(static_cast<uint8>(v & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 24u) & 0xFFu));
}

void WriteLe64(std::vector<uint8>& out, uint64 v)
{
    WriteLe32(out, static_cast<uint32>(v & 0xFFFFFFFFu));
    WriteLe32(out, static_cast<uint32>((v >> 32u) & 0xFFFFFFFFu));
}

// IEEE-754 binary16 <-> float32 conversion (match OpenEXR HALF spec)
float32 HalfToFloat(uint16 h)
{
    const uint32 sign = static_cast<uint32>(h & 0x8000u) << 16u;
    uint32 exp = (h >> 10u) & 0x1Fu;
    uint32 mant = h & 0x03FFu;

    uint32 bits = 0;
    if (exp == 0)
    {
        if (mant == 0)
        {
            bits = sign;
        }
        else
        {
            exp = 1;
            while ((mant & 0x0400u) == 0)
            {
                mant <<= 1u;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + (127u - 15u)) << 23u) | (mant << 13u);
        }
    }
    else if (exp == 31u)
    {
        bits = sign | 0x7F800000u | (mant << 13u);
    }
    else
    {
        bits = sign | ((exp + (127u - 15u)) << 23u) | (mant << 13u);
    }
    return std::bit_cast<float32>(bits);
}

uint16 FloatToHalf(float32 f)
{
    const uint32 x = std::bit_cast<uint32>(f);
    const uint32 sign = (x >> 16u) & 0x8000u;
    const int32 exp = static_cast<int32>((x >> 23u) & 0xFFu) - 127 + 15;
    uint32 mant = x & 0x007FFFFFu;

    if (exp <= 0)
    {
        if (exp < -10)
        {
            return static_cast<uint16>(sign);
        }
        mant = (mant | 0x00800000u) >> (1 - exp);
        return static_cast<uint16>(sign | ((mant + 0x00001000u) >> 13u));
    }
    if (exp >= 31)
    {
        return static_cast<uint16>(sign | 0x7C00u | ((mant != 0 && ((x >> 23u) & 0xFFu) == 0xFFu) ? 0x0200u : 0u));
    }
    return static_cast<uint16>(sign | (static_cast<uint32>(exp) << 10u) | ((mant + 0x00001000u) >> 13u));
}

// EXR predictor + byte interleave / deinterleave (per OpenEXR ImfZip / ImfRle spec)
void ExrDeinterleaveAndUnpredict(const uint8* src, size_t size, std::vector<uint8>& out)
{
    std::vector<uint8> tmp(src, src + size);
    for (size_t i = 1; i < size; ++i)
    {
        tmp[i] = static_cast<uint8>(static_cast<int>(tmp[i - 1]) + static_cast<int>(tmp[i]) - 128);
    }

    out.resize(size);
    const size_t half = (size + 1u) / 2u;
    size_t i1 = 0;
    size_t i2 = half;
    for (size_t i = 0; i < size; ++i)
    {
        if ((i & 1u) == 0u)
        {
            out[i] = tmp[i1++];
        }
        else
        {
            out[i] = tmp[i2++];
        }
    }
}

void ExrInterleaveAndPredict(std::span<const uint8> raw, std::vector<uint8>& out)
{
    const size_t size = raw.size();
    out.resize(size);
    const size_t half = (size + 1u) / 2u;
    size_t i1 = 0;
    size_t i2 = half;
    for (size_t i = 0; i < size; ++i)
    {
        if ((i & 1u) == 0u)
        {
            out[i1++] = raw[i];
        }
        else
        {
            out[i2++] = raw[i];
        }
    }
    if (size > 0)
    {
        uint8 prev = out[0];
        for (size_t i = 1; i < size; ++i)
        {
            const uint8 cur = out[i];
            const int diff = static_cast<int>(cur) - static_cast<int>(prev) + 128;
            out[i] = static_cast<uint8>(diff & 0xFF);
            prev = cur;
        }
    }
}

bool ExrRleDecompress(std::span<const uint8> src, size_t expectedOutSize, std::vector<uint8>& out)
{
    std::vector<uint8> predicted;
    predicted.reserve(expectedOutSize);
    size_t pos = 0;
    while (pos < src.size())
    {
        const int8 count = static_cast<int8>(src[pos++]);
        if (count < 0)
        {
            const size_t literalCount = static_cast<size_t>(-static_cast<int>(count));
            if (pos + literalCount > src.size() || predicted.size() + literalCount > expectedOutSize)
            {
                return false;
            }
            predicted.insert(predicted.end(), src.begin() + static_cast<ptrdiff_t>(pos),
                             src.begin() + static_cast<ptrdiff_t>(pos + literalCount));
            pos += literalCount;
        }
        else
        {
            const size_t repeatCount = static_cast<size_t>(count) + 1u;
            if (pos >= src.size() || predicted.size() + repeatCount > expectedOutSize)
            {
                return false;
            }
            const uint8 value = src[pos++];
            predicted.insert(predicted.end(), repeatCount, value);
        }
    }
    if (predicted.size() != expectedOutSize)
    {
        return false;
    }
    ExrDeinterleaveAndUnpredict(predicted.data(), predicted.size(), out);
    return true;
}

std::vector<uint8> ExrRleCompress(std::span<const uint8> raw)
{
    std::vector<uint8> predicted;
    ExrInterleaveAndPredict(raw, predicted);

    std::vector<uint8> packed;
    packed.reserve(predicted.size());
    size_t i = 0;
    while (i < predicted.size())
    {
        size_t run = 1;
        while (i + run < predicted.size() && run < 128u && predicted[i + run] == predicted[i])
        {
            ++run;
        }
        if (run >= 3u)
        {
            packed.push_back(static_cast<uint8>(static_cast<int8>(run - 1u)));
            packed.push_back(predicted[i]);
            i += run;
        }
        else
        {
            size_t litStart = i;
            size_t litLen = 0;
            while (i + litLen < predicted.size() && litLen < 127u)
            {
                size_t aheadRun = 1;
                while (i + litLen + aheadRun < predicted.size() && aheadRun < 3u &&
                       predicted[i + litLen + aheadRun] == predicted[i + litLen])
                {
                    ++aheadRun;
                }
                if (aheadRun >= 3u)
                {
                    break;
                }
                ++litLen;
            }
            if (litLen == 0)
            {
                litLen = 1;
            }
            packed.push_back(static_cast<uint8>(static_cast<int8>(-static_cast<int>(litLen))));
            packed.insert(packed.end(), predicted.begin() + static_cast<ptrdiff_t>(litStart),
                          predicted.begin() + static_cast<ptrdiff_t>(litStart + litLen));
            i += litLen;
        }
    }
    return packed;
}

struct ExrChannelDesc
{
    std::string Name;
    uint32 PixelType = 1; // 0=UINT, 1=HALF, 2=FLOAT
    uint32 ByteSize() const { return (PixelType == 1) ? 2u : 4u; }
};

// ============================================================================
// WebP Lossless (VP8L) Decoder + Encoder
// ============================================================================

class LsbBitReader
{
  public:
    explicit LsbBitReader(std::span<const uint8> data) : m_Data(data) {}

    uint32 ReadBits(int n)
    {
        while (m_BitCount < n && m_BytePos < m_Data.size())
        {
            m_Buffer |= static_cast<uint64>(m_Data[m_BytePos++]) << m_BitCount;
            m_BitCount += 8;
        }
        if (m_BitCount < n)
        {
            m_Error = true;
            return 0;
        }
        const uint32 mask = (n == 32) ? 0xFFFFFFFFu : ((1u << n) - 1u);
        const uint32 val = static_cast<uint32>(m_Buffer) & mask;
        m_Buffer >>= n;
        m_BitCount -= n;
        return val;
    }

    bool HasError() const { return m_Error; }

  private:
    std::span<const uint8> m_Data;
    size_t m_BytePos = 0;
    uint64 m_Buffer = 0;
    int m_BitCount = 0;
    bool m_Error = false;
};

struct HuffmanCode
{
    static constexpr int kMaxBits = 15;
    std::vector<int> Counts;
    std::vector<uint16> Symbols;
    std::vector<uint16> Codes;
    std::vector<uint8> Lengths;
    bool IsSingle = false;
    bool IsTwoSymbol = false;
    uint16 SingleSymbol = 0;
    uint16 TwoSymbols[2] = {0, 0};

    void BuildSimpleOne(uint16 symbol)
    {
        Counts.clear();
        Symbols.clear();
        Codes.clear();
        Lengths.clear();
        IsSingle = true;
        IsTwoSymbol = false;
        SingleSymbol = symbol;
    }

    void BuildSimpleTwo(uint16 sym0, uint16 sym1)
    {
        Counts.clear();
        Symbols.clear();
        Codes.clear();
        Lengths.clear();
        IsSingle = false;
        IsTwoSymbol = true;
        TwoSymbols[0] = sym0;
        TwoSymbols[1] = sym1;
    }

    bool Build(const std::vector<int>& codeLengths)
    {
        IsTwoSymbol = false;
        Lengths.assign(codeLengths.size(), 0);
        int nonZeroCount = 0;
        uint16 lastNonZeroSym = 0;
        std::array<int, kMaxBits + 1> blCount{};
        for (size_t i = 0; i < codeLengths.size(); ++i)
        {
            const int len = codeLengths[i];
            if (len < 0 || len > kMaxBits)
            {
                return false;
            }
            if (len > 0)
            {
                ++blCount[len];
                ++nonZeroCount;
                lastNonZeroSym = static_cast<uint16>(i);
                Lengths[i] = static_cast<uint8>(len);
            }
        }
        if (nonZeroCount == 0)
        {
            IsSingle = true;
            SingleSymbol = 0;
            return true;
        }
        if (nonZeroCount == 1)
        {
            IsSingle = true;
            SingleSymbol = lastNonZeroSym;
            return true;
        }

        IsSingle = false;
        std::array<int, kMaxBits + 1> nextCode{};
        int code = 0;
        for (int bits = 1; bits <= kMaxBits; ++bits)
        {
            code = (code + blCount[bits - 1]) << 1;
            nextCode[bits] = code;
        }

        Codes.clear();
        Symbols.clear();
        Counts.assign(kMaxBits + 1, 0);
        // Canonical order sorted by (length, symbol)
        for (int len = 1; len <= kMaxBits; ++len)
        {
            Counts[len] = blCount[len];
            for (size_t sym = 0; sym < codeLengths.size(); ++sym)
            {
                if (codeLengths[sym] == len)
                {
                    Codes.push_back(static_cast<uint16>(nextCode[len]++));
                    Symbols.push_back(static_cast<uint16>(sym));
                }
            }
        }
        return true;
    }

    uint16 ReadSymbol(LsbBitReader& br) const
    {
        if (IsSingle)
        {
            return SingleSymbol;
        }
        if (IsTwoSymbol)
        {
            const uint32 bit = br.ReadBits(1);
            if (br.HasError())
            {
                return 0;
            }
            return TwoSymbols[bit & 1u];
        }
        int code = 0;
        size_t offset = 0;
        for (int len = 1; len <= kMaxBits; ++len)
        {
            code = (code << 1) | static_cast<int>(br.ReadBits(1));
            if (br.HasError())
            {
                return 0;
            }
            const int cnt = Counts[len];
            for (int k = 0; k < cnt; ++k)
            {
                if (static_cast<int>(Codes[offset + static_cast<size_t>(k)]) == code)
                {
                    return Symbols[offset + static_cast<size_t>(k)];
                }
            }
            offset += static_cast<size_t>(cnt);
        }
        return 0;
    }
};

constexpr std::array<int, 19> kCodeLengthCodeOrder = {
    17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

bool ReadHuffmanCode(LsbBitReader& br, int alphabetSize, HuffmanCode& out)
{
    const uint32 simpleCode = br.ReadBits(1);
    if (br.HasError())
    {
        return false;
    }
    if (simpleCode == 1u)
    {
        const int numSymbols = static_cast<int>(br.ReadBits(1)) + 1;
        const uint32 isFirst8Bits = br.ReadBits(1);
        const uint16 sym0 = static_cast<uint16>(br.ReadBits(isFirst8Bits ? 8 : 1));
        if (br.HasError() || sym0 >= alphabetSize)
        {
            return false;
        }
        if (numSymbols == 1)
        {
            out.BuildSimpleOne(sym0);
            return true;
        }
        const uint16 sym1 = static_cast<uint16>(br.ReadBits(8));
        if (br.HasError() || sym1 >= alphabetSize)
        {
            return false;
        }
        // RFC 9649 §4.2.2: simple 2-symbol codes assign code 0 to sym0 and code 1 to sym1.
        out.BuildSimpleTwo(sym0, sym1);
        return true;
    }

    const int numCodeLengthCodes = static_cast<int>(br.ReadBits(4)) + 4;
    if (numCodeLengthCodes > 19)
    {
        return false;
    }
    std::vector<int> clCodeLengths(19, 0);
    for (int i = 0; i < numCodeLengthCodes; ++i)
    {
        clCodeLengths[kCodeLengthCodeOrder[static_cast<size_t>(i)]] = static_cast<int>(br.ReadBits(3));
    }
    HuffmanCode clHuffman;
    if (!clHuffman.Build(clCodeLengths))
    {
        return false;
    }

    int maxSymbol = alphabetSize;
    if (br.ReadBits(1) == 1u)
    {
        const int lenBits = 2 + 2 * static_cast<int>(br.ReadBits(3));
        maxSymbol = 2 + static_cast<int>(br.ReadBits(lenBits));
        if (maxSymbol > alphabetSize)
        {
            return false;
        }
    }

    std::vector<int> codeLengths(static_cast<size_t>(alphabetSize), 0);
    int prevCodeLen = 8;
    int sym = 0;
    while (sym < alphabetSize && maxSymbol > 0)
    {
        --maxSymbol;
        const uint16 codeLen = clHuffman.ReadSymbol(br);
        if (br.HasError())
        {
            return false;
        }
        if (codeLen < 16u)
        {
            codeLengths[static_cast<size_t>(sym++)] = static_cast<int>(codeLen);
            if (codeLen != 0u)
            {
                prevCodeLen = static_cast<int>(codeLen);
            }
        }
        else if (codeLen == 16u)
        {
            const int repeat = 3 + static_cast<int>(br.ReadBits(2));
            for (int r = 0; r < repeat && sym < alphabetSize; ++r)
            {
                codeLengths[static_cast<size_t>(sym++)] = prevCodeLen;
            }
        }
        else
        {
            const int extraBits = (codeLen == 17u) ? 3 : 7;
            const int base = (codeLen == 17u) ? 3 : 11;
            const int repeat = base + static_cast<int>(br.ReadBits(extraBits));
            for (int r = 0; r < repeat && sym < alphabetSize; ++r)
            {
                codeLengths[static_cast<size_t>(sym++)] = 0;
            }
        }
    }
    return out.Build(codeLengths);
}

int DecodeLz77Extra(LsbBitReader& br, int prefix)
{
    if (prefix < 4)
    {
        return prefix + 1;
    }
    const int extraBits = (prefix - 2) >> 1;
    const int offset = (2 + (prefix & 1)) << extraBits;
    return offset + static_cast<int>(br.ReadBits(extraBits)) + 1;
}

uint32 AddArgb8(uint32 a, uint32 b)
{
    const uint32 aa = ((a >> 24u) + (b >> 24u)) & 0xFFu;
    const uint32 rr = (((a >> 16u) & 0xFFu) + ((b >> 16u) & 0xFFu)) & 0xFFu;
    const uint32 gg = (((a >> 8u) & 0xFFu) + ((b >> 8u) & 0xFFu)) & 0xFFu;
    const uint32 bb = ((a & 0xFFu) + (b & 0xFFu)) & 0xFFu;
    return (aa << 24u) | (rr << 16u) | (gg << 8u) | bb;
}

int ColorTransformDelta(int8 t, int8 c)
{
    return (static_cast<int>(t) * static_cast<int>(c)) >> 5;
}

uint32 ClampAddSubtractFull(int a, int b, int c)
{
    return static_cast<uint32>(std::clamp(a + b - c, 0, 255));
}

uint32 ClampAddSubtractHalf(int avg, int c)
{
    return static_cast<uint32>(std::clamp(avg + ((avg - c) / 2), 0, 255));
}

uint32 Avg2Argb(uint32 a, uint32 b)
{
    uint32 out = 0;
    for (int sh = 0; sh < 32; sh += 8)
    {
        const uint32 va = (a >> sh) & 0xFFu;
        const uint32 vb = (b >> sh) & 0xFFu;
        out |= (((va + vb) / 2u) << sh);
    }
    return out;
}

uint32 PredictPixel(uint32 left, uint32 top, uint32 topLeft, uint32 topRight, int mode)
{
    switch (mode)
    {
    case 0: return 0xFF000000u;
    case 1: return left;
    case 2: return top;
    case 3: return topRight;
    case 4: return topLeft;
    case 5: return Avg2Argb(Avg2Argb(left, topRight), top);
    case 6: return Avg2Argb(left, topLeft);
    case 7: return Avg2Argb(left, top);
    case 8: return Avg2Argb(topLeft, top);
    case 9: return Avg2Argb(top, topRight);
    case 10: return Avg2Argb(Avg2Argb(left, topLeft), Avg2Argb(top, topRight));
    case 11:
    {
        int pL = 0, pT = 0;
        for (int sh = 0; sh < 32; sh += 8)
        {
            const int l = static_cast<int>((left >> sh) & 0xFFu);
            const int t = static_cast<int>((top >> sh) & 0xFFu);
            const int tl = static_cast<int>((topLeft >> sh) & 0xFFu);
            const int p = l + t - tl;
            pL += std::abs(p - l);
            pT += std::abs(p - t);
        }
        return (pL < pT) ? left : top;
    }
    case 12:
    {
        uint32 out = 0;
        for (int sh = 0; sh < 32; sh += 8)
        {
            out |= (ClampAddSubtractFull(static_cast<int>((left >> sh) & 0xFFu),
                                         static_cast<int>((top >> sh) & 0xFFu),
                                         static_cast<int>((topLeft >> sh) & 0xFFu)) << sh);
        }
        return out;
    }
    case 13:
    {
        const uint32 avg = Avg2Argb(left, top);
        uint32 out = 0;
        for (int sh = 0; sh < 32; sh += 8)
        {
            out |= (ClampAddSubtractHalf(static_cast<int>((avg >> sh) & 0xFFu),
                                         static_cast<int>((topLeft >> sh) & 0xFFu)) << sh);
        }
        return out;
    }
    default: return 0xFF000000u;
    }
}

struct Vp8lTransform
{
    int Type = 0;
    int Bits = 0;
    int OriginalWidth = 0;
    int Width = 0;
    int Height = 0;
    std::vector<uint32> Data;
};

constexpr std::array<std::pair<int8, int8>, 120> kDistanceMap = {{
    {0,1},{1,0},{1,1},{-1,1},{0,2},{2,0},{1,2},{-1,2},{2,1},{-2,1},{2,2},{-2,2},{0,3},{3,0},{1,3},{-1,3},
    {3,1},{-3,1},{2,3},{-2,3},{3,2},{-3,2},{0,4},{4,0},{1,4},{-1,4},{4,1},{-4,1},{3,3},{-3,3},{2,4},{-2,4},
    {4,2},{-4,2},{0,5},{3,4},{-3,4},{4,3},{-4,3},{5,0},{1,5},{-1,5},{5,1},{-5,1},{2,5},{-2,5},{5,2},{-5,2},
    {4,4},{-4,4},{3,5},{-3,5},{5,3},{-5,3},{0,6},{6,0},{1,6},{-1,6},{6,1},{-6,1},{2,6},{-2,6},{6,2},{-6,2},
    {4,5},{-4,5},{5,4},{-5,4},{3,6},{-3,6},{6,3},{-6,3},{0,7},{7,0},{1,7},{-1,7},{5,5},{-5,5},{7,1},{-7,1},
    {4,6},{-4,6},{6,4},{-6,4},{2,7},{-2,7},{7,2},{-7,2},{3,7},{-3,7},{7,3},{-7,3},{5,6},{-5,6},{6,5},{-6,5},
    {8,0},{4,7},{-4,7},{7,4},{-7,4},{8,1},{8,2},{6,6},{-6,6},{8,3},{5,7},{-5,7},{7,5},{-7,5},{8,4},{6,7},
    {-6,7},{7,6},{-7,6},{8,5},{7,7},{-7,7},{8,6},{8,7}
}};

bool DecodeVp8lImageData(LsbBitReader& br,
                         int width,
                         int height,
                         bool topLevel,
                         std::vector<uint32>& outArgb)
{
    std::vector<Vp8lTransform> transforms;
    int curWidth = width;
    const int curHeight = height;

    while (topLevel && br.ReadBits(1) == 1u)
    {
        Vp8lTransform tr;
        tr.Type = static_cast<int>(br.ReadBits(2));
        tr.OriginalWidth = curWidth;
        tr.Height = curHeight;
        if (tr.Type == 0 || tr.Type == 1)
        {
            tr.Bits = static_cast<int>(br.ReadBits(3)) + 2;
            const int bw = (curWidth + (1 << tr.Bits) - 1) >> tr.Bits;
            const int bh = (curHeight + (1 << tr.Bits) - 1) >> tr.Bits;
            tr.Width = bw;
            if (!DecodeVp8lImageData(br, bw, bh, false, tr.Data))
            {
                return false;
            }
        }
        else if (tr.Type == 2)
        {
            tr.Width = curWidth;
        }
        else if (tr.Type == 3)
        {
            const int paletteSize = static_cast<int>(br.ReadBits(8)) + 1;
            tr.Width = paletteSize;
            if (!DecodeVp8lImageData(br, paletteSize, 1, false, tr.Data))
            {
                return false;
            }
            for (size_t i = 1; i < tr.Data.size(); ++i)
            {
                tr.Data[i] = AddArgb8(tr.Data[i], tr.Data[i - 1]);
            }
            const int bits = (paletteSize <= 2) ? 3 : (paletteSize <= 4) ? 2 : (paletteSize <= 16) ? 1 : 0;
            tr.Bits = bits;
            curWidth = (curWidth + (1 << bits) - 1) >> bits;
        }
        transforms.push_back(std::move(tr));
        if (br.HasError())
        {
            return false;
        }
    }

    int colorCacheBits = 0;
    if (br.ReadBits(1) == 1u)
    {
        colorCacheBits = static_cast<int>(br.ReadBits(4));
        if (colorCacheBits < 1 || colorCacheBits > 11)
        {
            return false;
        }
    }
    std::vector<uint32> colorCache(colorCacheBits > 0 ? (size_t{1} << colorCacheBits) : 0u, 0u);

    // Single Huffman group for top-level unless meta-Huffman flag is set
    int huffmanBits = 0;
    int metaW = 1;
    std::vector<uint32> metaData;
    int numGroups = 1;
    if (topLevel && br.ReadBits(1) == 1u)
    {
        huffmanBits = static_cast<int>(br.ReadBits(3)) + 2;
        metaW = (curWidth + (1 << huffmanBits) - 1) >> huffmanBits;
        const int metaH = (curHeight + (1 << huffmanBits) - 1) >> huffmanBits;
        if (!DecodeVp8lImageData(br, metaW, metaH, false, metaData))
        {
            return false;
        }
        for (uint32 v : metaData)
        {
            numGroups = std::max(numGroups, static_cast<int>((v >> 8u) & 0xFFFFu) + 1);
        }
    }

    struct HuffmanGroup
    {
        HuffmanCode Codes[5]; // Green+Len+Cache, Red, Blue, Alpha, Distance
    };
    std::vector<HuffmanGroup> groups(static_cast<size_t>(numGroups));
    const int greenAlphabet = 256 + 24 + (colorCacheBits > 0 ? (1 << colorCacheBits) : 0);
    const std::array<int, 5> alphSizes = {greenAlphabet, 256, 256, 256, 40};
    for (int g = 0; g < numGroups; ++g)
    {
        for (int k = 0; k < 5; ++k)
        {
            if (!ReadHuffmanCode(br, alphSizes[k], groups[static_cast<size_t>(g)].Codes[k]))
            {
                return false;
            }
        }
    }

    const size_t totalPixels = static_cast<size_t>(curWidth) * static_cast<size_t>(curHeight);
    outArgb.assign(totalPixels, 0u);

    auto insertCache = [&](uint32 argb)
    {
        if (colorCacheBits > 0)
        {
            const uint32 hash = (0x1E35A7BDu * argb) >> (32 - colorCacheBits);
            colorCache[hash] = argb;
        }
    };

    size_t pos = 0;
    while (pos < totalPixels)
    {
        int groupIdx = 0;
        if (!metaData.empty())
        {
            const int x = static_cast<int>(pos % static_cast<size_t>(curWidth));
            const int y = static_cast<int>(pos / static_cast<size_t>(curWidth));
            const size_t mi = static_cast<size_t>(y >> huffmanBits) * static_cast<size_t>(metaW) +
                              static_cast<size_t>(x >> huffmanBits);
            groupIdx = static_cast<int>((metaData[mi] >> 8u) & 0xFFFFu);
        }
        const HuffmanGroup& grp = groups[static_cast<size_t>(groupIdx)];
        const uint16 greenSym = grp.Codes[0].ReadSymbol(br);
        if (br.HasError())
        {
            return false;
        }

        if (greenSym < 256u)
        {
            const uint32 red = grp.Codes[1].ReadSymbol(br);
            const uint32 blue = grp.Codes[2].ReadSymbol(br);
            const uint32 alpha = grp.Codes[3].ReadSymbol(br);
            if (br.HasError())
            {
                return false;
            }
            const uint32 argb = (alpha << 24u) | (red << 16u) | (static_cast<uint32>(greenSym) << 8u) | blue;
            outArgb[pos++] = argb;
            insertCache(argb);
        }
        else if (greenSym < 256u + 24u)
        {
            const int length = DecodeLz77Extra(br, static_cast<int>(greenSym) - 256);
            const uint16 distSym = grp.Codes[4].ReadSymbol(br);
            if (br.HasError())
            {
                return false;
            }
            const int distCode = DecodeLz77Extra(br, static_cast<int>(distSym));
            int dist = distCode;
            if (distCode <= 120)
            {
                const auto [dx, dy] = kDistanceMap[static_cast<size_t>(distCode - 1)];
                dist = std::max(1, static_cast<int>(dx) + static_cast<int>(dy) * curWidth);
            }
            else
            {
                dist = distCode - 120;
            }
            if (dist <= 0 || static_cast<size_t>(dist) > pos || pos + static_cast<size_t>(length) > totalPixels)
            {
                return false;
            }
            for (int k = 0; k < length; ++k)
            {
                const uint32 px = outArgb[pos - static_cast<size_t>(dist)];
                outArgb[pos++] = px;
                insertCache(px);
            }
        }
        else
        {
            const size_t cacheIdx = static_cast<size_t>(greenSym - 256u - 24u);
            if (cacheIdx >= colorCache.size())
            {
                return false;
            }
            outArgb[pos++] = colorCache[cacheIdx];
        }
    }

    // Apply inverse transforms in reverse order
    for (size_t ti = transforms.size(); ti > 0; --ti)
    {
        const Vp8lTransform& tr = transforms[ti - 1];
        if (tr.Type == 2)
        {
            for (uint32& argb : outArgb)
            {
                const uint32 g = (argb >> 8u) & 0xFFu;
                const uint32 r = (((argb >> 16u) & 0xFFu) + g) & 0xFFu;
                const uint32 b = ((argb & 0xFFu) + g) & 0xFFu;
                argb = (argb & 0xFF00FF00u) | (r << 16u) | b;
            }
        }
        else if (tr.Type == 1)
        {
            const int maskBits = tr.Bits;
            for (int y = 0; y < curHeight; ++y)
            {
                for (int x = 0; x < tr.OriginalWidth; ++x)
                {
                    const uint32 blockData =
                        tr.Data[static_cast<size_t>(y >> maskBits) * static_cast<size_t>(tr.Width) +
                                static_cast<size_t>(x >> maskBits)];
                    const int8 greenToRed = static_cast<int8>(blockData & 0xFFu);
                    const int8 greenToBlue = static_cast<int8>((blockData >> 8u) & 0xFFu);
                    const int8 redToBlue = static_cast<int8>((blockData >> 16u) & 0xFFu);

                    uint32& px = outArgb[static_cast<size_t>(y) * static_cast<size_t>(tr.OriginalWidth) +
                                         static_cast<size_t>(x)];
                    const int8 g = static_cast<int8>((px >> 8u) & 0xFFu);
                    const uint32 r = (((px >> 16u) & 0xFFu) + ColorTransformDelta(greenToRed, g)) & 0xFFu;
                    int bVal = static_cast<int>(px & 0xFFu) + ColorTransformDelta(greenToBlue, g);
                    bVal += ColorTransformDelta(redToBlue, static_cast<int8>(r));
                    const uint32 b = static_cast<uint32>(bVal & 0xFF);
                    px = (px & 0xFF00FF00u) | (r << 16u) | b;
                }
            }
        }
        else if (tr.Type == 0)
        {
            const int w = tr.OriginalWidth;
            for (int y = 0; y < curHeight; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                    if (x == 0 && y == 0)
                    {
                        outArgb[idx] = AddArgb8(outArgb[idx], 0xFF000000u);
                    }
                    else if (y == 0)
                    {
                        outArgb[idx] = AddArgb8(outArgb[idx], outArgb[idx - 1u]);
                    }
                    else if (x == 0)
                    {
                        outArgb[idx] = AddArgb8(outArgb[idx], outArgb[idx - static_cast<size_t>(w)]);
                    }
                    else
                    {
                        const uint32 blockData =
                            tr.Data[static_cast<size_t>(y >> tr.Bits) * static_cast<size_t>(tr.Width) +
                                    static_cast<size_t>(x >> tr.Bits)];
                        const int mode = static_cast<int>((blockData >> 8u) & 0xFFu);
                        const uint32 left = outArgb[idx - 1u];
                        const uint32 top = outArgb[idx - static_cast<size_t>(w)];
                        const uint32 topLeft = outArgb[idx - static_cast<size_t>(w) - 1u];
                        const uint32 topRight =
                            (x + 1 < w) ? outArgb[idx - static_cast<size_t>(w) + 1u] : outArgb[idx - static_cast<size_t>(w) + 1u];
                        outArgb[idx] = AddArgb8(outArgb[idx], PredictPixel(left, top, topLeft, topRight, mode));
                    }
                }
            }
        }
        else if (tr.Type == 3)
        {
            const int packedW = (tr.OriginalWidth + (1 << tr.Bits) - 1) >> tr.Bits;
            const int bitsPerPx = 8 >> tr.Bits;
            const uint32 pxMask = (1u << bitsPerPx) - 1u;
            std::vector<uint32> expanded(static_cast<size_t>(tr.OriginalWidth) * static_cast<size_t>(curHeight), 0u);
            for (int y = 0; y < curHeight; ++y)
            {
                for (int x = 0; x < tr.OriginalWidth; ++x)
                {
                    const uint32 packed =
                        outArgb[static_cast<size_t>(y) * static_cast<size_t>(packedW) +
                                static_cast<size_t>(x >> tr.Bits)];
                    const int sub = (x & ((1 << tr.Bits) - 1)) * bitsPerPx;
                    const uint32 pIdx = (((packed >> 8u) & 0xFFu) >> sub) & pxMask;
                    expanded[static_cast<size_t>(y) * static_cast<size_t>(tr.OriginalWidth) + static_cast<size_t>(x)] =
                        (pIdx < tr.Data.size()) ? tr.Data[pIdx] : 0u;
                }
            }
            outArgb = std::move(expanded);
        }
    }

    return true;
}

class LsbBitWriter
{
  public:
    void WriteBits(uint32 val, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            m_Buffer |= (static_cast<uint64>((val >> i) & 1u) << m_BitCount);
            ++m_BitCount;
            if (m_BitCount == 8)
            {
                m_Bytes.push_back(static_cast<uint8>(m_Buffer & 0xFFu));
                m_Buffer = 0;
                m_BitCount = 0;
            }
        }
    }

    void Flush()
    {
        if (m_BitCount > 0)
        {
            m_Bytes.push_back(static_cast<uint8>(m_Buffer & 0xFFu));
            m_Buffer = 0;
            m_BitCount = 0;
        }
    }

    const std::vector<uint8>& Bytes() const { return m_Bytes; }

  private:
    std::vector<uint8> m_Bytes;
    uint64 m_Buffer = 0;
    int m_BitCount = 0;
};

void WriteFixed8BitHuffmanTable(LsbBitWriter& bw, uint32 symBits)
{
    // Emit a non-simple canonical table where every 8-bit symbol 0..255 has equal length 8.
    // Wait: simpleCode == 0 with code length code 8 having length 1!
    bw.WriteBits(0, 1);    // simple_code = 0
    bw.WriteBits(14, 4);   // num_code_lengths = 4 + 14 = 18 entries
    // Order: 17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, ...
    // Give symbol '8' a 1-bit code (index 11 in kCodeLengthCodeOrder)!
    // Give unused code length to nothing else -> 1 non-zero code in CL table = length 1 for symbol '8' -> single-symbol CL!
    for (int i = 0; i < 18; ++i)
    {
        bw.WriteBits(kCodeLengthCodeOrder[static_cast<size_t>(i)] == static_cast<int>(symBits) ? 1u : 0u, 3);
    }
    bw.WriteBits(0, 1); // max_symbol_flag = 0 -> read all symbols of alphabet (no bit consumed per symbol!)
}

} // namespace

DecodedHdrImage DecodeExrImage(std::span<const uint8> bytes, uint64 maxPixels)
{
    DecodedHdrImage result;
    if (bytes.size() < 16u || bytes[0] != 0x76u || bytes[1] != 0x2Fu || bytes[2] != 0x31u || bytes[3] != 0x01u)
    {
        result.Error = "Invalid OpenEXR magic header";
        return result;
    }

    const uint32 versionField = ReadLe32(bytes.data() + 4);
    const uint32 version = versionField & 0xFFu;
    const bool isTiled = (versionField & 0x200u) != 0;
    if (version != 2u || isTiled)
    {
        result.Error = "Only single-part scanline OpenEXR v2 images are supported";
        return result;
    }

    size_t pos = 8u;
    auto readCString = [&](std::string& out) -> bool
    {
        const size_t start = pos;
        while (pos < bytes.size() && bytes[pos] != 0)
        {
            ++pos;
        }
        if (pos >= bytes.size())
        {
            return false;
        }
        out.assign(reinterpret_cast<const char*>(bytes.data() + start), pos - start);
        ++pos;
        return true;
    };

    std::vector<ExrChannelDesc> channels;
    uint32 compression = 0;
    int32 xMin = 0, yMin = 0, xMax = -1, yMax = -1;

    while (pos < bytes.size())
    {
        if (bytes[pos] == 0)
        {
            ++pos;
            break;
        }
        std::string attrName, attrType;
        if (!readCString(attrName) || !readCString(attrType) || pos + 4u > bytes.size())
        {
            result.Error = "Malformed OpenEXR attribute header";
            return result;
        }
        const uint32 attrSize = ReadLe32(bytes.data() + pos);
        pos += 4u;
        if (pos + attrSize > bytes.size())
        {
            result.Error = "Truncated OpenEXR attribute value";
            return result;
        }

        const uint8* valPtr = bytes.data() + pos;
        if (attrName == "channels" && attrType == "chlist")
        {
            size_t cpos = 0;
            while (cpos < attrSize && valPtr[cpos] != 0)
            {
                size_t nameEnd = cpos;
                while (nameEnd < attrSize && valPtr[nameEnd] != 0)
                {
                    ++nameEnd;
                }
                if (nameEnd >= attrSize || nameEnd + 1u + 16u > attrSize)
                {
                    result.Error = "Malformed chlist channel entry";
                    return result;
                }
                ExrChannelDesc ch;
                ch.Name.assign(reinterpret_cast<const char*>(valPtr + cpos), nameEnd - cpos);
                ch.PixelType = ReadLe32(valPtr + nameEnd + 1u);
                channels.push_back(std::move(ch));
                cpos = nameEnd + 1u + 16u;
            }
        }
        else if (attrName == "compression" && attrSize >= 1u)
        {
            compression = valPtr[0];
        }
        else if (attrName == "dataWindow" && attrSize >= 16u)
        {
            xMin = static_cast<int32>(ReadLe32(valPtr));
            yMin = static_cast<int32>(ReadLe32(valPtr + 4));
            xMax = static_cast<int32>(ReadLe32(valPtr + 8));
            yMax = static_cast<int32>(ReadLe32(valPtr + 12));
        }

        pos += attrSize;
    }

    if (channels.empty() || xMax < xMin || yMax < yMin)
    {
        result.Error = "Missing EXR channels or valid dataWindow";
        return result;
    }

    const uint64 imageWidth = static_cast<uint64>(static_cast<int64>(xMax) - xMin + 1);
    const uint64 imageHeight = static_cast<uint64>(static_cast<int64>(yMax) - yMin + 1);
    if (imageWidth > UINT32_MAX || imageHeight > UINT32_MAX ||
        imageWidth * imageHeight > result.Pixels.max_size() / 4 ||
        (maxPixels && imageWidth * imageHeight > maxPixels))
    {
        result.Error = "EXR exceeds the image pixel budget";
        return result;
    }
    const uint32 width = static_cast<uint32>(imageWidth);
    const uint32 height = static_cast<uint32>(imageHeight);
    uint32 linesPerBlock = 1u;
    if (compression == 3u) // ZIP
    {
        linesPerBlock = 16u;
    }
    else if (compression > 3u)
    {
        result.Error = "Unsupported EXR compression mode (supported: NONE, RLE, ZIPS, ZIP)";
        return result;
    }

    const uint32 blockCount = (height + linesPerBlock - 1u) / linesPerBlock;
    if (pos + static_cast<size_t>(blockCount) * 8u > bytes.size())
    {
        result.Error = "Truncated EXR scanline offset table";
        return result;
    }

    std::vector<uint64> offsets(blockCount);
    for (uint32 b = 0; b < blockCount; ++b)
    {
        offsets[b] = ReadLe64(bytes.data() + pos + static_cast<size_t>(b) * 8u);
    }

    size_t scanlineChannelBytes = 0;
    int rIdx = -1, gIdx = -1, bIdx = -1, aIdx = -1, yIdx = -1;
    for (size_t ci = 0; ci < channels.size(); ++ci)
    {
        scanlineChannelBytes += channels[ci].ByteSize();
        if (channels[ci].Name == "R") rIdx = static_cast<int>(ci);
        else if (channels[ci].Name == "G") gIdx = static_cast<int>(ci);
        else if (channels[ci].Name == "B") bIdx = static_cast<int>(ci);
        else if (channels[ci].Name == "A") aIdx = static_cast<int>(ci);
        else if (channels[ci].Name == "Y") yIdx = static_cast<int>(ci);
    }

    result.Pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0.0f);
    for (size_t p = 3; p < result.Pixels.size(); p += 4u)
    {
        result.Pixels[p] = 1.0f;
    }

    std::vector<uint8> rawBlock;
    for (uint32 b = 0; b < blockCount; ++b)
    {
        const uint64 off = offsets[b];
        if (off > bytes.size() || bytes.size() - off < 8u)
        {
            result.Error = "Invalid EXR scanline block offset";
            return result;
        }
        const int32 yCoord = static_cast<int32>(ReadLe32(bytes.data() + off));
        const uint32 packedSize = ReadLe32(bytes.data() + off + 4u);
        if (bytes.size() - off - 8u < static_cast<size_t>(packedSize))
        {
            result.Error = "Truncated EXR scanline chunk";
            return result;
        }
        if (yCoord < yMin || yCoord > yMax)
        {
            result.Error = "Invalid EXR scanline block Y coordinate";
            return result;
        }

        const uint32 startRow = static_cast<uint32>(static_cast<int64>(yCoord) - yMin);
        const uint32 rowsInBlock = std::min(linesPerBlock, height - startRow);
        const size_t rawSize = static_cast<size_t>(rowsInBlock) * static_cast<size_t>(width) * scanlineChannelBytes;
        const std::span<const uint8> packed(bytes.data() + off + 8u, packedSize);

        if (compression == 0u)
        {
            if (packedSize != rawSize)
            {
                result.Error = "Invalid uncompressed EXR scanline chunk size";
                return result;
            }
            rawBlock.assign(packed.begin(), packed.end());
        }
        else if (packedSize == rawSize)
        {
            rawBlock.assign(packed.begin(), packed.end());
        }
        else if (compression == 1u)
        {
            if (!ExrRleDecompress(packed, rawSize, rawBlock))
            {
                result.Error = "EXR RLE decompression failed";
                return result;
            }
        }
        else
        {
            std::vector<uint8> inflated(rawSize);
            uLongf dstLen = static_cast<uLongf>(rawSize);
            if (uncompress(inflated.data(), &dstLen, packed.data(), static_cast<uLong>(packed.size())) != Z_OK ||
                dstLen != rawSize)
            {
                result.Error = "EXR ZIPS/ZIP decompression failed";
                return result;
            }
            ExrDeinterleaveAndUnpredict(inflated.data(), inflated.size(), rawBlock);
        }
        if (rawBlock.size() < rawSize)
        {
            result.Error = "Truncated EXR decoded scanline block";
            return result;
        }

        auto readScalar = [&](const uint8* ptr, uint32 pixelType) -> float32
        {
            if (pixelType == 1u)
            {
                return HalfToFloat(ReadLe16(ptr));
            }
            if (pixelType == 2u)
            {
                const uint32 bits = ReadLe32(ptr);
                return std::bit_cast<float32>(bits);
            }
            return static_cast<float32>(ReadLe32(ptr)) / static_cast<float32>(std::numeric_limits<uint32>::max());
        };

        size_t cursor = 0;
        for (uint32 ry = 0; ry < rowsInBlock; ++ry)
        {
            const uint32 imgRow = startRow + ry;
            for (size_t ci = 0; ci < channels.size(); ++ci)
            {
                const uint32 chBytes = channels[ci].ByteSize();
                for (uint32 x = 0; x < width; ++x)
                {
                    const float32 val = readScalar(rawBlock.data() + cursor, channels[ci].PixelType);
                    cursor += chBytes;
                    const size_t outIdx = (static_cast<size_t>(imgRow) * width + x) * 4u;
                    if (static_cast<int>(ci) == rIdx) result.Pixels[outIdx + 0u] = val;
                    else if (static_cast<int>(ci) == gIdx) result.Pixels[outIdx + 1u] = val;
                    else if (static_cast<int>(ci) == bIdx) result.Pixels[outIdx + 2u] = val;
                    else if (static_cast<int>(ci) == aIdx) result.Pixels[outIdx + 3u] = val;
                    else if (static_cast<int>(ci) == yIdx && rIdx < 0)
                    {
                        result.Pixels[outIdx + 0u] = val;
                        result.Pixels[outIdx + 1u] = val;
                        result.Pixels[outIdx + 2u] = val;
                    }
                }
            }
        }
    }

    result.Valid = true;
    result.Width = width;
    result.Height = height;
    result.Channels = 4u;
    return result;
}

std::vector<uint8> EncodeExrImage(uint32 width,
                                  uint32 height,
                                  std::span<const float32> rgbaPixels,
                                  ExrCompression compression,
                                  bool halfFloat)
{
    std::vector<uint8> out;
    if (width == 0 || height == 0 || rgbaPixels.size() < static_cast<size_t>(width) * height * 4u)
    {
        return out;
    }

    // Magic + Version 2 scanline
    out.push_back(0x76u); out.push_back(0x2Fu); out.push_back(0x31u); out.push_back(0x01u);
    WriteLe32(out, 2u);

    auto writeStr = [&](const char* s)
    {
        out.insert(out.end(), s, s + std::strlen(s) + 1);
    };

    // channels attribute (sorted alphabetically: A, B, G, R)
    writeStr("channels");
    writeStr("chlist");
    std::vector<uint8> chBytes;
    const uint32 ptype = halfFloat ? 1u : 2u;
    for (const char* name : {"A", "B", "G", "R"})
    {
        chBytes.push_back(static_cast<uint8>(name[0]));
        chBytes.push_back(0u);
        WriteLe32(chBytes, ptype);
        WriteLe32(chBytes, 0u); // pLinear + reserved
        WriteLe32(chBytes, 1u); // xSampling
        WriteLe32(chBytes, 1u); // ySampling
    }
    chBytes.push_back(0u);
    WriteLe32(out, static_cast<uint32>(chBytes.size()));
    out.insert(out.end(), chBytes.begin(), chBytes.end());

    // compression
    writeStr("compression");
    writeStr("compression");
    WriteLe32(out, 1u);
    out.push_back(static_cast<uint8>(compression));

    // dataWindow & displayWindow
    for (const char* wname : {"dataWindow", "displayWindow"})
    {
        writeStr(wname);
        writeStr("box2i");
        WriteLe32(out, 16u);
        WriteLe32(out, 0u);
        WriteLe32(out, 0u);
        WriteLe32(out, width - 1u);
        WriteLe32(out, height - 1u);
    }

    // lineOrder
    writeStr("lineOrder");
    writeStr("lineOrder");
    WriteLe32(out, 1u);
    out.push_back(0u); // INCREASING_Y

    out.push_back(0u); // end of header

    const uint32 linesPerBlock = (compression == ExrCompression::Zip) ? 16u : 1u;
    const uint32 blockCount = (height + linesPerBlock - 1u) / linesPerBlock;
    const size_t offsetTablePos = out.size();
    for (uint32 b = 0; b < blockCount; ++b)
    {
        WriteLe64(out, 0u);
    }

    const int rgbaMap[4] = {3, 2, 1, 0}; // A, B, G, R order in rgbaPixels
    for (uint32 b = 0; b < blockCount; ++b)
    {
        const uint32 yStart = b * linesPerBlock;
        const uint32 rows = std::min(linesPerBlock, height - yStart);
        std::vector<uint8> raw;
        raw.reserve(static_cast<size_t>(rows) * width * 4u * (halfFloat ? 2u : 4u));

        for (uint32 ry = 0; ry < rows; ++ry)
        {
            const uint32 y = yStart + ry;
            for (int c = 0; c < 4; ++c)
            {
                const int srcCh = rgbaMap[c];
                for (uint32 x = 0; x < width; ++x)
                {
                    const float32 v = rgbaPixels[(static_cast<size_t>(y) * width + x) * 4u + srcCh];
                    if (halfFloat)
                    {
                        WriteLe16(raw, FloatToHalf(v));
                    }
                    else
                    {
                        WriteLe32(raw, std::bit_cast<uint32>(v));
                    }
                }
            }
        }

        std::vector<uint8> packed;
        if (compression == ExrCompression::None)
        {
            packed = std::move(raw);
        }
        else if (compression == ExrCompression::Rle)
        {
            packed = ExrRleCompress(raw);
            if (packed.size() >= raw.size())
            {
                packed = std::move(raw);
            }
        }
        else
        {
            std::vector<uint8> predicted;
            ExrInterleaveAndPredict(raw, predicted);
            uLongf dstLen = compressBound(static_cast<uLong>(predicted.size()));
            packed.resize(dstLen);
            if (compress(packed.data(), &dstLen, predicted.data(), static_cast<uLong>(predicted.size())) == Z_OK &&
                dstLen < raw.size())
            {
                packed.resize(dstLen);
            }
            else
            {
                packed = std::move(raw);
            }
        }

        const uint64 blockOffset = static_cast<uint64>(out.size());
        const size_t tableSlot = offsetTablePos + static_cast<size_t>(b) * 8u;
        for (int k = 0; k < 8; ++k)
        {
            out[tableSlot + static_cast<size_t>(k)] = static_cast<uint8>((blockOffset >> (8u * k)) & 0xFFu);
        }

        WriteLe32(out, yStart);
        WriteLe32(out, static_cast<uint32>(packed.size()));
        out.insert(out.end(), packed.begin(), packed.end());
    }

    return out;
}

DecodedLdrImage DecodeWebpImage(std::span<const uint8> bytes, uint64 maxPixels)
{
    DecodedLdrImage result;
    if (bytes.size() < 20u ||
        std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WEBP", 4) != 0)
    {
        result.Error = "Invalid RIFF WEBP header";
        return result;
    }

    std::span<const uint8> vp8lChunk;
    std::span<const uint8> alphChunk;
    bool hasLossyVp8 = false;
    uint32 canvasW = 0, canvasH = 0;

    size_t pos = 12u;
    while (pos + 8u <= bytes.size())
    {
        const char* fourcc = reinterpret_cast<const char*>(bytes.data() + pos);
        const uint32 chunkSize = ReadLe32(bytes.data() + pos + 4u);
        pos += 8u;
        if (pos + chunkSize > bytes.size())
        {
            result.Error = "Truncated WebP RIFF chunk";
            return result;
        }
        if (std::memcmp(fourcc, "VP8X", 4) == 0 && chunkSize >= 10u)
        {
            canvasW = ReadLe24(bytes.data() + pos + 4u) + 1u;
            canvasH = ReadLe24(bytes.data() + pos + 7u) + 1u;
        }
        else if (std::memcmp(fourcc, "VP8L", 4) == 0)
        {
            vp8lChunk = bytes.subspan(pos, chunkSize);
        }
        else if (std::memcmp(fourcc, "ALPH", 4) == 0)
        {
            alphChunk = bytes.subspan(pos, chunkSize);
        }
        else if (std::memcmp(fourcc, "VP8 ", 4) == 0)
        {
            hasLossyVp8 = true;
        }
        pos += chunkSize + (chunkSize & 1u);
    }

    if (vp8lChunk.empty())
    {
        result.Error = hasLossyVp8
            ? "Lossy VP8 WebP chunk requires libwebp; lossless VP8L is natively supported"
            : "No VP8L image chunk found in WebP container";
        return result;
    }

    if (vp8lChunk.size() < 5u || vp8lChunk[0] != 0x2Fu)
    {
        result.Error = "Invalid VP8L signature byte";
        return result;
    }

    LsbBitReader br(vp8lChunk.subspan(1u));
    const int width = static_cast<int>(br.ReadBits(14)) + 1;
    const int height = static_cast<int>(br.ReadBits(14)) + 1;
    (void)br.ReadBits(1); // alpha_is_used
    const uint32 version = br.ReadBits(3);
    if (br.HasError() || version != 0u || width <= 0 || height <= 0)
    {
        result.Error = "Invalid VP8L image dimensions or version";
        return result;
    }

    if (maxPixels && (static_cast<uint64>(width) * height > maxPixels ||
                      static_cast<uint64>(canvasW) * canvasH > maxPixels))
    {
        result.Error = "WebP exceeds the image pixel budget";
        return result;
    }

    if ((canvasW > 0 && canvasW != static_cast<uint32>(width)) ||
        (canvasH > 0 && canvasH != static_cast<uint32>(height)))
    {
        result.Error = "WebP VP8X canvas dimensions do not match VP8L bitstream dimensions";
        return result;
    }

    std::vector<uint32> argb;
    if (!DecodeVp8lImageData(br, width, height, true, argb))
    {
        result.Error = "Failed to decode VP8L bitstream";
        return result;
    }

    result.Width = static_cast<uint32>(width);
    result.Height = static_cast<uint32>(height);
    result.Channels = 4u;
    result.Pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    for (size_t i = 0; i < argb.size(); ++i)
    {
        const uint32 px = argb[i];
        result.Pixels[i * 4u + 0u] = static_cast<uint8>((px >> 16u) & 0xFFu); // R
        result.Pixels[i * 4u + 1u] = static_cast<uint8>((px >> 8u) & 0xFFu);  // G
        result.Pixels[i * 4u + 2u] = static_cast<uint8>(px & 0xFFu);          // B
        result.Pixels[i * 4u + 3u] = static_cast<uint8>((px >> 24u) & 0xFFu); // A
    }

    // Apply optional uncompressed ALPH chunk if present
    if (alphChunk.size() > 1u && (alphChunk[0] & 0x03u) == 0u &&
        alphChunk.size() >= 1u + static_cast<size_t>(width) * static_cast<size_t>(height))
    {
        for (size_t i = 0; i < argb.size(); ++i)
        {
            result.Pixels[i * 4u + 3u] = alphChunk[1u + i];
        }
    }

    result.Valid = true;
    return result;
}

std::vector<uint8> EncodeWebpLosslessImage(uint32 width,
                                           uint32 height,
                                           std::span<const uint8> rgbaPixels)
{
    std::vector<uint8> out;
    if (width == 0 || height == 0 || width > 16384u || height > 16384u ||
        rgbaPixels.size() < static_cast<size_t>(width) * height * 4u)
    {
        return out;
    }

    LsbBitWriter bw;
    bw.WriteBits(width - 1u, 14);
    bw.WriteBits(height - 1u, 14);
    bw.WriteBits(1u, 1); // alpha_is_used
    bw.WriteBits(0u, 3); // version

    bw.WriteBits(0u, 1); // no transforms
    bw.WriteBits(0u, 1); // no color cache
    bw.WriteBits(0u, 1); // no meta-Huffman

    // Emit max_symbol_flag=1 (256 literals of length 8, Kraft sum = 1) for Green/Red/Blue/Alpha,
    // and a 1-symbol simple code for Distance.
    auto writeUniform8BitTable = [&](int alphabetSize, int activeCount)
    {
        (void)alphabetSize;
        bw.WriteBits(0u, 1); // simple_code = 0
        // CL code: symbol '8' has length 1 (index 11 in kCodeLengthCodeOrder => num_code_lengths = 18 -> count = 14)
        bw.WriteBits(14u, 4);
        for (int i = 0; i < 18; ++i)
        {
            bw.WriteBits(kCodeLengthCodeOrder[static_cast<size_t>(i)] == 8 ? 1u : 0u, 3);
        }
        // max_symbol_flag = 1; write activeCount (256): lenBits = 2 + 2*3 = 8 => 256 - 2 = 254 fits in 8 bits!
        bw.WriteBits(1u, 1);
        bw.WriteBits(3u, 3); // lenBits = 8
        bw.WriteBits(static_cast<uint32>(activeCount - 2), 8);
        // No per-symbol bits needed because CL Huffman tree is single-symbol ('8')!
    };

    writeUniform8BitTable(280, 256); // Green
    writeUniform8BitTable(256, 256); // Red
    writeUniform8BitTable(256, 256); // Blue
    writeUniform8BitTable(256, 256); // Alpha
    // Distance: unused, emit 1-symbol simple code
    bw.WriteBits(1u, 1); // simple_code = 1
    bw.WriteBits(0u, 1); // 1 symbol
    bw.WriteBits(0u, 1); // 1-bit symbol
    bw.WriteBits(0u, 1); // symbol 0

    // Canonical length-8 codes equal MSB-first integer = value, so LSB-first reader sees bits MSB-first!
    auto writeMsb8 = [&](uint8 val)
    {
        for (int bit = 7; bit >= 0; --bit)
        {
            bw.WriteBits((val >> bit) & 1u, 1);
        }
    };

    const size_t nPx = static_cast<size_t>(width) * height;
    for (size_t i = 0; i < nPx; ++i)
    {
        const uint8 r = rgbaPixels[i * 4u + 0u];
        const uint8 g = rgbaPixels[i * 4u + 1u];
        const uint8 b = rgbaPixels[i * 4u + 2u];
        const uint8 a = rgbaPixels[i * 4u + 3u];
        writeMsb8(g);
        writeMsb8(r);
        writeMsb8(b);
        writeMsb8(a);
    }
    bw.Flush();

    std::vector<uint8> vp8l;
    vp8l.push_back(0x2Fu);
    vp8l.insert(vp8l.end(), bw.Bytes().begin(), bw.Bytes().end());

    const uint32 paddedChunk = static_cast<uint32>(vp8l.size()) + (static_cast<uint32>(vp8l.size()) & 1u);
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    WriteLe32(out, 4u + 8u + paddedChunk);
    out.insert(out.end(), {'W', 'E', 'B', 'P'});
    out.insert(out.end(), {'V', 'P', '8', 'L'});
    WriteLe32(out, static_cast<uint32>(vp8l.size()));
    out.insert(out.end(), vp8l.begin(), vp8l.end());
    if ((vp8l.size() & 1u) != 0u)
    {
        out.push_back(0u);
    }
    return out;
}

} // namespace GameEngine
