#include "LlmNpc.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <unordered_map>

namespace GameEngine::LlmNpcs
{
namespace
{

constexpr float kMinImportance = 1.0f;
constexpr float kMaxImportance = 10.0f;
constexpr float kEpsilon = 1e-6f;

constexpr std::array<std::string_view, 28> kStopWords = {
    "a", "an", "and", "are", "as", "at", "be", "by", "for", "from",
    "has", "have", "in", "is", "it", "of", "on", "or", "that", "the",
    "their", "there", "this", "to", "was", "were", "will", "with"
};

bool IsStopWord(std::string_view token)
{
    for (const std::string_view word : kStopWords)
    {
        if (token == word)
            return true;
    }
    return false;
}

float SanitizeFinite(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

float ClampImportance(float value)
{
    return std::clamp(SanitizeFinite(value, 5.0f), kMinImportance, kMaxImportance);
}

float NormalizeImportance(float importance)
{
    return (ClampImportance(importance) - kMinImportance) / (kMaxImportance - kMinImportance);
}

std::string ToLowerAscii(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (const unsigned char ch : input)
    {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::string TrimAscii(std::string_view input)
{
    std::size_t start = 0;
    while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start])))
        ++start;
    std::size_t end = input.size();
    while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1])))
        --end;
    return std::string(input.substr(start, end - start));
}

std::unordered_map<std::string, float> BuildTermFrequency(const std::vector<std::string>& tokens)
{
    std::unordered_map<std::string, float> tf;
    if (tokens.empty())
        return tf;
    for (const std::string& token : tokens)
    {
        tf[token] += 1.0f;
    }
    const float invLen = 1.0f / static_cast<float>(tokens.size());
    for (auto& [term, count] : tf)
    {
        (void)term;
        count *= invLen;
    }
    return tf;
}

float ComputeTfIdfCosine(const std::unordered_map<std::string, float>& queryTf,
                         const std::unordered_map<std::string, float>& docTf,
                         const std::unordered_map<std::string, float>& idf)
{
    if (queryTf.empty() || docTf.empty())
        return 0.0f;

    float dot = 0.0f;
    float queryNormSq = 0.0f;
    float docNormSq = 0.0f;

    for (const auto& [term, qWeightRaw] : queryTf)
    {
        const auto idfIt = idf.find(term);
        const float termIdf = (idfIt != idf.end()) ? idfIt->second : 1.0f;
        const float qw = qWeightRaw * termIdf;
        queryNormSq += qw * qw;
        const auto docIt = docTf.find(term);
        if (docIt != docTf.end())
        {
            const float dw = docIt->second * termIdf;
            dot += qw * dw;
        }
    }

    for (const auto& [term, dWeightRaw] : docTf)
    {
        const auto idfIt = idf.find(term);
        const float termIdf = (idfIt != idf.end()) ? idfIt->second : 1.0f;
        const float dw = dWeightRaw * termIdf;
        docNormSq += dw * dw;
    }

    const float denom = std::sqrt(queryNormSq) * std::sqrt(docNormSq);
    if (denom <= kEpsilon)
        return 0.0f;
    return std::clamp(dot / denom, 0.0f, 1.0f);
}

std::string ExtractTopKeywords(const std::string& text, std::size_t maxTerms)
{
    const std::vector<std::string> tokens = TokenizeNormalized(text);
    if (tokens.empty())
        return "recent events";

    std::unordered_map<std::string, int> counts;
    for (const std::string& token : tokens)
    {
        if (token.size() >= 3)
            counts[token] += 1;
    }

    std::vector<std::pair<std::string, int>> ranked(counts.begin(), counts.end());
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second)
            return a.second > b.second;
        return a.first < b.first;
    });

    std::string out;
    const std::size_t limit = std::min(maxTerms, ranked.size());
    for (std::size_t i = 0; i < limit; ++i)
    {
        if (i > 0)
            out += ", ";
        out += ranked[i].first;
    }
    return out.empty() ? std::string("recent events") : out;
}

std::string ExtractAfterMarker(std::string_view text, std::string_view marker)
{
    const std::size_t pos = text.rfind(marker);
    if (pos == std::string_view::npos)
        return {};
    std::string_view tail = text.substr(pos + marker.size());
    const std::size_t lineEnd = tail.find('\n');
    if (lineEnd != std::string_view::npos)
        tail = tail.substr(0, lineEnd);
    return TrimAscii(tail);
}

std::string AssemblePrompt(const std::string& header,
                           const std::vector<std::string>& memoryLines,
                           const std::vector<std::string>& turnLines,
                           const std::string& footer)
{
    std::string prompt = header;
    if (!memoryLines.empty())
    {
        prompt += "\nRelevant memories:\n";
        for (const std::string& line : memoryLines)
        {
            prompt += "- " + line + "\n";
        }
    }
    if (!turnLines.empty())
    {
        prompt += "\nRecent conversation:\n";
        for (const std::string& line : turnLines)
        {
            prompt += line + "\n";
        }
    }
    prompt += "\n" + footer;
    return prompt;
}

