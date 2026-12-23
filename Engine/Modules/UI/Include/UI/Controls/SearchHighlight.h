#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace GameEngine
{

/// Half-open byte range [Start, Start + Length) inside a result label matching a search query.
struct SubstringMatchSpan
{
    size_t Start = 0;
    size_t Length = 0;

    bool operator==(const SubstringMatchSpan&) const = default;
};

/// Finds all case-insensitive occurrences of each whitespace-delimited token in \p query
/// inside \p text, returning sorted, non-overlapping merged spans.
/// Returns an empty vector when \p text or \p query has no tokens or no matches.
std::vector<SubstringMatchSpan> FindSearchHighlightSpans(std::string_view text,
                                                         std::string_view query);

} // namespace GameEngine
