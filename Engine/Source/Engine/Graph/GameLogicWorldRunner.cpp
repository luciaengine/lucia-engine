#include "Engine/Graph/GameLogicWorldRunner.h"

#include "Assets/AssetManager.h"
#include "Audio/AudioSystem.h"
#include "Components/GameLogicGraphRef.h"
#include "Components/Name.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "Engine/GameUI/GameplayUI.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Graph/GameLogicRuntime.h"
#include "Graph/GraphAsset.h"
#include "Input/InputScriptApi.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Logger/Logger.h"
#include "NetworkingECS/Components/NetIdentity.h"
#include "NetworkingECS/NetworkWorldService.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Rendering/GameCameraScriptApi.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/StyleProperties.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{

namespace
{

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kGamepadDeadzone = 0.18f;

std::string NormalizePathKey(const std::filesystem::path& path)
{
    if (path.empty())
        return {};
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(path, ec);
    return (ec ? path.lexically_normal() : canonical).generic_string();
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

bool TryResolveGamepadAxis(std::string_view axisName, Input::GamepadAxis& outAxis)
{
    const std::string upper = ToUpperAscii(TrimWhitespace(std::string(axisName)));
    if (upper == "LEFTX") { outAxis = Input::GamepadAxis::LeftX; return true; }
    if (upper == "LEFTY") { outAxis = Input::GamepadAxis::LeftY; return true; }
    if (upper == "RIGHTX") { outAxis = Input::GamepadAxis::RightX; return true; }
    if (upper == "RIGHTY") { outAxis = Input::GamepadAxis::RightY; return true; }
    if (upper == "LEFTTRIGGER" || upper == "LT") { outAxis = Input::GamepadAxis::LeftTrigger; return true; }
    if (upper == "RIGHTTRIGGER" || upper == "RT") { outAxis = Input::GamepadAxis::RightTrigger; return true; }
    return false;
}

bool TryResolveGamepadButton(std::string_view buttonName, Input::GamepadButton& outButton)
{
    const std::string upper = ToUpperAscii(TrimWhitespace(std::string(buttonName)));
    if (upper == "A" || upper == "CROSS") { outButton = Input::GamepadButton::A; return true; }
    if (upper == "B" || upper == "CIRCLE") { outButton = Input::GamepadButton::B; return true; }
    if (upper == "X" || upper == "SQUARE") { outButton = Input::GamepadButton::X; return true; }
    if (upper == "Y" || upper == "TRIANGLE") { outButton = Input::GamepadButton::Y; return true; }
    if (upper == "LEFTBUMPER" || upper == "LB" || upper == "L1") { outButton = Input::GamepadButton::LeftBumper; return true; }
    if (upper == "RIGHTBUMPER" || upper == "RB" || upper == "R1") { outButton = Input::GamepadButton::RightBumper; return true; }
    if (upper == "BACK" || upper == "SELECT" || upper == "VIEW") { outButton = Input::GamepadButton::Back; return true; }
    if (upper == "START" || upper == "MENU") { outButton = Input::GamepadButton::Start; return true; }
    if (upper == "DPADUP" || upper == "UP") { outButton = Input::GamepadButton::DpadUp; return true; }
    if (upper == "DPADDOWN" || upper == "DOWN") { outButton = Input::GamepadButton::DpadDown; return true; }
    if (upper == "DPADLEFT" || upper == "LEFT") { outButton = Input::GamepadButton::DpadLeft; return true; }
    if (upper == "DPADRIGHT" || upper == "RIGHT") { outButton = Input::GamepadButton::DpadRight; return true; }
    return false;
}

struct UiButtonSubState
{
    std::uint64_t InstanceId = 0;
    std::uint64_t EventId = 0;
    std::uint64_t TokenKey = 0;
};

class WorldGameLogicContext final : public GameLogicRuntimeContext
{
public:
    WorldGameLogicContext(ECS::World& world,
                          ECS::EntityHandle selfEntity,
                          std::unordered_map<std::string, std::string>& variables,
                          std::unordered_map<std::string, std::string>& globalVariables,
                          const std::unordered_set<std::string>& globalNames,
                          float elapsedSeconds,
                          float deltaSeconds,
                          const std::array<std::uint32_t, GameLogicWorldRunner::kMaxTrackedGamepads>& currentButtons,
                          const std::array<std::uint32_t, GameLogicWorldRunner::kMaxTrackedGamepads>& previousButtons,
                          std::unordered_map<std::string, UiButtonSubState>& buttonSubscriptions,
                          const std::shared_ptr<std::unordered_set<std::string>>& pendingClickedButtons,
                          const std::unordered_set<std::string>& frameClickedButtons)
        : m_World(world),
          m_Self(selfEntity),
          m_Variables(variables),
          m_GlobalVariables(globalVariables),
          m_GlobalNames(globalNames),
          m_ElapsedSeconds(elapsedSeconds),
          m_DeltaSeconds(deltaSeconds),
          m_CurrentButtons(currentButtons),
          m_PreviousButtons(previousButtons),
          m_ButtonSubscriptions(buttonSubscriptions),
          m_PendingClickedButtons(pendingClickedButtons),
          m_FrameClickedButtons(frameClickedButtons)
    {
    }

    GameLogicEntityId Self() const override { return m_Self.Bits(); }

    const std::unordered_map<std::string, std::string>& VarStoreFor(const std::string& key) const
    {
        return m_GlobalNames.contains(key) ? m_GlobalVariables : m_Variables;
    }

    bool GetBoolVariable(std::string_view name, bool fallback = false) override
    {
        const std::string key(name);
        const auto& store = VarStoreFor(key);
        const auto it = store.find(key);
        return it == store.end() ? fallback : ParseBoolString(it->second, fallback);
    }

    float GetFloatVariable(std::string_view name, float fallback = 0.0f) override
    {
        const std::string key(name);
        const auto& store = VarStoreFor(key);
        const auto it = store.find(key);
        return it == store.end() ? fallback : ParseFloatString(it->second, fallback);
    }

    std::string GetStringVariable(std::string_view name, std::string_view fallback = {}) override
    {
        const std::string key(name);
        const auto& store = VarStoreFor(key);
        const auto it = store.find(key);
        return it == store.end() ? std::string(fallback) : it->second;
    }

    void SetVariable(std::string_view name, std::string_view value) override
    {
        const std::string key(name);
        if (m_GlobalNames.contains(key))
            m_GlobalVariables[key] = std::string(value);
        else
            m_Variables[key] = std::string(value);
    }

    float GetTime() override { return m_ElapsedSeconds; }
    float GetDeltaTime() override { return m_DeltaSeconds; }

    void PlaySound(std::string_view clipGuid, float volume, float pitch, bool loop,
                   bool /*spatialized*/, GameLogicVec3 /*position*/, int /*worldId*/, int /*bus*/) override
    {
        if (clipGuid.empty())
            return;
        auto& engine = EngineCore::GetInstance();
        Audio::AudioSystem* audio = engine.GetAudioSystem();
        if (!audio || !audio->IsInitialized())
            return;

        GUID guid{std::string(clipGuid)};
        if (guid.IsNull())
        {
            if (AssetManager* assets = engine.TryGetAssetManager())
                guid = assets->ResolveAssetGuid(std::string(clipGuid));
        }
        if (guid.IsNull())
            return;

        Audio::PlayOptions opts{};
        opts.volume = std::clamp(volume, 0.0f, 4.0f);
        opts.pitch = std::clamp(pitch, 0.1f, 4.0f);
        opts.loop = loop;
        (void)audio->Play2D(guid, opts);
    }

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
                    found = entity.Bits();
            });
        return found;
    }

    GameLogicVec3 GetPosition(GameLogicEntityId entity) override
    {
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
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
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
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

    void SetScale(GameLogicEntityId entity, GameLogicVec3 scale) override
    {
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
        if (!handle.IsValid())
            return;
        if (auto* transform = m_World.GetComponentForWrite<Components::Transform>(handle))
        {
            *transform = Components::Transform::FromTRS(
                transform->Position, transform->GetRotation(),
                Mathematics::Vector3(scale.X, scale.Y, std::max(scale.Z, 0.0001f)));
        }
    }

    void SetSpriteTint(GameLogicEntityId entity, GameLogicVec3 color, float alpha) override
    {
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
        if (!handle.IsValid())
            return;
        if (auto* sprite = m_World.GetComponentForWrite<Components::Sprite2D>(handle))
            sprite->Tint = ColorLinear{color.X, color.Y, color.Z, alpha};
    }

    void SetSpriteFlip(GameLogicEntityId entity, bool flipX, bool flipY) override
    {
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
        if (!handle.IsValid())
            return;
        if (auto* sprite = m_World.GetComponentForWrite<Components::Sprite2D>(handle))
        {
            sprite->FlipX = flipX;
            sprite->FlipY = flipY;
        }
    }

    void Rotate(GameLogicEntityId entity, GameLogicVec3 euler) override
    {
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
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
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entity);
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

        const auto leftCode = static_cast<Input::MouseCode>(Input::MouseButton::Left);
        const auto rightCode = static_cast<Input::MouseCode>(Input::MouseButton::Right);
        const bool leftClick = input->WasMouseButtonPressed(leftCode);
        const bool rightClick = input->WasMouseButtonPressed(rightCode);
        const bool leftDown = input->IsMouseButtonDown(leftCode);
        const bool rightDown = input->IsMouseButtonDown(rightCode);
        const bool leftRelease = input->WasMouseButtonReleased(leftCode);

        if (!input->IsPointerInWindow() && !leftClick && !rightClick && !leftRelease)
            return state;

        Mathematics::Vector2 pointerPos = input->GetMousePosition();
        if (leftClick)
        {
            if (const auto pressPos = input->GetMouseButtonPressPosition(leftCode))
                pointerPos = *pressPos;
        }
        else if (rightClick)
        {
            if (const auto pressPos = input->GetMouseButtonPressPosition(rightCode))
                pointerPos = *pressPos;
        }

        Rendering::Script::WorldRay ray{};
        bool haveRay = Rendering::Script::ScreenPointToRay(m_World, pointerPos, ray);
        if (!haveRay)
        {
            // ScreenPointToRay returns false for pixel-perfect orthographic cameras; unproject
            // through the integer-zoomed picture rect directly so 2D click-to-command works.
            const std::optional<Engine::Renderer::Camera> camera = Engine::Renderer::FindActiveCamera(m_World);
            if (camera && camera->params.PixelPerfect && !camera->params.Perspective)
            {
                const float pixelsPerUnit = input->GetPlaySurfacePixelsPerUnit();
                const Mathematics::Vector2 surface = input->GetPlaySurfaceSize();
                const auto pixelWidth = static_cast<std::uint32_t>(std::lround(surface.x * pixelsPerUnit));
                const auto pixelHeight = static_cast<std::uint32_t>(std::lround(surface.y * pixelsPerUnit));
                if (pixelWidth > 0u && pixelHeight > 0u)
                {
                    const Engine::Renderer::PixelPerfectViewState pp =
                        Engine::Renderer::ComputePixelPerfectViewState(camera->params, pixelWidth, pixelHeight);
                    if (pp.Active && pp.ReferenceWidth > 0u && pp.ReferenceHeight > 0u && pp.Zoom > 0u)
                    {
                        const float drawnW = static_cast<float>(pp.ReferenceWidth * pp.Zoom);
                        const float drawnH = static_cast<float>(pp.ReferenceHeight * pp.Zoom);
                        const float originX = (static_cast<float>(pixelWidth) - drawnW) * 0.5f;
                        const float originY = (static_cast<float>(pixelHeight) - drawnH) * 0.5f;
                        const Mathematics::Vector2 pixel(pointerPos.x * pixelsPerUnit,
                                                         pointerPos.y * pixelsPerUnit);
                        const float u = (pixel.x - originX) / drawnW;
                        const float v = (pixel.y - originY) / drawnH;
                        if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f)
                        {
                            const float worldW = static_cast<float>(pp.ReferenceWidth) * pp.WorldUnitsPerTexel;
                            const float worldH = static_cast<float>(pp.ReferenceHeight) * pp.WorldUnitsPerTexel;
                            const float localX = (u - 0.5f) * worldW;
                            const float localY = (0.5f - v) * worldH;
                            const Mathematics::Matrix4x4 rot = camera->WorldTransform();
                            const auto rx = rot[0];
                            const auto ry = rot[1];
                            const auto rz = rot[2];
                            ray.origin = camera->Eye() +
                                         Mathematics::Vector3(rx.x * localX + ry.x * localY,
                                                              rx.y * localX + ry.y * localY,
                                                              rx.z * localX + ry.z * localY);
                            const Mathematics::Vector3 fwd(rz.x, rz.y, rz.z);
                            const float fwdLen = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z);
                            ray.direction = fwdLen > 1e-6f ? fwd * (1.0f / fwdLen)
                                                           : Mathematics::Vector3(0.0f, 0.0f, 1.0f);
                            haveRay = true;
                        }
                    }
                }
            }
        }

        if (haveRay)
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
            else if (std::abs(ray.direction.z) > 1e-6f)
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

        if (state.Valid)
        {
            float uiScale = 1.0f;
            if (const UIManager* ui = GameUI::GetUIManager())
                uiScale = std::max(0.01f, ui->GetContentScale());
            const float ppu = input->GetPlaySurfacePixelsPerUnit();
            const Mathematics::Vector2 hudPos(pointerPos.x * ppu / uiScale, pointerPos.y * ppu / uiScale);
            const bool overHud = (GameUI::FindPointerTargetAt(hudPos) != nullptr);
            state.LeftClick = !overHud && leftClick;
            state.RightClick = !overHud && rightClick;
            state.LeftDown = !overHud && leftDown;
            state.RightDown = !overHud && rightDown;
            state.LeftRelease = leftRelease;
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

    float GetGamepadAxis(int gamepadIndex, std::string_view axis) override
    {
        if (gamepadIndex < 0 || gamepadIndex >= GameLogicWorldRunner::kMaxTrackedGamepads)
            return 0.0f;
        Input::InputSystem* input = EngineCore::GetInstance().GetRuntimeInput();
        if (!input || !input->IsGamepadConnected(gamepadIndex))
            return 0.0f;
        Input::GamepadAxis gpAxis{};
        if (!TryResolveGamepadAxis(axis, gpAxis))
            return 0.0f;
        const float raw = input->GetGamepadAxis(gamepadIndex, gpAxis);
        return std::abs(raw) < kGamepadDeadzone ? 0.0f : raw;
    }

    bool IsGamepadButtonPressed(int gamepadIndex, std::string_view button, std::string_view mode) override
    {
        if (gamepadIndex < 0 || gamepadIndex >= GameLogicWorldRunner::kMaxTrackedGamepads)
            return false;
        Input::GamepadButton gpButton{};
        if (!TryResolveGamepadButton(button, gpButton))
            return false;
        const int bit = static_cast<int>(gpButton);
        if (bit < 0 || bit >= 32)
            return false;
        const std::uint32_t mask = (1u << bit);
        const bool down = (m_CurrentButtons[gamepadIndex] & mask) != 0u;
        if (EqualsIgnoreCase(mode, "held"))
            return down;
        const bool wasDown = (m_PreviousButtons[gamepadIndex] & mask) != 0u;
        return down && !wasDown;
    }

    void ShowPanel(std::string_view panel) override
    {
        if (panel.empty())
            return;
        if (UIElement* el = GameUI::FindElementById(panel))
        {
            el->RemoveClass("hidden");
            el->Style().Reset(Style::Display);
            el->Style().Set(Style::Visibility, true);
        }
    }

    void HidePanel(std::string_view panel) override
    {
        if (panel.empty())
            return;
        if (UIElement* el = GameUI::FindElementById(panel))
        {
            el->Style().Set(Style::Display, DisplayMode::None);
        }
    }

    void SetText(std::string_view element, std::string_view text) override
    {
        if (element.empty())
            return;
        UIElement* el = GameUI::FindElementById(element);
        if (!el)
            return;
        if (auto* label = dynamic_cast<Label*>(el))
            label->SetText(std::string(text));
        else if (auto* button = dynamic_cast<Button*>(el))
            button->SetText(std::string(text));
    }

    void SetProgress(std::string_view element, float value) override
    {
        if (element.empty())
            return;
        if (auto* bar = dynamic_cast<ProgressBar*>(GameUI::FindElementById(element)))
            bar->SetValue(value);
    }

    void SetElementClass(std::string_view element, std::string_view className, bool enabled) override
    {
        if (element.empty() || className.empty())
            return;
        if (UIElement* el = GameUI::FindElementById(element))
        {
            if (enabled)
                el->AddClass(std::string(className));
            else
                el->RemoveClass(std::string(className));
        }
    }

    bool WasUIButtonClicked(std::string_view element) override
    {
        if (element.empty())
            return false;
        const std::string key(element);
        if (UIElement* el = GameUI::FindElementById(element))
        {
            const std::uint64_t instanceId = el->GetInstanceId();
            UiButtonSubState& sub = m_ButtonSubscriptions[key];
            if (sub.InstanceId != instanceId)
            {
                if (sub.InstanceId != 0 && sub.TokenKey != 0)
                {
                    if (UIManager* ui = GameUI::GetUIManager())
                    {
                        if (UIElement* oldEl = ui->FindElementByInstanceId(sub.InstanceId))
                        {
                            UIElement::EventHandlerToken oldToken{};
                            oldToken.Id = static_cast<EventId>(sub.EventId);
                            oldToken.Key = sub.TokenKey;
                            oldEl->UnregisterEventHandler(oldToken);
                        }
                    }
                }
                std::weak_ptr<std::unordered_set<std::string>> weakPending = m_PendingClickedButtons;
                const auto token = el->RegisterEventHandler(
                    kEventButtonClick,
                    [weakPending, key](UIEvent&)
                    {
                        if (auto pending = weakPending.lock())
                            pending->insert(key);
                    });
                sub.InstanceId = instanceId;
                sub.EventId = static_cast<std::uint64_t>(token.Id);
                sub.TokenKey = token.Key;
            }
        }
        return m_FrameClickedButtons.contains(key);
    }

    void Log(std::string_view message) override
    {
        Logger::Log::Info("[GameLogic] {}", message);
    }

private:
    ECS::World& m_World;
    ECS::EntityHandle m_Self;
    std::unordered_map<std::string, std::string>& m_Variables;
    std::unordered_map<std::string, std::string>& m_GlobalVariables;
    const std::unordered_set<std::string>& m_GlobalNames;
    float m_ElapsedSeconds = 0.0f;
    float m_DeltaSeconds = 0.0f;
    const std::array<std::uint32_t, GameLogicWorldRunner::kMaxTrackedGamepads>& m_CurrentButtons;
    const std::array<std::uint32_t, GameLogicWorldRunner::kMaxTrackedGamepads>& m_PreviousButtons;
    std::unordered_map<std::string, UiButtonSubState>& m_ButtonSubscriptions;
    const std::shared_ptr<std::unordered_set<std::string>>& m_PendingClickedButtons;
    const std::unordered_set<std::string>& m_FrameClickedButtons;
};

} // namespace

