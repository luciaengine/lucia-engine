// The Transform inspector changes only the part of the transform that the user edits: a typed position keeps a sheared
// or mirrored basis, and each scale preview starts from the transform at the start of the edit. Built in process over a
// live World, as in UndoRedoServiceTests.

#include <gtest/gtest.h>

#include "InspectorRegistry.h"
#include "Inspectors/TransformInspector.h"

#include "Components/Hierarchy.h"
#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "UI/Controls/TextField.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UndoRedo/UndoRedoService.h"

#include <cmath>
#include <string>

using namespace GameEngine;

namespace
{

constexpr int kBasisElementCount = 9;
constexpr int kAxisCount = 3;
constexpr Mathematics::WorldPosition kParentPosition{10.0, 0.0, 0.0};
constexpr Mathematics::WorldPosition kStartPosition{1.0, 2.0, 3.0};
constexpr float kTurnDegrees = 30.0f;
constexpr float kTolerance = 1.0e-6f;
// The change threshold of the inspector's rotation row, in degrees.
constexpr float kDegreesTolerance = 1.0e-4f;

Quaternion TurnAboutY(float degrees)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(degrees));
}

// A turn of 30 degrees about Y with `scale`: a rotation times a scale.
Mathematics::Matrix3x3 TurnedBasis(const Vector3& scale = Vector3(1.0f, 1.0f, 1.0f))
{
    return Components::Transform::FromTRS(Mathematics::WorldPosition{}, TurnAboutY(kTurnDegrees), scale).Basis;
}

// The basis of a node turned 45 degrees about Z under a parent scaled (2, 1, 1): the columns are (1.41421, 0.70711, 0),
// (-1.41421, 0.70711, 0) and (0, 0, 1), which are not orthogonal.
Mathematics::Matrix3x3 ShearedBasis()
{
    const Mathematics::Matrix3x3 parentScale(
        glm::mat3(glm::vec3(2.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)));
    const Mathematics::Matrix3x3 turn =
        Components::Transform::FromTRS(Mathematics::WorldPosition{},
                                       Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), Mathematics::ToRadians(45.0f)),
                                       Vector3(1.0f, 1.0f, 1.0f))
            .Basis;
    return parentScale * turn;
}

// The turned basis with scale (-1, 1, 1): its determinant is -1.
Mathematics::Matrix3x3 MirroredBasis()
{
    return TurnedBasis(Vector3(-1.0f, 1.0f, 1.0f));
}

Components::Transform TransformOf(const Mathematics::Matrix3x3& basis)
{
    Components::Transform transform;
    transform.Position = kStartPosition;
    transform.Basis = basis;
    return transform;
}

UIElement* FindById(UIElement& element, const std::string& id)
{
    if (element.GetId() == id)
        return &element;
    for (const auto& child : element.GetChildren())
        if (UIElement* found = FindById(*child, id))
            return found;
    return nullptr;
}

