#include "Scene/SceneIO.h"

#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Scene/SceneDoc.h"
#include "TestTempDir.h"
#include "Types/Sha256.h"

#include <algorithm>

#include <gtest/gtest.h>

namespace GameEngine
{
namespace
{

class SceneBinarySnapshotTest : public testing::Test
{
protected:
    const TestUtils::ScopedTempDir Folder{TestUtils::MakeUniqueTempDirectory("SceneBinarySnapshot")};
    const std::filesystem::path ScenePath = Folder.Path() / "Main.scene";
    const std::filesystem::path SnapshotPath = Folder.Path() / "Main.scene.snapshot";

    Scene::SceneReadResult Read() const
    {
        Scene::SceneReadOptions options;
        options.UseBinarySnapshot = true;
        return Scene::ReadSceneDocument(ScenePath, options);
    }
};

TEST_F(SceneBinarySnapshotTest, PreservesOrderedSceneDataAndRequiresOptIn)
{
    ASSERT_TRUE(FileSystem::ReplaceFileContents(ScenePath,
        "[scene name=\"Snapshot scene\" version=1 simulation_tick=15]\n"
        "[resource id=\"icon\" path=\"Textures/icon.png\"]\n"
        "[entity id=\"parent\"]\n"
        "Name.value = \"Parent\"\n"
        "[entity id=\"child\" parent=\"parent\"]\n"
        "Name.value = \"Child\"\n"
        "unread body line\n"
        "[hierarchy_ui]\n"
        "expanded = \"parent\"\n"
        "selection = \"child\"\n"
        "[editor_camera]\n"
        "pos_x = 123456.125\n"
        "pos_y = 0\n"
        "pos_z = 0\n"));

    const auto text = Scene::ReadSceneDocument(ScenePath);
    ASSERT_TRUE(text);
    ASSERT_TRUE(Scene::WriteSceneBinarySnapshot(ScenePath));
    EXPECT_FALSE(Scene::ReadSceneDocument(ScenePath).Timings.UsedBinarySnapshot);

    const auto binary = Read();
    ASSERT_TRUE(binary);
    EXPECT_TRUE(binary.Timings.UsedBinarySnapshot);
    ASSERT_EQ(binary.Document.FlatEntityCount(), 2u);
    EXPECT_EQ(binary.Document.Files->Scene.name, text.Document.Files->Scene.name);
    EXPECT_EQ(binary.Document.Files->Scene.simulationTick, 15u);
    const auto* expectedResource = text.Document.Files->Scene.resolvedResourcePaths.Find("icon");
    const auto* snapshotResource = binary.Document.Files->Scene.resolvedResourcePaths.Find("icon");
    ASSERT_NE(expectedResource, nullptr);
    ASSERT_NE(snapshotResource, nullptr);
    EXPECT_EQ(*snapshotResource, *expectedResource);
    const auto& child = binary.Document.Files->Scene.entities[1];
    EXPECT_EQ(child.parent, "parent");
    ASSERT_EQ(child.components.size(), 1u);
    EXPECT_EQ(child.components.front().originalName, "Name");
    EXPECT_EQ(child.components.front().props.front().second.value, "\"Child\"");
    EXPECT_EQ(child.unreadLines, text.Document.Files->Scene.entities[1].unreadLines);
    ASSERT_TRUE(binary.Document.HierarchyUi);
    EXPECT_EQ(binary.Document.HierarchyUi->selectionSceneEntityTagsOrdered,
              std::vector<std::string>{"child"});
    ASSERT_TRUE(binary.Document.EditorCamera);
    EXPECT_EQ(binary.Document.EditorCamera->Position.X, 123456.125);
}

TEST_F(SceneBinarySnapshotTest, RefusesSameSizeStaleSourceEvenWithSameWriteTime)
{
    ASSERT_TRUE(FileSystem::ReplaceFileContents(ScenePath, "[scene name=\"Old\" version=1]\n"));
    ASSERT_TRUE(Scene::WriteSceneBinarySnapshot(ScenePath));
    const auto timestamp = std::filesystem::last_write_time(ScenePath);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(ScenePath, "[scene name=\"New\" version=1]\n"));
    std::filesystem::last_write_time(ScenePath, timestamp);
    const auto read = Read();
    ASSERT_TRUE(read);
    EXPECT_FALSE(read.Timings.UsedBinarySnapshot);
    EXPECT_EQ(read.Document.Files->Scene.name, "New");
}

TEST_F(SceneBinarySnapshotTest, FallsBackOnCorruptionAndStillRequiresSource)
{
    ASSERT_TRUE(FileSystem::ReplaceFileContents(ScenePath, "[scene version=1]\n"));
    ASSERT_TRUE(Scene::WriteSceneBinarySnapshot(ScenePath));
    ByteBuffer file;
    ASSERT_TRUE(ReadFileBytesShared(SnapshotPath, file));
    ASSERT_GT(file.Size(), 8u);
    std::string corrupted(reinterpret_cast<const char*>(file.Data()), file.Size());
    corrupted.back() ^= 1;
    ASSERT_TRUE(FileSystem::ReplaceFileContents(SnapshotPath, corrupted));
    const auto read = Read();
    ASSERT_TRUE(read);
    EXPECT_FALSE(read.Timings.UsedBinarySnapshot);
    EXPECT_EQ(read.Document.Files->Scene.name, "Main");

    corrupted.resize(8);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(SnapshotPath, corrupted));
    const auto truncated = Read();
    ASSERT_TRUE(truncated);
    EXPECT_FALSE(truncated.Timings.UsedBinarySnapshot);

