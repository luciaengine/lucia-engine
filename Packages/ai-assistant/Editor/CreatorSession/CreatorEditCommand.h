#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace GameEngine::CreatorSession
{

/// How a committed EditCommand takes effect in the live preview/runtime.
enum class ApplyPolicy : uint8_t
{
    ImmediateLive,
    DeferUntilNextPlay,
    ReloadRuntime,
    RebuildRequired,
};

/// Scope of impact used for conflict detection and verification widening.
enum class ImpactScope : uint8_t
{
    VisualTuning,
    GameplayFeel,
    Layout,
    AssetSlot,
    ScriptLogic,
    OpaqueCode,
};

/// Typed, undoable edit command unifying inspector tweaks, live tuning sliders,
/// asset slot adoption, and agent edits on one fast-path contract.
struct EditCommand
{
    std::string OperationId;
    uint64_t ProjectSessionEpoch = 0;
    uint64_t ExpectedDocumentRevision = 0;
    std::string GestureId;
    std::string TargetEntityId;
    std::string ComponentName;
    nlohmann::json TypedPatch = nlohmann::json::object();
    nlohmann::json InversePatch = nlohmann::json::object();
    ApplyPolicy Policy = ApplyPolicy::ImmediateLive;
    ImpactScope Scope = ImpactScope::VisualTuning;
    std::string Source;
    std::string Label;
};

std::string_view ToString(ApplyPolicy policy);
bool ParseApplyPolicy(std::string_view text, ApplyPolicy& outPolicy);

std::string_view ToString(ImpactScope scope);
bool ParseImpactScope(std::string_view text, ImpactScope& outScope);

/// Validates required fields and patch shape. Returns true when valid.
bool ValidateEditCommand(const EditCommand& cmd, std::string& outError);

/// Returns true if two commands can conflict during optimistic rebase.
/// Either command being OpaqueCode is treated conservatively as overlapping.
bool DoEditPatchesOverlap(const EditCommand& a, const EditCommand& b);

/// Returns true when `next` continues the same interactive gesture (e.g. slider drag)
/// as `previous` and should coalesce into a single undo entry.
bool CanCoalesceEditCommands(const EditCommand& previous, const EditCommand& next);

/// Merges `next` onto `previous`, preserving `previous`'s original inverse values
/// for every touched key so one gesture undoes cleanly in a single step.
void CoalesceEditCommand(EditCommand& previous, const EditCommand& next);

nlohmann::json ToJson(const EditCommand& cmd);
bool FromJson(const nlohmann::json& json, EditCommand& outCmd, std::string& outError);

} // namespace GameEngine::CreatorSession
