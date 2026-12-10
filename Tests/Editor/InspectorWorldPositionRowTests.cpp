// The default inspector's world position rows: one DoubleField per axis that shows, commits and drags the exact
// double. Built in process over a live World, as in InspectorLabelRowTests; Transform holds the reflected world
// position.

#include <gtest/gtest.h>

#include "InspectorRegistry.h"
#include "Inspectors/DefaultComponentInspector.h"
#include "Inspectors/InspectorDragHelpers.h"

#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Input/KeyCodes.h"
#include "UI/Controls/DoubleField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UndoRedo/UndoRedoService.h"

#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

// A position 300 km out that a 32-bit float cannot hold: the float spacing there is 31 mm.
constexpr Mathematics::WorldPosition kFarPosition{300000.1234, -2.5, 299999.875};
// Far enough past the label drag threshold to move the value.
constexpr float kDragDistancePx = 40.0f;

template <class T>
void CollectAll(UIElement& element, std::vector<T*>& out)
{
    if (auto* found = dynamic_cast<T*>(&element))
        out.push_back(found);
    for (const auto& child : element.GetChildren())
        CollectAll(*child, out);
}

template <class T>
T* FindFirst(UIElement& element)
{
    std::vector<T*> found;
    CollectAll(element, found);
    return found.empty() ? nullptr : found.front();
}

void DispatchMouse(Label& label, EventId id, float x)
{
    UIEvent event{};
    event.Id = id;
    event.Button = 0;
    event.X = x;
    label.DispatchEvent(event);
}

class InspectorWorldPositionRowTest : public ::testing::Test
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

    void TearDown() override { InspectorDrag::ClearLabelDragState(); }

    // Renders a Transform at `position` through the default inspector and collects its double rows.
    void Render(const Mathematics::WorldPosition& position)
    {
        Components::Transform transform{};
        transform.Position = position;
        entity = world.Create(transform).GetHandle();
        InspectorContext context;
        context.Parent = &parent;
        context.World = &world;
        context.Entity = entity;
        context.Undo = &undo;
        ASSERT_TRUE(RenderDefaultComponentInspector(context, ECS::GetComponentTypeId<Components::Transform>()));
        CollectAll(parent, fields);
        ASSERT_EQ(fields.size(), 3u);
    }

    Label* LabelOf(DoubleField& field) { return FindFirst<Label>(*field.GetParent()->GetParent()); }

    std::string LabelTextOf(DoubleField& field)
    {
        Label* label = LabelOf(field);
        return label ? label->GetText() : std::string();
    }

    Mathematics::WorldPosition StoredPosition() { return world.GetComponent<Components::Transform>(entity)->Position; }

    ECS::World world{nullptr};
    Editor::UndoRedoService undo;
    UIElement parent{"div"};
    ECS::EntityHandle entity{};
    std::vector<DoubleField*> fields;
};

} // namespace

TEST_F(InspectorWorldPositionRowTest, EachAxisRowShowsTheExactDouble)
{
    ASSERT_NO_FATAL_FAILURE(Render(kFarPosition));
    EXPECT_EQ(LabelTextOf(*fields[0]), "Position.X");
    EXPECT_EQ(LabelTextOf(*fields[1]), "Position.Y");
    EXPECT_EQ(LabelTextOf(*fields[2]), "Position.Z");
    EXPECT_EQ(fields[0]->GetValue(), kFarPosition.X);
    EXPECT_EQ(fields[1]->GetValue(), kFarPosition.Y);
    EXPECT_EQ(fields[2]->GetValue(), kFarPosition.Z);
}

TEST_F(InspectorWorldPositionRowTest, ATypedAxisCommitsTheExactDoubleAndKeepsTheOtherAxes)
{
    ASSERT_NO_FATAL_FAILURE(Render(Mathematics::WorldPosition{1.0, 2.0, 3.0}));
    DoubleField* x = fields[0];
    x->OnFocusChanged(true);
    TextInput* editor = FindFirst<TextInput>(*x);
    ASSERT_NE(editor, nullptr);
    editor->OnKey(Input::kKeyCode_End, 0, nullptr);
    while (!editor->GetValue().empty())
        editor->OnKey(Input::kKeyCode_Backspace, 0, nullptr);
    for (const char c : std::string("300000.1234"))
        editor->OnChar(static_cast<unsigned int>(c));
    x->OnFocusChanged(false);

    EXPECT_EQ(StoredPosition(), (Mathematics::WorldPosition{300000.1234, 2.0, 3.0}));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
}

// A label drag adds the pointer movement to the exact double of one axis. A drag that a rebuild interrupts
// commits it as one undo step.
TEST_F(InspectorWorldPositionRowTest, ALabelDragMovesTheExactDoubleOfOneAxis)
{
    ASSERT_NO_FATAL_FAILURE(Render(kFarPosition));
    Label* label = LabelOf(*fields[0]);
    ASSERT_NE(label, nullptr);
    DispatchMouse(*label, kEventMouseDown, 0.0f);
    DispatchMouse(*label, kEventMouseMove, kDragDistancePx);
    const double expectedX =
        kFarPosition.X + static_cast<double>(kDragDistancePx * InspectorDrag::kInspectorDragFloatSensitivity);
    EXPECT_EQ(fields[0]->GetValue(), expectedX);
    EXPECT_EQ(undo.GetUndoCount(), 0u);

    InspectorDrag::FinalizeAndClearLabelDragState();
    EXPECT_EQ(StoredPosition(), (Mathematics::WorldPosition{expectedX, kFarPosition.Y, kFarPosition.Z}));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
}
