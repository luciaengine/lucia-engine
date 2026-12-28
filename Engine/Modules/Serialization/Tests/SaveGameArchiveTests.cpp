#include "Serialization/SaveGameArchive.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{

using GameEngine::Serialization::ComputeCrc32;
using GameEngine::Serialization::SaveArchiveError;
using GameEngine::Serialization::SaveGameArchive;
using GameEngine::Serialization::SavePayloadFormat;
using GameEngine::Serialization::SaveSlotData;
using GameEngine::Serialization::SaveSlotMetadata;

class ScopedTempDirectory
{
  public:
    explicit ScopedTempDirectory(const std::string& prefix)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Path = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(m_Path);
    }

    ~ScopedTempDirectory()
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Path, ec);
    }

    const std::filesystem::path& Path() const noexcept { return m_Path; }

  private:
    std::filesystem::path m_Path;
};

SaveSlotMetadata MakeMetadata(std::uint32_t schemaVersion, const std::string& slotName, const std::string& label)
{
    SaveSlotMetadata meta;
    meta.SchemaVersion = schemaVersion;
    meta.TimestampUnixMs = 1700000123456ull;
    meta.PlayTimeSeconds = 7200ull;
    meta.SlotName = slotName;
    meta.Label = label;
    meta.MetadataJson = R"({"chapter":3,"region":"Harbor"})";
    return meta;
}

TEST(SaveGameArchiveTests, ComputeCrc32MatchesStandardVector)
{
    constexpr std::string_view kCheckInput = "123456789";
    const std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(kCheckInput.data()), kCheckInput.size());
    EXPECT_EQ(ComputeCrc32(bytes), 0xCBF43926u);
}

TEST(SaveGameArchiveTests, RoundTripsBinaryAndJsonPayloadsWithMetadata)
{
    SaveGameArchive archive;
    const std::vector<std::uint8_t> binaryPayload = {0x10u, 0x20u, 0x30u, 0xFFu, 0x00u, 0x7Au};
    const SaveSlotMetadata binaryMeta = MakeMetadata(2u, "slot_0", "Auto Save");

    const auto encodedBinary = SaveGameArchive::EncodeBinary(binaryMeta, binaryPayload);
    ASSERT_TRUE(encodedBinary) << encodedBinary.Message;
    const auto decodedBinary = archive.Decode(encodedBinary.Value);
    ASSERT_TRUE(decodedBinary) << decodedBinary.Message;
    EXPECT_EQ(decodedBinary.Value.Metadata.Format, SavePayloadFormat::Binary);
    EXPECT_EQ(decodedBinary.Value.Metadata.SchemaVersion, 2u);
    EXPECT_EQ(decodedBinary.Value.Metadata.TimestampUnixMs, binaryMeta.TimestampUnixMs);
    EXPECT_EQ(decodedBinary.Value.Metadata.PlayTimeSeconds, binaryMeta.PlayTimeSeconds);
    EXPECT_EQ(decodedBinary.Value.Metadata.SlotName, "slot_0");
    EXPECT_EQ(decodedBinary.Value.Metadata.Label, "Auto Save");
    EXPECT_EQ(decodedBinary.Value.Metadata.MetadataJson, binaryMeta.MetadataJson);
    EXPECT_EQ(decodedBinary.Value.BinaryPayload, binaryPayload);

    const nlohmann::json jsonPayload = {
        {"health", 87},
        {"inventory", nlohmann::json::array({"compass", "lantern"})},
    };
    const auto encodedJson = SaveGameArchive::EncodeJson(MakeMetadata(3u, "slot_1", "Manual Save"), jsonPayload);
    ASSERT_TRUE(encodedJson) << encodedJson.Message;
    const auto decodedJson = archive.Decode(encodedJson.Value);
    ASSERT_TRUE(decodedJson) << decodedJson.Message;
    EXPECT_EQ(decodedJson.Value.Metadata.Format, SavePayloadFormat::Json);
    EXPECT_EQ(decodedJson.Value.Metadata.SchemaVersion, 3u);
    EXPECT_EQ(decodedJson.Value.JsonPayload, jsonPayload);
}

