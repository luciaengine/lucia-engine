#include "SalientSelector.h"

#include <algorithm>
#include <limits>

namespace GameEngine::DialogueAndCutscenes
{

SalientSelector::SalientSelector(std::uint64_t seed)
    : m_Seed(seed),
      m_Rng(seed)
{
}

void SalientSelector::SetCandidates(std::vector<SalientCandidate> candidates)
{
    m_Candidates = std::move(candidates);
}

void SalientSelector::AddCandidate(SalientCandidate candidate)
{
    m_Candidates.push_back(std::move(candidate));
}

void SalientSelector::ClearCandidates()
{
    m_Candidates.clear();
}

void SalientSelector::SetSeed(std::uint64_t seed)
{
    m_Seed = seed;
    m_Rng.seed(seed);
}

SelectionResult SalientSelector::Preview(const DialogueVariableMap& variables) const
{
    // Copy the generator so peeking never perturbs subsequent Commit() randomness
    // and never increments view counts.
    std::mt19937_64 localRng = m_Rng;
    return SelectInternal(variables, localRng);
}

SelectionResult SalientSelector::Commit(const DialogueVariableMap& variables)
{
    SelectionResult result = SelectInternal(variables, m_Rng);
    if (result.Found)
    {
        m_ViewCounts[result.Id] += 1;
        m_CommitHistory.push_back(result.Id);
        result.WasCommitted = true;
    }
    return result;
}

bool SalientSelector::CommitCandidateId(std::string_view candidateId)
{
    const auto it = std::find_if(m_Candidates.begin(), m_Candidates.end(),
                                 [candidateId](const SalientCandidate& candidate) {
                                     return candidate.Id == candidateId;
                                 });
    if (it == m_Candidates.end())
        return false;
    m_ViewCounts[it->Id] += 1;
    m_CommitHistory.push_back(it->Id);
    return true;
}

std::vector<SalientCandidateStatus> SalientSelector::InspectCandidates(
    const DialogueVariableMap& variables) const
{
    std::vector<SalientCandidateStatus> statuses;
    statuses.reserve(m_Candidates.size());
    for (const SalientCandidate& candidate : m_Candidates)
    {
        SalientCandidateStatus status;
        status.Id = candidate.Id;
        status.Label = candidate.Label;
        status.Text = candidate.Text;
        status.ComplexityScore = candidate.ComplexityScore;
        status.ViewCount = GetViewCount(candidate.Id);
        status.Eligible = EvaluateAllConditions(candidate, variables, &status.FailedCondition);
        statuses.push_back(std::move(status));
    }
    return statuses;
}

std::size_t SalientSelector::GetViewCount(std::string_view candidateId) const
{
    const auto it = m_ViewCounts.find(std::string(candidateId));
    if (it == m_ViewCounts.end())
        return 0;
    return it->second;
}

void SalientSelector::ResetViews()
{
    m_ViewCounts.clear();
    m_CommitHistory.clear();
    m_Rng.seed(m_Seed);
}

SelectionResult SalientSelector::SelectInternal(const DialogueVariableMap& variables,
                                                std::mt19937_64& rng) const
{
    std::size_t minViews = std::numeric_limits<std::size_t>::max();
    int maxComplexity = std::numeric_limits<int>::min();
    std::vector<std::size_t> finalists;

    for (std::size_t i = 0; i < m_Candidates.size(); ++i)
    {
        const SalientCandidate& candidate = m_Candidates[i];
        if (!EvaluateAllConditions(candidate, variables, nullptr))
            continue;

        const std::size_t views = GetViewCount(candidate.Id);
        if (views < minViews)
        {
            minViews = views;
            maxComplexity = candidate.ComplexityScore;
            finalists.clear();
            finalists.push_back(i);
        }
        else if (views == minViews)
        {
            if (candidate.ComplexityScore > maxComplexity)
            {
                maxComplexity = candidate.ComplexityScore;
                finalists.clear();
                finalists.push_back(i);
            }
            else if (candidate.ComplexityScore == maxComplexity)
            {
                finalists.push_back(i);
            }
        }
    }

    if (finalists.empty())
        return {};

    std::size_t chosenIndex = finalists.front();
    if (m_TieBreak == SelectionTieBreak::SeededRandom && finalists.size() > 1)
    {
        std::uniform_int_distribution<std::size_t> dist(0, finalists.size() - 1);
        chosenIndex = finalists[dist(rng)];
    }

    const SalientCandidate& chosen = m_Candidates[chosenIndex];
    SelectionResult result;
    result.Found = true;
    result.CandidateIndex = chosenIndex;
    result.Id = chosen.Id;
    result.Label = chosen.Label;
    result.Text = chosen.Text;
    result.ComplexityScore = chosen.ComplexityScore;
    result.ViewCountBefore = minViews;
    result.WasCommitted = false;
    return result;
}

bool SalientSelector::EvaluateAllConditions(const SalientCandidate& candidate,
                                            const DialogueVariableMap& variables,
                                            std::string* outFailedCondition) const
{
    for (const std::string& condition : candidate.Conditions)
    {
        const DialogueExpressionResult res = EvaluateDialogueExpression(condition, variables);
        if (!res.Ok || !res.Value.AsBool())
        {
            if (outFailedCondition)
                *outFailedCondition = res.Ok ? condition : (condition + " (" + res.Error + ")");
            return false;
        }
    }
    return true;
}

} // namespace GameEngine::DialogueAndCutscenes
