#pragma once

#include "Serialization/JsonRead.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#if defined(_WIN32)
#include <cstdio>
#include <io.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace GameEngine::Serialization
{

/// Payload encoding stored inside a versioned save slot container.
enum class SavePayloadFormat : std::uint8_t
{
    Binary = 1,
    Json = 2,
};

/// Result status code for SaveGameArchive encode, decode, migration, and disk operations.
enum class SaveArchiveError : std::uint8_t
{
    None = 0,
    InvalidArgument,
    IoError,
    NotFound,
    BadMagic,
    UnsupportedFormatVersion,
    UnsupportedPayloadFormat,
    Truncated,
    SizeLimitExceeded,
    HeaderChecksumMismatch,
    PayloadChecksumMismatch,
    InvalidPayloadJson,
    SchemaTooNew,
    MigrationMissing,
    MigrationFailed,
};

/// Stable human-readable label for a SaveArchiveError value.
inline const char* ToString(SaveArchiveError error) noexcept
{
    switch (error)
    {
    case SaveArchiveError::None: return "None";
    case SaveArchiveError::InvalidArgument: return "InvalidArgument";
    case SaveArchiveError::IoError: return "IoError";
    case SaveArchiveError::NotFound: return "NotFound";
    case SaveArchiveError::BadMagic: return "BadMagic";
    case SaveArchiveError::UnsupportedFormatVersion: return "UnsupportedFormatVersion";
    case SaveArchiveError::UnsupportedPayloadFormat: return "UnsupportedPayloadFormat";
    case SaveArchiveError::Truncated: return "Truncated";
    case SaveArchiveError::SizeLimitExceeded: return "SizeLimitExceeded";
    case SaveArchiveError::HeaderChecksumMismatch: return "HeaderChecksumMismatch";
    case SaveArchiveError::PayloadChecksumMismatch: return "PayloadChecksumMismatch";
    case SaveArchiveError::InvalidPayloadJson: return "InvalidPayloadJson";
    case SaveArchiveError::SchemaTooNew: return "SchemaTooNew";
    case SaveArchiveError::MigrationMissing: return "MigrationMissing";
    case SaveArchiveError::MigrationFailed: return "MigrationFailed";
    }
    return "Unknown";
}

/// Status returned by void-style SaveGameArchive operations.
struct SaveStatus
{
    SaveArchiveError Error = SaveArchiveError::None;
    std::string Message;

    [[nodiscard]] bool IsOk() const noexcept { return Error == SaveArchiveError::None; }
    explicit operator bool() const noexcept { return IsOk(); }

    static SaveStatus Ok() { return {}; }
    static SaveStatus Fail(SaveArchiveError error, std::string message = {})
    {
        return SaveStatus{error, std::move(message)};
    }
};

/// Value-or-error result returned by SaveGameArchive read and encode operations.
template <typename T>
struct SaveArchiveResult
{
    T Value{};
    SaveArchiveError Error = SaveArchiveError::None;
    std::string Message;

    [[nodiscard]] bool IsOk() const noexcept { return Error == SaveArchiveError::None; }
    explicit operator bool() const noexcept { return IsOk(); }

    static SaveArchiveResult Ok(T value)
    {
        SaveArchiveResult result;
        result.Value = std::move(value);
        return result;
    }

    static SaveArchiveResult Fail(SaveArchiveError error, std::string message = {})
    {
        SaveArchiveResult result;
        result.Error = error;
        result.Message = std::move(message);
        return result;
    }
};

/// Metadata stored in the save slot header so slot lists can inspect saves without decoding payloads.
struct SaveSlotMetadata
{
    std::uint32_t FormatVersion = 1u;
    SavePayloadFormat Format = SavePayloadFormat::Binary;
    std::uint32_t SchemaVersion = 1u;
    std::uint64_t TimestampUnixMs = 0u;
    std::uint64_t PlayTimeSeconds = 0u;
    std::string SlotName;
    std::string Label;
    std::string MetadataJson;
    std::uint64_t PayloadSizeBytes = 0u;
    std::uint64_t PayloadFnv1a64 = 0u;
    std::uint32_t PayloadCrc32 = 0u;
};

/// Decoded save slot contents containing metadata and either binary bytes or a parsed JSON document.
struct SaveSlotData
{
    SaveSlotMetadata Metadata;
    std::vector<std::uint8_t> BinaryPayload;
    nlohmann::json JsonPayload;
};

/// Step function upgrading a decoded SaveSlotData from one schema version to a newer one.
/// Return false and populate outError to abort the migration chain.
using SaveMigrationFn = std::function<bool(SaveSlotData& slot, std::string& outError)>;

namespace SaveArchiveDetail
{

inline constexpr std::array<std::uint8_t, 8> kMagic = {'G', 'E', 'S', 'A', 'V', 'E', '0', '1'};
inline constexpr std::uint32_t kFormatVersion = 1u;
// Fixed header before variable strings: magic(8) + formatVer(4) + payloadFmt(1) + flags(1) + reserved(2)
// + schemaVer(4) + timestampMs(8) + playTimeSec(8) + slotNameLen(4) + labelLen(4) + metaJsonLen(4) + payloadLen(8).
inline constexpr std::size_t kFixedPrefixBytes = 56u;
// Checksum trailer after variable strings: headerFnv(8) + payloadFnv(8) + payloadCrc32(4) + reserved(4).
inline constexpr std::size_t kChecksumTrailerBytes = 24u;
inline constexpr std::size_t kMaxMetadataStringBytes = 4096u;
inline constexpr std::size_t kMaxMetadataJsonBytes = 64u * 1024u;
inline constexpr std::uint64_t kMaxPayloadBytes = 256ull * 1024ull * 1024ull;

inline constexpr std::array<std::uint32_t, 256> MakeCrc32Table() noexcept
{
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256u; ++i)
    {
        std::uint32_t c = i;
        for (int bit = 0; bit < 8; ++bit)
        {
            c = (c & 1u) != 0u ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
        }
        table[i] = c;
    }
    return table;
}

inline constexpr std::array<std::uint32_t, 256> kCrc32Table = MakeCrc32Table();

struct ParsedHeader
{
    SaveSlotMetadata Metadata;
    std::uint64_t HeaderFnv1a64 = 0u;
    std::size_t PayloadOffset = 0u;
};

inline std::uint64_t CurrentUnixTimestampMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return ms > 0 ? static_cast<std::uint64_t>(ms) : 0u;
}

