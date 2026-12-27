#include "InspectorRegistry.h"
#include "Inspectors/PostProcessEffects/RainSettingsEffectInspector.h"
#include "Components/Rendering/PostProcessEffects/RainSettingsEffect.h"
#include "ECS/ECSTemplates.h"
#include "UI/Controls/Dropdown.h"
#include "UIElementSearch.h"
#include "UndoRedo/UndoRedoService.h"

#include <gtest/gtest.h>

using namespace GameEngine;

TEST(RainPresets, DropdownsApplyIndependentGroupsAndUndoTogetherPerSelection)
{
    using Rain = Components::RainSettingsEffect;
    RegisterRainSettingsEffectInspector();
    ECS::World world;
    Rain initial{};
    initial.LensRainIntensity = 0.7f;
    const auto entity = world.Create(initial).GetHandle();
    Editor::UndoRedoService undo;
    UIElement root;
    InspectorContext context{};
    context.Parent = &root;
    context.World = &world;
    context.Entity = entity;
    context.Undo = &undo;
    auto* inspector = InspectorRegistry::Get().TryGetComponentInspector(ECS::GetComponentTypeId<Rain>());
    ASSERT_NE(inspector, nullptr);
    (*inspector)(context);
    auto dropdown = [&](const char* label) -> Dropdown*
    {
        for (const auto& row : root.GetChildren())
            if (EditorTesting::FindLabel(*row, label))
                return EditorTesting::FindFirst<Dropdown>(*row);
        return nullptr;
    };
    auto* rain = dropdown("Rain Preset");
    auto* drops = dropdown("Drop Preset");
    ASSERT_NE(rain, nullptr);
    ASSERT_NE(drops, nullptr);
    auto read = [&]() { return *world.GetComponent<Rain>(entity); };
    EXPECT_EQ(rain->GetSelectedLabel(), "Apply preset…");
    auto checkRain = [&](int index, const char* label, float intensity, float scale, float offset, float speed)
    {
        rain->SetSelectedIndex(index);
        EXPECT_EQ(rain->GetSelectedLabel(), label);
        EXPECT_FLOAT_EQ(read().RainIntensity, intensity);
        EXPECT_FLOAT_EQ(read().WaterDropSize, scale);
        EXPECT_FLOAT_EQ(read().FallingRainSizeOffset, offset);
        EXPECT_FLOAT_EQ(read().WaterRippleSpeed, speed);
        EXPECT_FLOAT_EQ(read().LensRainIntensity, initial.LensRainIntensity);
        EXPECT_FLOAT_EQ(read().SurfaceDropSize, initial.SurfaceDropSize);
    };
    checkRain(1, "Fine Drizzle", 0.23f, 0.65f, -0.22f, 0.55f);
    checkRain(2, "Steady Rain", 0.56f, 1, 0, 1);
    checkRain(3, "Downpour", 0.94f, 1.28f, 0.24f, 1.38f);
    checkRain(4, "After Rain", 0, 1, 0, 0.24f);
    undo.Undo();
    EXPECT_FLOAT_EQ(read().RainIntensity, 0.94f);
    EXPECT_FLOAT_EQ(read().WaterRippleSpeed, 1.38f);
    auto checkDrops = [&](int index, const char* label, float size, float sharpness)
    {
        drops->SetSelectedIndex(index);
        EXPECT_EQ(drops->GetSelectedLabel(), label);
        EXPECT_FLOAT_EQ(read().SurfaceDropSize, size);
        EXPECT_FLOAT_EQ(read().SurfaceDropSharpness, sharpness);
        EXPECT_FLOAT_EQ(read().RainIntensity, 0.94f);
        EXPECT_FLOAT_EQ(read().LensRainIntensity, initial.LensRainIntensity);
    };
    checkDrops(1, "Fine Mist", 0.55f, 0.32f);
    checkDrops(2, "Round Beads", 1.25f, 0.76f);
    checkDrops(3, "Heavy Drops", 2.45f, 0.88f);
    undo.Undo();
    EXPECT_FLOAT_EQ(read().SurfaceDropSize, 1.25f);
    EXPECT_FLOAT_EQ(read().SurfaceDropSharpness, 0.76f);
}
