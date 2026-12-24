// The Terrain Grass Preset row (Terrain/TerrainGrass/TerrainGrassPresetRow): the list holds the four presets, each
// with a picture; the field reads Custom once a dial differs from the preset, without a
// Custom entry; a pick applies the preset as one undo step; and the pictures were taken with the
// presets' values.

#include "Terrain/TerrainGrass/TerrainGrassPresetRow.h"
#include "Terrain/TerrainGrass/TerrainGrassRecipeRow.h"

#include "Components/Terrain/TerrainGrass.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "FileSystem/SharedFileRead.h"
#include "TerrainGrass/TerrainGrassPresets.h"
#include "TerrainGrass/TerrainGrassRecipe.h"
#include "TestTempDir.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Internal/DropdownAccess.h"
#include "UI/Controls/Label.h"
#include "UI/UIElement.h"
#include "UIElementSearch.h"
#include "UndoRedo/UndoRedoService.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

using namespace GameEngine;

namespace
{

using EditorTesting::FindFirst;

UIElement* ChildWithClass(const UIElement& parent, const char* className)
{
    for (const auto& child : parent.GetChildren())
    {
        if (child->HasClass(className))
            return child.get();
    }
    return nullptr;
}

// One `key=value` of a picture's line in grass-pictures.txt, or empty when the line has no such key.
std::string_view RecordValue(std::string_view line, std::string_view key)
{
    for (std::string_view token : Split(line, ' '))
    {
        const size_t equals = token.find('=');
        if (equals != std::string_view::npos && token.substr(0, equals) == key)
            return token.substr(equals + 1);
    }
    return {};
}

void ExpectRecordedNumber(std::string_view line, std::string_view key, float expected)
{
    const std::optional<float> recorded = ParseFloat(RecordValue(line, key));
    ASSERT_TRUE(recorded.has_value()) << "no number for " << key << " in: " << line;
    EXPECT_NEAR(*recorded, expected, 1e-4f) << key << " in: " << line;
}

// A color as the record writes it: the stored sRGB word in hex, or "auto" for the automatic root color.
std::string RecordedColor(uint32 color)
{
    return color == Components::kTerrainGrassAutoRootColor ? std::string("auto") : std::format("{:08X}", color);
}

// The record's key for each look dial: the scene file's field name.
template <typename Field>
struct RecordedDial
{
    Field Components::TerrainGrass::*Dial;
    const char* Key;
};

constexpr RecordedDial<float32> kRecordedFloatDials[] = {
    {&Components::TerrainGrass::BladesPerSquareMeter, "bladesPerSquareMeter"},
    {&Components::TerrainGrass::ClumpSize, "clumpSize"},
    {&Components::TerrainGrass::ClumpHeightVariance, "clumpHeightVariance"},
    {&Components::TerrainGrass::ClumpAlignment, "clumpAlignment"},
    {&Components::TerrainGrass::ClumpTaper, "clumpTaper"},
    {&Components::TerrainGrass::ClumpPull, "clumpPull"},
    {&Components::TerrainGrass::BladeHeight, "bladeHeight"},
    {&Components::TerrainGrass::BladeWidth, "bladeWidth"},
    {&Components::TerrainGrass::BladeTilt, "bladeTilt"},
    {&Components::TerrainGrass::BladeBend, "bladeBend"},
    {&Components::TerrainGrass::BladeTwist, "bladeTwist"},
    {&Components::TerrainGrass::BladeTaperStart, "bladeTaperStart"},
    {&Components::TerrainGrass::BladeTipWidth, "bladeTipWidth"},
    {&Components::TerrainGrass::TuftFan, "tuftFan"},
    {&Components::TerrainGrass::GroomingStrength, "groomingStrength"},
    {&Components::TerrainGrass::GroomingDirection, "groomingDirection"},
    {&Components::TerrainGrass::RandomScale, "randomScale"},
    {&Components::TerrainGrass::WindRestingLean, "windRestingLean"},
    {&Components::TerrainGrass::StormFlatten, "stormFlatten"},
    {&Components::TerrainGrass::WindFlutterAmount, "windFlutterAmount"},
    {&Components::TerrainGrass::WindFlutterSpeed, "windFlutterSpeed"},
    {&Components::TerrainGrass::Brightness, "brightness"},
    {&Components::TerrainGrass::RandomBrightness, "randomBrightness"},
    {&Components::TerrainGrass::HueVariation, "hueVariation"},
    {&Components::TerrainGrass::RootFadeStart, "rootFadeStart"},
    {&Components::TerrainGrass::RootFadeEnd, "rootFadeEnd"},
    {&Components::TerrainGrass::GroundingStrength, "groundingStrength"},
    {&Components::TerrainGrass::GroundTintHeight, "groundTintHeight"},
    {&Components::TerrainGrass::CanopyShade, "canopyShade"},
    {&Components::TerrainGrass::Translucency, "translucency"},
};

constexpr RecordedDial<uint32> kRecordedColorDials[] = {
    {&Components::TerrainGrass::RootColor, "rootColor"},
    {&Components::TerrainGrass::TipColor, "tipColor"},
    {&Components::TerrainGrass::BacklightColor, "backlightColor"},
};

template <typename Field, size_t Count>
const char* RecordKey(const RecordedDial<Field> (&dials)[Count], Field Components::TerrainGrass::*dial)
{
    for (const RecordedDial<Field>& recorded : dials)
    {
        if (recorded.Dial == dial)
            return recorded.Key;
    }
    return nullptr;
}

std::string ShownText(const Dropdown& presets)
{
    return presets.GetHeaderLabel() ? presets.GetHeaderLabel()->GetText() : std::string();
}

// A terrain with default grass (Meadow) and its Preset row.
struct GrassRow
{
    ECS::World World;
    Editor::EditorChangeNotifications Notifications;
    Editor::UndoRedoService Undo;
    UIElement Parent;
    ECS::EntityHandle Terrain{};
    Dropdown* Presets = nullptr;
    int Refreshes = 0;

