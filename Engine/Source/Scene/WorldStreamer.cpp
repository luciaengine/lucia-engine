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
    std::filesystem::path HlodPath;
    WorldPosition Min;
    WorldPosition Max;
    WorldCellCoord Coord{};
    StreamingLayer Layer = StreamingLayer::Geometry;
    std::array<uint8, 32> Digest{};
    std::array<uint8, 32> HlodDigest{};
    std::shared_ptr<CellRead> Read;
    std::shared_ptr<CellRead> HlodRead;
    JobSystem::TaskHandle Task;
    JobSystem::TaskHandle HlodTask;
    std::unique_ptr<StagedSceneActivation> Activation;
    std::unique_ptr<StagedSceneActivation> HlodActivation;
    WorldCellState State = WorldCellState::Unloaded;
    bool HasHlod = false;
    bool Wanted = false;
    bool HlodWanted = false;
    bool Failed = false;
    bool HlodFailed = false;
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

bool ValidateCellName(const std::string& name)
{
    return !name.empty() && name.size() <= 80 && name.front() >= 'a' && name.front() <= 'z' &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
}

bool ReadDigest(const nlohmann::json& digest, std::array<uint8, 32>& out)
{
    if (!digest.is_array() || digest.size() != out.size())
        return false;
    for (size_t byte = 0; byte < out.size(); ++byte)
    {
        if (!digest[byte].is_number_unsigned() || digest[byte].get<uint64>() > 255)
            return false;
        out[byte] = digest[byte].get<uint8>();
    }
    return true;
}

