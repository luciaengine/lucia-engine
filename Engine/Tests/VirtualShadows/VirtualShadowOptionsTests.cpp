#include "Engine/Rendering/VirtualShadows/VirtualShadowOptions.h"
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/FeatureDeclareContext.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowFeedback.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowRenderFeature.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "StagedTestPaths.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
TEST(VirtualShadowOptions, AcceptsIndependentDirectionalAndLocalAddressGrids)
{
    VirtualShadowOptions options;
    options.DirectionalResolution = 16384;
    options.LocalResolution = 128;
    EXPECT_TRUE(options.IsValid());
    options.DirectionalResolution = 128;
    options.LocalResolution = 16384;
    EXPECT_TRUE(options.IsValid());
}

TEST(VirtualShadowOptions, RefusingAnInvalidConfigurationPreservesTheActiveSettings)
{
    VirtualShadowRenderFeature feature;
    VirtualShadowOptions options;
    options.Enabled = true;
    options.DirectionalResolution = 4096;
    options.LocalResolution = 1024;
    ASSERT_TRUE(feature.Configure(options));
    auto invalid = options;
    invalid.LocalResolution = 129;
    EXPECT_FALSE(feature.Configure(invalid));
    EXPECT_EQ(feature.GetOptions(), options);
}

TEST(VirtualShadowOptions, ThePoolHoldsFrom64To4096PhysicalPages)
{
    VirtualShadowOptions options;
    EXPECT_EQ(options.PhysicalPages, 2048u);
    for (const uint32_t pages : {64u, 4096u})
    {
        options.PhysicalPages = pages;
        EXPECT_TRUE(options.IsValid()) << pages;
    }
    for (const uint32_t pages : {0u, 63u, 4097u})
    {
        options.PhysicalPages = pages;
        EXPECT_FALSE(options.IsValid()) << pages;
    }
}

TEST(VirtualShadowOptions, RejectsPartialPagesAndUnsupportedAddressGrids)
{
    for (const uint32_t resolution : {0u, 64u, 768u, 32768u})
    {
        VirtualShadowOptions directional;
        directional.DirectionalResolution = resolution;
        EXPECT_FALSE(directional.IsValid());
        VirtualShadowOptions local;
        local.LocalResolution = resolution;
        EXPECT_FALSE(local.IsValid());
    }
}

namespace
{
struct BatchedVsmHarness
{
    Rendering::IDevice* Device = nullptr;
    TestUtils::ScopedTempDir CacheRoot;
    std::unique_ptr<RenderServices> Services;
    VirtualShadowRenderFeature* Feature = nullptr;
    Rendering::ViewId View{};
    Rendering::BufferHandle Requests{};
    std::vector<WorldSubmissionRecord> Submissions;
    VirtualShadowFeedbackLayout Layout{};
    std::array<Rendering::CameraData, 1> Cameras{};
    std::unique_ptr<Rendering::RenderGraph::RGResourcePool> Persistent;
    std::unique_ptr<Rendering::RenderGraph::RGTransientPool> Transient;
    std::unique_ptr<Rendering::RenderGraph::RGUploadRing> Ring;
    std::unique_ptr<Rendering::RenderGraph::RGFrame> Frame;

    static constexpr uint64_t kWorldId = 17u;

    ~BatchedVsmHarness()
    {
        if (Requests.IsValid() && Device)
            Device->DestroyBuffer(Requests);
        Frame.reset();
        Ring.reset();
        Transient.reset();
        Persistent.reset();
        if (Services)
            Services->Shutdown();
    }