std::string TwoDigits(int value)
{
    return value < 10 ? ("0" + std::to_string(value)) : std::to_string(value);
}

std::string PickEmotionFromMessage(const std::string& lowerMessage)
{
    if (lowerMessage.find("thank") != std::string::npos || lowerMessage.find("great") != std::string::npos ||
        lowerMessage.find("happy") != std::string::npos || lowerMessage.find("hello") != std::string::npos)
    {
        return "warm";
    }
    if (lowerMessage.find("urgent") != std::string::npos || lowerMessage.find("storm") != std::string::npos ||
        lowerMessage.find("alarm") != std::string::npos || lowerMessage.find("danger") != std::string::npos ||
        lowerMessage.find("broken") != std::string::npos)
    {
        return "concerned";
    }
    if (lowerMessage.find("why") != std::string::npos || lowerMessage.find("where") != std::string::npos ||
        lowerMessage.find("what") != std::string::npos || lowerMessage.find("?") != std::string::npos)
    {
        return "thoughtful";
    }
    return "calm";
}

std::string PickActionFromEmotion(const std::string& emotion)
{
    if (emotion == "warm")
        return "smiles and nods";
    if (emotion == "concerned")
        return "glances around attentively";
    if (emotion == "thoughtful")
        return "pauses to recall details";
    return "maintains steady posture";
}

std::string ExtractFirstMemorySnippet(std::string_view prompt)
{
    const std::string_view marker = "Relevant memories:\n";
    const std::size_t start = prompt.find(marker);
    if (start == std::string_view::npos)
        return {};
    std::string_view rest = prompt.substr(start + marker.size());
    if (rest.rfind("- ", 0) == 0)
        rest = rest.substr(2);
    const std::size_t lineEnd = rest.find('\n');
    if (lineEnd != std::string_view::npos)
        rest = rest.substr(0, lineEnd);
    return TrimAscii(rest);
}

} // namespace

const char* MemoryKindLabel(MemoryKind kind)
{
    switch (kind)
    {
    case MemoryKind::Observation:
        return "Observation";
    case MemoryKind::Reflection:
        return "Reflection";
    case MemoryKind::Plan:
        return "Plan";
    }
    return "Observation";
}

void RetrievalWeights::Sanitize()
{
    Recency = std::max(0.0f, SanitizeFinite(Recency, 1.0f));
    Importance = std::max(0.0f, SanitizeFinite(Importance, 1.0f));
    Relevance = std::max(0.0f, SanitizeFinite(Relevance, 1.0f));
    RecencyDecayRate = std::clamp(SanitizeFinite(RecencyDecayRate, 0.05f), 0.0f, 5.0f);
}

std::vector<std::string> TokenizeNormalized(std::string_view text)
{
    std::vector<std::string> tokens;
    std::string current;
    for (const unsigned char ch : text)
    {
        if (std::isalnum(ch))
        {
            current.push_back(static_cast<char>(std::tolower(ch)));
        }
        else if (!current.empty())
        {
            if (current.size() >= 2 && !IsStopWord(current))
                tokens.push_back(std::move(current));
            current.clear();
        }
    }
    if (!current.empty() && current.size() >= 2 && !IsStopWord(current))
        tokens.push_back(std::move(current));
    return tokens;
}

float ComputeTokenCosineSimilarity(std::string_view query, std::string_view document)
{
    const auto queryTf = BuildTermFrequency(TokenizeNormalized(query));
    const auto docTf = BuildTermFrequency(TokenizeNormalized(document));
    if (queryTf.empty() || docTf.empty())
        return 0.0f;

    float dot = 0.0f;
    float queryNormSq = 0.0f;
    float docNormSq = 0.0f;
    for (const auto& [term, qw] : queryTf)
    {
        queryNormSq += qw * qw;
        const auto it = docTf.find(term);
        if (it != docTf.end())
            dot += qw * it->second;
    }
    for (const auto& [term, dw] : docTf)
    {
        (void)term;
        docNormSq += dw * dw;
    }
    const float denom = std::sqrt(queryNormSq) * std::sqrt(docNormSq);
    if (denom <= kEpsilon)
        return 0.0f;
    return std::clamp(dot / denom, 0.0f, 1.0f);
}

float ComputeVectorCosineSimilarity(const std::vector<float>& a, const std::vector<float>& b)
{
    if (a.empty() || a.size() != b.size())
        return 0.0f;

    float dot = 0.0f;
    float normASq = 0.0f;
    float normBSq = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (!std::isfinite(a[i]) || !std::isfinite(b[i]))
            return 0.0f;
        dot += a[i] * b[i];
        normASq += a[i] * a[i];
        normBSq += b[i] * b[i];
    }
    const float denom = std::sqrt(normASq) * std::sqrt(normBSq);
    if (denom <= kEpsilon)
        return 0.0f;
    return std::clamp(dot / denom, 0.0f, 1.0f);
}

