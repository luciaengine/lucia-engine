// A page vertex program runs a web page's vertex shader in three.js space (three_space.glsl) and returns a
// three.js clip position, which the vertex adapter converts to the engine's. The rendered tests draw page
// programs through the engine's world pass next to the standard path and read the color and depth back:
// - the three.js matrices give the standard path's coverage and depth, for perspective and orthographic views,
//   and at a pose whose values are exact in binary the coverage matches pixel for pixel;
// - a clip position the program writes by itself covers the view, and z = w lands on the far plane;
// - six varyings reach the fragment stage, and GE_ThreeFragCoord has three.js's bottom-left origin;
// - in a pass with the layout of a directional cascade the program moves the depth as it moves the mesh, and in
//   an area-light shadow pass the mesh draws where the engine puts it;
// - a jittered view jitters the program's clip position once, as it jitters the standard path.

#include <gtest/gtest.h>

#include "AssetCore/GUID.h"
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/AntiAliasing.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/HotReloadIntegration.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Core/ViewParamsLayout.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderProfileDefines.h"

#include "EngineLogCapture.h"
#include "StagedTestPaths.h"
#include "TestCameraEye.h"
#include "TestGraphicsInterfaces.h"
#include "TestTempDir.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;

namespace
{

constexpr uint32_t kTargetSize = 64u;
constexpr uint32_t kPixelCount = kTargetSize * kTargetSize;
constexpr uint64_t kWorldId = 7u;
// The programs compile on the first frames that draw them and publish at a later frame begin.
constexpr int kMaxFrames = 16;
// Frames a jittered view draws after its programs drew: the jitter changes every frame.
constexpr int kJitteredFrames = 4;
// Off a pose with exact values, the page path multiplies the matrices in another order than the standard path.
// Its depth then differs in the last bits, and a pixel center that lies on an edge can change sides.
constexpr float kDepthTolerance = 1.0e-5f;
constexpr uint32_t kEdgePixelTolerance = 24u;

// The three.js clip position of the standard transform: what a ShaderMaterial's vertex shader writes.
constexpr const char* kStandardTransformProgram = R"glsl(#include "Includes/three_space.glsl"
vec4 ThreeVertexMain(InstanceData inst)
{
    return GE_ThreeProjectionMatrix * GE_ThreeViewMatrix * GE_ThreeModelMatrix * vec4(GE_ThreePosition, 1.0);
}
)glsl";

// A plane displaced along three.js +Z in its local space.
constexpr float kDisplacement = 0.375f;
constexpr const char* kDisplacedProgram = R"glsl(#include "Includes/three_space.glsl"
vec4 ThreeVertexMain(InstanceData inst)
{
    vec3 displaced = GE_ThreePosition + vec3(0.0, 0.0, 0.375);
    return GE_ThreeProjectionMatrix * GE_ThreeViewMatrix * GE_ThreeModelMatrix * vec4(displaced, 1.0);
}
)glsl";

// A clip position the program builds by itself, as a full-screen pass does.
constexpr const char* kScreenQuadProgram = R"glsl(#include "Includes/three_space.glsl"
vec4 ThreeVertexMain(InstanceData inst)
{
    return vec4(GE_ThreePosition.xy, 0.0, 1.0);
}
)glsl";

constexpr const char* kFarPlaneProgram = R"glsl(#include "Includes/three_space.glsl"
vec4 ThreeVertexMain(InstanceData inst)
{
    return vec4(GE_ThreePosition.xy, 1.0, 1.0);
}
)glsl";

// The upper half of the view, at GL depth 0.5: three.js's window depth there is 0.75.
constexpr const char* kUpperHalfProgram = R"glsl(#include "Includes/three_space.glsl"
vec4 ThreeVertexMain(InstanceData inst)
{
    return vec4(GE_ThreePosition.x, GE_ThreePosition.y * 0.5 + 0.5, 0.5, 1.0);
}
)glsl";

constexpr const char* kVaryingsProgram = R"glsl(// @threeVaryings
#include "Includes/three_space.glsl"
vec4 ThreeVertexMain(InstanceData inst)
{
    GE_ThreeVarying0 = vec4(0.25, 0.5, 0.75, 1.0);
    GE_ThreeVarying1 = vec4(1.25, 1.5, 1.75, 2.0);
    GE_ThreeVarying2 = vec4(2.25, 2.5, 2.75, 3.0);
    GE_ThreeVarying3 = vec4(3.25, 3.5, 3.75, 4.0);
    GE_ThreeVarying4 = vec4(4.25, 4.5, 4.75, 5.0);
    GE_ThreeVarying5 = vec4(5.25, 5.5, 5.75, 6.0);
    return vec4(GE_ThreePosition.xy, 0.0, 1.0);
}
)glsl";

// Green where each varying holds what the program wrote, red elsewhere.
constexpr const char* kVaryingsSurface = R"glsl(
bool GE_TestVaryingHolds(vec4 held, float first)
{
    return all(lessThan(abs(held - (vec4(0.25, 0.5, 0.75, 1.0) + first)), vec4(1.0e-4)));
}
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    bool holds = GE_TestVaryingHolds(GE_ThreeVarying0, 0.0) && GE_TestVaryingHolds(GE_ThreeVarying1, 1.0) &&
                 GE_TestVaryingHolds(GE_ThreeVarying2, 2.0) && GE_TestVaryingHolds(GE_ThreeVarying3, 3.0) &&
                 GE_TestVaryingHolds(GE_ThreeVarying4, 4.0) && GE_TestVaryingHolds(GE_ThreeVarying5, 5.0);
    o.baseColor = holds ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    o.opacity = 1.0;
    return o;
}
)glsl";