TextInput* FindTextInput(UIElement& element)
{
    if (auto* input = dynamic_cast<TextInput*>(&element))
        return input;
    for (const auto& child : element.GetChildren())
        if (TextInput* found = FindTextInput(*child))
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

// The rotation that the Local Rotation row shows, in degrees.
Vector3 ShownRotation(const Components::Transform& transform)
{
    Vector3 degrees;
    Components::EulerXYZDegreesFromQuaternion(transform.GetRotation(), degrees.x, degrees.y, degrees.z);
    return degrees;
}

class TransformInspectorBasisTest : public ::testing::Test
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

    // The inspector edits an entity with `basis` at kStartPosition, a child of a root at kParentPosition, so the world
    // row converts back to local space. With a peer basis, it edits a selection of two children of that root.
    void Inspect(const Mathematics::Matrix3x3& basis, const Mathematics::Matrix3x3* peerBasis = nullptr)
    {
        const ECS::EntityHandle root =
            world.Create(Components::Transform::FromTRS(kParentPosition, Quaternion(), Vector3(1.0f, 1.0f, 1.0f)))
                .GetHandle();
        start = TransformOf(basis);
        entity = world.Create(start, Components::Parent{root}).GetHandle();

        InspectorContext context;
        context.Parent = &parent;
        context.World = &world;
        context.Entity = entity;
        context.Entities = {entity};
        context.Undo = &undo;
        if (peerBasis)
        {
            Components::Transform peerStart = TransformOf(*peerBasis);
            peerStart.Position = Mathematics::WorldPosition{-5.0, 1.0, 0.5};
            peer = world.Create(peerStart, Components::Parent{root}).GetHandle();
            context.Entities.push_back(peer);
        }
        InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector<Components::Transform>();
        ASSERT_NE(inspector, nullptr);
        (*inspector)(context);
    }

    void FindField(const char* axisId, UIElement*& field, TextInput*& editor)
    {
        field = FindById(parent, axisId);
        ASSERT_NE(field, nullptr) << axisId;
        editor = FindTextInput(*field);
        ASSERT_NE(editor, nullptr) << axisId;
    }

    // Clears the field with Backspace, types `text` and moves the focus away, which commits.
    void TypeIntoField(const char* axisId, const std::string& text)
    {
        UIElement* field = nullptr;
        TextInput* editor = nullptr;
        ASSERT_NO_FATAL_FAILURE(FindField(axisId, field, editor));
        SetFocus(*field, true);
        editor->OnKey(Input::kKeyCode_End, 0, nullptr);
        while (!editor->GetValue().empty())
            editor->OnKey(Input::kKeyCode_Backspace, 0, nullptr);
        for (const char c : text)
            editor->OnChar(static_cast<unsigned int>(c));
        SetFocus(*field, false);
    }

    // Types `text` over the selected text of the field, as a user who selects the whole value first, and commits.
    void TypeOverSelection(const char* axisId, const std::string& text)
    {
        UIElement* field = nullptr;
        TextInput* editor = nullptr;
        ASSERT_NO_FATAL_FAILURE(FindField(axisId, field, editor));
        SetFocus(*field, true);
        editor->SelectAll();
        for (const char c : text)
            editor->OnChar(static_cast<unsigned int>(c));
        SetFocus(*field, false);
    }

    const Components::Transform& Stored(ECS::EntityHandle handle) { return *world.GetComponent<Components::Transform>(handle); }

    static void ExpectBasisEq(const Mathematics::Matrix3x3& actual, const Mathematics::Matrix3x3& expected)
    {
        for (int element = 0; element < kBasisElementCount; ++element)
            EXPECT_EQ(actual.Data()[element], expected.Data()[element]) << "basis element " << element;
    }

    static void ExpectBasisNear(const Mathematics::Matrix3x3& actual, const Mathematics::Matrix3x3& expected)
    {
        for (int element = 0; element < kBasisElementCount; ++element)
            EXPECT_NEAR(actual.Data()[element], expected.Data()[element], kTolerance) << "basis element " << element;
    }

    static void ExpectColumnEq(const Mathematics::Matrix3x3& actual, const Mathematics::Matrix3x3& expected, int column)
    {
        for (int axis = 0; axis < kAxisCount; ++axis)
            EXPECT_EQ(actual[column][axis], expected[column][axis]) << "column " << column << " axis " << axis;
    }

    // The column points where the column of the start basis pointed.
    void ExpectDirectionKept(const Mathematics::Matrix3x3& actual, int column) const
    {
        const Vector3 direction = Vector3(actual[column]).Normalize();
        const Vector3 startDirection = Vector3(start.Basis[column]).Normalize();
        for (int axis = 0; axis < kAxisCount; ++axis)
            EXPECT_NEAR(direction[axis], startDirection[axis], kTolerance) << "column " << column << " axis " << axis;
    }

    static void ExpectRotationNear(const Components::Transform& transform, const Vector3& degrees)
    {
        const Vector3 shown = ShownRotation(transform);
        EXPECT_NEAR(shown.x, degrees.x, kDegreesTolerance);
        EXPECT_NEAR(shown.y, degrees.y, kDegreesTolerance);
        EXPECT_NEAR(shown.z, degrees.z, kDegreesTolerance);
    }

    ECS::World world{nullptr};
    Editor::UndoRedoService undo;
    UIElement parent{"div"};
    ECS::EntityHandle entity{};
    ECS::EntityHandle peer{};
    Components::Transform start;
};

} // namespace

TEST_F(TransformInspectorBasisTest, ATypedLocalPositionKeepsAShearedBasis)
{
    const Mathematics::Matrix3x3 sheared = ShearedBasis();
    ASSERT_GT(std::abs(Vector3::Dot(Vector3(sheared[0]), Vector3(sheared[1]))), 1.0f)
        << "positive control: the X and Y columns are not orthogonal";
    ASSERT_NO_FATAL_FAILURE(Inspect(sheared));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.LocalPosition.X", "4"));
    EXPECT_EQ(Stored(entity).GetPosition(), (Mathematics::WorldPosition{4.0, 2.0, 3.0}));
    ExpectBasisEq(Stored(entity).Basis, sheared);
}