inline std::filesystem::path MakeTempPath(const std::filesystem::path& targetPath)
{
    static std::atomic<std::uint64_t> s_Sequence{1u};
    const std::uint64_t seq = s_Sequence.fetch_add(1u, std::memory_order_relaxed);
    std::filesystem::path tempPath = targetPath;
    tempPath += ".tmp." + std::to_string(seq);
    return tempPath;
}

inline bool WriteAllBytesDurable(const std::filesystem::path& tempPath,
                                 std::span<const std::uint8_t> bytes,
                                 std::string& outError)
{
#if defined(_WIN32)
    FILE* file = nullptr;
    if (_wfopen_s(&file, tempPath.c_str(), L"wb") != 0 || file == nullptr)
    {
        outError = "failed to open temporary save file for writing";
        return false;
    }
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        const std::size_t written = std::fwrite(bytes.data() + offset, 1u, bytes.size() - offset, file);
        if (written == 0u)
        {
            outError = "failed writing temporary save file";
            std::fclose(file);
            return false;
        }
        offset += written;
    }
    const bool flushOk = std::fflush(file) == 0 && _commit(_fileno(file)) == 0;
    const bool closeOk = std::fclose(file) == 0;
    if (!flushOk || !closeOk)
    {
        outError = "failed flushing temporary save file";
        return false;
    }
    return true;
#else
    const int fd = ::open(tempPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
    {
        outError = std::string("failed to open temporary save file: ") + std::strerror(errno);
        return false;
    }
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        const ssize_t written = ::write(fd, bytes.data() + offset, bytes.size() - offset);
        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            outError = std::string("failed writing temporary save file: ") + std::strerror(errno);
            ::close(fd);
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    const int syncResult = ::fsync(fd);
    const int closeResult = ::close(fd);
    if (syncResult != 0 || closeResult != 0)
    {
        outError = "failed flushing temporary save file";
        return false;
    }
    return true;
#endif
}

