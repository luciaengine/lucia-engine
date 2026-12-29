#include "LlmNpcSystem.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "LlmNpcComponent.h"
#include "Platform/HttpClient.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::LlmNpcs
{
namespace
{

constexpr double kDefaultHoursPerSecond = 0.05;

struct EntityKey
{
    std::uint64_t WorldId = 0;
    std::uint64_t EntityBits = 0;

    bool operator==(const EntityKey& other) const = default;
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& k) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
        h = Hashing::HashCombine(h, k.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct EntityNpcState
{
    NpcAgent Agent;
    NpcConversationSession Session;
    ReflectionConfig ReflectionCfg;
    ConversationConfig ConversationCfg;
    double CurrentHour = 9.0;
    std::size_t ReflectionCount = 0;
    bool Initialized = false;
};

struct EndpointConfig
{
    std::string Url;
    std::string ApiKey;
    std::string Model = "gpt-4o-mini";
};

struct RuntimeStore
{
    std::mutex Mutex;
    EndpointConfig Endpoint;
    LlmNpcSystem::PromptCallback Callback;
    double HoursPerSecond = kDefaultHoursPerSecond;
    std::unordered_map<EntityKey, EntityNpcState, EntityKeyHash> Entities;
};

RuntimeStore& GetStore()
{
    static RuntimeStore s_Store;
    return s_Store;
}

std::string EscapeJsonString(std::string_view input)
{
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input)
    {
        switch (ch)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
                out += buf;
            }
            else
            {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

std::string BuildChatCompletionPayload(const std::string& model, const LlmRequest& request)
{
    std::string body = "{\"model\":\"" + EscapeJsonString(model) +
                       "\",\"max_tokens\":" + std::to_string(std::max<std::size_t>(16u, request.MaxOutputTokens)) +
                       ",\"messages\":[{\"role\":\"system\",\"content\":\"" +
                       EscapeJsonString(request.SystemPrompt) +
                       "\"},{\"role\":\"user\",\"content\":\"" +
                       EscapeJsonString(request.UserPrompt) +
                       "\"}]}";
    return body;
}

bool ExtractFirstChoiceContent(std::string_view body, std::string& outContent)
{
    const std::size_t choicesPos = body.find("\"choices\"");
    if (choicesPos == std::string_view::npos)
        return false;
    const std::size_t messagePos = body.find("\"message\"", choicesPos);
    if (messagePos == std::string_view::npos)
        return false;
    const std::size_t contentKeyPos = body.find("\"content\"", messagePos);
    if (contentKeyPos == std::string_view::npos)
        return false;
    const std::size_t colonPos = body.find(':', contentKeyPos + 9);
    if (colonPos == std::string_view::npos)
        return false;

    std::size_t i = colonPos + 1;
    while (i < body.size() && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' || body[i] == '\n'))
        ++i;
    if (i >= body.size() || body[i] != '"')
        return false;
    ++i;

    std::string decoded;
    while (i < body.size())
    {
        const char ch = body[i++];
        if (ch == '"')
        {
            outContent = std::move(decoded);
            return !outContent.empty();
        }
        if (ch == '\\')
        {
            if (i >= body.size())
                return false;
            const char esc = body[i++];
            switch (esc)
            {
            case '"': decoded.push_back('"'); break;
            case '\\': decoded.push_back('\\'); break;
            case '/': decoded.push_back('/'); break;
            case 'b': decoded.push_back('\b'); break;
            case 'f': decoded.push_back('\f'); break;
            case 'n': decoded.push_back('\n'); break;
            case 'r': decoded.push_back('\r'); break;
            case 't': decoded.push_back('\t'); break;
            case 'u':
                if (i + 4 > body.size())
                    return false;
                i += 4;
                decoded.push_back('?');
                break;
            default:
                decoded.push_back(esc);
                break;
            }
        }
        else
        {
            decoded.push_back(ch);
        }
    }
    return false;
}

class PrecomputedResponseBackend final : public ILlmBackend
{
public:
    explicit PrecomputedResponseBackend(LlmResponse response)
        : m_Response(std::move(response))
    {
    }

    const char* GetBackendName() const override { return "PrecomputedResponseBackend"; }
    LlmResponse Complete(const LlmRequest& /*request*/) override { return m_Response; }

private:
    LlmResponse m_Response;
};

void InitializeFromComponent(EntityNpcState& state, const Components::LlmNpc& comp)
{
    state.Agent.Persona.Id = std::string(ReadFixedString(comp.NpcId, sizeof(comp.NpcId)));
    state.Agent.Persona.Name = std::string(ReadFixedString(comp.Name, sizeof(comp.Name)));
    state.Agent.Persona.Role = std::string(ReadFixedString(comp.Role, sizeof(comp.Role)));
    state.Agent.Persona.Traits = std::string(ReadFixedString(comp.Traits, sizeof(comp.Traits)));
    state.Agent.Persona.HomeLocation = std::string(ReadFixedString(comp.HomeLocation, sizeof(comp.HomeLocation)));
    state.Agent.CurrentEmotion = std::string(ReadFixedString(comp.InitialEmotion, sizeof(comp.InitialEmotion)));

    state.CurrentHour = (std::isfinite(comp.DayStartHour) && comp.DayStartHour >= 0.0f)
        ? static_cast<double>(comp.DayStartHour)
        : 9.0;

    state.ReflectionCfg.ImportanceThreshold = comp.ReflectionThreshold;
    state.ReflectionCfg.RecentWindowCount = static_cast<std::size_t>(std::max<std::int32_t>(1, comp.ReflectionWindowCount));
    state.ReflectionCfg.ReflectionImportance = comp.ReflectionImportance;
    state.ReflectionCfg.MaxSynthesizedInsights = static_cast<std::size_t>(std::max<std::int32_t>(1, comp.MaxSynthesizedInsights));
    state.ReflectionCfg.Sanitize();

    state.ConversationCfg.MaxPromptTokens = static_cast<std::size_t>(std::max<std::int32_t>(32, comp.MaxPromptTokens));
    state.ConversationCfg.RetrievalTopK = static_cast<std::size_t>(std::max<std::int32_t>(1, comp.RetrievalTopK));
    state.ConversationCfg.MaxRecentTurns = static_cast<std::size_t>(std::max<std::int32_t>(1, comp.MaxRecentTurns));
    state.ConversationCfg.ObservationImportance = comp.ObservationImportance;
    state.ConversationCfg.Weights.Recency = comp.RecencyWeight;
    state.ConversationCfg.Weights.Importance = comp.ImportanceWeight;
    state.ConversationCfg.Weights.Relevance = comp.RelevanceWeight;
    state.ConversationCfg.Weights.RecencyDecayRate = comp.RecencyDecayRate;
    state.ConversationCfg.Weights.Sanitize();

    if (comp.AutoGenerateDailyPlan)
    {
        LocalRuleLlmBackend offlineBackend;
        state.Agent.Planner.GenerateDefaultDailyPlan(
            state.Agent.Persona.Name,
            state.Agent.Persona.Role,
            state.CurrentHour,
            offlineBackend);
    }

    state.Initialized = true;
}

} // namespace

OpenAiCompatibleLlmBackend::OpenAiCompatibleLlmBackend(std::string endpointUrl,
                                                       std::string apiKey,
                                                       std::string model,
                                                       std::uint32_t timeoutMs)
    : m_EndpointUrl(std::move(endpointUrl))
    , m_ApiKey(std::move(apiKey))
    , m_Model(model.empty() ? "gpt-4o-mini" : std::move(model))
    , m_TimeoutMs(timeoutMs == 0u ? 5000u : timeoutMs)
{
}

LlmResponse OpenAiCompatibleLlmBackend::Complete(const LlmRequest& request)
{
    if (m_EndpointUrl.empty() || !HttpClient::IsAvailable())
        return m_Fallback.Complete(request);

    std::unordered_map<std::string, std::string> headers;
    if (!m_ApiKey.empty())
        headers.emplace("Authorization", "Bearer " + m_ApiKey);

    HttpClient::PostOptions options;
    options.Timeout = std::chrono::milliseconds(m_TimeoutMs);
    options.MaxResponseBytes = size_t{512} * 1024;

    const std::string body = BuildChatCompletionPayload(m_Model, request);
    const HttpClient::HttpResponse response = HttpClient::PostJson(m_EndpointUrl, headers, body, options);
    if (!response.success || response.statusCode < 200 || response.statusCode >= 300)
        return m_Fallback.Complete(request);

    std::string content;
    if (!ExtractFirstChoiceContent(response.body, content))
        return m_Fallback.Complete(request);

    return {std::move(content), true};
}

bool LlmNpcSystem::HasScheduledWork(ECS::World& world)
{
    return world.Query<ECS::Read<Components::LlmNpc>>().Count() != 0u;
}

void LlmNpcSystem::Update(ECS::World& world, float32 deltaTime)
{
    bool hasAny = false;
    world.Query<ECS::Read<Components::LlmNpc>>().Each(
        [&](ECS::EntityHandle, const Components::LlmNpc&) { hasAny = true; });
    if (!hasAny)
        return;

    const std::uint64_t worldId = world.GetWorldId();
    const double safeDt = (std::isfinite(deltaTime) && deltaTime > 0.0f)
        ? static_cast<double>(deltaTime)
        : 0.0;

    LocalRuleLlmBackend offlineBackend;
    ReflectionEngine reflectionEngine;
    auto& store = GetStore();

    world.Query<ECS::Read<Components::LlmNpc>>().Each(
        [&](ECS::EntityHandle entity, const Components::LlmNpc& comp)
        {
            std::lock_guard<std::mutex> lock(store.Mutex);
            EntityNpcState& state = store.Entities[EntityKey{worldId, entity.Bits()}];
            if (!state.Initialized)
                InitializeFromComponent(state, comp);

            state.CurrentHour += safeDt * store.HoursPerSecond;
            state.Agent.Planner.AdvanceClock(state.CurrentHour);
            (void)state.Agent.Planner.ProcessReplanQueue(
                state.CurrentHour, &state.Agent.Memories, &offlineBackend, state.Agent.Persona.Name);

            const std::vector<MemoryEntry> reflections = reflectionEngine.ReflectIfNeeded(
                state.Agent.Memories,
                state.CurrentHour,
                offlineBackend,
                state.Agent.Persona.Name,
                state.ReflectionCfg);
            state.ReflectionCount += reflections.size();
        });
}

void LlmNpcSystem::SetEndpointUrl(std::string endpointUrl, std::string apiKey, std::string model)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Endpoint.Url = std::move(endpointUrl);
    store.Endpoint.ApiKey = std::move(apiKey);
    store.Endpoint.Model = model.empty() ? "gpt-4o-mini" : std::move(model);
}

std::string LlmNpcSystem::GetEndpointUrl()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    return store.Endpoint.Url;
}

void LlmNpcSystem::SetPromptCallback(PromptCallback callback)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Callback = std::move(callback);
}

void LlmNpcSystem::SetTimeScaleHoursPerSecond(double hoursPerSecond)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.HoursPerSecond = (std::isfinite(hoursPerSecond) && hoursPerSecond >= 0.0)
        ? hoursPerSecond
        : kDefaultHoursPerSecond;
}

