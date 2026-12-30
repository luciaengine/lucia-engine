#include "Scene/SceneCheck.h"

#include "Types/FlatSet.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace GameEngine::Scene
{
namespace
{

bool InScope(const SceneCheckEntity& entity, SceneCheckScope scope)
{
    switch (scope)
    {
        case SceneCheckScope::Scene:
            return true;
        case SceneCheckScope::VisibleOnly:
            return entity.Active && entity.Visible;
        case SceneCheckScope::SelectionOnly:
            return entity.Selected;
    }
    return true;
}

bool ApproximatelyEqual(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float32 eps)
{
    return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps && std::fabs(a.z - b.z) <= eps;
}

float32 QuatAbsDot(const Mathematics::Quaternion& a, const Mathematics::Quaternion& b)
{
    const auto& qa = a.GetGLM();
    const auto& qb = b.GetGLM();
    return std::fabs(qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z);
}

SceneCheckEntity* FindEntity(std::vector<SceneCheckEntity>& entities, uint64 entityId)
{
    for (auto& e : entities)
    {
        if (e.EntityId == entityId)
            return &e;
    }
    return nullptr;
}

bool IsZeroAxis(float32 v, float32 eps)
{
    return std::fabs(v) <= eps;
}

std::string BuildDuplicateKey(const SceneCheckEntity& entity)
{
    std::ostringstream oss;
    oss << entity.ContentSignature << '|';
    for (size_t i = 0; i < entity.Components.size(); ++i)
    {
        if (i > 0)
            oss << ',';
        oss << entity.Components[i];
    }
    return oss.str();
}

} // namespace

std::vector<SceneCheckFinding> SceneChecker::Run(const std::vector<SceneCheckEntity>& entities,
                                                 const SceneCheckOptions& options)
{
    std::vector<SceneCheckFinding> findings;
    uint64 nextId = 1;

    FlatSet<uint64> existingIds;
    for (const auto& e : entities)
        existingIds.Insert(e.EntityId);

    std::vector<size_t> scopedIndices;
    scopedIndices.reserve(entities.size());
    for (size_t i = 0; i < entities.size(); ++i)
    {
        if (InScope(entities[i], options.Scope))
            scopedIndices.push_back(i);
    }

    for (const size_t idx : scopedIndices)
    {
        const auto& e = entities[idx];

        if (options.CheckReferences)
        {
            for (const auto& ref : e.References)
            {
                if (ref.TargetEntityId == 0)
                {
                    if (ref.Required)
                    {
                        SceneCheckFinding f{};
                        f.FindingId = nextId++;
                        f.Rule = SceneCheckRule::UnsetReference;
                        f.Severity = SceneCheckSeverity::Warning;
                        f.EntityId = e.EntityId;
                        f.EntityName = e.Name;
                        f.ComponentType = ref.ComponentType;
                        f.FieldName = ref.FieldName;
                        f.Message = "Required reference '" + ref.FieldName + "' is unset";
                        f.FixKind = SceneCheckFixKind::None;
                        f.CantFixReason = "Assign a valid target entity manually.";
                        findings.push_back(std::move(f));
                    }
                }
                else if (!ref.TargetExists || !existingIds.Contains(ref.TargetEntityId))
                {
                    SceneCheckFinding f{};
                    f.FindingId = nextId++;
                    f.Rule = SceneCheckRule::DeadReference;
                    f.Severity = SceneCheckSeverity::Error;
                    f.EntityId = e.EntityId;
                    f.EntityName = e.Name;
                    f.ComponentType = ref.ComponentType;
                    f.FieldName = ref.FieldName;
                    f.Message = "Reference '" + ref.FieldName + "' points to a missing entity";
                    f.FixKind = SceneCheckFixKind::ClearReference;
                    findings.push_back(std::move(f));
                }
            }
        }

        if (options.CheckMissingAssets)
        {
            for (const auto& assetPath : e.MissingAssetPaths)
            {
                SceneCheckFinding f{};
                f.FindingId = nextId++;
                f.Rule = SceneCheckRule::MissingAsset;
                f.Severity = SceneCheckSeverity::Error;
                f.EntityId = e.EntityId;
                f.EntityName = e.Name;
                f.FieldName = assetPath;
                f.Message = "Missing asset: " + assetPath;
                f.FixKind = SceneCheckFixKind::None;
                f.CantFixReason = "Restore or relink the missing asset.";
                findings.push_back(std::move(f));
            }
        }

        if (options.CheckFieldRanges)
        {
            for (const auto& field : e.RangeFields)
            {
                if (field.Value < field.MinValue || field.Value > field.MaxValue)
                {
                    SceneCheckFinding f{};
                    f.FindingId = nextId++;
                    f.Rule = SceneCheckRule::FieldOutOfRange;
                    f.Severity = SceneCheckSeverity::Warning;
                    f.EntityId = e.EntityId;
                    f.EntityName = e.Name;
                    f.ComponentType = field.ComponentType;
                    f.FieldName = field.FieldName;
                    f.SuggestedNumber = std::clamp(field.Value, field.MinValue, field.MaxValue);
                    f.Message = "Field '" + field.FieldName + "' is outside allowed range";
                    f.FixKind = SceneCheckFixKind::ClampNumber;
                    findings.push_back(std::move(f));
                }
            }
        }

        if (options.CheckZeroScale && (e.HasRenderable || e.HasCollider || e.HasChildren))
        {
            if (IsZeroAxis(e.Scale.x, options.ZeroScaleEpsilon) ||
                IsZeroAxis(e.Scale.y, options.ZeroScaleEpsilon) ||
                IsZeroAxis(e.Scale.z, options.ZeroScaleEpsilon))
            {
                SceneCheckFinding f{};
                f.FindingId = nextId++;
                f.Rule = SceneCheckRule::ZeroScale;
                f.Severity = SceneCheckSeverity::Warning;
                f.EntityId = e.EntityId;
                f.EntityName = e.Name;
                f.ComponentType = "Transform";
                f.FieldName = "Scale";
                f.Message = "Entity has a zero scale axis on a rendered, colliding, or parent object";
                f.FixKind = SceneCheckFixKind::ResetZeroScaleToOne;
                findings.push_back(std::move(f));
            }
        }

        if (options.CheckEmptyObjects && !e.HasChildren && !e.ReferencedByOther &&
            e.Components.empty() && !e.HasRenderable && !e.HasCollider)
        {
            SceneCheckFinding f{};
            f.FindingId = nextId++;
            f.Rule = SceneCheckRule::EmptyObject;
            f.Severity = SceneCheckSeverity::Info;
            f.EntityId = e.EntityId;
            f.EntityName = e.Name;
            f.Message = "Entity has no components, no children, and no incoming references";
            if (e.InPrefabInstance)
            {
                f.FixKind = SceneCheckFixKind::None;
                f.CantFixReason = "Edit the prefab asset to remove prefab instance objects.";
            }
            else
            {
                f.FixKind = SceneCheckFixKind::DeleteEntity;
            }
            findings.push_back(std::move(f));
        }

        if (options.CheckTilemaps)
        {
            if (e.TilemapUncoveredCells > 0)
            {
                SceneCheckFinding f{};
                f.FindingId = nextId++;
                f.Rule = SceneCheckRule::TilemapCoverage;
                f.Severity = SceneCheckSeverity::Warning;
                f.EntityId = e.EntityId;
                f.EntityName = e.Name;
                f.ComponentType = "TileMap";
                f.Message = "Tilemap has " + std::to_string(e.TilemapUncoveredCells) + " uncovered cells";
                f.FixKind = SceneCheckFixKind::None;
                f.CantFixReason = "Paint missing tile rules or update level bounds.";
                findings.push_back(std::move(f));
            }
            if (e.TilemapMissingColliderCells > 0)
            {
                SceneCheckFinding f{};
                f.FindingId = nextId++;
                f.Rule = SceneCheckRule::TilemapMissingCollider;
                f.Severity = SceneCheckSeverity::Warning;
                f.EntityId = e.EntityId;
                f.EntityName = e.Name;
                f.ComponentType = "TileMap";
                f.Message = "Tilemap has " + std::to_string(e.TilemapMissingColliderCells) +
                            " solid cells missing colliders";
                f.FixKind = SceneCheckFixKind::None;
                f.CantFixReason = "Rebuild tilemap collision shapes.";
                findings.push_back(std::move(f));
            }
        }
    }

    if (options.CheckStackedDuplicates)
    {
        for (size_t i = 0; i < scopedIndices.size(); ++i)
        {
            const auto& later = entities[scopedIndices[i]];
            if (later.Components.empty() && later.ContentSignature.empty())
                continue;

            const std::string laterKey = BuildDuplicateKey(later);
            for (size_t j = 0; j < i; ++j)
            {
                const auto& earlier = entities[scopedIndices[j]];
                if (earlier.HasChildren != later.HasChildren)
                    continue;
                if (BuildDuplicateKey(earlier) != laterKey)
                    continue;
                if (!ApproximatelyEqual(earlier.Position, later.Position, options.DuplicatePositionEpsilon))
                    continue;
                if (QuatAbsDot(earlier.Rotation, later.Rotation) < options.DuplicateRotationDotMin)
                    continue;
                if (!ApproximatelyEqual(earlier.Scale, later.Scale, options.DuplicatePositionEpsilon))
                    continue;

                SceneCheckFinding f{};
                f.FindingId = nextId++;
                f.Rule = SceneCheckRule::StackedDuplicate;
                f.Severity = SceneCheckSeverity::Warning;
                f.EntityId = later.EntityId;
                f.EntityName = later.Name;
                f.Message = "Stacked duplicate of '" + earlier.Name + "'";
                if (later.ReferencedByOther)
                {
                    f.FixKind = SceneCheckFixKind::None;
                    f.CantFixReason = "Another object references this duplicate.";
                }
                else if (later.InPrefabInstance)
                {
                    f.FixKind = SceneCheckFixKind::None;
                    f.CantFixReason = "Duplicate belongs to a prefab instance.";
                }
                else
                {
                    f.FixKind = SceneCheckFixKind::DeleteEntity;
                }
                findings.push_back(std::move(f));
                break;
            }
        }
    }

    return findings;
}

bool SceneChecker::ApplyFix(SceneCheckFinding& finding,
                            std::vector<SceneCheckEntity>& entities,
                            std::vector<SceneCheckEdit>& outEdits)
{
    if (!finding.CanFix())
        return false;

    SceneCheckEntity* entity = FindEntity(entities, finding.EntityId);
    if (!entity)
        return false;

    switch (finding.FixKind)
    {
        case SceneCheckFixKind::ClearReference:
        {
            for (auto& ref : entity->References)
            {
                if (ref.ComponentType == finding.ComponentType && ref.FieldName == finding.FieldName)
                {
                    ref.TargetEntityId = 0;
                    ref.TargetExists = false;
                    SceneCheckEdit edit{};
                    edit.Kind = SceneCheckFixKind::ClearReference;
                    edit.EntityId = entity->EntityId;
                    edit.ComponentType = finding.ComponentType;
                    edit.FieldName = finding.FieldName;
                    outEdits.push_back(std::move(edit));
                    finding.Fixed = true;
                    return true;
                }
            }
            return false;
        }
        case SceneCheckFixKind::ClampNumber:
        {
            for (auto& field : entity->RangeFields)
            {
                if (field.ComponentType == finding.ComponentType && field.FieldName == finding.FieldName)
                {
                    field.Value = finding.SuggestedNumber;
                    SceneCheckEdit edit{};
                    edit.Kind = SceneCheckFixKind::ClampNumber;
                    edit.EntityId = entity->EntityId;
                    edit.ComponentType = finding.ComponentType;
                    edit.FieldName = finding.FieldName;
                    edit.NumericValue = finding.SuggestedNumber;
                    outEdits.push_back(std::move(edit));
                    finding.Fixed = true;
                    return true;
                }
            }
            return false;
        }
        case SceneCheckFixKind::ResetZeroScaleToOne:
        {
            constexpr float32 kEps = 1e-6f;
            if (IsZeroAxis(entity->Scale.x, kEps))
                entity->Scale.x = 1.0f;
            if (IsZeroAxis(entity->Scale.y, kEps))
                entity->Scale.y = 1.0f;
            if (IsZeroAxis(entity->Scale.z, kEps))
                entity->Scale.z = 1.0f;
            SceneCheckEdit edit{};
            edit.Kind = SceneCheckFixKind::ResetZeroScaleToOne;
            edit.EntityId = entity->EntityId;
            edit.ComponentType = "Transform";
            edit.FieldName = "Scale";
            edit.NewScale = entity->Scale;
            outEdits.push_back(std::move(edit));
            finding.Fixed = true;
            return true;
        }
        case SceneCheckFixKind::DeleteEntity:
        {
            if (entity->ReferencedByOther || entity->InPrefabInstance)
                return false;
            const uint64 id = entity->EntityId;
            std::erase_if(entities, [id](const SceneCheckEntity& e) { return e.EntityId == id; });
            SceneCheckEdit edit{};
            edit.Kind = SceneCheckFixKind::DeleteEntity;
            edit.EntityId = id;
            outEdits.push_back(std::move(edit));
            finding.Fixed = true;
            return true;
        }
        case SceneCheckFixKind::None:
            return false;
    }
    return false;
}

size_t SceneChecker::FixAllOfKind(SceneCheckRule rule,
                                  std::vector<SceneCheckFinding>& findings,
                                  std::vector<SceneCheckEntity>& entities,
                                  std::vector<SceneCheckEdit>& outEdits)
{
    size_t count = 0;
    for (auto& f : findings)
    {
        if (f.Rule == rule && ApplyFix(f, entities, outEdits))
            ++count;
    }
    return count;
}

size_t SceneChecker::FixAll(std::vector<SceneCheckFinding>& findings,
                            std::vector<SceneCheckEntity>& entities,
                            std::vector<SceneCheckEdit>& outEdits)
{
    size_t count = 0;
    for (auto& f : findings)
    {
        if (ApplyFix(f, entities, outEdits))
            ++count;
    }
    return count;
}

const char* SceneChecker::RuleName(SceneCheckRule rule)
{
    switch (rule)
    {
        case SceneCheckRule::DeadReference:
            return "dead-reference";
        case SceneCheckRule::UnsetReference:
            return "unset-reference";
        case SceneCheckRule::MissingAsset:
            return "missing-asset";
        case SceneCheckRule::StackedDuplicate:
            return "stacked-duplicate";
        case SceneCheckRule::ZeroScale:
            return "zero-scale";
        case SceneCheckRule::EmptyObject:
            return "empty-object";
        case SceneCheckRule::FieldOutOfRange:
            return "field-out-of-range";
        case SceneCheckRule::TilemapCoverage:
            return "tilemap-coverage";
        case SceneCheckRule::TilemapMissingCollider:
            return "tilemap-missing-collider";
    }
    return "unknown";
}

const char* SceneChecker::SeverityName(SceneCheckSeverity severity)
{
    switch (severity)
    {
        case SceneCheckSeverity::Info:
            return "info";
        case SceneCheckSeverity::Warning:
            return "warning";
        case SceneCheckSeverity::Error:
            return "error";
    }
    return "warning";
}

} // namespace GameEngine::Scene
