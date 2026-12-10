// The Transform section's three-axis rows (Vector3Row), built by the Transform inspector and laid out over the
// editor's own stylesheets: the field stays beside its caption while each box can show the widest short form, and
// goes under the caption otherwise. Every part of a far position row stays inside the row.

#include <gtest/gtest.h>

#include "InspectorLayoutFixture.h"
#include "InspectorRegistry.h"
#include "Inspectors/TransformInspector.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/WorldPositionField.h"
#include "UI/InspectorSection.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"

#include <cstdint>
#include <memory>
#include <string>

using namespace GameEngine;
using InspectorLayoutTesting::FindByClass;
using InspectorLayoutTesting::InspectorLayoutFixture;

namespace
{

// The Inspector's default width in logical px (InspectorPercentRowLayoutTests uses the same).
constexpr uint32_t kDefaultInspectorWidth = 383;
// The Inspector widths that a search for the change-over width looks between, in logical px.
constexpr uint32_t kNarrowestSearchedPx = 200;
constexpr uint32_t kWidestSearchedPx = 800;
// Layout rounds to whole and half pixels.
constexpr float kTolerancePx = 0.5f;
// A position 300 km out, and the widest short form of a K value with the widest digit.
constexpr Mathematics::WorldPosition kFarPosition{300000.0125, 2.5, -299000.0003};
constexpr const char* kWidestShortForm = "-888K";
// The parts of a three-axis field from left to right.
constexpr const char* kAxisParts[] = {"vector3-label-x", "vector3-component-x", "vector3-label-y",
                                      "vector3-component-y", "vector3-label-z", "vector3-component-z"};
constexpr const char* kAxisBoxes[] = {"vector3-component-x", "vector3-component-y", "vector3-component-z"};

// The Transform inspector of an entity at kFarPosition in an Inspector panel `inspectorWidth` px wide.
class TransformRowLayout
{
  public:
    explicit TransformRowLayout(uint32_t inspectorWidth)
    {
        RegisterTransformInspector();
        const ECS::EntityHandle entity =
            m_World.Create(Components::Transform::FromTRS(kFarPosition, Quaternion(), Vector3(1.0f, 1.0f, 1.0f)))
                .GetHandle();
        auto panel = std::make_unique<UIElement>();
        panel->AddClass("inspector-panel");
        auto scroll = std::make_unique<UIElement>();
        scroll->AddClass("inspector-scrollview");
        auto content = std::make_unique<UIElement>();
        content->AddClass("scroll-content");
        auto section = std::make_unique<InspectorSection>("Transform");

        InspectorContext context;
        context.Parent = section->GetContentRoot();
        context.World = &m_World;
        context.Entity = entity;
        context.Entities = {entity};
        InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector<Components::Transform>();
        if (!inspector)
        {
            m_Fixture.Diagnostic = "no Transform inspector";
            return;
        }
        (*inspector)(context);

        content->AddChild(std::move(section));
        scroll->AddChild(std::move(content));
        panel->AddChild(std::move(scroll));
        UIElement* panelRaw = panel.get();
        m_Fixture.ViewportW = inspectorWidth;
        m_Fixture.ExtraSheets = {"Assets/UI/theme/widgets.css",
                                 GE_UI_MODULE_SOURCE_DIR "/Assets/UI/controls/FloatField.css"};
        if (m_Fixture.Build(std::move(panel)))
            m_Field = FindFirstPositionField(*panelRaw);
    }

    // The Local Position field; null when the fixture did not build.
    WorldPositionField* Field() const { return m_Field; }
    InspectorLayoutFixture& Fixture() { return m_Fixture; }

  private:
    static WorldPositionField* FindFirstPositionField(UIElement& element)
    {
        if (auto* field = dynamic_cast<WorldPositionField*>(&element))
            return field;
        for (const auto& child : element.GetChildren())
        {
            if (WorldPositionField* found = FindFirstPositionField(*child))
                return found;
        }
        return nullptr;
    }

