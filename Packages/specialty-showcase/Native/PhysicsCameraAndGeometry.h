#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{

// 17. /fixed-step-flight-physics: Lift/drag/thrust/torque aerodynamic body integrator.
struct FlightState
{
    Mathematics::Vector3 Position{0.0f, 100.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 38.0f};
    Mathematics::Quaternion Orientation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 AngularVelocity{0.0f, 0.0f, 0.0f};
    float AngleOfAttackRad = 0.0f;
    float LiftMagnitude = 0.0f;
    float DragMagnitude = 0.0f;
};

struct FlightControlInput
{
    float Throttle = 0.65f;       // [0, 1]
    float Pitch = 0.1f;           // [-1, 1]
    float Roll = 0.0f;            // [-1, 1]
    float Yaw = 0.0f;             // [-1, 1]
    Mathematics::Vector3 WindVelocity{0.0f, 0.0f, 0.0f};
};

struct FlightBodyParams
{
    float MassKg = 950.0f;
    float WingAreaM2 = 14.5f;
    float MaxThrustN = 4800.0f;
    float AirDensity = 1.225f;
    float Gravity = 9.81f;
    float BaseDragCoeff = 0.028f;
    float StallAngleRad = 0.28f;
};

void StepFlightPhysics(FlightState& state,
                       const FlightControlInput& input,
                       const FlightBodyParams& params,
                       float fixedDt);

// 18. /traffic-collision-handoff: Kinematic-to-dynamic rigidbody handoff on impact threshold.
enum class TrafficBodyMode : std::uint8_t
{
    Kinematic = 0,
    Dynamic = 1
};

struct TrafficBodyState
{
    TrafficBodyMode Mode = TrafficBodyMode::Kinematic;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Velocity{0.0f, 0.0f, 12.0f};
    Mathematics::Vector3 AngularVelocity{0.0f, 0.0f, 0.0f};
    float MassKg = 1400.0f;
    float LastImpactImpulse = 0.0f;
    bool HandedOffThisStep = false;
};

bool EvaluateTrafficCollisionHandoff(TrafficBodyState& body,
                                     const Mathematics::Vector3& impactPoint,
                                     const Mathematics::Vector3& otherVelocity,
                                     float otherMassKg,
                                     float impulseThresholdNs,
                                     float restitution = 0.35f);

// 19. /exact-primitive-intersection-tests: Segment/triangle/AABB/sphere/OBB predicates.
struct Aabb3D
{
    Mathematics::Vector3 Min;
    Mathematics::Vector3 Max;
};

struct Obb3D
{
    Mathematics::Vector3 Center;
    Mathematics::Vector3 HalfExtents;
    Mathematics::Quaternion Orientation = Mathematics::Quaternion::Identity();
};

bool IntersectSegmentTriangle(const Mathematics::Vector3& p0,
                              const Mathematics::Vector3& p1,
                              const Mathematics::Vector3& v0,
                              const Mathematics::Vector3& v1,
                              const Mathematics::Vector3& v2,
                              float& outT);
bool IntersectSegmentAabb(const Mathematics::Vector3& p0,
                          const Mathematics::Vector3& p1,
                          const Aabb3D& box,
                          float& outTMin,
                          float& outTMax);
bool IntersectSegmentSphere(const Mathematics::Vector3& p0,
                            const Mathematics::Vector3& p1,
                            const Mathematics::Vector3& center,
                            float radius,
                            float& outT);
bool IntersectAabbAabb(const Aabb3D& a, const Aabb3D& b);
bool IntersectSphereAabb(const Mathematics::Vector3& center, float radius, const Aabb3D& box);
bool IntersectObbObb(const Obb3D& a, const Obb3D& b);

// 20. /curved-shape-contact-generation: Analytic sphere/capsule/cylinder contact generator.
struct ContactManifold
{
    bool HasContact = false;
    Mathematics::Vector3 Point;
    Mathematics::Vector3 Normal; // points from A toward B
    float PenetrationDepth = 0.0f;
};

struct Capsule3D
{
    Mathematics::Vector3 Start;
    Mathematics::Vector3 End;
    float Radius = 0.5f;
};

struct CylinderY3D
{
    Mathematics::Vector3 Center;
    float HalfHeight = 1.0f;
    float Radius = 0.5f;
};

ContactManifold GenerateSphereSphereContact(const Mathematics::Vector3& centerA, float radiusA,
                                            const Mathematics::Vector3& centerB, float radiusB);
ContactManifold GenerateSphereCapsuleContact(const Mathematics::Vector3& sphereCenter, float sphereRadius,
                                             const Capsule3D& capsule);
ContactManifold GenerateCapsuleCapsuleContact(const Capsule3D& a, const Capsule3D& b);
ContactManifold GenerateSphereCylinderContact(const Mathematics::Vector3& sphereCenter, float sphereRadius,
                                              const CylinderY3D& cylinder);

// 21. /terrain-aware-ski-camera: Slope-aligned pitch & clearance smoothing camera rig.
struct SkiCameraState
{
    Mathematics::Vector3 Position{0.0f, 3.5f, -7.0f};
    float SmoothedPitchRad = -0.25f;
    float SmoothedClearance = 2.5f;
};