void LlmNpcSystem::EnsureInitialized(const ECS::World& world,
                                     ECS::EntityHandle entity,
                                     const Components::LlmNpc& comp)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityNpcState& state = store.Entities[EntityKey{world.GetWorldId(), entity.Bits()}];
    if (!state.Initialized)
        InitializeFromComponent(state, comp);
}

std::uint64_t LlmNpcSystem::AddObservation(std::uint64_t worldId,
                                           std::uint64_t entityBits,
                                           std::string description,
                                           float importance,
                                           std::string tag)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityNpcState& state = store.Entities[EntityKey{worldId, entityBits}];
    return state.Agent.Memories.AddMemory(
        MemoryKind::Observation,
        std::move(description),
        state.CurrentHour,
        importance,
        {},
        {},
        std::move(tag));
}

DialogueTurn LlmNpcSystem::SendPrompt(std::uint64_t worldId,
                                      std::uint64_t entityBits,
                                      const std::string& partnerName,
                                      const std::string& message)
{
    EndpointConfig endpointCopy;
    PromptCallback callbackCopy;
    LlmRequest request;
    double nowHours = 0.0;

    {
        auto& store = GetStore();
        std::lock_guard<std::mutex> lock(store.Mutex);
        const auto it = store.Entities.find(EntityKey{worldId, entityBits});
        if (it == store.Entities.end())
            return {};
        endpointCopy = store.Endpoint;
        callbackCopy = store.Callback;
        nowHours = it->second.CurrentHour;
        request.SystemPrompt = "Respond in character as " + it->second.Agent.Persona.Name +
                               ". Optionally prefix with [emotion: ...] [action: ...].";
        request.UserPrompt = it->second.Session.BuildPrompt(
            it->second.Agent, partnerName, message, nowHours, it->second.ConversationCfg);
        request.AgentName = it->second.Agent.Persona.Name;
        request.Intent = "conversation";
    }

    // Perform callback or HTTP call outside the store lock so Update() never blocks.
    LlmResponse response;
    bool handled = false;
    if (callbackCopy)
    {
        LlmResponse cbResponse = callbackCopy(request);
        if (cbResponse.Succeeded && !cbResponse.Text.empty())
        {
            response = std::move(cbResponse);
            handled = true;
        }
    }
    if (!handled)
    {
        OpenAiCompatibleLlmBackend backend(endpointCopy.Url, endpointCopy.ApiKey, endpointCopy.Model);
        response = backend.Complete(request);
    }

    PrecomputedResponseBackend precomputed(std::move(response));
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return {};
    return it->second.Session.SendMessage(
        it->second.Agent, partnerName, message, it->second.CurrentHour, precomputed, it->second.ConversationCfg);
}