std::size_t EstimateTokenCount(std::string_view text)
{
    if (text.empty())
        return 0;
    std::size_t tokens = 0;
    bool inWord = false;
    for (const unsigned char ch : text)
    {
        if (std::isalnum(ch))
        {
            if (!inWord)
            {
                ++tokens;
                inWord = true;
            }
        }
        else
        {
            inWord = false;
            if (!std::isspace(ch))
                ++tokens;
        }
    }
    // Account roughly for subword overhead on long strings.
    const std::size_t charEstimate = (text.size() + 3u) / 4u;
    return std::max(tokens, charEstimate);
}

std::uint64_t MemoryStream::AddMemory(MemoryKind kind,
                                      std::string description,
                                      double timestampHours,
                                      float importance,
                                      std::vector<float> embedding,
                                      std::vector<std::uint64_t> parentIds,
                                      std::string tag)
{
    const float clampedImportance = ClampImportance(importance);
    const double safeTime = std::isfinite(timestampHours) ? timestampHours : 0.0;

    MemoryEntry entry;
    entry.Id = m_NextId++;
    entry.Kind = kind;
    entry.Description = std::move(description);
    entry.CreatedAtHours = safeTime;
    entry.LastAccessedAtHours = safeTime;
    entry.Importance = clampedImportance;
    entry.Embedding = std::move(embedding);
    entry.ParentIds = std::move(parentIds);
    entry.Tag = std::move(tag);

    if (kind == MemoryKind::Observation)
        m_CumulativeImportanceSinceReflection += clampedImportance;

    const std::uint64_t assignedId = entry.Id;
    m_Entries.push_back(std::move(entry));
    return assignedId;
}

std::vector<ScoredMemory> MemoryStream::ScoreAll(std::string_view query,
                                                 double nowHours,
                                                 const RetrievalWeights& weights,
                                                 const std::vector<float>& queryEmbedding) const
{
    RetrievalWeights safeWeights = weights;
    safeWeights.Sanitize();

    std::vector<ScoredMemory> results;
    results.reserve(m_Entries.size());
    if (m_Entries.empty())
        return results;

    const auto queryTf = BuildTermFrequency(TokenizeNormalized(query));

    // Precompute TF maps and smoothed IDF across the stream.
    std::vector<std::unordered_map<std::string, float>> docTfs;
    docTfs.reserve(m_Entries.size());
    std::unordered_map<std::string, std::size_t> docFreq;

    for (const MemoryEntry& entry : m_Entries)
    {
        auto tf = BuildTermFrequency(TokenizeNormalized(entry.Description));
        for (const auto& [term, freq] : tf)
        {
            (void)freq;
            docFreq[term] += 1;
        }
        docTfs.push_back(std::move(tf));
    }

    const float docCount = static_cast<float>(m_Entries.size());
    std::unordered_map<std::string, float> idf;
    idf.reserve(docFreq.size());
    for (const auto& [term, df] : docFreq)
    {
        idf[term] = std::log((docCount + 1.0f) / (static_cast<float>(df) + 1.0f)) + 1.0f;
    }

    const double safeNow = std::isfinite(nowHours) ? nowHours : 0.0;
    for (std::size_t i = 0; i < m_Entries.size(); ++i)
    {
        const MemoryEntry& entry = m_Entries[i];
        const double dtHours = std::max(0.0, safeNow - entry.LastAccessedAtHours);
        const float recencyScore = static_cast<float>(std::exp(-static_cast<double>(safeWeights.RecencyDecayRate) * dtHours));
        const float importanceScore = NormalizeImportance(entry.Importance);

        float relevanceScore = 0.0f;
        if (!queryEmbedding.empty() && entry.Embedding.size() == queryEmbedding.size())
            relevanceScore = ComputeVectorCosineSimilarity(queryEmbedding, entry.Embedding);
        else if (!queryTf.empty())
            relevanceScore = ComputeTfIdfCosine(queryTf, docTfs[i], idf);

        ScoredMemory scored;
        scored.Entry = entry;
        scored.RecencyScore = recencyScore;
        scored.ImportanceScore = importanceScore;
        scored.RelevanceScore = relevanceScore;
        scored.TotalScore =
            safeWeights.Recency * recencyScore +
            safeWeights.Importance * importanceScore +
            safeWeights.Relevance * relevanceScore;
        results.push_back(std::move(scored));
    }

    std::sort(results.begin(), results.end(), [](const ScoredMemory& a, const ScoredMemory& b) {
        if (std::abs(a.TotalScore - b.TotalScore) > kEpsilon)
            return a.TotalScore > b.TotalScore;
        if (a.Entry.CreatedAtHours != b.Entry.CreatedAtHours)
            return a.Entry.CreatedAtHours > b.Entry.CreatedAtHours;
        return a.Entry.Id > b.Entry.Id;
    });

    return results;
}