inline void RemoveQuietly(const std::filesystem::path& path) noexcept
{
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

inline SaveStatus ReadFileExact(std::ifstream& stream, std::span<std::uint8_t> out)
{
    if (out.empty())
        return SaveStatus::Ok();
    stream.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (stream.gcount() != static_cast<std::streamsize>(out.size()))
        return SaveStatus::Fail(SaveArchiveError::Truncated, "save file ended unexpectedly");
    return SaveStatus::Ok();
}

inline SaveArchiveResult<ParsedHeader> ParseHeaderBytes(
    std::span<const std::uint8_t> fixedPrefix,
    std::uint32_t& outSlotNameLen,
    std::uint32_t& outLabelLen,
    std::uint32_t& outMetaJsonLen)
{
    if (fixedPrefix.size() < kFixedPrefixBytes)
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::Truncated, "save header prefix truncated");

    LittleEndianReader reader(fixedPrefix);
    const std::uint8_t* magicPtr = nullptr;
    if (!reader.Take(kMagic.size(), magicPtr) || std::memcmp(magicPtr, kMagic.data(), kMagic.size()) != 0)
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::BadMagic, "invalid save file magic header");

    std::uint32_t formatVersion = 0u;
    std::uint8_t formatByte = 0u;
    std::uint8_t flags = 0u;
    std::uint16_t reserved = 0u;
    std::uint32_t schemaVersion = 0u;
    std::uint64_t timestampUnixMs = 0u;
    std::uint64_t playTimeSeconds = 0u;
    std::uint64_t payloadLength = 0u;

    if (!reader.Read(formatVersion) || !reader.Read(formatByte) || !reader.Read(flags) || !reader.Read(reserved) ||
        !reader.Read(schemaVersion) || !reader.Read(timestampUnixMs) || !reader.Read(playTimeSeconds) ||
        !reader.Read(outSlotNameLen) || !reader.Read(outLabelLen) || !reader.Read(outMetaJsonLen) ||
        !reader.Read(payloadLength))
    {
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::Truncated, "save header fields truncated");
    }

    if (formatVersion != kFormatVersion)
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::UnsupportedFormatVersion,
                                                     "unsupported save container format version");

    if (formatByte != static_cast<std::uint8_t>(SavePayloadFormat::Binary) &&
        formatByte != static_cast<std::uint8_t>(SavePayloadFormat::Json))
    {
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::UnsupportedPayloadFormat,
                                                     "unsupported save payload format");
    }

    if (outSlotNameLen > kMaxMetadataStringBytes || outLabelLen > kMaxMetadataStringBytes ||
        outMetaJsonLen > kMaxMetadataJsonBytes || payloadLength > kMaxPayloadBytes)
    {
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::SizeLimitExceeded,
                                                     "save slot field exceeds size limit");
    }

    ParsedHeader parsed;
    parsed.Metadata.FormatVersion = formatVersion;
    parsed.Metadata.Format = static_cast<SavePayloadFormat>(formatByte);
    parsed.Metadata.SchemaVersion = schemaVersion;
    parsed.Metadata.TimestampUnixMs = timestampUnixMs;
    parsed.Metadata.PlayTimeSeconds = playTimeSeconds;
    parsed.Metadata.PayloadSizeBytes = payloadLength;
    return SaveArchiveResult<ParsedHeader>::Ok(std::move(parsed));
}

inline SaveArchiveResult<ParsedHeader> FinishHeaderParse(
    ParsedHeader parsed,
    std::span<const std::uint8_t> fixedPrefix,
    std::span<const std::uint8_t> metadataBytes,
    std::span<const std::uint8_t> trailerBytes,
    std::uint32_t slotNameLen,
    std::uint32_t labelLen,
    std::uint32_t metaJsonLen)
{
    if (trailerBytes.size() < kChecksumTrailerBytes)
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::Truncated, "save header checksum truncated");

    LittleEndianReader trailerReader(trailerBytes);
    std::uint64_t storedHeaderFnv = 0u;
    std::uint64_t storedPayloadFnv = 0u;
    std::uint32_t storedPayloadCrc = 0u;
    std::uint32_t reservedTrailer = 0u;
    if (!trailerReader.Read(storedHeaderFnv) || !trailerReader.Read(storedPayloadFnv) ||
        !trailerReader.Read(storedPayloadCrc) || !trailerReader.Read(reservedTrailer))
    {
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::Truncated, "save checksum trailer truncated");
    }

    std::uint64_t computedHeaderFnv = Hashing::Fnv1a64(fixedPrefix.data(), fixedPrefix.size());
    if (!metadataBytes.empty())
        computedHeaderFnv = Hashing::Fnv1a64(metadataBytes.data(), metadataBytes.size(), computedHeaderFnv);
    if (computedHeaderFnv != storedHeaderFnv)
    {
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::HeaderChecksumMismatch,
                                                     "save header checksum mismatch");
    }

    const std::size_t expectedMetaSize =
        static_cast<std::size_t>(slotNameLen) + static_cast<std::size_t>(labelLen) + static_cast<std::size_t>(metaJsonLen);
    if (metadataBytes.size() != expectedMetaSize)
        return SaveArchiveResult<ParsedHeader>::Fail(SaveArchiveError::Truncated, "save metadata section truncated");

    const auto* cursor = reinterpret_cast<const char*>(metadataBytes.data());
    parsed.Metadata.SlotName.assign(cursor, slotNameLen);
    cursor += slotNameLen;
    parsed.Metadata.Label.assign(cursor, labelLen);
    cursor += labelLen;
    parsed.Metadata.MetadataJson.assign(cursor, metaJsonLen);
    parsed.Metadata.PayloadFnv1a64 = storedPayloadFnv;
    parsed.Metadata.PayloadCrc32 = storedPayloadCrc;
    parsed.HeaderFnv1a64 = storedHeaderFnv;
    parsed.PayloadOffset = kFixedPrefixBytes + expectedMetaSize + kChecksumTrailerBytes;
    return SaveArchiveResult<ParsedHeader>::Ok(std::move(parsed));
}

