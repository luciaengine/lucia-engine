#include <gtest/gtest.h>

#include "Assets/AssetNameTruncation.h"
#include "Core/Engine.h"
#include "Editor/Settings/SettingsStore.h"
#include "UI/EditorTags.h"
#include "UI/SmartFolder/SmartFolder.h"
#include "Assets/AssetsDataProviders.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"

#include "../TestTempDir.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

class FakeVirtualLibrary final : public Editor::IEditorAssetsVirtualLibrary
{
public:
    explicit FakeVirtualLibrary(std::string id = "test_virtual_lib")
        : m_Id(std::move(id))
    {
    }

    std::string GetId() const override { return m_Id; }
    std::string GetLabel() const override { return "Test Virtual Library"; }
    std::string GetScheme() const override { return "testvlib://"; }

    std::vector<Editor::VirtualLibraryFolder> GetFolders() const override
    {
        return {
            {"species", "Trees & Plants", {}},
            {"materials", "Materials", {
                {"materials/wood", "Wood", {}},
                {"materials/bark", "Bark", {}},
            }},
        };
    }

    std::vector<Editor::VirtualLibraryItem> ListItems(std::string_view folderPath,
                                                      std::string_view /*searchQuery*/) const override
    {
        if (folderPath == "materials/bark")
        {
            return {
                {"testvlib://materials/item/bark_willow", "Bark Willow", "PBR Material", {}, {}, {}, {}, false},
                {"testvlib://materials/item/bark_bluegum", "Bark Bluegum", "PBR Material", {}, {}, {}, {}, false},
            };
        }
        return {};
    }

private:
    std::string m_Id;
};

class AssetsVirtualLibraryTest : public ::testing::Test
{
protected:
    TestUtils::ScopedTempDir m_Dir{TestUtils::MakeUniqueTempDirectory("assets-virtual-lib")};

    void TearDown() override
    {
        Editor::EditorAssetsVirtualLibraryRegistry::Get().UnregisterLibrary("test_virtual_lib");
    }
};

TEST_F(AssetsVirtualLibraryTest, PackagePresetsShareAUniqueScopedFolder)
{
    auto& registry = Editor::EditorAssetsVirtualLibraryRegistry::Get();
    const auto count = registry.GetPresetFolders().size();
    int opened = 0;
    Editor::EditorPresetFolder folder{"test-plans", "Plans", "test", {}};
    folder.Items.push_back({"loop", "Loop", "Short lap", "loop-image", "loop.png", [&] { ++opened; }});
    {
        auto registration = registry.RegisterPresetFolder(folder);
        auto duplicate = registry.RegisterPresetFolder(folder);
        const auto folders = registry.GetPresetFolders();
        ASSERT_EQ(folders.size(), count + 1);
        ASSERT_EQ(folders.back()->Items.size(), 1u);
        folders.back()->Items.front().Open();
        EXPECT_EQ(opened, 1);
    }
    EXPECT_EQ(registry.GetPresetFolders().size(), count);
}

TEST_F(AssetsVirtualLibraryTest, VirtualFoldersMatchAscendingListOrderAtEveryDepth)
{
    Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterLibrary(std::make_shared<FakeVirtualLibrary>());
    AssetsTreeDataProvider tree;
    tree.SetRootsFromDirectory(m_Dir.Path());
    tree.RefreshVirtualLibraries();
    const TreeId root = tree.FindVirtualLibraryNodeId("test_virtual_lib", "");
    const TreeId materials = tree.FindVirtualLibraryNodeId("test_virtual_lib", "materials");
    ASSERT_NE(root, 0u);
    ASSERT_NE(materials, 0u);
    EXPECT_STREQ(tree.GetLabel(tree.GetChildId(root, 0)), "Materials");
    EXPECT_STREQ(tree.GetLabel(tree.GetChildId(materials, 0)), "Bark");
}

TEST_F(AssetsVirtualLibraryTest, PresetDropsRequireProjectWideTagFilters)
{
    SmartFolder folder;
    EXPECT_TRUE(folder.VirtualDropError());
    folder.Filters.push_back({SmartFolderFilter::Type::Tag, "Red"});
    EXPECT_FALSE(folder.VirtualDropError());
    folder.DirectoryScope = "Assets/Models";
    EXPECT_TRUE(folder.VirtualDropError());
}

