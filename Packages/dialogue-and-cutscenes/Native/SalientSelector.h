#pragma once

#include "DialogueVm.h"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::DialogueAndCutscenes
{

enum class SelectionTieBreak : std::uint8_t
{
    InputOrder,
    SeededRandom
};

struct SalientCandidate
{
    std::string Id;
    std::string Label;
    std::string Text;
    int ComplexityScore = 0;
    std::vector<std::string> Conditions;
};

struct SelectionResult
{
    bool Found = false;
    std::size_t CandidateIndex = 0;
    std::string Id;
    std::string Label;
    std::string Text;
    int ComplexityScore = 0;
    std::size_t ViewCountBefore = 0;
    bool WasCommitted = false;
};

struct SalientCandidateStatus
{
    std::string Id;
    std::string Label;
    std::string Text;
    int ComplexityScore = 0;
    std::size_t ViewCount = 0;
    bool Eligible = false;
    std::string FailedCondition;
};

// Clean-room condition-filtered salient content selector.
//
// Selection contract:
//   1. Drop every candidate where any condition fails against `variables`.
//   2. Keep only eligible candidates with the minimum recorded view count.
//   3. Break ties by highest ComplexityScore.
//   4. Break remaining ties deterministically by input order (default) or seeded RNG.
//   5. Preview() / Peek() NEVER increments view counts or perturbs the RNG state.
//   6. Commit() records the view count ONLY when a choice is actually committed.
class SalientSelector
{
public:
    explicit SalientSelector(std::uint64_t seed = 0x5A11E7C0DE0001ull);

    void SetCandidates(std::vector<SalientCandidate> candidates);
    void AddCandidate(SalientCandidate candidate);
    void ClearCandidates();
    const std::vector<SalientCandidate>& GetCandidates() const { return m_Candidates; }

    void SetTieBreak(SelectionTieBreak tieBreak) { m_TieBreak = tieBreak; }
    SelectionTieBreak GetTieBreak() const { return m_TieBreak; }

    void SetSeed(std::uint64_t seed);
    std::uint64_t GetSeed() const { return m_Seed; }

    // Non-mutating selection peek: never increments view counts or advances RNG state.
    SelectionResult Preview(const DialogueVariableMap& variables) const;

    // Selects the best eligible candidate and commits its view count (+1).
    SelectionResult Commit(const DialogueVariableMap& variables);

    // Commits a specific candidate by Id (e.g., after a prior Preview).
    // Returns true if found and incremented.
    bool CommitCandidateId(std::string_view candidateId);

    // Evaluates eligibility and current view count for every registered candidate.
    std::vector<SalientCandidateStatus> InspectCandidates(const DialogueVariableMap& variables) const;

    std::size_t GetViewCount(std::string_view candidateId) const;
    const std::vector<std::string>& GetCommitHistory() const { return m_CommitHistory; }
    void ResetViews();

private:
    SelectionResult SelectInternal(const DialogueVariableMap& variables,
                                   std::mt19937_64& rng) const;
    bool EvaluateAllConditions(const SalientCandidate& candidate,
                               const DialogueVariableMap& variables,
                               std::string* outFailedCondition) const;

    std::vector<SalientCandidate> m_Candidates;
    std::unordered_map<std::string, std::size_t> m_ViewCounts;
    std::vector<std::string> m_CommitHistory;
    SelectionTieBreak m_TieBreak = SelectionTieBreak::InputOrder;
    std::uint64_t m_Seed = 0x5A11E7C0DE0001ull;
    std::mt19937_64 m_Rng;
};

} // namespace GameEngine::DialogueAndCutscenes