TEST(SaveGameArchiveTests, RunsStepByStepSchemaMigrationChainAndRejectsNewerSchema)
{
    SaveGameArchive archive;
    std::vector<std::string> executedSteps;

    ASSERT_TRUE(archive.RegisterMigration(1u, 2u, [&executedSteps](SaveSlotData& slot, std::string&) {
        executedSteps.push_back("1->2");
        slot.JsonPayload["maxHealth"] = 100;
        return true;
    }));
    ASSERT_TRUE(archive.RegisterMigration(2u, 3u, [&executedSteps](SaveSlotData& slot, std::string&) {
        executedSteps.push_back("2->3");
        slot.JsonPayload["difficulty"] = "normal";
        slot.JsonPayload["score"] = slot.JsonPayload.value("points", 0) * 10;
        slot.JsonPayload.erase("points");
        return true;
    }));
    ASSERT_FALSE(archive.RegisterMigration(3u, 2u, [](SaveSlotData&, std::string&) { return true; }));
    EXPECT_TRUE(archive.CanMigrate(1u, 3u));
    EXPECT_FALSE(archive.CanMigrate(1u, 4u));
    EXPECT_FALSE(archive.CanMigrate(3u, 1u));

    const nlohmann::json v1Payload = {{"points", 42}};
    const auto encoded = SaveGameArchive::EncodeJson(MakeMetadata(1u, "slot_mig", "Legacy Save"), v1Payload);
    ASSERT_TRUE(encoded);

    const auto migrated = archive.Decode(encoded.Value, 3u);
    ASSERT_TRUE(migrated) << migrated.Message;
    EXPECT_EQ(executedSteps, (std::vector<std::string>{"1->2", "2->3"}));
    EXPECT_EQ(migrated.Value.Metadata.SchemaVersion, 3u);
    EXPECT_EQ(migrated.Value.JsonPayload["maxHealth"], 100);
    EXPECT_EQ(migrated.Value.JsonPayload["difficulty"], "normal");
    EXPECT_EQ(migrated.Value.JsonPayload["score"], 420);
    EXPECT_FALSE(migrated.Value.JsonPayload.contains("points"));

    const auto tooNew = archive.Decode(encoded.Value, 0u);
    EXPECT_FALSE(tooNew);
    EXPECT_EQ(tooNew.Error, SaveArchiveError::SchemaTooNew);

    const auto missingPath = archive.Decode(encoded.Value, 4u);
    EXPECT_FALSE(missingPath);
    EXPECT_EQ(missingPath.Error, SaveArchiveError::MigrationMissing);
}

TEST(SaveGameArchiveTests, DetectsCorruptedMagicHeaderPayloadAndTruncation)
{
    SaveGameArchive archive;
    const std::vector<std::uint8_t> payload(256u, 0x5Au);
    const auto encoded = SaveGameArchive::EncodeBinary(MakeMetadata(1u, "slot_chk", "Integrity Test"), payload);
    ASSERT_TRUE(encoded);

    std::vector<std::uint8_t> badMagic = encoded.Value;
    badMagic[0] ^= 0xFFu;
    const auto magicResult = archive.Decode(badMagic);
    EXPECT_FALSE(magicResult);
    EXPECT_EQ(magicResult.Error, SaveArchiveError::BadMagic);

    std::vector<std::uint8_t> badHeader = encoded.Value;
    badHeader[20] ^= 0x01u; // flips SchemaVersion byte without updating header checksum
    const auto headerResult = archive.Decode(badHeader);
    EXPECT_FALSE(headerResult);
    EXPECT_EQ(headerResult.Error, SaveArchiveError::HeaderChecksumMismatch);

    std::vector<std::uint8_t> badPayload = encoded.Value;
    badPayload.back() ^= 0x80u;
    const auto payloadResult = archive.Decode(badPayload);
    EXPECT_FALSE(payloadResult);
    EXPECT_EQ(payloadResult.Error, SaveArchiveError::PayloadChecksumMismatch);

    // Header metadata decode stays valid even when payload bytes are damaged.
    const auto metaFromDamaged = SaveGameArchive::DecodeMetadata(badPayload);
    ASSERT_TRUE(metaFromDamaged);
    EXPECT_EQ(metaFromDamaged.Value.Label, "Integrity Test");

    std::vector<std::uint8_t> truncated = encoded.Value;
    truncated.resize(truncated.size() - 10u);
    const auto truncResult = archive.Decode(truncated);
    EXPECT_FALSE(truncResult);
    EXPECT_EQ(truncResult.Error, SaveArchiveError::Truncated);
}