TEST_F(AssetsVirtualLibraryTest, MixedTagSelectionAddsToAllThenRemovesFromAll)
{
    EngineCore::GetInstance().SetWorkspaceRoot(m_Dir.Path());
    const std::vector<std::string> items{"testvlib://oak", "testvlib://pine"};
    ASSERT_TRUE(EditorTags::AddVirtualItemTags({items.front()}, {"Blue", "Red"}));
    ASSERT_TRUE(EditorTags::ToggleVirtualItemTag(items, "Red"));
    EditorTags::InvalidateVirtualItemTagsCache();
    EXPECT_EQ(EditorTags::GetVirtualItemTags(items.front()), "Blue,Red");
    EXPECT_EQ(EditorTags::GetVirtualItemTags(items.back()), "Red");
    ASSERT_TRUE(EditorTags::ToggleVirtualItemTag(items, "Red"));
    EditorTags::InvalidateVirtualItemTagsCache();
    EXPECT_EQ(EditorTags::GetVirtualItemTags(items.front()), "Blue");
    EXPECT_TRUE(EditorTags::GetVirtualItemTags(items.back()).empty());
}

TEST_F(AssetsVirtualLibraryTest, FailedTagWriteKeepsTheLastSavedSelection)
{
    EngineCore::GetInstance().SetWorkspaceRoot(m_Dir.Path());
    const std::vector<std::string> items{"testvlib://oak", "testvlib://pine"};
    ASSERT_TRUE(EditorTags::AddVirtualItemTags(items, {"Blue"}));
    const auto file = Editor::OpenProjectSettings(m_Dir.Path()).GetFilePath();
    const auto backup = m_Dir.Path() / "saved.json";
    std::filesystem::rename(file, backup);
    std::filesystem::create_directory(file);
    EXPECT_FALSE(EditorTags::ToggleVirtualItemTag(items, "Blue"));
    EXPECT_FALSE(EditorTags::AddVirtualItemTags(items, {"Red"}));
    for (const auto& uri : items)
        EXPECT_EQ(EditorTags::GetVirtualItemTags(uri), "Blue");
    std::filesystem::remove(file);
    std::filesystem::rename(backup, file);
    ASSERT_TRUE(EditorTags::AddVirtualItemTags(items, {"Green"}));
    EditorTags::InvalidateVirtualItemTagsCache();
    for (const auto& uri : items)
        EXPECT_EQ(EditorTags::GetVirtualItemTags(uri), "Blue,Green");
}

TEST_F(AssetsVirtualLibraryTest, RegistryLifecycleAndUriLookup)
{
    auto& reg = Editor::EditorAssetsVirtualLibraryRegistry::Get();
    int notifications = 0;
    auto sub = reg.SubscribeChanged([&notifications]() { ++notifications; });

    auto lib = std::make_shared<FakeVirtualLibrary>();
    reg.RegisterLibrary(lib);
    EXPECT_EQ(notifications, 1);
    EXPECT_NE(reg.FindById("test_virtual_lib"), nullptr);
    EXPECT_NE(reg.FindByUri("testvlib://materials/bark"), nullptr);
    EXPECT_TRUE(reg.IsVirtualUri("testvlib://materials/item/bark_willow"));
    EXPECT_FALSE(reg.IsVirtualUri("other://foo"));

    reg.UnregisterLibrary("test_virtual_lib");
    EXPECT_EQ(notifications, 2);
    EXPECT_EQ(reg.FindById("test_virtual_lib"), nullptr);
}

TEST_F(AssetsVirtualLibraryTest, TreeProviderExposesAndRemovesVirtualLibraryNodes)
{
    auto& reg = Editor::EditorAssetsVirtualLibraryRegistry::Get();
    reg.RegisterLibrary(std::make_shared<FakeVirtualLibrary>());

    AssetsTreeDataProvider tree;
    tree.SetRootsFromDirectory(m_Dir.Path());

    const TreeId rootId = tree.FindVirtualLibraryNodeId("test_virtual_lib", "");
    ASSERT_NE(rootId, 0u);
    EXPECT_TRUE(tree.IsVirtualLibraryNode(rootId));
    EXPECT_TRUE(tree.IsVirtualLibraryRoot(rootId));
    EXPECT_FALSE(tree.IsAssetsRoot(rootId));
    EXPECT_STREQ(tree.GetLabel(rootId), "Test Virtual Library");
    EXPECT_EQ(tree.GetChildCount(rootId), 2);

    const TreeId materialsId = tree.FindVirtualLibraryNodeId("test_virtual_lib", "materials");
    ASSERT_NE(materialsId, 0u);
    EXPECT_FALSE(tree.IsVirtualLibraryRoot(materialsId));
    EXPECT_FALSE(tree.IsAssetsRoot(materialsId));
    EXPECT_TRUE(tree.IsExpandable(materialsId));

    std::string libId;
    std::string folderPath;
    const TreeId barkId = tree.FindVirtualLibraryNodeId("test_virtual_lib", "materials/bark");
    ASSERT_NE(barkId, 0u);
    EXPECT_FALSE(tree.IsVirtualLibraryRoot(barkId));
    EXPECT_TRUE(tree.GetVirtualLibraryNodeInfo(barkId, libId, folderPath));
    EXPECT_EQ(libId, "test_virtual_lib");
    EXPECT_EQ(folderPath, "materials/bark");

    reg.UnregisterLibrary("test_virtual_lib");
    tree.RefreshVirtualLibraries();
    EXPECT_EQ(tree.FindVirtualLibraryNodeId("test_virtual_lib", ""), 0u);
}

