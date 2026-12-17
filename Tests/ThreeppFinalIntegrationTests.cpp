#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/ConvexDecomposition.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/ParticleRenderer.h"
#include "Components/Rendering/Particles.h"
#include "Components/Transform.h"
#include "Components/UI/UIDocument.h"
#include "Components/World/ConveyorBelt.h"
#include "Components/World/ConvexMeshCollider.h"
#include "Components/World/FlockAgent.h"
#include "Components/World/GranularEmitter.h"
#include "Components/World/RotorDownwash.h"
#include "Components/World/VesselWake.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/GameUI/GameUIHost.h"
#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"
#include "Engine/Physics/ConvexMeshColliderSystem.h"
#include "Engine/Physics/GranularSimulationSystem.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/World/ProceduralWorldSystems.h"
#include "FileSystem/FileReadQueue.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatLodAndSort.h"
#include "JobSystem/TaskHandle.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Ray.h"
#include "Particles/Rendering/ParticleExtraction.h"
#include "Physics/ClothSimulation.h"
#include "Physics/PhysicsBackend.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsAdvancedControls.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsAdvancedSyncSystem.h"
#include "Rendering/Camera/CameraOptics.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Particles/ParticleMediaGrid.h"
#include "Scene/SceneIO.h"
#include "UI/Controls/Button.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/UITargetSpace.h"
#include "UI/UIManager.h"
#include "UI/WorldSpaceUI.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace GameEngine;

namespace
{

std::unique_ptr<Rendering::IDevice> CreateHeadlessVkDevice()
{
    Rendering::DeviceDesc desc{};
    desc.preferredAPI = Rendering::GraphicsAPI::Vulkan;
    desc.enableDebugLayer = false;
    desc.enableSwapchain = false;
    auto dev = Rendering::DeviceFactory::CreateDevice(desc);
    if (!dev || !dev->Initialize(desc))
        return nullptr;
    return dev;
}

std::filesystem::path MakeTempSubdir(const char* prefix)
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / (std::string(prefix) + "_" + std::to_string(stamp));
    std::filesystem::create_directories(dir);
    return dir;
}

Mesh MakeConcaveLMesh()
{
    Mesh mesh;
    auto appendBox = [&mesh](const Mathematics::Vector3& bMin, const Mathematics::Vector3& bMax)
    {
        const uint32 base = static_cast<uint32>(mesh.Vertices.size());
        const Mathematics::Vector3 corners[8] = {
            {bMin.x, bMin.y, bMin.z}, {bMax.x, bMin.y, bMin.z},
            {bMax.x, bMax.y, bMin.z}, {bMin.x, bMax.y, bMin.z},
            {bMin.x, bMin.y, bMax.z}, {bMax.x, bMin.y, bMax.z},
            {bMax.x, bMin.y, bMax.z}, {bMax.x, bMax.y, bMax.z},
        };
        for (const auto& c : corners)
        {
            Vertex v{};
            v.Position[0] = c.x;
            v.Position[1] = c.y;
            v.Position[2] = c.z;
            v.Normal[0] = 0.0f;
            v.Normal[1] = 1.0f;
            v.Normal[2] = 0.0f;
            mesh.Vertices.push_back(v);
        }
        static constexpr uint32 kBoxTris[36] = {
            0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1,
            3, 2, 6, 3, 6, 7, 1, 5, 6, 1, 6, 2, 0, 3, 7, 0, 7, 4,
        };
        for (uint32 idx : kBoxTris)
            mesh.Indices.push_back(base + idx);
    };
    appendBox({0.0f, 0.0f, 0.0f}, {2.0f, 0.6f, 0.6f});
    appendBox({0.0f, 0.0f, 0.0f}, {0.6f, 2.0f, 0.6f});
    return mesh;
}

TEST(ThreeppFinalIntegrationTests, ViewRegistryStoresOpticsAndComputesStereoEyes)
{
    Engine::Renderer::ViewRegistry views;
    const Rendering::CameraId camId = views.AllocateCamera("StereoMain");
    ASSERT_NE(camId, 0u);

    Engine::Renderer::Camera cam;
    cam.params.Perspective = true;
    cam.params.FovY = 60.0f;
    cam.params.NearZ = 0.1f;
    cam.params.FarZ = 500.0f;
    cam.SetPose(Mathematics::Matrix4x4::Identity(), Mathematics::WorldPosition{10.0, 2.0, -4.0});
    views.SetCameraData(camId, cam.ToCameraData(16.0f / 9.0f), cam.ToCameraRanges());

    Rendering::LensDistortionParams lens{};
    lens.Enabled = true;
    lens.K1 = -0.22f;
    lens.K2 = 0.05f;
    Rendering::StereoCameraParams stereo{};
    stereo.Enabled = true;
    stereo.IpdMeters = 0.068f;
    stereo.ConvergenceMeters = 6.0f;
    views.SetCameraOptics(camId, lens, stereo);

    const auto* gotLens = views.FindCameraLensDistortion(camId);
    const auto* gotStereo = views.FindCameraStereo(camId);
    ASSERT_NE(gotLens, nullptr);
    ASSERT_NE(gotStereo, nullptr);
    EXPECT_TRUE(gotLens->Enabled);
    EXPECT_NEAR(gotLens->K1, -0.22f, 1.0e-5f);
    EXPECT_TRUE(gotStereo->Enabled);
    EXPECT_NEAR(gotStereo->IpdMeters, 0.068f, 1.0e-5f);

    Rendering::CameraData leftCam{};
    Rendering::CameraData rightCam{};
    ASSERT_TRUE(views.ComputeStereoEyeCameraData(camId, Rendering::StereoEye::Left, leftCam));
    ASSERT_TRUE(views.ComputeStereoEyeCameraData(camId, Rendering::StereoEye::Right, rightCam));
    const double eyeSeparation = std::abs(rightCam.Eye.X - leftCam.Eye.X);
    EXPECT_NEAR(eyeSeparation, 0.068, 1.0e-3);

    Mathematics::Vector3 rayOrigin{};
    Mathematics::Vector3 rayDir{};
    const float tanHalf = std::tan(Mathematics::ToRadians(30.0f));
    const Mathematics::Vector2 centerDistorted =
        Rendering::DistortScreenUv({0.75f, 0.25f}, 16.0f / 9.0f, tanHalf, lens);
    Rendering::UnprojectDistortedScreenUvToRay(
        centerDistorted, 16.0f / 9.0f, tanHalf, lens, Mathematics::Matrix4x4::Identity(), rayOrigin, rayDir);
    EXPECT_NEAR(rayDir.Length(), 1.0f, 1.0e-4f);
    EXPECT_GT(rayDir.x, 0.1f);
    EXPECT_GT(rayDir.y, 0.1f);
    EXPECT_GT(rayDir.z, 0.5f);
}