// Green where three.js's fragment position is in the upper half of the view at window depth 0.75.
constexpr const char* kFragCoordSurface = R"glsl(#include "Includes/three_space.glsl"
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    bool upper = GE_ThreeFragCoord.y > 0.5 * ge_screenSize.y;
    bool depth = abs(GE_ThreeFragCoord.z - 0.75) < 1.0e-3;
    o.baseColor = upper && depth ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    o.opacity = 1.0;
    return o;
}
)glsl";

std::string SolidSurface(const char* rgb)
{
    return std::string("SurfaceOutput EvaluateSurface(SurfaceInput sIn) { SurfaceOutput o = DefaultSurfaceOutput();"
                       " o.baseColor = vec3(") +
           rgb + "); o.opacity = 1.0; return o; }\n";
}

// A grid of `steps` by `steps` quads over [-half, half] in x and y, facing -z. With `curved`, z rises
// by `curved` times the squared distance from the center, so the depth varies over the grid.
Mesh MakeGrid(uint32_t steps, float half, float curved)
{
    Mesh mesh{};
    mesh.Name = "Grid";
    for (uint32_t row = 0; row <= steps; ++row)
    {
        for (uint32_t column = 0; column <= steps; ++column)
        {
            Vertex v{};
            v.Position[0] = half * (2.0f * static_cast<float>(column) / static_cast<float>(steps) - 1.0f);
            v.Position[1] = half * (2.0f * static_cast<float>(row) / static_cast<float>(steps) - 1.0f);
            v.Position[2] = curved * (v.Position[0] * v.Position[0] + v.Position[1] * v.Position[1]);
            v.Normal[2] = -1.0f;
            v.TexCoords[0] = static_cast<float>(column) / static_cast<float>(steps);
            v.TexCoords[1] = static_cast<float>(row) / static_cast<float>(steps);
            mesh.Vertices.push_back(v);
        }
    }
    for (uint32_t row = 0; row < steps; ++row)
    {
        for (uint32_t column = 0; column < steps; ++column)
        {
            const uint32_t a = row * (steps + 1u) + column;
            const uint32_t b = a + steps + 1u;
            mesh.Indices.insert(mesh.Indices.end(), {a, b, a + 1u, a + 1u, b, b + 1u});
        }
    }
    return mesh;
}

// Eight by eight squares, each 4 pixels wide, whose edges sit at a different fraction of a pixel in x and in
// y (0.05 to 0.75 pixels): a jitter of 0.1 pixels or more moves at least one edge across a pixel center. The
// view is the orthographic one of OrthographicCamera: 16 pixels per meter.
Mesh MakeJitterSquares()
{
    constexpr float kPixelsPerMeter = 16.0f;
    Mesh mesh{};
    mesh.Name = "JitterSquares";
    for (uint32_t row = 0; row < 8u; ++row)
    {
        for (uint32_t column = 0; column < 8u; ++column)
        {
            const float x0 = -2.0f + (8.0f * column + 2.0f + 0.05f + 0.1f * column) / kPixelsPerMeter;
            const float y0 = -2.0f + (8.0f * row + 2.0f + 0.05f + 0.1f * row) / kPixelsPerMeter;
            const float x1 = x0 + 4.0f / kPixelsPerMeter;
            const float y1 = y0 + 4.0f / kPixelsPerMeter;
            const uint32_t first = static_cast<uint32_t>(mesh.Vertices.size());
            for (const auto& [x, y] : {std::pair{x0, y0}, std::pair{x1, y0}, std::pair{x0, y1}, std::pair{x1, y1}})
            {
                Vertex v{};
                v.Position[0] = x;
                v.Position[1] = y;
                v.Normal[2] = -1.0f;
                mesh.Vertices.push_back(v);
            }
            mesh.Indices.insert(mesh.Indices.end(), {first, first + 2u, first + 1u, first + 1u, first + 2u, first + 3u});
        }
    }
    return mesh;
}

// An axis-aligned box of half extent `half` about the origin.
Mesh MakeBox(float half)
{
    Mesh mesh{};
    mesh.Name = "Box";
    const Mathematics::Vector3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int axis = 0; axis < 3; ++axis)
    {
        for (const float side : {-1.0f, 1.0f})
        {
            const Mathematics::Vector3 normal = axes[axis] * side;
            const Mathematics::Vector3 u = axes[(axis + 1) % 3];
            const Mathematics::Vector3 w = axes[(axis + 2) % 3];
            const uint32_t first = static_cast<uint32_t>(mesh.Vertices.size());
            for (const auto& [a, b] : {std::pair{-1.0f, -1.0f}, std::pair{1.0f, -1.0f}, std::pair{-1.0f, 1.0f},
                                       std::pair{1.0f, 1.0f}})
            {
                const Mathematics::Vector3 p = (normal + u * a + w * b) * half;
                Vertex v{};
                v.Position[0] = p.x;
                v.Position[1] = p.y;
                v.Position[2] = p.z;
                v.Normal[0] = normal.x;
                v.Normal[1] = normal.y;
                v.Normal[2] = normal.z;
                mesh.Vertices.push_back(v);
            }
            mesh.Indices.insert(mesh.Indices.end(), {first, first + 1u, first + 2u, first + 1u, first + 3u, first + 2u});
        }
    }
    return mesh;
}

