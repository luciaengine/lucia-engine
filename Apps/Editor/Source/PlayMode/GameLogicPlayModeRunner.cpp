#include "PlayMode/GameLogicPlayModeRunner.h"

#include "Assets/AssetManager.h"
#include "Components/GameLogicGraphRef.h"
#include "Components/Name.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECS.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Graph/GameLogicRuntime.h"
#include "Graph/GraphAsset.h"
#include "Input/InputScriptApi.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Logger/Logger.h"
#include "Rendering/GameCameraScriptApi.h"
#include "Types/StringUtils.h"

#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{

namespace
{

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

std::string NormalizePathKey(const std::filesystem::path& path)
{
    if (path.empty())
        return {};
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(path, ec);
    return (ec ? path.lexically_normal() : canonical).generic_string();
}

std::uint64_t PackEntityKey(ECS::EntityHandle entity)
{
    return entity.Bits();
}

ECS::EntityHandle UnpackEntityKey(std::uint64_t key)
{
    return ECS::EntityHandle::FromBits(key);
}

bool ParseBoolString(std::string_view text, bool fallback)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    if (trimmed.empty())
        return fallback;
    if (EqualsIgnoreCase(trimmed, "true") || trimmed == "1" || EqualsIgnoreCase(trimmed, "yes") ||
        EqualsIgnoreCase(trimmed, "on"))
        return true;
    if (EqualsIgnoreCase(trimmed, "false") || trimmed == "0" || EqualsIgnoreCase(trimmed, "no") ||
        EqualsIgnoreCase(trimmed, "off"))
        return false;
    return fallback;
}

float ParseFloatString(std::string_view text, float fallback)
{
    const std::string trimmed = TrimWhitespace(std::string(text));
    if (trimmed.empty())
        return fallback;
    char* end = nullptr;
    const float value = std::strtof(trimmed.c_str(), &end);
    return (end && *end == '\0') ? value : fallback;
}

Input::KeyCode ResolveKeyCode(std::string_view keyName)
{
    const std::string upper = ToUpperAscii(TrimWhitespace(std::string(keyName)));
    if (upper.size() == 1)
    {
        const char ch = upper[0];
        if (ch >= '0' && ch <= '9')
            return static_cast<Input::KeyCode>(Input::kKeyCode_0 + (ch - '0'));
        if (ch >= 'A' && ch <= 'Z')
            return static_cast<Input::KeyCode>(Input::kKeyCode_A + (ch - 'A'));
    }
    if (upper == "SPACE")
        return static_cast<Input::KeyCode>(Input::Key::Space);
    if (upper == "ESCAPE" || upper == "ESC")
        return static_cast<Input::KeyCode>(Input::Key::Escape);
    if (upper == "ENTER" || upper == "RETURN")
        return static_cast<Input::KeyCode>(Input::Key::Enter);
    if (upper == "TAB")
        return static_cast<Input::KeyCode>(Input::Key::Tab);
    if (upper == "LEFT")
        return static_cast<Input::KeyCode>(Input::kKeyCode_Left);
    if (upper == "RIGHT")
        return static_cast<Input::KeyCode>(Input::kKeyCode_Right);
    if (upper == "UP")
        return static_cast<Input::KeyCode>(Input::kKeyCode_Up);
    if (upper == "DOWN")
        return static_cast<Input::KeyCode>(Input::kKeyCode_Down);
    if (upper == "SHIFT" || upper == "LEFTSHIFT")
        return static_cast<Input::KeyCode>(Input::kKeyCode_LeftShift);
    if (upper == "RIGHTSHIFT")
        return static_cast<Input::KeyCode>(Input::kKeyCode_RightShift);
    return static_cast<Input::KeyCode>(0);
}

class WorldGameLogicContext final : public GameLogicRuntimeContext
{
public:
    WorldGameLogicContext(ECS::World& world,
                          ECS::EntityHandle selfEntity,
                          std::unordered_map<std::string, std::string>& variables,
                          float elapsedSeconds,
                          float deltaSeconds)
        : m_World(world),
          m_Self(selfEntity),
          m_Variables(variables),
          m_ElapsedSeconds(elapsedSeconds),
          m_DeltaSeconds(deltaSeconds)
    {
    }