TEST(ThreeppFinalIntegrationTests, WorldSpaceUiSubmitsQuadAndRoutesRayPointer)
{
    UIRegistration::RegisterBuiltInControls();
    const std::filesystem::path dir = MakeTempSubdir("threepp_world_ui_test");
    JobSystem::WorkStealingThreadPool pool(1);
    FileSystem::FileReadQueue readQueue{pool};
    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(dir, &readQueue));

    const std::filesystem::path layoutPath = dir / "panel.uxml";
    {
        std::ofstream out(layoutPath);
        out << "<UXML><VisualElement id=\"panel\" style=\"width: 100%; height: 100%;\">"
               "<Button id=\"action-btn\" text=\"Click\" style=\"width: 100%; height: 100%;\" />"
               "</VisualElement></UXML>";
    }
    ASSERT_TRUE(assets.GetRegistry().RegisterAsset(layoutPath));
    const GUID layoutGuid = assets.GetRegistry().GetAssetGUID(layoutPath);
    ASSERT_FALSE(layoutGuid.IsNull());

    auto dev = CreateHeadlessVkDevice();
    Engine::Renderer::RenderServices renderServices;
    GameUIHost host(dev.get(), &assets, &pool);
    host.SetWorldSpaceRenderServices(&renderServices);

    ECS::World world(&pool);
    ECS::EntityHandle e = world.CreateEntity();
    Components::Transform xf{};
    xf.SetIdentity();
    xf.Position = Mathematics::WorldPosition{0.0, 0.0, 5.0};
    world.AddComponentImmediate(e, xf);

    Components::WorldTransform wt{};
    wt.Position = xf.Position;
    wt.Basis = xf.Basis;
    wt.Version = 1u;
    world.AddComponentImmediate(e, wt);

    Components::UIDocument doc{};
    doc.Layout.Set(layoutGuid);
    doc.RenderSpace = Components::UIRenderSpace::WorldSpace;
    doc.PanelWidthMeters = 2.0f;
    doc.PanelHeightMeters = 1.0f;
    doc.PixelsPerMeter = 400.0f;
    doc.WorldDoubleSided = true;
    world.AddComponentImmediate(e, doc);

    ASSERT_TRUE(host.SyncDocuments(&world));

    const auto quads = renderServices.GetWorldSpaceUIQuads(world.GetWorldId());
    ASSERT_EQ(quads.size(), 1u);
    EXPECT_NEAR(quads[0].WidthMeters, 2.0f, 1.0e-4f);
    EXPECT_EQ(quads[0].PixelWidth, 800u);
    EXPECT_EQ(quads[0].PixelHeight, 400u);

    const Mathematics::Ray3D centerHitRay{Mathematics::Vector3{0.0f, 0.0f, 0.0f},
                                          Mathematics::Vector3{0.0f, 0.0f, 1.0f}};
    EXPECT_TRUE(host.RouteWorldRayPointer(centerHitRay, true));
    EXPECT_TRUE(host.RouteWorldRayPointer(centerHitRay, false));

    const Mathematics::Ray3D missRay{Mathematics::Vector3{10.0f, 10.0f, 0.0f},
                                     Mathematics::Vector3{0.0f, 0.0f, 1.0f}};
    EXPECT_FALSE(host.RouteWorldRayPointer(missRay, false));

    host.SetWorldSpaceRenderServices(nullptr);
    renderServices.Shutdown();
    if (dev)
        dev->Shutdown();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(ThreeppFinalIntegrationTests, ParticleMediaBlackbodyAndGaussianSplatExtractionWork)
{
    const Mathematics::Vector3 warm = Rendering::ParticleMediaGrid::BlackbodyColorKelvin(2000.0f);
    const Mathematics::Vector3 cool = Rendering::ParticleMediaGrid::BlackbodyColorKelvin(8000.0f);
    EXPECT_GT(warm.x, warm.z);
    EXPECT_GT(cool.z, cool.x);
    EXPECT_GT(cool.z, warm.z);

    Rendering::ParticleMediaParams params{};
    params.ResX = 8u;
    params.ResY = 8u;
    params.ResZ = 8u;
    params.BoundsMin = Mathematics::Vector3{-2.0f, -2.0f, -2.0f};
    params.BoundsMax = Mathematics::Vector3{2.0f, 2.0f, 2.0f};
    Rendering::ParticleMediaGrid grid(params);
    EXPECT_NEAR(grid.TotalDensity(), 0.0f, 1.0e-6f);
    grid.SplatParticle(Mathematics::Vector3{0.0f, 0.0f, 0.0f}, 1.0f, 2.5f,
                       Mathematics::Vector3{0.2f, 0.1f, 0.0f}, 2400.0f);
    EXPECT_GT(grid.TotalDensity(), 0.0f);

    // GaussianSplatExtractionSystem end-to-end .sog file loading + RenderServices submission.
    GaussianSplatting::SplatCloud cloud;
    GaussianSplatting::SplatGaussian g{};
    g.Position = Mathematics::Vector3{0.0f, 1.0f, 0.0f};
    g.Scale = Mathematics::Vector3{0.1f, 0.1f, 0.1f};
    g.Opacity = 0.85f;
    g.ShDc = Mathematics::Vector3{0.5f, -0.2f, 0.1f};
    cloud.Splats.push_back(g);
    cloud.RecomputeBounds();
    const std::vector<uint8> sogBytes = GaussianSplatting::SaveSplatCloudToSog(cloud);
    ASSERT_FALSE(sogBytes.empty());

    const std::filesystem::path dir = MakeTempSubdir("threepp_splat_extract");
    const std::filesystem::path sogPath = dir / "sample.sog";
    {
        std::ofstream out(sogPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(sogBytes.data()),
                  static_cast<std::streamsize>(sogBytes.size()));
    }

    Engine::Renderer::RenderServices rs;
    ECS::World world;
    ECS::EntityHandle ent = world.CreateEntity();
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{1.0, 2.0, 3.0};
    wt.Version = 1u;
    world.AddComponentImmediate(ent, wt);

    Components::GaussianSplatRenderer splat{};
    std::snprintf(splat.AssetPath, sizeof(splat.AssetPath), "%s", sogPath.string().c_str());
    splat.OpacityScale = 0.9f;
    world.AddComponentImmediate(ent, splat);

    Engine::Renderer::GaussianSplatExtractionSystem sys(&rs);
    sys.Update(world, 0.016f);

    const auto subs = rs.GetWorldGaussianSplats(world.GetWorldId());
    ASSERT_EQ(subs.size(), 1u);
    ASSERT_NE(subs[0].Cloud, nullptr);
    EXPECT_EQ(subs[0].Cloud->Size(), 1u);
    EXPECT_NEAR(subs[0].OpacityScale, 0.9f, 1.0e-5f);

    rs.Shutdown();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(ThreeppFinalIntegrationTests, MaterialVariantOverrideResolvesActiveVariantMaterial)
{
    const GUID modelGuid = GUID::Generate();
    ModelAsset model(modelGuid, std::filesystem::path("variant_test.glb"));
    MaterialVariant varRed;
    varRed.Name = "RedPaint";
    varRed.MeshMaterialOverrides.emplace_back(0u, 3u);
    model.GetMaterialVariantsMutable().push_back(varRed);

    EXPECT_TRUE(Engine::Renderer::ResolveModelMaterialVariantOverride(model, modelGuid, 0u, 0u).IsNull());
    const GUID variant0 = Engine::Renderer::ResolveModelMaterialVariantOverride(model, modelGuid, 0u, 1u);
    EXPECT_FALSE(variant0.IsNull());
    EXPECT_TRUE(Engine::Renderer::ResolveModelMaterialVariantOverride(model, modelGuid, 1u, 1u).IsNull());
    EXPECT_TRUE(Engine::Renderer::ResolveModelMaterialVariantOverride(model, modelGuid, 0u, 2u).IsNull());

    auto dev = CreateHeadlessVkDevice();
    if (dev)
    {
        Rendering::MeshGPURegistry registry;
        registry.Initialize(dev.get());
        const Mesh mesh = MakeConcaveLMesh();
        const Rendering::MeshGPUHandle handle = registry.RegisterSubmesh(Rendering::MeshGPUKey{modelGuid, 0u}, mesh);
        ASSERT_TRUE(handle.IsValid());

        auto matState = std::make_shared<Rendering::ModelMaterialState>();
        const GUID defaultMat = GUID::Generate();
        matState->FollowMaterials.push_back(defaultMat);
        matState->VariantMaterials.push_back(std::vector<GUID>{variant0});
        registry.KeepModelMaterials(modelGuid, matState);

        Components::MeshRenderer mr{};
        mr.meshGpuHandleId = handle.id;
        mr.materialVariant = 1u;
        EXPECT_EQ(Engine::Renderer::DrawnMaterialGuid(registry, mr), variant0);
        mr.materialVariant = 0u;
        EXPECT_EQ(Engine::Renderer::DrawnMaterialGuid(registry, mr), defaultMat);

        registry.Shutdown();
        dev->Shutdown();
    }
}

TEST(ThreeppFinalIntegrationTests, PhysicsCompoundDecompositionAndProceduralWorldSystemsWork)
{
    // BuildConvexCompoundFromMesh creates a valid multi-part Jolt compound shape.
    {
        Physics::PhysicsWorldSettings settings{};
        settings.backend = Physics::PhysicsBackend::Jolt;
        Physics::PhysicsWorld world(settings, nullptr);

        const Mesh lMesh = MakeConcaveLMesh();
        const Physics::CompoundShapeDef compound = BuildConvexCompoundFromMesh(world, lMesh);
        EXPECT_GE(compound.children.size(), 1u);
        const Physics::ShapeHandle shape = world.CreateShape(compound);
        EXPECT_TRUE(shape.IsValid());
    }

    // Cloth CopyClothVertices + ProceduralWorldSystems (Flock, Downwash, Wake, Conveyor).
    PhysicsECS::PhysicsAdvancedSyncSystem::ClearRuntimeState();
    {
        ECS::World ecsWorld;
        Engine::WorldSystems::FlockUpdateSystem flockSys;
        Engine::WorldSystems::DownwashUpdateSystem downwashSys(nullptr);
        Engine::WorldSystems::VesselWakeSystem wakeSys(nullptr);
        Engine::WorldSystems::ConveyorBeltSystem beltSys;

        // Flock agents move when stepped.
        ECS::EntityHandle birdA = ecsWorld.CreateEntity();
        {
            Components::Transform xf{};
            xf.SetIdentity();
            xf.Position = Mathematics::WorldPosition{0.0, 5.0, 0.0};
            ecsWorld.AddComponentImmediate(birdA, xf);
            Components::FlockAgent agent{};
            agent.GroupId = 1u;
            agent.Velocity = Mathematics::Vector3{3.0f, 0.0f, 0.0f};
            ecsWorld.AddComponentImmediate(birdA, agent);
        }

        // Rotor downwash above cloth entity couples wind into ClothSurface.
        ECS::EntityHandle rotor = ecsWorld.CreateEntity();
        {
            Components::Transform xf{};
            xf.SetIdentity();
            xf.Position = Mathematics::WorldPosition{0.0, 6.0, 0.0};
            ecsWorld.AddComponentImmediate(rotor, xf);
            Components::WorldTransform wt{};
            wt.Position = xf.Position;
            wt.Version = 1u;
            ecsWorld.AddComponentImmediate(rotor, wt);
            ecsWorld.AddComponentImmediate(rotor, Components::RotorDownwash{});
        }

        ECS::EntityHandle clothEnt = ecsWorld.CreateEntity();
        {
            Components::Transform xf{};
            xf.SetIdentity();
            xf.Position = Mathematics::WorldPosition{0.0, 2.0, 0.0};
            ecsWorld.AddComponentImmediate(clothEnt, xf);
            Components::WorldTransform wt{};
            wt.Position = xf.Position;
            wt.Version = 1u;
            ecsWorld.AddComponentImmediate(clothEnt, wt);
            Components::ClothSurface cloth{};
            cloth.cols = 4u;
            cloth.rows = 4u;
            ecsWorld.AddComponentImmediate(clothEnt, cloth);
        }

        // Moving vessel wake advances position.
        ECS::EntityHandle vessel = ecsWorld.CreateEntity();
        {
            Components::Transform xf{};
            xf.SetIdentity();
            xf.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
            ecsWorld.AddComponentImmediate(vessel, xf);
            Components::VesselWake wake{};
            wake.Velocity = Mathematics::Vector3{4.0f, 0.0f, 0.0f};
            ecsWorld.AddComponentImmediate(vessel, wake);
        }

        // Conveyor belt transports cargo box inside its OBB.
        ECS::EntityHandle belt = ecsWorld.CreateEntity();
        {
            Components::Transform xf{};
            xf.SetIdentity();
            ecsWorld.AddComponentImmediate(belt, xf);
            Components::WorldTransform wt{};
            wt.Version = 1u;
            ecsWorld.AddComponentImmediate(belt, wt);
            Components::ConveyorBelt cb{};
            cb.DirectionLocal = Mathematics::Vector3{0.0f, 0.0f, 1.0f};
            cb.SpeedMps = 3.0f;
            cb.HalfExtents = Mathematics::Vector3{2.0f, 1.0f, 4.0f};
            ecsWorld.AddComponentImmediate(belt, cb);
        }
        ECS::EntityHandle cargo = ecsWorld.CreateEntity();
        {
            Components::Transform xf{};
            xf.SetIdentity();
            xf.Position = Mathematics::WorldPosition{0.0, 0.2, 0.0};
            ecsWorld.AddComponentImmediate(cargo, xf);
            Components::WorldTransform wt{};
            wt.Position = xf.Position;
            wt.Version = 1u;
            ecsWorld.AddComponentImmediate(cargo, wt);
        }

        flockSys.Update(ecsWorld, 0.05f);
        downwashSys.Update(ecsWorld, 0.05f);
        wakeSys.Update(ecsWorld, 0.05f);
        beltSys.Update(ecsWorld, 0.05f);

        PhysicsECS::PhysicsAdvancedSyncSystem advSync;
        advSync.Update(ecsWorld, 0.016f);

        EXPECT_GT(ecsWorld.GetComponent<Components::Transform>(birdA)->Position.X, 0.05);
        EXPECT_LT(ecsWorld.GetComponent<Components::ClothSurface>(clothEnt)->windY, -1.0f);
        EXPECT_NEAR(ecsWorld.GetComponent<Components::Transform>(vessel)->Position.X, 0.2, 1.0e-4);
        EXPECT_NEAR(ecsWorld.GetComponent<Components::Transform>(cargo)->Position.Z, 0.15, 1.0e-4);

        const auto* clothPtr = ecsWorld.GetComponent<Components::ClothSurface>(clothEnt);
        ASSERT_NE(clothPtr, nullptr);
        std::vector<Mathematics::Vector3> clothVerts;
        EXPECT_TRUE(PhysicsECS::PhysicsAdvancedSyncSystem::CopyClothVertices(clothPtr->clothRuntimeId, clothVerts));
        EXPECT_EQ(clothVerts.size(), 16u);
    }
    PhysicsECS::PhysicsAdvancedSyncSystem::ClearRuntimeState();
}

TEST(ThreeppFinalIntegrationTests, WorldSpaceUiDirtyTrackingAndLivePointerRoutingWork)
{
    UIRegistration::RegisterBuiltInControls();
    const std::filesystem::path dir = MakeTempSubdir("threepp_world_ui_dirty");
    JobSystem::WorkStealingThreadPool pool(1);
    FileSystem::FileReadQueue readQueue{pool};
    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(dir, &readQueue));

    const std::filesystem::path layoutPath = dir / "panel.uxml";
    {
        std::ofstream out(layoutPath);
        out << "<UXML><VisualElement id=\"panel\" style=\"width: 100%; height: 100%;\">"
               "<Button id=\"action-btn\" text=\"Click\" style=\"width: 100%; height: 100%;\" />"
               "</VisualElement></UXML>";
    }
    ASSERT_TRUE(assets.GetRegistry().RegisterAsset(layoutPath));
    const GUID layoutGuid = assets.GetRegistry().GetAssetGUID(layoutPath);
    ASSERT_FALSE(layoutGuid.IsNull());

    auto dev = CreateHeadlessVkDevice();
    if (!dev)
        GTEST_SKIP() << "Headless Vulkan device unavailable";

    Engine::Renderer::RenderServices rs;
    const Rendering::CameraId camId = rs.Views().AllocateCamera("WorldUICam");
    Engine::Renderer::Camera cam;
    cam.params.Perspective = true;
    cam.params.FovY = 60.0f;
    cam.params.NearZ = 0.1f;
    cam.params.FarZ = 100.0f;
    cam.SetPose(Mathematics::Matrix4x4::Identity(), Mathematics::WorldPosition{0.0, 0.0, 0.0});
    rs.Views().SetCameraData(camId, cam.ToCameraData(1.0f), cam.ToCameraRanges());

    GameUIHost host(dev.get(), &assets, &pool);
    host.SetWorldSpaceRenderServices(&rs);
    host.SetWorldSpaceCameraId(static_cast<uint32_t>(camId));

    ECS::World world(&pool);
    ECS::EntityHandle e = world.CreateEntity();
    Components::Transform xf{};
    xf.SetIdentity();
    xf.Position = Mathematics::WorldPosition{0.0, 0.0, 4.0};
    world.AddComponentImmediate(e, xf);
    Components::WorldTransform wt{};
    wt.Position = xf.Position;
    wt.Basis = xf.Basis;
    wt.Version = 1u;
    world.AddComponentImmediate(e, wt);
    Components::UIDocument doc{};
    doc.Layout.Set(layoutGuid);
    doc.RenderSpace = Components::UIRenderSpace::WorldSpace;
    doc.PanelWidthMeters = 4.0f;
    doc.PanelHeightMeters = 4.0f;
    doc.PixelsPerMeter = 200.0f;
    doc.WorldDoubleSided = true;
    world.AddComponentImmediate(e, doc);

    // Wait briefly for async .uxml asset load + layout binding before initial panel render.
    for (int poll = 0; poll < 50; ++poll)
    {
        ASSERT_TRUE(host.SyncDocuments(&world));
        if (host.FindElementById("action-btn") != nullptr)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_NE(host.FindElementById("action-btn"), nullptr);
    EXPECT_TRUE(host.HasWorldSpacePanels());
    const uint64_t bits = static_cast<uint64_t>(e.Bits());
    EXPECT_TRUE(host.IsWorldPanelDirty(bits));

    // Submitting RenderPanelFn & UpdateAndRender clears the panel dirty flag; subsequent idle SyncDocuments stays clean.
    const auto quads = rs.GetWorldSpaceUIQuads(world.GetWorldId());
    ASSERT_EQ(quads.size(), 1u);
    ASSERT_TRUE(static_cast<bool>(quads[0].RenderPanelFn));
    {
        Rendering::RenderGraph::RGResourcePool persistent(dev.get());
        Rendering::RenderGraph::RGTransientPool transient(dev.get());
        Rendering::RenderGraph::RGUploadRing ring(dev.get(), 2u, 64u * 1024u);
        Rendering::RenderGraph::RGFrame frame(dev.get(), &persistent, &transient, &ring);
        frame.BeginFrame(0u);
        Rendering::TextureDesc td{};
        td.width = 256u;
        td.height = 256u;
        td.depth = 1u;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget | Rendering::TextureUsage::ShaderResource);
        const auto hudTarget = frame.CreateTexture("WorldUiTest.Target", td);
        Rendering::TextureDesc panelTd = td;
        panelTd.width = quads[0].PixelWidth;
        panelTd.height = quads[0].PixelHeight;
        panelTd.debugName = "WorldUiTest.Panel";
        const auto panelTarget = frame.CreateTexture("WorldUiTest.Panel", panelTd);
        EXPECT_TRUE(quads[0].RenderPanelFn(frame, panelTarget));
        host.UpdateAndRender(frame, hudTarget, UI::UITargetSpace::LinearSdr(), 256u, 256u);
        frame.Execute();
        dev->WaitForIdle();
    }
    EXPECT_TRUE(host.SyncDocuments(&world));
    EXPECT_FALSE(host.IsWorldPanelDirty(bits));

    // Interactive mouse delivery at HUD center unprojects a world ray to the quad at z=4.
    bool clicked = false;
    if (auto* btn = dynamic_cast<Button*>(host.FindElementById("action-btn")))
    {
        btn->SetOnClick([&](UIEvent&) { clicked = true; });
    }
    host.OnMouseMove(Mathematics::Vector2{128.0f, 128.0f});
    EXPECT_TRUE(host.OnMouseButton(0, true, 0));
    EXPECT_TRUE(host.OnMouseButton(0, false, 0));
    EXPECT_TRUE(clicked);

    host.SetWorldSpaceRenderServices(nullptr);
    rs.Shutdown();
    dev->Shutdown();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(ThreeppFinalIntegrationTests, StereoCameraAppliesAndReleasesDualEyeViews)
{
    Engine::Renderer::RenderServices rs;
    const Rendering::CameraId primaryCamId = rs.Views().AllocateCamera("PrimaryStereoCam");
    ASSERT_NE(primaryCamId, 0u);

    Engine::Renderer::Camera cam;
    cam.params.Perspective = true;
    cam.params.FovY = 60.0f;
    cam.params.NearZ = 0.1f;
    cam.params.FarZ = 500.0f;
    cam.params.StereoEnabled = true;
    cam.params.StereoIpdMeters = 0.066f;
    cam.params.StereoConvergenceMeters = 8.0f;
    cam.SetPose(Mathematics::Matrix4x4::Identity(), Mathematics::WorldPosition{0.0, 2.0, -5.0});

    Engine::Renderer::StereoEyeViewsState stereo{};
    Engine::Renderer::ApplyStereoRigViews(
        rs, 1u, primaryCamId, cam, 1280u, 720u, stereo, Rendering::ViewPurpose::Game);
    ASSERT_NE(stereo.LeftCam, 0u);
    ASSERT_NE(stereo.RightCam, 0u);
    ASSERT_NE(stereo.LeftView, 0u);
    ASSERT_NE(stereo.RightView, 0u);

    const auto* leftData = rs.Views().FindCameraData(stereo.LeftCam);
    const auto* rightData = rs.Views().FindCameraData(stereo.RightCam);
    ASSERT_NE(leftData, nullptr);
    ASSERT_NE(rightData, nullptr);
    EXPECT_NEAR(std::abs(rightData->Eye.X - leftData->Eye.X), 0.066, 1.0e-3);

    Engine::Renderer::ReleaseStereoRigViews(rs, stereo);
    EXPECT_EQ(stereo.LeftCam, 0u);
    EXPECT_EQ(stereo.RightCam, 0u);
    EXPECT_EQ(stereo.LeftView, 0u);
    EXPECT_EQ(stereo.RightView, 0u);
    rs.Shutdown();
}

TEST(ThreeppFinalIntegrationTests, ParticleExtractionEmitsParticipatingMediaStampsWhenEnabled)
{
    auto dev = CreateHeadlessVkDevice();
    if (!dev)
        GTEST_SKIP() << "Headless Vulkan device unavailable";

    ECS::World world;
    Engine::Renderer::RenderServices rs;
    ASSERT_TRUE(rs.Initialize(dev.get()));
    const Rendering::CameraId camId = rs.Views().AllocateCamera("MediaCam");
    Engine::Renderer::Camera cam;
    cam.params.Perspective = true;
    cam.params.FovY = 60.0f;
    cam.params.NearZ = 0.1f;
    cam.params.FarZ = 100.0f;
    cam.SetPose(Mathematics::Matrix4x4::Identity(), Mathematics::WorldPosition{0.0, 0.0, -5.0});
    rs.Views().SetCameraData(camId, cam.ToCameraData(1.0f), cam.ToCameraRanges());
    const Rendering::ViewId viewId = rs.Views().AllocateView("MediaView", camId);
    ASSERT_NE(viewId, 0u);
    rs.Views().SetViewWorldId(viewId, world.GetWorldId());
    rs.Views().SetViewRenderLayerMask(viewId, Rendering::RenderLayerMask::All());
    rs.Views().SetViewActiveRenderPipeline(viewId, true);
    const uint64 worldId = world.GetWorldId();

    ECS::EntityHandle ent = world.CreateEntity();
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{1.0, 2.0, 3.0};
    wt.Version = 1u;
    world.AddComponentImmediate(ent, wt);

    Components::ParticleEmitter3D emitter{};
    emitter.Emitting = true;
    emitter.Amount = 64u;
    emitter.PrewarmSeconds = 0.0f;
    world.AddComponentImmediate(ent, emitter);

    Components::ParticleRenderer pr{};
    pr.EmitParticipatingMedia = true;
    pr.MediaDensityScale = 2.0f;
    pr.MediaTemperatureKelvin = 2800.0f;
    world.AddComponentImmediate(ent, pr);

    Particles::ParticleExtraction extraction;
    for (int step = 0; step < 5; ++step)
        extraction.Extract(world, worldId, &rs, 0.2f);

    const auto stamps = rs.GetWorldParticleMediaStamps(worldId);
    EXPECT_FALSE(stamps.empty());
    if (!stamps.empty())
    {
        EXPECT_NEAR(stamps[0].TemperatureKelvin, 2800.0f, 1.0e-3f);
        EXPECT_GT(stamps[0].Density, 0.0f);
    }
    rs.Shutdown();
    dev->Shutdown();
}

TEST(ThreeppFinalIntegrationTests, ConvexMeshColliderSystemWorksOnJoltAndBox3D)
{
    const Mesh lMesh = MakeConcaveLMesh();
    for (Physics::PhysicsBackend backend : {Physics::PhysicsBackend::Jolt, Physics::PhysicsBackend::Box3D})
    {
        Physics::PhysicsWorldSettings settings{};
        settings.backend = backend;
        Physics::PhysicsWorld physWorld(settings, nullptr);

        ECS::World ecsWorld;
        ECS::EntityHandle e = ecsWorld.CreateEntity();
        Components::Transform xf{};
        xf.SetIdentity();
        xf.Position = Mathematics::WorldPosition{0.0, 2.0, 0.0};
        ecsWorld.AddComponentImmediate(e, xf);
        Components::WorldTransform wt{};
        wt.Position = xf.Position;
        wt.Basis = xf.Basis;
        wt.Version = 1u;
        ecsWorld.AddComponentImmediate(e, wt);

        Components::PhysicsBody body{};
        body.motionType = Physics::MotionType::Dynamic;
        body.mass = 12.0f;
        ecsWorld.AddComponentImmediate(e, body);

        Components::ConvexMeshCollider col{};
        col.MaxHulls = 6u;
        col.Concavity = 0.06f;
        ecsWorld.AddComponentImmediate(e, col);

        Engine::PhysicsSystems::ConvexMeshColliderSystem sys;
        ASSERT_TRUE(sys.BuildOrAttachForEntity(ecsWorld, e, physWorld, &lMesh))
            << "Failed on backend " << Physics::PhysicsBackendName(backend);

        const auto* updatedCol = ecsWorld.GetComponent<Components::ConvexMeshCollider>(e);
        const auto* updatedBody = ecsWorld.GetComponent<Components::PhysicsBody>(e);
        ASSERT_NE(updatedCol, nullptr);
        ASSERT_NE(updatedBody, nullptr);
        EXPECT_FALSE(updatedCol->Dirty);
        EXPECT_NE(updatedCol->BuiltKey, 0u);
        EXPECT_TRUE(updatedBody->initialized);
        EXPECT_TRUE(updatedBody->shape.IsValid());
        EXPECT_TRUE(updatedBody->body.IsValid());
        EXPECT_GE(sys.GetCachedDecompositionCount(), 1u);
    }
}

TEST(ThreeppFinalIntegrationTests, GranularSimulationSystemStepsAndFeedsMediaOnJoltAndBox3D)
{
    for (Physics::PhysicsBackend backend : {Physics::PhysicsBackend::Jolt, Physics::PhysicsBackend::Box3D})
    {
        Physics::PhysicsWorldSettings settings{};
        settings.backend = backend;
        PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);

        ECS::World ecsWorld;
        Engine::Renderer::RenderServices rs;

        ECS::EntityHandle floorEnt = ecsWorld.CreateEntity();
        {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, -0.5, 0.0};
            wt.Version = 1u;
            ecsWorld.AddComponentImmediate(floorEnt, wt);
            Components::PhysicsCollider pc{};
            ecsWorld.AddComponentImmediate(floorEnt, pc);
            Components::BoxColliderShape box{};
            box.halfExtentsX = 10.0f;
            box.halfExtentsY = 0.5f;
            box.halfExtentsZ = 10.0f;
            ecsWorld.AddComponentImmediate(floorEnt, box);
        }

        ECS::EntityHandle emitterEnt = ecsWorld.CreateEntity();
        {
            Components::WorldTransform wt{};
            wt.Position = Mathematics::WorldPosition{0.0, 2.0, 0.0};
            wt.Version = 1u;
            ecsWorld.AddComponentImmediate(emitterEnt, wt);
            Components::GranularEmitter ge{};
            ge.GrainRadius = 0.06f;
            ge.EmitRate = 300.0f;
            ge.MaxGrains = 256u;
            ge.FloorY = 0.0f;
            ge.EmitMediaStamps = true;
            ecsWorld.AddComponentImmediate(emitterEnt, ge);
        }

        Engine::PhysicsSystems::GranularSimulationSystem sys(&rs);
        for (int i = 0; i < 30; ++i)
            sys.Update(ecsWorld, 1.0f / 60.0f);

        EXPECT_GT(sys.GetTotalGrainCount(), 0u);
        const auto* state = sys.FindEmitterState(static_cast<uint64>(emitterEnt.Bits()));
        ASSERT_NE(state, nullptr);
        for (const auto& pos : state->GetPositions())
            EXPECT_GE(pos.y, -0.07f);
        EXPECT_FALSE(rs.GetWorldParticleMediaStamps(ecsWorld.GetWorldId()).empty());

        rs.Shutdown();
        PhysicsECS::PhysicsWorldService::Shutdown();
    }
}