    GrassRow()
    {
        Terrain = World.CreateEntity();
        World.AddComponentImmediate(Terrain, Components::TerrainGrass{});
        AddTerrainGrassPresetRow(&Parent, &World, Terrain, &Notifications, &Undo, [this]() { ++Refreshes; });
        Presets = FindFirst<Dropdown>(Parent);
    }

    const Components::TerrainGrass& Grass() { return *World.GetComponent<Components::TerrainGrass>(Terrain); }

    // A dial edited the way the inspector's rows edit one: written, reconciled and committed.
    void SetBladeHeight(float height)
    {
        Components::TerrainGrass updated = Grass();
        updated.BladeHeight = height;
        TerrainGrass::ReconcileTerrainGrassPreset(updated);
        World.AddComponentImmediate(Terrain, updated);
        Notifications.NotifyComponentCommit<Components::TerrainGrass>(&World, Terrain);
    }
};

} // namespace

// Meadow, Lawn, Steppe and Stylized in that order, each with its picture; Custom is not an entry.
TEST(TerrainGrassPresetRow, TheListIsTheFourPresetsEachWithAPicture)
{
    GrassRow row;
    ASSERT_NE(row.Presets, nullptr);
    EXPECT_EQ(row.Presets->GetSelectedIndex(), 0) << "new grass is Meadow";
    EXPECT_EQ(ShownText(*row.Presets), "Meadow");
    const char* names[] = {"Meadow", "Lawn", "Steppe", "Stylized"};
    const char* pictures[] = {"option-picture--grass-meadow", "option-picture--grass-lawn",
                              "option-picture--grass-steppe", "option-picture--grass-stylized"};
    UIElement* picture = ChildWithClass(*row.Presets->GetHeaderContainer(), "dropdown-header-picture");
    ASSERT_NE(picture, nullptr) << "the closed field shows the selected preset's picture";
    for (int i = 0; i < 4; ++i)
    {
        row.Presets->SetSelectedIndexWithoutNotify(i);
        EXPECT_EQ(row.Presets->GetSelectedLabel(), names[i]);
        EXPECT_TRUE(picture->HasClass(pictures[i])) << names[i];
    }
    row.Presets->SetSelectedIndexWithoutNotify(4);
    EXPECT_EQ(row.Presets->GetSelectedIndex(), -1) << "the list offers only the four presets";
}

// A dial moved away from the preset shows Custom as the field's state, with nothing selected in the list.
TEST(TerrainGrassPresetRow, AChangedDialReadsCustom)
{
    GrassRow row;
    ASSERT_NE(row.Presets, nullptr);
    row.SetBladeHeight(0.5f);
    EXPECT_EQ(row.Grass().Preset, Components::TerrainGrassPreset::Custom);
    EXPECT_EQ(row.Presets->GetSelectedIndex(), -1) << "Custom is a state, not an entry";
    EXPECT_EQ(ShownText(*row.Presets), "Custom");
}

