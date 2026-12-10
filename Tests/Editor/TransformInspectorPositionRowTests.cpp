// The Transform inspector's Local Position and World Position rows: the exact double position on display, on a
// typed or dragged commit, for a peer of the selection and through the row's clipboard text.
// Built in process over a live World, as in TransformInspectorBasisTests.

#include <gtest/gtest.h>

#include "InspectorRegistry.h"
#include "Inspectors/TransformInspector.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Input/KeyCodes.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "UI/Controls/DoubleField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/WorldPositionField.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UndoRedo/UndoRedoService.h"

#include <string>

using namespace GameEngine;

namespace
{

// A position 300 km out that a 32-bit float cannot hold: the float spacing there is 31 mm.
constexpr Mathematics::WorldPosition kFarPosition{300000.0125, 2.5, -299000.0003};
// Far enough past the label drag threshold to move the value.
constexpr float kDragDistancePx = 20.0f;

UIElement* FindById(UIElement& element, const std::string& id)
{
    if (element.GetId() == id)
        return &element;
    for (const auto& child : element.GetChildren())
        if (UIElement* found = FindById(*child, id))
            return found;
    return nullptr;
}

template <class T>
T* FindFirst(UIElement& element)
{
    if (auto* found = dynamic_cast<T*>(&element))
        return found;
    for (const auto& child : element.GetChildren())
        if (T* found = FindFirst<T>(*child))
            return found;
    return nullptr;
}

// Sends the focus event that the UI manager sends, so the test does not name the field's type.
void SetFocus(UIElement& field, bool focused)
{
    UIEvent event{};
    event.Id = focused ? kEventFocusIn : kEventFocusOut;
    field.DispatchEvent(event);
}

void DispatchMouse(Label& label, EventId id, float x)
{
    UIEvent event{};
    event.Id = id;
    event.Button = 0;
    event.X = x;
    label.DispatchEvent(event);
}

class TransformInspectorPositionRowTest : public ::testing::Test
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
        RegisterTransformInspector();
    }

    static Components::Transform TransformAt(const Mathematics::WorldPosition& position)
    {
        return Components::Transform::FromTRS(position, Quaternion(), Vector3(1.0f, 1.0f, 1.0f));
    }

    ECS::EntityHandle CreateAt(const Mathematics::WorldPosition& position)
    {
        return world.Create(TransformAt(position)).GetHandle();
    }

    // With a peer position, the inspector edits a selection of two: the primary and the peer.
    void Render(const Mathematics::WorldPosition& position, const Mathematics::WorldPosition* peerPosition = nullptr)
    {
        entity = CreateAt(position);
        Inspect(peerPosition);
    }

    // The inspector edits a child at `localPosition` under a root entity at `parentPosition`.
    void RenderChild(const Mathematics::WorldPosition& parentPosition, const Mathematics::WorldPosition& localPosition)
    {
        const ECS::EntityHandle root = CreateAt(parentPosition);
        entity = world.Create(TransformAt(localPosition), Components::Parent{root}).GetHandle();
        Inspect(nullptr);
    }

    void Inspect(const Mathematics::WorldPosition* peerPosition)
    {
        InspectorContext context;
        context.Parent = &parent;
        context.World = &world;
        context.Entity = entity;
        context.Entities = {entity};
        context.Undo = &undo;
        if (peerPosition)
        {
            peer = CreateAt(*peerPosition);
            context.Entities.push_back(peer);
        }
        InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector<Components::Transform>();
        ASSERT_NE(inspector, nullptr);
        (*inspector)(context);
    }

    // The value of one axis box of a position row.
    double ShownAxis(const char* axisId)
    {
        auto* axis = dynamic_cast<DoubleField*>(FindById(parent, axisId));
        EXPECT_NE(axis, nullptr) << axisId;
        return axis ? axis->GetValue() : 0.0;
    }

    // Clears the field with Backspace, types `text` and moves the focus away, which commits.
    void TypeIntoField(const char* axisId, const std::string& text)
    {
        UIElement* field = FindById(parent, axisId);
        ASSERT_NE(field, nullptr) << axisId;
        TextInput* editor = FindFirst<TextInput>(*field);
        ASSERT_NE(editor, nullptr) << axisId;
        SetFocus(*field, true);
        editor->OnKey(Input::kKeyCode_End, 0, nullptr);
        while (!editor->GetValue().empty())
            editor->OnKey(Input::kKeyCode_Backspace, 0, nullptr);
        for (const char c : text)
            editor->OnChar(static_cast<unsigned int>(c));
        SetFocus(*field, false);
    }

    // Presses `label`, moves the pointer kDragDistancePx to the right and releases it.
    static void DragLabel(Label& label)
    {
        DispatchMouse(label, kEventMouseDown, 0.0f);
        DispatchMouse(label, kEventMouseMove, kDragDistancePx);
        DispatchMouse(label, kEventMouseUp, kDragDistancePx);
    }

    Mathematics::WorldPosition Stored(ECS::EntityHandle handle)
    {
        return world.GetComponent<Components::Transform>(handle)->GetPosition();
    }

    ECS::World world{nullptr};
    Editor::UndoRedoService undo;
    UIElement parent{"div"};
    ECS::EntityHandle entity{};
    ECS::EntityHandle peer{};
};

} // namespace