GameLogicWorldRunner::GameLogicWorldRunner()
    : m_PendingClickedButtons(std::make_shared<std::unordered_set<std::string>>())
{
}

GameLogicWorldRunner::~GameLogicWorldRunner()
{
    Stop();
}

void GameLogicWorldRunner::UnregisterButtonSubscriptions()
{
    if (UIManager* ui = GameUI::GetUIManager())
    {
        for (const auto& [_, sub] : m_ButtonSubscriptions)
        {
            if (sub.InstanceId == 0 || sub.TokenKey == 0)
                continue;
            if (UIElement* el = ui->FindElementByInstanceId(sub.InstanceId))
            {
                UIElement::EventHandlerToken token{};
                token.Id = static_cast<EventId>(sub.EventId);
                token.Key = sub.TokenKey;
                el->UnregisterEventHandler(token);
            }
        }
    }
    m_ButtonSubscriptions.clear();
    if (m_PendingClickedButtons)
        m_PendingClickedButtons->clear();
}

void GameLogicWorldRunner::Start(ECS::World& world)
{
    Stop();
    Tick(world, 0.0f);
}

void GameLogicWorldRunner::SnapshotGamepadButtons(
    std::array<std::uint32_t, kMaxTrackedGamepads>& outMasks) const
{
    outMasks.fill(0u);
    Input::InputSystem* input = EngineCore::GetInstance().GetRuntimeInput();
    if (!input)
        return;
    for (int pad = 0; pad < kMaxTrackedGamepads; ++pad)
    {
        if (!input->IsGamepadConnected(pad))
            continue;
        std::uint32_t mask = 0u;
        for (int bit = 0; bit <= static_cast<int>(Input::GamepadButton::DpadLeft); ++bit)
        {
            if (input->IsGamepadButtonDown(pad, static_cast<Input::GamepadButton>(bit)))
                mask |= (1u << bit);
        }
        outMasks[pad] = mask;
    }
}

