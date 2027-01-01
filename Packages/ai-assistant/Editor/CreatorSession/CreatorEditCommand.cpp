#include "CreatorEditCommand.h"

namespace GameEngine::CreatorSession
{

std::string_view ToString(ApplyPolicy policy)
{
    switch (policy)
    {
    case ApplyPolicy::ImmediateLive:      return "immediate_live";
    case ApplyPolicy::DeferUntilNextPlay: return "defer_until_next_play";
    case ApplyPolicy::ReloadRuntime:      return "reload_runtime";
    case ApplyPolicy::RebuildRequired:    return "rebuild_required";
    }
    return "immediate_live";
}

bool ParseApplyPolicy(std::string_view text, ApplyPolicy& outPolicy)
{
    if (text == "immediate_live" || text == "ImmediateLive")
    {
        outPolicy = ApplyPolicy::ImmediateLive;
        return true;
    }
    if (text == "defer_until_next_play" || text == "DeferUntilNextPlay")
    {
        outPolicy = ApplyPolicy::DeferUntilNextPlay;
        return true;
    }
    if (text == "reload_runtime" || text == "ReloadRuntime")
    {
        outPolicy = ApplyPolicy::ReloadRuntime;
        return true;
    }
    if (text == "rebuild_required" || text == "RebuildRequired")
    {
        outPolicy = ApplyPolicy::RebuildRequired;
        return true;
    }
    return false;
}

std::string_view ToString(ImpactScope scope)
{
    switch (scope)
    {
    case ImpactScope::VisualTuning: return "visual_tuning";
    case ImpactScope::GameplayFeel: return "gameplay_feel";
    case ImpactScope::Layout:       return "layout";
    case ImpactScope::AssetSlot:    return "asset_slot";
    case ImpactScope::ScriptLogic:  return "script_logic";
    case ImpactScope::OpaqueCode:   return "opaque_code";
    }
    return "visual_tuning";
}

bool ParseImpactScope(std::string_view text, ImpactScope& outScope)
{
    if (text == "visual_tuning" || text == "VisualTuning")
    {
        outScope = ImpactScope::VisualTuning;
        return true;
    }
    if (text == "gameplay_feel" || text == "GameplayFeel")
    {
        outScope = ImpactScope::GameplayFeel;
        return true;
    }
    if (text == "layout" || text == "Layout")
    {
        outScope = ImpactScope::Layout;
        return true;
    }
    if (text == "asset_slot" || text == "AssetSlot")
    {
        outScope = ImpactScope::AssetSlot;
        return true;
    }
    if (text == "script_logic" || text == "ScriptLogic")
    {
        outScope = ImpactScope::ScriptLogic;
        return true;
    }
    if (text == "opaque_code" || text == "OpaqueCode")
    {
        outScope = ImpactScope::OpaqueCode;
        return true;
    }
    return false;
}

bool ValidateEditCommand(const EditCommand& cmd, std::string& outError)
{
    if (cmd.OperationId.empty())
    {
        outError = "EditCommand requires a non-empty operationId.";
        return false;
    }
    if (cmd.TargetEntityId.empty())
    {
        outError = "EditCommand requires a non-empty targetEntityId.";
        return false;
    }
    if (cmd.ComponentName.empty())
    {
        outError = "EditCommand requires a non-empty componentName.";
        return false;
    }
    if (!cmd.TypedPatch.is_object() || cmd.TypedPatch.empty())
    {
        outError = "EditCommand requires a non-empty JSON object typedPatch.";
        return false;
    }
    outError.clear();
    return true;
}

bool DoEditPatchesOverlap(const EditCommand& a, const EditCommand& b)
{
    if (a.Scope == ImpactScope::OpaqueCode || b.Scope == ImpactScope::OpaqueCode)
        return true;
    if (a.TargetEntityId != b.TargetEntityId || a.ComponentName != b.ComponentName)
        return false;
    if (!a.TypedPatch.is_object() || !b.TypedPatch.is_object())
        return true;
    for (auto it = a.TypedPatch.begin(); it != a.TypedPatch.end(); ++it)
    {
        if (b.TypedPatch.contains(it.key()))
            return true;
    }
    return false;
}

bool CanCoalesceEditCommands(const EditCommand& previous, const EditCommand& next)
{
    if (previous.GestureId.empty() || next.GestureId.empty())
        return false;
    return previous.GestureId == next.GestureId
        && previous.TargetEntityId == next.TargetEntityId
        && previous.ComponentName == next.ComponentName
        && previous.Policy == next.Policy
        && previous.Scope == next.Scope;
}

void CoalesceEditCommand(EditCommand& previous, const EditCommand& next)
{
    // Preserve the earliest known inverse value for every key touched during this gesture.
    if (next.InversePatch.is_object())
    {
        if (!previous.InversePatch.is_object())
            previous.InversePatch = nlohmann::json::object();
        for (auto it = next.InversePatch.begin(); it != next.InversePatch.end(); ++it)
        {
            if (!previous.InversePatch.contains(it.key()))
                previous.InversePatch[it.key()] = it.value();
        }
    }
    if (next.TypedPatch.is_object())
    {
        if (!previous.TypedPatch.is_object())
            previous.TypedPatch = nlohmann::json::object();
        for (auto it = next.TypedPatch.begin(); it != next.TypedPatch.end(); ++it)
            previous.TypedPatch[it.key()] = it.value();
    }
    previous.OperationId = next.OperationId;
    if (!next.Label.empty())
        previous.Label = next.Label;
}

nlohmann::json ToJson(const EditCommand& cmd)
{
    return nlohmann::json{
        {"operationId", cmd.OperationId},
        {"projectSessionEpoch", cmd.ProjectSessionEpoch},
        {"expectedDocumentRevision", cmd.ExpectedDocumentRevision},
        {"gestureId", cmd.GestureId},
        {"targetEntityId", cmd.TargetEntityId},
        {"componentName", cmd.ComponentName},
        {"typedPatch", cmd.TypedPatch},
        {"inversePatch", cmd.InversePatch},
        {"applyPolicy", std::string(ToString(cmd.Policy))},
        {"impactScope", std::string(ToString(cmd.Scope))},
        {"source", cmd.Source},
        {"label", cmd.Label},
    };
}

bool FromJson(const nlohmann::json& json, EditCommand& outCmd, std::string& outError)
{
    if (!json.is_object())
    {
        outError = "EditCommand JSON must be an object.";
        return false;
    }

    for (const char* key : {"operationId", "gestureId", "targetEntityId", "componentName", "source", "label"})
    {
        if (json.contains(key) && !json.at(key).is_string())
        {
            outError = std::string(key) + " must be a string.";
            return false;
        }
    }
    for (const char* key : {"projectSessionEpoch", "expectedDocumentRevision"})
    {
        if (json.contains(key) && (!json.at(key).is_number_integer() ||
            (!json.at(key).is_number_unsigned() && json.at(key).get<int64_t>() < 0)))
        {
            outError = std::string(key) + " must be a nonnegative integer.";
            return false;
        }
    }
    EditCommand cmd;
    cmd.OperationId = json.value("operationId", std::string{});
    cmd.ProjectSessionEpoch = json.value("projectSessionEpoch", uint64_t{0});
    cmd.ExpectedDocumentRevision = json.value("expectedDocumentRevision", uint64_t{0});
    cmd.GestureId = json.value("gestureId", std::string{});
    cmd.TargetEntityId = json.value("targetEntityId", std::string{});
    cmd.ComponentName = json.value("componentName", std::string{});
    if (json.contains("typedPatch"))
        cmd.TypedPatch = json.at("typedPatch");
    if (json.contains("inversePatch") && json.at("inversePatch").is_object())
        cmd.InversePatch = json.at("inversePatch");

    if (json.contains("applyPolicy"))
    {
        if (!json.at("applyPolicy").is_string()
            || !ParseApplyPolicy(json.at("applyPolicy").get<std::string>(), cmd.Policy))
        {
            outError = "Invalid applyPolicy value in EditCommand.";
            return false;
        }
    }
    if (json.contains("impactScope"))
    {
        if (!json.at("impactScope").is_string()
            || !ParseImpactScope(json.at("impactScope").get<std::string>(), cmd.Scope))
        {
            outError = "Invalid impactScope value in EditCommand.";
            return false;
        }
    }

    cmd.Source = json.value("source", std::string{});
    cmd.Label = json.value("label", std::string{});

    if (!ValidateEditCommand(cmd, outError))
        return false;

    outCmd = std::move(cmd);
    return true;
}

} // namespace GameEngine::CreatorSession