TEST_F(TransformInspectorBasisTest, ATypedWorldPositionKeepsAShearedBasis)
{
    const Mathematics::Matrix3x3 sheared = ShearedBasis();
    ASSERT_NO_FATAL_FAILURE(Inspect(sheared));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.WorldPosition.X", "20"));
    EXPECT_EQ(Stored(entity).GetPosition(), (Mathematics::WorldPosition{10.0, 2.0, 3.0}));
    ExpectBasisEq(Stored(entity).Basis, sheared);
}

TEST_F(TransformInspectorBasisTest, ATypedPositionKeepsAMirroredBasis)
{
    const Mathematics::Matrix3x3 mirrored = MirroredBasis();
    ASSERT_LT(glm::determinant(mirrored.GetGLM()), 0.0f) << "positive control: the basis is mirrored";
    ASSERT_NO_FATAL_FAILURE(Inspect(mirrored));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.LocalPosition.X", "4"));
    EXPECT_EQ(Stored(entity).GetPosition(), (Mathematics::WorldPosition{4.0, 2.0, 3.0}));
    ExpectBasisEq(Stored(entity).Basis, mirrored);
}

TEST_F(TransformInspectorBasisTest, UndoOfATypedPositionGivesBackTheBasisAndThePosition)
{
    ASSERT_NO_FATAL_FAILURE(Inspect(ShearedBasis()));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.LocalPosition.X", "4"));
    ASSERT_EQ(undo.GetUndoCount(), 1u);
    undo.Undo();
    EXPECT_EQ(Stored(entity).GetPosition(), kStartPosition);
    ExpectBasisEq(Stored(entity).Basis, start.Basis);
}

// The peer moves by the primary's change of position and keeps its own basis.
TEST_F(TransformInspectorBasisTest, APositionTypedForTwoSelectedEntitiesKeepsEachBasis)
{
    const Mathematics::Matrix3x3 mirrored = MirroredBasis();
    ASSERT_NO_FATAL_FAILURE(Inspect(ShearedBasis(), &mirrored));
    ASSERT_NO_FATAL_FAILURE(TypeIntoField("Transform.LocalPosition.X", "4"));
    EXPECT_EQ(Stored(peer).GetPosition(), (Mathematics::WorldPosition{-2.0, 1.0, 0.5}));
    ExpectBasisEq(Stored(entity).Basis, start.Basis);
    ExpectBasisEq(Stored(peer).Basis, mirrored);
}

// After the character "0" the preview holds scale X 0. The next previews start from the transform before the edit, so
// the turn stays.
TEST_F(TransformInspectorBasisTest, ATypedScaleThatStartsWithZeroKeepsTheRotation)
{
    ASSERT_NO_FATAL_FAILURE(Inspect(TurnedBasis()));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "0.5"));
    ExpectRotationNear(Stored(entity), Vector3(0.0f, kTurnDegrees, 0.0f));
    EXPECT_NEAR(Stored(entity).GetScale().x, 0.5f, kTolerance);
}

TEST_F(TransformInspectorBasisTest, EditingAFlattenedTransformKeepsItsSurvivingColumns)
{
    auto flattened = TurnedBasis();
    flattened[1] = glm::vec3(0.0f);
    ASSERT_NO_FATAL_FAILURE(Inspect(flattened));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "3"));
    ExpectDirectionKept(Stored(entity).Basis, 0);
    ExpectColumnEq(Stored(entity).Basis, flattened, 2);
    EXPECT_NEAR(Stored(entity).GetScale().x, 3.0f, kTolerance);
}

// A start basis that is a rotation times a scale.
struct ComposedStart
{
    Vector3 RotationDegrees;
    Vector3 Scale;
};

class TransformInspectorComposedScaleTest : public TransformInspectorBasisTest,
                                            public ::testing::WithParamInterface<ComposedStart>
{
};