std::vector<ScoredMemory> MemoryStream::RetrieveTopK(std::string_view query,
                                                     double nowHours,
                                                     std::size_t topK,
                                                     const RetrievalWeights& weights,
                                                     const std::vector<float>& queryEmbedding,
                                                     bool touchAccessTime)
{
    if (topK == 0)
        return {};

    std::vector<ScoredMemory> ranked = ScoreAll(query, nowHours, weights, queryEmbedding);
    if (ranked.size() > topK)
        ranked.resize(topK);

    if (touchAccessTime && std::isfinite(nowHours))
    {
        for (const ScoredMemory& item : ranked)
        {
            for (MemoryEntry& entry : m_Entries)
            {
                if (entry.Id == item.Entry.Id)
                {
                    entry.LastAccessedAtHours = std::max(entry.LastAccessedAtHours, nowHours);
                    break;
                }
            }
        }
    }

    return ranked;
}

const MemoryEntry* MemoryStream::FindById(std::uint64_t id) const
{
    for (const MemoryEntry& entry : m_Entries)
    {
        if (entry.Id == id)
            return &entry;
    }
    return nullptr;
}

void MemoryStream::ResetReflectionAccumulator(double nowHours)
{
    m_CumulativeImportanceSinceReflection = 0.0f;
    m_LastReflectionHours = std::isfinite(nowHours) ? nowHours : m_LastReflectionHours;
}

void MemoryStream::Clear()
{
    m_Entries.clear();
    m_NextId = 1;
    m_CumulativeImportanceSinceReflection = 0.0f;
    m_LastReflectionHours = 0.0;
}

LlmResponse LocalRuleLlmBackend::Complete(const LlmRequest& request)
{
    LlmResponse response;
    response.Succeeded = true;

    if (request.Intent == "reflect")
    {
        const std::string themes = ExtractTopKeywords(request.UserPrompt, 4);
        const std::string agent = request.AgentName.empty() ? "The agent" : request.AgentName;
        response.Text = agent + " realizes that recent events center on " + themes +
                        " and should adjust upcoming priorities accordingly.";
        return response;
    }

    if (request.Intent == "plan")
    {
        const std::string keywords = ExtractTopKeywords(request.UserPrompt, 3);
        response.Text = "Address priority task regarding " + keywords;
        return response;
    }

    const std::string incoming = ExtractAfterMarker(request.UserPrompt, "Incoming message:");
    const std::string lowerIncoming = ToLowerAscii(incoming);
    const std::string emotion = PickEmotionFromMessage(lowerIncoming);
    const std::string action = PickActionFromEmotion(emotion);
    const std::string topMemory = ExtractFirstMemorySnippet(request.UserPrompt);

    std::string reply;
    if (lowerIncoming.find("hello") != std::string::npos || lowerIncoming.find("greet") != std::string::npos ||
        lowerIncoming.find("hi ") != std::string::npos || lowerIncoming == "hi")
    {
        reply = "Good to see you.";
        if (!topMemory.empty())
            reply += " I was just thinking about: " + topMemory + ".";
        else
            reply += " Things have been quiet around here today.";
    }
    else if (!topMemory.empty())
    {
        reply = "Regarding \"" + incoming + "\" — I recall: " + topMemory + ".";
    }
    else if (!incoming.empty())
    {
        reply = "I heard you mention \"" + incoming + "\" and will keep that in mind.";
    }
    else
    {
        reply = "Everything seems orderly for now.";
    }

    response.Text = "[emotion: " + emotion + "] [action: " + action + "] " + reply;
    return response;
}

void ReflectionConfig::Sanitize()
{
    ImportanceThreshold = std::max(1.0f, SanitizeFinite(ImportanceThreshold, 20.0f));
    RecentWindowCount = std::max<std::size_t>(1, RecentWindowCount);
    ReflectionImportance = ClampImportance(ReflectionImportance);
    MaxSynthesizedInsights = std::clamp<std::size_t>(MaxSynthesizedInsights, 1, 5);
}

bool ReflectionEngine::ShouldReflect(const MemoryStream& stream, const ReflectionConfig& config) const
{
    ReflectionConfig safe = config;
    safe.Sanitize();
    return stream.Size() > 0 && stream.GetCumulativeImportanceSinceReflection() >= safe.ImportanceThreshold;
}

std::vector<MemoryEntry> ReflectionEngine::ReflectIfNeeded(MemoryStream& stream,
                                                           double nowHours,
                                                           ILlmBackend& backend,
                                                           const std::string& agentName,
                                                           const ReflectionConfig& config)
{
    if (!ShouldReflect(stream, config))
        return {};
    return ForceReflect(stream, nowHours, backend, agentName, config);
}

