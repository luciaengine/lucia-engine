#include "UI/Controls/SearchHighlight.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace GameEngine
{
namespace
{

char ToLowerAsciiChar(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
        return static_cast<char>(c - 'A' + 'a');
    return static_cast<char>(c);
}

bool IsAsciiWhitespace(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

} // namespace

std::vector<SubstringMatchSpan> FindSearchHighlightSpans(std::string_view text,
                                                         std::string_view query)
{
    std::vector<SubstringMatchSpan> spans;
    if (text.empty() || query.empty())
        return spans;

    std::string lowerText;
    lowerText.resize(text.size());
    for (size_t i = 0; i < text.size(); ++i)
        lowerText[i] = ToLowerAsciiChar(static_cast<unsigned char>(text[i]));

    size_t cursor = 0;
    while (cursor < query.size())
    {
        while (cursor < query.size() && IsAsciiWhitespace(static_cast<unsigned char>(query[cursor])))
            ++cursor;
        const size_t tokenStart = cursor;
        while (cursor < query.size() && !IsAsciiWhitespace(static_cast<unsigned char>(query[cursor])))
            ++cursor;

        if (cursor <= tokenStart)
            continue;

        std::string token;
        token.resize(cursor - tokenStart);
        for (size_t i = 0; i < token.size(); ++i)
            token[i] = ToLowerAsciiChar(static_cast<unsigned char>(query[tokenStart + i]));

        size_t pos = 0;
        while (pos < lowerText.size())
        {
            const size_t found = lowerText.find(token, pos);
            if (found == std::string::npos)
                break;
            spans.push_back({found, token.size()});
            pos = found + token.size();
        }
    }

    if (spans.empty())
        return spans;

    std::sort(spans.begin(), spans.end(), [](const SubstringMatchSpan& a, const SubstringMatchSpan& b) {
        if (a.Start != b.Start)
            return a.Start < b.Start;
        return a.Length > b.Length;
    });

    std::vector<SubstringMatchSpan> merged;
    merged.reserve(spans.size());
    for (const SubstringMatchSpan& span : spans)
    {
        if (merged.empty())
        {
            merged.push_back(span);
            continue;
        }
        SubstringMatchSpan& back = merged.back();
        const size_t backEnd = back.Start + back.Length;
        const size_t spanEnd = span.Start + span.Length;
        if (span.Start <= backEnd)
        {
            if (spanEnd > backEnd)
                back.Length = spanEnd - back.Start;
        }
        else
        {
            merged.push_back(span);
        }
    }

    return merged;
}

} // namespace GameEngine