void SetBounds(Mesh& mesh)
{
    for (int axis = 0; axis < 3; ++axis)
    {
        mesh.MinBounds[axis] = mesh.MaxBounds[axis] = mesh.Vertices[0].Position[axis];
        for (const Vertex& v : mesh.Vertices)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], v.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], v.Position[axis]);
        }
    }
}

// A placement: a turn about y, a uniform scale and a translation.
struct Placement
{
    float Yaw = 0.0f;
    float Scale = 1.0f;
    Mathematics::Vector3 Origin{};
};

CameraData MakeCamera(const Mathematics::Vector3& eye, const Mathematics::Vector3& target,
                      const Mathematics::Matrix4x4& projection)
{
    CameraData camera{};
    camera.view = Mathematics::MakeLookAtLH(eye, target, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    camera.proj = projection;
    camera.viewProj = projection * camera.view;
    camera.cameraPos = Mathematics::Vector4(eye.x, eye.y, eye.z, 0.0f);
    return ::GameEngine::Tests::TestCameraWithEye(camera);
}

// A camera 4 m in front of the origin looking down +Z through an orthographic projection 4 m wide, from 1 m
// to 9 m: every value of its matrices is exact in binary.
CameraData OrthographicCamera()
{
    return MakeCamera({0.0f, 0.0f, -4.0f}, {0.0f, 0.0f, 0.0f},
                      Mathematics::MakeOrthographicLH_ZO_ReverseZ(-2.0f, 2.0f, -2.0f, 2.0f, 1.0f, 9.0f));
}

// The camera layout of a directional cascade: identity view and projection, and the whole light transform in
// the relative view-projection, here an orthographic light looking along +Z.
CameraData CascadeLayoutCamera()
{
    CameraData camera = MakeCamera({0.3f, 0.2f, -5.0f}, {0.0f, 0.0f, 0.0f},
                                   Mathematics::MakeOrthographicLH_ZO_ReverseZ(-2.0f, 2.0f, -2.0f, 2.0f, 0.5f, 12.0f));
    camera.viewRel = Mathematics::Matrix4x4::Identity();
    camera.proj = Mathematics::Matrix4x4::Identity();
    camera.ShadowPass = Mathematics::Vector4(0.0f, 0.0f, 1.0f, 0.0f);
    return camera;
}

// An area-light shadow camera: a distance depth with its far plane at 12 m.
CameraData AreaShadowCamera()
{
    CameraData camera = MakeCamera({0.0f, 0.0f, -5.0f}, {0.0f, 0.0f, 0.0f},
                                   Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.5f, 1.0f, 0.1f, 12.0f));
    camera.ShadowPass.w = -12.0f;
    return camera;
}

struct FrameReadback
{
    std::vector<uint8_t> Color;   // RGBA8 per pixel, row 0 at the top
    std::vector<float> Depth;     // one per pixel; 0 where nothing drew (reverse depth)

    uint8_t Alpha(uint32_t pixel) const { return Color[pixel * 4u + 3u]; }
    bool Drawn(uint32_t pixel) const { return Alpha(pixel) != 0u; }
    uint32_t DrawnCount() const
    {
        uint32_t count = 0;
        for (uint32_t pixel = 0; pixel < kPixelCount; ++pixel)
            count += Drawn(pixel) ? 1u : 0u;
        return count;
    }
    bool IsGreen(uint32_t pixel) const { return Color[pixel * 4u + 1u] > 200u && Color[pixel * 4u] < 50u; }
};


void DebugDump(const char* label, const FrameReadback& f)
{
    std::printf("DUMP %s\n", label);
    for (uint32_t y = 0; y < kTargetSize; y += 2)
    {
        for (uint32_t x = 0; x < kTargetSize; ++x)
        {
            const uint32_t p = y * kTargetSize + x;
            const uint8_t* c = &f.Color[p * 4u];
            std::printf("%c", !f.Drawn(p) ? '.' : (c[1] > 200 && c[0] < 50 ? 'G' : (c[0] > 200 && c[1] < 50 ? 'R' : '#')));
        }
        std::printf("\n");
    }
    for (uint32_t p : {0u, kPixelCount / 2u + kTargetSize / 2u, kPixelCount / 4u + 10u})
        std::printf("  px %u depth %.9g rgba %u %u %u %u\n", p, f.Depth[p], f.Color[p*4], f.Color[p*4+1], f.Color[p*4+2], f.Color[p*4+3]);
}

// How two readbacks of one scene differ.
struct Difference
{
    uint32_t DrawnInBoth = 0;
    uint32_t CoverageDiffers = 0;
    uint32_t DepthDiffers = 0; // pixels drawn in both whose depth is not equal bit for bit
    float LargestDepthDifference = 0.0f;
};