std::vector<MemoryEntry> ReflectionEngine::ForceReflect(MemoryStream& stream,
                                                        double nowHours,
                                                        ILlmBackend& backend,
                                                        const std::string& agentName,
                                                        const ReflectionConfig& config)
{
    ReflectionConfig safe = config;
    safe.Sanitize();

    const std::vector<MemoryEntry>& entries = stream.GetEntries();
    if (entries.empty())
        return {};

    std::vector<const MemoryEntry*> candidates;
    for (auto it = entries.rbegin(); it != entries.rend() && candidates.size() < safe.RecentWindowCount; ++it)
    {
        if (it->Kind == MemoryKind::Observation)
            candidates.push_back(&(*it));
    }
    if (candidates.empty())
    {
        for (auto it = entries.rbegin(); it != entries.rend() && candidates.size() < safe.RecentWindowCount; ++it)
            candidates.push_back(&(*it));
    }
    std::reverse(candidates.begin(), candidates.end());

    const std::size_t insightCount = std::min(safe.MaxSynthesizedInsights, candidates.size() >= 4 ? std::size_t{2} : std::size_t{1});
    const std::size_t chunkSize = (candidates.size() + insightCount - 1) / insightCount;

    std::vector<MemoryEntry> created;
    for (std::size_t group = 0; group < insightCount; ++group)
    {
        const std::size_t start = group * chunkSize;
        if (start >= candidates.size())
            break;
        const std::size_t end = std::min(candidates.size(), start + chunkSize);

        std::string prompt = "Synthesize one concise high-level insight from these memories:\n";
        std::vector<std::uint64_t> parentIds;
        parentIds.reserve(end - start);
        for (std::size_t i = start; i < end; ++i)
        {
            prompt += "- " + candidates[i]->Description + "\n";
            parentIds.push_back(candidates[i]->Id);
        }

        LlmRequest req;
        req.SystemPrompt = "You produce concise reflective insights for an autonomous character.";
        req.UserPrompt = std::move(prompt);
        req.MaxOutputTokens = 80;
        req.AgentName = agentName;
        req.Intent = "reflect";

        const LlmResponse resp = backend.Complete(req);
        if (!resp.Succeeded || resp.Text.empty())
            continue;

        const std::uint64_t id = stream.AddMemory(
            MemoryKind::Reflection,
            TrimAscii(resp.Text),
            nowHours,
            safe.ReflectionImportance,
            {},
            std::move(parentIds),
            "reflection");
        if (const MemoryEntry* saved = stream.FindById(id))
            created.push_back(*saved);
    }

    stream.ResetReflectionAccumulator(nowHours);
    return created;
}

void NpcPlanner::SetDailySchedule(std::vector<PlanBlock> blocks)
{
    m_Schedule = std::move(blocks);
    std::sort(m_Schedule.begin(), m_Schedule.end(), [](const PlanBlock& a, const PlanBlock& b) {
        return a.StartHour < b.StartHour;
    });
}

void NpcPlanner::GenerateDefaultDailyPlan(const std::string& personaName,
                                          const std::string& role,
                                          double dayStartHour,
                                          ILlmBackend& backend)
{
    (void)personaName;
    (void)backend;
    std::vector<PlanBlock> blocks = {
        {dayStartHour + 0.0, 1.0, "Open workspace and review " + role + " notes", "Workshop", 2, false, false},
        {dayStartHour + 1.0, 2.0, "Morning " + role + " duties", "Town Square", 3, false, false},
        {dayStartHour + 3.0, 1.0, "Midday meal and social check-in", "Commons", 1, false, false},
        {dayStartHour + 4.0, 2.0, "Focused afternoon craft and inventory", "Workshop", 3, false, false},
        {dayStartHour + 6.0, 1.0, "Evening walk and ledger review", "Promenade", 2, false, false},
    };
    SetDailySchedule(std::move(blocks));
}

void NpcPlanner::EnqueueReplan(std::string triggerReason,
                               double atHour,
                               int priority,
                               std::string replacementActivity,
                               std::string location,
                               double durationHours)
{
    ReplanRequest request;
    request.TriggerReason = std::move(triggerReason);
    request.AtHour = std::isfinite(atHour) ? atHour : 0.0;
    request.Priority = priority;
    request.ReplacementActivity = std::move(replacementActivity);
    request.Location = std::move(location);
    request.DurationHours = std::max(0.25, std::isfinite(durationHours) ? durationHours : 1.0);
    m_ReplanQueue.push_back(std::move(request));
}

