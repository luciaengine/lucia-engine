#pragma once

#include "CreatorEditCommand.h"

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::CreatorSession
{

/// Complete input identity tuple for a build/bundle receipt.
/// Pure document or parameter edits keep CodeIdentityKey() identical while
/// changing FullIdentityKey(), allowing safe compiled-code reuse without
/// mislabeling stale verification evidence.
struct CompilationInputIdentity
{
    std::string DocumentHash;
    std::string CodeHash;
    std::string RuntimePackVersion;
    std::string AssetSetHash;
    std::string CompilerVersion;
    std::string ToolchainOptionsHash;

    std::string CodeIdentityKey() const;
    std::string FullIdentityKey() const;
};

enum class VerificationTier : uint8_t
{
    None,
    SmokeOnly,
    TargetedPlaytest,
    FullSuite,
};

struct VerificationEvidence
{
    VerificationTier Tier = VerificationTier::None;
    bool Passed = false;
    std::string ReportPath;
    uint64_t VerifiedForDocumentRevision = 0;
    std::string VerifiedForFullIdentityKey;
};

struct CompilationReceipt
{
    std::string ReceiptId;
    CompilationInputIdentity Input;
    std::string CompiledCodeArtifactDigest;
    std::string BundledArtifactDigest;
    bool ReusedCompiledCode = false;
    VerificationTier RequiredVerification = VerificationTier::SmokeOnly;
    std::optional<VerificationEvidence> Evidence;
};

std::string_view ToString(VerificationTier tier);
bool ParseVerificationTier(std::string_view text, VerificationTier& outTier);

/// Fail-closed verification scope expansion:
///  - VisualTuning -> SmokeOnly
///  - GameplayFeel / Layout / AssetSlot -> TargetedPlaytest
///  - ScriptLogic / OpaqueCode / empty scope list -> FullSuite
VerificationTier RequiredVerificationForScopes(std::span<const ImpactScope> scopes);

/// Registry of compilation receipts supporting safe incremental code reuse and
/// strict evidence identity binding.
class CompilationReceiptStore
{
public:
    /// Plans a build for the given input identity and changed impact scopes:
    ///  - Exact FullIdentityKey hit: returns cached receipt with its matching Evidence.
    ///  - CodeIdentityKey hit: emits a NEW receipt reusing CompiledCodeArtifactDigest,
    ///    computing a fresh BundledArtifactDigest, and explicitly clearing Evidence.
    ///  - Miss: emits a fresh receipt requiring full compilation and FullSuite verification.
    CompilationReceipt PlanBuild(const CompilationInputIdentity& input,
                                 std::span<const ImpactScope> changedScopes,
                                 std::string newCompiledCodeDigest = {});

    /// Attaches verification evidence ONLY if its VerifiedForFullIdentityKey matches
    /// the target receipt's Input.FullIdentityKey().
    bool AttachEvidence(std::string_view receiptId,
                        const VerificationEvidence& evidence,
                        std::string& outError);

    const CompilationReceipt* FindReceipt(std::string_view receiptId) const;
    const std::vector<CompilationReceipt>& Receipts() const { return m_Receipts; }

    nlohmann::json ToJson() const;
    bool LoadFromJson(const nlohmann::json& json, std::string& outError);

    bool SaveToFile(const std::filesystem::path& path, std::string& outError) const;
    bool LoadFromFile(const std::filesystem::path& path, std::string& outError);

private:
    std::vector<CompilationReceipt> m_Receipts;
    uint64_t m_NextReceiptSeq = 1;
};

} // namespace GameEngine::CreatorSession
