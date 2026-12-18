#include "Scene/WorldStreamer.h"

#include "ECS/World.h"
#include "FileSystem/SharedFileRead.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Scene/SceneDoc.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

#include <nlohmann/json.hpp>

namespace GameEngine::Scene
{
namespace
{
using Mathematics::WorldPosition;
using Mathematics::Vector3F64;
using Clock = std::chrono::steady_clock;

struct CellRead
{
    std::shared_ptr<const PreparedScene> Prepared;
};

struct StreamCell
{
    std::filesystem::path Path;
    WorldPosition Min;
    WorldPosition Max;
    std::array<uint8, 32> Digest{};
    std::shared_ptr<CellRead> Read;
    JobSystem::TaskHandle Task;
    std::unique_ptr<StagedSceneActivation> Activation;
    bool Wanted = false;
    bool Failed = false;
    double Priority = 0.0;

    double Distance(WorldPosition eye) const
    {
        return std::hypot(eye.X - std::clamp(eye.X, Min.X, Max.X),
                          eye.Y - std::clamp(eye.Y, Min.Y, Max.Y),
                          eye.Z - std::clamp(eye.Z, Min.Z, Max.Z));
    }
};

bool ValidPoint(WorldPosition point)
{
    return std::isfinite(point.X) && std::isfinite(point.Y) && std::isfinite(point.Z);
}

bool ReadDefinition(const std::filesystem::path& directory, const std::string& name,
                    const nlohmann::json& record, StreamCell& cell)
{
    if (name.empty() || name.size() > 80 || name.front() < 'a' || name.front() > 'z' ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
        return false;
    cell.Path = directory / (name + ".scene");
    const auto& box = record.at("bounds");
    const auto& digest = record.at("sha256");
    if (!box.is_array() || box.size() != 6 || !digest.is_array() || digest.size() != cell.Digest.size())
        return false;
    cell.Min = {box.at(0).get<double>(), box.at(1).get<double>(), box.at(2).get<double>()};
    cell.Max = {box.at(3).get<double>(), box.at(4).get<double>(), box.at(5).get<double>()};
    for (size_t byte = 0; byte < cell.Digest.size(); ++byte)
    {
        if (!digest[byte].is_number_unsigned() || digest[byte].get<uint64>() > 255)
            return false;
        cell.Digest[byte] = digest[byte].get<uint8>();
    }
    return ValidPoint(cell.Min) && ValidPoint(cell.Max) && cell.Min.X <= cell.Max.X &&
        cell.Min.Y <= cell.Max.Y && cell.Min.Z <= cell.Max.Z;
}
}

struct WorldStreamer::Impl
{
    ECS::World& World;
    JobSystem::WorkStealingThreadPool& Pool;
    WorldStreamSettings Settings;
    SceneActivationOptions Options;
    uint64 Generation;
    std::vector<StreamCell> Cells;
    std::vector<size_t> Order;
    std::string LastError;

    void Choose(WorldPosition eye, WorldPosition predicted)
    {
        Order.clear();
        for (size_t index = 0; index < Cells.size(); ++index)
        {
            auto& cell = Cells[index];
            cell.Wanted = false;
            const double now = cell.Distance(eye);
            const double ahead = cell.Distance(predicted);
            if (now <= Settings.LoadRadius)
                cell.Priority = now;
            else if (ahead <= Settings.LoadRadius)
                cell.Priority = Settings.LoadRadius + 1.0 + ahead;
            else if (cell.Activation && now <= Settings.KeepRadius)
                cell.Priority = 2.0 * (Settings.LoadRadius + 1.0) + now;
            else
                continue;
            Order.push_back(index);
        }
        const size_t count = std::min(Order.size(), Settings.MaxCells);
        std::partial_sort(Order.begin(), Order.begin() + count, Order.end(), [this](size_t left, size_t right) {
            if (Cells[left].Priority == Cells[right].Priority)
                return left < right;
            return Cells[left].Priority < Cells[right].Priority;
        });
        Order.resize(count);
        for (size_t index : Order)
            Cells[index].Wanted = true;
    }

    void Fail(StreamCell& cell, const std::string& reason)
    {
        LastError = PathToUtf8(cell.Path.filename()) + ": " + reason;
        cell.Failed = true;
    }

    void Poll(StreamCell& cell)
    {
        if (!cell.Read || !cell.Task.IsDone())
            return;
        auto read = std::move(cell.Read);
        if (!cell.Wanted)
            return;
        if (!cell.Task.IsCompleted() || !read->Prepared)
        {
            Fail(cell, "Cell missing, corrupt or incompatible");
            return;
        }
        cell.Activation = BeginStagedSceneActivation(World, std::move(read->Prepared), Options);
        if (!cell.Activation)
            Fail(cell, GetLastSceneIOError().message);
    }

    void Start(StreamCell& cell)
    {
        cell.Read = std::make_shared<CellRead>();
        cell.Task = Pool.Submit([result = cell.Read, path = cell.Path, digest = cell.Digest] {
            result->Prepared = PrepareBakedCell(path, digest);
        }, JobSystem::JobPriority::Background);
        if (!cell.Task.IsValid())
        {
            cell.Read.reset();
            Fail(cell, "The job pool refused a cell read");
        }
    }