std::size_t NpcPlanner::ProcessReplanQueue(double nowHours,
                                           MemoryStream* optionalMemory,
                                           ILlmBackend* optionalBackend,
                                           const std::string& agentName)
{
    if (m_ReplanQueue.empty())
        return 0;

    std::size_t applied = 0;
    std::vector<ReplanRequest> deferred;

    for (ReplanRequest& req : m_ReplanQueue)
    {
        if (req.AtHour > nowHours + 1e-6)
        {
            deferred.push_back(std::move(req));
            continue;
        }

        // Interrupt any overlapping lower-priority active block.
        for (PlanBlock& block : m_Schedule)
        {
            const double blockEnd = block.StartHour + block.DurationHours;
            const double reqEnd = req.AtHour + req.DurationHours;
            const bool overlaps = block.StartHour < reqEnd && req.AtHour < blockEnd;
            if (overlaps && !block.Completed && block.Priority <= req.Priority)
            {
                block.Interrupted = true;
            }
        }

        std::string activity = req.ReplacementActivity;
        if (activity.empty() && optionalBackend)
        {
            LlmRequest llmReq;
            llmReq.SystemPrompt = "Create a concise single-line schedule activity.";
            llmReq.UserPrompt = "Reason: " + req.TriggerReason;
            llmReq.MaxOutputTokens = 32;
            llmReq.AgentName = agentName;
            llmReq.Intent = "plan";
            const LlmResponse resp = optionalBackend->Complete(llmReq);
            if (resp.Succeeded && !resp.Text.empty())
                activity = TrimAscii(resp.Text);
        }
        if (activity.empty())
            activity = "Respond to: " + req.TriggerReason;

        PlanBlock replacement;
        replacement.StartHour = req.AtHour;
        replacement.DurationHours = req.DurationHours;
        replacement.Activity = activity;
        replacement.Location = req.Location.empty() ? "Town Square" : req.Location;
        replacement.Priority = req.Priority;
        replacement.Interrupted = false;
        replacement.Completed = false;
        m_Schedule.push_back(std::move(replacement));

        if (optionalMemory)
        {
            optionalMemory->AddMemory(
                MemoryKind::Plan,
                "Replanned to \"" + activity + "\" because: " + req.TriggerReason,
                nowHours,
                static_cast<float>(std::clamp(req.Priority, 1, 10)),
                {},
                {},
                "plan");
        }
        ++applied;
    }

    m_ReplanQueue = std::move(deferred);
    std::sort(m_Schedule.begin(), m_Schedule.end(), [](const PlanBlock& a, const PlanBlock& b) {
        if (std::abs(a.StartHour - b.StartHour) > 1e-6)
            return a.StartHour < b.StartHour;
        return a.Priority > b.Priority;
    });
    return applied;
}

void NpcPlanner::AdvanceClock(double nowHours)
{
    for (PlanBlock& block : m_Schedule)
    {
        if (!block.Interrupted && nowHours >= block.StartHour + block.DurationHours - 1e-6)
            block.Completed = true;
    }
}

const PlanBlock* NpcPlanner::GetActiveBlock(double nowHours) const
{
    const PlanBlock* best = nullptr;
    for (const PlanBlock& block : m_Schedule)
    {
        if (block.Interrupted || block.Completed)
            continue;
        const double blockEnd = block.StartHour + block.DurationHours;
        if (nowHours >= block.StartHour - 1e-6 && nowHours < blockEnd - 1e-6)
        {
            if (!best || block.Priority > best->Priority ||
                (block.Priority == best->Priority && block.StartHour >= best->StartHour))
            {
                best = &block;
            }
        }
    }
    return best;
}

void NpcPlanner::Clear()
{
    m_Schedule.clear();
    m_ReplanQueue.clear();
}

ParsedAgentReply ParseAgentReply(std::string_view rawResponse)
{
    ParsedAgentReply parsed;
    std::string cleaned;
    cleaned.reserve(rawResponse.size());

    std::size_t cursor = 0;
    while (cursor < rawResponse.size())
    {
        const std::size_t open = rawResponse.find('[', cursor);
        if (open == std::string_view::npos)
        {
            cleaned.append(rawResponse.substr(cursor));
            break;
        }
        const std::size_t close = rawResponse.find(']', open + 1);
        if (close == std::string_view::npos)
        {
            cleaned.append(rawResponse.substr(cursor));
            break;
        }

        cleaned.append(rawResponse.substr(cursor, open - cursor));
        const std::string_view tagContent = rawResponse.substr(open + 1, close - open - 1);
        const std::size_t colon = tagContent.find(':');
        if (colon != std::string_view::npos)
        {
            const std::string key = ToLowerAscii(TrimAscii(tagContent.substr(0, colon)));
            const std::string value = TrimAscii(tagContent.substr(colon + 1));
            if (key == "emotion")
                parsed.Emotion = value;
            else if (key == "action")
                parsed.Action = value;
        }
        cursor = close + 1;
    }

    parsed.DialogueText = TrimAscii(cleaned);
    if (parsed.Emotion.empty())
        parsed.Emotion = "neutral";
    return parsed;
}

std::string NpcConversationSession::BuildPrompt(const NpcAgent& agent,
                                                std::string_view partnerName,
                                                std::string_view incomingMessage,
                                                double nowHours,
                                                const ConversationConfig& config) const
{
    std::string header = "Character: " + agent.Persona.Name + " (" + agent.Persona.Role + ")\n";
    header += "Traits: " + agent.Persona.Traits + "\n";
    if (const PlanBlock* active = agent.Planner.GetActiveBlock(nowHours))
        header += "Current plan: " + active->Activity + " at " + active->Location + "\n";
    header += "Speaking with: " + std::string(partnerName);

    const std::string footer = "Incoming message: " + std::string(incomingMessage);

    std::vector<std::string> memoryLines;
    const std::vector<ScoredMemory> retrieved =
        agent.Memories.ScoreAll(incomingMessage, nowHours, config.Weights);
    const std::size_t memoryLimit = std::min(config.RetrievalTopK, retrieved.size());
    memoryLines.reserve(memoryLimit);
    for (std::size_t i = 0; i < memoryLimit; ++i)
    {
        memoryLines.push_back(retrieved[i].Entry.Description);
    }

    std::vector<std::string> turnLines;
    const std::size_t turnStart =
        m_Transcript.size() > config.MaxRecentTurns ? (m_Transcript.size() - config.MaxRecentTurns) : 0;
    for (std::size_t i = turnStart; i < m_Transcript.size(); ++i)
    {
        turnLines.push_back(m_Transcript[i].Speaker + ": " + m_Transcript[i].Text);
    }

    std::string prompt = AssemblePrompt(header, memoryLines, turnLines, footer);
    if (config.MaxPromptTokens == 0)
        return prompt;

    // Trim oldest turns first to preserve recent context, then drop lowest-ranked memories.
    while (EstimateTokenCount(prompt) > config.MaxPromptTokens && !turnLines.empty())
    {
        turnLines.erase(turnLines.begin());
        prompt = AssemblePrompt(header, memoryLines, turnLines, footer);
    }
    while (EstimateTokenCount(prompt) > config.MaxPromptTokens && !memoryLines.empty())
    {
        memoryLines.pop_back();
        prompt = AssemblePrompt(header, memoryLines, turnLines, footer);
    }

    return prompt;
}