bool ReadDefinition(const std::filesystem::path& directory, const std::string& name,
                    const nlohmann::json& record, StreamCell& cell)
{
    if (!ValidateCellName(name))
        return false;
    cell.Path = directory / (name + ".scene");
    const auto& box = record.at("bounds");
    if (!box.is_array() || box.size() != 6 || !ReadDigest(record.at("sha256"), cell.Digest))
        return false;
    cell.Min = {box.at(0).get<double>(), box.at(1).get<double>(), box.at(2).get<double>()};
    cell.Max = {box.at(3).get<double>(), box.at(4).get<double>(), box.at(5).get<double>()};
    if (!ValidPoint(cell.Min) || !ValidPoint(cell.Max) || cell.Min.X > cell.Max.X ||
        cell.Min.Y > cell.Max.Y || cell.Min.Z > cell.Max.Z)
        return false;
    const WorldPosition center{0.5 * (cell.Min.X + cell.Max.X),
                               0.5 * (cell.Min.Y + cell.Max.Y),
                               0.5 * (cell.Min.Z + cell.Max.Z)};
    cell.Coord = PositionToCell(center, 64.0, PartitionMode::Grid2D);

    if (record.contains("layer"))
    {
        const auto layerOpt = ParseStreamingLayer(record.at("layer").get<std::string>());
        if (!layerOpt.has_value())
            return false;
        cell.Layer = *layerOpt;
    }
    if (record.contains("hlod"))
    {
        const auto& hlod = record.at("hlod");
        if (!hlod.is_object())
            return false;
        const std::string hlodName = hlod.at("name").get<std::string>();
        if (!ValidateCellName(hlodName) || !ReadDigest(hlod.at("sha256"), cell.HlodDigest))
            return false;
        cell.HlodPath = directory / (hlodName + ".scene");
        cell.HasHlod = true;
    }
    return true;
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
    std::vector<WorldCellTransition> LastTransitions;
    std::string LastError;

    void SetCellState(StreamCell& cell, WorldCellState nextState)
    {
        if (!Settings.EnableHlodHandoff || cell.State == nextState)
            return;
        const WorldCellState prev = cell.State;
        cell.State = nextState;
        LastTransitions.push_back(WorldCellTransition{
            cell.Coord, cell.Layer, prev, nextState, IsHlodProxyVisible(nextState)});
    }

    void Choose(WorldPosition eye, WorldPosition predicted)
    {
        Order.clear();
        const bool hlodActive = Settings.EnableHlodHandoff &&
                                (Settings.HlodEnterRadius > 0.0 || Settings.HlodExitRadius > 0.0);
        for (size_t index = 0; index < Cells.size(); ++index)
        {
            auto& cell = Cells[index];
            cell.Wanted = false;
            const double now = cell.Distance(eye);
            const double ahead = cell.Distance(predicted);
            const bool keepHlod = hlodActive &&
                                  (now <= Settings.HlodEnterRadius ||
                                   (IsHlodProxyVisible(cell.State) && now <= Settings.HlodExitRadius));
            cell.HlodWanted = keepHlod;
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
        if (cell.Read && cell.Task.IsDone())
        {
            auto read = std::move(cell.Read);
            if (!cell.Wanted)
            {
                if (cell.State == WorldCellState::Loading)
                    SetCellState(cell, WorldCellState::HlodOnly);
            }
            else if (!cell.Task.IsCompleted() || !read->Prepared)
            {
                Fail(cell, "Cell missing, corrupt or incompatible");
                if (cell.State == WorldCellState::Loading)
                    SetCellState(cell, WorldCellState::HlodOnly);
            }
            else
            {
                cell.Activation = BeginStagedSceneActivation(World, std::move(read->Prepared), Options);
                if (!cell.Activation)
                {
                    Fail(cell, GetLastSceneIOError().message);
                    if (cell.State == WorldCellState::Loading)
                        SetCellState(cell, WorldCellState::HlodOnly);
                }
            }
        }
        if (cell.HlodRead && cell.HlodTask.IsDone())
        {
            auto read = std::move(cell.HlodRead);
            const bool needHlod = Settings.EnableHlodHandoff && cell.HasHlod &&
                                  (cell.HlodWanted || IsHlodProxyVisible(cell.State));
            if (!needHlod)
                return;
            if (!cell.HlodTask.IsCompleted() || !read->Prepared)
            {
                cell.HlodFailed = true;
                LastError = PathToUtf8(cell.HlodPath.filename()) + ": HLOD cell missing, corrupt or incompatible";
                return;
            }
            cell.HlodActivation = BeginStagedSceneActivation(World, std::move(read->Prepared), Options);
            if (!cell.HlodActivation)
            {
                cell.HlodFailed = true;
                LastError = PathToUtf8(cell.HlodPath.filename()) + ": " + GetLastSceneIOError().message;
            }
        }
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
            return;
        }
        if (Settings.EnableHlodHandoff)
        {
            if (cell.State == WorldCellState::Unloaded)
                SetCellState(cell, WorldCellState::HlodOnly);
            SetCellState(cell, WorldCellState::Loading);
        }
    }

    void StartHlod(StreamCell& cell)
    {
        cell.HlodRead = std::make_shared<CellRead>();
        cell.HlodTask = Pool.Submit([result = cell.HlodRead, path = cell.HlodPath, digest = cell.HlodDigest] {
            result->Prepared = PrepareBakedCell(path, digest);
        }, JobSystem::JobPriority::Background);
        if (!cell.HlodTask.IsValid())
        {
            cell.HlodRead.reset();
            cell.HlodFailed = true;
            LastError = PathToUtf8(cell.HlodPath.filename()) + ": The job pool refused an HLOD cell read";
        }
    }

    void Advance(StreamCell& cell, size_t limit, Clock::time_point start, std::chrono::microseconds budget,
                 WorldStreamProgress& progress)
    {
        if (!cell.Activation || progress.Operations >= limit)
            return;
        auto& activation = *cell.Activation;
        if (!cell.Wanted)
        {
            activation.RequestCancel();
            if (cell.State == WorldCellState::Resident)
                SetCellState(cell, WorldCellState::Unloading);
            else if (cell.State == WorldCellState::Loading)
                SetCellState(cell, WorldCellState::HlodOnly);
        }
        else if (cell.State == WorldCellState::Unloading)
        {
            SetCellState(cell, WorldCellState::Resident);
        }
        if (activation.Phase() == SceneActivationPhase::Complete)
            return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
        if (elapsed >= budget)
            return;
        if (activation.Phase() == SceneActivationPhase::Ready)
            activation.RequestPublish();
        progress.Operations += activation.Step(limit - progress.Operations, budget - elapsed);
        if (activation.Phase() == SceneActivationPhase::Complete)
        {
            ++progress.Published;
            if (Settings.EnableHlodHandoff)
                SetCellState(cell, WorldCellState::Resident);
        }
        if (activation.Phase() == SceneActivationPhase::Failed)
        {
            Fail(cell, activation.Error().message);
            if (cell.State == WorldCellState::Loading)
                SetCellState(cell, WorldCellState::HlodOnly);
        }
        if (activation.Phase() == SceneActivationPhase::Cancelled || activation.Phase() == SceneActivationPhase::Failed)
        {
            const bool wasUnloading = (cell.State == WorldCellState::Unloading);
            cell.Activation.reset();
            if (Settings.EnableHlodHandoff && wasUnloading)
            {
                SetCellState(cell, WorldCellState::HlodOnly);
                if (!cell.HlodWanted)
                    SetCellState(cell, WorldCellState::Unloaded);
            }
        }
    }

    void AdvanceHlod(StreamCell& cell, size_t limit, Clock::time_point start, std::chrono::microseconds budget,
                     WorldStreamProgress& progress)
    {
        if (!cell.HlodActivation || progress.Operations >= limit)
            return;
        auto& activation = *cell.HlodActivation;
        const bool keepHlod = Settings.EnableHlodHandoff &&
                              (cell.State == WorldCellState::HlodOnly ||
                               cell.State == WorldCellState::Loading ||
                               cell.State == WorldCellState::Unloading);
        if (!keepHlod)
            activation.RequestCancel();
        if (keepHlod && activation.Phase() == SceneActivationPhase::Complete)
            return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
        if (elapsed >= budget)
            return;
        if (keepHlod && activation.Phase() == SceneActivationPhase::Ready)
            activation.RequestPublish();
        progress.Operations += activation.Step(limit - progress.Operations, budget - elapsed);
        if (activation.Phase() == SceneActivationPhase::Failed)
        {
            cell.HlodFailed = true;
            LastError = PathToUtf8(cell.HlodPath.filename()) + ": " + activation.Error().message;
        }
        if (activation.Phase() == SceneActivationPhase::Cancelled || activation.Phase() == SceneActivationPhase::Failed)
            cell.HlodActivation.reset();
    }
};

