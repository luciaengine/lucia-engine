#include "CompilationReceipt.h"

#include <cstdio>
#include <fstream>
#include <system_error>

namespace GameEngine::CreatorSession
{
namespace
{

std::string StableDigestHex(std::string_view input)
{
    // Dual-lane 64-bit FNV-1a producing a deterministic 32-hex-char digest with no external deps.
    uint64_t h1 = 14695981039346656037ull;
    uint64_t h2 = 1099511628211ull ^ 0x9e3779b97f4a7c15ull;
    for (unsigned char c : input)
    {
        h1 ^= c;
        h1 *= 1099511628211ull;
        h2 ^= static_cast<uint64_t>(c) + 0x517cc1b727220a95ull + (h2 << 6) + (h2 >> 2);
        h2 *= 1099511628211ull;
    }
    char buf[33];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  static_cast<unsigned long long>(h1),
                  static_cast<unsigned long long>(h2));
    return std::string(buf);
}

nlohmann::json IdentityToJson(const CompilationInputIdentity& id)
{
    return nlohmann::json{
        {"documentHash", id.DocumentHash},
        {"codeHash", id.CodeHash},
        {"runtimePackVersion", id.RuntimePackVersion},
        {"assetSetHash", id.AssetSetHash},
        {"compilerVersion", id.CompilerVersion},
        {"toolchainOptionsHash", id.ToolchainOptionsHash},
    };
}

CompilationInputIdentity IdentityFromJson(const nlohmann::json& j)
{
    CompilationInputIdentity id;
    id.DocumentHash = j.value("documentHash", std::string{});
    id.CodeHash = j.value("codeHash", std::string{});
    id.RuntimePackVersion = j.value("runtimePackVersion", std::string{});
    id.AssetSetHash = j.value("assetSetHash", std::string{});
    id.CompilerVersion = j.value("compilerVersion", std::string{});
    id.ToolchainOptionsHash = j.value("toolchainOptionsHash", std::string{});
    return id;
}

nlohmann::json EvidenceToJson(const VerificationEvidence& ev)
{
    return nlohmann::json{
        {"tier", std::string(ToString(ev.Tier))},
        {"passed", ev.Passed},
        {"reportPath", ev.ReportPath},
        {"verifiedForDocumentRevision", ev.VerifiedForDocumentRevision},
        {"verifiedForFullIdentityKey", ev.VerifiedForFullIdentityKey},
    };
}

bool EvidenceFromJson(const nlohmann::json& j, VerificationEvidence& out)
{
    if (!j.is_object())
        return false;
    VerificationEvidence ev;
    if (j.contains("tier") && j.at("tier").is_string())
        ParseVerificationTier(j.at("tier").get<std::string>(), ev.Tier);
    ev.Passed = j.value("passed", false);
    ev.ReportPath = j.value("reportPath", std::string{});
    ev.VerifiedForDocumentRevision = j.value("verifiedForDocumentRevision", uint64_t{0});
    ev.VerifiedForFullIdentityKey = j.value("verifiedForFullIdentityKey", std::string{});
    if (ev.VerifiedForFullIdentityKey.empty())
        return false;
    out = std::move(ev);
    return true;
}

nlohmann::json ReceiptToJson(const CompilationReceipt& r)
{
    nlohmann::json out{
        {"receiptId", r.ReceiptId},
        {"input", IdentityToJson(r.Input)},
        {"compiledCodeArtifactDigest", r.CompiledCodeArtifactDigest},
        {"bundledArtifactDigest", r.BundledArtifactDigest},
        {"reusedCompiledCode", r.ReusedCompiledCode},
        {"requiredVerification", std::string(ToString(r.RequiredVerification))},
    };
    if (r.Evidence.has_value())
        out["evidence"] = EvidenceToJson(*r.Evidence);
    else
        out["evidence"] = nullptr;
    return out;
}

bool ReceiptFromJson(const nlohmann::json& j, CompilationReceipt& out)
{
    if (!j.is_object() || !j.contains("input") || !j.at("input").is_object())
        return false;
    CompilationReceipt r;
    r.ReceiptId = j.value("receiptId", std::string{});
    if (r.ReceiptId.empty())
        return false;
    r.Input = IdentityFromJson(j.at("input"));
    r.CompiledCodeArtifactDigest = j.value("compiledCodeArtifactDigest", std::string{});
    r.BundledArtifactDigest = j.value("bundledArtifactDigest", std::string{});
    r.ReusedCompiledCode = j.value("reusedCompiledCode", false);
    if (j.contains("requiredVerification") && j.at("requiredVerification").is_string())
        ParseVerificationTier(j.at("requiredVerification").get<std::string>(), r.RequiredVerification);
    if (j.contains("evidence") && j.at("evidence").is_object())
    {
        VerificationEvidence ev;
        if (!EvidenceFromJson(j.at("evidence"), ev))
            return false;
        r.Evidence = std::move(ev);
    }
    out = std::move(r);
    return true;
}

} // namespace

