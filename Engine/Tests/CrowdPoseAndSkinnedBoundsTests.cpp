#include <gtest/gtest.h>

#include "Animation/Compression/AnimationClipData.h"
#include "Animation/Skeleton/ClipChannelBones.h"
#include "Assets/AnimationClip.h"
#include "Assets/ClusterLOD/MeshletGeometry.h"
#include "ECSModules/Rendering/ClipStore.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/AnimationComputePass.h"
#include "Engine/Rendering/AnimationSampling.h"
#include "Engine/Rendering/BonePaletteLayout.h"
#include "Engine/Rendering/CrowdPoseBlendPass.h"
#include "Engine/Rendering/GPUAnimationDataStore.h"
#include "Engine/Rendering/SkinnedMeshletBoundsPass.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "TestDeviceHelper.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;
namespace RG = GameEngine::Rendering::RenderGraph;

namespace
{

constexpr uint32 kChainJointCount = 3u;
constexpr float kTolerance = 1e-4f;

uint32 CreateChainSkeleton()
{
    auto& store = SkeletonStore::Instance();
    const uint32 skeletonId = store.CreateSkeleton(kChainJointCount);
    auto* skeleton = store.Get(skeletonId);
    skeleton->BoneCount = kChainJointCount;
    skeleton->SkinJointCount = kChainJointCount;
    skeleton->Parent = {-1, 0, 1};
    skeleton->JointNodes = {0, 1, 2};
    skeleton->RestTranslation = {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    skeleton->RestRotation = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    skeleton->RestScale = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};

    const glm::mat4 identity(1.0f);
    skeleton->RestLocalMatrix.resize(kChainJointCount * 16u);
    skeleton->InverseBind.resize(kChainJointCount * 16u);
    for (uint32 i = 0u; i < kChainJointCount; ++i)
    {
        glm::mat4 local(1.0f);
        if (i > 0u)
            local = glm::translate(local, glm::vec3(0.0f, 1.0f, 0.0f));
        std::memcpy(&skeleton->RestLocalMatrix[i * 16u], glm::value_ptr(local), sizeof(glm::mat4));
        std::memcpy(&skeleton->InverseBind[i * 16u], glm::value_ptr(identity), sizeof(glm::mat4));
    }
    skeleton->MeshRootWorld = Mathematics::Matrix4x4::Identity();
    skeleton->SkeletonRootWorld = Mathematics::Matrix4x4::Identity();
    skeleton->ComputeTopologicalSort();
    return skeletonId;
}

AnimKeyframe MakeTransKey(float time, float x, float y, float z)
{
    AnimKeyframe k{};
    k.time = time;
    k.translation[0] = x;
    k.translation[1] = y;
    k.translation[2] = z;
    k.rotation[3] = 1.0f;
    k.scale[0] = k.scale[1] = k.scale[2] = 1.0f;
    return k;
}

AnimKeyframe MakeRotKey(float time, const glm::quat& q)
{
    AnimKeyframe k{};
    k.time = time;
    k.rotation[0] = q.x;
    k.rotation[1] = q.y;
    k.rotation[2] = q.z;
    k.rotation[3] = q.w;
    k.scale[0] = k.scale[1] = k.scale[2] = 1.0f;
    return k;
}

AnimChannel MakeChannel(uint32 boneIndex, AnimPath path, std::vector<AnimKeyframe> keys)
{
    AnimChannel ch{};
    ch.boneIndex = boneIndex;
    ch.path = path;
    ch.interp = AnimInterp::Linear;
    ch.keys = std::move(keys);
    return ch;
}

uint32 RegisterClip(std::vector<AnimChannel> channels)
{
    const GUID guid = GUID::Generate();
    auto clip = MakeShared<AnimationClip>(guid, std::filesystem::path("Synthetic://CrowdBlendTest"));
    clip->SetChannelsAndDurationForTest(std::move(channels), 1.0f);
    return ClipStore::Instance().RegisterRuntimeClip(guid, std::move(clip));
}

struct TRSPose
{
    std::array<glm::vec3, kChainJointCount> t{};
    std::array<glm::quat, kChainJointCount> r{};
    std::array<glm::vec3, kChainJointCount> s{};
};

TRSPose SampleClipTRS(const SkeletonData& skeleton, uint32 clipIndex, float time)
{
    TRSPose out{};
    for (uint32 i = 0u; i < kChainJointCount; ++i)
    {
        out.t[i] = glm::vec3(skeleton.RestTranslation[i * 3u + 0u],
                             skeleton.RestTranslation[i * 3u + 1u],
                             skeleton.RestTranslation[i * 3u + 2u]);
        out.r[i] = glm::quat(skeleton.RestRotation[i * 4u + 3u],
                             skeleton.RestRotation[i * 4u + 0u],
                             skeleton.RestRotation[i * 4u + 1u],
                             skeleton.RestRotation[i * 4u + 2u]);
        out.s[i] = glm::vec3(skeleton.RestScale[i * 3u + 0u],
                             skeleton.RestScale[i * 3u + 1u],
                             skeleton.RestScale[i * 3u + 2u]);
    }
    const auto clip = ClipStore::Instance().Get(clipIndex);
    const auto clipData = clip->GetRuntimeData();
    const auto channelBones = GameEngine::Animation::BindClipChannels(skeleton, clipData.get());
    for (size_t ci = 0; ci < clipData->Tracks().size(); ++ci)
    {
        const uint32 b = channelBones.Bones[ci];
        if (b >= kChainJointCount)
            continue;
        const auto& track = clipData->Tracks()[ci];
        Mathematics::Vector4 sampled{};
        if (!clipData->Sample(track, time, sampled))
            continue;
        if (track.Path == AnimPath::Translation)
            out.t[b] = glm::vec3(sampled.x, sampled.y, sampled.z);
        else if (track.Path == AnimPath::Rotation)
            out.r[b] = glm::normalize(glm::quat(sampled.w, sampled.x, sampled.y, sampled.z));
        else if (track.Path == AnimPath::Scale)
            out.s[b] = glm::vec3(sampled.x, sampled.y, sampled.z);
    }
    return out;
}

std::vector<glm::mat4> ComposeExpectedTwoClipSkinMatrices(const SkeletonData& skeleton,
                                                          uint32 clipA, float timeA, float wA,
                                                          uint32 clipB, float timeB, float wB)
{
    const TRSPose pA = SampleClipTRS(skeleton, clipA, timeA);
    const TRSPose pB = SampleClipTRS(skeleton, clipB, timeB);
    const float alpha = wB / (wA + wB);

    std::vector<glm::mat4> world(kChainJointCount, glm::mat4(1.0f));
    for (uint32 i = 0u; i < kChainJointCount; ++i)
    {
        const glm::vec3 t = glm::mix(pA.t[i], pB.t[i], alpha);
        const glm::quat r = glm::slerp(pA.r[i], pB.r[i], alpha);
        const glm::vec3 s = glm::mix(pA.s[i], pB.s[i], alpha);
        const glm::mat4 local = glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(r) * glm::scale(glm::mat4(1.0f), s);
        const int32 parent = skeleton.Parent[i];
        world[i] = (parent >= 0) ? (world[static_cast<size_t>(parent)] * local) : local;
    }
    return world;
}

glm::mat4 ReadPaletteMatrix(const std::vector<float>& packedRows, uint32 atlasSlot)
{
    float matFloats[16]{};
    BonePaletteLayout::UnpackRowsToMat4(&packedRows[atlasSlot * BonePaletteLayout::kFloatsPerBone], matFloats);
    glm::mat4 out(1.0f);
    std::memcpy(glm::value_ptr(out), matFloats, sizeof(matFloats));
    return out;
}

glm::mat4 ToGlm(const Mathematics::Matrix4x4& m)
{
    glm::mat4 out(1.0f);
    std::memcpy(glm::value_ptr(out), m.Data(), sizeof(float) * 16u);
    return out;
}

} // namespace

