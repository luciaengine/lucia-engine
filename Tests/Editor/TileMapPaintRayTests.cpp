#include "SceneView/TileMapPaintTool.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/TileMap/TileMapLayerRef.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECSModules/Rendering/Systems/TransformHierarchySystem.h"
#include "TileMap/TileMapAsset.h"
#include "TileMap/TileMapEditContext.h"
#include "TileMapECS/TileMapRuntimeStore.h"
#include "../TestTempDir.h"

#include <gtest/gtest.h>

#include <fstream>
#include <memory>

using namespace GameEngine;
using namespace GameEngine::Components;
using namespace GameEngine::Editor;
using namespace GameEngine::Mathematics;
using namespace GameEngine::TileMap;
using namespace GameEngine::TileMapECS;
using namespace GameEngine::Editor::SceneTools;

namespace
{

// A half-metre cell: a rounding of the pointer ray of a few centimetres moves a
// cell boundary, which is what the far poses below measure.
constexpr float kCellSize = 0.5f;
// The point a pointer ray aims at, inside cell (2, 3) of the layer: 2 cm past
// its min corner, so a ray that misses by a few centimetres leaves the cell.
constexpr Vector3 kAimOffset{2.0f * kCellSize + 0.02f, 3.0f * kCellSize + 0.02f, 0.0f};
// The eye 5 m above the aim point's cell, as a paint view sits over the map.
constexpr Vector3 kEyeOffset{0.3f, 0.4f, 5.0f};
// A map 3,000 km from the world origin: the frame a far world paints in.
const WorldPosition kFarMap{3000000.012, 2.0, 3000000.012};

class TileMapPaintRayTests : public testing::Test
{
protected:
    void SetUp() override
    {
        auto& engine = EngineCore::GetInstance();
        m_OwnEngine = !engine.IsInitialized();
        if (m_OwnEngine)
        {
            ApplicationConfig config{};
            config.AssetDirectory = ".";
            config.WorkspaceDirectory = ".";
            config.EnableEditor = true;
            ASSERT_TRUE(engine.Initialize(config));
        }
        m_OwnStore = !TileMapRuntimeStore::IsInitialized();
        if (m_OwnStore)
            TileMapRuntimeStore::Initialize();
        m_Root = TestUtils::MakeUniqueTempDirectory("tilemap_paint_ray");
        std::filesystem::create_directories(m_Root);
        m_MapGuid = GUID::Generate();
        TileMapAsset map(m_MapGuid, m_Root / "Map.tilemap");
        map.Data().CellWidth = kCellSize;
        map.Data().CellHeight = kCellSize;
        m_Layer = map.Data().AddLayer("Ground", TileMapLayerType::Tiles);
        Vector<uint8> bytes;
        ASSERT_TRUE(map.SaveToData(bytes));
        Write(m_Root / "Map.tilemap", bytes);
        ASSERT_TRUE(TileMapRuntimeStore::Get().LoadMapFromFile(m_MapGuid, m_Root / "Map.tilemap"));
        m_World = engine.EnsurePrimaryWorld();
        ASSERT_TRUE(m_World != nullptr);
    }

    void TearDown() override
    {
        if (m_OwnStore)
            TileMapRuntimeStore::Shutdown();
        if (m_OwnEngine)
            EngineCore::GetInstance().Shutdown();
        std::error_code ec;
        std::filesystem::remove_all(m_Root, ec);
    }

    /** The cell under a ray from `eye` to a cell's min corner plus 2 cm, with a map at `mapPos`. */
    void ResolveCell(const WorldPosition& mapPos, int32& outCellX, int32& outCellY)
    {
        ECS::Entity entity = m_World->Create(
            Transform::FromTRS(mapPos, Quaternion{}, Vector3(1.0f, 1.0f, 1.0f)));
        m_World->ProcessCommands();
        GameEngine::Engine::Renderer::TransformHierarchySystem hierarchy;
        hierarchy.Update(*m_World, 0.0f);
        Components::TileMapLayerRef reference{};
        reference.TileMap = Components::AssetRef<AssetType::TileMap>(m_MapGuid);
        reference.LayerId = m_Layer;
        m_World->AddComponentImmediate(entity.GetHandle(), reference);

        const WorldPosition eye = mapPos + kEyeOffset;
        const Mathematics::WorldRay ray{eye, (mapPos + kAimOffset - eye).Normalize()};
        auto context = std::make_shared<TileMapEditContext>();
        context->SetTarget(entity.GetHandle(), m_MapGuid, m_Layer);
        TileMapPaintTool tool;
        tool.SetEditContext(context);
        const TileMapPaintTarget target = tool.ResolveTarget();
        ASSERT_TRUE(target.Valid);
        EXPECT_TRUE(tool.CellAtRay(target, ray, outCellX, outCellY));
    }

    static void Write(const std::filesystem::path& path, const Vector<uint8>& bytes)
    {
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        ASSERT_TRUE(file.good());
    }

    ECS::World* m_World = nullptr;
    GUID m_MapGuid;
    uint32 m_Layer = 0;
    std::filesystem::path m_Root;
    bool m_OwnEngine = false;
    bool m_OwnStore = false;
};

TEST_F(TileMapPaintRayTests, TheCellUnderTheRayAtTheWorldOriginIsTheCellTheRayAimsAt)
{
    int32 cellX = -1;
    int32 cellY = -1;
    ResolveCell(WorldPosition{}, cellX, cellY);
    EXPECT_EQ(cellX, 2);
    EXPECT_EQ(cellY, 3);
}

TEST_F(TileMapPaintRayTests, TheCellUnderTheRayThreeMillionMetersOutIsTheCellTheRayAimsAt)
{
    int32 cellX = -1;
    int32 cellY = -1;
    ResolveCell(kFarMap, cellX, cellY);
    EXPECT_EQ(cellX, 2);
    EXPECT_EQ(cellY, 3);
}

} // namespace
