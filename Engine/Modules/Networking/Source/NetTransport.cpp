// Transport interface and URI registry adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Networking/NetTransport.h"

#include "Networking/LoopbackTransport.h"
#include "Networking/UdpTransport.h"
#include "Types/FlatMap.h"

#include <mutex>
#include <string>

namespace GameEngine::Networking
{
namespace
{

struct RegistryState
{
    std::mutex Mutex;
    FlatMap<std::string, NetTransportFactory> Factories;
    bool BuiltinsRegistered = false;
};

RegistryState& GetRegistry()
{
    static RegistryState s_State;
    return s_State;
}

void EnsureBuiltinsLocked(RegistryState& state)
{
    if (state.BuiltinsRegistered)
        return;
    state.BuiltinsRegistered = true;
    state.Factories.InsertOrAssign("loopback", []() { return CreateLoopbackTransport(); });
    state.Factories.InsertOrAssign("udp", []() { return CreateUdpTransport(); });
}

} // namespace

void RegisterNetTransport(std::string_view scheme, NetTransportFactory factory)
{
    if (scheme.empty() || !factory)
        return;
    RegistryState& state = GetRegistry();
    const std::lock_guard<std::mutex> lock(state.Mutex);
    EnsureBuiltinsLocked(state);
    state.Factories.InsertOrAssign(std::string(scheme), std::move(factory));
}

std::unique_ptr<INetTransport> CreateNetTransport(std::string_view address,
                                                  std::string_view* outEndpoint)
{
    const size_t sep = address.find("://");
    const std::string_view scheme = sep == std::string_view::npos ? std::string_view("udp")
                                                                  : address.substr(0, sep);
    const std::string_view endpoint = sep == std::string_view::npos ? address
                                                                    : address.substr(sep + 3u);
    if (outEndpoint != nullptr)
        *outEndpoint = endpoint;

    NetTransportFactory factory;
    {
        RegistryState& state = GetRegistry();
        const std::lock_guard<std::mutex> lock(state.Mutex);
        EnsureBuiltinsLocked(state);
        if (NetTransportFactory* found = state.Factories.Find(std::string(scheme)))
            factory = *found;
    }
    return factory ? factory() : nullptr;
}

} // namespace GameEngine::Networking
