#pragma once

#include "DebugServer/Preview/PreviewGameplay.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/FormatNumber.h"
#include "Types/Sha256.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::Editor::WebPreview
{
inline constexpr int kMaxRecordBytes = 16 * 1024 * 1024;

// Called between frames. Temporarily assert the clock's editor pause bit without
// changing the toolbar or the game's independent request to pause.
class BoundaryPause
{
    using Pause = ECS::SimulationClock::PauseSource;

public:
    explicit BoundaryPause(ECS::World& world) : m_Clock(world.GetSimulationClock())
    {
        auto copy = m_Clock;
        copy.Resume(Pause::Game);
        m_WasPaused = copy.IsPaused();
        m_Clock.Pause(Pause::Editor);
    }

    ~BoundaryPause()
    {
        if (!m_WasPaused)
            m_Clock.Resume(Pause::Editor);
    }

    bool WasPaused() const { return m_WasPaused; }

private:
    ECS::SimulationClock& m_Clock;
    bool m_WasPaused;
};

inline std::string SceneDigest(const std::filesystem::path& path)
{
    constexpr uint64 kMaxSceneBytes = 64 * 1024 * 1024;
    ByteBuffer bytes;
    if (!ReadFileBytesShared(path, bytes, kMaxSceneBytes) || bytes.Size() == 0)
        return {};
    std::string digest;
    AppendHexBytes(digest, Hashing::Sha256({reinterpret_cast<const char*>(bytes.Data()), bytes.Size()}));
    return digest;
}

inline bool Capture(ECS::World& world, Physics::PhysicsWorld* physics, const std::filesystem::path& scene,
                    std::string& record, std::string& error, std::string_view draftDigest = {})
{
    record.clear();
    const auto digest = SceneDigest(scene);
    if (digest.empty())
    {
        error = "Save a readable scene of at most 64 MiB before switching.";
        return false;
    }
    nlohmann::json packet = {{"scene", scene.generic_string()}, {"digest", digest}};
    if (!draftDigest.empty())
        packet["draft"] = draftDigest;
    {
        const BoundaryPause pause(world);
        packet["paused"] = pause.WasPaused();
        if (!CapturePreviewGameplay(world, physics, packet["gameplay"], error))
            return false;
    }
    // ASCII makes the size limit identical in JS and WASM, including for non-ASCII scene IDs.
    auto encoded = packet.dump(-1, ' ', true);
    if (encoded.size() > kMaxRecordBytes)
    {
        error = "The game record exceeds 16 MiB.";
        return false;
    }
    record = std::move(encoded);
    return true;
}

inline bool Restore(ECS::World& world, Physics::PhysicsWorld* physics, const std::filesystem::path& scene,
                    std::string_view record, bool& paused, std::string& error, std::string_view draftDigest = {})
{
    if (record.empty() || record.size() > kMaxRecordBytes)
    {
        error = "Missing or oversized game record.";
        return false;
    }
    const auto packet = nlohmann::json::parse(record, nullptr, false);
    if (!packet.is_object() || !packet.contains("scene") || packet["scene"] != scene.generic_string() ||
        !packet.contains("digest") || !packet["digest"].is_string() ||
        packet["digest"].get_ref<const std::string&>().size() != 64 || packet["digest"] != SceneDigest(scene) ||
        (packet.contains("draft") ? packet["draft"] != draftDigest : !draftDigest.empty()) ||
        !packet.contains("paused") || !packet["paused"].is_boolean() ||
        !packet.contains("gameplay") || !packet["gameplay"].contains("extensions"))
    {
        error = "Check the saved scene and gameplay record before trying again.";
        return false;
    }
    const BoundaryPause pause(world);
    if (!RestorePreviewGameplay(world, physics, packet["gameplay"], error))
        return false;
    paused = packet["paused"].get<bool>();
    return true;
}
} // namespace GameEngine::Editor::WebPreview
