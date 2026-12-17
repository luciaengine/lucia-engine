#include "ForestPlacementSession.h"

#include "Engine/Rendering/Forest/ForestSplatCells.h"
#include "FileSystem/SharedFileRead.h"
#include "Core/Engine.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Engine/Rendering/Impostors/ImpostorAtlasCache.h"
#include "PageStreaming/Placement/PackedPlacementStore.h"
#include "Rendering/Core/Device.h"

#include <array>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace Rendering;

ForestPlacementSession::~ForestPlacementSession()
{
    Reset(false);
}

void ForestPlacementSession::Reset(bool deviceRebuilt)
{
    Stream.reset();
    CountSample = {};
    LastStages.reset();
    DetailPlanEpoch.reset();
    if (Device && !deviceRebuilt)
    {
        for (const auto buffer : {Indices, Slots, ArchiveCards, SplatCells, SplatIndices, CoarseSplatCells, CoarseSplatIndices})
            if (buffer.IsValid())
                Device->DestroyBuffer(buffer);
    }
    Indices = {};
    Slots = {};
    ArchiveCards = {};
    ArchiveRead = {};
    ArchivePlacementCount = 0;
    ArchiveCardsUnavailable = false;
    ArchiveCull = {};
    SplatCells = {};
    SplatIndices = {};
    CoarseSplatCells = {};
    CoarseSplatIndices = {};
    Cull = {};
    ShadowCulls = {};
    Graph = nullptr;
    Declared = {};
    Planned = {};
    PlanReady = false;
    ShaderRequested = false;
    ShaderAvailable = false;
    EmittedDetails = false;
    EmittedNearMeshes = false;
    EmittedShadows = false;
    WantsCard = false;
    Card.reset();
    NearDemand.clear();
    NearOwners.clear();
    PendingNearOwners.clear();
    PendingNearFrame = {};
}

namespace
{
constexpr auto kCardIndices = []
{
    constexpr std::array<uint16, 6> kCorners{0, 1, 2, 2, 1, 3};
    std::array<uint16, kImpostorStripIndexCount> indices{};
    for (uint16 strip = 0; strip < kImpostorStripCount; ++strip)
        for (size_t index = 0; index < kCorners.size(); ++index)
            indices[strip * kCorners.size() + index] = static_cast<uint16>(4u * strip + kCorners[index]);
    return indices;
}();
// Two triangles over the four corner vertices of one splat disk.
constexpr std::array<uint16, 6> kSplatCorners{0, 1, 2, 0, 2, 3};
constexpr uint32 kSplatVertices = 4;

BufferHandle CreateFilledBuffer(IDevice& device, uint32 usage, std::span<const std::byte> bytes, const char* name,
                                BufferMemoryUsage memoryUsage = BufferMemoryUsage::DeviceLocal)
{
    BufferDesc desc{.size = bytes.size(), .usage = usage | static_cast<uint32>(BufferUsage::TransferDst),
                    .memoryUsage = memoryUsage, .debugName = name};
    if (memoryUsage == BufferMemoryUsage::UploadDeviceLocalPreferred)
        desc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle buffer = device.CreateBuffer(desc);
    if (buffer.IsValid())
        device.UpdateBuffer(buffer, 0, bytes.size(), bytes.data());
    return buffer;
}

BufferHandle CreateIndexBuffer(IDevice& device, const ForestSplatCells* splats)
{
    constexpr auto kIndexUsage = static_cast<uint32>(BufferUsage::Index);
    if (!splats)
        return CreateFilledBuffer(device, kIndexUsage, std::as_bytes(std::span(kCardIndices)), "Forest.CardIndices");
    std::vector<uint16> indices;
    indices.reserve(splats->Cells.size() * kSplatCorners.size());
    for (uint32 cell = 0; cell < splats->Cells.size(); ++cell)
        for (const uint16 corner : kSplatCorners)
            indices.push_back(static_cast<uint16>(cell * kSplatVertices + corner));
    return CreateFilledBuffer(device, kIndexUsage, std::as_bytes(std::span(indices)), "Forest.SplatIndices");
}
} // namespace

