#include "Engine/Rendering/CubeFaceCapture.h"

#include "Engine/Rendering/ProbeCaptureWorldPass.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "EnvironmentCubeFaces.h"
#include "RenderServicesDetail.h"

#include "Mathematics/Angle.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Camera/CameraDerivation.h"
#include "Rendering/Common/Frustum.h"
#include "Rendering/Core/CullingStrategy.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/ReverseZ.h"

#include <cstdlib>
#include <span>

namespace GameEngine::Engine::Renderer
{
using namespace GameEngine::Rendering;

namespace
{
constexpr float kFaceFieldOfView = Mathematics::ToRadians(90.0f);
static_assert(CubeFaceCapture::kFaceCount == kProbeFaceCount,
              "the probe-face cull index block is sized to the cube's face count");
static_assert(kEnvironmentCubeFaces.size() == CubeFaceCapture::kFaceCount);
} // namespace

// The view's culling: one fused CascadeCullingGroup per run of armed faces (faces 0-3 and 4-5 for all six, one face
// while a probe slices), each face a color slice at ProbeFaceCullingIndex(face).
class CubeFaceCapture::FaceCulling final : public ICullingStrategy
{
  public:
    explicit FaceCulling(const CubeFaceCapture& capture) : m_Capture(capture) {}
    void ScheduleCulling(const ViewCullingContext& context) override { m_Capture.ScheduleFaceCulling(context); }