void GameLogicWorldRunner::Tick(ECS::World& world, float deltaSeconds)
{
    const float clampedDt = deltaSeconds > 0.0f ? (deltaSeconds > 0.1f ? 0.1f : deltaSeconds) : 0.0f;
    m_ElapsedSeconds += clampedDt;

    std::unordered_set<std::string> frameClickedButtons;
    if (m_PendingClickedButtons && !m_PendingClickedButtons->empty())
        frameClickedButtons.swap(*m_PendingClickedButtons);

    std::array<std::uint32_t, kMaxTrackedGamepads> currentButtons{};
    SnapshotGamepadButtons(currentButtons);

    struct PendingRun
    {
        ECS::EntityHandle Entity;
        Components::GameLogicGraphRef Ref;
    };
    std::vector<PendingRun> pending;
    world.Query<ECS::Read<Components::GameLogicGraphRef>>().Each(
        [&](ECS::EntityHandle entity, const Components::GameLogicGraphRef& ref) {
            if (ref.graphGuid.IsNull())
                return;
            // On a replicated client session, non-local server-authoritative entities are driven
            // by NetworkReplicationSystem rather than re-running their graph locally.
            if (NetworkingECS::NetworkWorldService::FindSession(world) != nullptr)
            {
                if (const auto* net = world.GetComponent<NetworkingECS::NetIdentity>(entity))
                {
                    if (net->Authority == NetworkingECS::NetAuthority::ServerAuthoritative &&
                        net->RegisteredInSession && !net->IsLocallyOwned)
                    {
                        return;
                    }
                }
            }
            pending.push_back({entity, ref});
        });

    for (const PendingRun& run : pending)
    {
        const GUID guid = run.Ref.graphGuid.ToGuid();
        const CachedGraph* cached = LoadOrGetGraph(guid);
        if (!cached || !cached->Valid)
            continue;

        const std::uint64_t entityKey = run.Entity.Bits();
        EntityInstanceState& state = m_EntityStates[entityKey];
        if (!state.Started || state.GraphGuid != guid)
        {
            state.GraphGuid = guid;
            state.Variables.clear();
            for (const Graph::Variable& var : cached->Model.Variables)
            {
                if (var.IsGlobal)
                    m_GlobalVariables.emplace(var.Name, var.Value);
                else
                    state.Variables[var.Name] = var.Value;
            }
            state.Started = true;
            if (run.Ref.runOnStart)
                ExecuteForEntity(world, entityKey, guid, *cached, state, 0.0f,
                                 currentButtons, m_PrevGamepadButtons, frameClickedButtons);
        }
        else if (run.Ref.runOnUpdate)
        {
            ExecuteForEntity(world, entityKey, guid, *cached, state, clampedDt,
                             currentButtons, m_PrevGamepadButtons, frameClickedButtons);
        }
    }

    m_PrevGamepadButtons = currentButtons;
}

