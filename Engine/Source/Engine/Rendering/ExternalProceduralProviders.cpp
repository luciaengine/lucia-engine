#include "Engine/Rendering/ExternalProceduralProviders.h"

#include <algorithm>
#include <mutex>
#include <utility>

namespace GameEngine::Engine::Renderer
{
namespace
{

template <typename TCallback>
struct NamedProvider
{
    std::string Id;
    TCallback Callback;
};

struct ProviderRegistry
{
    std::mutex Mutex;
    std::vector<NamedProvider<ExternalCpuMeshResolver>> CpuMeshProviders;
    std::vector<NamedProvider<ExternalSurfaceBlendInstanceCollector>> SurfaceBlendProviders;
};

ProviderRegistry& Registry()
{
    static ProviderRegistry s_Registry;
    return s_Registry;
}

template <typename TList, typename TCallback>
void RegisterProvider(TList& list, std::string_view providerId, TCallback callback)
{
    if (providerId.empty() || !callback)
        return;
    for (auto& entry : list)
    {
        if (entry.Id == providerId)
        {
            entry.Callback = std::move(callback);
            return;
        }
    }
    list.push_back({std::string(providerId), std::move(callback)});
}

template <typename TList>
void UnregisterProvider(TList& list, std::string_view providerId)
{
    std::erase_if(list, [providerId](const auto& entry) { return entry.Id == providerId; });
}

} // namespace

void RegisterExternalCpuMeshProvider(std::string_view providerId, ExternalCpuMeshResolver resolver)
{
    auto& reg = Registry();
    std::lock_guard<std::mutex> lock(reg.Mutex);
    RegisterProvider(reg.CpuMeshProviders, providerId, std::move(resolver));
}

void UnregisterExternalCpuMeshProvider(std::string_view providerId)
{
    auto& reg = Registry();
    std::lock_guard<std::mutex> lock(reg.Mutex);
    UnregisterProvider(reg.CpuMeshProviders, providerId);
}

bool ResolveExternalCpuMesh(ECS::World& world, ECS::EntityHandle entity, ExternalProceduralMeshInfo& outInfo)
{
    outInfo = {};
    if (!entity.IsValid())
        return false;
    std::vector<ExternalCpuMeshResolver> snapshot;
    {
        auto& reg = Registry();
        std::lock_guard<std::mutex> lock(reg.Mutex);
        snapshot.reserve(reg.CpuMeshProviders.size());
        for (const auto& entry : reg.CpuMeshProviders)
            snapshot.push_back(entry.Callback);
    }
    for (const auto& resolver : snapshot)
    {
        ExternalProceduralMeshInfo candidate{};
        if (resolver && resolver(world, entity, candidate) && candidate.CpuMesh != nullptr)
        {
            outInfo = candidate;
            return true;
        }
    }
    return false;
}

void RegisterExternalSurfaceBlendInstanceProvider(std::string_view providerId,
                                                  ExternalSurfaceBlendInstanceCollector collector)
{
    auto& reg = Registry();
    std::lock_guard<std::mutex> lock(reg.Mutex);
    RegisterProvider(reg.SurfaceBlendProviders, providerId, std::move(collector));
}

void UnregisterExternalSurfaceBlendInstanceProvider(std::string_view providerId)
{
    auto& reg = Registry();
    std::lock_guard<std::mutex> lock(reg.Mutex);
    UnregisterProvider(reg.SurfaceBlendProviders, providerId);
}

void CollectExternalSurfaceBlendInstances(ECS::World& world, std::vector<ExternalSurfaceBlendInstance>& outInstances)
{
    std::vector<ExternalSurfaceBlendInstanceCollector> snapshot;
    {
        auto& reg = Registry();
        std::lock_guard<std::mutex> lock(reg.Mutex);
        snapshot.reserve(reg.SurfaceBlendProviders.size());
        for (const auto& entry : reg.SurfaceBlendProviders)
            snapshot.push_back(entry.Callback);
    }
    for (const auto& collector : snapshot)
    {
        if (collector)
            collector(world, outInstances);
    }
}

} // namespace GameEngine::Engine::Renderer