    GameLogicEntityId Self() const override
    {
        return PackEntityKey(m_Self);
    }

    bool GetBoolVariable(std::string_view name, bool fallback = false) override
    {
        const auto it = m_Variables.find(std::string(name));
        return it == m_Variables.end() ? fallback : ParseBoolString(it->second, fallback);
    }

    float GetFloatVariable(std::string_view name, float fallback = 0.0f) override
    {
        const auto it = m_Variables.find(std::string(name));
        return it == m_Variables.end() ? fallback : ParseFloatString(it->second, fallback);
    }

    std::string GetStringVariable(std::string_view name, std::string_view fallback = {}) override
    {
        const auto it = m_Variables.find(std::string(name));
        return it == m_Variables.end() ? std::string(fallback) : it->second;
    }

    void SetVariable(std::string_view name, std::string_view value) override
    {
        m_Variables[std::string(name)] = std::string(value);
    }

    float GetTime() override { return m_ElapsedSeconds; }
    float GetDeltaTime() override { return m_DeltaSeconds; }

    GameLogicEntityId FindEntityByName(std::string_view name) override
    {
        if (name.empty())
            return 0;
        if (name == "self")
            return Self();
        GameLogicEntityId found = 0;
        m_World.Query<ECS::Read<Components::Name>>().Each(
            [&](ECS::EntityHandle entity, const Components::Name& comp) {
                if (found == 0 && comp.View() == name)
                    found = PackEntityKey(entity);
            });
        return found;
    }

    GameLogicVec3 GetPosition(GameLogicEntityId entity) override
    {
        const ECS::EntityHandle handle = UnpackEntityKey(entity);
        if (!handle.IsValid())
            return {};
        const auto* transform = m_World.GetComponent<Components::Transform>(handle);
        if (!transform)
            return {};
        const auto pos = transform->GetPosition();
        return {static_cast<float>(pos.X), static_cast<float>(pos.Y), static_cast<float>(pos.Z)};
    }

    void SetPosition(GameLogicEntityId entity, GameLogicVec3 position) override
    {
        const ECS::EntityHandle handle = UnpackEntityKey(entity);
        if (!handle.IsValid())
            return;
        if (auto* transform = m_World.GetComponentForWrite<Components::Transform>(handle))
        {
            transform->Position = Mathematics::WorldPosition{
                static_cast<double>(position.X),
                static_cast<double>(position.Y),
                static_cast<double>(position.Z),
            };
        }
    }

    void Translate(GameLogicEntityId entity, GameLogicVec3 delta) override
    {
        const GameLogicVec3 current = GetPosition(entity);
        SetPosition(entity, {current.X + delta.X, current.Y + delta.Y, current.Z + delta.Z});
    }

