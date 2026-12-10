#include "Scripting/ManagedSystemBridge.h"

#include "Scripting/ManagedRunnerLink.h"
#ifdef __EMSCRIPTEN__
#include "ECS/World.h"
#include "Logger/Logger.h"
#endif

#include <utility>

#if defined(GE_MOBILE_MANAGED_GAME)
extern "C" int ge_scripts_initialize(uint64_t worldHandle);
extern "C" int ge_scripts_tick(float deltaTime);
extern "C" int ge_scripts_shutdown();
#endif

namespace GameEngine
{

#if defined(GE_MOBILE_MANAGED_GAME)
namespace
{
bool ResolveMobileStaticExports(ManagedRunnerLink::InitializeFn& initialize,
                                ManagedRunnerLink::TickFn& tick,
                                ManagedRunnerLink::ShutdownFn& shutdown)
{
    initialize = ge_scripts_initialize;
    tick = ge_scripts_tick;
    shutdown = ge_scripts_shutdown;
    return true;
}
} // namespace
#endif

ManagedSystemBridge::ManagedSystemBridge(std::unique_ptr<ManagedRunnerLink> link)
    : m_Link(std::move(link))
{
}

#ifdef __EMSCRIPTEN__
ManagedSystemBridge::ManagedSystemBridge(int (*initialize)(uint64_t), int (*tick)(float), int (*shutdown)())
    : m_WebInitialize(initialize)
    , m_WebTick(tick)
    , m_WebShutdown(shutdown)
{
}
#endif

ManagedSystemBridge::~ManagedSystemBridge()
{
#ifdef __EMSCRIPTEN__
    if (m_WebInitialized && m_WebShutdown)
    {
        int result = m_WebShutdown();
        if (result != 0)
            Logger::Log::Warning("[ManagedSystemBridge] NativeShutdown returned {}", result);
    }
#endif
}

void ManagedSystemBridge::Update(ECS::World& world, float32 deltaTime)
{
#ifdef __EMSCRIPTEN__
    if (!m_Link)
    {
        if (m_WebFailed || !m_WebInitialize || !m_WebTick)
            return;

        if (!m_WebInitialized)
        {
            auto worldHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&world));
            int result = m_WebInitialize(worldHandle);
            if (result != 0)
            {
                Logger::Log::Error("[ManagedSystemBridge] NativeInitialize returned {}", result);
                m_WebFailed = true;
                return;
            }
            m_WebInitialized = true;
        }

        int result = m_WebTick(deltaTime);
        if (result != 0)
        {
            Logger::Log::Error("[ManagedSystemBridge] NativeTick returned {}", result);
        }
        else if (!m_WebLoggedFirstTick)
        {
            m_WebLoggedFirstTick = true;
            Logger::Log::Info("[ManagedSystemBridge] First GameSystemRunner tick completed (mode=Mono WebAssembly AOT)");
        }
        return;
    }
#endif
    m_Link->Tick(world, deltaTime);
}

void ManagedSystemBridge::SetEnabled(bool enable)
{
    if (enable)
    {
        if (m_Link)
            m_Link->RetryAfterFailure();
#ifdef __EMSCRIPTEN__
        else
            m_WebFailed = false;
#endif
    }
    ISystem::SetEnabled(enable);
}

void AddManagedSystemBridge(ECS::SystemManager& systems, ManagedRunnerOwner owner)
{
#if defined(GE_MOBILE_MANAGED_GAME)
    systems.AddSystem<ManagedSystemBridge>(
        std::make_unique<ManagedRunnerLink>(owner, &ResolveMobileStaticExports, &ResolveMobileStaticExports));
#else
    systems.AddSystem<ManagedSystemBridge>(std::make_unique<ManagedRunnerLink>(owner));
#endif
}

} // namespace GameEngine