void GameLogicWorldRunner::Stop()
{
    UnregisterButtonSubscriptions();
    m_GraphCache.clear();
    m_EntityStates.clear();
    m_GlobalVariables.clear();
    m_TracesByGuid.clear();
    m_TracesByPath.clear();
    m_PrevGamepadButtons.fill(0u);
    m_ElapsedSeconds = 0.0f;
}

const GameLogicExecutionTrace* GameLogicWorldRunner::GetLatestTrace(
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

const GameLogicWorldRunner::CachedGraph* GameLogicWorldRunner::LoadOrGetGraph(const GUID& guid)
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
                std::filesystem::path fullPath = assets->ResolveAssetPath(metadata.Path);
                if (fullPath.empty())
                    fullPath = metadata.Path.is_relative()
                                   ? EngineCore::GetInstance().GetResolvedAssetRoot() / metadata.Path
                                   : metadata.Path;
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

    if (entry.Valid)
    {
        for (const Graph::Variable& var : entry.Model.Variables)
        {
            if (var.IsGlobal)
                entry.GlobalVariableNames.insert(var.Name);
        }
        Logger::Log::Info("GameLogicWorldRunner: loaded game logic graph '{}' ({})",
                          entry.SourcePath.filename().string(), key);
    }
    else
        Logger::Log::Warning("GameLogicWorldRunner: failed to load game logic graph {}", key);

    auto [it, _] = m_GraphCache.emplace(key, std::move(entry));
    return &it->second;
}