Difference Compare(const FrameReadback& a, const FrameReadback& b)
{
    Difference out{};
    for (uint32_t pixel = 0; pixel < kPixelCount; ++pixel)
    {
        if (a.Drawn(pixel) != b.Drawn(pixel))
        {
            ++out.CoverageDiffers;
            continue;
        }
        if (!a.Drawn(pixel))
            continue;
        ++out.DrawnInBoth;
        const float difference = std::fabs(a.Depth[pixel] - b.Depth[pixel]);
        out.DepthDiffers += std::memcmp(&a.Depth[pixel], &b.Depth[pixel], sizeof(float)) != 0 ? 1u : 0u;
        out.LargestDepthDifference = std::max(out.LargestDepthDifference, difference);
    }
    return out;
}

// One view of a frame and what it draws.
struct ViewDraw
{
    ViewId View{};
    std::vector<WorldSubmissionRecord> Submissions;
};

class ThreeSpaceAdapterGpu : public ::testing::TestWithParam<GraphicsAPI>
{
protected:
    void SetUp() override
    {
        m_CompatProfile = IsCompatShaderProfile();
        DeviceDesc desc{};
        desc.preferredAPI = GetParam();
        desc.enableSwapchain = false;
        std::string skipReason;
        m_Device = TestUtils::CreateTestDeviceOfInterface(desc, skipReason);
        if (!m_Device)
            GTEST_SKIP() << skipReason;
        ASSERT_TRUE(m_Services.Initialize(m_Device.get()));
        MaterialBuildContext context{};
        context.AdapterShaderDir = TestPaths::StagedRenderingShadersDir();
        ASSERT_TRUE(std::filesystem::is_directory(context.AdapterShaderDir));
        context.CacheRoot = m_Root.Path() / "Cache";
        context.IncludeDirs = {context.AdapterShaderDir};
        context.ProjectRoots = {m_Root.Path()};
        m_Services.Materials().SetMaterialBuildContext(context);
        m_Pools = std::make_unique<FramePools>(m_Device.get());
    }

    void TearDown() override
    {
        if (m_Device)
        {
            m_Pools.reset();
            m_Services.Shutdown();
            m_Device->Shutdown();
        }
        SetCompatShaderProfile(m_CompatProfile);
    }

    // An unlit material on `surface`, drawn through the page vertex program `program` when it has one.
    Material* MakeMaterial(const std::string& name, const std::string& surface, const char* program = nullptr)
    {
        std::ofstream(m_Root.Path() / (name + "_surface.glsl"), std::ios::binary | std::ios::trunc) << surface;
        MaterialDocument doc{};
        doc.materialName = name;
        doc.lightingModel = "Unlit";
        doc.surfaceShader = name + "_surface.glsl";
        doc.alphaMode = MaterialAlphaMode::Opaque;
        doc.doubleSided = true;
        if (program)
        {
            std::ofstream(m_Root.Path() / (name + "_program.glsl"), std::ios::binary | std::ios::trunc) << program;
            doc.vertexModifier = name + "_program.glsl";
        }
        NotifyShaderSourcesChanged();
        return m_Services.Materials().RegisterMaterialFromDocument(GUID::Generate(), doc);
    }

    MeshGPUHandle RegisterMesh(Mesh mesh)
    {
        SetBounds(mesh);
        return m_Services.GetMeshGPURegistry().RegisterSubmesh({GUID::Generate(), 0}, mesh);
    }

    WorldSubmissionRecord Place(ViewId view, MeshGPUHandle mesh, const Material& material, const Placement& placement)
    {
        const MeshGPUEntry* entry = m_Services.GetMeshGPURegistry().Find(mesh);
        EXPECT_NE(entry, nullptr);
        const float c = std::cos(placement.Yaw);
        const float s = std::sin(placement.Yaw);
        const float scale = placement.Scale;
        GPUInstance instance{};
        instance.transform = Mathematics::MakeTranslation(placement.Origin) * Mathematics::MakeRotationY(placement.Yaw) *
                             Mathematics::MakeScale(Mathematics::Vector3(scale, scale, scale));
        instance.prevTransform = instance.transform;
        instance.normalMatrixCol0 = Vector3(c / scale, 0.0f, -s / scale);
        instance.normalMatrixCol1 = Vector4(0.0f, 1.0f / scale, 0.0f, 0.0f);
        instance.normalMatrixCol2 = Vector4(s / scale, 0.0f, c / scale, 0.0f);
        instance.renderLayerMask = 1u;
        instance.meshIndex = entry ? entry->gpuMeshIndex : 0u;
        instance.materialIndex = material.GetGpuSceneMaterialIndex();
        instance.flags = DepthClassInstanceFlagBits(
                             m_Services.Materials().GetMaterialDepthClass(material.GetGpuSceneMaterialIndex())) |
                         (PackWorldKey16(kWorldId) << 16);
        // A page program can draw anywhere: the instance is never culled.
        instance.boundingCenter = placement.Origin;
        instance.boundingRadius = 100.0f;
        return WorldSubmissionRecord{view, mesh, &material, m_Services.GetGPUScene()->AddInstance(instance),
                                     RenderLayerMask::Default(), 0u};
    }

