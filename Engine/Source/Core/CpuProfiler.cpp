#include "Core/CpuProfiler.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>

namespace GameEngine::Profiling
{

namespace
{
constexpr std::size_t kThreadEventRingMask = CpuProfiler::kThreadEventRingCapacity - 1u;
static_assert((CpuProfiler::kThreadEventRingCapacity & kThreadEventRingMask) == 0u,
              "kThreadEventRingCapacity must be a power of two");

std::int64_t ToNanoseconds(CpuProfiler::Clock::time_point tp)
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(tp.time_since_epoch()).count();
}

void CopyThreadName(char* dst, std::size_t capacity, const char* src) noexcept
{
    if (!dst || capacity == 0u)
        return;
    const std::size_t len = src ? std::min(std::strlen(src), capacity - 1u) : 0u;
    if (len > 0u)
        std::memcpy(dst, src, len);
    dst[len] = '\0';
}
} // namespace

// Fixed-size single-producer single-consumer event ring owned by one thread
// and drained by the main thread in BeginFrame().
struct CpuProfiler::ThreadEventStream
{
    struct ScopeEvent
    {
        std::string_view name;
        std::int64_t startNs = 0;
        std::int64_t endNs = 0;
        std::uint32_t depth = 0;
        std::uint32_t offMain = 0;
    };

    std::uint64_t threadIdHash = 0;
    std::thread::id threadId{};
    std::array<char, kThreadNameCapacity> threadName{};
    std::atomic<std::uint32_t> nameVersion{0};
    std::atomic<bool> alive{true};
    std::atomic<std::uint64_t> writeIndex{0};
    std::atomic<std::uint64_t> readIndex{0};
    std::atomic<std::uint64_t> droppedEvents{0};
    std::array<ScopeEvent, kThreadEventRingCapacity> events{};
};

// Defined here rather than header-inline so the function-local static has
// exactly ONE storage location: inside Engine.dll's data segment.
CpuProfiler& CpuProfiler::Get()
{
    static CpuProfiler s;
    return s;
}

#if GE_ENABLE_CPU_PROFILING

thread_local std::vector<CpuProfiler::CallNode*> CpuProfiler::t_ScopeStack{};

namespace
{
// Helper struct stored per-thread inside AcquireCurrentThreadStream()'s
// function-local thread_local (which has access to private ThreadEventStream).
struct ThreadStreamState
{
    std::shared_ptr<void> keepAlive;
    void* raw = nullptr;
    CpuProfiler* owner = nullptr;
    std::uint32_t depth = 0;
    std::atomic<bool>* aliveFlag = nullptr;
    bool destroyed = false;

    ~ThreadStreamState()
    {
        destroyed = true;
        if (aliveFlag)
            aliveFlag->store(false, std::memory_order_release);
        raw = nullptr;
        owner = nullptr;
        aliveFlag = nullptr;
        keepAlive.reset();
    }
};

thread_local ThreadStreamState t_ThreadStream{};
} // namespace

std::shared_ptr<CpuProfiler::ThreadEventStream> CpuProfiler::AcquireCurrentThreadStream()
{
    if (t_ThreadStream.destroyed)
        return nullptr;

    if (t_ThreadStream.raw && t_ThreadStream.owner == this)
        return std::static_pointer_cast<ThreadEventStream>(t_ThreadStream.keepAlive);

    auto stream = std::make_shared<ThreadEventStream>();
    stream->threadId = std::this_thread::get_id();
    stream->threadIdHash = std::hash<std::thread::id>{}(stream->threadId);
    const char* defaultName = IsMainThread() ? "Main" : "Worker";
    CopyThreadName(stream->threadName.data(), stream->threadName.size(), defaultName);
    stream->nameVersion.store(0u, std::memory_order_release); // even = stable

    {
        std::scoped_lock lock(m_StreamRegistryMutex);
        m_Streams.push_back(stream);
    }
    t_ThreadStream.keepAlive = stream;
    t_ThreadStream.raw = stream.get();
    t_ThreadStream.aliveFlag = &stream->alive;
    t_ThreadStream.owner = this;
    t_ThreadStream.depth = 0u;
    return stream;
}

