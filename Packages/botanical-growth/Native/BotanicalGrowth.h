#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::BotanicalGrowth
{

// Shared triangle mesh container used by all clean-room botanical growth generators.
struct BotanicalMesh
{
    std::vector<Mathematics::Vector3> Positions;
    std::vector<Mathematics::Vector3> Normals;
    std::vector<Mathematics::Vector2> UVs;
    std::vector<std::uint32_t> Indices;

    std::uint32_t VertexCount() const { return static_cast<std::uint32_t>(Positions.size()); }
    std::uint32_t TriangleCount() const { return static_cast<std::uint32_t>(Indices.size() / 3u); }
    bool IsValid() const;
};

void RecomputeVertexNormals(BotanicalMesh& mesh);
float ComputeTriangleArea(const Mathematics::Vector3& a,
                          const Mathematics::Vector3& b,
                          const Mathematics::Vector3& c);
float ComputeTotalSurfaceArea(const BotanicalMesh& mesh);

// ---------------------------------------------------------------------------
// 1. Plant Growth Animation
// ---------------------------------------------------------------------------

struct GrowthAnimationParams
{
    float RevealWindow = 0.22f;
    float HierarchyWeight = 0.5f;
    float DistanceWeight = 0.5f;
    float CurvePower = 1.0f;
    float PreviewAge = 0.55f;
    bool SmoothStep = true;

    bool operator==(const GrowthAnimationParams&) const = default;
    void Sanitize();
};

struct VertexGrowthData
{
    std::vector<float> BirthTimes;
    std::vector<float> GeodesicDistances;
    std::vector<std::uint32_t> SupportDepths;
    float MaxDistance = 0.0f;
    std::uint32_t MaxDepth = 0u;
};

BotanicalMesh MakeHierarchySampleMesh(std::uint32_t stemRings = 8u, std::uint32_t branchCount = 4u);

VertexGrowthData ComputeVertexBirthTimes(const BotanicalMesh& mesh,
                                         std::span<const std::uint32_t> rootVertices,
                                         std::span<const std::uint32_t> vertexSupportDepths,
                                         const GrowthAnimationParams& params);

float EvaluateGrowthReveal(float birthTime, float age, const GrowthAnimationParams& params);

std::vector<float> EvaluateGrowthRevealField(const VertexGrowthData& data,
                                             float age,
                                             const GrowthAnimationParams& params);

// ---------------------------------------------------------------------------
// 2. Plant Growth Morph Rig
// ---------------------------------------------------------------------------

enum class MorphPartKind : std::uint8_t
{
    Wood = 0,
    Twig = 1,
    Tube = 2,
    Pop = 3
};

std::string_view MorphPartKindLabel(MorphPartKind kind);

struct MorphNodeInput
{
    int ParentIndex = -1;
    MorphPartKind Kind = MorphPartKind::Wood;
    Mathematics::Vector3 BasePosition;
    Mathematics::Vector3 TipPosition;
    float Radius = 0.05f;
    float LocalDurationScale = 1.0f;
};

struct MorphRigParams
{
    float WoodDuration = 0.36f;
    float TwigDuration = 0.26f;
    float TubeDuration = 0.22f;
    float PopDuration = 0.14f;
    float PreviewAge = 0.65f;

    bool operator==(const MorphRigParams&) const = default;
    void Sanitize();
};

struct MorphBinding
{
    std::uint32_t NodeIndex = 0u;
    int ParentIndex = -1;
    MorphPartKind Kind = MorphPartKind::Wood;
    float ArrivalTime = 0.0f;
    float CompleteTime = 1.0f;
    float ParentAttachT = 1.0f;
    Mathematics::Vector3 BasePosition;
    Mathematics::Vector3 TipPosition;
    float Radius = 0.05f;
};

struct MorphRig
{
    std::vector<MorphBinding> Bindings;
    bool IsCausallyValid = true;
    float MaxDetachmentDistance = 0.0f;
};

struct MorphNodePose
{
    Mathematics::Vector3 EvaluatedBase;
    Mathematics::Vector3 EvaluatedTip;
    float GrowthProgress = 0.0f;
    float PopScale = 0.0f;
    bool Active = false;
};

std::vector<MorphNodeInput> MakeSampleMorphSkeleton();

MorphRig CompilePlantMorphRig(std::span<const MorphNodeInput> nodes,
                              const MorphRigParams& params);

std::vector<MorphNodePose> EvaluateMorphRig(const MorphRig& rig, float age);

float MeasureMaxMorphDetachment(const MorphRig& rig, std::uint32_t ageSamples = 32u);

// ---------------------------------------------------------------------------
// 3. Trellis-Guided Growth
// ---------------------------------------------------------------------------

struct TrellisGrid
{
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 AxisU{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 AxisV{0.0f, 1.0f, 0.0f};
    float Width = 2.0f;
    float Height = 3.0f;
    std::uint32_t Columns = 8u;
    std::uint32_t Rows = 12u;
};

struct TrellisGrowthParams
{
    std::uint32_t Steps = 24u;
    float SegmentLength = 0.16f;
    float AttractionWeight = 0.70f;
    float TangentAlignWeight = 0.55f;
    float ClimbStiffness = 0.40f;
    float UpwardBias = 0.35f;
    float TrellisOffset = 0.04f;
    float AttractionRadius = 2.5f;

    bool operator==(const TrellisGrowthParams&) const = default;
    void Sanitize();
};

struct TrellisQueryResult
{
    Mathematics::Vector3 NearestPoint;
    Mathematics::Vector3 SurfaceNormal{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 ClimbTangent{0.0f, 1.0f, 0.0f};
    float Distance = 0.0f;
    float U = 0.0f;
    float V = 0.0f;
};

struct TrellisBranchPath
{
    std::vector<Mathematics::Vector3> Points;
    std::vector<Mathematics::Vector3> Tangents;
    float InitialDistanceToTrellis = 0.0f;
    float FinalDistanceToTrellis = 0.0f;
    float MeanDistanceToTrellis = 0.0f;
};

TrellisQueryResult QueryNearestTrellisPoint(const TrellisGrid& grid,
                                            const Mathematics::Vector3& point);

TrellisBranchPath GrowBranchTowardTrellis(const TrellisGrid& grid,
                                          const Mathematics::Vector3& startPoint,
                                          const Mathematics::Vector3& startDirection,
                                          const TrellisGrowthParams& params);

// ---------------------------------------------------------------------------
// 4. Branch Collar Welding
// ---------------------------------------------------------------------------

struct BranchCollarParams
{
    float TrunkRadius = 0.55f;
    float TrunkHeight = 3.0f;
    std::uint32_t TrunkRadialSegments = 20u;
    std::uint32_t TrunkHeightSegments = 12u;
    float BranchRadius = 0.22f;
    float BranchLength = 1.1f;
    float BranchHeightRatio = 0.55f;
    float BranchAzimuthRadians = 0.0f;
    float BranchPitchRadians = 0.35f;
    std::uint32_t CollarRings = 5u;
    float CollarFlare = 0.12f;
    float HermiteTangentScale = 0.55f;

    bool operator==(const BranchCollarParams&) const = default;
    void Sanitize();
};

struct CollarWeldResult
{
    BotanicalMesh Mesh;
    std::uint32_t RemovedPatchQuadCount = 0u;
    std::uint32_t CollarTriangleCount = 0u;
    std::uint32_t NonManifoldEdgeCount = 0u;
    std::uint32_t InconsistentWindingEdgeCount = 0u;
    float MinOutwardAlignment = 1.0f;
    std::vector<std::uint32_t> RimVertexIndices;
    std::vector<std::uint32_t> BranchBaseRingIndices;
};

CollarWeldResult BuildWeldedBranchCollar(const BranchCollarParams& params);

// ---------------------------------------------------------------------------
// 5. Procedural Bark Sculpting
// ---------------------------------------------------------------------------

struct BarkSculptParams
{
    std::uint32_t Seed = 1337u;
    float BaseRadius = 0.45f;
    float Height = 3.5f;
    std::uint32_t ButtressCount = 5u;
    float ButtressAmplitude = 0.28f;
    float ButtressHeight = 1.1f;
    float ButtressSharpness = 2.2f;
    std::uint32_t RibCount = 14u;
    float RibAmplitude = 0.045f;
    float RibTwist = 0.35f;
    float FurrowDepth = 0.03f;
    std::uint32_t StripWidth = 64u;
    std::uint32_t StripHeight = 64u;

    bool operator==(const BarkSculptParams&) const = default;
    void Sanitize();
};

struct RootButtressAnchor
{
    float Angle = 0.0f;
    float AngularWidth = 0.35f;
    float Amplitude = 0.28f;
    float DecayHeight = 1.1f;
};

struct BarkRibAnchor
{
    float Angle = 0.0f;
    float Frequency = 14.0f;
    float Amplitude = 0.045f;
    float Twist = 0.35f;
    float PhaseOffset = 0.0f;
};

struct BarkProfile
{
    BarkSculptParams Params;
    std::vector<RootButtressAnchor> Buttresses;
    std::vector<BarkRibAnchor> Ribs;
};

struct BarkSample
{
    float Radius = 0.0f;
    float Displacement = 0.0f;
    Mathematics::Vector3 Normal{1.0f, 0.0f, 0.0f};
};

struct BarkStrip
{
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    std::vector<float> Displacements;
    std::vector<Mathematics::Vector3> Normals;
};

BarkProfile CreateBarkProfile(const BarkSculptParams& params);

float EvaluateBarkRadius(const BarkProfile& profile, float theta, float y);

BarkSample EvaluateBarkSample(const BarkProfile& profile, float theta, float y);

BarkStrip BakeBarkStrip(const BarkProfile& profile);

BotanicalMesh BuildSculptedBarkMesh(const BarkProfile& profile,
                                    std::uint32_t radialSegments = 32u,
                                    std::uint32_t heightSegments = 24u);

// ---------------------------------------------------------------------------
// 6. Differential Growth Meshes
// ---------------------------------------------------------------------------

struct DifferentialGrowthParams
{
    std::uint32_t Iterations = 32u;
    float TimeStep = 0.08f;
    float GrowthRate = 0.05f;
    float EdgeBias = 1.6f;
    float SpringStiffness = 0.65f;
    float RepulsionRadius = 0.24f;
    float RepulsionStrength = 0.18f;
    float SmoothingStrength = 0.12f;
    float MaxDisplacementPerStep = 0.05f;
    float MaxRestLengthFactor = 3.2f;

    bool operator==(const DifferentialGrowthParams&) const = default;
    void Sanitize();
};

struct DifferentialGrowthSheet
{
    BotanicalMesh Mesh;
    std::vector<std::uint32_t> EdgeA;
    std::vector<std::uint32_t> EdgeB;
    std::vector<float> InitialRestLengths;
    std::vector<float> EdgeRestLengths;
    std::vector<std::uint8_t> PinnedMask;
    std::vector<float> GrowthWeights;
    float InitialArea = 0.0f;
    float CurrentArea = 0.0f;
    std::uint32_t CompletedIterations = 0u;
};

DifferentialGrowthSheet MakeRadialLeafSheet(std::uint32_t rings = 4u,
                                            std::uint32_t sectors = 16u,
                                            float radius = 1.0f,
                                            bool pinCenter = true);

void StepDifferentialGrowth(DifferentialGrowthSheet& sheet,
                            const DifferentialGrowthParams& params,
                            std::uint32_t iterations);

// ---------------------------------------------------------------------------
// Aggregate Settings & Metrics for Editor Panel
// ---------------------------------------------------------------------------

enum class BotanicalStage : std::uint8_t
{
    GrowthAnimation = 0,
    MorphRig = 1,
    TrellisGrowth = 2,
    BranchCollar = 3,
    BarkSculpt = 4,
    DifferentialGrowth = 5
};

std::string_view BotanicalStageLabel(BotanicalStage stage);

struct BotanicalSettings
{
    BotanicalStage Stage = BotanicalStage::GrowthAnimation;
    GrowthAnimationParams Growth;
    MorphRigParams Morph;
    TrellisGrowthParams Trellis;
    BranchCollarParams Collar;
    BarkSculptParams Bark;
    DifferentialGrowthParams Differential;

    bool operator==(const BotanicalSettings&) const = default;
    void Sanitize();
};

struct BotanicalMetrics
{
    BotanicalStage Stage = BotanicalStage::GrowthAnimation;
    std::uint32_t VertexCount = 0u;
    std::uint32_t TriangleCount = 0u;
    float PrimaryValue = 0.0f;
    float SecondaryValue = 0.0f;
    bool Valid = true;
};

BotanicalMetrics EvaluateStageMetrics(const BotanicalSettings& settings);

} // namespace GameEngine::BotanicalGrowth
