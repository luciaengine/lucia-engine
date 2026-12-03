#include "StaticMeshletHistory.h"
#include "Core/DebugMetrics.h"
#include "Rendering/Core/PassPhase.h"

#include <cstring>
#include <format>

namespace GameEngine::Engine::Renderer
{
using namespace Rendering;
namespace RG = Rendering::RenderGraph;
namespace
{
constexpr std::array kCounters{"Meshlets.Candidates", "Meshlets.Visible", "Meshlets.RejectedTriangles",
                               "Meshlets.HistoryMisses", "Meshlets.Submitted", "Meshlets.LateSubmitted"};
constexpr size_t kHistorySlots = 65536; // visibility.glsl hashes into the same table.
constexpr size_t kCounterBytes = kCounters.size() * sizeof(uint32_t);
BufferDesc ReadbackDesc()
{
    BufferDesc desc{};
    desc.size = kCounterBytes;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::Readback;
    desc.flags = BufferCreateFlags::PersistentlyMapped;
    return desc;
}
}

StaticMeshletHistory::StaticMeshletHistory() : m_Readback(ReadbackDesc(), "StaticMeshlets.Readback.")
{
    for (const char* counter : kCounters)
        Debug::DebugMetrics::Get().RegisterMonitor(counter, Debug::MonitorType::Quantity);
}
StaticMeshletHistory::~StaticMeshletHistory() { m_Readback.Destroy(m_Device); }

TemporalMeshletFrame* StaticMeshletHistory::Begin(RG::RGFrame& frame, ViewId view, const CameraData& camera,
    uint32_t width, uint32_t height, uint64_t geometryRevision, uint64_t releasedSlots)
{
    m_Device = frame.Device();
    auto& previous = m_Views.GetOrInsert(view);
    auto* state = frame.AllocatePassData<TemporalMeshletFrame>();
    BufferDesc desc{};
    desc.size = kHistorySlots * sizeof(uint32_t);
    desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::ShaderDeviceAddress | BufferUsage::TransferDst);
    const auto index = frame.FrameIndex() & 1u;
    bool fresh = false;
    state->Previous = frame.ImportPersistentBuffer(std::format("Meshlet.History.{}.{}", view, 1u - index).c_str(), desc, &fresh);
    if (fresh)
        frame.AddBufferZeroInit(state->Previous, "Meshlet.HistoryInit");
    bool currentFresh = false;
    state->Current = frame.ImportPersistentBuffer(std::format("Meshlet.History.{}.{}", view, index).c_str(), desc, &currentFresh);
    if (currentFresh)
        frame.AddBufferZeroInit(state->Current, "Meshlet.HistoryInit");
    desc.size = kCounterBytes;
    desc.usage |= static_cast<uint32_t>(BufferUsage::TransferSrc);
    state->Statistics = frame.ImportPersistentBuffer(std::format("Meshlet.Statistics.{}", view).c_str(), desc);
    if (!state->Previous.IsValid() || !state->Current.IsValid() || !state->Statistics.IsValid())
        return nullptr;
    frame.AddBufferZeroInit(state->Statistics, "Meshlet.ClearCounters");
    // A changed non-jittered camera is a conservative cut. The late test uses the
    // jittered raster camera and current-frame depth, including on a history miss.
    if (!fresh && previous.Frame + 1 == frame.FrameIndex() && previous.Width == width && previous.Height == height &&
        previous.GeometryRevision == geometryRevision && previous.ReleasedSlots == releasedSlots &&
        std::memcmp(&previous.Camera.viewProj, &camera.viewProj, sizeof(camera.viewProj)) == 0 &&
        std::memcmp(previous.Camera.renderOriginSector, camera.renderOriginSector, sizeof(camera.renderOriginSector)) == 0)
        state->PreviousEpoch = previous.Epoch;
    if (++m_Epoch == 0)
        ++m_Epoch;
    state->CurrentEpoch = m_Epoch;
    previous = {camera, frame.FrameIndex(), geometryRevision, releasedSlots, width, height, m_Epoch, previous.Counters};
    return state;
}

void StaticMeshletHistory::PublishCounters() const
{
    std::array<uint64_t, kCounters.size()> totals{};
    for (const auto& entry : m_Views)
        for (size_t counter = 0; counter < totals.size(); ++counter)
            totals[counter] += entry.second.Counters[counter];
    for (size_t counter = 0; counter < totals.size(); ++counter)
        Debug::DebugMetrics::Get().PushSample(kCounters[counter], static_cast<float>(totals[counter]));
}

void StaticMeshletHistory::SkipView(ViewId view)
{
    if (m_Views.Erase(view))
    {
        m_Readback.DropPendings(view);
        PublishCounters();
    }
}

void StaticMeshletHistory::ReadStatistics(RG::RGFrame& frame, ViewId view, const TemporalMeshletFrame& state)
{
    auto& counts = m_Views.GetOrInsert(view).Counters;
    if (m_Readback.ReadNewestInto(m_Device, view, counts.data(), sizeof(counts)))
        PublishCounters();
    const auto slot = m_Readback.BeginWrite(m_Device, frame, view);
    if (!slot.IsValid())
        return;
    frame.AddPass("Meshlet.ReadCounters", PassPhase::kDefault,
        [&](RG::RGPassBuilder& pass) { pass.Read(state.Statistics, RG::RGBufferRead::CopySrc); pass.PreventCulling(); },
        [this, view, slot, statistics = state.Statistics](RG::RGContext& ctx)
        {
            ctx.Cmd->CopyBuffer(ctx.GetBuffer(statistics), slot, kCounterBytes);
            m_Readback.RecordResolve(view, ctx.Cmd, slot);
        });
}
void StaticMeshletHistory::OnFrameSubmittedRG(RG::RGFrame& frame, const IDevice::GpuSyncToken& token)
{
    m_Readback.OnFrameSubmitted(frame, token);
}
void StaticMeshletHistory::OnFrameStreamRetiredRG(RG::RGFrame& frame) { m_Readback.OnFrameStreamRetired(frame); }
void StaticMeshletHistory::OnViewReleased(ViewId view)
{
    m_Readback.DestroyView(m_Device, view);
    SkipView(view);
}
void StaticMeshletHistory::OnDeviceRebuilt(IDevice* device)
{
    m_Readback.Destroy(device);
    m_Views.Clear();
    PublishCounters();
    m_Device = device;
}
}