TEST(ThreeppFinalIntegrationTests, BakeSplatSurfaceMeshPopulatesLinearColor0AndPlanarUVs)
{
    GaussianSplatting::SplatCloud cloud;
    for (int z = -2; z <= 2; ++z)
    {
        for (int x = -2; x <= 2; ++x)
        {
            GaussianSplatting::SplatGaussian g{};
            g.Position = Mathematics::Vector3{static_cast<float>(x) * 0.12f, 0.0f, static_cast<float>(z) * 0.12f};
            g.Scale = Mathematics::Vector3{0.18f, 0.18f, 0.18f};
            g.Opacity = 0.95f;
            // Bright pure red in SH DC: 0.5 + shDc * 0.28209479 -> (1.0, 0.0, 0.0)
            g.ShDc = Mathematics::Vector3{1.77245385f, -1.77245385f, -1.77245385f};
            cloud.Splats.push_back(g);
        }
    }
    cloud.RecomputeBounds();

    SplatSurfaceBakeParams params{};
    params.VoxelSizeMeters = 0.08f;
    params.IsoDensity = 0.2f;
    const Mesh baked = BakeSplatSurfaceMesh(cloud, params);
    ASSERT_FALSE(baked.Vertices.empty());
    ASSERT_FALSE(baked.Indices.empty());
    ASSERT_EQ(baked.Color0.size(), baked.Vertices.size() * 4u);

    for (size_t i = 0; i < baked.Vertices.size(); ++i)
    {
        const float r = baked.Color0[i * 4u + 0u];
        const float g = baked.Color0[i * 4u + 1u];
        const float b = baked.Color0[i * 4u + 2u];
        EXPECT_GT(r, 0.7f);
        EXPECT_LT(g, 0.2f);
        EXPECT_LT(b, 0.2f);
        EXPECT_GE(baked.Vertices[i].TexCoords[0], 0.0f);
        EXPECT_LE(baked.Vertices[i].TexCoords[0], 1.0f);
        EXPECT_GE(baked.Vertices[i].TexCoords[1], 0.0f);
        EXPECT_LE(baked.Vertices[i].TexCoords[1], 1.0f);
    }

    // Verify SplatLodChain builds multi-level decimated clouds.
    GaussianSplatting::SplatCloud dense;
    for (int i = 0; i < 64; ++i)
    {
        GaussianSplatting::SplatGaussian g{};
        g.Position = Mathematics::Vector3{static_cast<float>(i % 8) * 0.05f,
                                          0.0f,
                                          static_cast<float>(i / 8) * 0.05f};
        g.Scale = Mathematics::Vector3{0.05f, 0.05f, 0.05f};
        g.Opacity = 0.8f;
        dense.Splats.push_back(g);
    }
    const GaussianSplatting::SplatLodChain chain = GaussianSplatting::BuildSplatLodChain(dense, 3u, 0.05f);
    ASSERT_GE(chain.Levels.size(), 2u);
    EXPECT_EQ(chain.Levels[0].Size(), 64u);
    EXPECT_LT(chain.Levels.back().Size(), chain.Levels[0].Size());
}

