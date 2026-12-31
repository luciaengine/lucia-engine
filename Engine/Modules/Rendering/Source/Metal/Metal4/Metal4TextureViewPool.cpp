#include "Metal4TextureViewPool.h"

#include "Logger/Logger.h"

#include <objc/runtime.h>

namespace GameEngine::Rendering
{

Metal4TextureViewPool::~Metal4TextureViewPool()
{
    Shutdown();
}

bool Metal4TextureViewPool::Initialize(MTL::Device* device, uint32_t capacity, const char* label)
{
    Shutdown();
    if (device == nullptr || capacity == 0)
        return false;

    const bool hasPoolApi = class_respondsToSelector(object_getClass(reinterpret_cast<id>(device)),
                                                     sel_registerName("newTextureViewPoolWithDescriptor:error:"));
    if (!hasPoolApi)
        return false;

    MTL::ResourceViewPoolDescriptor* desc = MTL::ResourceViewPoolDescriptor::alloc()->init();
    if (desc == nullptr)
        return false;
    desc->setResourceViewCount(capacity);
    if (label != nullptr && label[0] != '\0')
        desc->setLabel(NS::String::string(label, NS::UTF8StringEncoding));

    NS::Error* error = nullptr;
    MTL::TextureViewPool* pool = device->newTextureViewPool(desc, &error);
    desc->release();
    if (pool == nullptr)
    {
        Logger::Log::Warning("Metal4TextureViewPool: failed to create view pool ({} slots): {}", capacity,
                             error != nullptr ? error->localizedDescription()->utf8String() : "unknown error");
        return false;
    }

    m_Pool = pool;
    m_Capacity = capacity;
    m_BaseResourceID = m_Pool->baseResourceID()._impl;
    return true;
}

void Metal4TextureViewPool::Shutdown()
{
    if (m_Pool != nullptr)
    {
        m_Pool->release();
        m_Pool = nullptr;
    }
    m_Capacity = 0;
    m_BaseResourceID = 0;
}

uint64_t Metal4TextureViewPool::SetTextureView(uint32_t index, const MTL::Texture* texture)
{
    if (m_Pool == nullptr || texture == nullptr || index >= m_Capacity)
        return 0;
    return m_Pool->setTextureView(texture, index)._impl;
}

uint64_t Metal4TextureViewPool::SetTextureView(uint32_t index, const MTL::Texture* texture,
                                               const MTL::TextureViewDescriptor* descriptor)
{
    if (m_Pool == nullptr || texture == nullptr || descriptor == nullptr || index >= m_Capacity)
        return 0;
    return m_Pool->setTextureView(texture, descriptor, index)._impl;
}

bool Metal4TextureViewPool::CopyViewsFrom(const Metal4TextureViewPool& source, uint32_t sourceStart, uint32_t count,
                                          uint32_t destStart)
{
    if (m_Pool == nullptr || source.m_Pool == nullptr || count == 0)
        return false;
    if (sourceStart > source.m_Capacity || count > source.m_Capacity - sourceStart)
        return false;
    if (destStart > m_Capacity || count > m_Capacity - destStart)
        return false;
    m_Pool->copyResourceViewsFromPool(source.m_Pool, NS::Range::Make(sourceStart, count), destStart);
    return true;
}

} // namespace GameEngine::Rendering