TEST_F(AssetsVirtualLibraryTest, GridProviderLoadsVirtualItemsFiltersAndUpdatesThumbnails)
{
    AssetsGridDataProvider grid;
    std::vector<AssetsGridDataProvider::VirtualGridItem> items = {
        {"testvlib://materials/item/bark_willow", "Bark Willow", "PBR Material", {}, {}, {}, {}, false},
        {"testvlib://materials/item/cliff_side", "Cliff Side", "PBR Material", {}, {}, {}, {}, false},
    };
    grid.LoadVirtualItems(items, std::filesystem::path("testvlib://materials"));
    // ".." + 2 items
    ASSERT_EQ(grid.GetItemCount(), 3);

    const GridId willowId = grid.GetItemId(1);
    const std::string willowUri = grid.GetVirtualUri(willowId);
    EXPECT_FALSE(willowUri.empty());

    const std::filesystem::path fakeThumb = m_Dir.Path() / "bark_willow.tga";
    EXPECT_TRUE(grid.UpdateVirtualItemThumbnail("testvlib://materials/item/bark_willow", fakeThumb));

    bool foundThumb = false;
    for (int i = 0; i < grid.GetItemCount(); ++i)
    {
        const GridId id = grid.GetItemId(i);
        if (grid.GetVirtualUri(id) == "testvlib://materials/item/bark_willow")
            foundThumb = (grid.GetPath(id) == fakeThumb);
    }
    EXPECT_TRUE(foundThumb);

    grid.SetSearchQuery("cliff");
    ASSERT_EQ(grid.GetItemCount(), 2);
    EXPECT_TRUE(AssetsGridDataProvider::IsUpEntry(grid.GetItemId(0)));
    EXPECT_EQ(grid.GetVirtualUri(grid.GetItemId(1)), "testvlib://materials/item/cliff_side");
}

TEST_F(AssetsVirtualLibraryTest, ProceduralThumbnailKeepsItsUriAndRepaintsOnlyTheCompletedItem)
{
    AssetsGridDataProvider grid;
    AssetsListDataProvider list(&grid);
    AssetsGridDataProvider::VirtualGridItem tree{
        "presetlib://species/item/42:Oak", "Oak", "tree", {}, {}, {}, {}, false};
    const AssetsGridDataProvider::VirtualGridItem folder{
        "presetlib://objects/plants", "Trees & Plants", "Folder", {}, {}, {}, {}, true};

    grid.LoadVirtualItems({folder, tree});
    ASSERT_EQ(grid.GetItemCount(), 2);
    EXPECT_EQ(grid.GetPath(grid.GetItemId(0)), std::filesystem::path(folder.VirtualUri));
    const GridId id = grid.GetItemId(1);
    EXPECT_EQ(list.GetVirtualUri(id), tree.VirtualUri);
    EXPECT_TRUE(grid.GetPath(id).empty());
    EXPECT_TRUE(list.GetPath(id).empty());

    const auto version = grid.GetChangeVersion();
    tree.ThumbnailPath = m_Dir.Path() / "42.tga";
    ASSERT_TRUE(grid.UpdateVirtualItemThumbnail(tree.VirtualUri, tree.ThumbnailPath));
    EXPECT_EQ(grid.GetVirtualUri(id), tree.VirtualUri);
    EXPECT_EQ(list.GetPath(id), tree.ThumbnailPath);
    ListChangeSet changes;
    list.ConsumeChanges(version, changes);
    EXPECT_EQ(changes.Kind, ChangeSetKind::Subset);
    EXPECT_EQ(changes.Ids, std::vector<ListId>{id});

    grid.LoadVirtualItems({tree});
    ASSERT_EQ(grid.GetItemCount(), 1);
    EXPECT_EQ(grid.GetItemId(0), id);
    EXPECT_EQ(grid.GetPath(id), tree.ThumbnailPath);
    grid.SetSearchField(AssetsSearchField::Path);
    grid.SetSearchQuery("species/item/");
    EXPECT_EQ(list.GetItemCount(), 1);
}