void GameLogicWorldRunner::ExecuteForEntity(
    ECS::World& world,
    std::uint64_t entityKey,
    const GUID& guid,
    const CachedGraph& cached,
    EntityInstanceState& state,
    float deltaSeconds,
    const std::array<std::uint32_t, kMaxTrackedGamepads>& currentButtons,
    const std::array<std::uint32_t, kMaxTrackedGamepads>& previousButtons,
    const std::unordered_set<std::string>& frameClickedButtons)
{
    std::unordered_map<std::string, UiButtonSubState> subs;
    subs.reserve(m_ButtonSubscriptions.size());
    for (const auto& [name, sub] : m_ButtonSubscriptions)
        subs.emplace(name, UiButtonSubState{sub.InstanceId, sub.EventId, sub.TokenKey});

    WorldGameLogicContext ctx(world, ECS::EntityHandle::FromBits(entityKey), state.Variables,
                              m_GlobalVariables, cached.GlobalVariableNames,
                              m_ElapsedSeconds, deltaSeconds, currentButtons, previousButtons,
                              subs, m_PendingClickedButtons, frameClickedButtons);
    GameLogicExecutionTrace trace{};
    if (m_Executor.Execute(cached.Model, ctx, &trace))
    {
        m_TracesByGuid[guid.ToString()] = trace;
        if (!cached.SourcePath.empty())
            m_TracesByPath[NormalizePathKey(cached.SourcePath)] = std::move(trace);
    }

    m_ButtonSubscriptions.clear();
    for (const auto& [name, sub] : subs)
        m_ButtonSubscriptions.emplace(name, ButtonSubscription{sub.InstanceId, sub.EventId, sub.TokenKey});
}

} // namespace GameEngine
