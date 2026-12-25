#pragma once

#include "Types/Types.h"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::NativeScripting
{

/// Describes one mutable static or zero-initialized state section (`.data`/`.bss` abstraction).
struct StateSectionDescriptor
{
    String Name;
    uint64 Offset = 0;
    std::size_t Size = 0;
    std::size_t Alignment = 1;
    bool IsZeroInitialized = false;
};

/// Non-owning view used when capturing live bytes from a loaded plugin's sections.
struct StateCaptureSection
{
    StateSectionDescriptor Descriptor;
    const void* Data = nullptr;
};

/// Non-owning view used when restoring saved bytes into a newly loaded plugin's sections.
struct StateRestoreSection
{
    StateSectionDescriptor Descriptor;
    void* Data = nullptr;
};

/// Deterministic layout fingerprint validated before restoring a captured snapshot.
struct StateLayoutFingerprint
{
    uint64 TotalSize = 0;
    uint64 MaxAlignment = 1;
    uint64 SchemaHash = 0;
    uint32 SectionCount = 0;
    uint32 SchemaVersion = 1;

    bool operator==(const StateLayoutFingerprint&) const = default;
};

/// Owned byte slice captured for one state section.
struct StateSectionCapture
{
    StateSectionDescriptor Descriptor;
    Vector<uint8> Bytes;
};

/// Complete snapshot slot holding layout metadata and captured section byte slices.
struct StateSnapshotSlot
{
    StateLayoutFingerprint Fingerprint{};
    uint32 Version = 0;
    Vector<StateSectionCapture> Sections;
    bool Valid = false;
};

/// Status codes returned by snapshot capture, validation, and restore operations.
enum class SnapshotResult : uint8
{
    Ok = 0,
    InvalidSection,
    NullPointer,
    NoSnapshot,
    SchemaVersionMismatch,
    SectionCountMismatch,
    SizeMismatch,
    AlignmentMismatch,
    SectionNameMismatch,
    SchemaHashMismatch
};

/// Converts a `SnapshotResult` value to a concise diagnostic string.
const char* SnapshotResultToString(SnapshotResult result);

/// Preserves plugin state across hot reloads using raw `.data`/`.bss` section byte slices,
/// layout fingerprint validation, and a secondary rollback snapshot slot.
class ReloadStateSnapshot
{
public:
    /// Computes the deterministic FNV-1a layout fingerprint over a section list and schema version.
    static StateLayoutFingerprint ComputeFingerprint(uint32 schemaVersion,
                                                     std::span<const StateSectionDescriptor> descriptors);

    /// Zero-initializes all target sections marked with `IsZeroInitialized` (or every section when
    /// `onlyZeroInitialized` is false).
    static void ZeroInitializeSections(std::span<const StateRestoreSection> targetSections,
                                       bool onlyZeroInitialized = true);

    /// Captures all section byte slices into the primary slot. If a valid primary snapshot already
    /// exists, it is promoted into the secondary rollback slot before replacement.
    SnapshotResult Capture(uint32 version,
                           uint32 schemaVersion,
                           std::span<const StateCaptureSection> sections);

    /// Validates that `slot` is compatible with `schemaVersion` and `targetSections`.
    SnapshotResult ValidateCompatibility(const StateSnapshotSlot& slot,
                                         uint32 schemaVersion,
                                         std::span<const StateRestoreSection> targetSections) const;

    /// Validates compatibility and restores the primary snapshot into `targetSections`.
    SnapshotResult RestorePrimary(uint32 schemaVersion,
                                  std::span<const StateRestoreSection> targetSections) const;

    /// Validates compatibility and restores the secondary rollback snapshot into `targetSections`.
    SnapshotResult RestoreRollback(uint32 schemaVersion,
                                   std::span<const StateRestoreSection> targetSections) const;

    /// Promotes a copy of the primary snapshot into the secondary rollback slot.
    bool CommitPrimaryToRollback();

    /// Swaps the primary and secondary rollback snapshot slots.
    void SwapSlots();

    void Clear();
    void ClearRollback();

    bool HasPrimary() const { return m_Primary.Valid; }
    bool HasRollback() const { return m_Rollback.Valid; }
    const StateSnapshotSlot& Primary() const { return m_Primary; }
    const StateSnapshotSlot& Rollback() const { return m_Rollback; }

private:
    static SnapshotResult RestoreSlot(const StateSnapshotSlot& slot,
                                      uint32 schemaVersion,
                                      std::span<const StateRestoreSection> targetSections);

    StateSnapshotSlot m_Primary;
    StateSnapshotSlot m_Rollback;
};

} // namespace GameEngine::NativeScripting