void CpuProfiler::SetCurrentThreadName(const char* name)
{
    if (!name || name[0] == '\0' || t_ThreadStream.destroyed)
        return;
    if (!t_ThreadStream.raw || t_ThreadStream.owner != this)
        (void)AcquireCurrentThreadStream();
    auto* stream = static_cast<ThreadEventStream*>(t_ThreadStream.raw);
    if (!stream)
        return;
    stream->nameVersion.fetch_add(1u, std::memory_order_acq_rel); // odd = writing
    CopyThreadName(stream->threadName.data(), stream->threadName.size(), name);
    stream->nameVersion.fetch_add(1u, std::memory_order_release); // even = stable
}

std::uint32_t CpuProfiler::EnterThreadScope()
{
    if (t_ThreadStream.destroyed)
        return 0u;
    if (!t_ThreadStream.raw || t_ThreadStream.owner != this)
        (void)AcquireCurrentThreadStream();
    return t_ThreadStream.depth++;
}

void CpuProfiler::ExitThreadScopeAndRecord(std::string_view name,
                                           Clock::time_point start,
                                           Clock::time_point end,
                                           std::uint32_t depth,
                                           bool offMainThread)
{
    if (t_ThreadStream.destroyed)
        return;
    if (t_ThreadStream.depth > 0u)
        --t_ThreadStream.depth;
    if (name.empty())
        return;
    auto* stream = static_cast<ThreadEventStream*>(t_ThreadStream.raw);
    if (!stream || t_ThreadStream.owner != this)
        return;

    const std::uint64_t w = stream->writeIndex.load(std::memory_order_relaxed);
    const std::uint64_t r = stream->readIndex.load(std::memory_order_acquire);
    if (w - r >= kThreadEventRingCapacity)
    {
        stream->droppedEvents.fetch_add(1u, std::memory_order_relaxed);
        return;
    }

    ThreadEventStream::ScopeEvent& slot = stream->events[w & kThreadEventRingMask];
    slot.name = name;
    slot.startNs = ToNanoseconds(start);
    slot.endNs = ToNanoseconds(end);
    slot.depth = depth;
    slot.offMain = offMainThread ? 1u : 0u;
    stream->writeIndex.store(w + 1u, std::memory_order_release);
}

CpuProfiler::CallNode* CpuProfiler::PushScope(std::string_view name)
{
    CallNode* parent = t_ScopeStack.empty() ? &m_FrameRoot : t_ScopeStack.back();
    auto it = parent->childIndex.find(name);
    CallNode* node = nullptr;
    if (it == parent->childIndex.end())
    {
        auto nn = std::make_unique<CallNode>();
        nn->name = name;
        node = nn.get();
        parent->childIndex.emplace(name, parent->children.size());
        parent->children.push_back(std::move(nn));
    }
    else
    {
        node = parent->children[it->second].get();
    }
    t_ScopeStack.push_back(node);
    return node;
}

void CpuProfiler::PopScope(double totalMs)
{
    if (t_ScopeStack.empty())
        return;
    CallNode* node = t_ScopeStack.back();
    t_ScopeStack.pop_back();
    node->totalMs += totalMs;
    node->callCount += 1;
}

void CpuProfiler::CopyFrameTree(std::vector<TreeRow>& out)
{
    out.clear();
    std::scoped_lock lock(m_Mutex);
    FlattenTreeInto(m_LastFrameRoot, 0, out);
}

void CpuProfiler::CopyFrameTimelines(std::vector<ThreadTimeline>& out) const
{
    std::scoped_lock lock(m_Mutex);
    out = m_LastFrameTimelines;
}

std::uint64_t CpuProfiler::GetDroppedEventCount() const
{
    return m_DroppedEventsTotal.load(std::memory_order_relaxed);
}

std::size_t CpuProfiler::GetFrameHistorySize() const
{
    std::scoped_lock lock(m_Mutex);
    return m_FrameHistory.size();
}

void CpuProfiler::CopyFrameHistoryTotals(std::vector<float>& out) const
{
    std::scoped_lock lock(m_Mutex);
    out.clear();
    out.reserve(m_FrameHistory.size());
    for (const auto& e : m_FrameHistory)
        out.push_back(static_cast<float>(e.totalMs));
}

void CpuProfiler::CopyFrameTreeAtHistoryIndex(std::size_t idx, std::vector<TreeRow>& out) const
{
    out.clear();
    std::scoped_lock lock(m_Mutex);
    if (idx >= m_FrameHistory.size())
        return;
    out = m_FrameHistory[idx].rows;
}

