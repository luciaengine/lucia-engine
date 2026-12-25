#include "NativeScripting/ReloadStateSnapshot.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace GameEngine::NativeScripting
{
namespace
{

constexpr uint64 kFnvOffsetBasis64 = 14695981039346656037ull;
constexpr uint64 kFnvPrime64 = 1099511628211ull;

bool IsPowerOfTwo(std::size_t value)
{
    return value != 0 && (value & (value - 1)) == 0;
}

void HashBytes(uint64& hash, const void* data, std::size_t size)
{
    const auto* bytes = static_cast<const uint8*>(data);
    for (std::size_t i = 0; i < size; ++i)
    {
        hash ^= bytes[i];
        hash *= kFnvPrime64;
    }
}

void HashU64(uint64& hash, uint64 value)
{
    HashBytes(hash, &value, sizeof(value));
}

bool IsValidDescriptor(const StateSectionDescriptor& descriptor)
{
    if (descriptor.Name.empty())
    {
        return false;
    }
    if (!IsPowerOfTwo(descriptor.Alignment))
    {
        return false;
    }
    return true;
}

} // namespace

const char* SnapshotResultToString(SnapshotResult result)
{
    switch (result)
    {
    case SnapshotResult::Ok:
        return "Ok";
    case SnapshotResult::InvalidSection:
        return "InvalidSection";
    case SnapshotResult::NullPointer:
        return "NullPointer";
    case SnapshotResult::NoSnapshot:
        return "NoSnapshot";
    case SnapshotResult::SchemaVersionMismatch:
        return "SchemaVersionMismatch";
    case SnapshotResult::SectionCountMismatch:
        return "SectionCountMismatch";
    case SnapshotResult::SizeMismatch:
        return "SizeMismatch";
    case SnapshotResult::AlignmentMismatch:
        return "AlignmentMismatch";
    case SnapshotResult::SectionNameMismatch:
        return "SectionNameMismatch";
    case SnapshotResult::SchemaHashMismatch:
        return "SchemaHashMismatch";
    }
    return "Unknown";
}

StateLayoutFingerprint ReloadStateSnapshot::ComputeFingerprint(uint32 schemaVersion,
                                                               std::span<const StateSectionDescriptor> descriptors)
{
    StateLayoutFingerprint fingerprint;
    fingerprint.SchemaVersion = schemaVersion;
    fingerprint.SectionCount = static_cast<uint32>(descriptors.size());
    fingerprint.MaxAlignment = 1;

    uint64 hash = kFnvOffsetBasis64;
    HashU64(hash, schemaVersion);
    HashU64(hash, static_cast<uint64>(descriptors.size()));

    for (const StateSectionDescriptor& desc : descriptors)
    {
        fingerprint.TotalSize += static_cast<uint64>(desc.Size);
        fingerprint.MaxAlignment = std::max<uint64>(fingerprint.MaxAlignment, static_cast<uint64>(desc.Alignment));

        HashU64(hash, static_cast<uint64>(desc.Name.size()));
        if (!desc.Name.empty())
        {
            HashBytes(hash, desc.Name.data(), desc.Name.size());
        }
        HashU64(hash, desc.Offset);
        HashU64(hash, static_cast<uint64>(desc.Size));
        HashU64(hash, static_cast<uint64>(desc.Alignment));
        HashU64(hash, desc.IsZeroInitialized ? 1ull : 0ull);
    }

    fingerprint.SchemaHash = hash;
    return fingerprint;
}

void ReloadStateSnapshot::ZeroInitializeSections(std::span<const StateRestoreSection> targetSections,
                                                 bool onlyZeroInitialized)
{
    for (const StateRestoreSection& section : targetSections)
    {
        if (onlyZeroInitialized && !section.Descriptor.IsZeroInitialized)
        {
            continue;
        }
        if (section.Data != nullptr && section.Descriptor.Size > 0)
        {
            std::memset(section.Data, 0, section.Descriptor.Size);
        }
    }
}

SnapshotResult ReloadStateSnapshot::Capture(uint32 version,
                                            uint32 schemaVersion,
                                            std::span<const StateCaptureSection> sections)
{
    if (sections.empty())
    {
        return SnapshotResult::InvalidSection;
    }

    Vector<StateSectionDescriptor> descriptors;
    descriptors.reserve(sections.size());
    for (const StateCaptureSection& section : sections)
    {
        if (!IsValidDescriptor(section.Descriptor))
        {
            return SnapshotResult::InvalidSection;
        }
        if (section.Descriptor.Size > 0 && section.Data == nullptr)
        {
            return SnapshotResult::NullPointer;
        }
        descriptors.push_back(section.Descriptor);
    }

    StateSnapshotSlot nextSlot;
    nextSlot.Version = version;
    nextSlot.Fingerprint = ComputeFingerprint(schemaVersion, descriptors);
    nextSlot.Sections.reserve(sections.size());

    for (const StateCaptureSection& section : sections)
    {
        StateSectionCapture capture;
        capture.Descriptor = section.Descriptor;
        if (section.Descriptor.Size > 0)
        {
            capture.Bytes.resize(section.Descriptor.Size);
            std::memcpy(capture.Bytes.data(), section.Data, section.Descriptor.Size);
        }
        nextSlot.Sections.push_back(std::move(capture));
    }
    nextSlot.Valid = true;

    if (m_Primary.Valid)
    {
        m_Rollback = std::move(m_Primary);
    }
    m_Primary = std::move(nextSlot);
    return SnapshotResult::Ok;
}

SnapshotResult ReloadStateSnapshot::ValidateCompatibility(const StateSnapshotSlot& slot,
                                                          uint32 schemaVersion,
                                                          std::span<const StateRestoreSection> targetSections) const
{
    if (!slot.Valid)
    {
        return SnapshotResult::NoSnapshot;
    }
    if (slot.Fingerprint.SchemaVersion != schemaVersion)
    {
        return SnapshotResult::SchemaVersionMismatch;
    }
    if (slot.Sections.size() != targetSections.size())
    {
        return SnapshotResult::SectionCountMismatch;
    }

    Vector<StateSectionDescriptor> targetDescriptors;
    targetDescriptors.reserve(targetSections.size());

    for (std::size_t i = 0; i < targetSections.size(); ++i)
    {
        const StateSectionDescriptor& savedDesc = slot.Sections[i].Descriptor;
        const StateSectionDescriptor& targetDesc = targetSections[i].Descriptor;
        if (!IsValidDescriptor(targetDesc))
        {
            return SnapshotResult::InvalidSection;
        }
        if (targetDesc.Size > 0 && targetSections[i].Data == nullptr)
        {
            return SnapshotResult::NullPointer;
        }
        if (savedDesc.Name != targetDesc.Name)
        {
            return SnapshotResult::SectionNameMismatch;
        }
        if (savedDesc.Size != targetDesc.Size)
        {
            return SnapshotResult::SizeMismatch;
        }
        if (savedDesc.Alignment != targetDesc.Alignment)
        {
            return SnapshotResult::AlignmentMismatch;
        }
        targetDescriptors.push_back(targetDesc);
    }

    const StateLayoutFingerprint targetFingerprint = ComputeFingerprint(schemaVersion, targetDescriptors);
    if (targetFingerprint.SchemaHash != slot.Fingerprint.SchemaHash)
    {
        return SnapshotResult::SchemaHashMismatch;
    }
    return SnapshotResult::Ok;
}

SnapshotResult ReloadStateSnapshot::RestoreSlot(const StateSnapshotSlot& slot,
                                                uint32 schemaVersion,
                                                std::span<const StateRestoreSection> targetSections)
{
    ReloadStateSnapshot validator;
    const SnapshotResult status = validator.ValidateCompatibility(slot, schemaVersion, targetSections);
    if (status != SnapshotResult::Ok)
    {
        return status;
    }

    for (std::size_t i = 0; i < targetSections.size(); ++i)
    {
        const Vector<uint8>& bytes = slot.Sections[i].Bytes;
        if (!bytes.empty())
        {
            std::memcpy(targetSections[i].Data, bytes.data(), bytes.size());
        }
    }
    return SnapshotResult::Ok;
}

SnapshotResult ReloadStateSnapshot::RestorePrimary(uint32 schemaVersion,
                                                   std::span<const StateRestoreSection> targetSections) const
{
    return RestoreSlot(m_Primary, schemaVersion, targetSections);
}

SnapshotResult ReloadStateSnapshot::RestoreRollback(uint32 schemaVersion,
                                                    std::span<const StateRestoreSection> targetSections) const
{
    return RestoreSlot(m_Rollback, schemaVersion, targetSections);
}

bool ReloadStateSnapshot::CommitPrimaryToRollback()
{
    if (!m_Primary.Valid)
    {
        return false;
    }
    m_Rollback = m_Primary;
    return true;
}

void ReloadStateSnapshot::SwapSlots()
{
    std::swap(m_Primary, m_Rollback);
}

void ReloadStateSnapshot::Clear()
{
    m_Primary = {};
    m_Rollback = {};
}

void ReloadStateSnapshot::ClearRollback()
{
    m_Rollback = {};
}

} // namespace GameEngine::NativeScripting
