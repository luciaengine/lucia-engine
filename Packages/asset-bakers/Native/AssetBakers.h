#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AssetBakers
{

// Clean-room linear RGBA image buffer shared across UV baking and multiview projection.
struct ImageBuffer
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::vector<ColorLinear> Pixels;

    ImageBuffer() = default;
    ImageBuffer(std::uint32_t width,
                std::uint32_t height,
                ColorLinear fill = ColorLinear(0.0f, 0.0f, 0.0f, 1.0f));

    bool IsValid() const;
    ColorLinear& At(std::uint32_t x, std::uint32_t y);
    const ColorLinear& At(std::uint32_t x, std::uint32_t y) const;
    ColorLinear SampleClamped(int x, int y) const;
    ColorLinear SampleBilinear(float u, float v) const;
    void Sanitize();
};

// Clean-room indexed triangle mesh container for CPU baking and primitive fitting.
struct MeshData
{
    std::vector<Mathematics::Vector3> Positions;
    std::vector<Mathematics::Vector3> Normals;
    std::vector<Mathematics::Vector2> TexCoords;
    std::vector<ColorLinear> VertexColors;
    std::vector<ColorLinear> VertexEmissions;
    std::vector<std::uint32_t> Indices;

    bool IsValid() const;
    std::size_t TriangleCount() const;
    void ComputeVertexNormalsIfMissing();
    void Sanitize();
};

// ---------------------------------------------------------------------------
// 1. Mesh Texture Baking (UV-space rasterizer, AO, curvature, emission/albedo)
// ---------------------------------------------------------------------------

struct MeshBakeParams
{
    std::uint32_t AtlasWidth = 64;
    std::uint32_t AtlasHeight = 64;
    std::uint32_t AoSamples = 24;
    float AoMaxDistance = 2.0f;
    float NormalBias = 0.004f;
    float CurvatureScale = 0.5f;
    std::uint32_t GutterPixels = 4;
    bool BakeAo = true;
    bool BakeCurvature = true;
    bool BakeEmission = true;
    bool BakeAlbedo = true;
    bool ConservativeRaster = true;

    bool operator==(const MeshBakeParams&) const = default;
    void Sanitize();
};

struct MeshBakeResult
{
    ImageBuffer AmbientOcclusion;
    ImageBuffer Curvature;
    ImageBuffer Emission;
    ImageBuffer Albedo;
    std::vector<std::uint8_t> CoverageMask;
    std::uint32_t CoveredTexels = 0;
    std::uint32_t TotalTexels = 0;
    float MeanAo = 1.0f;
    float MeanCurvature = 0.5f;
};

// Bakes AO, curvature, emission, and albedo maps into UV space without modifying sourceMesh.
MeshBakeResult BakeMeshTextures(const MeshData& sourceMesh, const MeshBakeParams& params = {});

// Dilates uncovered texels using filled 8-neighbors for `iterations` passes.
void DilateGutters(ImageBuffer& image,
                   const std::vector<std::uint8_t>& coverageMask,
                   std::uint32_t iterations);

// ---------------------------------------------------------------------------
// 2. Multiview Texture Baking (projective views + angle/depth weighting + holes)
// ---------------------------------------------------------------------------

struct CameraView
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 3.0f};
    Mathematics::Vector3 Forward{0.0f, 0.0f, -1.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float FovYRadians = 0.9f;
    float AspectRatio = 1.0f;
    float NearPlane = 0.05f;
    float FarPlane = 50.0f;
    ImageBuffer Color;
    std::vector<float> Depth;
    bool DepthIsLinear = true;

    bool IsValid() const;
};

struct MultiviewBakeParams
{
    std::uint32_t AtlasWidth = 64;
    std::uint32_t AtlasHeight = 64;
    float AngleWeightPower = 2.0f;
    float MinCosine = 0.05f;
    float DepthBias = 0.03f;
    std::uint32_t GutterPixels = 4;
    bool EnableHoleInpainting = true;
    bool UsePullPushInpainting = true;

    bool operator==(const MultiviewBakeParams&) const = default;
    void Sanitize();
};

struct MultiviewBakeResult
{
    ImageBuffer Albedo;
    std::vector<std::uint8_t> RasterMask;
    std::vector<std::uint8_t> DirectCoverageMask;
    std::uint32_t TotalRasterizedTexels = 0;
    std::uint32_t DirectObservedTexels = 0;
    std::uint32_t InpaintedTexels = 0;
    float MeanViewCount = 0.0f;
};