TEST(CrowdPoseBlendTest, TwoClipBlendMatchesCpuSlerpReference)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const uint32 skeletonId = CreateChainSkeleton();
    const SkeletonData* skeleton = SkeletonStore::Instance().Get(skeletonId);
    ASSERT_NE(skeleton, nullptr);

    const uint32 clipAId = RegisterClip({
        MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 0.0f, 0.0f, 0.0f), MakeTransKey(1.0f, 2.0f, 0.0f, 0.0f)}),
        MakeChannel(1, AnimPath::Rotation, {MakeRotKey(0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)), MakeRotKey(1.0f, glm::angleAxis(0.8f, glm::vec3(0.0f, 0.0f, 1.0f)))}),
    });
    const uint32 clipBId = RegisterClip({
        MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 0.0f, 1.0f, 0.0f), MakeTransKey(1.0f, 0.0f, 3.0f, 1.0f)}),
        MakeChannel(1, AnimPath::Rotation, {MakeRotKey(0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)), MakeRotKey(1.0f, glm::angleAxis(1.1f, glm::vec3(1.0f, 0.0f, 0.0f)))}),
    });

    GPUAnimationDataStore store;
    ASSERT_TRUE(store.Initialize(device.get()));
    store.BeginFrame(0);
    const uint32 skelGpu = store.EnsureSkeletonUploaded(skeletonId);
    const uint32 clipAGpu = store.EnsureClipUploaded(clipAId);
    const uint32 clipBGpu = store.EnsureClipUploaded(clipBId);
    ASSERT_NE(skelGpu, GPUAnimationDataStore::kNotUploaded);

    CrowdPoseBlendPass pass;
    ASSERT_TRUE(pass.Initialize(*device));
    pass.SetDataStore(&store);

    constexpr uint32 kInstanceCount = 3u;
    std::array<std::pair<float, float>, kInstanceCount> weights{{{1.0f, 0.0f}, {0.35f, 0.65f}, {0.0f, 1.0f}}};
    std::vector<GPUCrowdBlendInstance> instances(kInstanceCount);
    for (uint32 i = 0u; i < kInstanceCount; ++i)
    {
        instances[i].skeletonGPUIndex = skelGpu;
        instances[i].atlasOutputOffset = i * kChainJointCount;
        instances[i].flags = PackCrowdBlendFlags(2u);
        instances[i].clips[0] = {clipAGpu, 0.5f, weights[i].first, 0u};
        instances[i].clips[1] = {clipBGpu, 0.75f, weights[i].second, 0u};
    }

    const size_t atlasFloats = kInstanceCount * kChainJointCount * BonePaletteLayout::kFloatsPerBone;
    BufferDesc atlasDesc{};
    atlasDesc.size = atlasFloats * sizeof(float);
    atlasDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    atlasDesc.memoryUsage = BufferMemoryUsage::Readback;
    atlasDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle atlas = device->CreateBuffer(atlasDesc);
    ASSERT_TRUE(atlas.IsValid());

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer atlasRG = frame.ImportExternalBuffer("CrowdBlend.Atlas", atlas, atlasDesc.size);
    ASSERT_TRUE(pass.Declare(frame, instances, atlasRG));
    frame.MarkOutput(atlasRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<float> actualRows(atlasFloats);
    {
        void* p = device->MapBuffer(atlas);
        ASSERT_NE(p, nullptr);
        std::memcpy(actualRows.data(), p, atlasDesc.size);
        device->UnmapBuffer(atlas);
    }

    for (uint32 i = 0u; i < kInstanceCount; ++i)
    {
        const std::vector<glm::mat4> expected = ComposeExpectedTwoClipSkinMatrices(
            *skeleton, clipAId, 0.5f, weights[i].first, clipBId, 0.75f, weights[i].second);
        for (uint32 j = 0u; j < kChainJointCount; ++j)
        {
            const glm::mat4 got = ReadPaletteMatrix(actualRows, i * kChainJointCount + j);
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    EXPECT_NEAR(got[c][r], expected[j][c][r], kTolerance)
                        << "inst=" << i << " joint=" << j << " c=" << c << " r=" << r;
        }
    }

    pass.Shutdown();
    device->DestroyBuffer(atlas);
    store.Shutdown();
    device->Shutdown();
}

