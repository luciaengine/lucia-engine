#include "RavineSession.h"

#include "Core/Engine.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"

#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
#include "RavineFfi.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Ravine
{
namespace
{

#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
void OnRavineProgress(uint8_t percent, const char* stage, void* user)
{
    auto* cb = static_cast<std::function<void(std::uint8_t, const char*)>*>(user);
    if (cb && *cb)
        (*cb)(percent, stage ? stage : "");
}
#endif

} // namespace

RavineSession::RavineSession() = default;

RavineSession::~RavineSession()
{
    Shutdown();
}

std::shared_ptr<RavineSession> RavineSession::AcquireShared()
{
    static std::mutex s_Mutex;
    static std::weak_ptr<RavineSession> s_Shared;
    std::lock_guard<std::mutex> lock(s_Mutex);
    if (auto existing = s_Shared.lock())
        return existing;
    auto created = std::make_shared<RavineSession>();
    s_Shared = created;
    return created;
}

void RavineSession::SetProgress(std::uint8_t percent, const char* stage)
{
    m_ProgressPercent.store(percent, std::memory_order_release);
    std::lock_guard<std::mutex> lock(m_StatusMutex);
    m_Stage = stage ? stage : "";
}

void RavineSession::StartAsync(std::uint32_t width, std::uint32_t height)
{
    RavineState expected = RavineState::Uninitialized;
    if (!m_State.compare_exchange_strong(expected, RavineState::Initializing, std::memory_order_acq_rel))
        return;

    m_Cancelled.store(false, std::memory_order_release);
    SetProgress(1u, "Queued");

    std::shared_ptr<RavineSession> self = shared_from_this();
    JobSystem::WorkStealingThreadPool* pool = EngineCore::GetInstance().FindJobSystem();
    if (pool)
    {
        pool->EnqueueWork(
            [self, width, height]() { self->DoInitialize(width, height); },
            JobSystem::JobPriority::Background);
    }
    else
    {
        DoInitialize(width, height);
    }
}

bool RavineSession::InitializeSync(std::uint32_t width, std::uint32_t height, std::string* outError)
{
    RavineState state = State();
    if (state == RavineState::Ready)
        return true;
    if (state == RavineState::Uninitialized || state == RavineState::Failed)
    {
        m_State.store(RavineState::Initializing, std::memory_order_release);
        m_Cancelled.store(false, std::memory_order_release);
        DoInitialize(width, height);
    }
    const bool ready = State() == RavineState::Ready;
    if (!ready && outError)
    {
        std::lock_guard<std::mutex> lock(m_StatusMutex);
        *outError = m_LastError;
    }
    return ready;
}

void RavineSession::DoInitialize(std::uint32_t width, std::uint32_t height)
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::array<char, 1024> errBuf{};
    std::function<void(std::uint8_t, const char*)> progress =
        [this](std::uint8_t pct, const char* stage) { SetProgress(pct, stage); };

    RavineHandle* created = ravine_create(
        std::max(64u, width),
        std::max(64u, height),
        &OnRavineProgress,
        &progress,
        errBuf.data(),
        errBuf.size());

    if (!created)
    {
        const std::string err = errBuf[0] != '\0' ? std::string(errBuf.data()) : "ravine_create failed";
        {
            std::lock_guard<std::mutex> lock(m_StatusMutex);
            m_LastError = err;
            m_Stage = "Failed";
        }
        m_State.store(RavineState::Failed, std::memory_order_release);
        Logger::Log::Warning("[Ravine] Initialization failed: {}", err);
        return;
    }

    if (m_Cancelled.load(std::memory_order_acquire))
    {
        ravine_destroy(created);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(m_HandleMutex);
        if (m_Handle)
            ravine_destroy(m_Handle);
        m_Handle = created;
        m_ViewMotion.clear();
    }
    SetProgress(100u, "Ready");
    m_State.store(RavineState::Ready, std::memory_order_release);
    Logger::Log::Info("[Ravine] Gorge ready ({}x{}).", width, height);
#else
    (void)width;
    (void)height;
    {
        std::lock_guard<std::mutex> lock(m_StatusMutex);
        m_LastError = "Built without Rust ravine-ffi backend (GE_RAVINE_HAS_RUST=0)";
        m_Stage = "Unavailable";
    }
    m_State.store(RavineState::Failed, std::memory_order_release);
#endif
}

void RavineSession::Shutdown()
{
    m_Cancelled.store(true, std::memory_order_release);
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    if (m_Handle)
    {
        ravine_destroy(m_Handle);
        m_Handle = nullptr;
    }
    m_ViewMotion.clear();
#endif
    m_State.store(RavineState::Uninitialized, std::memory_order_release);
}

RavineStats RavineSession::GetStats() const
{
    RavineStats stats{};
    stats.State = m_State.load(std::memory_order_acquire);
    stats.ProgressPercent = m_ProgressPercent.load(std::memory_order_acquire);
    stats.ZeroCopyActive = m_ZeroCopyActive.load(std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> lock(m_StatusMutex);
        stats.Stage = m_Stage;
        stats.LastError = m_LastError;
    }
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    if (m_Handle)
    {
        stats.LatencyMs = ravine_latency_ms(m_Handle);
        ravine_size(m_Handle, &stats.Width, &stats.Height);
    }
#endif
    return stats;
}

void RavineSession::ResetTemporal(float timeSeconds)
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    if (m_Handle)
        ravine_reset_temporal(m_Handle, std::max(0.0f, timeSeconds));
    m_ViewMotion.clear();
#else
    (void)timeSeconds;
#endif
}

