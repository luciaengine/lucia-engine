#include "NativeScripting/PdbPathPatcher.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <vector>

namespace GameEngine::NativeScripting
{
namespace
{

constexpr uint16 kDosSignature = 0x5A4Du;          // "MZ"
constexpr uint32 kPeSignature = 0x00004550u;       // "PE\0\0"
constexpr uint16 kOptionalMagicPe32 = 0x010Bu;
constexpr uint16 kOptionalMagicPe32Plus = 0x020Bu;
constexpr uint32 kDebugDirectoryIndex = 6u;
constexpr uint32 kDebugTypeCodeView = 2u;
constexpr std::size_t kCoffHeaderSize = 20u;
constexpr std::size_t kSectionHeaderSize = 40u;
constexpr std::size_t kDebugDirectoryEntrySize = 28u;
constexpr std::size_t kRsdsHeaderSize = 24u; // 4-byte signature + 16-byte GUID + 4-byte Age.

struct SectionHeaderView
{
    uint32 VirtualSize = 0;
    uint32 VirtualAddress = 0;
    uint32 SizeOfRawData = 0;
    uint32 PointerToRawData = 0;
};

struct RsdsRecordLocation
{
    uint32 RecordOffset = 0;
    uint32 PathOffset = 0;
    uint32 SlotBytes = 0; // Includes trailing null terminator.
    uint32 Age = 0;
    std::array<uint8, 16> Guid{};
    String CurrentPath;
};

bool HasRange(std::size_t bufferSize, std::size_t offset, std::size_t length)
{
    return offset <= bufferSize && length <= bufferSize - offset;
}

uint16 ReadU16LE(std::span<const uint8> buffer, std::size_t offset)
{
    return static_cast<uint16>(buffer[offset]) |
           (static_cast<uint16>(buffer[offset + 1]) << 8);
}

uint32 ReadU32LE(std::span<const uint8> buffer, std::size_t offset)
{
    return static_cast<uint32>(buffer[offset]) |
           (static_cast<uint32>(buffer[offset + 1]) << 8) |
           (static_cast<uint32>(buffer[offset + 2]) << 16) |
           (static_cast<uint32>(buffer[offset + 3]) << 24);
}

bool RvaToFileOffset(uint32 rva, const Vector<SectionHeaderView>& sections, uint32& outOffset)
{
    const uint64 rva64 = static_cast<uint64>(rva);
    for (const SectionHeaderView& section : sections)
    {
        const uint64 va = static_cast<uint64>(section.VirtualAddress);
        const uint64 spanSize = std::max<uint64>(section.VirtualSize, section.SizeOfRawData);
        if (rva64 >= va && rva64 - va < spanSize)
        {
            const uint64 delta = rva64 - va;
            if (delta < static_cast<uint64>(section.SizeOfRawData))
            {
                const uint64 fileOffset = static_cast<uint64>(section.PointerToRawData) + delta;
                if (fileOffset <= UINT32_MAX)
                {
                    outOffset = static_cast<uint32>(fileOffset);
                    return true;
                }
            }
        }
    }
    return false;
}

PdbPatchStatus LocateRsdsRecords(std::span<const uint8> buffer, Vector<RsdsRecordLocation>& outRecords)
{
    outRecords.clear();
    if (buffer.size() < 64)
    {
        return PdbPatchStatus::BufferTooSmall;
    }
    if (ReadU16LE(buffer, 0) != kDosSignature)
    {
        return PdbPatchStatus::InvalidDosSignature;
    }

    const uint32 peOffset = ReadU32LE(buffer, 0x3C);
    if (!HasRange(buffer.size(), peOffset, 4 + kCoffHeaderSize))
    {
        return PdbPatchStatus::InvalidPeOffset;
    }
    if (ReadU32LE(buffer, peOffset) != kPeSignature)
    {
        return PdbPatchStatus::InvalidPeSignature;
    }

    const std::size_t coffOffset = static_cast<std::size_t>(peOffset) + 4;
    const uint16 sectionCount = ReadU16LE(buffer, coffOffset + 2);
    const uint16 optionalHeaderSize = ReadU16LE(buffer, coffOffset + 16);
    const std::size_t optionalOffset = coffOffset + kCoffHeaderSize;
    if (optionalHeaderSize < 2 || !HasRange(buffer.size(), optionalOffset, optionalHeaderSize))
    {
        return PdbPatchStatus::BufferTooSmall;
    }

    const uint16 optionalMagic = ReadU16LE(buffer, optionalOffset);
    std::size_t numberOfRvaOffset = 0;
    std::size_t dataDirectoryOffset = 0;
    if (optionalMagic == kOptionalMagicPe32)
    {
        numberOfRvaOffset = 92;
        dataDirectoryOffset = 96;
    }
    else if (optionalMagic == kOptionalMagicPe32Plus)
    {
        numberOfRvaOffset = 108;
        dataDirectoryOffset = 112;
    }
    else
    {
        return PdbPatchStatus::UnsupportedOptionalHeader;
    }

    const std::size_t minOptionalForDebug = dataDirectoryOffset + (kDebugDirectoryIndex + 1) * 8;
    if (optionalHeaderSize < minOptionalForDebug)
    {
        return PdbPatchStatus::MissingDebugDirectory;
    }

    const uint32 rvaCount = ReadU32LE(buffer, optionalOffset + numberOfRvaOffset);
    if (rvaCount <= kDebugDirectoryIndex)
    {
        return PdbPatchStatus::MissingDebugDirectory;
    }

    const std::size_t debugEntryOffset = optionalOffset + dataDirectoryOffset + kDebugDirectoryIndex * 8;
    const uint32 debugDirRva = ReadU32LE(buffer, debugEntryOffset);
    const uint32 debugDirSize = ReadU32LE(buffer, debugEntryOffset + 4);
    if (debugDirRva == 0 || debugDirSize < kDebugDirectoryEntrySize)
    {
        return PdbPatchStatus::MissingDebugDirectory;
    }

    const std::size_t sectionsOffset = optionalOffset + optionalHeaderSize;
    if (!HasRange(buffer.size(), sectionsOffset, static_cast<std::size_t>(sectionCount) * kSectionHeaderSize))
    {
        return PdbPatchStatus::BufferTooSmall;
    }

    Vector<SectionHeaderView> sections;
    sections.reserve(sectionCount);
    for (uint16 i = 0; i < sectionCount; ++i)
    {
        const std::size_t sOff = sectionsOffset + static_cast<std::size_t>(i) * kSectionHeaderSize;
        SectionHeaderView section;
        section.VirtualSize = ReadU32LE(buffer, sOff + 8);
        section.VirtualAddress = ReadU32LE(buffer, sOff + 12);
        section.SizeOfRawData = ReadU32LE(buffer, sOff + 16);
        section.PointerToRawData = ReadU32LE(buffer, sOff + 20);
        sections.push_back(section);
    }

    uint32 debugDirFileOffset = 0;
    if (!RvaToFileOffset(debugDirRva, sections, debugDirFileOffset) ||
        !HasRange(buffer.size(), debugDirFileOffset, debugDirSize))
    {
        return PdbPatchStatus::InvalidDebugDirectory;
    }

    const uint32 entryCount = debugDirSize / static_cast<uint32>(kDebugDirectoryEntrySize);
    for (uint32 i = 0; i < entryCount; ++i)
    {
        const std::size_t eOff = static_cast<std::size_t>(debugDirFileOffset) +
                                 static_cast<std::size_t>(i) * kDebugDirectoryEntrySize;
        const uint32 debugType = ReadU32LE(buffer, eOff + 12);
        if (debugType != kDebugTypeCodeView)
        {
            continue;
        }

        const uint32 dataSize = ReadU32LE(buffer, eOff + 16);
        const uint32 addressOfRawData = ReadU32LE(buffer, eOff + 20);
        uint32 recordOffset = ReadU32LE(buffer, eOff + 24);
        if (recordOffset == 0 && addressOfRawData != 0)
        {
            if (!RvaToFileOffset(addressOfRawData, sections, recordOffset))
            {
                return PdbPatchStatus::InvalidRsdsRecord;
            }
        }

        if (dataSize <= kRsdsHeaderSize || !HasRange(buffer.size(), recordOffset, dataSize))
        {
            return PdbPatchStatus::InvalidRsdsRecord;
        }

        const uint32 cvSignature = ReadU32LE(buffer, recordOffset);
        if (cvSignature != kCodeViewRsdsSignature)
        {
            continue;
        }

        RsdsRecordLocation record;
        record.RecordOffset = recordOffset;
        record.PathOffset = recordOffset + static_cast<uint32>(kRsdsHeaderSize);
        record.SlotBytes = dataSize - static_cast<uint32>(kRsdsHeaderSize);
        record.Age = ReadU32LE(buffer, recordOffset + 20);
        std::memcpy(record.Guid.data(), buffer.data() + recordOffset + 4, record.Guid.size());

        const char* pathBegin = reinterpret_cast<const char*>(buffer.data() + record.PathOffset);
        const void* nullPos = std::memchr(pathBegin, '\0', record.SlotBytes);
        if (nullPos == nullptr)
        {
            return PdbPatchStatus::InvalidRsdsRecord;
        }
        const std::size_t existingLen = static_cast<const char*>(nullPos) - pathBegin;
        record.CurrentPath.assign(pathBegin, existingLen);
        outRecords.push_back(std::move(record));
    }

    if (outRecords.empty())
    {
        return PdbPatchStatus::NoCodeViewRsdsRecord;
    }
    return PdbPatchStatus::Ok;
}

} // namespace

const char* PdbPatchStatusToString(PdbPatchStatus status)
{
    switch (status)
    {
    case PdbPatchStatus::Ok:
        return "Ok";
    case PdbPatchStatus::BufferTooSmall:
        return "BufferTooSmall";
    case PdbPatchStatus::InvalidDosSignature:
        return "InvalidDosSignature";
    case PdbPatchStatus::InvalidPeOffset:
        return "InvalidPeOffset";
    case PdbPatchStatus::InvalidPeSignature:
        return "InvalidPeSignature";
    case PdbPatchStatus::UnsupportedOptionalHeader:
        return "UnsupportedOptionalHeader";
    case PdbPatchStatus::MissingDebugDirectory:
        return "MissingDebugDirectory";
    case PdbPatchStatus::InvalidDebugDirectory:
        return "InvalidDebugDirectory";
    case PdbPatchStatus::NoCodeViewRsdsRecord:
        return "NoCodeViewRsdsRecord";
    case PdbPatchStatus::InvalidRsdsRecord:
        return "InvalidRsdsRecord";
    case PdbPatchStatus::ReplacementPathEmpty:
        return "ReplacementPathEmpty";
    case PdbPatchStatus::ReplacementPathTooLong:
        return "ReplacementPathTooLong";
    case PdbPatchStatus::FileOpenFailed:
        return "FileOpenFailed";
    case PdbPatchStatus::FileWriteFailed:
        return "FileWriteFailed";
    }
    return "Unknown";
}

CodeViewPdbInfo InspectCodeViewPdbInfo(std::span<const uint8> peBuffer)
{
    CodeViewPdbInfo info;
    Vector<RsdsRecordLocation> records;
    const PdbPatchStatus status = LocateRsdsRecords(peBuffer, records);
    info.Status = status;
    if (status != PdbPatchStatus::Ok || records.empty())
    {
        return info;
    }

    const RsdsRecordLocation& first = records.front();
    info.Found = true;
    info.RecordOffset = first.RecordOffset;
    info.PathOffset = first.PathOffset;
    info.SlotCapacity = first.SlotBytes - 1;
    info.Age = first.Age;
    info.Guid = first.Guid;
    info.CurrentPath = first.CurrentPath;
    return info;
}

PdbPatchResult PatchPdbPathInBuffer(std::span<uint8> peBuffer, std::string_view replacementPdbPath)
{
    PdbPatchResult result;
    if (replacementPdbPath.empty())
    {
        result.Status = PdbPatchStatus::ReplacementPathEmpty;
        result.Message = "Replacement PDB path must not be empty.";
        return result;
    }

    Vector<RsdsRecordLocation> records;
    const PdbPatchStatus locateStatus = LocateRsdsRecords(peBuffer, records);
    if (locateStatus != PdbPatchStatus::Ok)
    {
        result.Status = locateStatus;
        result.Message = PdbPatchStatusToString(locateStatus);
        return result;
    }

    // Pre-validate every RSDS slot before mutating any byte so failures stay atomic.
    for (const RsdsRecordLocation& record : records)
    {
        const uint32 capacity = record.SlotBytes - 1;
        if (replacementPdbPath.size() > capacity)
        {
            result.Status = PdbPatchStatus::ReplacementPathTooLong;
            result.PreviousPath = record.CurrentPath;
            result.NewPath = String(replacementPdbPath);
            result.SlotCapacity = capacity;
            result.Message = "Replacement PDB path exceeds existing RSDS slot capacity.";
            return result;
        }
    }

    result.PreviousPath = records.front().CurrentPath;
    result.SlotCapacity = records.front().SlotBytes - 1;
    result.NewPath = String(replacementPdbPath);

    for (const RsdsRecordLocation& record : records)
    {
        uint8* dst = peBuffer.data() + record.PathOffset;
        std::memcpy(dst, replacementPdbPath.data(), replacementPdbPath.size());
        std::memset(dst + replacementPdbPath.size(), 0, record.SlotBytes - replacementPdbPath.size());
        ++result.PatchedRecordCount;
    }

    result.Status = PdbPatchStatus::Ok;
    return result;
}

PdbPatchResult PatchPdbPathInFile(const std::filesystem::path& dllPath, std::string_view replacementPdbPath)
{
    PdbPatchResult result;
    std::ifstream input(dllPath, std::ios::binary | std::ios::ate);
    if (!input.is_open())
    {
        result.Status = PdbPatchStatus::FileOpenFailed;
        result.Message = "Failed to open PE image for reading.";
        return result;
    }

    const std::streamsize fileSize = input.tellg();
    if (fileSize < 0)
    {
        result.Status = PdbPatchStatus::FileOpenFailed;
        result.Message = "Failed to determine PE image size.";
        return result;
    }

    Vector<uint8> buffer(static_cast<std::size_t>(fileSize));
    input.seekg(0, std::ios::beg);
    if (fileSize > 0 && !input.read(reinterpret_cast<char*>(buffer.data()), fileSize))
    {
        result.Status = PdbPatchStatus::FileOpenFailed;
        result.Message = "Failed to read PE image bytes.";
        return result;
    }
    input.close();

    result = PatchPdbPathInBuffer(buffer, replacementPdbPath);
    if (!result.Ok())
    {
        return result;
    }

    static std::atomic<uint64> s_TempCounter{0};
    std::filesystem::path tempPath = dllPath;
    tempPath += ".pdbpatch." + std::to_string(s_TempCounter.fetch_add(1u, std::memory_order_relaxed)) + ".tmp";

    std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);
    if (!output.is_open())
    {
        result.Status = PdbPatchStatus::FileWriteFailed;
        result.Message = "Failed to open temporary PE image for writing.";
        return result;
    }
    if (!buffer.empty() && !output.write(reinterpret_cast<const char*>(buffer.data()),
                                         static_cast<std::streamsize>(buffer.size())))
    {
        output.close();
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        result.Status = PdbPatchStatus::FileWriteFailed;
        result.Message = "Failed to write patched PE image bytes.";
        return result;
    }
    output.close();
    if (!output)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        result.Status = PdbPatchStatus::FileWriteFailed;
        result.Message = "Failed to flush patched PE image bytes.";
        return result;
    }

    std::error_code renameEc;
    std::filesystem::rename(tempPath, dllPath, renameEc);
    if (renameEc)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        result.Status = PdbPatchStatus::FileWriteFailed;
        result.Message = "Failed to atomically replace PE image file.";
        return result;
    }

    return result;
}

} // namespace GameEngine::NativeScripting