// Projects RGB/depth views onto the target mesh UV atlas with visibility and dot(N, V)^p weighting.
MultiviewBakeResult BakeMultiviewTextures(const MeshData& targetMesh,
                                          std::span<const CameraView> views,
                                          const MultiviewBakeParams& params = {});

// Fills unobserved texels inside validMask using a hierarchical pull-push mip pyramid.
std::uint32_t InpaintPullPush(ImageBuffer& image,
                              std::vector<std::uint8_t>& filledMask,
                              const std::vector<std::uint8_t>& validMask);

// Fills unobserved texels inside validMask using nearest-covered-pixel dilation.
std::uint32_t InpaintNearestCovered(ImageBuffer& image,
                                    std::vector<std::uint8_t>& filledMask,
                                    const std::vector<std::uint8_t>& validMask);

// ---------------------------------------------------------------------------
// 3. Layered Art Auto-Rigging (non-destructive 2D RGBA layer classification)
// ---------------------------------------------------------------------------

enum class SemanticPartKind : std::uint8_t
{
    Unknown = 0,
    Root = 1,
    Torso = 2,
    Head = 3,
    UpperArm = 4,
    LowerArm = 5,
    Hand = 6,
    UpperLeg = 7,
    LowerLeg = 8,
    Foot = 9,
    Wing = 10,
    Tail = 11,
    Accessory = 12
};

enum class BodySide : std::uint8_t
{
    Center = 0,
    Left = 1,
    Right = 2
};

struct ArtLayer
{
    std::string Name;
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::vector<std::uint8_t> Rgba; // Row-major RGBA8, size Width * Height * 4.
    float CanvasOffsetX = 0.0f;
    float CanvasOffsetY = 0.0f;
    std::int32_t OriginalOrder = 0;

    bool IsValid() const;
};

struct LayerAnalysis
{
    std::uint32_t LayerIndex = 0;
    SemanticPartKind Part = SemanticPartKind::Unknown;
    BodySide Side = BodySide::Center;
    bool HasOpaquePixels = false;
    float BoundsMinX = 0.0f;
    float BoundsMinY = 0.0f;
    float BoundsMaxX = 0.0f;
    float BoundsMaxY = 0.0f;
    Mathematics::Vector2 Centroid{0.0f, 0.0f};
    std::uint32_t OpaquePixelCount = 0;
    float Confidence = 0.0f;
};

struct RigBone
{
    std::int32_t Id = -1;
    std::string Name;
    std::int32_t ParentId = -1;
    SemanticPartKind Part = SemanticPartKind::Unknown;
    BodySide Side = BodySide::Center;
    Mathematics::Vector2 Pivot{0.0f, 0.0f};
    Mathematics::Vector2 Tip{0.0f, 0.0f};
    float Length = 0.0f;
    float RestAngleRadians = 0.0f;
};

struct LayerBinding
{
    std::uint32_t LayerIndex = 0;
    std::string LayerName;
    std::int32_t BoneId = -1;
    Mathematics::Vector2 LocalOffset{0.0f, 0.0f};
    std::uint32_t DrawOrderIndex = 0;
};

struct AutoRigParams
{
    std::uint8_t AlphaThreshold = 16;
    bool CanvasYUp = false;
    bool IncludeUnknownLayers = true;

    bool operator==(const AutoRigParams&) const = default;
    void Sanitize();
};

struct RigPlan
{
    std::vector<RigBone> Bones;
    std::vector<LayerBinding> LayerBindings;
    std::vector<std::uint32_t> DrawOrder;
    std::vector<LayerAnalysis> Analyses;
    std::uint32_t MatchedLayerCount = 0;
    std::uint32_t TotalLayerCount = 0;
};

std::string_view SemanticPartLabel(SemanticPartKind part);
std::string_view BodySideLabel(BodySide side);

// Analyzes semantic tokens and alpha bounds without mutating any layer RGBA bytes.
RigPlan BuildLayeredArtRigPlan(std::span<const ArtLayer> layers, const AutoRigParams& params = {});

// ---------------------------------------------------------------------------
// 4. CAD-to-Primitive Fitting (Plane, Sphere, Cylinder, Cone, Torus)
// ---------------------------------------------------------------------------

enum class PrimitiveType : std::uint8_t
{
    Unknown = 0,
    Plane = 1,
    Sphere = 2,
    Cylinder = 3,
    Cone = 4,
    Torus = 5
};

struct FittedPrimitive
{
    PrimitiveType Type = PrimitiveType::Unknown;
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Axis{0.0f, 1.0f, 0.0f};
    float Radius = 0.0f;
    float SecondaryRadius = 0.0f; // Minor tube radius for torus.
    float HalfAngleRadians = 0.0f; // Apex half-angle for cone.
    float RmsError = 0.0f;
    float MaxError = 0.0f;
    float CoveragePercent = 0.0f;
    std::vector<std::uint32_t> FaceIndices;
};