    void Rotate(GameLogicEntityId entity, GameLogicVec3 euler) override
    {
        const ECS::EntityHandle handle = UnpackEntityKey(entity);
        if (!handle.IsValid())
            return;
        if (auto* transform = m_World.GetComponentForWrite<Components::Transform>(handle))
        {
            const Mathematics::Quaternion rx =
                Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), euler.X * kDegToRad);
            const Mathematics::Quaternion ry =
                Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), euler.Y * kDegToRad);
            const Mathematics::Quaternion rz =
                Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 0.0f, 1.0f), euler.Z * kDegToRad);
            const Mathematics::Quaternion delta = ry * rx * rz;
            *transform = Components::Transform::FromTRS(
                transform->Position, delta * transform->GetRotation(), transform->GetScale());
        }
    }

    void SetEntityEnabled(GameLogicEntityId entity, bool enabled) override
    {
        const ECS::EntityHandle handle = UnpackEntityKey(entity);
        if (!handle.IsValid())
            return;
        if (auto* sprite = m_World.GetComponentForWrite<Components::Sprite2D>(handle))
            sprite->Visible = enabled;
    }

    GameLogicPointerState GetPointerWorldPos(std::string_view planeAxis, float planeOffset) override
    {
        GameLogicPointerState state{};
        Input::InputSystem* input = EngineCore::GetInstance().GetRuntimeInput();
        if (!input)
            return state;

        const bool inWindow = input->IsPointerInWindow();
        if (!inWindow)
            return state;

        Rendering::Script::WorldRay ray{};
        if (Rendering::Script::ScreenPointToRay(m_World, input->GetMousePosition(), ray))
        {
            if (EqualsIgnoreCase(planeAxis, "XZ"))
            {
                if (std::abs(ray.direction.y) > 1e-6f)
                {
                    const double t = (static_cast<double>(planeOffset) - ray.origin.Y) /
                                     static_cast<double>(ray.direction.y);
                    state.WorldPosition = {
                        static_cast<float>(ray.origin.X + ray.direction.x * t),
                        planeOffset,
                        static_cast<float>(ray.origin.Z + ray.direction.z * t),
                    };
                    state.Valid = true;
                }
            }
            else
            {
                if (std::abs(ray.direction.z) > 1e-6f)
                {
                    const double t = (static_cast<double>(planeOffset) - ray.origin.Z) /
                                     static_cast<double>(ray.direction.z);
                    state.WorldPosition = {
                        static_cast<float>(ray.origin.X + ray.direction.x * t),
                        static_cast<float>(ray.origin.Y + ray.direction.y * t),
                        planeOffset,
                    };
                    state.Valid = true;
                }
            }
        }

        if (state.Valid)
        {
            state.LeftClick = input->WasMouseButtonPressed(static_cast<Input::MouseCode>(Input::MouseButton::Left));
            state.RightClick = input->WasMouseButtonPressed(static_cast<Input::MouseCode>(Input::MouseButton::Right));
            state.LeftDown = input->IsMouseButtonDown(static_cast<Input::MouseCode>(Input::MouseButton::Left));
            state.RightDown = input->IsMouseButtonDown(static_cast<Input::MouseCode>(Input::MouseButton::Right));
        }
        return state;
    }

    bool IsKeyPressed(std::string_view key, std::string_view mode) override
    {
        Input::InputSystem* input = EngineCore::GetInstance().GetRuntimeInput();
        if (!input)
            return false;
        const Input::KeyCode code = ResolveKeyCode(key);
        if (code == 0)
            return false;
        if (EqualsIgnoreCase(mode, "held"))
            return input->IsKeyDown(code);
        return input->WasKeyPressed(code);
    }

    void Log(std::string_view message) override
    {
        Logger::Log::Info("[GameLogic] {}", message);
    }

private:
    ECS::World& m_World;
    ECS::EntityHandle m_Self;
    std::unordered_map<std::string, std::string>& m_Variables;
    float m_ElapsedSeconds = 0.0f;
    float m_DeltaSeconds = 0.0f;
};

} // namespace

void GameLogicPlayModeRunner::Start(ECS::World& world)
{
    Stop();
    Tick(world, 0.0f);
}

