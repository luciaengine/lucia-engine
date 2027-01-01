#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine
{
namespace Rendering
{
namespace RenderGraph
{
class RGFrame;
struct RGTexture;
}
}
namespace UI
{
class UITextureSpace;
}

namespace Editor
{
/// A request completes on the editor thread. An empty image means that Play
/// ended or the Game View did not render a new frame before the deadline.
struct GameViewSnapshot
{
    bool Ready = false;
    uint64_t Frame = 0;
    std::vector<uint8_t> Jpeg;
};

/// One nonblocking readback at a time, shared by requests for the same frame.
/// The only producer is a visible Game View with a fresh camera output.
class GameViewSnapshots
{
public:
    using Request = std::shared_ptr<const GameViewSnapshot>;
    Request RequestFrame();
    void Update(bool playing);
    bool WantsFrame() const;
    void BeginReadbackRG(Rendering::RenderGraph::RGFrame& frame, Rendering::RenderGraph::RGTexture source,
                         UI::UITextureSpace space);

private:
    struct Pending;
    using Clock = std::chrono::steady_clock;
    std::shared_ptr<Pending> m_Pending;
    std::weak_ptr<GameViewSnapshot> m_Next;
    Clock::time_point m_Deadline{};
    bool m_Playing = false;
};
} // namespace Editor
} // namespace GameEngine