TEST(CrowdPoseBlendTest, FourClipBlendAndRootMotionLockZeroRootXZWhilePreservingY)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const uint32 skeletonId = CreateChainSkeleton();
    const SkeletonData* skeleton = SkeletonStore::Instance().Get(skeletonId);
    ASSERT_NE(skeleton, nullptr);

    const uint32 c0 = RegisterClip({MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 4.0f, 2.0f, -2.0f), MakeTransKey(1.0f, 4.0f, 2.0f, -2.0f)})});
    const uint32 c1 = RegisterClip({MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 8.0f, 4.0f, 6.0f), MakeTransKey(1.0f, 8.0f, 4.0f, 6.0f)})});
    const uint32 c2 = RegisterClip({MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, -2.0f, 6.0f, 4.0f), MakeTransKey(1.0f, -2.0f, 6.0f, 4.0f)})});
    const uint32 c3 = RegisterClip({MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 10.0f, 8.0f, 2.0f), MakeTransKey(1.0f, 10.0f, 8.0f, 2.0f)})});

    GPUAnimationDataStore store;
    ASSERT_TRUE(store.Initialize(device.get()));
    store.BeginFrame(0);
    const uint32 skelGpu = store.EnsureSkeletonUploaded(skeletonId);
    const uint32 g0 = store.EnsureClipUploaded(c0);
    const uint32 g1 = store.EnsureClipUploaded(c1);
    const uint32 g2 = store.EnsureClipUploaded(c2);
    const uint32 g3 = store.EnsureClipUploaded(c3);

    CrowdPoseBlendPass pass;
    ASSERT_TRUE(pass.Initialize(*device));
    pass.SetDataStore(&store);

    // Instance 0: unlocked 4-clip average; Instance 1: LockRootXZ preserves rest XZ (0,0) while keeping blended Y = 4.0.
    std::vector<GPUCrowdBlendInstance> instances(2u);
    for (uint32 i = 0u; i < 2u; ++i)
    {
        instances[i].skeletonGPUIndex = skelGpu;
        instances[i].atlasOutputOffset = i * kChainJointCount;
        instances[i].rootBoneIndex = 0u;
        instances[i].flags = PackCrowdBlendFlags(4u, i == 1u ? kCrowdBlendFlagLockRootXZ : kCrowdBlendFlagNone);
        instances[i].clips[0] = {g0, 0.5f, 2.0f, 0u};
        instances[i].clips[1] = {g1, 0.5f, 1.0f, 0u};
        instances[i].clips[2] = {g2, 0.5f, 0.5f, 0u};
        instances[i].clips[3] = {g3, 0.5f, 0.5f, 0u};
    }

    const size_t atlasFloats = 2u * kChainJointCount * BonePaletteLayout::kFloatsPerBone;
    BufferDesc atlasDesc{};
    atlasDesc.size = atlasFloats * sizeof(float);
    atlasDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    atlasDesc.memoryUsage = BufferMemoryUsage::Readback;
    atlasDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle atlas = device->CreateBuffer(atlasDesc);
    ASSERT_TRUE(atlas.IsValid());

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer atlasRG = frame.ImportExternalBuffer("CrowdBlend4.Atlas", atlas, atlasDesc.size);
    ASSERT_TRUE(pass.Declare(frame, instances, atlasRG));
    frame.MarkOutput(atlasRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<float> rows(atlasFloats);
    void* p = device->MapBuffer(atlas);
    ASSERT_NE(p, nullptr);
    std::memcpy(rows.data(), p, atlasDesc.size);
    device->UnmapBuffer(atlas);

    // Weighted sum / 4.0:
    // X = (2*4 + 1*8 + 0.5*(-2) + 0.5*10)/4 = (8+8-1+5)/4 = 5.0
    // Y = (2*2 + 1*4 + 0.5*6 + 0.5*8)/4 = (4+4+3+4)/4 = 3.75
    // Z = (2*(-2) + 1*6 + 0.5*4 + 0.5*2)/4 = (-4+6+2+1)/4 = 1.25
    const glm::mat4 rootUnlocked = ReadPaletteMatrix(rows, 0u);
    EXPECT_NEAR(rootUnlocked[3][0], 5.0f, kTolerance);
    EXPECT_NEAR(rootUnlocked[3][1], 3.75f, kTolerance);
    EXPECT_NEAR(rootUnlocked[3][2], 1.25f, kTolerance);

    const glm::mat4 rootLocked = ReadPaletteMatrix(rows, kChainJointCount);
    EXPECT_NEAR(rootLocked[3][0], 0.0f, kTolerance);
    EXPECT_NEAR(rootLocked[3][1], 3.75f, kTolerance);
    EXPECT_NEAR(rootLocked[3][2], 0.0f, kTolerance);

    pass.Shutdown();
    device->DestroyBuffer(atlas);
    store.Shutdown();
    device->Shutdown();
}