TEST(ThreeppFinalIntegrationTests, ShowcaseDemoSceneParsesCleanlyWithAllRequiredEntities)
{
#ifdef GE_REPO_SOURCE_DIR
    const std::filesystem::path scenePath = std::filesystem::path(GE_REPO_SOURCE_DIR) /
                                            "Apps" / "Editor" / "Assets" / "Examples" / "Scenes" /
                                            "ThreeppShowcaseDemo.scene";
#else
    const std::filesystem::path scenePath =
        std::filesystem::path("Apps/Editor/Assets/Examples/Scenes/ThreeppShowcaseDemo.scene");
#endif
    ASSERT_TRUE(std::filesystem::exists(scenePath)) << scenePath.string();
    const auto prepared = Scene::PrepareSceneFromFile(scenePath);
    ASSERT_NE(prepared, nullptr) << Scene::GetLastSceneIOError().message;
    const auto entities = Scene::DescribePreparedScene(*prepared);
    ASSERT_TRUE(entities.has_value());

    auto hasEntity = [&](std::string_view id)
    {
        for (const auto& info : *entities)
        {
            if (info.Id == id)
                return true;
        }
        return false;
    };
    EXPECT_TRUE(hasEntity("world_hud"));
    EXPECT_TRUE(hasEntity("media_emitter"));
    EXPECT_TRUE(hasEntity("showcase_vehicle"));
    EXPECT_TRUE(hasEntity("wind_cloth"));
    EXPECT_TRUE(hasEntity("rotor_wash"));
    EXPECT_TRUE(hasEntity("granular_chute"));
    EXPECT_TRUE(hasEntity("boids_alpha"));
    EXPECT_TRUE(hasEntity("wake_boat"));
    EXPECT_TRUE(hasEntity("conveyor_belt"));
    EXPECT_TRUE(hasEntity("convex_prop"));

    ECS::World world;
    const auto inst = Scene::ReadSceneInto(world, scenePath);
    ASSERT_TRUE(inst) << inst.Error->message;

    int vehicleCount = 0;
    world.Query<ECS::Read<Components::WheeledVehicle>>().Each(
        [&](ECS::EntityHandle, const Components::WheeledVehicle& veh)
        {
            EXPECT_EQ(veh.wheelCount, 4u);
            EXPECT_NEAR(veh.throttle, 0.25f, 1e-4f);
            ++vehicleCount;
        });
    EXPECT_EQ(vehicleCount, 1);

    int clothCount = 0;
    world.Query<ECS::Read<Components::ClothSurface>>().Each(
        [&](ECS::EntityHandle, const Components::ClothSurface& cloth)
        {
            EXPECT_EQ(cloth.cols, 8u);
            EXPECT_EQ(cloth.rows, 8u);
            EXPECT_TRUE(cloth.pinTopCorners);
            EXPECT_NEAR(cloth.windX, 1.5f, 1e-4f);
            ++clothCount;
        });
    EXPECT_EQ(clothCount, 1);
}

} // namespace