struct CadFitParams
{
    float DistanceTolerance = 0.02f; // Relative to mesh diagonal when UseRelativeTolerance is true.
    float NormalToleranceDegrees = 18.0f;
    std::uint32_t MaxRansacIterations = 128;
    float MinClusterFraction = 0.08f;
    std::uint32_t RandomSeed = 1337u;
    bool UseRelativeTolerance = true;
    bool SegmentMultiplePrimitives = true;

    bool operator==(const CadFitParams&) const = default;
    void Sanitize();
};

struct CadFitResult
{
    FittedPrimitive BestPrimitive;
    std::vector<FittedPrimitive> Primitives;
    std::vector<float> FaceResidualErrors;
    float TotalRmsError = 0.0f;
    float TotalCoveragePercent = 0.0f;
    float AbsoluteTolerance = 0.0f;
};

std::string_view PrimitiveTypeLabel(PrimitiveType type);

// Evaluates shortest unsigned distance from a 3D point to an analytic primitive surface.
float PointToPrimitiveDistance(const Mathematics::Vector3& point, const FittedPrimitive& primitive);

// Fits analytic primitives to a triangle tessellation using normal-cluster RANSAC and least squares.
CadFitResult FitCadPrimitives(const MeshData& mesh, const CadFitParams& params = {});

// ---------------------------------------------------------------------------
// Editor settings & unified diagnostics
// ---------------------------------------------------------------------------

enum class BakerMode : std::uint8_t
{
    MeshTextureBaking = 0,
    MultiviewTextureBaking = 1,
    LayeredArtAutoRigging = 2,
    CadPrimitiveFitting = 3
};

struct AssetBakersSettings
{
    BakerMode Mode = BakerMode::MeshTextureBaking;
    MeshBakeParams MeshBake;
    MultiviewBakeParams MultiviewBake;
    AutoRigParams AutoRig;
    CadFitParams CadFit;

    bool operator==(const AssetBakersSettings&) const = default;
    void Sanitize();
};

struct BakerDiagnostics
{
    BakerMode Mode = BakerMode::MeshTextureBaking;
    std::string PrimaryLine;
    std::string SecondaryLine;
    std::string SummaryLine;
};

std::string_view BakerModeLabel(BakerMode mode);

// Runs the active preview pipeline on built-in synthetic assets for live editor feedback.
BakerDiagnostics EvaluatePreviewDiagnostics(const AssetBakersSettings& settings);

// ---------------------------------------------------------------------------
// Shared numeric & ray/geometry helpers (used internally and by unit tests)
// ---------------------------------------------------------------------------

float SanitizeFloat(float value, float fallback = 0.0f);
ColorLinear SanitizeColor(const ColorLinear& color);
bool IntersectRayTriangle(const Mathematics::Vector3& origin,
                          const Mathematics::Vector3& direction,
                          const Mathematics::Vector3& v0,
                          const Mathematics::Vector3& v1,
                          const Mathematics::Vector3& v2,
                          float maxDistance,
                          float& outDistance);

// Procedural synthetic assets for previews and verification tests.
MeshData MakeUnitPlaneMesh(std::uint32_t subdivisions = 4);
MeshData MakeBoxMesh(float sizeX = 1.0f, float sizeY = 1.0f, float sizeZ = 1.0f);
MeshData MakeSphereMesh(float radius = 1.0f, std::uint32_t stacks = 16, std::uint32_t slices = 24);
MeshData MakeCylinderMesh(float radius = 0.7f,
                          float height = 1.8f,
                          std::uint32_t slices = 28,
                          bool includeCaps = true);
MeshData MakeConeMesh(float radius = 0.8f,
                      float height = 1.6f,
                      std::uint32_t slices = 28,
                      bool includeBase = true);
MeshData MakeTorusMesh(float majorRadius = 1.0f,
                       float minorRadius = 0.32f,
                       std::uint32_t majorSegments = 28,
                       std::uint32_t minorSegments = 16);
MeshData MakeCreaseCornerMesh();
std::vector<ArtLayer> MakeSampleLayeredCharacter();
CameraView RenderSyntheticCameraView(const MeshData& mesh,
                                     const Mathematics::Vector3& position,
                                     const Mathematics::Vector3& target,
                                     std::uint32_t width,
                                     std::uint32_t height,
                                     ColorLinear tint = ColorLinear(0.8f, 0.8f, 0.8f, 1.0f));

} // namespace GameEngine::AssetBakers