DialogueTurn NpcConversationSession::SendMessage(NpcAgent& agent,
                                                 const std::string& partnerName,
                                                 const std::string& message,
                                                 double nowHours,
                                                 ILlmBackend& backend,
                                                 const ConversationConfig& config)
{
    const std::string prompt = BuildPrompt(agent, partnerName, message, nowHours, config);

    // Touch top-K retrieved memories so active topics stay fresh.
    (void)agent.Memories.RetrieveTopK(message, nowHours, config.RetrievalTopK, config.Weights, {}, true);

    DialogueTurn incomingTurn;
    incomingTurn.Speaker = partnerName;
    incomingTurn.Text = message;
    incomingTurn.Emotion = "neutral";
    incomingTurn.TimestampHours = nowHours;
    m_Transcript.push_back(incomingTurn);

    agent.Memories.AddMemory(
        MemoryKind::Observation,
        partnerName + " said: " + message,
        nowHours,
        config.ObservationImportance,
        {},
        {},
        partnerName);

    LlmRequest request;
    request.SystemPrompt = "Stay in character as " + agent.Persona.Name +
                           ". Optionally prefix reply with [emotion: word] [action: phrase].";
    request.UserPrompt = prompt;
    request.MaxOutputTokens = 128;
    request.AgentName = agent.Persona.Name;
    request.Intent = "dialogue";

    const LlmResponse response = backend.Complete(request);
    const ParsedAgentReply parsed = ParseAgentReply(
        response.Succeeded ? response.Text : std::string("I need a moment to think."));

    agent.CurrentEmotion = parsed.Emotion;

    DialogueTurn replyTurn;
    replyTurn.Speaker = agent.Persona.Name;
    replyTurn.Text = parsed.DialogueText;
    replyTurn.Emotion = parsed.Emotion;
    replyTurn.Action = parsed.Action;
    replyTurn.TimestampHours = nowHours;
    m_Transcript.push_back(replyTurn);

    agent.Memories.AddMemory(
        MemoryKind::Observation,
        "Replied to " + partnerName + ": " + parsed.DialogueText,
        nowHours,
        std::max(1.0f, config.ObservationImportance - 1.0f),
        {},
        {},
        agent.Persona.Name);

    return replyTurn;
}

void NpcSimulation::AddAgent(NpcAgent agent)
{
    const std::string key = agent.Persona.Id;
    if (key.empty())
        return;
    m_Agents.InsertOrAssign(key, std::move(agent));
}

NpcAgent* NpcSimulation::FindAgent(const std::string& id)
{
    return m_Agents.Find(id);
}

const NpcAgent* NpcSimulation::FindAgent(const std::string& id) const
{
    return m_Agents.Find(id);
}

std::vector<std::string> NpcSimulation::GetAgentIds() const
{
    std::vector<std::string> ids;
    ids.reserve(m_Agents.Size());
    m_Agents.ForEach([&ids](const std::string& key, const NpcAgent& agent) {
        (void)agent;
        ids.push_back(key);
    });
    return ids;
}

