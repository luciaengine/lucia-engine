#include "Inspectors/Trail3DInspector.h"

#include "Assets/AssetManager.h"
#include "Components/Rendering/Trail3D.h"
#include "Core/Engine.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentColorRow.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Mathematics/Interpolation.h"
#include "UI/Controls/EnumField.h"

#include <algorithm>

namespace GameEngine
{
namespace
{
constexpr EnumEntry<Components::Trail3DLimitMode> kLimitModes[] = {
    {Components::Trail3DLimitMode::Lifetime, "Lifetime"},
    {Components::Trail3DLimitMode::Length, "Length"},
};

constexpr EnumEntry<Components::Trail3DAlignment> kAlignments[] = {
    {Components::Trail3DAlignment::View, "View (Billboard)"},
    {Components::Trail3DAlignment::TransformY, "Transform Y"},
    {Components::Trail3DAlignment::TransformZ, "Transform Z"},
};

constexpr EnumEntry<Components::Trail3DTextureMode> kTextureModes[] = {
    {Components::Trail3DTextureMode::Stretch, "Stretch"},
    {Components::Trail3DTextureMode::Tile, "Tile"},
};

constexpr EnumEntry<Components::Trail3DBlendMode> kBlendModes[] = {
    {Components::Trail3DBlendMode::Alpha, "Alpha"},
    {Components::Trail3DBlendMode::Additive, "Additive"},
};
} // namespace

void RegisterTrail3DInspector()
{
    using namespace InspectorDrag;
    using Trail = Components::Trail3D;

    InspectorRegistry::Get().RegisterComponentInspector<Trail>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;

            const auto* trail = ctx.World->GetComponent<Trail>(ctx.Entity);
            if (!trail)
                return;

            ECS::World* w = ctx.World;
            const ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
            Editor::UndoRedoService* undo = ctx.Undo;

            AddToggleRow(
                ctx.Parent, "Emitting", trail->Emitting,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Trail>(
                        w, e, n, undo, "Change Trail3D Emitting",
                        [v](Trail& t) { t.Emitting = v; });
                },
                "Record new trail samples while the entity moves; turning off lets existing segments fade cleanly.");

