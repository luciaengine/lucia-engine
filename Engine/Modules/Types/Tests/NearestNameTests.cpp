#include <gtest/gtest.h>

#include "Types/NearestName.h"

#include "Memory/AllocationCountScope.h"

#include <limits>
#include <string>
#include <vector>

using namespace GameEngine;

TEST(NearestNameTests, IdenticalStringsHaveZeroDistance)
{
    EXPECT_EQ(LevenshteinCapped("PULSE", "PULSE", 2), 0u);
}

TEST(NearestNameTests, SingleEditsCostOne)
{
    EXPECT_EQ(LevenshteinCapped("PULSE", "PULS", 2), 1u);   // deletion
    EXPECT_EQ(LevenshteinCapped("PULS", "PULSE", 2), 1u);   // insertion
    EXPECT_EQ(LevenshteinCapped("PULSE", "PULSA", 2), 1u);  // substitution
}

// The cap is the contract: anything further away reports cap + 1 rather than the
// true distance, so callers must compare against the cap, never for equality.
TEST(NearestNameTests, DistanceBeyondTheCapReportsCapPlusOne)
{
    EXPECT_EQ(LevenshteinCapped("PULSE", "TRIPLANAR", 2), 3u);
    EXPECT_EQ(LevenshteinCapped("abc", "", 2), 3u);
    EXPECT_EQ(LevenshteinCapped("", "abc", 2), 3u);
}

TEST(NearestNameTests, EmptyStringsMatch)
{
    EXPECT_EQ(LevenshteinCapped("", "", 2), 0u);
}

TEST(NearestNameTests, NearestPicksTheClosestCandidate)
{
    const std::vector<std::string> candidates = {"TRIPLANAR", "PULSE", "GLOW"};
    EXPECT_EQ(NearestName("PULS", candidates), "PULSE");
    EXPECT_EQ(NearestName("GLW", candidates), "GLOW");
}

TEST(NearestNameTests, NothingCloseEnoughYieldsNoSuggestion)
{
    const std::vector<std::string> candidates = {"TRIPLANAR", "PULSE"};
    EXPECT_TRUE(NearestName("COMPLETELYDIFFERENT", candidates).empty());
    EXPECT_TRUE(NearestNameSuffix("COMPLETELYDIFFERENT", candidates).empty());
}

TEST(NearestNameTests, EmptyCandidateListYieldsNoSuggestion)
{
    const std::vector<std::string> none;
    EXPECT_TRUE(NearestName("PULSE", none).empty());
    EXPECT_TRUE(NearestNameSuffix("PULSE", none).empty());
}

TEST(NearestNameTests, SuffixIsReadyToAppendToASentence)
{
    const std::vector<std::string> candidates = {"PULSE"};
    EXPECT_EQ(NearestNameSuffix("PULS", candidates), " (did you mean 'PULSE'?)");
}

// Mutation guard: a strictly-closer test (`d < bestDist`) makes ties resolve to
// the FIRST candidate in range order, which is what makes the suggestion stable
// for a caller that controls its ordering.
TEST(NearestNameTests, TiesResolveToTheFirstCandidate)
{
    const std::vector<std::string> candidates = {"CAT", "COT"};
    EXPECT_EQ(NearestName("CUT", candidates), "CAT");
}

TEST(NearestNameTests, FinalCellAboveTheCapReportsCapPlusOne)
{
    EXPECT_EQ(LevenshteinCapped("aa", "bbbb", 2), 3u);
    EXPECT_EQ(LevenshteinCapped("abc", "abcde", 2), 2u);
}

TEST(NearestNameTests, MaximumCapReturnsTheDistanceAndClosestCandidate)
{
    constexpr auto kMaximum = std::numeric_limits<size_t>::max();
    EXPECT_EQ(LevenshteinCapped("ab", "cd", kMaximum), 2u);
    const std::vector<std::string> candidates = {"far", "cut", "cot"};
    EXPECT_EQ(NearestName("cat", candidates, kMaximum), "cut");
}

TEST(NearestNameTests, ALocalizedEditNeedsNoDistanceTable)
{
    size_t distance = 0;
    size_t allocations = 0;
    {
        const Memory::AllocationCountScope scope(Memory::CountWindow::ThisThread);
        distance = LevenshteinCapped("r16g16b16a16_floet", "r16g16b16a16_float", 2);
        allocations = scope.Count();
    }
    EXPECT_EQ(distance, 1u);
    EXPECT_EQ(allocations, 0u);
}

TEST(NearestNameTests, ALongUnmatchedMiddleStillHonorsTheCutoff)
{
    std::string first = "prefix" + std::string(48, 'a') + "suffix";
    std::string second = first;
    second[6] = 'b';
    second[53] = 'b';
    second.insert(30, 1, 'c');
    EXPECT_EQ(LevenshteinCapped(first, second, 3), 3u);
    EXPECT_EQ(LevenshteinCapped(second, first, 1), 2u);
}
