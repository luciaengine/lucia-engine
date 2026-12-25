#pragma once

#include "Types/Types.h"

#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::NativeScripting
{

/// CodeView PDB 7.0 signature ("RSDS" in little-endian byte order).
inline constexpr uint32 kCodeViewRsdsSignature = 0x53445352u;

/// Status returned by PE/CodeView PDB path inspection and patching operations.
enum class PdbPatchStatus : uint8
{
    Ok = 0,
    BufferTooSmall,
    InvalidDosSignature,
    InvalidPeOffset,
    InvalidPeSignature,
    UnsupportedOptionalHeader,
    MissingDebugDirectory,
    InvalidDebugDirectory,
    NoCodeViewRsdsRecord,
    InvalidRsdsRecord,
    ReplacementPathEmpty,
    ReplacementPathTooLong,
    FileOpenFailed,
    FileWriteFailed
};

/// Converts a `PdbPatchStatus` value into a readable diagnostic name.
const char* PdbPatchStatusToString(PdbPatchStatus status);

/// Parsed metadata for the first CodeView `RSDS` record in a PE binary image.
struct CodeViewPdbInfo
{
    bool Found = false;
    PdbPatchStatus Status = PdbPatchStatus::NoCodeViewRsdsRecord;
    uint32 RecordOffset = 0;
    uint32 PathOffset = 0;
    /// Maximum replacement string length in bytes, excluding the trailing null terminator.
    uint32 SlotCapacity = 0;
    uint32 Age = 0;
    std::array<uint8, 16> Guid{};
    String CurrentPath;
};

/// Result returned when patching the embedded CodeView `RSDS` PDB path in place.
struct PdbPatchResult
{
    PdbPatchStatus Status = PdbPatchStatus::Ok;
    uint32 PatchedRecordCount = 0;
    uint32 SlotCapacity = 0;
    String PreviousPath;
    String NewPath;
    String Message;

    bool Ok() const { return Status == PdbPatchStatus::Ok; }
};

/// Inspects a PE32 or PE32+ image buffer and locates the first CodeView `RSDS` debug record.
CodeViewPdbInfo InspectCodeViewPdbInfo(std::span<const uint8> peBuffer);

/// Overwrites all CodeView `RSDS` PDB filename slots in `peBuffer` in place without shifting any
/// file offsets. Validates that every discovered `RSDS` slot has enough space for
/// `replacementPdbPath` plus its null terminator before modifying any byte.
PdbPatchResult PatchPdbPathInBuffer(std::span<uint8> peBuffer, std::string_view replacementPdbPath);

/// Loads `dllPath`, patches its embedded CodeView `RSDS` PDB path in place, and writes it back.
PdbPatchResult PatchPdbPathInFile(const std::filesystem::path& dllPath, std::string_view replacementPdbPath);

} // namespace GameEngine::NativeScripting