inline std::uint32_t ComputeCrc32Bytes(std::span<const std::uint8_t> bytes) noexcept
{
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t byte : bytes)
        crc = kCrc32Table[(crc ^ byte) & 0xFFu] ^ (crc >> 8u);
    return crc ^ 0xFFFFFFFFu;
}

inline SaveStatus ValidatePayloadChecksums(const SaveSlotMetadata& metadata, std::span<const std::uint8_t> payload)
{
    if (payload.size() != metadata.PayloadSizeBytes)
        return SaveStatus::Fail(SaveArchiveError::Truncated, "save payload length does not match header");
    const std::uint64_t fnv = Hashing::Fnv1a64(payload.data(), payload.size());
    if (fnv != metadata.PayloadFnv1a64)
        return SaveStatus::Fail(SaveArchiveError::PayloadChecksumMismatch, "save payload FNV-1a checksum mismatch");
    if (ComputeCrc32Bytes(payload) != metadata.PayloadCrc32)
        return SaveStatus::Fail(SaveArchiveError::PayloadChecksumMismatch, "save payload CRC32 checksum mismatch");
    return SaveStatus::Ok();
}

} // namespace SaveArchiveDetail

/// Computes the standard IEEE CRC32 checksum over a byte span.
inline std::uint32_t ComputeCrc32(std::span<const std::uint8_t> bytes) noexcept
{
    return SaveArchiveDetail::ComputeCrc32Bytes(bytes);
}

/**
 * @brief Versioned binary/JSON save slot archive with integrity checks, metadata-only header reads,
 * pluggable schema migration chains, atomic temp-file-write + rename persistence, and `.bak` rotation.
 *
 * Thread affinity: RegisterMigration() is intended for setup before concurrent reads. Once configured,
 * Encode*, Decode*, Read*, and Write* to distinct paths are safe to call concurrently.
 */
class SaveGameArchive
{
  public:
    /// Returns the backup path paired with `path` (for example `slot0.sav` -> `slot0.sav.bak`).
    static std::filesystem::path BackupPath(const std::filesystem::path& path)
    {
        std::filesystem::path backup = path;
        backup += ".bak";
        return backup;
    }

    /// Registers a forward schema migration step from `fromVersion` to `toVersion` (`toVersion > fromVersion`).
    /// Replacing an existing edge with the same pair overwrites it.
    bool RegisterMigration(std::uint32_t fromVersion, std::uint32_t toVersion, SaveMigrationFn migration)
    {
        if (toVersion <= fromVersion || !migration)
            return false;

        std::vector<MigrationEdge>& edges = m_Migrations.GetOrInsert(fromVersion);
        for (MigrationEdge& edge : edges)
        {
            if (edge.ToVersion == toVersion)
            {
                edge.Fn = std::move(migration);
                return true;
            }
        }
        edges.push_back(MigrationEdge{toVersion, std::move(migration)});
        std::sort(edges.begin(), edges.end(),
                  [](const MigrationEdge& a, const MigrationEdge& b) { return a.ToVersion < b.ToVersion; });
        return true;
    }

    /// True when `fromVersion == targetVersion` or a registered forward migration path exists.
    bool CanMigrate(std::uint32_t fromVersion, std::uint32_t targetVersion) const
    {
        if (fromVersion == targetVersion)
            return true;
        if (fromVersion > targetVersion)
            return false;
        return !FindMigrationPath(fromVersion, targetVersion).empty();
    }

    /// Migrates `slot` forward to `targetVersion` along the registered step-by-step migration chain.
    SaveStatus Migrate(SaveSlotData& slot, std::uint32_t targetVersion) const
    {
        const std::uint32_t startVersion = slot.Metadata.SchemaVersion;
        if (startVersion == targetVersion)
            return SaveStatus::Ok();
        if (startVersion > targetVersion)
            return SaveStatus::Fail(SaveArchiveError::SchemaTooNew, "save schema version is newer than target");

        const std::vector<const MigrationEdge*> path = FindMigrationPath(startVersion, targetVersion);
        if (path.empty())
            return SaveStatus::Fail(SaveArchiveError::MigrationMissing, "no registered schema migration path");

        for (const MigrationEdge* edge : path)
        {
            std::string stepError;
            if (!edge->Fn(slot, stepError))
            {
                if (stepError.empty())
                    stepError = "migration callback failed";
                return SaveStatus::Fail(SaveArchiveError::MigrationFailed, std::move(stepError));
            }
            slot.Metadata.SchemaVersion = edge->ToVersion;
        }
        return SaveStatus::Ok();
    }