WorldStreamer::WorldStreamer(OpenKey, std::unique_ptr<Impl> impl) : m_Impl(std::move(impl)) {}

WorldStreamer::~WorldStreamer()
{
    for (auto& cell : m_Impl->Cells)
    {
        if (cell.Activation)
            cell.Activation->RequestCancel();
        if (cell.HlodActivation)
            cell.HlodActivation->RequestCancel();
    }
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
    if (settings.EnableHlodHandoff &&
        !(settings.HlodEnterRadius >= 0 && settings.HlodExitRadius >= settings.HlodEnterRadius &&
          std::isfinite(settings.HlodExitRadius)))
    {
        error = "Invalid HLOD streaming radii";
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
    state.LastTransitions.clear();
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
        if (!cell.HlodWanted)
            cell.HlodFailed = false;
        state.Poll(cell);
        if (!cell.Wanted)
            state.Advance(cell, maxOperations, start, budget, progress);
        if (state.Settings.EnableHlodHandoff && !cell.Wanted && !cell.Activation && !cell.Read)
        {
            if (cell.HlodWanted && cell.State == WorldCellState::Unloaded)
                state.SetCellState(cell, WorldCellState::HlodOnly);
            else if (!cell.HlodWanted && cell.State == WorldCellState::HlodOnly)
                state.SetCellState(cell, WorldCellState::Unloaded);
        }
        reading += (cell.Read ? 1u : 0u) + (cell.HlodRead ? 1u : 0u);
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
    if (state.Settings.EnableHlodHandoff)
    {
        for (auto& cell : state.Cells)
        {
            const bool needHlod = cell.HasHlod && !cell.HlodFailed && IsHlodProxyVisible(cell.State);
            if (needHlod && !cell.HlodActivation && !cell.HlodRead &&
                reading < state.Settings.MaxConcurrentReads)
            {
                state.StartHlod(cell);
                if (cell.HlodRead)
                    ++reading;
            }
            state.AdvanceHlod(cell, maxOperations, start, budget, progress);
        }
    }
    progress.Reading = reading;
    for (const auto& cell : state.Cells)
    {
        if (cell.Activation && cell.Activation->Phase() != SceneActivationPhase::Complete)
            ++progress.Staging;
        if (state.Settings.EnableHlodHandoff)
        {
            switch (cell.State)
            {
            case WorldCellState::HlodOnly: ++progress.HlodOnly; break;
            case WorldCellState::Loading: ++progress.Loading; break;
            case WorldCellState::Unloading: ++progress.Unloading; break;
            default: break;
            }
        }
    }
    return progress;
}

const std::vector<WorldCellTransition>& WorldStreamer::GetLastTransitions() const
{
    return m_Impl->LastTransitions;
}
}
