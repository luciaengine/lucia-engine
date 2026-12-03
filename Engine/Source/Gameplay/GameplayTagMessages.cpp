#include "Gameplay/GameplayTagMessages.h"

#include "../Core/WorldResources.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"

namespace GameEngine
{
GameplayTagMessages& GameplayTagMessages::ForWorld(ECS::World& world)
{
    return ECS::WorldResources::GetOrCreate<GameplayTagMessages>(world, [&world] {
        return std::shared_ptr<GameplayTagMessages>(new GameplayTagMessages(world));
    });
}

const FlatMap<StringId, std::string>& GameplayTagRegistry::Names()
{
    const auto version = m_World.GetGlobalSystemVersion();
    if (version != m_Changed.LastRunVersion)
    {
        auto query = m_World.Query<ECS::Read<Components::GameplayTags>>();
        query.IncludeDisabled().Changed<Components::GameplayTags>(m_Changed).Each(
            [this](const Components::GameplayTags& tags) { RegisterCollection(tags); });
        m_Changed.LastRunVersion = version;
    }
    return m_Names;
}

EventSubscription GameplayTagMessages::Subscribe(std::string_view name, bool exact, Channel::Callback callback)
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

bool GameplayTagMessages::Publish(std::string_view name, ECS::EntityHandle sender)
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

}
