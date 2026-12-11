#include "MetalIndirectCommandArena.h"

#include "MetalIndirectCount/MetalIndirectCountResources.h"

#include <algorithm>
#include <cstdlib>

namespace GameEngine
{
namespace Rendering
{

namespace
{
constexpr uint32_t kCommandRangeCapacity = 2040;
constexpr uint32_t kLargeCommandPageCapacity = 8 * kCommandRangeCapacity;
constexpr size_t kUploadPageBytes = 64 * 1024;
constexpr size_t kUploadAlignment = 16;

size_t AlignUp(size_t value, size_t alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}
} // namespace

MetalIndirectCommandArena::MetalIndirectCommandArena(MetalIndirectCountResources& resources)
    : m_Resources(resources),
      // Shader validation on macOS 26.5 requires indirect buffers below 2046 commands.
      m_LargePageCapacity(std::getenv("MTL_SHADER_VALIDATION") ? kCommandRangeCapacity : kLargeCommandPageCapacity)
{
}

MetalIndirectCommandArena::~MetalIndirectCommandArena()
{
    for (CommandPage& page : m_CommandPages)
    {
        page.Buffer->release();
    }
    for (UploadPage& page : m_UploadPages)
    {
        page.Buffer->release();
    }
}

MetalIndirectCommandArena::CommandRange MetalIndirectCommandArena::AllocateCommands(uint32_t count)
{
    while (m_CurrentCommandPage < m_CommandPages.size())
    {
        CommandPage& page = m_CommandPages[m_CurrentCommandPage];
        if (page.Used < page.Capacity)
        {
            const uint32_t first = page.Used;
            const uint32_t taken = std::min({count, kCommandRangeCapacity, page.Capacity - first});
            page.Used += taken;
            return CommandRange{page.Buffer, first, taken};
        }
        ++m_CurrentCommandPage;
    }
    if (m_CommandPageRefused)
    {
        return CommandRange{};
    }
    // A large page backs several independent translation dispatch ranges.
    uint32_t capacity = count >= m_LargePageCapacity ? m_LargePageCapacity : kCommandRangeCapacity;
    MTL::IndirectCommandBuffer* buffer = m_Resources.CreateCommandPage(capacity);
    if (buffer == nullptr && capacity > kCommandRangeCapacity)
    {
        capacity = kCommandRangeCapacity;
        buffer = m_Resources.CreateCommandPage(capacity);
    }
    if (buffer == nullptr)
    {
        m_CommandPageRefused = true;
        return CommandRange{};
    }
    const uint32_t taken = std::min(count, kCommandRangeCapacity);
    m_CommandPages.push_back(CommandPage{buffer, capacity, taken});
    m_CurrentCommandPage = m_CommandPages.size() - 1;
    return CommandRange{buffer, 0, taken};
}

void MetalIndirectCommandArena::ReuseCommands()
{
    for (CommandPage& page : m_CommandPages)
    {
        page.Used = 0;
    }
    m_CurrentCommandPage = 0;
    m_CommandPageRefused = false;
    m_UploadPageRefused = false;
}

MetalIndirectCommandArena::UploadRange MetalIndirectCommandArena::AllocateUpload(size_t bytes)
{
    const size_t alignedBytes = AlignUp(bytes, kUploadAlignment);
    while (m_CurrentUploadPage < m_UploadPages.size())
    {
        UploadPage& page = m_UploadPages[m_CurrentUploadPage];
        if (page.Buffer->length() - page.Used >= alignedBytes)
        {
            const size_t offset = page.Used;
            page.Used += alignedBytes;
            return UploadRange{page.Buffer, offset, static_cast<uint8_t*>(page.Buffer->contents()) + offset,
                               page.Buffer->gpuAddress() + offset};
        }
        ++m_CurrentUploadPage;
    }
    if (m_UploadPageRefused)
    {
        return UploadRange{};
    }
    MTL::Buffer* buffer = m_Resources.CreateUploadPage(std::max(kUploadPageBytes, alignedBytes));
    if (buffer == nullptr)
    {
        m_UploadPageRefused = true;
        return UploadRange{};
    }
    m_UploadPages.push_back(UploadPage{buffer, alignedBytes});
    m_CurrentUploadPage = m_UploadPages.size() - 1;
    return UploadRange{buffer, 0, static_cast<uint8_t*>(buffer->contents()), buffer->gpuAddress()};
}

void MetalIndirectCommandArena::Reset()
{
    ReuseCommands();
    for (UploadPage& page : m_UploadPages)
    {
        page.Used = 0;
    }
    m_CurrentUploadPage = 0;
}

} // namespace Rendering
} // namespace GameEngine