namespace
{
bool IsValidUtf8(std::string_view s)
{
    for (size_t i = 0; i < s.size();)
    {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        if (b < 0x80u)
        {
            ++i;
            continue;
        }
        size_t need = 0;
        if ((b & 0xE0u) == 0xC0u && b >= 0xC2u)
            need = 1;
        else if ((b & 0xF0u) == 0xE0u)
            need = 2;
        else if ((b & 0xF8u) == 0xF0u && b <= 0xF4u)
            need = 3;
        else
            return false;
        if (i + need >= s.size())
            return false;
        for (size_t k = 1; k <= need; ++k)
        {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0u) != 0x80u)
                return false;
        }
        i += need + 1;
    }
    return true;
}

size_t CountUtf8Codepoints(std::string_view s)
{
    size_t count = 0;
    for (unsigned char b : s)
    {
        if ((b & 0xC0u) != 0x80u)
            ++count;
    }
    return count;
}
} // namespace

TEST_F(AssetsVirtualLibraryTest, MiddleTruncatePreservesUtf8CodepointsAndExtensions)
{
    const std::string_view samples[] = {
        "Bird\xE2\x80\x99s Nest Fern",
        "Hart\xE2\x80\x99s-tongue Fern",
        "Hall\xE2\x80\x99s T\xC5\x8Dtara",
        "Grandidier\xE2\x80\x99s Baobab",
        "Paran\xC3\xA1 Pine Tree",
        "A\xC3\xA7" "a\xC3\xAD Palm Tree",
    };
    for (std::string_view sample : samples)
    {
        for (size_t maxCps : {size_t{10}, size_t{12}, size_t{14}, size_t{16}})
        {
            const std::string truncated = MiddleTruncateAssetName(sample, maxCps, false);
            EXPECT_TRUE(IsValidUtf8(truncated)) << sample << " @ " << maxCps << " -> " << truncated;
            EXPECT_LE(CountUtf8Codepoints(truncated), maxCps) << sample << " @ " << maxCps;
            EXPECT_EQ(truncated.find("?"), std::string::npos);
            EXPECT_EQ(truncated.find("\xEF\xBF\xBD"), std::string::npos);
        }
    }

    const std::string file = MiddleTruncateAssetName("MyVeryLongFileName.png", 15, true);
    EXPECT_TRUE(IsValidUtf8(file));
    EXPECT_TRUE(file.ends_with(".png")) << file;
    EXPECT_LE(CountUtf8Codepoints(file), 15u);

    const std::string dottedVirtual = MiddleTruncateAssetName("St. John\xE2\x80\x99s Wort", 12, false);
    EXPECT_TRUE(IsValidUtf8(dottedVirtual));
    EXPECT_NE(dottedVirtual.find("..."), std::string::npos);
    EXPECT_LE(CountUtf8Codepoints(dottedVirtual), 12u);
}

TEST_F(AssetsVirtualLibraryTest, LoadFilesAndVirtualItemsPreservesMixedMetadataAndProjectPath)
{
    const std::filesystem::path realFile = m_Dir.Path() / "oak_bark.txt";
    {
        std::ofstream ofs(realFile);
        ofs << "bark";
    }
    const std::filesystem::path bakedFile = m_Dir.Path() / "english_oak.recipe.json";
    {
        std::ofstream ofs(bakedFile);
        ofs << "{}";
    }

    AssetsGridDataProvider grid;
    AssetsGridDataProvider::VirtualGridItem vItem{};
    vItem.VirtualUri = "testvlib://species/item/english_oak";
    vItem.Label = "English Oak";
    vItem.TypeKey = "Tree";
    vItem.ProjectAssetPath = bakedFile;
    vItem.SearchTags = "tree deciduous";
    vItem.IsDir = false;

    grid.LoadFilesAndVirtualItems({realFile}, {vItem}, nullptr);
    ASSERT_EQ(grid.GetItemCount(), 2);

    bool foundReal = false;
    bool foundVirtual = false;
    for (int i = 0; i < grid.GetItemCount(); ++i)
    {
        const GridId id = grid.GetItemId(i);
        const std::string vUri = grid.GetVirtualUri(id);
        if (vUri.empty())
        {
            foundReal = (grid.GetPath(id) == realFile);
        }
        else
        {
            foundVirtual = (vUri == vItem.VirtualUri);
            EXPECT_TRUE(grid.GetPath(id).empty());
            EXPECT_EQ(grid.GetProjectAssetPath(id), bakedFile);
            std::filesystem::file_time_type mtime{};
            EXPECT_TRUE(grid.TryGetLastWriteTime(id, mtime));
        }
    }
    EXPECT_TRUE(foundReal);
    EXPECT_TRUE(foundVirtual);

    grid.SetSearchQuery("deciduous");
    ASSERT_EQ(grid.GetItemCount(), 1);
    EXPECT_EQ(grid.GetVirtualUri(grid.GetItemId(0)), vItem.VirtualUri);
}

} // namespace