TEST(SaveGameArchiveTests, PersistsAtomicallyRotatesBackupsAndRecoversFromCorruption)
{
    ScopedTempDirectory tempDir("ge_save_archive_tests");
    const std::filesystem::path slotPath = tempDir.Path() / "slot0.sav";
    const std::filesystem::path backupPath = SaveGameArchive::BackupPath(slotPath);
    SaveGameArchive archive;

    const auto status1 = archive.WriteJsonSlot(slotPath, MakeMetadata(1u, "slot0", "First Save"), {{"step", 1}});
    ASSERT_TRUE(status1) << status1.Message;
    EXPECT_FALSE(std::filesystem::exists(backupPath));

    const auto status2 = archive.WriteJsonSlot(slotPath, MakeMetadata(1u, "slot0", "Second Save"), {{"step", 2}});
    ASSERT_TRUE(status2) << status2.Message;
    ASSERT_TRUE(std::filesystem::exists(backupPath));

    const auto primaryMeta = SaveGameArchive::ReadSlotMetadata(slotPath);
    const auto backupMeta = SaveGameArchive::ReadSlotMetadata(backupPath);
    ASSERT_TRUE(primaryMeta);
    ASSERT_TRUE(backupMeta);
    EXPECT_EQ(primaryMeta.Value.Label, "Second Save");
    EXPECT_EQ(backupMeta.Value.Label, "First Save");

    // Verify no leftover temp files remain beside the slot file.
    for (const auto& entry : std::filesystem::directory_iterator(tempDir.Path()))
    {
        EXPECT_EQ(entry.path().string().find(".tmp."), std::string::npos) << entry.path();
    }

    // Corrupt a payload byte inside the primary save: ReadSlotMetadata still reads header cleanly,
    // ReadSlot rejects the damaged payload, and ReadSlotWithBackupFallback recovers the `.bak` slot.
    std::fstream corrupt(slotPath, std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(corrupt.is_open());
    corrupt.seekg(-1, std::ios::end);
    char lastByte = 0;
    corrupt.get(lastByte);
    corrupt.seekp(-1, std::ios::end);
    corrupt.put(static_cast<char>(lastByte ^ 0x55));
    corrupt.close();

    const auto damagedHeader = SaveGameArchive::ReadSlotMetadata(slotPath);
    ASSERT_TRUE(damagedHeader);
    EXPECT_EQ(damagedHeader.Value.Label, "Second Save");

    const auto damagedPrimary = archive.ReadSlot(slotPath);
    EXPECT_FALSE(damagedPrimary);
    EXPECT_EQ(damagedPrimary.Error, SaveArchiveError::PayloadChecksumMismatch);

    bool usedBackup = false;
    const auto recovered = archive.ReadSlotWithBackupFallback(slotPath, std::nullopt, &usedBackup);
    ASSERT_TRUE(recovered) << recovered.Message;
    EXPECT_TRUE(usedBackup);
    EXPECT_EQ(recovered.Value.Metadata.Label, "First Save");
    EXPECT_EQ(recovered.Value.JsonPayload["step"], 1);
}

TEST(SaveGameArchiveTests, MigrationFailureAbortsChainAndPreservesErrorMessage)
{
    SaveGameArchive archive;
    ASSERT_TRUE(archive.RegisterMigration(1u, 2u, [](SaveSlotData&, std::string& error) {
        error = "incompatible inventory layout";
        return false;
    }));
    ASSERT_TRUE(archive.RegisterMigration(2u, 3u, [](SaveSlotData&, std::string&) { return true; }));

    const auto encoded = SaveGameArchive::EncodeJson(MakeMetadata(1u, "slot_fail", "Bad Save"), {{"ok", false}});
    ASSERT_TRUE(encoded);
    const auto result = archive.Decode(encoded.Value, 3u);
    EXPECT_FALSE(result);
    EXPECT_EQ(result.Error, SaveArchiveError::MigrationFailed);
    EXPECT_NE(result.Message.find("incompatible inventory layout"), std::string::npos);
}

} // namespace