    /// Encodes a binary save payload with a versioned header and FNV-1a-64 + CRC32 checksums.
    static SaveArchiveResult<std::vector<std::uint8_t>> EncodeBinary(const SaveSlotMetadata& metadata,
                                                                     std::span<const std::uint8_t> payload)
    {
        return EncodeRaw(metadata, SavePayloadFormat::Binary, payload);
    }

    /// Encodes a JSON save payload as UTF-8 inside the versioned save container.
    static SaveArchiveResult<std::vector<std::uint8_t>> EncodeJson(const SaveSlotMetadata& metadata,
                                                                   const nlohmann::json& payload)
    {
        const std::string text = payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
        return EncodeRaw(metadata, SavePayloadFormat::Json, bytes);
    }

    /// Decodes and integrity-checks only the save slot header and metadata without touching the payload.
    static SaveArchiveResult<SaveSlotMetadata> DecodeMetadata(std::span<const std::uint8_t> bytes)
    {
        using namespace SaveArchiveDetail;
        if (bytes.size() < kFixedPrefixBytes)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(SaveArchiveError::Truncated, "save buffer too small");

        std::uint32_t slotNameLen = 0u;
        std::uint32_t labelLen = 0u;
        std::uint32_t metaJsonLen = 0u;
        const std::span<const std::uint8_t> prefix = bytes.subspan(0u, kFixedPrefixBytes);
        auto parsed = ParseHeaderBytes(prefix, slotNameLen, labelLen, metaJsonLen);
        if (!parsed)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(parsed.Error, std::move(parsed.Message));

        const std::size_t metaSize =
            static_cast<std::size_t>(slotNameLen) + static_cast<std::size_t>(labelLen) + static_cast<std::size_t>(metaJsonLen);
        if (bytes.size() < kFixedPrefixBytes + metaSize + kChecksumTrailerBytes)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(SaveArchiveError::Truncated, "save header truncated");

        const std::span<const std::uint8_t> metaBytes = bytes.subspan(kFixedPrefixBytes, metaSize);
        const std::span<const std::uint8_t> trailerBytes =
            bytes.subspan(kFixedPrefixBytes + metaSize, kChecksumTrailerBytes);
        auto finished = FinishHeaderParse(std::move(parsed.Value), prefix, metaBytes, trailerBytes,
                                          slotNameLen, labelLen, metaJsonLen);
        if (!finished)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(finished.Error, std::move(finished.Message));
        return SaveArchiveResult<SaveSlotMetadata>::Ok(std::move(finished.Value.Metadata));
    }

    /// Decodes, verifies checksums, parses JSON payloads when applicable, and optionally migrates to `targetSchemaVersion`.
    SaveArchiveResult<SaveSlotData> Decode(std::span<const std::uint8_t> bytes,
                                           std::optional<std::uint32_t> targetSchemaVersion = std::nullopt) const
    {
        using namespace SaveArchiveDetail;
        if (bytes.size() < kFixedPrefixBytes)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::Truncated, "save buffer too small");

        std::uint32_t slotNameLen = 0u;
        std::uint32_t labelLen = 0u;
        std::uint32_t metaJsonLen = 0u;
        const std::span<const std::uint8_t> prefix = bytes.subspan(0u, kFixedPrefixBytes);
        auto parsed = ParseHeaderBytes(prefix, slotNameLen, labelLen, metaJsonLen);
        if (!parsed)
            return SaveArchiveResult<SaveSlotData>::Fail(parsed.Error, std::move(parsed.Message));

