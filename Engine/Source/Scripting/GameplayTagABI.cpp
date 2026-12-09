#include "AbiMainThread.h"
#include "../Core/WorldResources.h"
#include "Core/Engine.h"
#include "ECS/Entity.h"
#include "Gameplay/GameplayTagMessages.h"
#include "ScriptThunks.h"
#include "Types/ScriptCallback.h"

namespace
{
using namespace GameEngine;

struct TagMessage
{
    const char* Name;
    uint32 Length;
    ECS::EntityId Sender;
};

using Callback = ScriptCallback<TagMessage>;

/// The managed token is unique across reloads. The world owns the subscription and its end notification.
struct ManagedTagListeners
{
    struct Listener
    {
        EventSubscription Subscription;
        Callback Functions;
    };

    static inline FlatMap<uint64, ManagedTagListeners*> Owners;
    FlatMap<uint64, Listener> Entries;

    ~ManagedTagListeners()
    {
        for (auto& [token, listener] : Entries)
        {
            Owners.Erase(token);
            listener.Subscription.Reset();
            listener.Functions.Ended(listener.Functions.User);
        }
    }
};

GE_Result CurrentWorld(ECS::World*& world)
{
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
        return ScriptingAbi::EngineNotRunning();
    if (!ScriptingAbi::IsMainThreadOutsideJobFor(engine))
        return ScriptingAbi::RefuseThread("GameplayMessages", ScriptingAbi::ThreadRule::Main);
    world = engine.GetPrimaryWorld();
    return world ? GE_Result_Ok : GE_Result_NotFound;
}
}

extern "C" GE_API GE_Result GE_CDECL GE_GameplayTags_Publish(const char* name, uint32 length, ECS::EntityId sender) try
{
    ECS::World* world{};
    const auto status = CurrentWorld(world);
    if (status != GE_Result_Ok)
        return status;
    const ECS::EntityHandle entity = sender ? ECS::EntityHandle::FromBits(sender) : ECS::EntityHandle{};
    if (!name || (sender && !world->IsValid(entity)))
        return GE_Result_InvalidArg;
    return GameplayTagMessages::ForWorld(*world).Publish({name, length}, entity)
        ? GE_Result_Ok : GE_Result_InvalidArg;
}
catch (...) { return GE_Result_Fail; }

extern "C" GE_API GE_Result GE_CDECL GE_GameplayTags_Subscribe(const char* name, uint32 length, uint32 exact,
                                                              const Callback* callback) try
{
    ECS::World* world{};
    const auto status = CurrentWorld(world);
    if (status != GE_Result_Ok)
        return status;
    if (!name || !callback || !callback->Invoke || !callback->Ended || !callback->User)
        return GE_Result_InvalidArg;
    auto& listeners = ECS::WorldResources::GetOrCreate<ManagedTagListeners>(*world, [] { return std::make_shared<ManagedTagListeners>(); });
    const auto token = reinterpret_cast<uintptr_t>(callback->User);
    auto& messages = GameplayTagMessages::ForWorld(*world);
    if (!messages.Registry().Register({name, length}) || ManagedTagListeners::Owners.Find(token))
        return GE_Result_InvalidArg;
    auto subscription = messages.Subscribe(
        {name, length}, exact != 0, [fn = *callback](std::string_view tag, ECS::EntityHandle sender) {
            const ECS::EntityId senderId = sender.IsValid() ? sender.Bits() : ECS::EntityId{0};
            TagMessage payload{tag.data(), static_cast<uint32>(tag.size()), senderId};
            fn.Invoke(&payload, fn.User);
        });
    auto& entry = listeners.Entries.GetOrInsert(token);
    try
    {
        ManagedTagListeners::Owners.InsertOrAssign(token, &listeners);
    }
    catch (...)
    {
        listeners.Entries.Erase(token);
        throw;
    }
    entry = {std::move(subscription), *callback};
    return GE_Result_Ok;
}
catch (...) { return GE_Result_Fail; }

extern "C" GE_API GE_Result GE_CDECL GE_GameplayTags_Unsubscribe(uint64 token) try
{
    auto& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized() || !ScriptingAbi::IsMainThreadOutsideJobFor(engine))
        return GE_Result_Fail;
    auto** owner = ManagedTagListeners::Owners.Find(token);
    if (!owner)
        return GE_Result_NotFound;
    auto& entries = (*owner)->Entries;
    auto functions = entries.Find(token)->Functions;
    ManagedTagListeners::Owners.Erase(token);
    entries.Erase(token);
    functions.Ended(functions.User);
    return GE_Result_Ok;
}
catch (...) { return GE_Result_Fail; }