// Picking a preset, from Custom, writes its dials and names it in one undo step, and asks for the dial
// rows to be rebuilt; one undo puts the hand-set dial back.
TEST(TerrainGrassPresetRow, PickingAPresetAppliesItAsOneUndoStep)
{
    GrassRow row;
    ASSERT_NE(row.Presets, nullptr);
    row.SetBladeHeight(0.5f);
    ASSERT_EQ(ShownText(*row.Presets), "Custom");

    row.Presets->SetSelectedIndex(1);
    Components::TerrainGrass lawn{};
    TerrainGrass::ApplyTerrainGrassPreset(lawn, Components::TerrainGrassPreset::Lawn);
    EXPECT_EQ(row.Grass().Preset, Components::TerrainGrassPreset::Lawn);
    EXPECT_FLOAT_EQ(row.Grass().BladeHeight, lawn.BladeHeight);
    EXPECT_FLOAT_EQ(row.Grass().BladesPerSquareMeter, lawn.BladesPerSquareMeter);
    EXPECT_EQ(row.Grass().TipColor, lawn.TipColor);
    EXPECT_EQ(ShownText(*row.Presets), "Lawn");
    EXPECT_EQ(row.Undo.GetUndoCount(), 1u) << "one pick, one undo step";
    EXPECT_EQ(row.Refreshes, 1) << "the dial rows are rebuilt to show the preset's values";

    row.Undo.Undo();
    EXPECT_FLOAT_EQ(row.Grass().BladeHeight, 0.5f);
    EXPECT_EQ(row.Grass().Preset, Components::TerrainGrassPreset::Custom);
    EXPECT_EQ(ShownText(*row.Presets), "Custom");
}

// Every preset's picture has a line in grass-pictures.txt with the look dials it was taken with,
// keyed by the scene file's field names. Each look dial of the preset table is on the line, so a
// change to any of them fails here until the picture is retaken.
TEST(TerrainGrassPresetRow, ThePicturesWereTakenWithThePresetsValues)
{
    const std::filesystem::path record =
        std::filesystem::path(GE_EDITOR_SOURCE_DIR) / "Assets/Icons/OptionPictures/grass-pictures.txt";
    std::string text;
    ASSERT_TRUE(ReadFileTextShared(record, text)) << record.generic_string() << " did not read";
    struct Picture
    {
        Components::TerrainGrassPreset Preset;
        const char* Name;
        const char* File;
    };
    const Picture pictures[] = {{Components::TerrainGrassPreset::Meadow, "Meadow", "grass-meadow.png: "},
                                {Components::TerrainGrassPreset::Lawn, "Lawn", "grass-lawn.png: "},
                                {Components::TerrainGrassPreset::Steppe, "Steppe", "grass-steppe.png: "},
                                {Components::TerrainGrassPreset::Stylized, "Stylized", "grass-stylized.png: "}};
    ASSERT_EQ(std::size(pictures), std::size(TerrainGrass::kTerrainGrassPresets)) << "one picture per preset";
    for (const auto dial : TerrainGrass::Detail::kTerrainGrassPresetFloatDials)
        ASSERT_NE(RecordKey(kRecordedFloatDials, dial), nullptr) << "a float look dial has no record key";
    for (const auto dial : TerrainGrass::Detail::kTerrainGrassPresetColorDials)
        ASSERT_NE(RecordKey(kRecordedColorDials, dial), nullptr) << "a color look dial has no record key";
    for (const Picture& picture : pictures)
    {
        const size_t start = text.find(std::string("\n") + picture.File);
        ASSERT_NE(start, std::string::npos) << "no values recorded for " << picture.File;
        const size_t end = text.find('\n', start + 1);
        std::string_view line = std::string_view(text).substr(start + 1, end - start - 1);
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        Components::TerrainGrass preset{};
        TerrainGrass::ApplyTerrainGrassPreset(preset, picture.Preset);
        EXPECT_EQ(RecordValue(line, "preset"), picture.Name) << line;
        ExpectRecordedNumber(line, "gain", 1.0f);
        for (const auto dial : TerrainGrass::Detail::kTerrainGrassPresetColorDials)
        {
            const char* key = RecordKey(kRecordedColorDials, dial);
            EXPECT_EQ(RecordValue(line, key), RecordedColor(preset.*dial)) << key << " in: " << line;
        }
        for (const auto dial : TerrainGrass::Detail::kTerrainGrassPresetFloatDials)
            ExpectRecordedNumber(line, RecordKey(kRecordedFloatDials, dial), preset.*dial);
    }
}