TEST(CrowdPoseBlendTest, VisibilityGateSkipsInvisibleCrowdRuntime)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const uint32 skeletonId = CreateChainSkeleton();
    const uint32 clipId = RegisterClip({MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 3.0f, 0.0f, 0.0f), MakeTransKey(1.0f, 3.0f, 0.0f, 0.0f)})});

    GPUAnimationDataStore store;
    ASSERT_TRUE(store.Initialize(device.get()));
    store.BeginFrame(0);
    const uint32 skelGpu = store.EnsureSkeletonUploaded(skeletonId);
    const uint32 clipGpu = store.EnsureClipUploaded(clipId);

    CrowdPoseBlendPass pass;
    ASSERT_TRUE(pass.Initialize(*device));
    pass.SetDataStore(&store);
    pass.SetRuntimeVisibility(true, 4u);

    constexpr float kSentinel = -99.0f;
    const size_t atlasFloats = 2u * kChainJointCount * BonePaletteLayout::kFloatsPerBone;
    BufferDesc atlasDesc{};
    atlasDesc.size = atlasFloats * sizeof(float);
    atlasDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    atlasDesc.memoryUsage = BufferMemoryUsage::Readback;
    atlasDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle atlas = device->CreateBuffer(atlasDesc);
    ASSERT_TRUE(atlas.IsValid());
    {
        void* p = device->MapBuffer(atlas);
        ASSERT_NE(p, nullptr);
        std::fill_n(static_cast<float*>(p), atlasFloats, kSentinel);
        device->UnmapBuffer(atlas);
    }

    const std::array<uint32, 4> visFlags{0u, 1u, 0u, 0u}; // runtime 1 visible, runtime 2 hidden
    BufferDesc visDesc{};
    visDesc.size = visFlags.size() * sizeof(uint32);
    visDesc.usage = static_cast<uint32>(BufferUsage::Storage);
    visDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle visBuf = device->CreateBuffer(visDesc);
    ASSERT_TRUE(visBuf.IsValid());
    {
        void* p = device->MapBuffer(visBuf);
        ASSERT_NE(p, nullptr);
        std::memcpy(p, visFlags.data(), visDesc.size);
        device->UnmapBuffer(visBuf);
    }

    std::vector<GPUCrowdBlendInstance> instances(2u);
    instances[0].skeletonGPUIndex = skelGpu;
    instances[0].atlasOutputOffset = 0u;
    instances[0].runtimeId = 1u;
    instances[0].flags = PackCrowdBlendFlags(1u);
    instances[0].clips[0] = {clipGpu, 0.5f, 1.0f, 0u};

    instances[1].skeletonGPUIndex = skelGpu;
    instances[1].atlasOutputOffset = kChainJointCount;
    instances[1].runtimeId = 2u;
    instances[1].flags = PackCrowdBlendFlags(1u);
    instances[1].clips[0] = {clipGpu, 0.5f, 1.0f, 0u};

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer atlasRG = frame.ImportExternalBuffer("CrowdVis.Atlas", atlas, atlasDesc.size);
    const RG::RGBuffer visRG = frame.ImportExternalBuffer("CrowdVis.Flags", visBuf, visDesc.size);
    ASSERT_TRUE(pass.Declare(frame, instances, atlasRG, visRG));
    frame.MarkOutput(atlasRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<float> rows(atlasFloats);
    void* p = device->MapBuffer(atlas);
    ASSERT_NE(p, nullptr);
    std::memcpy(rows.data(), p, atlasDesc.size);
    device->UnmapBuffer(atlas);

    EXPECT_NEAR(ReadPaletteMatrix(rows, 0u)[3][0], 3.0f, kTolerance);
    EXPECT_FLOAT_EQ(rows[kChainJointCount * BonePaletteLayout::kFloatsPerBone], kSentinel);

    pass.Shutdown();
    device->DestroyBuffer(visBuf);
    device->DestroyBuffer(atlas);
    store.Shutdown();
    device->Shutdown();
}