    ViewId MakeView(const CameraData& camera)
    {
        const CameraId cameraId = m_Services.Views().AllocateCamera("ThreeSpace.Camera");
        m_Services.Views().SetCameraData(cameraId, camera, {0.1f, 100.0f});
        const ViewId view = m_Services.Views().AllocateView("ThreeSpace.View", cameraId);
        m_Services.Views().SetViewRenderLayerMask(view, RenderLayerMask::Default());
        m_Services.Views().SetViewWorldId(view, kWorldId);
        ViewClearConfig clear{};
        clear.clearColor = true;
        clear.clearColorValue.a = 0.0f;
        clear.clearDepth = true;
        clear.clearDepthValue = 0.0f;
        m_Services.Views().SetViewTargets(view, 0, 0, 0, clear);
        return view;
    }

    // Draws one frame of every view and reads each view's color and depth back.
    void DrawFrame(std::span<const ViewDraw> views, std::vector<FrameReadback>& out)
    {
        RenderGraph::RGFrame frame(m_Device.get(), &m_Pools->Persistent, &m_Pools->Transient, &m_Pools->Ring);
        frame.BeginFrame(m_FrameIndex);
        m_Services.BeginWorldDrawFrame();
        m_Services.GetPerFrameWritePool().BeginFrame(static_cast<uint32_t>(m_FrameIndex));
        ++m_FrameIndex;
        std::vector<WorldSubmissionRecord> submissions;
        for (const ViewDraw& view : views)
            submissions.insert(submissions.end(), view.Submissions.begin(), view.Submissions.end());
        m_Services.SubmitWorldSubmissions(std::span<const WorldSubmissionRecord>(submissions));
        m_Services.BuildWorldBatchKeys();
        m_Services.Materials().FinalizeFrameBuffers();
        if (m_Services.GetGPUScene()->IsDirty())
            m_Services.GetGPUScene()->FlushGPUBuffers();
        m_Services.ScheduleGpuSkinningAndRetarget(frame);
        m_Services.ScheduleViewCullingDispatches(frame, 1.0f / 60.0f);
        m_Services.ScheduleWorldBucketerDispatches(frame);

        std::vector<std::shared_ptr<RGReadbackTicket>> tickets;
        for (const ViewDraw& view : views)
        {
            const uint32_t readable = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferSrc);
            const std::string prefix = "ThreeSpace.View" + std::to_string(view.View);
            const RenderGraph::RGTexture depth = frame.ImportPersistentTexture(
                (prefix + ".Depth").c_str(),
                TargetDesc(TextureFormat::D32_FLOAT, static_cast<uint32_t>(TextureUsage::DepthStencil) | readable));
            const RenderGraph::RGTexture color = frame.ImportPersistentTexture(
                (prefix + ".Color").c_str(),
                TargetDesc(TextureFormat::RGBA8_UNORM, static_cast<uint32_t>(TextureUsage::RenderTarget) | readable));
            ASSERT_NO_FATAL_FAILURE(BindViewParams(frame, view.View));
            RenderServices::WorldPassTargetsRG targets{};
            targets.Color = color;
            targets.Depth = depth;
            const auto world = m_Services.AddWorldPassForView(frame, view.View, targets, MaterialKeyword::Instanced);
            ASSERT_TRUE(world.Pass.IsValid());
            frame.MarkOutput(world.EffectiveColor);
            frame.MarkOutput(depth);
            tickets.push_back(RequestTextureReadbackRG(m_Device.get(), frame, world.EffectiveColor, "ThreeSpace.Color"));
            tickets.push_back(RequestTextureReadbackRG(m_Device.get(), frame, depth, "ThreeSpace.Depth"));
            ASSERT_TRUE(tickets[tickets.size() - 2] && tickets.back());
        }
        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        m_Device->WaitForIdle();

        out.assign(views.size(), FrameReadback{});
        for (size_t index = 0; index < views.size(); ++index)
        {
            ViewReadbackResult color{};
            ViewReadbackResult depth{};
            ASSERT_TRUE(tickets[index * 2u]->TryGet(color));
            ASSERT_TRUE(tickets[index * 2u + 1u]->TryGet(depth));
            ASSERT_EQ(color.pixels.size(), kPixelCount * 4u);
            ASSERT_EQ(depth.pixels.size(), kPixelCount * sizeof(float));
            out[index].Color = color.pixels;
            out[index].Depth.resize(kPixelCount);
            std::memcpy(out[index].Depth.data(), depth.pixels.data(), depth.pixels.size());
        }
    }

    // Draws frames until every view drew and two frames in a row read back the same.
    void DrawUntilSettled(std::span<const ViewDraw> views, std::vector<FrameReadback>& out)
    {
        std::vector<FrameReadback> previous;
        for (int attempt = 0; attempt < kMaxFrames; ++attempt)
        {
            ASSERT_NO_FATAL_FAILURE(DrawFrame(views, out));
            bool settled = previous.size() == out.size();
            for (size_t index = 0; index < out.size() && settled; ++index)
                settled = out[index].DrawnCount() > 0u && out[index].Color == previous[index].Color &&
                          out[index].Depth == previous[index].Depth;
            if (settled)
                return;
            previous = out;
        }
        for (size_t frame = 0; frame < out.size(); ++frame) DebugDump("unsettled", out[frame]);
        FAIL() << "the views did not draw the same frame twice in " << kMaxFrames << " frames";
    }

    std::unique_ptr<IDevice> m_Device;
    RenderServices m_Services;

