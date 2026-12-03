// The default inspector's row and option words: a field or an enumerator marked "// @ge-label"
// shows its label, and an unmarked one shows its identifier as words. Built in process over a
// live World, as in RenderLayersRowTests.

#include <gtest/gtest.h>

#include "InspectorRegistry.h"
#include "Inspectors/DefaultComponentInspector.h"

#include "Components/Rendering/DDGIVolume.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/ReflectionProbe.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/UIElement.h"
#include "UndoRedo/UndoRedoService.h"

#include <string>

using namespace GameEngine;

namespace
{

// The inspector row whose label reads `labelText`, or nullptr.
UIElement* FindRow(UIElement& element, const std::string& labelText)
{
    for (const auto& child : element.GetChildren())
    {
        if (child->HasClass("inspector-row"))
            for (const auto& cell : child->GetChildren())
                for (const auto& part : cell->GetChildren())
                    if (auto* label = dynamic_cast<Label*>(part.get()); label && label->GetText() == labelText)
                        return child.get();
        if (UIElement* found = FindRow(*child, labelText))
            return found;
    }
    return nullptr;
}

Dropdown* FindDropdown(UIElement& element)
{
    if (auto* dropdown = dynamic_cast<Dropdown*>(&element))
        return dropdown;
    for (const auto& child : element.GetChildren())
        if (Dropdown* found = FindDropdown(*child))
            return found;
    return nullptr;
}

class InspectorLabelRowTest : public ::testing::Test
{
  protected:
    static void SetUpTestSuite()
    {
        EngineCore& engine = EngineCore::GetInstance();
        if (!engine.IsInitialized())
        {
            ApplicationConfig config{};
            config.AssetDirectory = ".";
            config.WorkspaceDirectory = ".";
            config.EnableEditor = true;
            ASSERT_TRUE(engine.Initialize(config));
        }
    }

    template <class T>
    void Render(const T& component)
    {
        const ECS::EntityHandle entity = world.Create(component).GetHandle();
        InspectorContext context;
        context.Parent = &parent;
        context.World = &world;
        context.Entity = entity;
        context.Undo = &undo;
        ASSERT_TRUE(RenderDefaultComponentInspector(context, ECS::GetComponentTypeId<T>()));
    }

    ECS::World world{nullptr};
    Editor::UndoRedoService undo;
    UIElement parent{"div"};
};

} // namespace

TEST_F(InspectorLabelRowTest, ALabeledFieldShowsItsLabelAndAnUnlabeledOneItsWords)
{
    ASSERT_NO_FATAL_FAILURE(Render(Components::DDGIVolume{}));
    EXPECT_NE(FindRow(parent, "Rays / Probe"), nullptr);
    EXPECT_EQ(FindRow(parent, "Rays Per Probe"), nullptr);
    EXPECT_NE(FindRow(parent, "Bounce Intensity"), nullptr);
}

TEST_F(InspectorLabelRowTest, ALabeledEnumeratorShowsItsLabel)
{
    Components::ReflectionProbe probe{};
    probe.UpdateMode = Components::ReflectionProbeUpdateMode::Realtime;
    ASSERT_NO_FATAL_FAILURE(Render(probe));
    UIElement* row = FindRow(parent, "Update Mode");
    ASSERT_NE(row, nullptr);
    Dropdown* modes = FindDropdown(*row);
    ASSERT_NE(modes, nullptr);
    EXPECT_EQ(modes->GetSelectedLabel(), "Realtime (on change)");
}

TEST_F(InspectorLabelRowTest, ReopeningDecalTintUsesItsCurrentColorIntensityAndAlpha)
{
    Components::DecalProjector decal;
    decal.Tint = {4, 0, 0, 0.5f};
    const auto entity = world.Create(decal).GetHandle();
    InspectorContext context;
    context.Parent = &parent;
    context.World = &world;
    context.Entity = entity;
    ColorPickerCallbacks picker;
    uint32 opened = 0;
    float intensity = 0;
    context.OpenColorPickerWindow = [&](uint32 argb, float gain, ColorPickerCallbacks callbacks) {
        opened = argb;
        intensity = gain;
        picker = std::move(callbacks);
    };
    ASSERT_TRUE(RenderDefaultComponentInspector(context, ECS::GetComponentTypeId<Components::DecalProjector>()));
    UIElement* row = FindRow(parent, "Tint");
    ASSERT_NE(row, nullptr);
    UIElement* chip = nullptr;
    for (const auto& cell : row->GetChildren())
        for (const auto& part : cell->GetChildren())
            if (part->HasClass("inspector-color-swatch"))
                chip = part.get();
    ASSERT_NE(chip, nullptr);
    UIEvent event{};
    event.Id = kEventMouseDown;
    event.Button = 0;
    chip->DispatchEvent(event);
    EXPECT_EQ(opened, 0x80FF0000u);
    EXPECT_FLOAT_EQ(intensity, 4);
    ASSERT_TRUE(picker.onApply);
    picker.onApply(0x8000FF00u, 3);
    const auto& tint = world.GetComponent<Components::DecalProjector>(entity)->Tint;
    EXPECT_FLOAT_EQ(tint.g, 3);
    EXPECT_NEAR(tint.a, 0.5f, 0.002f);
    event = {};
    event.Id = kEventMouseDown;
    chip->DispatchEvent(event);
    EXPECT_EQ(opened, 0x8000FF00u);
    EXPECT_FLOAT_EQ(intensity, 3);
}

TEST_F(InspectorLabelRowTest, DecalRefreshCanRunAfterItsRowsHaveBeenRemoved)
{
    const auto entity = world.Create(Components::DecalProjector{}).GetHandle();
    std::vector<std::function<void()>> callbacks;
    InspectorContext context;
    context.Parent = &parent;
    context.World = &world;
    context.Entity = entity;
    context.SimulationRefreshCallbacks = &callbacks;
    ASSERT_TRUE(RenderDefaultComponentInspector(context, ECS::GetComponentTypeId<Components::DecalProjector>()));
    ASSERT_EQ(callbacks.size(), 1u);
    parent.RemoveAllChildren();
    world.GetComponentForWrite<Components::DecalProjector>(entity)->Opacity = 0.4f;
    callbacks.front()();
    EXPECT_TRUE(parent.GetChildren().empty());
}