// For such a basis, a typed scale gives the basis that FromTRS composes from the shown rotation and the new scale.
TEST_P(TransformInspectorComposedScaleTest, ATypedScaleGivesTheComposedBasis)
{
    const ComposedStart& composed = GetParam();
    const Quaternion rotation =
        Components::QuaternionFromEulerXYZDegrees(composed.RotationDegrees.x, composed.RotationDegrees.y, composed.RotationDegrees.z);
    ASSERT_NO_FATAL_FAILURE(
        Inspect(Components::Transform::FromTRS(Mathematics::WorldPosition{}, rotation, composed.Scale).Basis));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "3"));
    const Vector3 shownScale = start.GetScale();
    const Components::Transform expected =
        Components::Transform::FromTRS(kStartPosition, start.GetRotation(), Vector3(3.0f, shownScale.y, shownScale.z));
    ExpectBasisNear(Stored(entity).Basis, expected.Basis);
    EXPECT_EQ(Stored(entity).GetPosition(), kStartPosition);
}

INSTANTIATE_TEST_SUITE_P(Starts, TransformInspectorComposedScaleTest,
                         ::testing::Values(ComposedStart{Vector3(0.0f, 30.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f)},
                                           ComposedStart{Vector3(10.0f, 20.0f, 30.0f), Vector3(2.0f, 0.5f, 3.0f)},
                                           ComposedStart{Vector3(-45.0f, 120.0f, 5.0f), Vector3(0.25f, 4.0f, 1.5f)},
                                           ComposedStart{Vector3(80.0f, -60.0f, 170.0f), Vector3(5.0f, 5.0f, 0.2f)}));

// The columns keep their directions and the angles between them, and GetScale gives the typed value.
TEST_F(TransformInspectorBasisTest, ATypedScaleKeepsAShearedBasisShear)
{
    ASSERT_NO_FATAL_FAILURE(Inspect(ShearedBasis()));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "3"));
    const Mathematics::Matrix3x3& basis = Stored(entity).Basis;
    EXPECT_NEAR(Stored(entity).GetScale().x, 3.0f, kTolerance);
    ExpectDirectionKept(basis, 0);
    ExpectColumnEq(basis, start.Basis, 1);
    ExpectColumnEq(basis, start.Basis, 2);
}

// The peer scales by the primary's ratio from its own start basis, so the scale 0 that "0.5" previews on the way does not
// take the peer's turn or shear.
TEST_F(TransformInspectorBasisTest, AScaleTypedForTwoSelectedEntitiesKeepsEachTurnAndShear)
{
    const Mathematics::Matrix3x3 sheared = ShearedBasis();
    ASSERT_NO_FATAL_FAILURE(Inspect(TurnedBasis(), &sheared));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "0.5"));
    ExpectRotationNear(Stored(entity), Vector3(0.0f, kTurnDegrees, 0.0f));
    const Mathematics::Matrix3x3& peerBasis = Stored(peer).Basis;
    for (int axis = 0; axis < kAxisCount; ++axis)
        EXPECT_NEAR(peerBasis[0][axis], sheared[0][axis] * 0.5f, kTolerance) << "axis " << axis;
    ExpectColumnEq(peerBasis, sheared, 1);
    ExpectColumnEq(peerBasis, sheared, 2);
}

// A collapsed column regains length along its local axis while the surviving columns keep their directions.
TEST_F(TransformInspectorBasisTest, ATypedScaleRestoresOnlyTheCollapsedColumnAlongItsLocalAxis)
{
    ASSERT_NO_FATAL_FAILURE(Inspect(TurnedBasis(Vector3(0.0f, 1.0f, 1.0f))));
    ExpectRotationNear(start, Vector3(0.0f, 0.0f, 0.0f));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "2"));
    auto expected = start.Basis;
    expected[0] = glm::vec3(2.0f, 0.0f, 0.0f);
    ExpectBasisNear(Stored(entity).Basis, expected);
}

// A negative scale over the start scale turns the start column over: the basis is the turn times the typed scale,
// mirrored on X. GetScale gives the length of the column.
TEST_F(TransformInspectorBasisTest, ATypedNegativeScaleMirrorsTheStartBasis)
{
    ASSERT_NO_FATAL_FAILURE(Inspect(TurnedBasis()));
    ASSERT_NO_FATAL_FAILURE(TypeOverSelection("Transform.LocalScale.X", "-2"));
    ExpectBasisNear(Stored(entity).Basis, TurnedBasis(Vector3(-2.0f, 1.0f, 1.0f)));
    EXPECT_NEAR(Stored(entity).GetScale().x, 2.0f, kTolerance);
}