TEST(SkinnedMeshletBoundsTest, BuildSkinnedMeshletDescsSelectsTopFourBones)
{
    MeshletGeometry geom{};
    MeshletGeometry::Range r{};
    r.MinBounds = {-1.0f, -2.0f, -0.5f};
    r.MaxBounds = {1.5f, 2.5f, 0.75f};
    r.FirstVertex = 0u;
    r.VertexCount = 2u;
    geom.Ranges.push_back(r);
    geom.Vertices = {0u, 1u};

    // Vertex 0 & 1 weights reference 5 bones: 4(0.8), 2(0.5), 1(0.35), 3(0.25), 0(0.1).
    const std::array<std::array<uint32, 4>, 2> jIdx{{{4u, 2u, 1u, 0u}, {4u, 2u, 3u, 0u}}};
    const std::array<Mathematics::Vector4, 2> jWt{
        Mathematics::Vector4(0.4f, 0.25f, 0.35f, 0.0f),
        Mathematics::Vector4(0.4f, 0.25f, 0.25f, 0.1f),
    };

    const auto descs = BuildSkinnedMeshletDescs(geom, jIdx, jWt, 0.15f);
    ASSERT_EQ(descs.size(), 1u);
    EXPECT_EQ(descs[0].boneCount, 4u);
    EXPECT_EQ(descs[0].boneIndices[0], 4u);
    EXPECT_EQ(descs[0].boneIndices[1], 2u);
    EXPECT_EQ(descs[0].boneIndices[2], 1u);
    EXPECT_EQ(descs[0].boneIndices[3], 3u);
    EXPECT_FLOAT_EQ(descs[0].paddingRadius, 0.15f);
    EXPECT_FLOAT_EQ(descs[0].restMin[0], -1.0f);
    EXPECT_FLOAT_EQ(descs[0].restMax[1], 2.5f);
}