  private:
    const CubeFaceCapture& m_Capture;
};

CubeFaceCapture::CubeFaceCapture(RenderServices& services)
    : m_Services(&services),
      m_Sky(services)
{
}

CubeFaceCapture::~CubeFaceCapture()
{
    if (m_ViewId != 0)
        m_Services->Views().ReleaseView(m_ViewId);
    if (m_CameraId != 0)
        m_Services->Views().ReleaseCamera(m_CameraId);
}

void CubeFaceCapture::EnsureView(const std::string& name)
{
    if (m_ViewId != 0)
        return;
    m_Name = name;
    m_CameraId = m_Services->Views().AllocateCamera((name + ".Camera").c_str());
    // OnDemand: the view costs nothing until an arm requests it. The camera turns to each face at declaration.
    m_ViewId = m_Services->Views().AllocateView(m_Name.c_str(), m_CameraId, ViewPurpose::UtilityCapture,
                                                ViewParticipation::OnDemand);
    m_Services->Views().SetViewActiveRenderPipeline(m_ViewId, false);
    m_Services->Views().SetViewSchedulesOwnScatter(m_ViewId);
    m_Services->Views().SetViewCullingStrategy(m_ViewId, std::make_shared<FaceCulling>(*this));
    m_Services->Views().SetViewRenderLayerMask(m_ViewId, m_Desc.Layers);
    m_Services->Views().SetViewWorldId(m_ViewId, m_Desc.WorldId);
    // Six faces cull in a group of four views and a group of two. The scene asks for the four-view culling pipeline
    // itself; ask for the last group's now.
    if (GPUScene* scene = m_Services->GetGPUScene())
        scene->RequestCascadeCullingPipeline(kFaceCount % kMaxCullingViewsPerDispatch);
}

void CubeFaceCapture::Arm(const CubeFaceCaptureDesc& desc, uint32_t faceMask)
{
    if (m_ViewId == 0)
        return;
    m_Desc = desc;
    m_Services->Views().RequestViewFrame(m_ViewId);
    m_Services->Views().SetViewRenderLayerMask(m_ViewId, m_Desc.Layers);
    m_Services->Views().SetViewWorldId(m_ViewId, m_Desc.WorldId);
    m_ArmedFaces = faceMask & kAllFaces;
}

bool CubeFaceCapture::IsFed() const
{
    return m_ViewId != 0 && m_Services->Views().IsViewExtractionCurrent(m_ViewId);
}

CameraData CubeFaceCapture::FaceCamera(uint32_t face) const
{
    using Mathematics::Matrix4x4;
    using Mathematics::Vector3;

    const EnvironmentCubeFaceBasis& basis = kEnvironmentCubeFaces[face % kFaceCount];
    const Vector3 eye = m_Desc.Position - Mathematics::WorldPosition{};
    const Matrix4x4 view = Mathematics::MakeLookAtLH(eye, eye + basis.Forward, basis.Up);
    const Matrix4x4 proj =
        Mathematics::MakePerspectiveLH_ZO_ReverseZ(kFaceFieldOfView, 1.0f, m_Desc.Ranges.Near, m_Desc.Ranges.CullingRange);

    CameraData out{};
    out.view = view;
    out.proj = proj;
    out.viewProj = proj * view;
    SetCameraEye(out, m_Desc.Position);
    return out;
}

void CubeFaceCapture::ScheduleFaceCulling(const ViewCullingContext& context) const
{
    if (!context.CullingPipeline || m_ArmedFaces == 0 || context.InstanceCount == 0)
        return;

    // Every face shares the eye and the projection, so one derived camera describes the group; only the frustum
    // planes differ per face. The planes come from each face's rebased view-projection, relative to the eye's
    // origin sector, as the per-view dispatch does.
    const CameraData first = FaceCamera(0);
    const CameraDerivedData shared = DeriveCameraData(first, m_Desc.Ranges);
    const Mathematics::Vector3Int originSector = CameraRenderOriginSector(first);

    // Armed faces pack into runs of consecutive faces, at most kMaxCullingViewsPerDispatch per group: slice c of a
    // run started at face f publishes at ProbeFaceCullingIndex(f + c).
    uint32_t face = 0;
    while (face < kFaceCount)
    {
        if ((m_ArmedFaces & (1u << face)) == 0u)
        {
            ++face;
            continue;
        }
        CascadeCullingGroup group{};
        group.viewId = m_ViewId;
        group.cascadeIndexBase = ProbeFaceCullingIndex(face);
        group.shadowCasterDispatch = false; // color capture: keep non-casters
        group.cameraForward = shared.Forward;
        group.nearPlane = shared.NearPlane;
        group.farPlane = shared.FarPlane;
        group.originSector = originSector;
        group.firstInstance = 0;
        group.instanceCount = context.InstanceCount;
        group.renderLayerMask = context.Layers;
        group.frameIndex = context.FrameIndex;
        group.deltaTime = context.DeltaTime;
        uint32_t count = 0;
        while (face < kFaceCount && count < kMaxCullingViewsPerDispatch && (m_ArmedFaces & (1u << face)) != 0u)
        {
            const CameraData faceCamera = FaceCamera(face);
            group.lightVP[count] = faceCamera.viewProjRel;
            ExtractFrustumPlanes(faceCamera.viewProjRel, group.frustumPlanes[count]);
            ++count;
            ++face;
        }
        group.cascadeCount = count;
        context.CullingPipeline->SubmitCascadeGroup(group);
    }
}

bool CubeFaceCapture::DeclareFrame(RenderGraph::RGFrame& frame, uint32_t faceMask)
{
    // The slices select LODs from the view's camera: every face shares the eye and the projection, so any face's
    // camera describes them all.
    uint8_t sliceIndices[kFaceCount];
    uint32_t sliceCount = 0;
    for (uint32_t face = 0; face < kFaceCount; ++face)
    {
        if ((faceMask & (1u << face)) != 0u)
            sliceIndices[sliceCount++] = ProbeFaceCullingIndex(face);
    }
    if (sliceCount == 0 || m_ViewId == 0)
        return false;

    const uint32_t firstFace = static_cast<uint32_t>(sliceIndices[0] - kProbeFaceCullingIndexBase);
    m_Services->Views().SetCameraData(m_CameraId, FaceCamera(firstFace), m_Desc.Ranges);
    m_Services->Views().SetViewRenderLayerMask(m_ViewId, m_Desc.Layers);
    m_Services->Views().SetViewWorldId(m_ViewId, m_Desc.WorldId);

    m_Services->WriteViewLightBuffer(m_ViewId);
    m_Services->BuildWorldBatchKeysForView(m_ViewId);
    return m_Services->ScheduleBucketerDispatchesForViewSlices(frame, m_ViewId,
                                                               std::span<const uint8_t>(sliceIndices, sliceCount));
}

bool CubeFaceCapture::DeclareFace(RenderGraph::RGFrame& frame, RenderGraph::RGTexture cube, uint32_t size,
                                  uint32_t face, const CubeFaceOptions& options)
{
    // A test hook: the face GE_CUBE_CAPTURE_FAIL_FACE names is not drawn.
    if (const char* failFace = std::getenv("GE_CUBE_CAPTURE_FAIL_FACE");
        failFace && std::atoi(failFace) == static_cast<int>(face))
        return false;

    const std::string skyName = m_Name + ".Sky";
    const bool hasSkyFace = m_Sky.DeclareCaptureFace(frame, cube, size, skyName.c_str(), PassPhase::kEarlySetup, face);

    // Per-face registry state, read at declaration by this face's forward emit and world pass (camera upload,
    // clear ops), so turning the one view to each face is exact.
    m_Services->Views().SetCameraData(m_CameraId, FaceCamera(face), m_Desc.Ranges);

    ViewClearConfig clear{};
    clear.clearColor = !hasSkyFace;
    clear.clearColorValue = options.Background;
    clear.clearDepth = true;
    clear.clearDepthValue = ReverseZ::kClearFar;
    m_Services->Views().SetViewClearConfig(m_ViewId, clear);

    TextureDesc depthDesc{};
    depthDesc.width = size;
    depthDesc.height = size;
    depthDesc.depth = 1;
    depthDesc.mipLevels = 1;
    depthDesc.arrayLayers = 1;
    depthDesc.sampleCount = 1;
    depthDesc.format = static_cast<uint32_t>(m_Services->GetDepthFormat());
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
    depthDesc.debugName = "CubeFaceCapture.Depth";
    const std::string depthName = m_Name + ".Depth.Face" + std::to_string(face);
    const RenderGraph::RGTexture depth = frame.ImportPersistentTexture(depthName.c_str(), depthDesc);
    if (!depth.IsValid())
        return false;

    RenderServices::WorldPassTargetsRG targets{};
    targets.Color = cube;
    targets.Depth = depth;
    targets.ColorRange.BaseMip = 0;
    targets.ColorRange.MipCount = 1;
    targets.ColorRange.BaseLayer = face;
    targets.ColorRange.LayerCount = 1;

    // Forward commands are per view and replaced on every emit, so the pass must directly follow its own face's
    // emit.
    m_Services->EmitProducerForwardCommandsForView(m_ViewId, ForwardEmitPurpose::ReflectionProbeCapture, &frame);
    m_Services->SetWorldPassExcludeEnvironment(options.ExcludeEnvironment);
    // The view runs no render graph, so its pass binds the fallback ExposureHistory, whose pre-exposure reads as
    // 1: the cube stores absolute radiance.
    const auto world = AddProbeCaptureWorldPass(*m_Services, frame, m_ViewId, targets, ProbeFaceCullingIndex(face));
    m_Services->SetWorldPassExcludeEnvironment(false);
    return world.Pass.IsValid();
}

} // namespace GameEngine::Engine::Renderer