void CpuProfiler::SnapshotFrameHistory(std::vector<FrameHistoryEntry>& out) const
{
    std::scoped_lock lock(m_Mutex);
    out.assign(m_FrameHistory.begin(), m_FrameHistory.end());
}

void CpuProfiler::ClearFrameHistory()
{
    std::scoped_lock lock(m_Mutex);
    m_FrameHistory.clear();
}

void CpuProfiler::DrainStreamsIntoCompletedFrame()
{
    std::vector<std::shared_ptr<ThreadEventStream>> snapshot;
    {
        std::scoped_lock lock(m_StreamRegistryMutex);
        snapshot = m_Streams;
    }

    const std::int64_t anchorNs = m_FrameAnchorKnown.load(std::memory_order_acquire) ? m_FrameAnchorNs : 0;
    std::vector<ThreadTimeline> timelines;
    std::uint64_t totalDropped = m_RetiredDroppedEvents;

    // m_Mutex is already held by BeginFrame().
    for (const auto& stream : snapshot)
    {
        if (!stream)
            continue;

        const std::uint64_t dropped = stream->droppedEvents.load(std::memory_order_relaxed);
        totalDropped += dropped;

        const std::uint64_t r = stream->readIndex.load(std::memory_order_relaxed);
        const std::uint64_t w = stream->writeIndex.load(std::memory_order_acquire);
        const std::uint64_t count = w - r;
        if (count == 0u)
            continue;

        ThreadTimeline timeline;
        timeline.threadIdHash = stream->threadIdHash;
        timeline.isMainThread = (stream->threadId == m_MainThreadId);
        timeline.droppedEvents = dropped;
        char nameBuf[kThreadNameCapacity]{};
        bool readStableName = false;
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            const std::uint32_t v0 = stream->nameVersion.load(std::memory_order_acquire);
            if ((v0 & 1u) != 0u)
                continue;
            std::memcpy(nameBuf, stream->threadName.data(), kThreadNameCapacity - 1u);
            nameBuf[kThreadNameCapacity - 1u] = '\0';
            std::atomic_thread_fence(std::memory_order_acquire);
            const std::uint32_t v1 = stream->nameVersion.load(std::memory_order_acquire);
            if (v0 == v1)
            {
                readStableName = true;
                break;
            }
        }
        if (!readStableName || nameBuf[0] == '\0')
            CopyThreadName(nameBuf, sizeof(nameBuf), timeline.isMainThread ? "Main" : "Worker");
        if (timeline.isMainThread && std::strcmp(nameBuf, "Worker") == 0)
            timeline.threadName = "Main";
        else
            timeline.threadName = nameBuf;

        timeline.spans.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(count, kThreadEventRingCapacity)));

        for (std::uint64_t i = r; i < w; ++i)
        {
            const ThreadEventStream::ScopeEvent& ev = stream->events[i & kThreadEventRingMask];
            const std::int64_t startRel = ev.startNs - anchorNs;
            const std::int64_t endRel = ev.endNs - anchorNs;
            const double ms = static_cast<double>(std::max<std::int64_t>(0, ev.endNs - ev.startNs)) * 1.0e-6;

            Sample& s = m_LastFrameSamples[ev.name];
            s.totalMs += ms;
            s.count += 1u;
            if (ev.offMain != 0u)
                s.offMainCount += 1u;

            TimelineSpan span;
            span.name.assign(ev.name.data(), ev.name.size());
            span.startNs = startRel;
            span.endNs = endRel;
            span.durationMs = ms;
            span.depth = ev.depth;
            timeline.spans.push_back(std::move(span));
        }

        stream->readIndex.store(w, std::memory_order_release);
        std::sort(timeline.spans.begin(), timeline.spans.end(),
                  [](const TimelineSpan& a, const TimelineSpan& b) {
                      if (a.startNs != b.startNs)
                          return a.startNs < b.startNs;
                      return a.depth < b.depth;
                  });
        timelines.push_back(std::move(timeline));
    }

    std::sort(timelines.begin(), timelines.end(),
              [](const ThreadTimeline& a, const ThreadTimeline& b) {
                  if (a.isMainThread != b.isMainThread)
                      return a.isMainThread;
                  return a.threadIdHash < b.threadIdHash;
              });

    m_LastFrameTimelines = std::move(timelines);
    m_DroppedEventsTotal.store(totalDropped, std::memory_order_relaxed);

    // Reclaim fully drained dead worker streams while retaining dropped counts.
    {
        std::scoped_lock lock(m_StreamRegistryMutex);
        m_Streams.erase(
            std::remove_if(m_Streams.begin(), m_Streams.end(),
                           [this](const std::shared_ptr<ThreadEventStream>& s) {
                               if (!s)
                                   return true;
                               if (s->alive.load(std::memory_order_acquire))
                                   return false;
                               const std::uint64_t r = s->readIndex.load(std::memory_order_relaxed);
                               const std::uint64_t w = s->writeIndex.load(std::memory_order_acquire);
                               if (r == w)
                               {
                                   m_RetiredDroppedEvents += s->droppedEvents.load(std::memory_order_relaxed);
                                   return true;
                               }
                               return false;
                           }),
            m_Streams.end());
    }
}

