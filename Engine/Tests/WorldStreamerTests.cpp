#include "Scene/WorldStreamer.h"

#include "ECS/World.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "TestTempDir.h"
#include "Types/Sha256.h"

#include <thread>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine::Scene
{
namespace
{
using namespace std::chrono_literals;

class WorldStreamerTest : public testing::Test
{
protected:
    TestUtils::ScopedTempDir Folder{TestUtils::MakeUniqueTempDirectory("BakedWorld")};
    const std::filesystem::path Catalog = Folder.Path() / "world.json";
    ECS::World World;
    JobSystem::WorkStealingThreadPool Pool{1};
    std::string Error;
    WorldStreamSettings Settings{.LoadRadius = 4, .KeepRadius = 7, .LookAheadSeconds = 1, .MaxPredictionMeters = 20,
                                 .MaxCells = 2, .MaxConcurrentReads = 1};

    void SetUp() override
    {
        nlohmann::json cells;
        for (const int offset : {0, 20, 40})
        {
            const auto name = "cell" + std::to_string(offset);
            const auto path = Folder.Path() / (name + ".scene");
            ASSERT_TRUE(FileSystem::ReplaceFileContents(path, "[scene name=\"Test\" version=1]\n[entity id=\"e\"]\n"
                                                          "Name.value = \"Cell\"\n"));
            ASSERT_TRUE(WriteSceneBinarySnapshot(path));
            ByteBuffer data;
            ASSERT_TRUE(ReadFileBytesShared(path.string() + ".snapshot", data));
            cells[name] = {{"bounds", {offset, 0, 0, offset + 1, 1, 1}},
                           {"sha256", Hashing::Sha256({reinterpret_cast<const char*>(data.Data()), data.Size()})}};
            ASSERT_TRUE(std::filesystem::remove(path));
        }
        ASSERT_TRUE(FileSystem::ReplaceFileContents(Catalog, nlohmann::json{{"format",1},{"cells",cells}}.dump()));
    }

    WorldStreamProgress Drain(WorldStreamer& stream, double x, double velocity = 0)
    {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        WorldStreamProgress progress;
        do
        {
            progress = stream.Update({x,0,0}, {velocity,0,0}, 1, 1ms);
            EXPECT_LE(progress.Operations, 1u);
            EXPECT_LE(progress.Reading, Settings.MaxConcurrentReads);
            if (!progress.Error.empty() || (progress.Resident == progress.Wanted && !progress.Staging && !progress.Reading))
                return progress;
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < deadline);
        ADD_FAILURE() << "Stream failed to converge";
        return progress;
    }
};

TEST_F(WorldStreamerTest, LoadsBakedCellsWithoutTextPredictsAndUnloadsOwnedEntities)
{
    const auto count = World.GetEntityCount();
    auto stream = WorldStreamer::Open(World, Pool, Catalog, Settings, Error);
    ASSERT_TRUE(stream) << Error;
    EXPECT_EQ(Drain(*stream, 0, 500).Resident, 2u);
    EXPECT_EQ(World.GetEntityCount(), count + 2);
    EXPECT_EQ(Drain(*stream, 7).Resident, 1u);
    EXPECT_EQ(Drain(*stream, 40).Resident, 1u);
    EXPECT_EQ(World.GetEntityCount(), count + 1);
    stream.reset();
    EXPECT_EQ(World.GetEntityCount(), count);
}

TEST_F(WorldStreamerTest, CancelsStaleRequestsAndRejectsMismatchedSnapshots)
{
    Settings.MaxCells = 1;
    auto stream = WorldStreamer::Open(World, Pool, Catalog, Settings, Error);
    ASSERT_TRUE(stream) << Error;
    EXPECT_EQ(stream->Update({}, {}, 0, 0us).Reading, 1u);
    ASSERT_TRUE(FileSystem::ReplaceFileContents(Folder.Path() / "cell20.scene.snapshot", "broken"));
    const auto failed = Drain(*stream, 20);
    EXPECT_FALSE(failed.Error.empty());
    EXPECT_EQ(World.GetEntityCount(), 0u);
    EXPECT_EQ(Drain(*stream, 40).Resident, 1u);
    World.Clear();
    EXPECT_FALSE(stream->Update({}, {}, 1, 1ms).Error.empty());
    stream.reset();
    EXPECT_EQ(World.GetEntityCount(), 0u);
}

TEST_F(WorldStreamerTest, InvalidBudgetOrCatalogNeverMutatesWorld)
{
    Settings.MaxCells = 0;
    EXPECT_FALSE(WorldStreamer::Open(World, Pool, Catalog, Settings, Error));
    Settings.MaxCells = 1;
    ASSERT_TRUE(FileSystem::ReplaceFileContents(Catalog, R"({"format":1,"cells":{"../bad":{}}})"));
    EXPECT_FALSE(WorldStreamer::Open(World, Pool, Catalog, Settings, Error));
    EXPECT_EQ(World.GetEntityCount(), 0u);
}
}
}