double LlmNpcSystem::GetCurrentHour(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    return it != store.Entities.end() ? it->second.CurrentHour : 0.0;
}

std::string LlmNpcSystem::GetActiveActivity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return {};
    const PlanBlock* block = it->second.Agent.Planner.GetActiveBlock(it->second.CurrentHour);
    return block ? block->Activity : std::string{};
}

std::size_t LlmNpcSystem::GetMemoryCount(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    return it != store.Entities.end() ? it->second.Agent.Memories.Size() : 0u;
}

std::size_t LlmNpcSystem::GetReflectionCount(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    return it != store.Entities.end() ? it->second.ReflectionCount : 0u;
}

void LlmNpcSystem::ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.erase(EntityKey{worldId, entityBits});
}

void LlmNpcSystem::ReleaseAll()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.clear();
    store.Callback = nullptr;
}

std::uint64_t LlmNpcSystem::AddObservation(const ECS::World& world,
                                           ECS::EntityHandle entity,
                                           std::string description,
                                           float importance,
                                           std::string tag)
{
    return AddObservation(world.GetWorldId(), entity.Bits(), std::move(description), importance, std::move(tag));
}

DialogueTurn LlmNpcSystem::SendPrompt(const ECS::World& world,
                                      ECS::EntityHandle entity,
                                      const std::string& partnerName,
                                      const std::string& message)
{
    return SendPrompt(world.GetWorldId(), entity.Bits(), partnerName, message);
}

double LlmNpcSystem::GetCurrentHour(const ECS::World& world, ECS::EntityHandle entity)
{
    return GetCurrentHour(world.GetWorldId(), entity.Bits());
}

std::string LlmNpcSystem::GetActiveActivity(const ECS::World& world, ECS::EntityHandle entity)
{
    return GetActiveActivity(world.GetWorldId(), entity.Bits());
}

std::size_t LlmNpcSystem::GetMemoryCount(const ECS::World& world, ECS::EntityHandle entity)
{
    return GetMemoryCount(world.GetWorldId(), entity.Bits());
}

std::size_t LlmNpcSystem::GetReflectionCount(const ECS::World& world, ECS::EntityHandle entity)
{
    return GetReflectionCount(world.GetWorldId(), entity.Bits());
}

void LlmNpcSystem::ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity)
{
    ReleaseEntity(world.GetWorldId(), entity.Bits());
}

} // namespace GameEngine::LlmNpcs