void CpuProfiler::BeginFrame()
{
    if (!m_MainThreadKnown.load(std::memory_order_acquire))
    {
        m_MainThreadId = std::this_thread::get_id();
        m_MainThreadKnown.store(true, std::memory_order_release);
    }
    if (!m_FrameAnchorKnown.load(std::memory_order_acquire))
    {
        m_FrameAnchorNs = ToNanoseconds(Clock::now());
        m_FrameAnchorKnown.store(true, std::memory_order_release);
    }

    if (!IsEnabled())
        return;

    std::scoped_lock lock(m_Mutex);

    // Swap direct AddSample() calls into the completed map, then merge every
    // lock-free per-thread ring buffer into m_LastFrameSamples and timelines.
    m_LastFrameSamples.swap(m_FrameSamples);
    m_FrameSamples.clear();
    DrainStreamsIntoCompletedFrame();

    m_LastFrameRoot = std::move(m_FrameRoot);
    m_FrameRoot = CallNode{};
    t_ScopeStack.clear();

    if (!m_LastFrameRoot.children.empty())
    {
        FrameHistoryEntry entry;
        FlattenTreeInto(m_LastFrameRoot, 0, entry.rows);
        for (const auto& child : m_LastFrameRoot.children)
            entry.totalMs += child->totalMs;
        m_FrameHistory.push_back(std::move(entry));
        while (m_FrameHistory.size() > kFrameHistorySize)
            m_FrameHistory.pop_front();
    }
}

void CpuProfiler::RequestDump()
{
    m_DumpRequested.store(true, std::memory_order_relaxed);
}

void CpuProfiler::RequestDump(std::string contextLine)
{
    {
        std::scoped_lock lock(m_Mutex);
        m_PendingDumpContext = std::move(contextLine);
    }
    m_DumpRequested.store(true, std::memory_order_relaxed);
}