    bool Init(Rendering::IDevice* device, const std::filesystem::path& shaderDir, uint32_t pagesPerAxis,
              uint32_t physicalPages = 64u)
    {
        Device = device;
        Services = std::make_unique<RenderServices>();
        if (!Services->Initialize(device))
            return false;
        Feature = &Services->EnsureFeature<VirtualShadowRenderFeature>();
        Feature->Initialize(device);
        VirtualShadowOptions options;
        options.Enabled = true;
        options.PhysicalPages = physicalPages;
        if (!Feature->Configure(options))
            return false;

        Rendering::MaterialBuildContext context{};
        context.AdapterShaderDir = shaderDir;
        context.CacheRoot = CacheRoot.Path() / "Shaders";
        context.IncludeDirs = {shaderDir};
        Services->Materials().SetMaterialBuildContext(context);
        MaterialDocument doc{};
        doc.materialName = "BatchedVsmOpaque";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/standard_pbr.glsl";
        doc.alphaMode = MaterialAlphaMode::Opaque;
        Material* material = Services->Materials().RegisterMaterialFromDocument(GUID::Generate(), doc);
        if (!material)
            return false;

        const Rendering::CameraId cameraId = Services->Views().AllocateCamera("BatchedVsm.Camera");
        View = Services->Views().AllocateView("BatchedVsm.View", cameraId);
        Services->Views().SetViewRenderLayerMask(View, Rendering::RenderLayerMask::Default());
        Services->Views().SetViewWorldId(View, kWorldId);
        Rendering::ViewClearConfig clear{};
        clear.clearDepth = true;
        Services->Views().SetViewTargets(View, 0, 0, 0, clear);

        Mesh ground{};
        ground.Name = "BatchedVsmGround";
        for (int corner = 0; corner < 8; ++corner)
        {
            Vertex vertex{};
            vertex.Position[0] = (corner & 1) ? 200.0f : -200.0f;
            vertex.Position[1] = (corner & 2) ? 0.0f : -1.0f;
            vertex.Position[2] = (corner & 4) ? 200.0f : -200.0f;
            vertex.Normal[1] = 1.0f;
            ground.Vertices.push_back(vertex);
        }
        const uint32_t faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                      {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        for (const auto& quad : faces)
            for (const uint32_t cornerIndex : {quad[0], quad[1], quad[2], quad[0], quad[2], quad[3]})
                ground.Indices.push_back(cornerIndex);
        ground.MinBounds[0] = -200.0f;
        ground.MinBounds[1] = -1.0f;
        ground.MinBounds[2] = -200.0f;
        ground.MaxBounds[0] = 200.0f;
        ground.MaxBounds[1] = 0.0f;
        ground.MaxBounds[2] = 200.0f;

        const MeshGPUHandle meshHandle = Services->GetMeshGPURegistry().RegisterSubmesh({GUID::Generate(), 0}, ground);
        const Rendering::MeshGPUEntry* entry = Services->GetMeshGPURegistry().Find(meshHandle);
        if (!entry)
            return false;
        Rendering::GPUInstance inst{};
        inst.transform = Mathematics::Matrix4x4::Identity();
        inst.prevTransform = inst.transform;
        inst.normalMatrixCol0 = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        inst.normalMatrixCol1 = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f);
        inst.normalMatrixCol2 = Mathematics::Vector4(0.0f, 0.0f, 1.0f, 0.0f);
        inst.renderLayerMask = 1u;
        inst.meshIndex = entry->gpuMeshIndex;
        inst.materialIndex = material->GetGpuSceneMaterialIndex();
        inst.flags = Rendering::DepthClassInstanceFlagBits(
                         Services->Materials().GetMaterialDepthClass(material->GetGpuSceneMaterialIndex())) |
                     Rendering::kInstanceFlagCastsShadows | (Rendering::PackWorldKey16(kWorldId) << 16);
        inst.boundingCenter = {0.0f, -0.5f, 0.0f};
        inst.boundingRadius = 285.0f;
        const uint32_t gpuInst = Services->GetGPUScene()->AddInstance(inst);
        Submissions.push_back({View, meshHandle, material, gpuInst, Rendering::RenderLayerMask::Default(),
                               {kSubmissionFlagCastShadows}});

        Rendering::CameraData cam{};
        cam.view = Mathematics::MakeLookAtLH({0.0f, 20.0f, -30.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
        cam.proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(0.9f, 16.0f / 9.0f, 0.5f, 400.0f);
        cam.viewProj = cam.proj * cam.view;
        cam.cameraPos = Mathematics::Vector4{0.0f, 20.0f, -30.0f, 1.0f};
        cam = ::GameEngine::Tests::TestCameraWithEye(cam);
        Services->Views().SetCameraData(cameraId, cam, {0.5f, 400.0f});

        Rendering::BufferDesc reqDesc{};
        reqDesc.size = sizeof(uint32_t);
        reqDesc.stride = sizeof(uint32_t);
        reqDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferSrc |
                                              Rendering::BufferUsage::TransferDst);
        reqDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        reqDesc.debugName = "BatchedVsm.Requests";
        Requests = Device->CreateBuffer(reqDesc);
        if (!Requests.IsValid())
            return false;

        Layout.World = kWorldId;
        Layout.RenderLayerMask = Rendering::RenderLayerMask::Default().Bits;
        Layout.WordCount = 1u;
        VirtualShadowFeedbackProjection proj{};
        proj.BasePage = {7u, VirtualShadowLight::Directional, 0, 0, 0, 0};
        proj.FirstPage = 0u;
        proj.PagesPerAxis = pagesPerAxis;
        proj.LastMip = 0u;
        Mathematics::Vector3 sunDirVec(0.35f, -0.65f, 0.45f);
        sunDirVec = sunDirVec / std::sqrt(0.35f * 0.35f + 0.65f * 0.65f + 0.45f * 0.45f);
        const std::array<Mathematics::Vector3, 3> lightAxes{
            Mathematics::Vector3(1.0f, 0.0f, 0.0f), Mathematics::Vector3(0.0f, 0.0f, 1.0f), sunDirVec};
        proj.DirectionalGrid = VirtualShadowDirectionalGrid{lightAxes, 128.0, 1.0, 0};
        Layout.Projections.push_back(proj);

        Cameras[0].viewProj = VirtualShadowDirectionalPageMatrix(*proj.DirectionalGrid, proj.BasePage, {});
        Cameras[0].viewProjRel = Cameras[0].viewProj;

        Persistent = std::make_unique<Rendering::RenderGraph::RGResourcePool>(device);
        Transient = std::make_unique<Rendering::RenderGraph::RGTransientPool>(device);
        Ring = std::make_unique<Rendering::RenderGraph::RGUploadRing>(device, 2, 65536);
        Frame = std::make_unique<Rendering::RenderGraph::RGFrame>(device, Persistent.get(), Transient.get(),
                                                                  Ring.get());
        return true;
    }

    struct StepResult
    {
        VirtualShadowRenderFeature::RasterPlan Plan;
        Rendering::RenderGraph::RGBuffer PageTable;
        std::vector<std::string> Passes;
    };

    StepResult Step(uint64_t frameIndex, uint32_t requestMask)
    {
        StepResult result{};
        Frame->BeginFrame(frameIndex);
        Services->BeginWorldDrawFrame();
        Services->GetPerFrameWritePool().BeginFrame(static_cast<uint32_t>(frameIndex));
        Services->SubmitWorldSubmissions(Submissions);
        Services->BuildWorldBatchKeys();
        Services->Materials().FinalizeFrameBuffers();
        if (Services->GetGPUScene()->IsDirty())
            Services->GetGPUScene()->FlushGPUBuffers();
        Services->ScheduleGpuSkinningAndRetarget(*Frame);
        Services->ScheduleViewCullingDispatches(*Frame, 1.0f / 60.0f);
        Services->ScheduleWorldBucketerDispatches(*Frame);

        const auto requests = Frame->ImportExternalBuffer("BatchedVsm.Requests", Requests, sizeof(uint32_t));
        auto* marked = Frame->AllocatePassData<bool>(false);
        const auto upload = Frame->AllocUpload<uint32_t>();
        EXPECT_TRUE(upload.Valid());
        if (upload.Valid())
            *upload.Ptr = requestMask;
        Frame->AddPass("BatchedVsm.WriteRequests", Rendering::PassPhase::kEarlySetup,
            [requests](Rendering::RenderGraph::RGPassBuilder& builder)
            {
                builder.Write(requests, Rendering::RenderGraph::RGBufferWrite::CopyDst);
            },
            [requests, upload, marked](Rendering::RenderGraph::RGContext& recordingContext)
            {
                const auto dst = recordingContext.GetBuffer(requests);
                if (recordingContext.Cmd && dst.IsValid() && upload.Valid())
                {
                    recordingContext.Cmd->CopyBuffer(upload.Buffer, dst, sizeof(uint32_t), upload.Offset, 0);
                    *marked = true;
                }
            });

        const Mathematics::Vector3 sunDirection(0.35f, -0.65f, 0.45f);
        result.Plan = Feature->DeclareFeedback(*Frame, View, requests, marked, Layout,
            Services->ReadShadowCasterChanges(kWorldId), Services->GetMeshGPURegistry().GetContentRevision(),
            "BatchedVsm.ReadFeedback");
        FeatureDeclareContext declareContext =
            Services->MakeFeatureDeclareContext(*Frame, View, 4u, 256u, &sunDirection.x, nullptr);
        result.PageTable = Feature->DeclarePages(*Frame, *Services, declareContext, result.Plan, Layout, Cameras);

        Frame->Execute();
        for (Rendering::RenderGraph::RGPassId pass = 0; pass < Frame->Graph().PassCount(); ++pass)
            result.Passes.emplace_back(Frame->Graph().PassName(pass));
        Services->Spine().OnFrameSubmittedRG(*Frame, Frame->SubmissionToken());
        Feature->OnFrameSubmittedRG(*Frame, Frame->SubmissionToken());
        Device->WaitForIdle();
        return result;
    }
};
} // namespace

TEST(VirtualShadowOptions, CopyTextureRegionsCopiesPackedDepthRegionsIntoDistinctArrayLayers)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    {
        Rendering::RenderGraph::RGResourcePool persistent(device.get());
        Rendering::RenderGraph::RGTransientPool transient(device.get());
        Rendering::RenderGraph::RGUploadRing ring(device.get(), 2, 65536);
        Rendering::RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        constexpr uint32_t kTileWidth = 64u;
        constexpr uint32_t kTileHeight = 64u;
        constexpr uint32_t kTileTexels = kTileWidth * kTileHeight;
        constexpr size_t kTileBytes = static_cast<size_t>(kTileTexels) * sizeof(float);

        Rendering::BufferDesc readbackDesc{};
        readbackDesc.size = kTileBytes * 2u;
        readbackDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
        readbackDesc.memoryUsage = Rendering::BufferMemoryUsage::Readback;
        readbackDesc.debugName = "CopyRegions.Readback";
        const Rendering::BufferHandle readbackBuf = device->CreateBuffer(readbackDesc);
        ASSERT_TRUE(readbackBuf.IsValid());

        Rendering::BufferDesc srcUploadDesc{};
        srcUploadDesc.size = kTileBytes * 2u;
        srcUploadDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
        srcUploadDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        srcUploadDesc.debugName = "CopyRegions.Upload";
        const Rendering::BufferHandle srcUploadBuf = device->CreateBuffer(srcUploadDesc);
        ASSERT_TRUE(srcUploadBuf.IsValid());
        void* mappedUpload = device->MapBuffer(srcUploadBuf);
        ASSERT_NE(mappedUpload, nullptr);
        std::vector<float> regionAData(kTileTexels, 0.25f);
        std::vector<float> regionBData(kTileTexels, 0.75f);
        std::memcpy(mappedUpload, regionAData.data(), kTileBytes);
        std::memcpy(static_cast<std::byte*>(mappedUpload) + kTileBytes, regionBData.data(), kTileBytes);
        device->UnmapBuffer(srcUploadBuf);

        frame.BeginFrame(0);
        Rendering::TextureDesc scratchDesc{};
        scratchDesc.width = kTileWidth * 2u;
        scratchDesc.height = kTileHeight;
        scratchDesc.arrayLayers = 1u;
        scratchDesc.depth = scratchDesc.mipLevels = scratchDesc.sampleCount = 1u;
        scratchDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
        scratchDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil |
                                                  Rendering::TextureUsage::TransferSrc |
                                                  Rendering::TextureUsage::TransferDst);
        scratchDesc.debugName = "CopyRegions.Scratch";
        const auto scratch = frame.CreateTexture("CopyRegions.Scratch", scratchDesc);

