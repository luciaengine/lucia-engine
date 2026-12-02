#pragma once

// Nearest-name suggestions for diagnostics ("did you mean 'X'?"). Shared by
// every surface that validates an authored name against a known set — render
// pipeline resource refs, material shader keywords — so one spelling of the
// suggestion rule serves them all.

#include "Types/InlineVector.h"

#include <algorithm>
#include <numeric>
#include <string>
#include <string_view>

namespace GameEngine
{

// Distance beyond which two names are not plausibly the same typo'd word.
inline constexpr size_t kNearestNameMaxDistance = 2;

/// Levenshtein distance, capped: returns `cap + 1` as soon as the distance is
/// known to exceed `cap`. Suggestions only care about small distances, so the
/// early-out keeps a long candidate list cheap.
inline size_t LevenshteinCapped(std::string_view a, std::string_view b, size_t cap)
{
    if (a.size() < b.size())
        std::swap(a, b);
    if (a.size() - b.size() > cap)
        return cap + 1;
    if (cap == 0)
        return a == b ? 0 : 1;

    // Equal ends do not contribute to edit distance.
    while (!b.empty() && a.front() == b.front())
    {
        a.remove_prefix(1);
        b.remove_prefix(1);
    }
    while (!b.empty() && a.back() == b.back())
    {
        a.remove_suffix(1);
        b.remove_suffix(1);
    }
    if (b.empty() || a.size() == 1)
        return a.size();

    // Keep the shorter name on the row. Each cell replaces the one directly above it.
    InlineVector<size_t, 32> row;
    row.Resize(b.size() + 1, 0);
    std::iota(row.begin(), row.end(), size_t{0});
    for (size_t i = 1; i <= a.size(); ++i)
    {
        size_t diagonal = row[0];
        row[0] = i;
        size_t rowMin = i;
        for (size_t j = 1; j <= b.size(); ++j)
        {
            const size_t above = row[j];
            const size_t cost = a[i - 1] == b[j - 1] ? 0u : 1u;
            row[j] = std::min({above + 1, row[j - 1] + 1, diagonal + cost});
            rowMin = std::min(rowMin, row[j]);
            diagonal = above;
        }
        if (rowMin > cap)
            return cap + 1;
    }
    return row[b.size()] > cap ? cap + 1 : row[b.size()];
}

/// The candidate closest to `target` within `maxDistance`, or an empty string
/// when nothing is close enough. Ties resolve to the first candidate in range
/// order, so the caller controls determinism by ordering its candidates.
template <typename Range>
std::string NearestName(std::string_view target, const Range& candidates,
                        size_t maxDistance = kNearestNameMaxDistance)
{
    std::string best;
    size_t limit = maxDistance;
    for (const auto& candidate : candidates)
    {
        const std::string_view sv(candidate);
        const size_t d = LevenshteinCapped(target, sv, limit);
        if (d <= limit)
        {
            best.assign(sv);
            if (d == 0)
                break;
            limit = d - 1;
        }
    }
    return best;
}

/// " (did you mean 'X'?)" for the nearest candidate, or "" when none is close.
/// Ready to append to a diagnostic sentence.
template <typename Range>
std::string NearestNameSuffix(std::string_view target, const Range& candidates,
                              size_t maxDistance = kNearestNameMaxDistance)
{
    const std::string best = NearestName(target, candidates, maxDistance);
    return best.empty() ? std::string() : (" (did you mean '" + best + "'?)");
}

} // namespace GameEngine