void NpcSimulation::SeedDefaultTownScenario()
{
    Clear();
    m_CurrentHour = 9.0;
    LocalRuleLlmBackend backend;

    {
        NpcAgent elena;
        elena.Persona = {
            "elena",
            "Elena",
            "Apothecary",
            "observant, warm, methodical",
            "Botanical Shop",
            Mathematics::Vector3{0.0f, 0.0f, 0.0f}
        };
        elena.Memories.AddMemory(MemoryKind::Observation, "Fresh chamomile arrived from the hillside greenhouse.", 7.5, 6.0f, {}, {}, "supply");
        elena.Memories.AddMemory(MemoryKind::Observation, "Rowan requested willow tonic for his sore wrist after repairing the tower clock.", 8.2, 7.0f, {}, {}, "rowan");
        elena.Memories.AddMemory(MemoryKind::Observation, "A coastal fog warning was posted on the square notice board.", 8.6, 5.0f, {}, {}, "weather");
        elena.Planner.GenerateDefaultDailyPlan(elena.Persona.Name, "botanical blending", 8.0, backend);
        elena.CurrentEmotion = "calm";
        AddAgent(std::move(elena));
    }

    {
        NpcAgent rowan;
        rowan.Persona = {
            "rowan",
            "Rowan",
            "Clockmaker",
            "precise, curious, dry-humored",
            "Tower Workshop",
            Mathematics::Vector3{6.0f, 0.0f, 2.0f}
        };
        rowan.Memories.AddMemory(MemoryKind::Observation, "The brass escapement wheel in the town clock runs two seconds slow each morning.", 7.8, 8.0f, {}, {}, "clock");
        rowan.Memories.AddMemory(MemoryKind::Observation, "Elena offered to blend a calming tonic after yesterday's late shift.", 8.4, 5.0f, {}, {}, "elena");
        rowan.Planner.GenerateDefaultDailyPlan(rowan.Persona.Name, "clock calibration", 8.0, backend);
        rowan.CurrentEmotion = "focused";
        AddAgent(std::move(rowan));
    }

    {
        NpcAgent mara;
        mara.Persona = {
            "mara",
            "Mara",
            "Harbor Cartographer",
            "adventurous, analytical, brisk",
            "Chart House",
            Mathematics::Vector3{12.0f, 0.0f, -4.0f}
        };
        mara.Memories.AddMemory(MemoryKind::Observation, "Low tide revealed an uncharted sandbar east of the breakwater.", 7.0, 9.0f, {}, {}, "harbor");
        mara.Memories.AddMemory(MemoryKind::Observation, "Need clean parchment ink before noon to finish the harbor depth chart.", 8.5, 6.0f, {}, {}, "supply");
        mara.Planner.GenerateDefaultDailyPlan(mara.Persona.Name, "coastal surveying", 8.0, backend);
        mara.CurrentEmotion = "curious";
        AddAgent(std::move(mara));
    }

    AppendEvent({m_CurrentHour, "sim", "all", "observation", "Seeded town scenario with Elena, Rowan, and Mara."});
}

void NpcSimulation::BroadcastObservation(const std::string& description,
                                         float importance,
                                         const Mathematics::Vector3& origin,
                                         float radiusMeters,
                                         const std::string& tag)
{
    const float radiusSq = std::max(0.0f, radiusMeters) * std::max(0.0f, radiusMeters);
    for (auto& [id, agent] : m_Agents)
    {
        const Mathematics::Vector3 delta = agent.Persona.Position - origin;
        if (delta.LengthSquared() <= radiusSq)
        {
            agent.Memories.AddMemory(MemoryKind::Observation, description, m_CurrentHour, importance, {}, {}, tag);
            AppendEvent({m_CurrentHour, "world", id, "observation", description});
        }
    }
}

std::size_t NpcSimulation::Step(double deltaHours,
                                ILlmBackend& backend,
                                const ReflectionConfig& reflectionConfig)
{
    const double safeDelta = std::max(0.0, std::isfinite(deltaHours) ? deltaHours : 0.0);
    m_CurrentHour += safeDelta;

    std::size_t actionsTaken = 0;
    for (auto& [id, agent] : m_Agents)
    {
        agent.Planner.AdvanceClock(m_CurrentHour);
        const std::size_t replanned =
            agent.Planner.ProcessReplanQueue(m_CurrentHour, &agent.Memories, &backend, agent.Persona.Name);
        if (replanned > 0)
        {
            actionsTaken += replanned;
            AppendEvent({m_CurrentHour, id, id, "replan",
                         agent.Persona.Name + " updated schedule (" + std::to_string(replanned) + " block)."});
        }

        const std::vector<MemoryEntry> reflections =
            m_ReflectionEngine.ReflectIfNeeded(agent.Memories, m_CurrentHour, backend, agent.Persona.Name, reflectionConfig);
        if (!reflections.empty())
        {
            actionsTaken += reflections.size();
            AppendEvent({m_CurrentHour, id, id, "reflection", reflections.front().Description});
        }
    }

    return actionsTaken;
}

void NpcSimulation::AppendEvent(SocialEvent event)
{
    constexpr std::size_t kMaxLogEntries = 64;
    m_EventLog.push_back(std::move(event));
    if (m_EventLog.size() > kMaxLogEntries)
        m_EventLog.erase(m_EventLog.begin());
}

std::string NpcSimulation::FormatClock() const
{
    const double clamped = std::max(0.0, std::isfinite(m_CurrentHour) ? m_CurrentHour : 0.0);
    const int totalMinutes = static_cast<int>(std::llround(clamped * 60.0));
    const int day = (totalMinutes / (24 * 60)) + 1;
    const int minutesInDay = totalMinutes % (24 * 60);
    const int hour = minutesInDay / 60;
    const int minute = minutesInDay % 60;
    return "Day " + std::to_string(day) + " - " + TwoDigits(hour) + ":" + TwoDigits(minute);
}

void NpcSimulation::Clear()
{
    m_Agents.Clear();
    m_EventLog.clear();
    m_CurrentHour = 9.0;
}

} // namespace GameEngine::LlmNpcs