TEST(SkinnedMeshletBoundsTest, ComputeBoundsContainAllSkinnedCornersAndEnforceRawSync)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const uint32 skeletonId = CreateChainSkeleton();
    const uint32 clipA = RegisterClip({
        MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 2.0f, 0.0f, -1.0f), MakeTransKey(1.0f, 6.0f, 0.0f, -1.0f)}),
        MakeChannel(1, AnimPath::Rotation, {MakeRotKey(0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)), MakeRotKey(1.0f, glm::angleAxis(1.2f, glm::vec3(0.0f, 0.0f, 1.0f)))}),
    });
    const uint32 clipB = RegisterClip({
        MakeChannel(2, AnimPath::Translation, {MakeTransKey(0.0f, 0.0f, 2.5f, 0.0f), MakeTransKey(1.0f, -3.0f, 4.0f, 2.0f)}),
    });

    GPUAnimationDataStore store;
    ASSERT_TRUE(store.Initialize(device.get()));
    store.BeginFrame(0);
    const uint32 skelGpu = store.EnsureSkeletonUploaded(skeletonId);
    const uint32 clipAGpu = store.EnsureClipUploaded(clipA);
    const uint32 clipBGpu = store.EnsureClipUploaded(clipB);

    CrowdPoseBlendPass posePass;
    SkinnedMeshletBoundsPass boundsPass;
    ASSERT_TRUE(posePass.Initialize(*device));
    ASSERT_TRUE(boundsPass.Initialize(*device));
    posePass.SetDataStore(&store);

    // Three meshlets with 1, 2, and 3 bones respectively.
    std::vector<SkinnedMeshletDescGPU> descs(3u);
    descs[0] = {{-0.5f, -0.5f, -0.5f}, 1u, {0.5f, 0.5f, 0.5f}, 0.0f, {0u, 0u, 0u, 0u}};
    descs[1] = {{-0.4f, 0.5f, -0.4f}, 2u, {0.6f, 1.5f, 0.4f}, 0.05f, {0u, 1u, 0u, 0u}};
    descs[2] = {{-0.3f, 1.2f, -0.3f}, 3u, {0.4f, 2.2f, 0.3f}, 0.1f, {0u, 1u, 2u, 0u}};

    BufferDesc descBufInfo{};
    descBufInfo.size = descs.size() * sizeof(SkinnedMeshletDescGPU);
    descBufInfo.usage = static_cast<uint32>(BufferUsage::Storage);
    descBufInfo.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle descBuf = device->CreateBuffer(descBufInfo);
    ASSERT_TRUE(descBuf.IsValid());
    {
        void* p = device->MapBuffer(descBuf);
        ASSERT_NE(p, nullptr);
        std::memcpy(p, descs.data(), descBufInfo.size);
        device->UnmapBuffer(descBuf);
    }

    constexpr uint32 kReservedSlots = 1u;
    constexpr uint32 kInstances = 2u;
    constexpr uint32 kTotalOut = kInstances * 3u;
    const size_t atlasFloats = (kReservedSlots + kInstances * kChainJointCount) * BonePaletteLayout::kFloatsPerBone;
    BufferDesc atlasDesc{};
    atlasDesc.size = atlasFloats * sizeof(float);
    atlasDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    atlasDesc.memoryUsage = BufferMemoryUsage::Readback;
    atlasDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle atlas = device->CreateBuffer(atlasDesc);

    BufferDesc outDesc{};
    outDesc.size = kTotalOut * sizeof(SkinnedMeshletBoundsGPU);
    outDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    outDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle outBuf = device->CreateBuffer(outDesc);
    ASSERT_TRUE(atlas.IsValid() && outBuf.IsValid());

    std::vector<GPUCrowdBlendInstance> crowd(kInstances);
    crowd[0].skeletonGPUIndex = skelGpu;
    crowd[0].atlasOutputOffset = kReservedSlots;
    crowd[0].flags = PackCrowdBlendFlags(2u);
    crowd[0].clips[0] = {clipAGpu, 0.25f, 0.5f, 0u};
    crowd[0].clips[1] = {clipBGpu, 0.25f, 0.5f, 0u};

    crowd[1].skeletonGPUIndex = skelGpu;
    crowd[1].atlasOutputOffset = kReservedSlots + kChainJointCount;
    crowd[1].flags = PackCrowdBlendFlags(2u);
    crowd[1].clips[0] = {clipAGpu, 0.9f, 0.8f, 0u};
    crowd[1].clips[1] = {clipBGpu, 0.9f, 0.2f, 0u};

    std::vector<SkinnedMeshletWorkItemGPU> workItems(kInstances);
    workItems[0].worldMatrix = Mathematics::Matrix4x4::Translation({10.0f, -5.0f, 3.0f});
    workItems[0].atlasBoneOffset = kReservedSlots;
    workItems[0].firstMeshlet = 0u;
    workItems[0].meshletCount = 3u;
    workItems[0].outputOffset = 0u;

    workItems[1].worldMatrix = Mathematics::Matrix4x4::Translation({-20.0f, 4.0f, 12.0f}) *
                               Mathematics::MakeScale({2.0f, 1.5f, 2.0f});
    workItems[1].atlasBoneOffset = kReservedSlots + kChainJointCount;
    workItems[1].firstMeshlet = 0u;
    workItems[1].meshletCount = 3u;
    workItems[1].outputOffset = 3u;

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer atlasRG = frame.ImportExternalBuffer("BoundsTest.Atlas", atlas, atlasDesc.size);
    const RG::RGBuffer descsRG = frame.ImportExternalBuffer("BoundsTest.Descs", descBuf, descBufInfo.size);
    const RG::RGBuffer outRG = frame.ImportExternalBuffer("BoundsTest.Out", outBuf, outDesc.size);

    ASSERT_TRUE(posePass.Declare(frame, crowd, atlasRG));
    ASSERT_TRUE(boundsPass.Declare(frame, descsRG, workItems, atlasRG, outRG));
    frame.MarkOutput(atlasRG);
    frame.MarkOutput(outRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<float> rows(atlasFloats);
    std::vector<SkinnedMeshletBoundsGPU> actualBounds(kTotalOut);
    {
        void* pA = device->MapBuffer(atlas);
        void* pB = device->MapBuffer(outBuf);
        ASSERT_NE(pA, nullptr);
        ASSERT_NE(pB, nullptr);
        std::memcpy(rows.data(), pA, atlasDesc.size);
        std::memcpy(actualBounds.data(), pB, outDesc.size);
        device->UnmapBuffer(atlas);
        device->UnmapBuffer(outBuf);
    }

    // Verify every corner of every active bone-weighted linear-blend combination fits inside GPU bounds.
    for (uint32 instIdx = 0u; instIdx < kInstances; ++instIdx)
    {
        const glm::mat4 worldMat = ToGlm(workItems[instIdx].worldMatrix);
        for (uint32 m = 0u; m < 3u; ++m)
        {
            const SkinnedMeshletDescGPU& d = descs[m];
            const SkinnedMeshletBoundsGPU& b = actualBounds[instIdx * 3u + m];
            EXPECT_EQ(b.flags, 1u);

            const glm::vec3 sphereCenter(b.worldSphere[0], b.worldSphere[1], b.worldSphere[2]);
            const float sphereRadius = b.worldSphere[3];

            for (uint32 cornerBits = 0u; cornerBits < 8u; ++cornerBits)
            {
                const glm::vec3 restCorner(
                    (cornerBits & 1u) ? d.restMax[0] : d.restMin[0],
                    (cornerBits & 2u) ? d.restMax[1] : d.restMin[1],
                    (cornerBits & 4u) ? d.restMax[2] : d.restMin[2]);

                // Test pure bone corners and equal-weight blend across all meshlet bones.
                for (uint32 mode = 0u; mode <= d.boneCount; ++mode)
                {
                    glm::vec3 skinnedLocal(0.0f);
                    if (mode < d.boneCount)
                    {
                        const glm::mat4 skinMat = ReadPaletteMatrix(rows, workItems[instIdx].atlasBoneOffset + d.boneIndices[mode]);
                        skinnedLocal = glm::vec3(skinMat * glm::vec4(restCorner, 1.0f));
                    }
                    else
                    {
                        const float w = 1.0f / static_cast<float>(d.boneCount);
                        for (uint32 bi = 0u; bi < d.boneCount; ++bi)
                        {
                            const glm::mat4 skinMat = ReadPaletteMatrix(rows, workItems[instIdx].atlasBoneOffset + d.boneIndices[bi]);
                            skinnedLocal += w * glm::vec3(skinMat * glm::vec4(restCorner, 1.0f));
                        }
                    }

                    const glm::vec3 wp = glm::vec3(worldMat * glm::vec4(skinnedLocal, 1.0f));
                    EXPECT_GE(wp.x, b.worldMin[0] - kTolerance);
                    EXPECT_GE(wp.y, b.worldMin[1] - kTolerance);
                    EXPECT_GE(wp.z, b.worldMin[2] - kTolerance);
                    EXPECT_LE(wp.x, b.worldMax[0] + kTolerance);
                    EXPECT_LE(wp.y, b.worldMax[1] + kTolerance);
                    EXPECT_LE(wp.z, b.worldMax[2] + kTolerance);
                    EXPECT_LE(glm::distance(wp, sphereCenter), sphereRadius + d.paddingRadius + kTolerance);
                }
            }
        }
    }

    boundsPass.Shutdown();
    posePass.Shutdown();
    device->DestroyBuffer(outBuf);
    device->DestroyBuffer(atlas);
    device->DestroyBuffer(descBuf);
    store.Shutdown();
    device->Shutdown();
}