    ASSERT_TRUE(Scene::WriteSceneBinarySnapshot(ScenePath));
    ASSERT_TRUE(std::filesystem::remove(ScenePath));
    EXPECT_FALSE(Read());
}

TEST_F(SceneBinarySnapshotTest, RejectsMalformedPayloadEvenWithValidDigest)
{
    ASSERT_TRUE(FileSystem::ReplaceFileContents(ScenePath, "[scene version=1]\n"));
    ASSERT_TRUE(Scene::WriteSceneBinarySnapshot(ScenePath));
    ByteBuffer file;
    ASSERT_TRUE(ReadFileBytesShared(SnapshotPath, file));
    constexpr size_t headerSize = 72u;
    constexpr size_t payloadDigestOffset = 40u;
    ASSERT_GT(file.Size(), headerSize + 4);
    std::string contents(reinterpret_cast<const char*>(file.Data()), file.Size());
    std::fill_n(contents.begin() + headerSize, 4, static_cast<char>(0xFF));
    const auto digest = Hashing::Sha256(std::string_view(contents).substr(headerSize));
    std::copy(digest.begin(), digest.end(), contents.begin() + payloadDigestOffset);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(SnapshotPath, contents));

    const auto read = Read();
    ASSERT_TRUE(read);
    EXPECT_FALSE(read.Timings.UsedBinarySnapshot);
    EXPECT_EQ(read.Document.Files->Scene.name, "Main");
}

TEST_F(SceneBinarySnapshotTest, ComposedScenesRetainOrdinarySourceResolution)
{
    ASSERT_TRUE(FileSystem::ReplaceFileContents(Folder.Path() / "Shared.scene", "[scene version=1]\n"));
    ASSERT_TRUE(FileSystem::ReplaceFileContents(ScenePath,
        "[scene version=1]\n[include path=\"Shared.scene\"]\n"));
    EXPECT_FALSE(Scene::WriteSceneBinarySnapshot(ScenePath));
    EXPECT_FALSE(std::filesystem::exists(SnapshotPath));
    const auto read = Read();
    ASSERT_TRUE(read);
    EXPECT_FALSE(read.Timings.UsedBinarySnapshot);
    EXPECT_EQ(read.Document.Files->Scene.includedFiles.size(), 1u);
}

} // namespace
} // namespace GameEngine