private:
    struct FramePools
    {
        RenderGraph::RGResourcePool Persistent;
        RenderGraph::RGTransientPool Transient;
        RenderGraph::RGUploadRing Ring;
        explicit FramePools(IDevice* device) : Persistent(device), Transient(device), Ring(device, 2, 65536) {}
    };

    static TextureDesc TargetDesc(TextureFormat format, uint32_t usage)
    {
        TextureDesc desc{};
        desc.width = kTargetSize;
        desc.height = kTargetSize;
        desc.depth = 1;
        desc.mipLevels = 1;
        desc.arrayLayers = 1;
        desc.sampleCount = 1;
        desc.format = static_cast<uint32_t>(format);
        desc.usage = usage;
        return desc;
    }

    // The view's ViewParams, which a render pipeline uploads: the fragment stage reads the view size there.
    void BindViewParams(RenderGraph::RGFrame& frame, ViewId view)
    {
        ViewParamsUBO params{};
        Pipeline::Nodes::ViewParamsUploadNode::PackCameraFields(m_Services.Views().ResolveCameraData(view),
                                               m_Services.Views().ResolveCameraRanges(view).CullingRange, kTargetSize,
                                               kTargetSize, params);
        params.ge_exposureParams[0] = 1.0f;
        const auto upload = frame.AllocUpload(sizeof(params), 256);
        ASSERT_TRUE(upload.Valid());
        std::memcpy(upload.Ptr, &params, sizeof(params));
        ASSERT_TRUE(m_Services.BindViewFrameBuffer(frame, view, HashStringId("ViewParams"), upload.Buffer,
                                                   upload.Offset, sizeof(params)));
    }

    bool m_CompatProfile = false;
    TestUtils::ScopedTempDir m_Root{TestUtils::MakeUniqueTempDirectory("ge_three_space_gpu")};
    std::unique_ptr<FramePools> m_Pools;
    uint64_t m_FrameIndex = 0;
};

} // namespace

// The three.js view, projection and model matrices of a perspective and an orthographic view give the standard
// path's coverage and depth: the mirror, the -Z view axis and the depth remap cancel.
TEST_P(ThreeSpaceAdapterGpu, TheThreeMatricesGiveTheStandardCoverageAndDepth)
{
    Material* standard = MakeMaterial("Standard", SolidSurface("1.0, 0.5, 0.25"));
    Material* page = MakeMaterial("Page", SolidSurface("1.0, 0.5, 0.25"), kStandardTransformProgram);
    ASSERT_TRUE(standard && page);
    const MeshGPUHandle grid = RegisterMesh(MakeGrid(16u, 1.0f, 0.3f));
    const Placement turned{0.6f, 1.7f, Mathematics::Vector3(0.31f, -0.17f, 0.43f)};
    const CameraData cameras[] = {
        MakeCamera({0.4f, 0.7f, -4.3f}, {0.1f, 0.0f, 0.3f},
                   Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.0471976f, 1.0f, 0.1f, 100.0f)),
        MakeCamera({-0.6f, 0.9f, -4.7f}, {0.1f, 0.0f, 0.3f},
                   Mathematics::MakeOrthographicLH_ZO_ReverseZ(-2.3f, 2.3f, -2.3f, 2.3f, 0.5f, 11.0f)),
    };
    for (const CameraData& camera : cameras)
    {
        const ViewId standardView = MakeView(camera);
        const ViewId pageView = MakeView(camera);
        const ViewDraw views[] = {{standardView, {Place(standardView, grid, *standard, turned)}},
                                  {pageView, {Place(pageView, grid, *page, turned)}}};
        std::vector<FrameReadback> frames;
        ASSERT_NO_FATAL_FAILURE(DrawUntilSettled(views, frames));
        const Difference difference = Compare(frames[0], frames[1]);
        EXPECT_GT(difference.DrawnInBoth, kPixelCount / 4u) << "the grid did not cover the view";
        EXPECT_LE(difference.CoverageDiffers, kEdgePixelTolerance);
        EXPECT_LE(difference.LargestDepthDifference, kDepthTolerance);
    }

    // At a pose whose values are exact in binary the coverage matches pixel for pixel, and the depth differs
    // only in the last bits: the page path multiplies the matrices in another order than the standard path.
    const ViewId standardView = MakeView(OrthographicCamera());
    const ViewId pageView = MakeView(OrthographicCamera());
    const Placement exact{0.0f, 1.0f, Mathematics::Vector3(0.25f, -0.125f, 0.5f)};
    const MeshGPUHandle exactGrid = RegisterMesh(MakeGrid(8u, 1.0f, 0.125f));
    const ViewDraw views[] = {{standardView, {Place(standardView, exactGrid, *standard, exact)}},
                              {pageView, {Place(pageView, exactGrid, *page, exact)}}};
    std::vector<FrameReadback> frames;
    ASSERT_NO_FATAL_FAILURE(DrawUntilSettled(views, frames));
    const Difference difference = Compare(frames[0], frames[1]);
    EXPECT_GT(difference.DrawnInBoth, kPixelCount / 4u);
    EXPECT_EQ(difference.CoverageDiffers, 0u);
    EXPECT_LE(difference.LargestDepthDifference, kDepthTolerance) << difference.DepthDiffers;
}

