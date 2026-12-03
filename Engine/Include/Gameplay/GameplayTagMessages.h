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
    using Channel = Event<std::string_view, ECS::EntityHandle>;

    [[nodiscard]] EventSubscription Subscribe(std::string_view name, bool exact, Channel::Callback callback)
    {
        auto id = m_Registry.Register(name);
        if (!id || !callback)
            return {};
        auto& channel = (exact ? m_Exact : m_Inclusive).GetOrInsert(id);
        if (!channel)
            channel = std::make_shared<Channel>();
        std::weak_ptr<bool> lifetime = m_Lifetime;
        return channel->Subscribe([lifetime, callback = std::move(callback)](std::string_view tag, ECS::EntityHandle sender) {
            if (!lifetime.expired())
                callback(tag, sender);
        });
    }

    /// Sends synchronously to the exact channel and each inclusive ancestor, deepest first.
    bool Publish(std::string_view name, ECS::EntityHandle sender)
    {
        auto id = m_Registry.Register(name);
        if (!id)
            return false;
        std::vector<std::shared_ptr<Channel>> channels;
        if (auto* channel = m_Exact.Find(id))
            channels.push_back(*channel);
        auto prefix = name;
        for (;;)
        {
            if (auto* channel = m_Inclusive.Find(HashStringId(prefix)))
                channels.push_back(*channel);
            const auto dot = prefix.rfind('.');
            if (dot == prefix.npos)
                break;
            prefix = prefix.substr(0, dot);
        }
        const std::string published(name);
        for (const auto& channel : channels)
            channel->Invoke(published, sender);
        return true;
    }

    GameplayTagRegistry& Registry() { return m_Registry; }

  private:
    GameplayTagRegistry m_Registry;
    FlatMap<StringId, std::shared_ptr<Channel>> m_Exact;
    FlatMap<StringId, std::shared_ptr<Channel>> m_Inclusive;
    // A listener can destroy the world while a broadcast holds a snapshot of its callbacks.
    std::shared_ptr<bool> m_Lifetime = std::make_shared<bool>(true);
};
}