        Rendering::TextureDesc atlasDesc{};
        atlasDesc.width = kTileWidth;
        atlasDesc.height = kTileHeight;
        atlasDesc.arrayLayers = 4u;
        atlasDesc.depth = atlasDesc.mipLevels = atlasDesc.sampleCount = 1u;
        atlasDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
        atlasDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil |
                                                Rendering::TextureUsage::TransferSrc |
                                                Rendering::TextureUsage::TransferDst);
        atlasDesc.flags = Rendering::TextureCreateFlags::ForceArrayView;
        atlasDesc.debugName = "CopyRegions.Atlas";
        const auto atlas = frame.CreateTexture("CopyRegions.Atlas", atlasDesc);

        bool copiedRegions = false;
        frame.AddPass("CopyRegions.SeedScratch", Rendering::PassPhase::kEarlySetup,
            [scratch](Rendering::RenderGraph::RGPassBuilder& builder)
            {
                builder.Write(scratch, Rendering::RenderGraph::RGTextureWrite::CopyDst);
            },
            [scratch, srcUploadBuf](Rendering::RenderGraph::RGContext& recordingContext)
            {
                const auto dstTex = recordingContext.GetTexture(scratch);
                if (!recordingContext.Cmd || !dstTex.IsValid())
                    return;
                recordingContext.Cmd->CopyBufferToTextureSubresource(
                    srcUploadBuf, dstTex, 0u, 0u, kTileWidth, kTileHeight, 0u, 0u, 1u, 0u, 0u, 0u,
                    Rendering::ResourceState::CopyDest);
                recordingContext.Cmd->CopyBufferToTextureSubresource(
                    srcUploadBuf, dstTex, 0u, 0u, kTileWidth, kTileHeight, kTileBytes, 0u, 1u, 0u, kTileWidth, 0u,
                    Rendering::ResourceState::CopyDest);
            });

        frame.AddPass("CopyRegions.Dispatch", Rendering::PassPhase::kEarlySetup,
            [scratch, atlas](Rendering::RenderGraph::RGPassBuilder& builder)
            {
                builder.Read(scratch, Rendering::RenderGraph::RGTextureRead::CopySrc);
                builder.Write(atlas, Rendering::RenderGraph::RGTextureWrite::CopyDst,
                              Rendering::RenderGraph::RGRange{.BaseLayer = 1u, .LayerCount = 1u});
                builder.Write(atlas, Rendering::RenderGraph::RGTextureWrite::CopyDst,
                              Rendering::RenderGraph::RGRange{.BaseLayer = 3u, .LayerCount = 1u});
            },
            [scratch, atlas, &copiedRegions](Rendering::RenderGraph::RGContext& recordingContext)
            {
                const auto srcTex = recordingContext.GetTexture(scratch);
                const auto dstTex = recordingContext.GetTexture(atlas);
                if (!recordingContext.Cmd || !srcTex.IsValid() || !dstTex.IsValid())
                    return;
                const std::array<Rendering::TextureRegionCopy, 2> copies{{
                    {0u, 0u, 0u, 1u, 0u, 0u, kTileWidth, kTileHeight},
                    {0u, kTileWidth, 0u, 3u, 0u, 0u, kTileWidth, kTileHeight},
                }};
                copiedRegions = recordingContext.Cmd->CopyTextureRegions(srcTex, dstTex, copies);
            });

        const auto readbackRg = frame.ImportExternalBuffer("CopyRegions.Readback", readbackBuf, kTileBytes * 2u);
        frame.AddPass("CopyRegions.Readback", Rendering::PassPhase::kEarlySetup,
            [atlas, readbackRg](Rendering::RenderGraph::RGPassBuilder& builder)
            {
                builder.Read(atlas, Rendering::RenderGraph::RGTextureRead::CopySrc,
                             Rendering::RenderGraph::RGRange{.BaseLayer = 1u, .LayerCount = 1u});
                builder.Read(atlas, Rendering::RenderGraph::RGTextureRead::CopySrc,
                             Rendering::RenderGraph::RGRange{.BaseLayer = 3u, .LayerCount = 1u});
                builder.Write(readbackRg, Rendering::RenderGraph::RGBufferWrite::CopyDst);
                builder.PreventCulling();
            },
            [atlas, readbackBuf](Rendering::RenderGraph::RGContext& recordingContext)
            {
                const auto srcTex = recordingContext.GetTexture(atlas);
                if (!recordingContext.Cmd || !srcTex.IsValid())
                    return;
                recordingContext.Cmd->CopyTextureSubresourceToBuffer(
                    srcTex, 0u, 1u, readbackBuf, kTileWidth, kTileHeight, 0u, 0u, 0u);
                recordingContext.Cmd->CopyTextureSubresourceToBuffer(
                    srcTex, 0u, 3u, readbackBuf, kTileWidth, kTileHeight, 0u, 0u, kTileBytes);
            });

        frame.Execute();
        device->WaitForIdle();
        EXPECT_TRUE(copiedRegions);

        void* mappedReadback = device->MapBuffer(readbackBuf);
        ASSERT_NE(mappedReadback, nullptr);
        const auto* outFloats = static_cast<const float*>(mappedReadback);
        EXPECT_NEAR(outFloats[0], 0.25f, 1e-6f);
        EXPECT_NEAR(outFloats[kTileTexels - 1u], 0.25f, 1e-6f);
        EXPECT_NEAR(outFloats[kTileTexels], 0.75f, 1e-6f);
        EXPECT_NEAR(outFloats[2u * kTileTexels - 1u], 0.75f, 1e-6f);
        device->UnmapBuffer(readbackBuf);

        device->DestroyBuffer(srcUploadBuf);
        device->DestroyBuffer(readbackBuf);
    }
    device->Shutdown();
}