std::string CompilationInputIdentity::CodeIdentityKey() const
{
    return StableDigestHex(
        CodeHash + "|" + RuntimePackVersion + "|" + CompilerVersion + "|" + ToolchainOptionsHash);
}

std::string CompilationInputIdentity::FullIdentityKey() const
{
    return StableDigestHex(
        DocumentHash + "|" + CodeHash + "|" + RuntimePackVersion + "|"
        + AssetSetHash + "|" + CompilerVersion + "|" + ToolchainOptionsHash);
}

std::string_view ToString(VerificationTier tier)
{
    switch (tier)
    {
    case VerificationTier::None:             return "none";
    case VerificationTier::SmokeOnly:        return "smoke_only";
    case VerificationTier::TargetedPlaytest: return "targeted_playtest";
    case VerificationTier::FullSuite:        return "full_suite";
    }
    return "full_suite";
}

bool ParseVerificationTier(std::string_view text, VerificationTier& outTier)
{
    if (text == "none" || text == "None")
    {
        outTier = VerificationTier::None;
        return true;
    }
    if (text == "smoke_only" || text == "SmokeOnly")
    {
        outTier = VerificationTier::SmokeOnly;
        return true;
    }
    if (text == "targeted_playtest" || text == "TargetedPlaytest")
    {
        outTier = VerificationTier::TargetedPlaytest;
        return true;
    }
    if (text == "full_suite" || text == "FullSuite")
    {
        outTier = VerificationTier::FullSuite;
        return true;
    }
    return false;
}

VerificationTier RequiredVerificationForScopes(std::span<const ImpactScope> scopes)
{
    if (scopes.empty())
        return VerificationTier::FullSuite; // Fail-closed on unknown impact.

    VerificationTier tier = VerificationTier::SmokeOnly;
    for (ImpactScope scope : scopes)
    {
        switch (scope)
        {
        case ImpactScope::VisualTuning:
            break;
        case ImpactScope::GameplayFeel:
        case ImpactScope::Layout:
        case ImpactScope::AssetSlot:
            if (static_cast<int>(tier) < static_cast<int>(VerificationTier::TargetedPlaytest))
                tier = VerificationTier::TargetedPlaytest;
            break;
        case ImpactScope::ScriptLogic:
        case ImpactScope::OpaqueCode:
            return VerificationTier::FullSuite;
        }
    }
    return tier;
}

CompilationReceipt CompilationReceiptStore::PlanBuild(const CompilationInputIdentity& input,
                                                      std::span<const ImpactScope> changedScopes,
                                                      std::string newCompiledCodeDigest)
{
    const std::string fullKey = input.FullIdentityKey();
    const std::string codeKey = input.CodeIdentityKey();

    // 1. Exact full identity hit -> preserve matching receipt and its valid evidence.
    for (auto it = m_Receipts.rbegin(); it != m_Receipts.rend(); ++it)
    {
        if (it->Input.FullIdentityKey() == fullKey)
            return *it;
    }

    // 2. Code identity hit -> reuse compiled code artifact, NEVER relabel stale evidence.
    for (auto it = m_Receipts.rbegin(); it != m_Receipts.rend(); ++it)
    {
        if (it->Input.CodeIdentityKey() == codeKey)
        {
            CompilationReceipt reused;
            reused.ReceiptId = "rcpt-" + std::to_string(m_NextReceiptSeq++);
            reused.Input = input;
            reused.CompiledCodeArtifactDigest = it->CompiledCodeArtifactDigest;
            reused.BundledArtifactDigest = StableDigestHex(reused.CompiledCodeArtifactDigest + "|" + fullKey);
            reused.ReusedCompiledCode = true;
            reused.RequiredVerification = RequiredVerificationForScopes(changedScopes);
            reused.Evidence = std::nullopt;
            m_Receipts.push_back(reused);
            return reused;
        }
    }

    // 3. Full miss -> fresh compilation and FullSuite verification.
    CompilationReceipt fresh;
    fresh.ReceiptId = "rcpt-" + std::to_string(m_NextReceiptSeq++);
    fresh.Input = input;
    fresh.CompiledCodeArtifactDigest = newCompiledCodeDigest.empty()
                                     ? StableDigestHex("code|" + codeKey)
                                     : std::move(newCompiledCodeDigest);
    fresh.BundledArtifactDigest = StableDigestHex(fresh.CompiledCodeArtifactDigest + "|" + fullKey);
    fresh.ReusedCompiledCode = false;
    fresh.RequiredVerification = VerificationTier::FullSuite;
    fresh.Evidence = std::nullopt;
    m_Receipts.push_back(fresh);
    return fresh;
}

