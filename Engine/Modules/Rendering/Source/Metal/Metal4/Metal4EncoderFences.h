#pragma once

#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"

#include <Metal/Metal.hpp>

#include <cstdint>
#include <vector>

namespace GameEngine::Rendering
{

class Metal4Context;
struct Metal4Recording;
struct ResourceBarrier;

/// Orders the encoders of one Metal 4 command list by fences instead of queue barriers. Each encoder
/// updates its own fence when it ends. A barrier on a resource becomes fence waits on the encoders of
/// this list that wrote it, and also on those that read it when the later work writes, so independent
/// passes still overlap. A queue barrier waits for all earlier work of the queue instead.
///
/// The users of a resource are the encoders of the pass after a barrier that run a stage of the
/// barrier's destination; a pass ends at the first barrier after a command. Copies, fills, clears and
/// attachments record their writes. Work of earlier lists is ordered by the barrier that ends every
/// list (EndList). The indirect-count translation encoder takes part like any other encoder. A queue
/// barrier is used in one case only: a write with no recorded writer once the list has run commands (a
/// shader wrote without a barrier into a write state).
class Metal4EncoderFences
{
  public:
    explicit Metal4EncoderFences(Metal4Context& context);

    /// Starts tracking for a new recording. The recording keeps the fences until it completes.
    void Begin(Metal4Recording& recording);
    /// Encodes at the end of `commandBuffer` a barrier that holds all later work of the queue until
    /// the work of this list completes. Then stops tracking. Call after the last encoder ends.
    void EndList(MTL4::CommandBuffer* commandBuffer);

    /// Records the users and the fence waits of `barrier`. True when fences order the barrier; false
    /// when the caller must issue a queue barrier.
    bool Order(const ResourceBarrier& barrier, MTL::Stages destinationStages);

    /// Records that the open encoder writes `buffer` or `texture` without a barrier into a write
    /// state, such as a copy destination or a render-pass attachment.
    void RecordWrite(BufferHandle buffer);
    void RecordWrite(TextureHandle texture);

    /// Gives the new encoder its fence. Call once, right after the encoder is created.
    void BeginEncoder();
    /// Encodes the fence update of the open encoder. Call right before endEncoding.
    void EndEncoder(MTL4::CommandEncoder* encoder, MTL::Stages encoderStages);
    /// Before a command in the open encoder: records it as a user of the resources in a use phase and
    /// encodes the fence waits for the stages `encoderStages` that the encoder runs.
    void Flush(MTL4::CommandEncoder* encoder, MTL::Stages encoderStages);

  private:
    static constexpr uint32_t kNoEncoder = UINT32_MAX;

    // A resource in the pass after its barrier: every encoder of the pass that runs one of `Stages`
    // reads the resource, or writes it when `Writes` is true, after the encoders `WaitOn` finish.
    struct ActiveUse
    {
        uint64_t Key;
        MTL::Stages Stages;
        bool Writes;
        std::vector<uint32_t> WaitOn;
        uint32_t LastEncoder;
    };
    // The encoders of this list that used a resource since its last write barrier.
    struct Users
    {
        std::vector<uint32_t> Writers;
        std::vector<uint32_t> Readers;
    };
    struct WaitedFence
    {
        MTL::Fence* Fence;
        MTL::Stages Stages;
    };

    static uint64_t KeyOf(const ResourceBarrier& barrier);
    void RecordWrite(uint64_t key);
    void AddUser(const ActiveUse& use);

    Metal4Context& m_Context;
    Metal4Recording* m_Recording = nullptr;
    uint32_t m_OpenEncoder = kNoEncoder;
    FlatMap<uint64_t, Users> m_Users;
    std::vector<ActiveUse> m_ActiveUses;
    std::vector<WaitedFence> m_WaitedFences; // scratch of Flush
    bool m_CommandsSinceBarrier = false;
    bool m_CommandsInList = false;
    // GE_METAL_DISABLE_ENCODER_FENCES: BeginEncoder tracks nothing; no encoder updates a fence and
    // Flush encodes no waits, so the command buffer orders the encoders implicitly.
    bool m_DisableFences = false;
};

} // namespace GameEngine::Rendering