    void Advance(StreamCell& cell, size_t limit, Clock::time_point start, std::chrono::microseconds budget,
                 WorldStreamProgress& progress)
    {
        if (!cell.Activation || progress.Operations >= limit)
            return;
        auto& activation = *cell.Activation;
        if (!cell.Wanted)
            activation.RequestCancel();
        if (activation.Phase() == SceneActivationPhase::Complete)
            return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
        if (elapsed >= budget)
            return;
        if (activation.Phase() == SceneActivationPhase::Ready)
            activation.RequestPublish();
        progress.Operations += activation.Step(limit - progress.Operations, budget - elapsed);
        if (activation.Phase() == SceneActivationPhase::Complete)
            ++progress.Published;
        if (activation.Phase() == SceneActivationPhase::Failed)
            Fail(cell, activation.Error().message);
        if (activation.Phase() == SceneActivationPhase::Cancelled || activation.Phase() == SceneActivationPhase::Failed)
            cell.Activation.reset();
    }
};

WorldStreamer::WorldStreamer(OpenKey, std::unique_ptr<Impl> impl) : m_Impl(std::move(impl)) {}

WorldStreamer::~WorldStreamer()
{
    for (auto& cell : m_Impl->Cells)
        if (cell.Activation)
            cell.Activation->RequestCancel();
}

std::unique_ptr<WorldStreamer> WorldStreamer::Open(ECS::World& world, JobSystem::WorkStealingThreadPool& pool,
    const std::filesystem::path& catalog, const WorldStreamSettings& settings, std::string& error,
    const SceneActivationOptions& options)
{
    error.clear();
    if (!(settings.LoadRadius >= 0 && settings.KeepRadius >= settings.LoadRadius &&
          std::isfinite(settings.KeepRadius) && settings.LookAheadSeconds >= 0 &&
          std::isfinite(settings.LookAheadSeconds) && settings.MaxPredictionMeters >= 0 &&
          std::isfinite(settings.MaxPredictionMeters) && settings.MaxCells && settings.MaxConcurrentReads))
    {
        error = "Invalid world streaming radii, prediction or cell budget";
        return {};
    }
    ByteBuffer bytes;
    if (!ReadFileBytesShared(catalog, bytes, 32u * 1024u * 1024u) || !bytes.Size())
    {
        error = "Cannot read the world catalog";
        return {};
    }
    auto state = std::make_unique<Impl>(Impl{world, pool, settings, options, world.GetLifecycleResetGeneration()});
    try
    {
        const auto document = nlohmann::json::parse(bytes.Data(), bytes.Data() + bytes.Size());
        const auto& cells = document.at("cells");
        if (document.at("format") != 1 || !cells.is_object() || cells.empty() || cells.size() > 65536)
        {
            error = "Invalid world catalog version or cell count";
            return {};
        }
        state->Cells.reserve(cells.size());
        for (const auto& [name, record] : cells.items())
            if (!ReadDefinition(catalog.parent_path(), name, record, state->Cells.emplace_back()))
            {
                error = "Invalid world cell " + name;
                return {};
            }
    }
    catch (const nlohmann::json::exception& exception)
    {
        error = exception.what();
        return {};
    }
    return std::make_unique<WorldStreamer>(OpenKey{}, std::move(state));
}

WorldStreamProgress WorldStreamer::Update(WorldPosition eye, Vector3F64 velocity, size_t maxOperations,
                                           std::chrono::microseconds budget)
{
    auto& state = *m_Impl;
    const auto start = Clock::now();
    if (state.Generation != state.World.GetLifecycleResetGeneration())
        return {.Error = "World was cleared. Reopen the catalog."};
    const double speed = velocity.Length();
    if (!ValidPoint(eye) || !std::isfinite(speed))
        return {.Error = "Expected a finite camera position and velocity"};
    const double seconds = speed > 0 ? std::min(state.Settings.LookAheadSeconds,
        state.Settings.MaxPredictionMeters / speed) : 0;
    const auto predicted = eye + velocity * seconds;
    if (!ValidPoint(predicted))
        return {.Error = "Predicted position exceeds the world range"};
    state.Choose(eye, predicted);
    WorldStreamProgress progress;
    progress.Wanted = state.Order.size();
    size_t occupied = 0;
    size_t reading = 0;
    for (auto& cell : state.Cells)
    {
        if (!cell.Wanted)
            cell.Failed = false;
        state.Poll(cell);
        if (!cell.Wanted)
            state.Advance(cell, maxOperations, start, budget, progress);
        reading += cell.Read != nullptr;
        occupied += cell.Activation != nullptr || cell.Read != nullptr;
    }
    for (size_t index : state.Order)
    {
        auto& cell = state.Cells[index];
        if (!cell.Failed && !cell.Activation && !cell.Read && occupied < state.Settings.MaxCells &&
            reading < state.Settings.MaxConcurrentReads)
        {
            state.Start(cell);
            if (cell.Read)
            {
                ++reading;
                ++occupied;
            }
        }
        state.Advance(cell, maxOperations, start, budget, progress);
        if (cell.Activation && cell.Activation->Phase() == SceneActivationPhase::Complete)
            ++progress.Resident;
        if (cell.Failed)
            progress.Error = state.LastError;
    }
    progress.Reading = reading;
    for (const auto& cell : state.Cells)
        if (cell.Activation && cell.Activation->Phase() != SceneActivationPhase::Complete)
            ++progress.Staging;
    return progress;
}
}