bool RavineSession::RenderInternal(const RavineRenderRequest& req, RavineNativeTexturePair& outNative)
{
    outNative = {};
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    if (!m_Handle)
        return false;

    const std::uint32_t targetW = std::max(64u, req.Width);
    const std::uint32_t targetH = std::max(64u, req.Height);
    std::uint32_t curW = 0u;
    std::uint32_t curH = 0u;
    ravine_size(m_Handle, &curW, &curH);
    if (curW != targetW || curH != targetH)
        ravine_resize(m_Handle, targetW, targetH);

    auto& motion = m_ViewMotion[req.ViewKey];
    Mathematics::Vector3 velocity{};
    if (motion.HasPrev && req.DtSeconds > 1e-4f)
    {
        const float invDt = 1.0f / req.DtSeconds;
        velocity = {
            std::clamp((req.Eye.x - motion.PrevEye.x) * invDt, -12.0f, 12.0f),
            std::clamp((req.Eye.y - motion.PrevEye.y) * invDt, -12.0f, 12.0f),
            std::clamp((req.Eye.z - motion.PrevEye.z) * invDt, -12.0f, 12.0f),
        };
    }
    motion.PrevEye = req.Eye;
    motion.HasPrev = true;

    RavineCameraParamsC params{};
    params.Eye[0] = req.Eye.x;
    params.Eye[1] = req.Eye.y;
    params.Eye[2] = req.Eye.z;
    params.Forward[0] = req.Forward.x;
    params.Forward[1] = req.Forward.y;
    params.Forward[2] = req.Forward.z;
    params.Up[0] = req.Up.x;
    params.Up[1] = req.Up.y;
    params.Up[2] = req.Up.z;
    params.Velocity[0] = velocity.x;
    params.Velocity[1] = velocity.y;
    params.Velocity[2] = velocity.z;
    params.FovYRad = req.FovYRad;
    params.DtSeconds = req.DtSeconds;
    params.IncludeSky = req.IncludeSky ? 1u : 0u;
    params.UpstreamFilmic = req.UpstreamFilmic ? 1u : 0u;
    params.RenderPreview = req.RenderPreview ? 1u : 0u;
    params.ExposureScale = req.ExposureScale;

    RavineNativeOutputC nativeC{};
    if (ravine_render_frame(m_Handle, &params, &nativeC) == 0u)
        return false;

    outNative.Device = nativeC.Device;
    outNative.Queue = nativeC.Queue;
    outNative.HdrTexture = nativeC.HdrTexture;
    outNative.DepthTexture = nativeC.DepthTexture;
    outNative.Width = nativeC.Width;
    outNative.Height = nativeC.Height;
    return true;
#else
    (void)req;
    return false;
#endif
}

bool RavineSession::RenderHdrAndDepth(const RavineRenderRequest& req,
                                      std::vector<std::uint8_t>& outHdrRgba16f,
                                      std::vector<std::uint8_t>& outDepthR32f,
                                      std::vector<std::uint8_t>* outPreviewRgba8)
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    RavineRenderRequest r = req;
    if (outPreviewRgba8 != nullptr)
        r.RenderPreview = true;
    RavineNativeTexturePair native{};
    if (!RenderInternal(r, native))
        return false;

    std::uint32_t w = 0u;
    std::uint32_t h = 0u;
    ravine_size(m_Handle, &w, &h);
    const std::size_t hdrBytes = static_cast<std::size_t>(w) * h * 8u;
    const std::size_t depthBytes = static_cast<std::size_t>(w) * h * 4u;
    outHdrRgba16f.resize(hdrBytes);
    outDepthR32f.resize(depthBytes);

    if (ravine_readback_hdr_and_depth(m_Handle,
                                      outHdrRgba16f.data(), hdrBytes,
                                      outDepthR32f.data(), depthBytes) == 0u)
    {
        return false;
    }

    if (outPreviewRgba8 != nullptr)
    {
        const std::size_t rgbaBytes = static_cast<std::size_t>(w) * h * 4u;
        outPreviewRgba8->resize(rgbaBytes);
        if (ravine_readback_rgba8(m_Handle, outPreviewRgba8->data(), rgbaBytes) == 0u)
            return false;
    }
    return true;
#else
    (void)req;
    (void)outHdrRgba16f;
    (void)outDepthR32f;
    (void)outPreviewRgba8;
    return false;
#endif
}

bool RavineSession::RenderGpuOnly(const RavineRenderRequest& req, RavineNativeTexturePair& outPair)
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    if (!RenderInternal(req, outPair))
        return false;
    return outPair.HdrTexture != nullptr && outPair.DepthTexture != nullptr;
#else
    (void)req;
    outPair = {};
    return false;
#endif
}

void RavineSession::WaitIdle()
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    if (m_Handle)
        ravine_wait_idle(m_Handle);
#endif
}

float RavineSession::ConsumeFrameDt(std::uint32_t frameIndex, float dtSeconds) noexcept
{
    const std::uint32_t prev = m_LastStepFrameIndex.exchange(frameIndex, std::memory_order_acq_rel);
    return (prev == frameIndex) ? 0.0f : dtSeconds;
}

float RavineSession::SampleBedHeight(float x, float z) const
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    return ravine_bed_height(nullptr, x, z);
#else
    (void)x;
    (void)z;
    return 0.0f;
#endif
}

float RavineSession::SampleStoneSdf(float x, float y, float z) const
{
#if defined(GE_RAVINE_HAS_RUST) && GE_RAVINE_HAS_RUST
    std::lock_guard<std::mutex> lock(m_HandleMutex);
    if (!m_Handle)
        return 0.0f;
    return ravine_stone_sdf(m_Handle, x, y, z);
#else
    (void)x;
    (void)y;
    (void)z;
    return 0.0f;
#endif
}

} // namespace GameEngine::Ravine