void GameLogicPlayModeRunner::Tick(ECS::World& world, float deltaSeconds)
{
    const float clampedDt = deltaSeconds > 0.0f ? (deltaSeconds > 0.1f ? 0.1f : deltaSeconds) : 0.0f;
    m_ElapsedSeconds += clampedDt;

    struct PendingRun
    {
        ECS::EntityHandle Entity;
        Components::GameLogicGraphRef Ref;
    };
    std::vector<PendingRun> pending;
    world.Query<ECS::Read<Components::GameLogicGraphRef>>().Each(
        [&](ECS::EntityHandle entity, const Components::GameLogicGraphRef& ref) {
            if (!ref.graphGuid.IsNull())
                pending.push_back({entity, ref});
        });

    for (const PendingRun& run : pending)
    {
        const GUID guid = run.Ref.graphGuid.ToGuid();
        const CachedGraph* cached = LoadOrGetGraph(guid);
        if (!cached || !cached->Valid)
            continue;

        const std::uint64_t entityKey = PackEntityKey(run.Entity);
        EntityInstanceState& state = m_EntityStates[entityKey];
        if (!state.Started || state.GraphGuid != guid)
        {
            state.GraphGuid = guid;
            state.Variables.clear();
            for (const Graph::Variable& var : cached->Model.Variables)
                state.Variables[var.Name] = var.Value;
            state.Started = true;
            if (run.Ref.runOnStart)
                ExecuteForEntity(world, entityKey, guid, *cached, state, 0.0f);
        }
        else if (run.Ref.runOnUpdate)
        {
            ExecuteForEntity(world, entityKey, guid, *cached, state, clampedDt);
        }
    }
}

void GameLogicPlayModeRunner::Stop()
{
    m_GraphCache.clear();
    m_EntityStates.clear();
    m_TracesByGuid.clear();
    m_TracesByPath.clear();
    m_ElapsedSeconds = 0.0f;
}

const GameLogicExecutionTrace* GameLogicPlayModeRunner::GetLatestTrace(
    const GUID& guid, const std::filesystem::path& path) const
{
    if (!guid.IsNull())
    {
        if (const auto it = m_TracesByGuid.find(guid.ToString()); it != m_TracesByGuid.end())
            return &it->second;
    }
    if (!path.empty())
    {
        const std::string key = NormalizePathKey(path);
        if (const auto it = m_TracesByPath.find(key); it != m_TracesByPath.end())
            return &it->second;
    }
    return nullptr;
}

const GameLogicPlayModeRunner::CachedGraph* GameLogicPlayModeRunner::LoadOrGetGraph(const GUID& guid)
{
    const std::string key = guid.ToString();
    if (const auto it = m_GraphCache.find(key); it != m_GraphCache.end())
        return &it->second;

    CachedGraph entry{};
    if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
    {
        if (SharedPtr<Asset> loaded = assets->GetAsset(guid))
        {
            if (auto* graphAsset = dynamic_cast<GraphAsset*>(loaded.get()))
            {
                entry.Model = graphAsset->GetModel();
                entry.SourcePath = graphAsset->GetPath();
                entry.Valid = (entry.Model.KindId == Graph::kKindIdGameLogic);
            }
        }
        if (!entry.Valid)
        {
            AssetMetadata metadata{};
            if (assets->GetRegistry().TryGetAssetMetadata(guid, metadata) && !metadata.Path.empty())
            {
                std::filesystem::path fullPath = metadata.Path;
                if (fullPath.is_relative())
                    fullPath = EngineCore::GetInstance().GetResolvedAssetRoot() / fullPath;
                GraphAsset temp(guid, fullPath);
                if (temp.Load())
                {
                    entry.Model = temp.GetModel();
                    entry.SourcePath = fullPath;
                    entry.Valid = (entry.Model.KindId == Graph::kKindIdGameLogic);
                }
            }
        }
    }

    auto [it, _] = m_GraphCache.emplace(key, std::move(entry));
    return &it->second;
}

void GameLogicPlayModeRunner::ExecuteForEntity(ECS::World& world,
                                               std::uint64_t entityKey,
                                               const GUID& guid,
                                               const CachedGraph& cached,
                                               EntityInstanceState& state,
                                               float deltaSeconds)
{
    WorldGameLogicContext ctx(world, UnpackEntityKey(entityKey), state.Variables, m_ElapsedSeconds, deltaSeconds);
    GameLogicExecutionTrace trace{};
    if (m_Executor.Execute(cached.Model, ctx, &trace))
    {
        m_TracesByGuid[guid.ToString()] = trace;
        if (!cached.SourcePath.empty())
            m_TracesByPath[NormalizePathKey(cached.SourcePath)] = std::move(trace);
    }
}

} // namespace GameEngine::Editor