// A clip position the program writes by itself covers the whole view, and z = w lands on the far plane:
// behind a box, in front of nothing.
TEST_P(ThreeSpaceAdapterGpu, AClipPositionTheProgramBuildsCoversTheViewAndZEqualsWDrawsBehind)
{
    Material* screen = MakeMaterial("Screen", SolidSurface("0.0, 0.0, 1.0"), kScreenQuadProgram);
    Material* far = MakeMaterial("Far", SolidSurface("0.0, 0.0, 1.0"), kFarPlaneProgram);
    Material* box = MakeMaterial("BoxColor", SolidSurface("1.0, 0.0, 0.0"));
    ASSERT_TRUE(screen && far && box);
    const MeshGPUHandle quad = RegisterMesh(MakeGrid(1u, 1.0f, 0.0f));
    const MeshGPUHandle cube = RegisterMesh(MakeBox(0.5f));
    const CameraData camera = MakeCamera({0.0f, 0.0f, -4.0f}, {0.0f, 0.0f, 0.0f},
                                         Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.0f, 1.0f, 0.1f, 100.0f));
    const ViewId screenView = MakeView(camera);
    const ViewId behindView = MakeView(camera);
    const ViewDraw views[] = {
        {screenView, {Place(screenView, quad, *screen, {})}},
        {behindView, {Place(behindView, cube, *box, {}), Place(behindView, quad, *far, {})}},
    };
    std::vector<FrameReadback> frames;
    ASSERT_NO_FATAL_FAILURE(DrawUntilSettled(views, frames));
    EXPECT_EQ(frames[0].DrawnCount(), kPixelCount);

    const FrameReadback& behind = frames[1];
    const uint32_t centre = (kTargetSize / 2u) * kTargetSize + kTargetSize / 2u;
    EXPECT_GT(behind.Color[centre * 4u], 200u) << "the box must stay in front of the far-plane quad";
    EXPECT_LT(behind.Color[centre * 4u + 2u], 50u);
    EXPECT_GT(behind.Depth[centre], 0.0f);
    EXPECT_EQ(behind.DrawnCount(), kPixelCount) << "the far-plane quad must fill every pixel the box leaves";
    EXPECT_GT(behind.Color[2u], 200u) << "the corner must show the far-plane quad";
    EXPECT_EQ(behind.Depth[0], 0.0f) << "z = w is the far plane: reverse depth 0";
}

// Six vec4 varyings reach the fragment stage, and GE_ThreeFragCoord has three.js's origin and depth: a quad over
// the upper half of the view reads a y above half the view height and a window depth of 0.75.
TEST_P(ThreeSpaceAdapterGpu, SixVaryingsReachTheSurfaceAndTheFragCoordIsThreeJss)
{
    std::vector<std::string> dbgLines;
    GameEngine::TestLog::ScopedEngineLogCapture dbgCapture(&dbgLines, Logger::LogLevel::Warning);
    struct DbgPrint { std::vector<std::string>& L; ~DbgPrint() { Logger::Log::Flush(); for (auto& l : L) std::printf("LOG %s\n", l.c_str()); } } dbgPrint{dbgLines};
    Material* varyings = MakeMaterial("Varyings", kVaryingsSurface, kVaryingsProgram);
    Material* upper = MakeMaterial("UpperHalf", kFragCoordSurface, kUpperHalfProgram);
    ASSERT_TRUE(varyings && upper);
    const MeshGPUHandle quad = RegisterMesh(MakeGrid(1u, 1.0f, 0.0f));
    const ViewId varyingsView = MakeView(OrthographicCamera());
    const ViewId upperView = MakeView(OrthographicCamera());
    const ViewDraw views[] = {{varyingsView, {Place(varyingsView, quad, *varyings, {})}},
                              {upperView, {Place(upperView, quad, *upper, {})}}};
    std::vector<FrameReadback> frames;
    ASSERT_NO_FATAL_FAILURE(DrawUntilSettled(views, frames));

    uint32_t green = 0;
    for (uint32_t pixel = 0; pixel < kPixelCount; ++pixel)
        green += frames[0].IsGreen(pixel) ? 1u : 0u;
    EXPECT_EQ(green, kPixelCount) << "a varying did not hold the value the program wrote";

    uint32_t upperGreen = 0;
    uint32_t lowerDrawn = 0;
    for (uint32_t pixel = 0; pixel < kPixelCount; ++pixel)
    {
        if (pixel / kTargetSize < kTargetSize / 2u)
            upperGreen += frames[1].IsGreen(pixel) ? 1u : 0u;
        else
            lowerDrawn += frames[1].Drawn(pixel) ? 1u : 0u;
    }
    EXPECT_EQ(upperGreen, kPixelCount / 2u) << "the upper half must read three.js's y and depth";
    EXPECT_EQ(lowerDrawn, 0u) << "clip y up is the top of the view";
}

