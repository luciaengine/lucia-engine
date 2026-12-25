#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine {

// Middle-truncates a label or filename on UTF-8 codepoint boundaries so multi-byte
// characters (curly apostrophes, macrons, accented letters) are never split into
// replacement glyphs. Pass preserveExtension = false for virtual library items.
inline std::string MiddleTruncateAssetName(std::string_view text,
                                           size_t maxCodepoints,
                                           bool preserveExtension = true)
{
    if (maxCodepoints < 8 || text.empty())
        return std::string(text);

    std::vector<size_t> cpStarts;
    cpStarts.reserve(text.size() + 1);
    for (size_t i = 0; i < text.size(); ++i)
    {
        if ((static_cast<uint8_t>(text[i]) & 0xC0u) != 0x80u)
            cpStarts.push_back(i);
    }
    const size_t cpCount = cpStarts.size();
    cpStarts.push_back(text.size());

    if (cpCount <= maxCodepoints)
        return std::string(text);

    size_t baseCpCount = cpCount;
    size_t extCpCount = 0;
    std::string_view ext;
    if (preserveExtension)
    {
        for (size_t ci = cpCount; ci-- > 1;)
        {
            const size_t bytePos = cpStarts[ci];
            if (text[bytePos] == '.')
            {
                const size_t candidateExtCps = cpCount - ci;
                if (candidateExtCps <= 6 && candidateExtCps + 3 + 4 <= maxCodepoints)
                {
                    bool asciiExt = true;
                    for (size_t b = bytePos; b < text.size(); ++b)
                    {
                        const uint8_t ch = static_cast<uint8_t>(text[b]);
                        if (ch >= 0x80u || ch <= 0x20u)
                        {
                            asciiExt = false;
                            break;
                        }
                    }
                    if (asciiExt)
                    {
                        baseCpCount = ci;
                        extCpCount = candidateExtCps;
                        ext = text.substr(bytePos);
                    }
                }
                break;
            }
        }
    }

    size_t availableForBase = maxCodepoints - 3 - extCpCount;
    if (availableForBase < 4)
        availableForBase = 4;

    size_t frontCps = (availableForBase * 2) / 3;
    size_t backCps = availableForBase - frontCps;
    if (backCps < 2)
    {
        backCps = 2;
        if (frontCps + backCps > availableForBase && frontCps > 2)
            frontCps = availableForBase - backCps;
    }
    if (frontCps + backCps >= baseCpCount)
        return std::string(text);

    const std::string_view front = text.substr(0, cpStarts[frontCps]);
    const size_t backStart = cpStarts[baseCpCount - backCps];
    const size_t backEnd = cpStarts[baseCpCount];
    const std::string_view back = text.substr(backStart, backEnd - backStart);

    std::string out;
    out.reserve(front.size() + 3 + back.size() + ext.size());
    out.append(front);
    out.append("...");
    out.append(back);
    out.append(ext);
    return out;
}

} // namespace GameEngine
