#include "Engine/GameUI/GameplayPlaytest.h"

#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/GameUI/GameUIHost.h"
#include "Engine/GameUI/GameplayUI.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "UI/Controls/Button.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace GameEngine
{
namespace
{
using nlohmann::json;

bool Text(const json& step, const char* field)
{
    const auto value = step.find(field);
    return value != step.end() && value->is_string() && !value->get_ref<const std::string&>().empty()
        && value->get_ref<const std::string&>().size() <= 512;
}

bool Integer(const json& value, unsigned int minimum, unsigned int maximum)
{
    return value.is_number_integer() && value.get<double>() >= minimum && value.get<double>() <= maximum;
}

std::optional<Input::GamepadButton> GameplayButton(std::string_view button)
{
    using Input::GamepadButton;
    static constexpr std::pair<std::string_view, GamepadButton> buttons[] = {
        {"A", GamepadButton::A}, {"B", GamepadButton::B}, {"X", GamepadButton::X}, {"Y", GamepadButton::Y},
        {"DpadUp", GamepadButton::DpadUp}, {"DpadDown", GamepadButton::DpadDown},
        {"DpadLeft", GamepadButton::DpadLeft}, {"DpadRight", GamepadButton::DpadRight},
        {"LeftBumper", GamepadButton::LeftBumper}, {"RightBumper", GamepadButton::RightBumper}};
    for (const auto& [name, code] : buttons)
        if (button == name)
            return code;
    return std::nullopt;
}

bool NeedsInputUpdate(const json& step)
{
    const auto& action = step.at("action");
    return action == "press" || action == "gamepad";
}

int GameplayKey(std::string_view key)
{
    if (key.size() == 1 && ((key[0] >= 'A' && key[0] <= 'Z') || (key[0] >= '0' && key[0] <= '9')))
        return key[0];
    static constexpr std::pair<std::string_view, int> names[] = {
        {"Space", Input::kKeyCode_Space}, {"Enter", Input::kKeyCode_Enter}, {"Up", Input::kKeyCode_Up},
        {"Down", Input::kKeyCode_Down}, {"Left", Input::kKeyCode_Left}, {"Right", Input::kKeyCode_Right}};
    for (const auto& [name, code] : names)
        if (key == name)
            return code;
    return -1;
}

bool FiniteNumber(const json& value)
{
    return value.is_number() && std::isfinite(value.get<double>());
}

bool ClickButton(UIElement& element)
{
    GameUIHost* host = GameUI::GetHost();
    if (!host || !host->GetUIManager() || !dynamic_cast<Button*>(&element) || !element.IsEnabledInHierarchy())
        return false;
    const auto rect = element.GetWindowRect();
    const Mathematics::Vector2 center{rect.X + rect.Width * 0.5f, rect.Y + rect.Height * 0.5f};
    UIElement* hit = GameUI::FindPointerTargetAt(center);
    while (hit && hit != &element)
        hit = hit->GetParent();
    if (!hit)
        return false;
    host->OnMouseMove(center * host->GetUIManager()->GetContentScale());
    const bool down = host->OnMouseButton(Input::kMouseButton_Left, true, 0);
    const bool up = host->OnMouseButton(Input::kMouseButton_Left, false, 0);
    return down || up;
}
} // namespace

std::string GameplayPlaytest::Validate(const json& request, bool headless)
{
    const auto steps = request.find("steps");
    if (steps == request.end() || !steps->is_array() || steps->empty() || steps->size() > 64)
        return "Provide 1 to 64 playtest steps.";
    if (request.contains("timeoutMs") && !Integer(request.at("timeoutMs"), 100, 60000))
        return "Use a playtest deadline between 100 and 60000 ms.";

    bool checked = false;
    for (const auto& step : *steps)
    {
        if (!Text(step, "action"))
            return "Each step needs an action.";
        const auto& action = step.at("action");
        if (headless && (action == "click" || action == "expect_text"))
            return "A headless game has no HUD. Use keys, controllers and world checks or run with a display.";
        if (action == "wait")
        {
            if (!step.contains("updates") || !Integer(step.at("updates"), 1, 1200))
                return "Wait for 1 to 1200 play updates.";
        }
        else if (action == "gamepad")
        {
            if (!Text(step, "button") || !GameplayButton(step.at("button").get_ref<const std::string&>())
                || !step.contains("player") || !Integer(step.at("player"), 1, Input::kMaxGamepads))
                return "Use player 1 to 4 and a face button, D-pad direction or bumper.";
            checked = false;
        }
        else if (action == "press")
        {
            if (!Text(step, "key") || GameplayKey(step.at("key").get_ref<const std::string&>()) < 0)
                return "Press an uppercase letter, digit, Space, Enter, Up, Down, Left or Right.";
            checked = false;
        }
        else if (action == "click")
        {
            if (!Text(step, "id"))
                return "Click needs a gameplay button ID.";
            checked = false;
        }
        else if (action == "expect_text")
        {
            if (!Text(step, "id") || !Text(step, "value"))
                return "Specify a gameplay label ID and its expected text.";
            checked = true;
        }
        else if (action == "expect_entity")
        {
            if (!Text(step, "name") || (step.contains("count") && !Integer(step.at("count"), 0, 100000)))
                return "Provide an entity name and an optional nonnegative count.";
            checked = true;
        }
        else if (action == "expect_position")
        {
            const auto pose = step.find("position");
            if (!Text(step, "name") || pose == step.end() || !pose->is_array() || pose->size() != 3
                || !std::ranges::all_of(*pose, FiniteNumber) || !step.contains("tolerance")
                || !FiniteNumber(step.at("tolerance")) || step.at("tolerance").get<double>() < 0)
                return "Position needs a unique entity, three coordinates and a nonnegative tolerance in meters.";
            checked = true;
        }
        else if (action == "expect_movement")
        {
            if (!Text(step, "name") || !step.contains("minDistance") || !FiniteNumber(step.at("minDistance"))
                || step.at("minDistance").get<double>() <= 0)
                return "Movement needs a unique entity name and a positive distance in meters.";
            checked = true;
        }
        else
            return "Unknown playtest action.";
    }
    return checked ? "" : "Include an assertion after the last gameplay input.";
}

GameplayPlaytest::GameplayPlaytest(json request, ECS::World& world, uint64_t epoch, uint64_t revision)
    : m_Steps(std::move(request.at("steps"))), m_Run(world.GetEntityHandleRun()),
      m_WorldGeneration(world.GetLifecycleResetGeneration()), m_GameplaySession(GameUI::GetGameplaySession()),
      m_Epoch(epoch), m_Revision(revision),
      m_Deadline(Clock::now() + std::chrono::milliseconds(request.value("timeoutMs", 10000)))
{
}

void GameplayPlaytest::Finish(bool passed, std::string reason)
{
    if (!m_Result.is_null())
        return;
    m_Result = {{"passed", passed}, {"reason", std::move(reason)}, {"stepsCompleted", m_Index},
                {"checksPassed", m_Checks}, {"playUpdates", m_Updates}, {"events", std::move(m_Events)},
                {"projectSessionEpoch", m_Epoch}, {"documentRevision", m_Revision}, {"worldId", m_Run.WorldId},
                {"gameplaySession", m_GameplaySession}};
    if (!passed)
    {
        m_Result["failedStep"] = m_Steps.at(m_Index);
        m_Result["observed"] = m_Observed;
    }
}

void GameplayPlaytest::Stop(std::string reason)
{
    Finish(false, std::move(reason));
}

bool GameplayPlaytest::Poll(json& result)
{
    if (Clock::now() >= m_Deadline)
        Stop("The expected game state did not arrive before the deadline.");
    if (m_Result.is_null())
        return false;
    result = m_Result;
    return true;
}

bool GameplayPlaytest::Evaluate(const json& step, ECS::World& world, Input::InputSystem* input)
{
    const auto& action = step.at("action");
    if (action == "wait")
    {
        m_Observed = m_Updates - m_StepStart;
        return m_Updates - m_StepStart >= step.at("updates").get<uint32_t>();
    }
    if (action == "gamepad")
    {
        const int player = step.at("player").get<int>();
        const auto button = GameplayButton(step.at("button").get_ref<const std::string&>());
        if (!input || !button || !input->QueueGamepadTap(player - 1, *button))
        {
            Stop("The game cannot use that controller slot. Choose a free player slot.");
            return false;
        }
        m_Observed = {{"player", player}, {"button", step.at("button")}};
        return true;
    }
    if (action == "press")
    {
        const int key = GameplayKey(step.at("key").get_ref<const std::string&>());
        if (!input || input->IsKeyDown(key) || !input->OnKey(key, Input::kKeyActionPress, 0))
        {
            Stop("The game cannot receive this key or it is already held.");
            return false;
        }
        input->OnKey(key, Input::kKeyActionRelease, 0);
        m_Observed = step.at("key");
        return true;
    }
    if (action == "click" || action == "expect_text")
    {
        auto* element = GameUI::FindElementById(step.at("id").get_ref<const std::string&>());
        if (!element || element->GetWindowRect().IsEmpty())
        {
            m_Observed = "Gameplay control unavailable";
            return false;
        }
        m_Observed = element->GetTextContent();
        if (action == "expect_text")
            return m_Observed == step.at("value");
        if (ClickButton(*element))
            return true;
        Stop("The game button is disabled, covered or did not receive the click.");
        return false;
    }

    ECS::EntityHandle match;
    uint32_t count = 0;
    auto names = world.Query<ECS::Read<Components::Name>>();
    const auto& name = step.at("name").get_ref<const std::string&>();
    names.Each([&](ECS::EntityHandle entity, const Components::Name& current) {
        if (current.View() == name)
        {
            ++count;
            match = entity;
        }
    });
    m_Observed = count;
    if (action == "expect_entity")
        return count == step.value("count", 1u);
    if (count > 1 || (m_Start && (count != 1 || match != m_MovingEntity)))
    {
        Stop("The target changed or is ambiguous.");
        return false;
    }
    const auto* pose = count == 1 ? world.GetComponent<Components::Transform>(match) : nullptr;
    if (!pose)
        return false;
    const auto position = pose->GetPosition();
    if (action == "expect_position")
    {
        const auto& expected = step.at("position");
        const double meters = std::hypot(position.X - expected[0].get<double>(), position.Y - expected[1].get<double>(),
                                         position.Z - expected[2].get<double>());
        m_Observed = {{"entityId", match.ToString()}, {"position", {position.X, position.Y, position.Z}},
                      {"meters", meters}};
        return std::isfinite(meters) && meters <= step.at("tolerance").get<double>();
    }
    if (!m_Start)
    {
        m_Start = position;
        m_MovingEntity = match;
        return false;
    }
    const double meters = std::hypot(position.X - m_Start->X, position.Y - m_Start->Y, position.Z - m_Start->Z);
    m_Observed = {{"entityId", match.ToString()}, {"meters", meters}};
    return std::isfinite(meters) && meters >= step.at("minDistance").get<double>();
}

void GameplayPlaytest::Update(ECS::World& world, uint64_t epoch, uint64_t revision, Input::InputSystem* input)
{
    if (!m_Result.is_null())
        return;
    if (world.GetEntityHandleRun() != m_Run || world.GetLifecycleResetGeneration() != m_WorldGeneration
        || GameUI::GetGameplaySession() != m_GameplaySession || epoch != m_Epoch || revision != m_Revision)
        return Stop("The play session or revision changed.");
    if (Clock::now() >= m_Deadline)
        return Stop("The expected game state did not arrive before the deadline.");

    ++m_Updates;
    const auto& step = m_Steps.at(m_Index);
    // The raw edge is visible after the next input pump. Let one gameplay update consume
    // it before testing the result, even if the old state already matched the assertion.
    if (m_Index > 0 && NeedsInputUpdate(m_Steps[m_Index - 1]) && m_Updates == m_StepStart + 1)
        return;
    if (!Evaluate(step, world, input) || !m_Result.is_null())
        return;
    if (step.at("action") != "wait" && step.at("action") != "click" && !NeedsInputUpdate(step))
        ++m_Checks;
    m_Events.push_back({{"step", step}, {"update", m_Updates}, {"observed", std::move(m_Observed)}});
    m_Start.reset();
    m_StepStart = m_Updates;
    if (++m_Index == m_Steps.size())
        Finish(true, {});
}
} // namespace GameEngine
