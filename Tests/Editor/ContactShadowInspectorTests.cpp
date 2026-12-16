#include "Inspectors/ContactShadowReceiverInspector.h"

#include "Components/Rendering/ContactShadow.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "InspectorRegistry.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/UIElement.h"
#include "UndoRedo/UndoRedoService.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

template <typename TControl>
TControl* FindFirstControl(UIElement& root)
{
    if (auto* matched = dynamic_cast<TControl*>(&root))
        return matched;
    for (const auto& child : root.GetChildren())
    {
        if (auto* found = FindFirstControl<TControl>(*child))
            return found;
    }
    return nullptr;
}

void CollectInspectorLabels(const UIElement& root, std::vector<std::string>& out)
{
    if (const auto* lbl = dynamic_cast<const Label*>(&root); lbl && lbl->HasClass("inspector-label"))
        out.push_back(lbl->GetText());
    for (const auto& child : root.GetChildren())
        CollectInspectorLabels(*child, out);
}

} // namespace

TEST(ContactShadowInspectorTests, PresetsAndResetDefaultsApplyWithUndoRedo)
{
    RegisterContactShadowReceiverInspector();

    ECS::World world;
    const ECS::EntityHandle entity = world.Create(Components::ContactShadowReceiver{}).GetHandle();
    Editor::UndoRedoService undo;

    UIElement root;
    bool refreshed = false;
    InspectorContext ctx{};
    ctx.Parent = &root;
    ctx.World = &world;
    ctx.Entity = entity;
    ctx.Undo = &undo;
    ctx.RequestInspectorRefresh = [&refreshed]() { refreshed = true; };

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ContactShadowReceiver>();
    InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector(typeId);
    ASSERT_NE(inspector, nullptr);
    (*inspector)(ctx);

    std::vector<std::string> labels;
    CollectInspectorLabels(root, labels);
    ASSERT_GE(labels.size(), 2u);
    EXPECT_EQ(labels[0], "Preset");
    EXPECT_EQ(labels[1], "Defaults");

    // Select Tabletop Close-Up preset (index 3) and verify footprint + texel density update.
    auto* presetDropdown = FindFirstControl<Dropdown>(root);
    ASSERT_NE(presetDropdown, nullptr);
    presetDropdown->SetSelectedIndex(3);
    EXPECT_TRUE(refreshed);

    const auto* afterPreset = world.GetComponent<Components::ContactShadowReceiver>(entity);
    ASSERT_NE(afterPreset, nullptr);
    EXPECT_NEAR(afterPreset->HalfExtents.x, 2.0f, 1e-4f);
    EXPECT_NEAR(afterPreset->TexelsPerMeter, 32.0f, 1e-4f);
    EXPECT_NEAR(afterPreset->MaxCasterGapY, 0.75f, 1e-4f);

    // Click Reset Defaults button and verify engine defaults are restored.
    auto* resetBtn = FindFirstControl<Button>(root);
    ASSERT_NE(resetBtn, nullptr);
    EXPECT_EQ(resetBtn->GetText(), "Reset Defaults");
    refreshed = false;
    resetBtn->TriggerClick();
    EXPECT_TRUE(refreshed);

    const auto* afterReset = world.GetComponent<Components::ContactShadowReceiver>(entity);
    ASSERT_NE(afterReset, nullptr);
    const Components::ContactShadowReceiver defaults{};
    EXPECT_NEAR(afterReset->HalfExtents.x, defaults.HalfExtents.x, 1e-4f);
    EXPECT_NEAR(afterReset->TexelsPerMeter, defaults.TexelsPerMeter, 1e-4f);

    // Undo restores the Tabletop Close-Up preset cleanly.
    ASSERT_TRUE(undo.CanUndo());
    undo.Undo();
    const auto* afterUndo = world.GetComponent<Components::ContactShadowReceiver>(entity);
    ASSERT_NE(afterUndo, nullptr);
    EXPECT_NEAR(afterUndo->TexelsPerMeter, 32.0f, 1e-4f);
}