    ECS::World m_World{nullptr};
    InspectorLayoutFixture m_Fixture;
    WorldPositionField* m_Field = nullptr;
};

float ContentRight(const UIElement& element)
{
    return element.GetLayoutX() + element.GetLayoutWidth() - element.GetLayoutPadding().Right;
}

// The room in which the editor of `box` shows text: its width less its padding and border.
float TextRoom(UIElement& box)
{
    const UIElement* editor = FindByClass(&box, "float-field-input");
    if (!editor)
        return 0.0f;
    const LayoutInputs& layout = editor->GetResolvedStyle().Layout;
    return editor->GetLayoutWidth() - layout.Padding.Left - layout.Padding.Right - layout.BorderWidth.Left -
           layout.BorderWidth.Right;
}

float TextWidth(InspectorLayoutFixture& fixture, UIElement& box, const std::string& text)
{
    UIElement* editor = FindByClass(&box, "float-field-input");
    return editor ? fixture.Ui->MeasureTextWidth(*editor, text) : 0.0f;
}

std::string ShownText(UIElement& box)
{
    const auto* editor = dynamic_cast<TextInput*>(FindByClass(&box, "float-field-input"));
    return editor ? editor->GetValue() : std::string();
}

// The parts of the field follow one another from left to right and end inside the row.
bool PartsLieInsideTheRow(WorldPositionField& field)
{
    const UIElement* row = field.GetParent();
    float previousRight = field.GetLayoutX();
    for (const char* part : kAxisParts)
    {
        const UIElement* element = FindByClass(&field, part);
        if (!element || element->GetLayoutX() < previousRight - kTolerancePx)
            return false;
        previousRight = element->GetLayoutX() + element->GetLayoutWidth();
    }
    return previousRight <= ContentRight(*row) + kTolerancePx;
}

// Every box can show the widest short form whole.
bool EveryBoxHoldsTheWidestShortForm(InspectorLayoutFixture& fixture, WorldPositionField& field)
{
    for (const char* axis : kAxisBoxes)
    {
        UIElement* box = FindByClass(&field, axis);
        if (!box || TextWidth(fixture, *box, kWidestShortForm) > TextRoom(*box) + kTolerancePx)
            return false;
    }
    return true;
}

// The field lies under its caption and takes the row's width.
bool FieldIsUnderItsCaption(WorldPositionField& field)
{
    const UIElement* row = field.GetParent();
    const UIElement* caption = row->GetChildren().front().get();
    const float rowWidth = row->GetLayoutWidth() - row->GetLayoutPadding().Left - row->GetLayoutPadding().Right;
    return field.GetLayoutY() >= caption->GetLayoutY() + caption->GetLayoutHeight() - kTolerancePx &&
           field.GetLayoutWidth() >= rowWidth - 1.0f;
}

// The field lies beside its caption.
bool FieldIsBesideItsCaption(WorldPositionField& field)
{
    const UIElement* caption = field.GetParent()->GetChildren().front().get();
    return field.GetLayoutX() >= caption->GetLayoutX() + caption->GetLayoutWidth() - kTolerancePx;
}

bool FieldIsBesideAt(uint32_t inspectorWidth)
{
    TransformRowLayout layout(inspectorWidth);
    return layout.Field() && FieldIsBesideItsCaption(*layout.Field());
}

// The narrowest Inspector width at which the field is beside its caption, found by halving the searched widths;
// zero when it is beside at no searched width.
uint32_t NarrowestInspectorWithTheFieldBeside()
{
    if (!FieldIsBesideAt(kWidestSearchedPx))
        return 0;
    uint32_t stacked = kNarrowestSearchedPx;
    uint32_t besideWidth = kWidestSearchedPx;
    while (besideWidth - stacked > 1)
    {
        const uint32_t middle = stacked + (besideWidth - stacked) / 2;
        if (FieldIsBesideAt(middle))
            besideWidth = middle;
        else
            stacked = middle;
    }
    return besideWidth;
}

} // namespace

// At the Inspector's default width, each part of a far position row follows the one before it inside the row, and
// each box shows a whole form of its value: no box runs past the row and no text runs past its box.
TEST(Vector3FieldLayout, AtTheDefaultInspectorWidthAFarPositionRowShowsEveryValueWholeInsideTheRow)
{
    TransformRowLayout layout(kDefaultInspectorWidth);
    if (!layout.Field())
        GTEST_SKIP() << layout.Fixture().Diagnostic;
    WorldPositionField& field = *layout.Field();
    EXPECT_TRUE(PartsLieInsideTheRow(field)) << "a part of the row runs past the row or over another part";
    for (const char* axis : kAxisBoxes)
    {
        UIElement* box = FindByClass(&field, axis);
        ASSERT_NE(box, nullptr) << axis;
        const std::string shown = ShownText(*box);
        EXPECT_LE(TextWidth(layout.Fixture(), *box, shown), TextRoom(*box) + kTolerancePx)
            << axis << " shows '" << shown << "' cut in " << TextRoom(*box) << " px";
    }
}

// The row keeps its field beside the caption from the narrowest width at which each box holds the widest short form
// there; one pixel narrower it puts the field under its caption across the row, where each box holds it too.
TEST(Vector3FieldLayout, TheRowStacksItsFieldUnderTheCaptionWhenTheBoxesCannotShowTheWidestShortFormBesideIt)
{
    TransformRowLayout probe(kWidestSearchedPx);
    if (!probe.Field())
        GTEST_SKIP() << probe.Fixture().Diagnostic;
    const uint32_t beside = NarrowestInspectorWithTheFieldBeside();
    ASSERT_GT(beside, kNarrowestSearchedPx) << "the field is beside its caption at no searched width";
    RecordProperty("besideInspectorPx", static_cast<int>(beside));

    TransformRowLayout atBeside(beside);
    ASSERT_NE(atBeside.Field(), nullptr);
    EXPECT_TRUE(EveryBoxHoldsTheWidestShortForm(atBeside.Fixture(), *atBeside.Field()))
        << "beside its caption at " << beside << " px a box cannot show " << kWidestShortForm;
    EXPECT_TRUE(PartsLieInsideTheRow(*atBeside.Field())) << "beside its caption at " << beside << " px";

    TransformRowLayout narrower(beside - 1);
    ASSERT_NE(narrower.Field(), nullptr);
    EXPECT_TRUE(FieldIsUnderItsCaption(*narrower.Field())) << "at " << beside - 1 << " px";
    EXPECT_TRUE(EveryBoxHoldsTheWidestShortForm(narrower.Fixture(), *narrower.Field()))
        << "under its caption at " << beside - 1 << " px a box cannot show " << kWidestShortForm;
}
