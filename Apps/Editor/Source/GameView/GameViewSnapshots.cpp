#include "GameView/GameViewSnapshots.h"

#include "Core/Engine.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Collaboration/Session/SessionDirections.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "UI/UITextureSpace.h"

#include <algorithm>
#include <utility>

namespace GameEngine::Editor
{
namespace
{
constexpr auto kDeadline = std::chrono::seconds(2);

std::vector<uint8_t> EncodePreview(const Rendering::ViewReadbackResult& frame, UI::UITextureSpace space)
{
    auto pixels = Rendering::ReadbackToRgba8Srgb(frame, space);
    if (pixels.empty())
        return {};
    // The final game image is opaque. The pipeline can use alpha for data,
    // which must not give any tap less weight during the reduction.
    for (size_t i = 3; i < pixels.size(); i += 4)
        pixels[i] = 255;

    return EncodeSessionPreview(std::move(pixels), frame.width, frame.height);
}
} // namespace

struct GameViewSnapshots::Pending
{
    std::weak_ptr<GameViewSnapshot> Target;
    Clock::time_point Deadline;
    UI::UITextureSpace Space = UI::UITextureSpace::DisplayLinearSdr();
    std::shared_ptr<Rendering::RGReadbackTicket> Ticket;
    JobSystem::TaskHandle Task;
    std::shared_ptr<std::vector<uint8_t>> Encoded;
};

GameViewSnapshots::Request GameViewSnapshots::RequestFrame()
{
    if (!m_Playing)
        return {};
    if (const auto next = m_Next.lock())
        return next;

    auto next = std::make_shared<GameViewSnapshot>();
    m_Next = next;
    m_Deadline = Clock::now() + kDeadline;
    return next;
}

bool GameViewSnapshots::WantsFrame() const
{
    return m_Playing && !m_Pending && !m_Next.expired();
}

void GameViewSnapshots::BeginReadbackRG(Rendering::RenderGraph::RGFrame& frame,
                                        Rendering::RenderGraph::RGTexture source, UI::UITextureSpace space)
{
    if (!WantsFrame() || !source.IsValid())
        return;
    auto next = m_Next.lock();
    if (!next)
        return;
    const auto& desc = frame.Graph().ResourceDesc(source.Id);
    if (static_cast<uint64_t>(desc.Width) * desc.Height > 4096u * 2304u || desc.SampleCount > 1)
        return;
    auto ticket = Rendering::RequestTextureReadbackRG(frame.Device(), frame, source, "GameView.Snapshot");
    if (!ticket)
        return;
    next->Frame = frame.FrameIndex();
    m_Pending = std::make_shared<Pending>();
    m_Pending->Ticket = std::move(ticket);
    m_Pending->Target = next;
    m_Pending->Space = space;
    m_Pending->Deadline = m_Deadline;
    m_Next.reset();
}

void GameViewSnapshots::Update(bool playing)
{
    m_Playing = playing;
    if (!m_Pending && m_Next.expired())
        return;
    const auto now = Clock::now();
    if (!playing || now >= m_Deadline)
    {
        if (auto request = m_Next.lock())
            request->Ready = true;
        m_Next.reset();
    }
    if (!m_Pending)
        return;

    auto& pending = *m_Pending;
    const auto request = pending.Target.lock();
    if (!request || !playing || now >= pending.Deadline)
    {
        if (pending.Ticket)
            pending.Ticket->Cancel();
    }
    else if (pending.Ticket)
    {
        Rendering::ViewReadbackResult result;
        if (pending.Ticket->TryGet(result))
        {
            pending.Ticket.reset();
            pending.Encoded = std::make_shared<std::vector<uint8_t>>();
            pending.Task = EngineCore::GetInstance().GetJobSystem().Submit(
                [space = pending.Space, output = pending.Encoded, result = std::move(result)] {
                    *output = EncodePreview(result, space);
                }, JobSystem::JobPriority::Background);
            return;
        }
        if (!pending.Ticket->IsConsumed())
            return;
    }
    else
    {
        if (!pending.Task.IsDone())
            return;
        request->Jpeg = std::move(*pending.Encoded);
    }
    if (request)
        request->Ready = true;
    m_Pending.reset();
}
} // namespace GameEngine::Editor