namespace
{

Button* FindButtonByText(UIElement& root, std::string_view text)
{
    if (auto* btn = dynamic_cast<Button*>(&root); btn && btn->GetText() == text)
        return btn;
    for (const auto& child : root.GetChildren())
    {
        if (auto* found = FindButtonByText(*child, text))
            return found;
    }
    return nullptr;
}

} // namespace

TEST(TerrainGrassRecipeRow, LoadAppliesGrassRecipeAsOneUndoStepAndRefreshes)
{
    TestUtils::ScopedTempDir tempDir(TestUtils::MakeUniqueTempDirectory("grass-recipe-row-load"));
    const std::filesystem::path recipePath = tempDir.Path() / "CoastalTest.grass";
    {
        std::ofstream out(recipePath);
        ASSERT_TRUE(out.is_open());
        out << R"({"name":"CoastalTest","basePreset":"Steppe","blade":{"bladeHeight":1.15},"density":{"bladesPerSquareMeter":44.0},"color":{"tipColor":"#445522"}})";
    }

    ECS::World world;
    Editor::EditorChangeNotifications notifications;
    Editor::UndoRedoService undo;
    UIElement parent;
    const ECS::EntityHandle terrain = world.CreateEntity();
    Components::TerrainGrass initial{};
    initial.BladeHeight = 0.55f;
    world.AddComponentImmediate(terrain, initial);

    int refreshes = 0;
    AddTerrainGrassRecipeRow(
        &parent, &world, terrain, &notifications, &undo, [&refreshes]() { ++refreshes; },
        GrassRecipeDialogs{.SelectFile = [&recipePath](const std::filesystem::path&) { return recipePath; }});

    Button* loadBtn = FindButtonByText(parent, "Load Recipe...");
    ASSERT_NE(loadBtn, nullptr);
    loadBtn->TriggerClick();

    const auto* updated = world.GetComponent<Components::TerrainGrass>(terrain);
    ASSERT_NE(updated, nullptr);
    EXPECT_FLOAT_EQ(updated->BladeHeight, 1.15f);
    EXPECT_FLOAT_EQ(updated->BladesPerSquareMeter, 44.0f);
    EXPECT_EQ(updated->TipColor, 0xFF445522u);
    EXPECT_EQ(refreshes, 1);
    EXPECT_EQ(undo.GetUndoCount(), 1u);

    undo.Undo();
    const auto* reverted = world.GetComponent<Components::TerrainGrass>(terrain);
    ASSERT_NE(reverted, nullptr);
    EXPECT_FLOAT_EQ(reverted->BladeHeight, 0.55f);
}

TEST(TerrainGrassRecipeRow, SaveWritesRoundTrippableGrassRecipeFile)
{
    TestUtils::ScopedTempDir tempDir(TestUtils::MakeUniqueTempDirectory("grass-recipe-row-save"));
    const std::filesystem::path saveTarget = tempDir.Path() / "SavedLook";

    ECS::World world;
    Editor::EditorChangeNotifications notifications;
    Editor::UndoRedoService undo;
    UIElement parent;
    const ECS::EntityHandle terrain = world.CreateEntity();
    Components::TerrainGrass authored{};
    authored.BladesPerSquareMeter = 72.0f;
    authored.BladeHeight = 0.42f;
    authored.TipColor = 0xFF337722u;
    world.AddComponentImmediate(terrain, authored);

    AddTerrainGrassRecipeRow(
        &parent, &world, terrain, &notifications, &undo, {},
        GrassRecipeDialogs{.SaveFile = [&saveTarget](const std::filesystem::path&) { return saveTarget; }});

    Button* saveBtn = FindButtonByText(parent, "Save Recipe...");
    ASSERT_NE(saveBtn, nullptr);
    saveBtn->TriggerClick();

    const std::filesystem::path expectedPath = tempDir.Path() / "SavedLook.grass";
    ASSERT_TRUE(std::filesystem::exists(expectedPath));

    Components::TerrainGrass loaded{};
    TerrainGrass::GrassRecipeMetadata meta{};
    std::string error;
    ASSERT_TRUE(TerrainGrass::LoadTerrainGrassRecipeFile(expectedPath, loaded, &meta, &error)) << error;
    EXPECT_EQ(meta.Name, "SavedLook");
    EXPECT_FLOAT_EQ(loaded.BladesPerSquareMeter, 72.0f);
    EXPECT_FLOAT_EQ(loaded.BladeHeight, 0.42f);
    EXPECT_EQ(loaded.TipColor, 0xFF337722u);
}