TEST_F(TransformInspectorPositionRowTest, TheRowShowsTheExactFarPosition)
{
    ASSERT_NO_FATAL_FAILURE(Render(kFarPosition));
    EXPECT_EQ(ShownAxis("Transform.LocalPosition.X"), kFarPosition.X);
    EXPECT_EQ(ShownAxis("Transform.LocalPosition.Y"), kFarPosition.Y);
    EXPECT_EQ(ShownAxis("Transform.LocalPosition.Z"), kFarPosition.Z);
}

TEST_F(TransformInspectorPositionRowTest, ATypedAxisCommitsTheExactDoubleInOneUndoStep)
{
    ASSERT_NO_FATAL_FAILURE(Render(kFarPosition));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.LocalPosition.X", "300001.0125"));
    EXPECT_EQ(Stored(entity), (Mathematics::WorldPosition{300001.0125, kFarPosition.Y, kFarPosition.Z}));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
}

// The X label of the row's field adds the pointer movement to the exact double of X.
TEST_F(TransformInspectorPositionRowTest, ADraggedAxisCommitsTheExactDoubleOffsetInOneUndoStep)
{
    ASSERT_NO_FATAL_FAILURE(Render(kFarPosition));
    auto* field = dynamic_cast<WorldPositionField*>(FindById(parent, "Transform.LocalPosition"));
    ASSERT_NE(field, nullptr);
    Label* xLabel = FindFirst<Label>(*field);
    ASSERT_NE(xLabel, nullptr);
    ASSERT_EQ(xLabel->GetText(), "X");
    DragLabel(*xLabel);
    const double expectedX =
        kFarPosition.X + static_cast<double>(kDragDistancePx * WorldPositionField::kLabelDragSensitivity);
    EXPECT_EQ(Stored(entity), (Mathematics::WorldPosition{expectedX, kFarPosition.Y, kFarPosition.Z}));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
}

// The row label moves the three axes by the same exact offset.
TEST_F(TransformInspectorPositionRowTest, ADraggedRowLabelCommitsTheExactDoubleOffsetInOneUndoStep)
{
    ASSERT_NO_FATAL_FAILURE(Render(kFarPosition));
    UIElement* field = FindById(parent, "Transform.LocalPosition");
    ASSERT_NE(field, nullptr);
    Label* rowLabel = FindFirst<Label>(*field->GetParent());
    ASSERT_NE(rowLabel, nullptr);
    ASSERT_EQ(rowLabel->GetText(), "Local Position");
    DragLabel(*rowLabel);
    const double offset = static_cast<double>(kDragDistancePx * InspectorDrag::kInspectorDragFloatSensitivity);
    EXPECT_EQ(Stored(entity),
              (Mathematics::WorldPosition{kFarPosition.X + offset, kFarPosition.Y + offset, kFarPosition.Z + offset}));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
}

// A float holds 300000.0001 as 300000, so a float move leaves the peer 0.1 mm short.
TEST_F(TransformInspectorPositionRowTest, APeerMovesByTheExactDoubleDelta)
{
    const Mathematics::WorldPosition peerPosition{12.34567891, 0.0, 0.0};
    ASSERT_NO_FATAL_FAILURE(Render(Mathematics::WorldPosition{}, &peerPosition));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.LocalPosition.X", "300000.0001"));
    EXPECT_NEAR(Stored(peer).X, 300012.34577891, 1e-9);
}

// The world row composes the parent chain in double: a float shows 300 000.5 for the child.
TEST_F(TransformInspectorPositionRowTest, TheWorldRowOfAChildOfAFarParentIsExact)
{
    ASSERT_NO_FATAL_FAILURE(RenderChild(kFarPosition, Mathematics::WorldPosition{0.5, 0.0, 0.0}));
    EXPECT_EQ(ShownAxis("Transform.WorldPosition.X"), kFarPosition.X + 0.5);
    EXPECT_EQ(ShownAxis("Transform.WorldPosition.Y"), kFarPosition.Y);
    EXPECT_EQ(ShownAxis("Transform.WorldPosition.Z"), kFarPosition.Z);
}

TEST_F(TransformInspectorPositionRowTest, ATypedWorldPositionLandsExactly)
{
    ASSERT_NO_FATAL_FAILURE(RenderChild(kFarPosition, Mathematics::WorldPosition{}));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.WorldPosition.X", "300001.2345"));
    EXPECT_EQ(Stored(entity).X, 300001.2345 - kFarPosition.X);
    EXPECT_EQ(Components::ComputeWorldPose(world, entity).GetPosition().X, 300001.2345);
    EXPECT_EQ(undo.GetUndoCount(), 1u);
}

TEST_F(TransformInspectorPositionRowTest, RowCopyTextPastesBackTheExactPosition)
{
    EXPECT_EQ(TransformRowClipboardText(kFarPosition), "300000.0125, 2.5, -299000.0003");
    Mathematics::WorldPosition pasted;
    ASSERT_TRUE(TryParseTransformRowClipboardText(TransformRowClipboardText(kFarPosition), pasted));
    EXPECT_EQ(pasted, kFarPosition);
    EXPECT_FALSE(TryParseTransformRowClipboardText("1, 2, x", pasted));
    EXPECT_EQ(pasted, kFarPosition);
}
