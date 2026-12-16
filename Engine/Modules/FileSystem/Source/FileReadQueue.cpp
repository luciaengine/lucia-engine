#include "FileSystem/FileReadQueue.h"

#include "FileSystem/FileIdentity.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "JobSystem/JobChannel.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Platform/Thread.h"
#include "Types/Fnv1a.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <deque>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace GameEngine::FileSystem
{
namespace
{

// Reads at once: two, the measured knee of small-file reads on NVMe. Change it only on a throughput
// measurement.
constexpr uint32 kReadsAtOnce = 2;

// The order in which the levels are read: the order of the job system's lanes.
constexpr std::array kReadOrder{::JobSystem::JobPriority::Awaited, ::JobSystem::JobPriority::Normal,
                                ::JobSystem::JobPriority::Background};

// The caller owns the reads and the result slots; a queued batch only points to them.
struct QueuedBatch
{
    std::span<const FileRead> Reads;
    std::span<FileReadResult> Results;
    ::JobSystem::JobPriority Priority = ::JobSystem::JobPriority::Background;
    std::shared_ptr<const std::atomic<bool>> Cancel;
    std::function<void()> Continuation;
};

// A SaveWindow read: its tries, and the wait after a try that does not complete or gets no byte.
constexpr int kSaveWindowTries = 5;
constexpr std::chrono::milliseconds kSaveWindowWait{10};

using ReadHook = std::function<void(const FileRead&)>;

// The test hooks of a queue (FileReadQueue::SetBeforeReadHookForTests, SetAfterOpenHookForTests,
// SetAfterReadHookForTests).
struct ReadHooks
{
    ReadHook BeforeEachTry;
    ReadHook AfterOpen;
    std::function<void(const FileRead&, const FileReadResult&)> AfterEachTry;
};

FileReadResult Fail(std::string error)
{
    FileReadResult result;
    result.Error = std::move(error);
    return result;
}

// Absent when no file is at the path, else Failed with `reason`.
FileReadResult NotRead(const std::filesystem::path& path, std::string reason)
{
    std::error_code error;
    std::filesystem::path extendedPath;
    if (std::filesystem::status(SystemPathOf(path, extendedPath), error).type() != std::filesystem::file_type::not_found)
        return Fail(std::move(reason));
    FileReadResult result;
    result.Status = FileReadStatus::Absent;
    result.Error = "no file is at " + PathToUtf8(path);
    return result;
}

// Reads `bytes` bytes from `reader` into `result`: into its Bytes, or folded into its Digest through one heap
// buffer of at most kFoldBytes. The buffer is not on the stack: a web blocking thread has a small stack.
// False when the file ends early or a read fails; `result` then holds the reason.
bool ReadInto(SharedFileReader& reader, const FileRead& read, uint64 bytes, FileReadResult& result)
{
    constexpr std::size_t kFoldBytes = 64 * 1024;
    const bool digest = read.Want == ReadWant::Fnv1a64;
    ByteBuffer fold;
    if (digest)
        fold = ByteBuffer(static_cast<std::size_t>(std::min<uint64>(bytes, kFoldBytes)));
    else
        result.Bytes = ByteBuffer(static_cast<std::size_t>(bytes));
    uint64 hash = Hashing::kFnv1a64OffsetBasis;
    uint64 done = 0;
    while (done < bytes)
    {
        const uint64 want = digest ? std::min<uint64>(bytes - done, kFoldBytes) : bytes - done;
        uint8* into = digest ? fold.Data() : result.Bytes.Data() + done;
        const int64 got = reader.Read(into, want);
        if (got < 0)
        {
            result = Fail("the file " + PathToUtf8(*read.Path) + " could not be read");
            return false;
        }
        if (got == 0)
        {
            result = Fail("Short read: " + PathToUtf8(*read.Path) + " ended during the read");
            return false;
        }
        if (digest)
            hash = Hashing::Fnv1a64(fold.Data(), static_cast<std::size_t>(got), hash);
        done += static_cast<uint64>(got);
    }
    if (digest)
        result.Digest = hash;
    return true;
}

// Unchanged with the facts it compared when the file's facts equal `facts`, else nullopt.
std::optional<FileReadResult> UnchangedIfFactsEqual(const std::filesystem::path& path, const FileFacts& facts)
{
    std::optional<FileFacts> current = ReadFileFacts(path);
    if (!current || *current != facts)
        return std::nullopt;
    FileReadResult result;
    result.Status = FileReadStatus::Unchanged;
    result.Facts = std::move(*current);
    return result;
}

// One try: open, read, take the facts of the file it held, close: the handle lives only in this call.
// `outRangeBytes` is the size of the range the try read.
FileReadResult ReadRange(const FileRead& read, const ReadHook& afterOpen, uint64& outRangeBytes)
{
    const std::filesystem::path& path = *read.Path;
    outRangeBytes = 0;
    if (read.SkipIfFactsEqual)
        if (std::optional<FileReadResult> unchanged = UnchangedIfFactsEqual(path, *read.SkipIfFactsEqual))
            return std::move(*unchanged);
    SharedFileReader reader;
    if (!reader.Open(path))
        return NotRead(path, "the file " + PathToUtf8(path) + " could not be opened");
    // A digest keeps no bytes to check later: a write that changes the file's size, write time or id between the
    // open and the last byte fails the try. A write that keeps the size and lands in the same write-time tick is
    // not seen, as for a record of a whole-file hash.
    const std::optional<FileFacts> factsAtOpen =
        read.Want == ReadWant::Fnv1a64 ? reader.Facts() : std::optional<FileFacts>();
    const int64 size = reader.Size();
    // kToEnd takes the size the file has when it opens.
    const uint64 bytes = read.Bytes == FileRead::kToEnd && size >= 0 && read.Offset <= static_cast<uint64>(size)
                             ? static_cast<uint64>(size) - read.Offset
                             : read.Bytes;
    if (size < 0 || bytes > static_cast<uint64>(size) || read.Offset > static_cast<uint64>(size) - bytes)
        return Fail(read.Bytes == FileRead::kToEnd
                        ? "Short read: " + PathToUtf8(path) + " has no bytes from byte " + std::to_string(read.Offset) + " to its end"
                        : "Short read: " + PathToUtf8(path) + " has no bytes " + std::to_string(read.Offset) + " to " +
                              std::to_string(read.Offset + bytes));
    if (bytes > read.MaximumBytes)
        return Fail("the file " + PathToUtf8(path) + " exceeds the read byte limit (" + std::to_string(bytes) +
                    " > " + std::to_string(read.MaximumBytes) + ")");
    // A file that was just opened is at byte 0.
    if (read.Offset != 0 && !reader.SeekTo(read.Offset))
        return Fail("the file " + PathToUtf8(path) + " could not be read");
    if (afterOpen)
        afterOpen(read);
    FileReadResult result;
    if (!ReadInto(reader, read, bytes, result))
        return result;
    outRangeBytes = bytes;
    // After the last byte: a file that grew during the read has a larger size than the bytes.
    std::optional<FileFacts> facts = reader.Facts();
    if (!facts || (read.Want == ReadWant::Fnv1a64 && factsAtOpen != facts))
        return Fail(facts ? "the file " + PathToUtf8(path) + " changed during its digest"
                          : "the file " + PathToUtf8(path) + " could not be read");
    result.Status = FileReadStatus::Complete;
    result.Facts = std::move(*facts);
    return result;
}

FileReadResult TryRead(const FileRead& read, const ReadHooks& hooks, uint64& outRangeBytes)
{
    if (hooks.BeforeEachTry)
        hooks.BeforeEachTry(read);
    FileReadResult result = ReadRange(read, hooks.AfterOpen, outRangeBytes);
    if (hooks.AfterEachTry)
        hooks.AfterEachTry(read, result);
    return result;
}

bool IsRaised(const std::atomic<bool>* cancel)
{
    return cancel != nullptr && cancel->load(std::memory_order_acquire);
}

// The wait before the next try of a SaveWindow read; false when `cancel` (may be null) is raised before or
// during the wait.
bool WaitForNextTry(const std::atomic<bool>* cancel)
{
    if (IsRaised(cancel))
        return false;
    Platform::SleepPrecise(kSaveWindowWait);
    return !IsRaised(cancel);
}

FileReadResult Cancelled()
{
    FileReadResult result;
    result.Status = FileReadStatus::Cancelled;
    return result;
}

// Complete and Unchanged end a SaveWindow read; the other outcomes are tried again.
bool EndsTheRead(FileReadStatus status)
{
    return status == FileReadStatus::Complete || status == FileReadStatus::Unchanged;
}

// The read's retry rule around its tries (FileRead::Retry). A raised `cancel` ends it Cancelled between tries.
FileReadResult ReadWithRetry(const FileRead& read, const ReadHooks& hooks, const std::atomic<bool>* cancel)
{
    uint64 rangeBytes = 0;
    FileReadResult result = TryRead(read, hooks, rangeBytes);
    if (read.Retry == ReadRetry::None)
        return result;
    for (int tries = 1; tries < kSaveWindowTries && !EndsTheRead(result.Status); ++tries)
    {
        if (!WaitForNextTry(cancel))
            return Cancelled();
        result = TryRead(read, hooks, rangeBytes);
    }
    if (result.Status != FileReadStatus::Complete || rangeBytes != 0)
        return result;
    // A save that truncates, then writes, shows an empty file for a moment.
    if (!WaitForNextTry(cancel))
        return Cancelled();
    result = TryRead(read, hooks, rangeBytes);
    if (result.Status == FileReadStatus::Complete && rangeBytes == 0)
        return Fail("the file " + PathToUtf8(*read.Path) + " is empty");
    return result;
}

// A read that throws ends Failed with the exception's text and is not tried again, so its batch still
// reaches its continuation.
FileReadResult ReadCatching(const FileRead& read, const ReadHooks& hooks, const std::atomic<bool>* cancel)
{
    try
    {
        return ReadWithRetry(read, hooks, cancel);
    }
    catch (const std::exception& exception)
    {
        return Fail("the read of " + PathToUtf8(*read.Path) + " threw: " + exception.what());
    }
    catch (...)
    {
        return Fail("the read of " + PathToUtf8(*read.Path) + " threw an exception that is not a std::exception");
    }
}

// Runs the continuation once on the job system at the batch's priority; EnqueueWork never drops it.
void Publish(::JobSystem::WorkStealingThreadPool& jobSystem, QueuedBatch& batch)
{
    jobSystem.EnqueueWork([continuation = std::move(batch.Continuation)]() { continuation(); }, batch.Priority);
}

std::string NormalizeMountRoot(const std::filesystem::path& root)
{
    std::string text = PathToUtf8(NormalizeDirectory(root));
    while (text.size() > 1 && text.back() == '/')
        text.pop_back();
    return text;
}

std::string PercentEncodeUrlPath(std::string_view rel)
{
    constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(rel.size());
    for (unsigned char c : rel)
    {
        const bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                                c == '_' || c == '~' || c == '/';
        if (unreserved)
        {
            out.push_back(static_cast<char>(c));
        }
        else
        {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

struct HttpRangeMountEntry
{
    std::string NormalizedRoot;
    HttpRangeMountDesc Desc;
    std::mutex ReadersMutex;
    std::unordered_map<std::string, std::shared_ptr<ProgressiveHttpRangeReader>> Readers;

    std::shared_ptr<ProgressiveHttpRangeReader> GetOrCreateReader(const std::string& url)
    {
        std::lock_guard lock(ReadersMutex);
        if (const auto it = Readers.find(url); it != Readers.end())
            return it->second;
        auto reader = std::make_shared<ProgressiveHttpRangeReader>(
            url, Desc.Transport, Desc.ReaderCacheBudgetBytes, Desc.MinFetchBytes);
        Readers.emplace(url, reader);
        return reader;
    }
};

struct ResolvedRemoteTarget
{
    std::shared_ptr<HttpRangeMountEntry> Mount;
    std::string Url;
};

ResolvedRemoteTarget ResolveHttpMount(const std::vector<std::shared_ptr<HttpRangeMountEntry>>& mounts,
                                      const std::filesystem::path& path)
{
    const std::string normalized = PathToUtf8(path.lexically_normal());
    std::shared_ptr<HttpRangeMountEntry> bestMount;
    std::string_view bestRel;
    std::size_t bestLen = 0;

    for (const auto& mount : mounts)
    {
        const std::string& root = mount->NormalizedRoot;
        if (root.empty() || root.size() < bestLen)
            continue;
        if (normalized == root)
        {
            bestMount = mount;
            bestRel = {};
            bestLen = root.size();
            continue;
        }
        if (root == "/")
        {
            if (normalized.size() > 1 && normalized.front() == '/')
            {
                const std::string_view rel(normalized.data() + 1, normalized.size() - 1);
                if (IsContainedRelativePath(rel))
                {
                    bestMount = mount;
                    bestRel = rel;
                    bestLen = root.size();
                }
            }
            continue;
        }
        if (normalized.size() > root.size() + 1 && normalized.starts_with(root) && normalized[root.size()] == '/')
        {
            const std::string_view rel = std::string_view(normalized).substr(root.size() + 1);
            if (IsContainedRelativePath(rel))
            {
                bestMount = mount;
                bestRel = rel;
                bestLen = root.size();
            }
        }
    }

    if (!bestMount)
        return {};
    std::string url = bestMount->Desc.BaseUrl;
    if (!bestRel.empty())
    {
        url.push_back('/');
        url.append(PercentEncodeUrlPath(bestRel));
    }
    return {std::move(bestMount), std::move(url)};
}

FileReadResult MapHttpResponseToResult(const FileRead& read, const std::string& url, HttpRangeResponse& resp)
{
    const std::filesystem::path& path = *read.Path;
    if (resp.Status == HttpRangeResultStatus::Complete)
    {
        const uint64 gotBytes = resp.Bytes.Size();
        if (gotBytes > read.MaximumBytes)
        {
            return Fail("the file " + PathToUtf8(path) + " exceeds the read byte limit (" +
                        std::to_string(gotBytes) + " > " + std::to_string(read.MaximumBytes) + ")");
        }
        if (read.Bytes != FileRead::kToEnd && gotBytes != read.Bytes)
        {
            return Fail("Short read: " + PathToUtf8(path) + " has no bytes " +
                        std::to_string(read.Offset) + " to " + std::to_string(read.Offset + read.Bytes));
        }
        FileReadResult result;
        result.Status = FileReadStatus::Complete;
        result.Facts.Size = resp.TotalSize > 0 ? resp.TotalSize : (read.Offset + gotBytes);
        if (read.Want == ReadWant::Fnv1a64)
            result.Digest = Hashing::Fnv1a64(resp.Bytes.Data(), resp.Bytes.Size());
        else
            result.Bytes = std::move(resp.Bytes);
        return result;
    }

    if (resp.Status == HttpRangeResultStatus::OutOfRange)
    {
        return Fail(read.Bytes == FileRead::kToEnd
                        ? "Short read: " + PathToUtf8(path) + " has no bytes from byte " +
                              std::to_string(read.Offset) + " to its end"
                        : "Short read: " + PathToUtf8(path) + " has no bytes " + std::to_string(read.Offset) +
                              " to " + std::to_string(read.Offset + read.Bytes));
    }
    if (resp.HttpStatus == 404)
    {
        FileReadResult result;
        result.Status = FileReadStatus::Absent;
        result.Error = "no file is at " + PathToUtf8(path) + " (" + url + ")";
        return result;
    }
    return Fail(resp.Error.empty() ? ("the remote file " + url + " could not be read") : resp.Error);
}

} // namespace

struct FileReadQueue::State
{
    explicit State(::JobSystem::WorkStealingThreadPool& jobSystem)
        : Pool(jobSystem)
    {
    }

    ::JobSystem::WorkStealingThreadPool& Pool;
    std::mutex Mutex;
    std::array<std::deque<QueuedBatch>, ::JobSystem::kJobPriorityCount> Levels; // under Mutex, by JobPriority
    ReadHooks Hooks;                                                             // under Mutex
    std::vector<std::shared_ptr<HttpRangeMountEntry>> HttpMounts;                // under Mutex
    std::atomic<bool> Closed{false};

    bool Stopped() const { return Closed.load(std::memory_order_acquire) || Pool.IsShuttingDown(); }

    void ExecuteRemoteGroup(const std::shared_ptr<HttpRangeMountEntry>& mount,
                            const std::string& url,
                            const std::vector<std::size_t>& indices,
                            const QueuedBatch& batch,
                            const ReadHooks& hooks)
    {
        std::vector<std::size_t> batchIndices;
        std::vector<HttpRangeRequest> batchRequests;
        std::vector<std::size_t> singleIndices;
        batchIndices.reserve(indices.size());
        batchRequests.reserve(indices.size());

        for (const std::size_t index : indices)
        {
            const FileRead& read = batch.Reads[index];
            if (hooks.BeforeEachTry)
                hooks.BeforeEachTry(read);

            if (Stopped() || (batch.Cancel && batch.Cancel->load(std::memory_order_acquire)))
            {
                batch.Results[index] = Cancelled();
                if (hooks.AfterEachTry)
                    hooks.AfterEachTry(read, batch.Results[index]);
                continue;
            }
            if (read.Bytes != FileRead::kToEnd && read.Bytes > read.MaximumBytes)
            {
                batch.Results[index] = Fail("the file " + PathToUtf8(*read.Path) + " exceeds the read byte limit (" +
                                            std::to_string(read.Bytes) + " > " + std::to_string(read.MaximumBytes) + ")");
                if (hooks.AfterEachTry)
                    hooks.AfterEachTry(read, batch.Results[index]);
                continue;
            }
            if (read.Bytes != FileRead::kToEnd)
            {
                batchIndices.push_back(index);
                batchRequests.push_back({read.Offset, read.Bytes});
            }
            else
            {
                singleIndices.push_back(index);
            }
        }

        if (batchIndices.empty() && singleIndices.empty())
            return;

        const std::shared_ptr<ProgressiveHttpRangeReader> reader = mount->GetOrCreateReader(url);

        if (!batchIndices.empty())
        {
            std::vector<HttpRangeResponse> responses = reader->ReadBatch(
                batchRequests, mount->Desc.MaxCoalesceGapBytes, mount->Desc.MaxCoalesceBatchBytes);
            for (std::size_t i = 0; i < batchIndices.size(); ++i)
            {
                const std::size_t origIdx = batchIndices[i];
                const FileRead& read = batch.Reads[origIdx];
                batch.Results[origIdx] = MapHttpResponseToResult(read, url, responses[i]);
                if (hooks.AfterEachTry)
                    hooks.AfterEachTry(read, batch.Results[origIdx]);
            }
        }

        for (const std::size_t origIdx : singleIndices)
        {
            const FileRead& read = batch.Reads[origIdx];
            const uint64 chunkBytes = std::max<uint64>(mount->Desc.MaxCoalesceBatchBytes, 65536ull);
            HttpRangeResponse resp = reader->ReadToEnd(read.Offset, read.MaximumBytes, chunkBytes);
            batch.Results[origIdx] = MapHttpResponseToResult(read, url, resp);
            if (hooks.AfterEachTry)
                hooks.AfterEachTry(read, batch.Results[origIdx]);
        }
    }

    // One job per submitted batch, so a level is never empty here. The job reads the head of the first
    // non-empty level, which is not always the batch its Submit queued.
    void ReadOneBatch()
    {
        QueuedBatch batch;
        ReadHooks hooks;
        std::vector<std::shared_ptr<HttpRangeMountEntry>> mounts;
        {
            std::lock_guard lock(Mutex);
            const auto level = std::ranges::find_if(kReadOrder, [this](::JobSystem::JobPriority priority)
                                                    { return !Levels[static_cast<std::size_t>(priority)].empty(); });
            assert(level != kReadOrder.end() && "every read job has a batch");
            std::deque<QueuedBatch>& queued = Levels[static_cast<std::size_t>(*level)];
            batch = std::move(queued.front());
            queued.pop_front();
            hooks = Hooks;
            mounts = HttpMounts;
        }

        if (mounts.empty())
        {
            for (std::size_t index = 0; index < batch.Reads.size(); ++index)
            {
                if (Stopped() || (batch.Cancel && batch.Cancel->load(std::memory_order_acquire)))
                {
                    batch.Results[index] = Cancelled();
                    continue;
                }
                batch.Results[index] = ReadCatching(batch.Reads[index], hooks, batch.Cancel.get());
            }
            Publish(Pool, batch);
            return;
        }

        struct GroupKey
        {
            std::shared_ptr<HttpRangeMountEntry> Mount;
            std::string Url;
            bool operator<(const GroupKey& other) const
            {
                if (Mount.get() != other.Mount.get())
                    return Mount.get() < other.Mount.get();
                return Url < other.Url;
            }
        };
        std::map<GroupKey, std::vector<std::size_t>> remoteGroups;

        for (std::size_t index = 0; index < batch.Reads.size(); ++index)
        {
            if (Stopped() || (batch.Cancel && batch.Cancel->load(std::memory_order_acquire)))
            {
                batch.Results[index] = Cancelled();
                continue;
            }
            const FileRead& read = batch.Reads[index];
            ResolvedRemoteTarget remote =
                read.Path ? ResolveHttpMount(mounts, *read.Path) : ResolvedRemoteTarget{};
            if (!remote.Mount)
            {
                batch.Results[index] = ReadCatching(read, hooks, batch.Cancel.get());
                continue;
            }
            if (remote.Mount->Desc.FallbackToRemoteWhenLocalMissing && read.Path)
            {
                std::error_code ec;
                std::filesystem::path extendedPath;
                if (std::filesystem::is_regular_file(SystemPathOf(*read.Path, extendedPath), ec))
                {
                    batch.Results[index] = ReadCatching(read, hooks, batch.Cancel.get());
                    continue;
                }
            }
            remoteGroups[{std::move(remote.Mount), std::move(remote.Url)}].push_back(index);
        }

        for (const auto& [key, indices] : remoteGroups)
        {
            try
            {
                ExecuteRemoteGroup(key.Mount, key.Url, indices, batch, hooks);
            }
            catch (const std::exception& exception)
            {
                for (const std::size_t index : indices)
                    batch.Results[index] = Fail("the remote read of " + key.Url + " threw: " + exception.what());
            }
            catch (...)
            {
                for (const std::size_t index : indices)
                    batch.Results[index] = Fail("the remote read of " + key.Url + " threw an unknown exception");
            }
        }
        Publish(Pool, batch);
    }
};

FileReadQueue::FileReadQueue(::JobSystem::WorkStealingThreadPool& jobSystem)
    : m_State(std::make_shared<State>(jobSystem))
    , m_Channel(std::make_unique<::JobSystem::JobChannel>(
          jobSystem, ::JobSystem::JobChannelDesc{.Name = "File reads", .MaxRunning = kReadsAtOnce}))
{
}

FileReadQueue::~FileReadQueue()
{
    // The channel's destructor hands its queued jobs to the blocking threads; each one then completes its
    // batch Cancelled without a read.
    m_State->Closed.store(true, std::memory_order_release);
}

::JobSystem::WorkStealingThreadPool& FileReadQueue::Pool() const
{
    return m_State->Pool;
}

void FileReadQueue::Submit(std::span<const FileRead> reads, std::span<FileReadResult> results,
                           ::JobSystem::JobPriority priority, std::shared_ptr<const std::atomic<bool>> cancel,
                           std::function<void()> continuation)
{
    assert(reads.size() == results.size() && "one result slot per read");
    {
        std::lock_guard lock(m_State->Mutex);
        m_State->Levels[static_cast<std::size_t>(priority)].push_back(
            QueuedBatch{reads, results, priority, std::move(cancel), std::move(continuation)});
    }
    // Outside the mutex: an inline job system, or a Submit after the shutdown gate, runs the job here.
    m_Channel->Enqueue([state = m_State]() { state->ReadOneBatch(); });
}

bool FileReadQueue::MountHttpRangeRoot(HttpRangeMountDesc desc)
{
    if (desc.LocalRoot.empty() || desc.BaseUrl.empty())
        return false;
    while (!desc.BaseUrl.empty() && desc.BaseUrl.back() == '/')
        desc.BaseUrl.pop_back();
    if (desc.BaseUrl.empty())
        return false;
    if (!desc.Transport)
    {
#if defined(__EMSCRIPTEN__)
        desc.Transport = CreateEmscriptenFetchRangeTransport();
#else
        return false;
#endif
    }

    auto entry = std::make_shared<HttpRangeMountEntry>();
    entry->NormalizedRoot = NormalizeMountRoot(desc.LocalRoot);
    entry->Desc = std::move(desc);

    std::lock_guard lock(m_State->Mutex);
    for (auto& existing : m_State->HttpMounts)
    {
        if (existing->NormalizedRoot == entry->NormalizedRoot)
        {
            existing = std::move(entry);
            return true;
        }
    }
    m_State->HttpMounts.push_back(std::move(entry));
    return true;
}

bool FileReadQueue::UnmountHttpRangeRoot(const std::filesystem::path& localRoot)
{
    const std::string normalized = NormalizeMountRoot(localRoot);
    std::lock_guard lock(m_State->Mutex);
    const std::size_t before = m_State->HttpMounts.size();
    std::erase_if(m_State->HttpMounts,
                  [&normalized](const auto& mount) { return mount->NormalizedRoot == normalized; });
    return m_State->HttpMounts.size() != before;
}

void FileReadQueue::ClearHttpRangeMounts()
{
    std::vector<std::shared_ptr<HttpRangeMountEntry>> mounts;
    {
        std::lock_guard lock(m_State->Mutex);
        mounts.swap(m_State->HttpMounts);
    }
    for (const auto& mount : mounts)
    {
        std::lock_guard lock(mount->ReadersMutex);
        mount->Readers.clear();
    }
}

HttpRangeStreamStats FileReadQueue::GetHttpRangeStats() const
{
    std::vector<std::shared_ptr<HttpRangeMountEntry>> mounts;
    {
        std::lock_guard lock(m_State->Mutex);
        mounts = m_State->HttpMounts;
    }
    HttpRangeStreamStats stats{};
    for (const auto& mount : mounts)
    {
        std::lock_guard lock(mount->ReadersMutex);
        for (const auto& [url, reader] : mount->Readers)
        {
            (void)url;
            ++stats.ActiveReaders;
            stats.CachedBytes += reader->CachedBytes();
            stats.TransportFetches += reader->TransportFetches();
            stats.CacheHits += reader->CacheHits();
        }
    }
    return stats;
}

void FileReadQueue::SetBeforeReadHookForTests(std::function<void(const FileRead&)> hook)
{
    std::lock_guard lock(m_State->Mutex);
    m_State->Hooks.BeforeEachTry = std::move(hook);
}

void FileReadQueue::SetAfterOpenHookForTests(std::function<void(const FileRead&)> hook)
{
    std::lock_guard lock(m_State->Mutex);
    m_State->Hooks.AfterOpen = std::move(hook);
}

void FileReadQueue::SetAfterReadHookForTests(std::function<void(const FileRead&, const FileReadResult&)> hook)
{
    std::lock_guard lock(m_State->Mutex);
    m_State->Hooks.AfterEachTry = std::move(hook);
}

} // namespace GameEngine::FileSystem