TEST(TerrainGrassRecipeRow, CancelledDialogsLeaveComponentUnchanged)
{
    ECS::World world;
    Editor::EditorChangeNotifications notifications;
    Editor::UndoRedoService undo;
    UIElement parent;
    const ECS::EntityHandle terrain = world.CreateEntity();
    Components::TerrainGrass authored{};
    authored.BladeHeight = 0.61f;
    world.AddComponentImmediate(terrain, authored);

    int refreshes = 0;
    AddTerrainGrassRecipeRow(
        &parent, &world, terrain, &notifications, &undo, [&refreshes]() { ++refreshes; },
        GrassRecipeDialogs{
            .SelectFile = [](const std::filesystem::path&) { return std::filesystem::path{}; },
            .SaveFile = [](const std::filesystem::path&) { return std::filesystem::path{}; },
        });

    ASSERT_NE(FindButtonByText(parent, "Load Recipe..."), nullptr);
    ASSERT_NE(FindButtonByText(parent, "Save Recipe..."), nullptr);
    FindButtonByText(parent, "Load Recipe...")->TriggerClick();
    FindButtonByText(parent, "Save Recipe...")->TriggerClick();

    EXPECT_EQ(refreshes, 0);
    EXPECT_EQ(undo.GetUndoCount(), 0u);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->BladeHeight, 0.61f);
}

TEST(TerrainGrassRecipeRow, QuickPickDropdownLoadsDiscoveredRecipeInOneUndoStep)
{
    TestUtils::ScopedTempDir tempDir(TestUtils::MakeUniqueTempDirectory("grass-recipe-quickpick"));
    {
        std::ofstream first(tempDir.Path() / "alpha_meadow.grass");
        first << R"({"name":"Alpha Meadow","bladeHeight":0.88,"bladesPerSquareMeter":55.0})";
    }
    {
        std::ofstream second(tempDir.Path() / "coastal_dune.grass");
        second << R"({"name":"Coastal Dune","bladeHeight":1.35,"bladesPerSquareMeter":28.0})";
    }

    ECS::World world;
    Editor::EditorChangeNotifications notifications;
    Editor::UndoRedoService undo;
    UIElement parent;
    const ECS::EntityHandle terrain = world.CreateEntity();
    Components::TerrainGrass initial{};
    initial.BladeHeight = 0.40f;
    world.AddComponentImmediate(terrain, initial);

    int refreshes = 0;
    AddTerrainGrassRecipeRow(
        &parent, &world, terrain, &notifications, &undo, [&refreshes]() { ++refreshes; },
        GrassRecipeDialogs{.SearchDirs = {tempDir.Path()}});

    Dropdown* quickPick = FindFirst<Dropdown>(parent);
    ASSERT_NE(quickPick, nullptr);
    quickPick->SetSelectedIndexWithoutNotify(0);
    EXPECT_EQ(quickPick->GetSelectedLabel(), "alpha_meadow");
    quickPick->SetSelectedIndexWithoutNotify(1);
    EXPECT_EQ(quickPick->GetSelectedLabel(), "coastal_dune");
    quickPick->SetSelectedIndexWithoutNotify(2);
    EXPECT_EQ(quickPick->GetSelectedIndex(), -1);

    quickPick->SetSelectedIndex(1);

    const auto* updated = world.GetComponent<Components::TerrainGrass>(terrain);
    ASSERT_NE(updated, nullptr);
    EXPECT_FLOAT_EQ(updated->BladeHeight, 1.35f);
    EXPECT_FLOAT_EQ(updated->BladesPerSquareMeter, 28.0f);
    EXPECT_EQ(refreshes, 1);
    EXPECT_EQ(undo.GetUndoCount(), 1u);

    undo.Undo();
    const auto* reverted = world.GetComponent<Components::TerrainGrass>(terrain);
    ASSERT_NE(reverted, nullptr);
    EXPECT_FLOAT_EQ(reverted->BladeHeight, 0.40f);
}