bool CpuProfiler::EndFrameAndTryDumpToLog(std::function<void(std::string_view)> logLine)
{
    const bool enabled = IsEnabled();
    const bool dumpPending = m_DumpRequested.load(std::memory_order_relaxed);
    if (!enabled && !dumpPending)
        return false;

    std::vector<std::pair<std::string_view, Sample>> worstSnap;
    double worstScore = 0.0;
    std::string worstMaxName;
    double worstMaxMs = 0.0;
    std::string pendingContext;
    bool doDump = false;
    {
        std::scoped_lock lock(m_Mutex);

        if (enabled)
        {
            const auto& sourceSamples = m_FrameSamples.empty() ? m_LastFrameSamples : m_FrameSamples;
            double frameMaxMs = 0.0;
            std::string_view frameMaxName;
            for (const auto& kv : sourceSamples)
            {
                if (kv.second.totalMs > frameMaxMs)
                {
                    frameMaxMs = kv.second.totalMs;
                    frameMaxName = kv.first;
                }
            }
            double frameScore = frameMaxMs;
            if (auto it = sourceSamples.find("EditorApplication.Update"); it != sourceSamples.end())
            {
                frameScore = it->second.totalMs;
            }

            if (!m_HasWorstFrame || frameScore > m_WorstFrameScore)
            {
                m_HasWorstFrame = true;
                m_WorstFrameScore = frameScore;
                m_WorstFrameMaxMs = frameMaxMs;
                m_WorstFrameMaxName.assign(frameMaxName.data(), frameMaxName.size());
                m_WorstFrameSnap.clear();
                m_WorstFrameSnap.reserve(sourceSamples.size());
                for (const auto& kv : sourceSamples)
                {
                    m_WorstFrameSnap.emplace_back(kv.first, kv.second);
                }
            }
        }

        if (m_DumpRequested.load(std::memory_order_relaxed) && m_HasWorstFrame)
        {
            m_DumpRequested.store(false, std::memory_order_relaxed);
            doDump = true;
        }
        if (doDump)
        {
            worstSnap = m_WorstFrameSnap;
            worstScore = m_WorstFrameScore;
            worstMaxName = m_WorstFrameMaxName;
            worstMaxMs = m_WorstFrameMaxMs;
            pendingContext = std::move(m_PendingDumpContext);

            m_HasWorstFrame = false;
            m_WorstFrameScore = 0.0;
            m_WorstFrameMaxMs = 0.0;
            m_WorstFrameMaxName.clear();
            m_WorstFrameSnap.clear();
            m_PendingDumpContext.clear();
        }
    }

    if (!doDump || !logLine)
        return false;

    if (!pendingContext.empty())
        logLine(pendingContext);

    std::sort(worstSnap.begin(), worstSnap.end(),
              [](const auto& a, const auto& b) { return a.second.totalMs > b.second.totalMs; });

    {
        char hdr[256];
        std::snprintf(hdr, sizeof(hdr),
                      "[CPU Profiler] ---- worst frame since last dump (score=%.2f ms, max=%s %.2f ms) ----",
                      worstScore,
                      worstMaxName.empty() ? "<none>" : worstMaxName.c_str(),
                      worstMaxMs);
        logLine(hdr);
    }

    std::size_t maxLines = 64;
    if (const char* env = std::getenv("GE_CPU_PROF_MAX_LINES"))
    {
        if (env[0] != '\0')
        {
            char* end = nullptr;
            const long v = std::strtol(env, &end, 10);
            if (end != env && v >= 0)
                maxLines = static_cast<std::size_t>(v);
        }
    }

    const std::size_t n = (maxLines == 0) ? worstSnap.size() : std::min<std::size_t>(worstSnap.size(), maxLines);
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto& [name, s] = worstSnap[i];
        char buf[256];
        std::snprintf(buf, sizeof(buf), "  %7.2f ms  x%u  %.*s",
                      s.totalMs,
                      static_cast<unsigned>(s.count),
                      static_cast<int>(name.size()),
                      name.data());
        logLine(buf);
    }
    if (worstSnap.size() > n)
    {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "  ... (%zu more)", worstSnap.size() - n);
        logLine(buf);
    }
    logLine("[CPU Profiler] ------------------------------------------------");
    return true;
}

void CpuProfiler::AddSample(std::string_view name, double ms, bool offMainThread)
{
    if (!IsEnabled() || name.empty())
        return;
    std::scoped_lock lock(m_Mutex);
    Sample& s = m_FrameSamples[name];
    s.totalMs += ms;
    s.count += 1;
    if (offMainThread)
        s.offMainCount += 1;
}

void CpuProfiler::CopyFrameSamples(std::vector<std::pair<std::string_view, Sample>>& out)
{
    out.clear();
    std::scoped_lock lock(m_Mutex);
    out.reserve(m_LastFrameSamples.size());
    for (const auto& kv : m_LastFrameSamples)
        out.emplace_back(kv.first, kv.second);
}

void CpuProfiler::FlattenTreeInto(const CallNode& node, int depth, std::vector<TreeRow>& out)
{
    std::vector<const CallNode*> sorted;
    sorted.reserve(node.children.size());
    for (const auto& c : node.children)
        sorted.push_back(c.get());
    std::sort(sorted.begin(), sorted.end(),
              [](const CallNode* a, const CallNode* b) { return a->totalMs > b->totalMs; });

    for (const auto* child : sorted)
    {
        double childrenSum = 0.0;
        for (const auto& gc : child->children)
            childrenSum += gc->totalMs;
        TreeRow row;
        row.name.assign(child->name.data(), child->name.size());
        row.totalMs = child->totalMs;
        row.selfMs = child->totalMs - childrenSum;
        if (row.selfMs < 0.0)
            row.selfMs = 0.0;
        row.callCount = child->callCount;
        row.depth = depth;
        out.push_back(std::move(row));
        FlattenTreeInto(*child, depth + 1, out);
    }
}

#endif // GE_ENABLE_CPU_PROFILING

} // namespace GameEngine::Profiling
