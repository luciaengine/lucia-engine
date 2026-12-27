#pragma once

#include "Mathematics/Vector3.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct RavineHandle;

namespace GameEngine::Ravine
{

enum class RavineState : std::uint8_t
{
    Uninitialized = 0,
    Initializing = 1,
    Ready = 2,
    Failed = 3,
};

struct RavineStats
{
    RavineState State = RavineState::Uninitialized;
    std::uint8_t ProgressPercent = 0u;
    std::string Stage;
    std::string LastError;
    float LatencyMs = 0.0f;
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    bool ZeroCopyActive = false;
};

struct RavineRenderRequest
{
    std::uint64_t ViewKey = 0u;
    Mathematics::Vector3 Eye{};
    Mathematics::Vector3 Forward{0.0f, 0.0f, -1.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float FovYRad = 1.04719755f;
    float DtSeconds = 0.016f;
    std::uint32_t Width = 640u;
    std::uint32_t Height = 360u;
    bool IncludeSky = true;
    bool UpstreamFilmic = false;
    bool RenderPreview = false;
    float ExposureScale = 1.0f;
};

struct RavineNativeTexturePair
{
    void* Device = nullptr;
    void* Queue = nullptr;
    void* HdrTexture = nullptr;
    void* DepthTexture = nullptr;
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
};

class RavineSession : public std::enable_shared_from_this<RavineSession>
{
public:
    RavineSession();
    ~RavineSession();
    RavineSession(const RavineSession&) = delete;
    RavineSession& operator=(const RavineSession&) = delete;

    // Returns a shared RavineSession across Edit/Play worlds so Play Mode reuses the
    // generated gorge immediately and frees GPU state when the last world drops its ref.
    static std::shared_ptr<RavineSession> AcquireShared();

    // Starts async procedural generation and GPU upload via EngineCore's JobSystem.
    // Falls back to synchronous initialization when no JobSystem is active.
    void StartAsync(std::uint32_t width = 960u, std::uint32_t height = 540u);

    // Runs procedural generation and GPU initialization synchronously (tests / tools).
    bool InitializeSync(std::uint32_t width = 960u, std::uint32_t height = 540u, std::string* outError = nullptr);

    void Shutdown();

    RavineState State() const noexcept { return m_State.load(std::memory_order_acquire); }
    bool IsReady() const noexcept { return State() == RavineState::Ready; }
    RavineStats GetStats() const;

    void ResetTemporal(float timeSeconds = 0.0f);

    bool RenderHdrAndDepth(const RavineRenderRequest& req,
                           std::vector<std::uint8_t>& outHdrRgba16f,
                           std::vector<std::uint8_t>& outDepthR32f,
                           std::vector<std::uint8_t>* outPreviewRgba8 = nullptr);

    bool RenderGpuOnly(const RavineRenderRequest& req,
                       RavineNativeTexturePair& outPair);

    void WaitIdle();
    void SetZeroCopyActive(bool active) noexcept { m_ZeroCopyActive.store(active, std::memory_order_release); }
    float ConsumeFrameDt(std::uint32_t frameIndex, float dtSeconds) noexcept;

    float SampleBedHeight(float x, float z) const;
    float SampleStoneSdf(float x, float y, float z) const;

private:
    struct ViewMotion
    {
        Mathematics::Vector3 PrevEye{};
        bool HasPrev = false;
    };

    bool RenderInternal(const RavineRenderRequest& req,
                        RavineNativeTexturePair& outNative);
    void SetProgress(std::uint8_t percent, const char* stage);
    void DoInitialize(std::uint32_t width, std::uint32_t height);

    std::atomic<RavineState> m_State{RavineState::Uninitialized};
    std::atomic<std::uint8_t> m_ProgressPercent{0u};
    std::atomic<bool> m_Cancelled{false};
    std::atomic<bool> m_ZeroCopyActive{false};
    std::atomic<std::uint32_t> m_LastStepFrameIndex{0xFFFFFFFFu};
    mutable std::mutex m_StatusMutex;
    std::string m_Stage;
    std::string m_LastError;

    mutable std::mutex m_HandleMutex;
    RavineHandle* m_Handle = nullptr;
    std::unordered_map<std::uint64_t, ViewMotion> m_ViewMotion;
};

} // namespace GameEngine::Ravine
