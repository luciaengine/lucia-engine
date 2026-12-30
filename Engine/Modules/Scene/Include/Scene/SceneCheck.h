#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine::Scene
{

enum class SceneCheckScope : uint8
{
    Scene = 0,
    VisibleOnly,
    SelectionOnly,
};

enum class SceneCheckSeverity : uint8
{
    Info = 0,
    Warning,
    Error,
};

enum class SceneCheckRule : uint8
{
    DeadReference = 0,
    UnsetReference,
    MissingAsset,
    StackedDuplicate,
    ZeroScale,
    EmptyObject,
    FieldOutOfRange,
    TilemapCoverage,
    TilemapMissingCollider,
};

enum class SceneCheckFixKind : uint8
{
    None = 0,
    ClearReference,
    ClampNumber,
    DeleteEntity,
    ResetZeroScaleToOne,
};

struct SceneCheckReference
{
    std::string ComponentType;
    std::string FieldName;
    uint64 TargetEntityId = 0;
    bool Required = false;
    bool TargetExists = true;
};

struct SceneCheckRangeField
{
    std::string ComponentType;
    std::string FieldName;
    float64 Value = 0.0;
    float64 MinValue = 0.0;
    float64 MaxValue = 1.0;
};

struct SceneCheckEntity
{
    uint64 EntityId = 0;
    std::string Name;
    bool Active = true;
    bool Visible = true;
    bool Selected = false;
    bool InPrefabInstance = false;
    bool HasParent = false;
    bool HasChildren = false;
    bool HasRenderable = false;
    bool HasCollider = false;
    bool ReferencedByOther = false;
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    std::vector<std::string> Components;
    std::string ContentSignature;
    std::vector<SceneCheckReference> References;
    std::vector<std::string> MissingAssetPaths;
    std::vector<SceneCheckRangeField> RangeFields;
    uint32 TilemapUncoveredCells = 0;
    uint32 TilemapMissingColliderCells = 0;
};

struct SceneCheckOptions
{
    SceneCheckScope Scope = SceneCheckScope::Scene;
    bool CheckEmptyObjects = false;
    bool CheckStackedDuplicates = true;
    bool CheckZeroScale = true;
    bool CheckReferences = true;
    bool CheckMissingAssets = true;
    bool CheckFieldRanges = true;
    bool CheckTilemaps = true;
    float32 DuplicatePositionEpsilon = 1e-4f;
    float32 DuplicateRotationDotMin = 0.9999f;
    float32 ZeroScaleEpsilon = 1e-6f;
};

struct SceneCheckFinding
{
    uint64 FindingId = 0;
    SceneCheckRule Rule = SceneCheckRule::DeadReference;
    SceneCheckSeverity Severity = SceneCheckSeverity::Warning;
    uint64 EntityId = 0;
    std::string EntityName;
    std::string ComponentType;
    std::string FieldName;
    std::string Message;
    SceneCheckFixKind FixKind = SceneCheckFixKind::None;
    std::string CantFixReason;
    float64 SuggestedNumber = 0.0;
    bool Fixed = false;

    bool CanFix() const { return FixKind != SceneCheckFixKind::None && !Fixed; }
};

struct SceneCheckEdit
{
    SceneCheckFixKind Kind = SceneCheckFixKind::None;
    uint64 EntityId = 0;
    std::string ComponentType;
    std::string FieldName;
    float64 NumericValue = 0.0;
    Mathematics::Vector3 NewScale{1.0f, 1.0f, 1.0f};
};

/// Evaluates scene authoring rules over a snapshot and produces fixable findings and edit records.
class SceneChecker
{
  public:
    /// Runs enabled checks against `entities` and returns deterministic findings ordered by entity then rule.
    static std::vector<SceneCheckFinding> Run(const std::vector<SceneCheckEntity>& entities,
                                              const SceneCheckOptions& options = {});

    /// Applies the fix for one finding to the snapshot and emits the corresponding undoable edit record.
    static bool ApplyFix(SceneCheckFinding& finding,
                         std::vector<SceneCheckEntity>& entities,
                         std::vector<SceneCheckEdit>& outEdits);

    /// Applies fixes for every fixable finding matching `rule`. Returns the count of fixes applied.
    static size_t FixAllOfKind(SceneCheckRule rule,
                               std::vector<SceneCheckFinding>& findings,
                               std::vector<SceneCheckEntity>& entities,
                               std::vector<SceneCheckEdit>& outEdits);

    /// Applies fixes for every fixable finding in `findings`. Returns the count of fixes applied.
    static size_t FixAll(std::vector<SceneCheckFinding>& findings,
                         std::vector<SceneCheckEntity>& entities,
                         std::vector<SceneCheckEdit>& outEdits);

    static const char* RuleName(SceneCheckRule rule);
    static const char* SeverityName(SceneCheckSeverity severity);
};

} // namespace GameEngine::Scene