bool CompilationReceiptStore::AttachEvidence(std::string_view receiptId,
                                             const VerificationEvidence& evidence,
                                             std::string& outError)
{
    for (CompilationReceipt& receipt : m_Receipts)
    {
        if (receipt.ReceiptId != receiptId)
            continue;
        const std::string expectedKey = receipt.Input.FullIdentityKey();
        if (evidence.VerifiedForFullIdentityKey != expectedKey)
        {
            outError = "Refused verification evidence: identity mismatch (expected "
                     + expectedKey + ", got " + evidence.VerifiedForFullIdentityKey + ").";
            return false;
        }
        receipt.Evidence = evidence;
        outError.clear();
        return true;
    }
    outError = "Unknown compilation receiptId: " + std::string(receiptId);
    return false;
}

const CompilationReceipt* CompilationReceiptStore::FindReceipt(std::string_view receiptId) const
{
    for (const CompilationReceipt& r : m_Receipts)
    {
        if (r.ReceiptId == receiptId)
            return &r;
    }
    return nullptr;
}

nlohmann::json CompilationReceiptStore::ToJson() const
{
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& r : m_Receipts)
        arr.push_back(ReceiptToJson(r));
    return nlohmann::json{
        {"nextReceiptSeq", m_NextReceiptSeq},
        {"receipts", arr},
    };
}

bool CompilationReceiptStore::LoadFromJson(const nlohmann::json& json, std::string& outError)
{
    if (!json.is_object())
    {
        outError = "CompilationReceiptStore JSON must be an object.";
        return false;
    }
    std::vector<CompilationReceipt> loaded;
    if (json.contains("receipts") && json.at("receipts").is_array())
    {
        for (const auto& item : json.at("receipts"))
        {
            CompilationReceipt r;
            if (!ReceiptFromJson(item, r))
            {
                outError = "Invalid CompilationReceipt entry in JSON.";
                return false;
            }
            loaded.push_back(std::move(r));
        }
    }
    m_NextReceiptSeq = json.value("nextReceiptSeq", static_cast<uint64_t>(loaded.size() + 1));
    m_Receipts = std::move(loaded);
    outError.clear();
    return true;
}

bool CompilationReceiptStore::SaveToFile(const std::filesystem::path& path, std::string& outError) const
{
    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty())
        std::filesystem::create_directories(parent, ec);

    std::ofstream out(path);
    if (!out.is_open())
    {
        outError = "Failed to open CompilationReceiptStore path for writing: " + path.string();
        return false;
    }
    out << ToJson().dump(2) << '\n';
    out.flush();
    outError.clear();
    return true;
}

bool CompilationReceiptStore::LoadFromFile(const std::filesystem::path& path, std::string& outError)
{
    std::ifstream in(path);
    if (!in.is_open())
    {
        outError = "Failed to open CompilationReceiptStore path for reading: " + path.string();
        return false;
    }
    const nlohmann::json parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_discarded())
    {
        outError = "Corrupt JSON in CompilationReceiptStore file: " + path.string();
        return false;
    }
    return LoadFromJson(parsed, outError);
}

} // namespace GameEngine::CreatorSession
