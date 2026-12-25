#include <gtest/gtest.h>

#include "Assets/AssetsDataProviders.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"

#include "../TestTempDir.h"

#include <algorithm>
#include <filesystem>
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
            {"materials", "Materials", {
                {"materials/bark", "Bark", {}},
            }},
            {"species", "Trees & Plants", {}},
        };
    }

    std::vector<Editor::VirtualLibraryItem> ListItems(std::string_view folderPath,
                                                      std::string_view /*searchQuery*/) const override
    {
        if (folderPath == "materials/bark")
        {
            return {
                {"testvlib://materials/item/bark_willow", "Bark Willow", "PBR Material", {}, false},
                {"testvlib://materials/item/bark_bluegum", "Bark Bluegum", "PBR Material", {}, false},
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
    EXPECT_STREQ(tree.GetLabel(rootId), "Test Virtual Library");
    EXPECT_EQ(tree.GetChildCount(rootId), 2);

    std::string libId;
    std::string folderPath;
    const TreeId barkId = tree.FindVirtualLibraryNodeId("test_virtual_lib", "materials/bark");
    ASSERT_NE(barkId, 0u);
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
        {"testvlib://materials/item/bark_willow", "Bark Willow", "PBR Material", {}, false},
        {"testvlib://materials/item/cliff_side", "Cliff Side", "PBR Material", {}, false},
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

} // namespace