            auto* limitField = InspectorUI::AddEnumRow(
                ctx.Parent, "Limit Mode", kLimitModes, trail->LimitMode,
                "Prune tail segments by time (Lifetime) or by physical arc length (Length).");
            limitField->SetOnValueChanged(
                [w, e, n, undo](Components::Trail3DLimitMode v)
                {
                    CommitComponentWithUndo<Trail>(
                        w, e, n, undo, "Change Trail3D Limit Mode",
                        [v](Trail& t) { t.LimitMode = v; });
                });

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Lifetime", trail->Lifetime, w, e, n, undo, "Change Trail3D Lifetime",
                [](Trail& t, float v) { t.Lifetime = std::clamp(v, 0.01f, 60.0f); },
                0.5f, "Seconds each trail sample persists in Lifetime mode.", {}, 0.01f, 60.0f);

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Max Length", trail->MaxLength, w, e, n, undo, "Change Trail3D Max Length",
                [](Trail& t, float v) { t.MaxLength = std::clamp(v, 0.05f, 1000.0f); },
                5.0f, "Maximum trail arc length in meters in Length mode.", {}, 0.05f, 1000.0f);

            AddComponentIntRowWithDrag<Trail>(
                ctx.Parent, "Max Points", static_cast<int>(trail->MaxPoints), w, e, n, undo,
                "Change Trail3D Max Points",
                [](Trail& t, int v) { t.MaxPoints = static_cast<uint32>(std::clamp(v, 2, 512)); },
                64, "Maximum number of recorded samples kept in the trail buffer (2..512).")->SetRange(2, 512);

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Min Section Length", trail->MinSectionLength, w, e, n, undo,
                "Change Trail3D Min Section Length",
                [](Trail& t, float v) { t.MinSectionLength = std::clamp(v, 0.001f, 50.0f); },
                0.05f, "Minimum distance in meters before locking a new section point.", {}, 0.001f, 50.0f);

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Width", trail->Width, w, e, n, undo, "Change Trail3D Width",
                [](Trail& t, float v) { t.Width = std::clamp(v, 0.001f, 100.0f); },
                0.25f, "Ribbon width in meters at the newest (head) end.", {}, 0.001f, 100.0f);

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "End Width Scale", trail->EndWidthScale, w, e, n, undo,
                "Change Trail3D End Width Scale",
                [](Trail& t, float v) { t.EndWidthScale = std::clamp(v, 0.0f, 2.0f); },
                0.0f, "Width multiplier at the oldest (tail) end; 0 tapers to a tip, 1 stays uniform.", {}, 0.0f, 2.0f);

            auto* alignField = InspectorUI::AddEnumRow(
                ctx.Parent, "Alignment", kAlignments, trail->Alignment,
                "View billboards toward the camera; Transform Y / Z align width to the entity's local axis.");
            alignField->SetOnValueChanged(
                [w, e, n, undo](Components::Trail3DAlignment v)
                {
                    CommitComponentWithUndo<Trail>(
                        w, e, n, undo, "Change Trail3D Alignment",
                        [v](Trail& t) { t.Alignment = v; });
                });

            auto* texModeField = InspectorUI::AddEnumRow(
                ctx.Parent, "Texture Mode", kTextureModes, trail->TextureMode,
                "Stretch maps U across 0..1; Tile repeats U every Texture Repeat Length meters.");
            texModeField->SetOnValueChanged(
                [w, e, n, undo](Components::Trail3DTextureMode v)
                {
                    CommitComponentWithUndo<Trail>(
                        w, e, n, undo, "Change Trail3D Texture Mode",
                        [v](Trail& t) { t.TextureMode = v; });
                });

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Texture Repeat Length", trail->TextureRepeatLength, w, e, n, undo,
                "Change Trail3D Texture Repeat Length",
                [](Trail& t, float v) { t.TextureRepeatLength = std::clamp(v, 0.01f, 1000.0f); },
                1.0f, "World meters per U repeat in Tile mode.", {}, 0.01f, 1000.0f);

            auto* blendField = InspectorUI::AddEnumRow(
                ctx.Parent, "Blend Mode", kBlendModes, trail->BlendMode,
                "Alpha blends over the scene; Additive adds glow for slashes and projectiles.");
            blendField->SetOnValueChanged(
                [w, e, n, undo](Components::Trail3DBlendMode v)
                {
                    CommitComponentWithUndo<Trail>(
                        w, e, n, undo, "Change Trail3D Blend Mode",
                        [v](Trail& t) { t.BlendMode = v; });
                });

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Emissive Intensity", trail->EmissiveIntensity, w, e, n, undo,
                "Change Trail3D Emissive Intensity",
                [](Trail& t, float v) { t.EmissiveIntensity = std::clamp(v, 0.0f, 50.0f); },
                1.0f, "Emissive radiance multiplier applied to ribbon RGB.", {}, 0.0f, 50.0f);

            InspectorUI::AddComponentColorRow<Trail>(
                ctx.Parent, "Start Color",
                "Linear RGB color at the head (newest end) of the ribbon.",
                InspectorUI::ComponentColorBinding<Trail>{
                    .World = w,
                    .Entity = e,
                    .Notifications = n,
                    .Undo = undo,
                    .OpenPicker = ctx.OpenColorPickerWindow,
                    .Color = &Trail::StartColor,
                    .ChangeLabel = "Change Trail3D Start Color",
                });

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "Start Alpha", trail->StartColor.a, w, e, n, undo,
                "Change Trail3D Start Alpha",
                [](Trail& t, float v) { t.StartColor.a = Math::Clamp01(v); },
                1.0f, "Opacity at the head (newest end) of the ribbon (0..1).", {}, 0.0f, 1.0f);

            InspectorUI::AddComponentColorRow<Trail>(
                ctx.Parent, "End Color",
                "Linear RGB color at the tail (oldest end) of the ribbon.",
                InspectorUI::ComponentColorBinding<Trail>{
                    .World = w,
                    .Entity = e,
                    .Notifications = n,
                    .Undo = undo,
                    .OpenPicker = ctx.OpenColorPickerWindow,
                    .Color = &Trail::EndColor,
                    .ChangeLabel = "Change Trail3D End Color",
                });

            AddComponentFloatRowWithDrag<Trail>(
                ctx.Parent, "End Alpha", trail->EndColor.a, w, e, n, undo,
                "Change Trail3D End Alpha",
                [](Trail& t, float v) { t.EndColor.a = Math::Clamp01(v); },
                0.0f, "Opacity at the tail (oldest end) of the ribbon (0..1).", {}, 0.0f, 1.0f);

            AssetManager* assetManager = EngineCore::GetInstance().TryGetAssetManager();
            AssetRegistry* registry = assetManager ? &assetManager->GetRegistry() : nullptr;
            if (AssetField* texField = InspectorUI::AddAssetFieldRow(
                    ctx.Parent, "Texture", trail->Texture.Guid, {AssetType::Texture}, registry,
                    [w, e, n, undo](const GUID& guid)
                    {
                        CommitComponentWithUndo<Trail>(
                            w, e, n, undo, "Change Trail3D Texture",
                            [guid](Trail& t) { t.Texture.Guid = guid; });
                    },
                    ctx.Thumbnails,
                    "Optional ribbon texture multiplied by the vertex color gradient (white when unset)."))
            {
                texField->SetShowNoneInPicker(true);
            }
        });
}

} // namespace GameEngine
