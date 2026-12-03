#pragma once

#include "ECS/ECS.h"
#include "Events/Event.h"
#include "Gameplay/GameplayTagRegistry.h"

namespace GameEngine
{
/// Main-thread channels owned by one ECS world. The sender may be invalid for world events.
class GameplayTagMessages
{
  public:
    GameplayTagMessages(const GameplayTagMessages&) = delete;
    GameplayTagMessages& operator=(const GameplayTagMessages&) = delete;

    using Channel = Event<std::string_view, ECS::EntityHandle>;

    /// The main-thread channels owned by this world. Clear and destruction release their subscribers.
    static GameplayTagMessages& ForWorld(ECS::World& world);

    [[nodiscard]] EventSubscription Subscribe(std::string_view name, bool exact, Channel::Callback callback);

    /// Sends synchronously to the exact channel and each inclusive ancestor, deepest first.
    bool Publish(std::string_view name, ECS::EntityHandle sender);

    GameplayTagRegistry& Registry() { return m_Registry; }

  private:
    explicit GameplayTagMessages(ECS::World& world) : m_Registry(world) {}
    GameplayTagRegistry m_Registry;
    FlatMap<StringId, std::shared_ptr<Channel>> m_Exact;
    FlatMap<StringId, std::shared_ptr<Channel>> m_Inclusive;
    // A listener can destroy the world while a broadcast holds a snapshot of its callbacks.
    std::shared_ptr<bool> m_Lifetime = std::make_shared<bool>(true);
};
}
