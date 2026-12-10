#include "AssetCore/Asset.h"
#include "FileSystem/SharedFileRead.h"
#include <chrono>

namespace GameEngine {

Asset::Asset(const GUID& guid, AssetType type, const std::filesystem::path& path, String typeId)
    : m_Guid(guid)
    , m_Type(type)
    , m_TypeIdString(std::move(typeId))
    , m_Path(path)
    , m_State(AssetState::Unloaded)
{
    if (m_TypeIdString.empty())
    {
        m_TypeIdString = AssetTypeToString(type);
    }
    m_TypeId = HashAssetTypeId(m_TypeIdString);

    UpdateLastModifiedTime();
}

std::filesystem::path Asset::GetPath() const
{
    std::lock_guard lock(m_FileIdentityMutex);
    return m_Path;
}

String Asset::GetName() const
{
    std::lock_guard lock(m_FileIdentityMutex);
    return m_Name.empty() ? m_Path.stem().string() : m_Name;
}

void Asset::SetFileIdentity(std::filesystem::path path, String name)
{
    std::lock_guard lock(m_FileIdentityMutex);
    m_Path = std::move(path);
    m_Name = std::move(name);
}

void Asset::SetName(String name)
{
    std::lock_guard lock(m_FileIdentityMutex);
    m_Name = std::move(name);
}

String Asset::GetExtension() const
{
    return GetPath().extension().string();
}

std::filesystem::file_time_type Asset::GetLastModified() const
{
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(GetPath(), error);
    return error ? m_LastModified : modified;
}

bool Asset::Exists() const {
    try {
        return std::filesystem::exists(GetPath());
    } catch (...) {
        return false;
    }
}

ReloadOutcome Asset::Reload() {
    // Sample the timestamp before the read, not after: a write that lands while
    // we are reading leaves a newer one on disk, and stamping that would retire
    // bytes we never saw. Stamping an older timestamp only costs another pass.
    const auto path = GetPath();
    std::error_code timestampError;
    const auto modified = std::filesystem::last_write_time(path, timestampError);
    const auto observed = timestampError ? m_LastModified : modified;

    // Read first. Unloading before the read is what lets a deleted file, a
    // half-written save or a sharing violation strip a perfectly good loaded
    // asset; the bytes have to be in hand before the live payload is touched.
    ByteBuffer data;
    if (!ReadFileBytesShared(path, data, GetMaximumReadBytes())) {
        return ReloadOutcome::Failed;
    }

    // Record the file time of the bytes that were read, whether or not they load.
    // GetLastModified() returns it when the file cannot be read.
    m_LastModified = observed;

    // No bytes is not a payload. A save that truncates before it writes puts
    // the file through zero length first, and that is a change a watcher
    // reports, so an empty read is a save in progress far more often than a
    // file somebody emptied — the same reading AssetIOService takes on the
    // async path. The live payload beats nothing either way.
    //
    // No retry sleep here: this runs inline on the main thread. The writing
    // half of the save raises its own change, so the finished file reloads on
    // its own.
    if (data.Size() == 0) {
        return ReloadOutcome::Deferred;
    }

    if (!ReloadFromData(data)) {
        return ReloadOutcome::Failed;
    }

    PostLoad();
    return ReloadOutcome::Reloaded;
}

bool Asset::ReloadFromData(std::span<const uint8> data) {
    Unload();
    return LoadFromData(data);
}

bool Asset::AdoptReload(Asset& staged) {
    if (!AdoptReloadedPayload(staged)) {
        return false;
    }

    // Same bookkeeping tail as Reload(): the asset now carries the payload of
    // the current on-disk bytes.
    SetState(AssetState::Loaded);
    UpdateLastModifiedTime();
    return true;
}

void Asset::UpdateLastModifiedTime() const
{
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(GetPath(), error);
    if (!error)
        m_LastModified = modified;
}

} // namespace GameEngine