bool ForestPlacementSession::EnsureArchiveCards(IDevice& device)
{
    if (ArchiveCards.IsValid())
        return true;
    if (ArchiveCardsUnavailable)
        return false;
    const auto pages = Placements->Store().Pages();
    if (pages.empty())
        return false;
    const uint32 count = pages.back().First + pages.back().Count;
    const uint64 bytes = uint64{count} * sizeof(PageStreaming::PackedPlacement);
    const auto limit = device.GetCapabilities().maxStorageBufferBindingSize;
    const auto first = Placements->Store().ReadRange(0);
    if (!first || pages.size() > ForestPlacementCull::kMaxPages ||
        (limit != 0 && bytes > limit) || bytes == 0)
    {
        ArchiveCardsUnavailable = true;
        LOG_WARNING("Forest camera-range cards exceed the device's archive limit: {}", Placements->Store().File().string());
        return false;
    }
    if (!ArchiveRead.IsValid())
    {
        auto& engine = EngineCore::GetInstance();
        if (!engine.IsInitialized())
            return false;
        if (!ArchiveCull.Initialize(device, false))
        {
            ArchiveCardsUnavailable = true;
            return false;
        }
        ArchiveRead = engine.GetJobSystem().Submit([placements = Placements, max = first->Offset + bytes]
        {
            const auto& store = placements->Store();
            auto file = std::make_shared<ByteBuffer>();
            if (!ReadFileBytesShared(store.File(), *file, max) || file->Size() != max)
                return std::shared_ptr<ByteBuffer>{};
            const std::span data(file->Data(), file->Size());
            for (uint32 page = 0; page < store.Pages().size(); ++page)
            {
                const auto range = store.ReadRange(page);
                if (!range || !store.VerifyPage(page, data.subspan(range->Offset, range->Bytes)))
                    return std::shared_ptr<ByteBuffer>{};
            }
            return file;
        }, JobSystem::JobPriority::Background);
        return false;
    }
    if (!ArchiveRead.IsDone())
        return false;
    std::shared_ptr<ByteBuffer> file;
    if (ArchiveRead.TryGetResult(file) && file)
        ArchiveCards = CreateFilledBuffer(device, static_cast<uint32>(BufferUsage::Storage),
            std::as_bytes(std::span(file->Data() + first->Offset, bytes)), "Forest.ArchiveCards");
    ArchiveRead = {};
    ArchivePlacementCount = ArchiveCards.IsValid() ? count : 0;
    ArchiveCardsUnavailable = !ArchiveCards.IsValid();
    if (ArchiveCardsUnavailable)
        LOG_WARNING("Forest camera-range cards could not read or upload archive: {}", Placements->Store().File().string());
    return ArchiveCards.IsValid();
}

uint32 ForestPlacementSession::TreeIndexCount() const
{
    return Splats ? static_cast<uint32>(Splats->Cells.size() * kSplatCorners.size())
                  : static_cast<uint32>(kCardIndices.size());
}

bool ForestPlacementSession::EnsureGpu(IDevice& device)
{
    Device = &device;
    if (!ShaderRequested)
    {
        ShaderRequested = true;
        ShaderAvailable = Cull.Initialize(device, Splats != nullptr);
        for (auto& cull : ShadowCulls)
            ShaderAvailable = ShaderAvailable && cull.Initialize(device, false);
    }
    if (!ShaderAvailable)
        return false;
    if (!Slots.IsValid())
    {
        constexpr size_t kSlotBytes = PageStreaming::PackedPlacementStore::kPlacementsPerPage *
                                      sizeof(PageStreaming::PackedPlacement);
        const BufferDesc desc{.size = Placements->SlotCount() * kSlotBytes,
            .usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
            .memoryUsage = BufferMemoryUsage::DeviceLocal, .debugName = "Forest.PlacementSlots"};
        Slots = device.CreateBuffer(desc);
    }
    if (!Indices.IsValid())
        Indices = CreateIndexBuffer(device, nullptr);
    if (Splats && !SplatIndices.IsValid())
        SplatIndices = CreateIndexBuffer(device, Splats.get());
    if (Splats && !SplatCells.IsValid())
        SplatCells = CreateFilledBuffer(device, static_cast<uint32>(BufferUsage::Storage),
                                        std::as_bytes(std::span(Splats->Cells)), "Forest.SplatCells",
                                        BufferMemoryUsage::UploadDeviceLocalPreferred);
    if (CoarseSplats && !CoarseSplatIndices.IsValid())
        CoarseSplatIndices = CreateIndexBuffer(device, CoarseSplats.get());
    if (CoarseSplats && !CoarseSplatCells.IsValid())
        CoarseSplatCells = CreateFilledBuffer(device, static_cast<uint32>(BufferUsage::Storage),
            std::as_bytes(std::span(CoarseSplats->Cells)), "Forest.CoarseSplatCells",
            BufferMemoryUsage::UploadDeviceLocalPreferred);
    if (!Slots.IsValid() || !Indices.IsValid() || (Splats && (!SplatCells.IsValid() || !SplatIndices.IsValid())))
        return false;
    if (!Stream)
        Stream.emplace(Placements, Slots, Placements->SlotCount());
    return true;
}

} // namespace GameEngine::Engine::Renderer