TEST(SkinnedMeshletBoundsTest, AnimationComputePassOrchestratesCrowdBlendAndSkinnedMeshletBoundsInOneFrame)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const uint32 skeletonId = CreateChainSkeleton();
    const uint32 clipA = RegisterClip({
        MakeChannel(0, AnimPath::Translation, {MakeTransKey(0.0f, 1.0f, 0.0f, 0.0f), MakeTransKey(1.0f, 5.0f, 0.0f, 0.0f)}),
    });
    const uint32 clipB = RegisterClip({
        MakeChannel(1, AnimPath::Translation, {MakeTransKey(0.0f, 0.0f, 3.0f, 0.0f), MakeTransKey(1.0f, 0.0f, 7.0f, 0.0f)}),
    });

    GPUAnimationDataStore store;
    ASSERT_TRUE(store.Initialize(device.get()));
    store.BeginFrame(0);
    const uint32 skelGpu = store.EnsureSkeletonUploaded(skeletonId);
    const uint32 clipAGpu = store.EnsureClipUploaded(clipA);
    const uint32 clipBGpu = store.EnsureClipUploaded(clipB);

    AnimationComputePass animPass;
    animPass.SetDataStore(&store);
    if (!animPass.InitializeAuxPasses(*device) || !animPass.IsCrowdPoseBlendReady() ||
        !animPass.IsSkinnedMeshletBoundsReady())
    {
        store.Shutdown();
        device->Shutdown();
        GTEST_SKIP() << "Aux crowd/bounds shaderpkg unavailable in this test environment";
    }

    const SkinnedMeshletDescGPU desc = {{-0.5f, -0.5f, -0.5f}, 2u, {0.5f, 0.5f, 0.5f}, 0.0f, {0u, 1u, 0u, 0u}};
    BufferDesc descBufInfo{};
    descBufInfo.size = sizeof(SkinnedMeshletDescGPU);
    descBufInfo.usage = static_cast<uint32>(BufferUsage::Storage);
    descBufInfo.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle descBuf = device->CreateBuffer(descBufInfo);
    ASSERT_TRUE(descBuf.IsValid());
    {
        void* p = device->MapBuffer(descBuf);
        ASSERT_NE(p, nullptr);
        std::memcpy(p, &desc, descBufInfo.size);
        device->UnmapBuffer(descBuf);
    }

    constexpr uint32 kReservedSlots = 1u;
    const size_t atlasFloats = (kReservedSlots + kChainJointCount) * BonePaletteLayout::kFloatsPerBone;
    BufferDesc atlasDesc{};
    atlasDesc.size = atlasFloats * sizeof(float);
    atlasDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    atlasDesc.memoryUsage = BufferMemoryUsage::Readback;
    atlasDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle atlas = device->CreateBuffer(atlasDesc);

    BufferDesc outDesc{};
    outDesc.size = sizeof(SkinnedMeshletBoundsGPU);
    outDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    outDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle outBuf = device->CreateBuffer(outDesc);
    ASSERT_TRUE(atlas.IsValid() && outBuf.IsValid());

    GPUCrowdBlendInstance crowdInst{};
    crowdInst.skeletonGPUIndex = skelGpu;
    crowdInst.atlasOutputOffset = kReservedSlots;
    crowdInst.flags = PackCrowdBlendFlags(2u);
    crowdInst.clips[0] = {clipAGpu, 0.5f, 0.5f, 0u};
    crowdInst.clips[1] = {clipBGpu, 0.5f, 0.5f, 0u};
    ASSERT_TRUE(store.TryAddCrowdBlendInstance(crowdInst));

    SkinnedMeshletWorkItemGPU workItem{};
    workItem.worldMatrix = Mathematics::Matrix4x4::Translation({2.0f, 1.0f, -1.0f});
    workItem.atlasBoneOffset = kReservedSlots;
    workItem.firstMeshlet = 0u;
    workItem.meshletCount = 1u;
    workItem.outputOffset = 0u;
    const std::array<SkinnedMeshletWorkItemGPU, 1> workItems{workItem};
    ASSERT_TRUE(store.EnqueueSkinnedMeshletBoundsDispatch(descBuf, outBuf, workItems));
    EXPECT_TRUE(store.HasPendingGPUAnimationWork());

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(0);
    const RG::RGBuffer atlasRG = frame.ImportExternalBuffer("AnimCompute.Atlas", atlas, atlasDesc.size);
    animPass.Declare(frame, atlasRG, {});
    frame.MarkOutput(atlasRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<float> rows(atlasFloats);
    SkinnedMeshletBoundsGPU actualBounds{};
    {
        void* pA = device->MapBuffer(atlas);
        void* pB = device->MapBuffer(outBuf);
        ASSERT_NE(pA, nullptr);
        ASSERT_NE(pB, nullptr);
        std::memcpy(rows.data(), pA, atlasDesc.size);
        std::memcpy(&actualBounds, pB, outDesc.size);
        device->UnmapBuffer(atlas);
        device->UnmapBuffer(outBuf);
    }

    EXPECT_EQ(actualBounds.flags, 1u);
    const glm::mat4 skinMat0 = ReadPaletteMatrix(rows, kReservedSlots + 0u);
    const glm::mat4 skinMat1 = ReadPaletteMatrix(rows, kReservedSlots + 1u);
    const glm::vec3 wp0 = glm::vec3(ToGlm(workItem.worldMatrix) * skinMat0 * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    const glm::vec3 wp1 = glm::vec3(ToGlm(workItem.worldMatrix) * skinMat1 * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_GE(wp0.x, actualBounds.worldMin[0] - kTolerance);
    EXPECT_LE(wp0.x, actualBounds.worldMax[0] + kTolerance);
    EXPECT_GE(wp1.y, actualBounds.worldMin[1] - kTolerance);
    EXPECT_LE(wp1.y, actualBounds.worldMax[1] + kTolerance);

    animPass.ShutdownAuxPasses();
    store.Shutdown();
    device->DestroyBuffer(outBuf);
    device->DestroyBuffer(atlas);
    device->DestroyBuffer(descBuf);
    device->Shutdown();
}