struct SkiCameraParams
{
    float FollowDistance = 6.5f;
    float BaseHeightOffset = 2.2f;
    float MinGroundClearance = 1.4f;
    float SlopePitchInfluence = 0.7f;
    float PositionDamping = 8.0f;
    float PitchDamping = 6.0f;
};

void UpdateTerrainAwareSkiCamera(SkiCameraState& state,
                                 const Mathematics::Vector3& targetPos,
                                 const Mathematics::Vector3& targetForward,
                                 float terrainHeightAtCamera,
                                 float terrainSlopeRad,
                                 const SkiCameraParams& params,
                                 float dt);

// 22. /named-camera-views: Named pose presets with smooth cubic interpolation & blend weights.
struct NamedCameraPose
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Orientation = Mathematics::Quaternion::Identity();
    float FovDegrees = 60.0f;
};

class NamedCameraViewRegistry
{
public:
    void SetView(const std::string& name, const NamedCameraPose& pose);
    bool HasView(const std::string& name) const;
    int GetViewCount() const { return static_cast<int>(m_Views.Size()); }
    bool Interpolate(const std::string& fromName,
                     const std::string& toName,
                     float t,
                     NamedCameraPose& outPose) const;
    bool BlendWeighted(const std::vector<std::pair<std::string, float>>& weights,
                       NamedCameraPose& outPose) const;

private:
    FlatMap<std::string, NamedCameraPose> m_Views;
};

// 23. /free-camera-override: Non-destructive fly-camera takeover & clean handback stack.
struct FreeCameraInput
{
    float Forward = 0.0f;
    float Right = 0.0f;
    float Up = 0.0f;
    float YawDeltaRad = 0.0f;
    float PitchDeltaRad = 0.0f;
    float MoveSpeed = 8.0f;
};

class FreeCameraOverrideStack
{
public:
    void PushOverride(const NamedCameraPose& gameplayPose);
    void UpdateActive(const FreeCameraInput& input, float dt);
    bool PopOverride(NamedCameraPose& outRestoredPose);

    bool IsOverrideActive() const { return !m_SavedPoses.empty(); }
    int GetStackDepth() const { return static_cast<int>(m_SavedPoses.size()); }
    const NamedCameraPose& GetActivePose() const { return m_ActivePose; }

private:
    std::vector<NamedCameraPose> m_SavedPoses;
    NamedCameraPose m_ActivePose;
    float m_YawRad = 0.0f;
    float m_PitchRad = 0.0f;
};

// 24. /timber-joinery-cutting: Mortise/tenon & dovetail boolean profile CSG cut generator.
enum class JoineryKind : std::uint8_t
{
    MortiseAndTenon = 0,
    Dovetail = 1
};

struct TimberJoineryParams
{
    JoineryKind Kind = JoineryKind::MortiseAndTenon;
    float BeamWidth = 0.12f;
    float BeamHeight = 0.18f;
    float BeamLength = 0.60f;
    float JointDepth = 0.08f;
    float JointWidthRatio = 0.40f;
    float DovetailTaperRatio = 0.35f;
};

struct TimberJoineryResult
{
    float OriginalVolume = 0.0f;
    float RemovedVolume = 0.0f;
    float RemainingVolume = 0.0f;
    float TenonBaseWidth = 0.0f;
    float TenonTipWidth = 0.0f;
    std::vector<Aabb3D> RemainingSubBoxes;
};

TimberJoineryResult GenerateTimberJoineryCut(const TimberJoineryParams& params);

// 25. /silhouette-voxel-carving: Multi-view orthographic silhouette intersection voxel carving.
struct SilhouetteVoxelResult
{
    int Resolution = 0;
    std::vector<std::uint8_t> Occupancy; // res^3
    int SurvivingVoxels = 0;
    float FillRatio = 0.0f;
    Aabb3D TightBounds;
};

SilhouetteVoxelResult CarveVoxelsFromSilhouettes(int resolution,
                                                 const std::vector<std::uint8_t>& frontMaskXY,
                                                 const std::vector<std::uint8_t>& sideMaskZY,
                                                 const std::vector<std::uint8_t>& topMaskXZ);

// 26. /slab-split-grid-solving: Axis-aligned slab subdivision grid layout solver.
struct Rect2D
{
    float X = 0.0f;
    float Y = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
};

struct SlabGridResult
{
    std::vector<Rect2D> Cells;
    float TotalCellArea = 0.0f;
    bool HasOverlap = false;
};

SlabGridResult SolveSlabSplitGrid(const Rect2D& bounds,
                                  const std::vector<float>& weights,
                                  float gutter = 4.0f);

// 27. /physarum-slime-mold: Multi-agent sense/turn/deposit/diffuse/decay trail simulation.
struct PhysarumParams
{
    int GridSize = 32;
    int AgentCount = 64;
    int Steps = 24;
    float SensorAngleRad = 0.55f;
    float SensorDistance = 3.0f;
    float TurnSpeedRad = 0.45f;
    float StepSize = 1.0f;
    float DepositAmount = 0.8f;
    float DecayFactor = 0.92f;
    std::uint32_t Seed = 777u;
};

struct PhysarumResult
{
    std::vector<float> TrailMap;
    int GridSize = 0;
    float TotalTrail = 0.0f;
    float MaxTrail = 0.0f;
    float NonZeroFraction = 0.0f;
};

PhysarumResult SimulatePhysarumSlimeMold(const PhysarumParams& params);

} // namespace GameEngine::SpecialtyShowcase