        const std::size_t metaSize =
            static_cast<std::size_t>(slotNameLen) + static_cast<std::size_t>(labelLen) + static_cast<std::size_t>(metaJsonLen);
        if (bytes.size() < kFixedPrefixBytes + metaSize + kChecksumTrailerBytes)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::Truncated, "save header truncated");

        const std::span<const std::uint8_t> metaBytes = bytes.subspan(kFixedPrefixBytes, metaSize);
        const std::span<const std::uint8_t> trailerBytes =
            bytes.subspan(kFixedPrefixBytes + metaSize, kChecksumTrailerBytes);
        auto finished = FinishHeaderParse(std::move(parsed.Value), prefix, metaBytes, trailerBytes,
                                          slotNameLen, labelLen, metaJsonLen);
        if (!finished)
            return SaveArchiveResult<SaveSlotData>::Fail(finished.Error, std::move(finished.Message));

        const std::size_t payloadOffset = finished.Value.PayloadOffset;
        const std::uint64_t expectedPayloadBytes = finished.Value.Metadata.PayloadSizeBytes;
        if (bytes.size() - payloadOffset < expectedPayloadBytes)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::Truncated, "save payload truncated");
        if (bytes.size() - payloadOffset > expectedPayloadBytes)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::PayloadChecksumMismatch,
                                                         "unexpected trailing bytes in save file");

        const std::span<const std::uint8_t> payload = bytes.subspan(payloadOffset, static_cast<std::size_t>(expectedPayloadBytes));
        return FinalizeDecodedSlot(std::move(finished.Value.Metadata), payload, targetSchemaVersion);
    }

    /// Reads and validates only the save slot metadata header from disk without reading or deserializing the payload.
    static SaveArchiveResult<SaveSlotMetadata> ReadSlotMetadata(const std::filesystem::path& path)
    {
        using namespace SaveArchiveDetail;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || ec)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(SaveArchiveError::NotFound, "save file does not exist");

        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
            return SaveArchiveResult<SaveSlotMetadata>::Fail(SaveArchiveError::IoError, "failed to open save file");

        std::array<std::uint8_t, kFixedPrefixBytes> prefix{};
        if (const SaveStatus status = ReadFileExact(stream, prefix); !status)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(status.Error, status.Message);

        std::uint32_t slotNameLen = 0u;
        std::uint32_t labelLen = 0u;
        std::uint32_t metaJsonLen = 0u;
        auto parsed = ParseHeaderBytes(prefix, slotNameLen, labelLen, metaJsonLen);
        if (!parsed)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(parsed.Error, std::move(parsed.Message));

        const std::size_t metaSize =
            static_cast<std::size_t>(slotNameLen) + static_cast<std::size_t>(labelLen) + static_cast<std::size_t>(metaJsonLen);
        std::vector<std::uint8_t> metaBytes(metaSize);
        if (const SaveStatus status = ReadFileExact(stream, metaBytes); !status)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(status.Error, status.Message);

        std::array<std::uint8_t, kChecksumTrailerBytes> trailer{};
        if (const SaveStatus status = ReadFileExact(stream, trailer); !status)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(status.Error, status.Message);

        auto finished = FinishHeaderParse(std::move(parsed.Value), prefix, metaBytes, trailer,
                                          slotNameLen, labelLen, metaJsonLen);
        if (!finished)
            return SaveArchiveResult<SaveSlotMetadata>::Fail(finished.Error, std::move(finished.Message));

        return SaveArchiveResult<SaveSlotMetadata>::Ok(std::move(finished.Value.Metadata));
    }

    /// Reads a binary or JSON save slot from disk, validates checksums, and optionally runs schema migrations.
    SaveArchiveResult<SaveSlotData> ReadSlot(const std::filesystem::path& path,
                                             std::optional<std::uint32_t> targetSchemaVersion = std::nullopt) const
    {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || ec)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::NotFound, "save file does not exist");

        const auto fileSize = std::filesystem::file_size(path, ec);
        if (ec)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::IoError, "failed to stat save file");

        constexpr std::uint64_t kMaxEnvelopeBytes =
            SaveArchiveDetail::kFixedPrefixBytes +
            SaveArchiveDetail::kMaxMetadataStringBytes * 2u +
            SaveArchiveDetail::kMaxMetadataJsonBytes +
            SaveArchiveDetail::kChecksumTrailerBytes +
            SaveArchiveDetail::kMaxPayloadBytes;
        if (fileSize > kMaxEnvelopeBytes)
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::SizeLimitExceeded, "save file exceeds size limit");

        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
            return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::IoError, "failed to open save file");

        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize));
        if (const SaveStatus status = SaveArchiveDetail::ReadFileExact(stream, bytes); !status)
            return SaveArchiveResult<SaveSlotData>::Fail(status.Error, status.Message);

        return Decode(bytes, targetSchemaVersion);
    }

    /// Reads `path`, falling back to `BackupPath(path)` if the primary save is missing or corrupted.
    SaveArchiveResult<SaveSlotData> ReadSlotWithBackupFallback(
        const std::filesystem::path& path,
        std::optional<std::uint32_t> targetSchemaVersion = std::nullopt,
        bool* outUsedBackup = nullptr) const
    {
        if (outUsedBackup != nullptr)
            *outUsedBackup = false;

        auto primary = ReadSlot(path, targetSchemaVersion);
        if (primary)
            return primary;

        const std::filesystem::path backup = BackupPath(path);
        std::error_code ec;
        if (!std::filesystem::exists(backup, ec) || ec)
            return primary;

        auto fallback = ReadSlot(backup, targetSchemaVersion);
        if (fallback && outUsedBackup != nullptr)
            *outUsedBackup = true;
        return fallback;
    }

    /// Atomically persists a binary save slot via temp-file write, flush, optional `.bak` rotation, and rename.
    SaveStatus WriteSlot(const std::filesystem::path& path,
                         const SaveSlotMetadata& metadata,
                         std::span<const std::uint8_t> binaryPayload,
                         bool rotateBackup = true) const
    {
        auto encoded = EncodeBinary(metadata, binaryPayload);
        if (!encoded)
            return SaveStatus::Fail(encoded.Error, std::move(encoded.Message));
        return WriteEncodedAtomic(path, encoded.Value, rotateBackup);
    }

    /// Atomically persists a JSON save slot via temp-file write, flush, optional `.bak` rotation, and rename.
    SaveStatus WriteJsonSlot(const std::filesystem::path& path,
                             const SaveSlotMetadata& metadata,
                             const nlohmann::json& jsonPayload,
                             bool rotateBackup = true) const
    {
        auto encoded = EncodeJson(metadata, jsonPayload);
        if (!encoded)
            return SaveStatus::Fail(encoded.Error, std::move(encoded.Message));
        return WriteEncodedAtomic(path, encoded.Value, rotateBackup);
    }

  private:
    struct MigrationEdge
    {
        std::uint32_t ToVersion = 0u;
        SaveMigrationFn Fn;
    };

    FlatMap<std::uint32_t, std::vector<MigrationEdge>> m_Migrations;

    static SaveArchiveResult<std::vector<std::uint8_t>> EncodeRaw(const SaveSlotMetadata& metadata,
                                                                  SavePayloadFormat format,
                                                                  std::span<const std::uint8_t> payload)
    {
        using namespace SaveArchiveDetail;
        if (metadata.SlotName.size() > kMaxMetadataStringBytes ||
            metadata.Label.size() > kMaxMetadataStringBytes ||
            metadata.MetadataJson.size() > kMaxMetadataJsonBytes ||
            payload.size() > kMaxPayloadBytes)
        {
            return SaveArchiveResult<std::vector<std::uint8_t>>::Fail(SaveArchiveError::SizeLimitExceeded,
                                                                      "save slot field exceeds size limit");
        }

        const std::uint64_t timestampUnixMs =
            metadata.TimestampUnixMs != 0u ? metadata.TimestampUnixMs : CurrentUnixTimestampMs();
        const std::uint64_t payloadFnv = Hashing::Fnv1a64(payload.data(), payload.size());
        const std::uint32_t payloadCrc = ComputeCrc32(payload);

        std::vector<std::uint8_t> out;
        out.reserve(kFixedPrefixBytes + metadata.SlotName.size() + metadata.Label.size() +
                    metadata.MetadataJson.size() + kChecksumTrailerBytes + payload.size());

        out.insert(out.end(), kMagic.begin(), kMagic.end());
        LittleEndianWriter writer(out);
        writer.Write<std::uint32_t>(kFormatVersion);
        writer.Write<std::uint8_t>(static_cast<std::uint8_t>(format));
        writer.Write<std::uint8_t>(0u);
        writer.Write<std::uint16_t>(0u);
        writer.Write<std::uint32_t>(metadata.SchemaVersion);
        writer.Write<std::uint64_t>(timestampUnixMs);
        writer.Write<std::uint64_t>(metadata.PlayTimeSeconds);
        writer.Write<std::uint32_t>(static_cast<std::uint32_t>(metadata.SlotName.size()));
        writer.Write<std::uint32_t>(static_cast<std::uint32_t>(metadata.Label.size()));
        writer.Write<std::uint32_t>(static_cast<std::uint32_t>(metadata.MetadataJson.size()));
        writer.Write<std::uint64_t>(static_cast<std::uint64_t>(payload.size()));

        out.insert(out.end(), metadata.SlotName.begin(), metadata.SlotName.end());
        out.insert(out.end(), metadata.Label.begin(), metadata.Label.end());
        out.insert(out.end(), metadata.MetadataJson.begin(), metadata.MetadataJson.end());

        const std::uint64_t headerFnv = Hashing::Fnv1a64(out.data(), out.size());
        writer.Write<std::uint64_t>(headerFnv);
        writer.Write<std::uint64_t>(payloadFnv);
        writer.Write<std::uint32_t>(payloadCrc);
        writer.Write<std::uint32_t>(0u);

        out.insert(out.end(), payload.begin(), payload.end());
        return SaveArchiveResult<std::vector<std::uint8_t>>::Ok(std::move(out));
    }

    SaveArchiveResult<SaveSlotData> FinalizeDecodedSlot(SaveSlotMetadata metadata,
                                                        std::span<const std::uint8_t> payload,
                                                        std::optional<std::uint32_t> targetSchemaVersion) const
    {
        if (const SaveStatus checksumStatus = SaveArchiveDetail::ValidatePayloadChecksums(metadata, payload);
            !checksumStatus)
        {
            return SaveArchiveResult<SaveSlotData>::Fail(checksumStatus.Error, checksumStatus.Message);
        }

        SaveSlotData slot;
        slot.Metadata = std::move(metadata);
        if (slot.Metadata.Format == SavePayloadFormat::Binary)
        {
            slot.BinaryPayload.assign(payload.begin(), payload.end());
        }
        else
        {
            const std::string_view jsonText(reinterpret_cast<const char*>(payload.data()), payload.size());
            std::string parseError;
            if (!ParseJson(jsonText, slot.JsonPayload, parseError))
            {
                return SaveArchiveResult<SaveSlotData>::Fail(SaveArchiveError::InvalidPayloadJson,
                                                             std::move(parseError));
            }
        }

        if (targetSchemaVersion.has_value())
        {
            if (const SaveStatus migrateStatus = Migrate(slot, *targetSchemaVersion); !migrateStatus)
                return SaveArchiveResult<SaveSlotData>::Fail(migrateStatus.Error, migrateStatus.Message);
        }
        return SaveArchiveResult<SaveSlotData>::Ok(std::move(slot));
    }

    static SaveStatus WriteEncodedAtomic(const std::filesystem::path& path,
                                         std::span<const std::uint8_t> bytes,
                                         bool rotateBackup)
    {
        using namespace SaveArchiveDetail;
        if (path.empty())
            return SaveStatus::Fail(SaveArchiveError::InvalidArgument, "save path is empty");

        const std::filesystem::path parent = path.parent_path();
        std::error_code ec;
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent, ec);
            if (ec)
                return SaveStatus::Fail(SaveArchiveError::IoError, "failed to create save directory: " + ec.message());
        }

        const std::filesystem::path tempPath = MakeTempPath(path);
        std::string ioError;
        if (!WriteAllBytesDurable(tempPath, bytes, ioError))
        {
            RemoveQuietly(tempPath);
            return SaveStatus::Fail(SaveArchiveError::IoError, std::move(ioError));
        }

        // Rotate existing primary save into `<path>.bak` via a staged copy + atomic rename so neither
        // the primary nor the previous backup is ever left partially written.
        if (rotateBackup && std::filesystem::exists(path, ec) && !ec)
        {
            const std::filesystem::path backup = BackupPath(path);
            const std::filesystem::path backupTemp = MakeTempPath(backup);
            std::filesystem::copy_file(path, backupTemp, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec)
            {
                RemoveQuietly(backupTemp);
                RemoveQuietly(tempPath);
                return SaveStatus::Fail(SaveArchiveError::IoError, "failed to stage save backup: " + ec.message());
            }
            std::filesystem::rename(backupTemp, backup, ec);
            if (ec)
            {
                RemoveQuietly(backupTemp);
                RemoveQuietly(tempPath);
                return SaveStatus::Fail(SaveArchiveError::IoError, "failed to rotate save backup: " + ec.message());
            }
        }

        std::filesystem::rename(tempPath, path, ec);
        if (ec)
        {
            RemoveQuietly(tempPath);
            return SaveStatus::Fail(SaveArchiveError::IoError, "failed to commit save file: " + ec.message());
        }
        return SaveStatus::Ok();
    }

    // BFS over strictly forward edges (toVersion > fromVersion) yielding the shortest upgrade chain.
    std::vector<const MigrationEdge*> FindMigrationPath(std::uint32_t fromVersion, std::uint32_t targetVersion) const
    {
        struct ParentRef
        {
            std::uint32_t PrevVersion = 0u;
            const MigrationEdge* Edge = nullptr;
        };

        std::deque<std::uint32_t> queue;
        FlatMap<std::uint32_t, ParentRef> visited;
        queue.push_back(fromVersion);
        visited.InsertOrAssign(fromVersion, ParentRef{fromVersion, nullptr});

        bool found = false;
        while (!queue.empty())
        {
            const std::uint32_t current = queue.front();
            queue.pop_front();
            const std::vector<MigrationEdge>* edges = m_Migrations.Find(current);
            if (edges == nullptr)
                continue;
            for (const MigrationEdge& edge : *edges)
            {
                if (edge.ToVersion > targetVersion || visited.Contains(edge.ToVersion))
                    continue;
                visited.InsertOrAssign(edge.ToVersion, ParentRef{current, &edge});
                if (edge.ToVersion == targetVersion)
                {
                    found = true;
                    break;
                }
                queue.push_back(edge.ToVersion);
            }
            if (found)
                break;
        }

        if (!found)
            return {};

        std::vector<const MigrationEdge*> path;
        std::uint32_t cursor = targetVersion;
        while (cursor != fromVersion)
        {
            const ParentRef* ref = visited.Find(cursor);
            if (ref == nullptr || ref->Edge == nullptr)
                return {};
            path.push_back(ref->Edge);
            cursor = ref->PrevVersion;
        }
        std::reverse(path.begin(), path.end());
        return path;
    }
};

} // namespace GameEngine::Serialization
