#include "Inspectors/ContactShadowReceiverInspector.h"

#include "Components/Rendering/ContactShadow.h"
#include "InspectorRegistry.h"
#include "Inspectors/DefaultComponentInspector.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"

namespace GameEngine
{
namespace
{

constexpr EnumEntry<ContactShadowPreset> kContactShadowPresets[] = {
    {ContactShadowPreset::Custom, "Custom"},
    {ContactShadowPreset::InteriorRoom, "Interior Room"},
    {ContactShadowPreset::CourtyardPlaza, "Courtyard Plaza"},
    {ContactShadowPreset::TabletopCloseUp, "Tabletop Close-Up"},
};

} // namespace

void ApplyContactShadowPreset(Components::ContactShadowReceiver& receiver, ContactShadowPreset preset)
{
    switch (preset)
    {
    case ContactShadowPreset::InteriorRoom:
        receiver = Components::ContactShadowReceiver{};
        receiver.HalfExtents = {8.0f, 8.0f};
        receiver.MaxCasterGapY = 2.0f;
        receiver.TexelsPerMeter = 12.0f;
        receiver.Strength = 0.85f;
        receiver.HeightTolerance = 0.25f;
        break;
    case ContactShadowPreset::CourtyardPlaza:
        receiver = Components::ContactShadowReceiver{};
        receiver.HalfExtents = {20.0f, 20.0f};
        receiver.MaxCasterGapY = 3.0f;
        receiver.TexelsPerMeter = 6.0f;
        receiver.Strength = 0.70f;
        receiver.HeightTolerance = 0.45f;
        break;
    case ContactShadowPreset::TabletopCloseUp:
        receiver = Components::ContactShadowReceiver{};
        receiver.HalfExtents = {2.0f, 2.0f};
        receiver.MaxCasterGapY = 0.75f;
        receiver.TexelsPerMeter = 32.0f;
        receiver.Strength = 0.90f;
        receiver.HeightTolerance = 0.12f;
        break;
    case ContactShadowPreset::Custom:
        break;
    }
}

void RegisterContactShadowReceiverInspector()
{
    using namespace InspectorDrag;
    using Receiver = Components::ContactShadowReceiver;

    InspectorRegistry::Get().RegisterComponentInspector<Receiver>([](const InspectorContext& ctx) {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;
        if (!ctx.World->GetComponent<Receiver>(ctx.Entity))
        {
            InspectorUI::AddLine(ctx.Parent, "(ContactShadowReceiver missing)");
            return;
        }
        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Receiver>();

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;
        auto refresh = ctx.RequestInspectorRefresh;

        if (auto* presetField = InspectorUI::AddEnumRow(
                ctx.Parent, "Preset", kContactShadowPresets, ContactShadowPreset::Custom,
                "Apply a starting footprint and texel density for interior, plaza, or tabletop grounding."))
        {
            presetField->SetOnValueChanged([w, e, n, undo, refresh](ContactShadowPreset preset) {
                if (preset == ContactShadowPreset::Custom)
                    return;
                CommitComponentWithUndo<Receiver>(w, e, n, undo, "Apply Contact Shadow Preset",
                                                  [preset](Receiver& u) { ApplyContactShadowPreset(u, preset); });
                if (refresh)
                    refresh();
            });
        }

        const char* resetTip =
            "Restore ContactShadowReceiver extents, density, and blending parameters to engine defaults.";
        InspectorUI::AddActionButtonRow(
            ctx.Parent, "Defaults",
            {{
                "Reset Defaults",
                resetTip,
                [w, e, n, undo, refresh]() {
                    CommitComponentWithUndo<Receiver>(w, e, n, undo, "Reset Contact Shadow Receiver",
                                                      [](Receiver& u) { u = Receiver{}; });
                    if (refresh)
                        refresh();
                },
            }},
            resetTip);

        RenderDefaultComponentInspector(ctx, typeId);
    });
}

} // namespace GameEngine