TEST(TerrainGrassRecipeRow, CopyPasteAndBeforeAfterToggleUseDialogHooks)
{
    ECS::World world;
    Editor::EditorChangeNotifications notifications;
    Editor::UndoRedoService undo;
    UIElement parent;
    const ECS::EntityHandle terrain = world.CreateEntity();
    Components::TerrainGrass initial{};
    initial.BladeHeight = 0.30f;
    initial.ClumpPull = 0.15f;
    world.AddComponentImmediate(terrain, initial);

    std::string clipboard;
    int refreshes = 0;
    GrassRecipeDialogs dialogs{};
    dialogs.SetClipboard = [&clipboard](const std::string& text) { clipboard = text; };
    dialogs.GetClipboard = [&clipboard]() { return clipboard; };

    AddTerrainGrassRecipeRow(
        &parent, &world, terrain, &notifications, &undo, [&refreshes]() { ++refreshes; }, dialogs);

    Button* copyBtn = FindButtonByText(parent, "Copy Recipe");
    Button* pasteBtn = FindButtonByText(parent, "Paste Recipe");
    Button* beforeBtn = FindButtonByText(parent, "Show Before");
    ASSERT_NE(copyBtn, nullptr);
    ASSERT_NE(pasteBtn, nullptr);
    ASSERT_NE(beforeBtn, nullptr);

    copyBtn->TriggerClick();
    EXPECT_FALSE(clipboard.empty());
    EXPECT_NE(clipboard.find("clumpPull"), std::string::npos);

    Components::TerrainGrass edited = initial;
    edited.BladeHeight = 0.72f;
    edited.ClumpPull = 0.68f;
    world.AddComponentImmediate(terrain, edited);

    beforeBtn->TriggerClick();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->BladeHeight, 0.30f);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->ClumpPull, 0.15f);

    beforeBtn->TriggerClick();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->BladeHeight, 0.72f);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->ClumpPull, 0.68f);

    pasteBtn->TriggerClick();
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->BladeHeight, 0.30f);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::TerrainGrass>(terrain)->ClumpPull, 0.15f);
    EXPECT_EQ(refreshes, 3);
}

TEST(TerrainGrassRecipeRow, ShippedRecipesDeclarePictureClassesAndDescriptions)
{
    const std::filesystem::path foliageDir =
        std::filesystem::path(GE_EDITOR_SOURCE_DIR) / "Assets/Examples/Foliage";
    ASSERT_TRUE(std::filesystem::is_directory(foliageDir));

    ECS::World world;
    Editor::EditorChangeNotifications notifications;
    Editor::UndoRedoService undo;
    UIElement parent;
    const ECS::EntityHandle terrain = world.CreateEntity();
    world.AddComponentImmediate(terrain, Components::TerrainGrass{});

    AddTerrainGrassRecipeRow(&parent, &world, terrain, &notifications, &undo, {},
                             GrassRecipeDialogs{.SearchDirs = {foliageDir}});

    Dropdown* quickPick = FindFirst<Dropdown>(parent);
    ASSERT_NE(quickPick, nullptr);
    EXPECT_EQ(quickPick->GetSelectedIndex(), -1);
    EXPECT_EQ(ShownText(*quickPick), "Choose recipe...");

    const std::pair<const char*, const char*> expected[] = {
        {"AlpineMeadow", "option-picture--grass-recipe-alpine-meadow"},
        {"CoastalStormGrass", "option-picture--grass-recipe-coastal-storm"},
        {"FrostveilTundra", "option-picture--grass-recipe-frostveil-tundra"},
        {"HighlandReed", "option-picture--grass-recipe-highland-reed"},
        {"HillsideTufts", "option-picture--grass-recipe-hillside-tufts"},
        {"WornTrailside", "option-picture--grass-recipe-worn-trailside"},
    };
    for (size_t index = 0; index < std::size(expected); ++index)
    {
        quickPick->SetSelectedIndexWithoutNotify(static_cast<int>(index));
        EXPECT_EQ(quickPick->GetSelectedLabel(), expected[index].first);
        UIElement* picture = ChildWithClass(*quickPick->GetHeaderContainer(), "dropdown-header-picture");
        ASSERT_NE(picture, nullptr) << "dropdown header shows picture for " << expected[index].first;
        EXPECT_TRUE(picture->HasClass(expected[index].second)) << expected[index].first;
    }
    quickPick->SetSelectedIndexWithoutNotify(static_cast<int>(std::size(expected)));
    EXPECT_EQ(quickPick->GetSelectedIndex(), -1);
    // Headless UIElement has no UIManager, so Dropdown defers instantiating DropdownPictureRow.uxml
    // until opened (live layout and descriptions are verified in the Editor UI). Here verify every
    // shipped option's label, header picture class, row count, and unselected state.
    const auto& rows = DropdownAccess::ItemRows(*quickPick);
    EXPECT_EQ(rows.size(), std::size(expected));
}