// In a pass laid out as a directional cascade (identity view and projection, the light transform in the relative
// view-projection) the program's displacement moves the depth as a translation of the mesh does. In an area-light
// shadow pass, whose distance depth no clip matrix gives, the mesh draws where the engine puts it.
TEST_P(ThreeSpaceAdapterGpu, ACascadeDrawsTheDisplacedPlaneAndAnAreaShadowDrawsTheMesh)
{
    Material* standard = MakeMaterial("Plane", SolidSurface("1.0, 1.0, 1.0"));
    Material* displaced = MakeMaterial("Displaced", SolidSurface("1.0, 1.0, 1.0"), kDisplacedProgram);
    // One scatter range serves one material in every view that holds it, so the area pair draws its own
    // materials: a shared one would put the moved and the at-rest instance in one range.
    Material* areaStandard = MakeMaterial("PlaneArea", SolidSurface("1.0, 1.0, 1.0"));
    Material* areaDisplaced = MakeMaterial("DisplacedArea", SolidSurface("1.0, 1.0, 1.0"), kDisplacedProgram);
    ASSERT_TRUE(standard && displaced && areaStandard && areaDisplaced);
    EXPECT_TRUE(MaterialDeformsVertices(*displaced)) << "the shadow passes must run the page program";
    const MeshGPUHandle plane = RegisterMesh(MakeGrid(8u, 1.0f, 0.0f));
    const Placement atRest{0.4f, 1.0f, Mathematics::Vector3(0.1f, 0.0f, 0.2f)};
    // The program moves the plane along its local three.js +Z, which is the engine's local +Z.
    const float c = std::cos(atRest.Yaw);
    const float s = std::sin(atRest.Yaw);
    const Placement moved{atRest.Yaw, 1.0f,
                          atRest.Origin + Mathematics::Vector3(s * kDisplacement, 0.0f, c * kDisplacement)};

    const ViewId cascadeMoved = MakeView(CascadeLayoutCamera());
    const ViewId cascadePage = MakeView(CascadeLayoutCamera());
    const ViewId areaRest = MakeView(AreaShadowCamera());
    const ViewId areaPage = MakeView(AreaShadowCamera());
    const ViewDraw views[] = {
        {cascadeMoved, {Place(cascadeMoved, plane, *standard, moved)}},
        {cascadePage, {Place(cascadePage, plane, *displaced, atRest)}},
        {areaRest, {Place(areaRest, plane, *areaStandard, atRest)}},
        {areaPage, {Place(areaPage, plane, *areaDisplaced, atRest)}},
    };
    std::vector<FrameReadback> frames;
    ASSERT_NO_FATAL_FAILURE(DrawUntilSettled(views, frames));

    const Difference cascade = Compare(frames[0], frames[1]);
    EXPECT_GT(cascade.DrawnInBoth, kPixelCount / 8u);
    EXPECT_LE(cascade.CoverageDiffers, kEdgePixelTolerance);
    EXPECT_LE(cascade.LargestDepthDifference, kDepthTolerance);

    // The area camera is 5 m from a 2 m plane through a 1.5-radian field of view: the plane covers a few
    // dozen pixels, so this checks that both paths draw it at the same place, not that it fills the view.
    const Difference area = Compare(frames[2], frames[3]);
    EXPECT_GT(area.DrawnInBoth, 0u) << "the area-light shadow pass drew no plane";
    EXPECT_EQ(area.CoverageDiffers, 0u);
    EXPECT_EQ(area.DepthDiffers, 0u) << "an area-light shadow pass must draw the mesh where the engine puts it";
}

// A jittered view jitters the program's clip position once: its squares cover the pixels the standard path's
// squares cover in the same frame, and the jitter moves them away from the pixels of an unjittered view.
TEST_P(ThreeSpaceAdapterGpu, AJitteredViewJittersTheProgramOnce)
{
    Material* standard = MakeMaterial("Squares", SolidSurface("1.0, 1.0, 1.0"));
    Material* page = MakeMaterial("PageSquares", SolidSurface("1.0, 1.0, 1.0"), kStandardTransformProgram);
    ASSERT_TRUE(standard && page);
    const MeshGPUHandle squares = RegisterMesh(MakeJitterSquares());
    const ViewId standardView = MakeView(OrthographicCamera());
    const ViewId pageView = MakeView(OrthographicCamera());
    const ViewId stillView = MakeView(OrthographicCamera());
    for (const ViewId view : {standardView, pageView})
        m_Services.Views().SetViewAntiAliasing(view, true, AntiAliasingMode::TAA, 8u);
    const ViewDraw views[] = {{standardView, {Place(standardView, squares, *standard, {})}},
                              {pageView, {Place(pageView, squares, *page, {})}},
                              {stillView, {Place(stillView, squares, *standard, {})}}};

    std::vector<FrameReadback> frames;
    int drawnFrames = 0;
    int jitterMoved = 0;
    for (int frame = 0; frame < kMaxFrames + kJitteredFrames && drawnFrames < kJitteredFrames; ++frame)
    {
        ASSERT_NO_FATAL_FAILURE(DrawFrame(views, frames));
        if (frames[0].DrawnCount() == 0u || frames[1].DrawnCount() == 0u)
            continue;
        ++drawnFrames;
        const Difference programAndStandard = Compare(frames[0], frames[1]);
        EXPECT_EQ(programAndStandard.CoverageDiffers, 0u) << "frame " << frame;
        jitterMoved += Compare(frames[0], frames[2]).CoverageDiffers > 0u ? 1 : 0;
    }
    ASSERT_EQ(drawnFrames, kJitteredFrames) << "the jittered views did not draw";
    EXPECT_GT(jitterMoved, 0) << "the jitter moved no square edge: the test cannot see a jitter";
}

INSTANTIATE_TEST_SUITE_P(Backends, ThreeSpaceAdapterGpu, ::testing::ValuesIn(TestUtils::GraphicsInterfacesInThisBuild()),
                         TestUtils::GraphicsInterfaceInstanceName);