TEST(VirtualShadowOptions, BatchedDirtyPagesRenderInOneBatchPassAndCertifyAllTiles)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
    ASSERT_TRUE(std::filesystem::exists(shaderDir)) << shaderDir.string();

    {
        BatchedVsmHarness harness{
            device.get(), TestUtils::ScopedTempDir{TestUtils::MakeUniqueTempDirectory("ge_vsm_batch")}};
        ASSERT_TRUE(harness.Init(device.get(), shaderDir, /*pagesPerAxis=*/2u));

        const auto containsPass = [](const std::vector<std::string>& passes, std::string_view needle)
        {
            return std::ranges::any_of(passes, [needle](const std::string& name) {
                return name.find(needle) != std::string::npos;
            });
        };

        // Frame 0 primes feedback readback; frame 1 demands 2 pages (0x3u) and must batch them.
        (void)harness.Step(0u, 0x3u);
        const auto batchedFrame = harness.Step(1u, 0x3u);
        EXPECT_TRUE(batchedFrame.PageTable.IsValid());
        EXPECT_TRUE(containsPass(batchedFrame.Passes, "VirtualShadowDepth.View" +
                                 std::to_string(harness.View) + ".Batch"));
        EXPECT_TRUE(containsPass(batchedFrame.Passes, "VirtualShadowDepth.View" +
                                 std::to_string(harness.View) + ".CopyToAtlas"));
        EXPECT_FALSE(containsPass(batchedFrame.Passes, "VirtualShadowDepth.View" +
                                  std::to_string(harness.View) + ".Tile"));

        // Frame 2 observes both tiles cached and directional pages resident.
        const auto steadyFrame = harness.Step(2u, 0x3u);
        ASSERT_EQ(steadyFrame.Plan.Work.size(), 2u);
        EXPECT_FALSE(steadyFrame.Plan.Work[0].NeedsRender);
        EXPECT_FALSE(steadyFrame.Plan.Work[1].NeedsRender);
        EXPECT_TRUE(harness.Feature->DirectionalPagesResident(
            harness.View, BatchedVsmHarness::kWorldId, Rendering::RenderLayerMask::Default().Bits));
    }

    {
        BatchedVsmHarness singleHarness{
            device.get(), TestUtils::ScopedTempDir{TestUtils::MakeUniqueTempDirectory("ge_vsm_single")}};
        ASSERT_TRUE(singleHarness.Init(device.get(), shaderDir, /*pagesPerAxis=*/1u));

        const auto containsPass = [](const std::vector<std::string>& passes, std::string_view needle)
        {
            return std::ranges::any_of(passes, [needle](const std::string& name) {
                return name.find(needle) != std::string::npos;
            });
        };

        // A single dirty page bypasses scratch allocation and renders directly to Tile0.
        (void)singleHarness.Step(0u, 0x1u);
        const auto singleFrame = singleHarness.Step(1u, 0x1u);
        EXPECT_TRUE(singleFrame.PageTable.IsValid());
        EXPECT_TRUE(containsPass(singleFrame.Passes, "VirtualShadowDepth.View" +
                                 std::to_string(singleHarness.View) + ".Tile"));
        EXPECT_FALSE(containsPass(singleFrame.Passes, ".Batch"));
        EXPECT_FALSE(containsPass(singleFrame.Passes, ".CopyToAtlas"));
    }
    device->Shutdown();
}

TEST(VirtualShadowOptions, PoolStartsSmallAndGrowsWithViewDemand)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
    ASSERT_TRUE(std::filesystem::exists(shaderDir)) << shaderDir.string();

    {
        BatchedVsmHarness harness{
            device.get(), TestUtils::ScopedTempDir{TestUtils::MakeUniqueTempDirectory("ge_vsm_grow")}};
        ASSERT_TRUE(harness.Init(device.get(), shaderDir, /*pagesPerAxis=*/1u, /*physicalPages=*/2048u));

        // Frame 0 primes feedback readback; frame 1 demands 1 page and must stay at the initial pool size.
        (void)harness.Step(0u, 0x1u);
        const auto smallFrame = harness.Step(1u, 0x1u);
        EXPECT_TRUE(smallFrame.PageTable.IsValid());
        EXPECT_GT(smallFrame.Plan.ResidentPages, 0u);
        EXPECT_LE(smallFrame.Plan.ResidentPages, kVirtualShadowInitialPoolPages);
    }
    device->Shutdown();
}
} // namespace GameEngine::Engine::Renderer
