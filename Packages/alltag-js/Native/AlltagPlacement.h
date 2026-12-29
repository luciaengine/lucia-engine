#pragma once

#include "AlltagTypes.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine::AlltagJs
{

using PolygonXZ = std::vector<AlltagVec2>;

struct SiteArea
{
    std::string Id;
    PolygonXZ Area;
    std::string Role; // "", "market", "shelter"
    float Yaw = 0.0f;
};

struct SiteSurface
{
    std::string Id;
    PolygonXZ Area;
    float Y = 0.0f;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    std::string Role; // "", "counter"
};

struct SiteSocket
{
    std::string Id;
    std::string Role; // "water", "hook"
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Direction{0.0f, 0.0f, 1.0f};
};

struct SiteWall
{
    std::string Id;
    AlltagVec2 A{};
    AlltagVec2 B{};
    float Height = 2.4f;
};

struct SiteDoorSwing
{
    AlltagVec2 Hinge{};
    float Radius = 0.9f;
    float FromAngle = 0.0f;
    float ToAngle = 1.5707963f;
};

struct SiteSurvey
{
    std::string Id = "site";
    PolygonXZ Bounds;
    std::function<float(float, float)> HeightAt;
    std::function<Mathematics::Vector3(float, float)> NormalAt;
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    AlltagRigidFrame Frame = AlltagRigidFrame::Identity();
    float MaxSlopeDeg = 16.0f;
    float Tolerance = 0.012f;

    bool HasWaiting = false;
    AlltagVec2 Waiting{};

    std::vector<SiteArea> Areas;
    std::vector<SiteArea> Shelters;
    std::vector<SiteSurface> Surfaces;
    std::vector<SiteSocket> Sockets;
    std::vector<SiteWall> Walls;
    std::vector<PolygonXZ> Paths;
    std::vector<PolygonXZ> Lanes;
    std::vector<PolygonXZ> Occupied;
    std::vector<PolygonXZ> Sightlines;
    std::vector<PolygonXZ> Edges;
    std::vector<SiteDoorSwing> Doors;
};

struct PlacementCandidate
{
    bool HasAt = false;
    AlltagVec2 At{};
    float Yaw = 0.0f;
    std::string Socket;
    std::string Wall;
    float Along = 0.5f;
    float Height = 1.62f;
    std::string Surface;
    float Priority = 0.0f;
    PolygonXZ Area;
};

struct PlacementRequest
{
    std::string Id;
    std::string Kind;
    std::string Prefer;
    float Reach = 1.5f;
    bool HasWearOverride = false;
    float WearOverride = 0.35f;
    std::vector<PlacementCandidate> Candidates;
};

struct PlacementRow
{
    std::string Id;
    std::string SiteId;
    AlltagPlan Plan{};
    AlltagRigidFrame Local{};
    std::array<float, 16> Matrix{};
    AlltagAttachmentMode Mode = AlltagAttachmentMode::Ground;
    std::string Fixture;
    std::vector<PolygonXZ> Occupied;
    std::vector<PolygonXZ> Clearance;
};

struct PlacementRejection
{
    std::string Id;
    std::string Kind;
    std::string Reason;
};

struct PlaceSetOptions
{
    bool HasExplicitItems = false;
    std::vector<PlacementRequest> Items;
    AlltagPlacementGroup Group = AlltagPlacementGroup::Auto;
    uint32_t Seed = 1981u;
    float Density = 1.0f;
    std::vector<PlacementRow> Preserve;
    AlltagStyle Style{};
};

struct PlaceSetResult
{
    std::vector<PlacementRow> Placed;
    std::vector<PlacementRejection> Rejected;
};

PlaceSetResult PlaceSet(const SiteSurvey& site, const PlaceSetOptions& options = {});
PlacementRow MovePlacement(const PlacementRow& row,
                           const AlltagRigidFrame& local,
                           const AlltagRigidFrame& frame = AlltagRigidFrame::Identity(),
                           const Mathematics::Vector3& up = Mathematics::Vector3(0.0f, 1.0f, 0.0f));

struct ContactPatch
{
    std::string ObjectId;
    std::string PartId;
    Mathematics::Vector3 At{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float Radius = 0.018f;
    float Wetness = 0.0f;
    float Snow = 0.0f;
    float Dirt = 0.0f;
};

enum class AlltagEffectEventType : uint8_t
{
    Press = 0u,
    Track = 1u,
    Drip = 2u,
};

struct AlltagEffectEvent
{
    AlltagEffectEventType Type = AlltagEffectEventType::Press;
    std::string ObjectId;
    std::string PartId;
    Mathematics::Vector3 At{};
    Mathematics::Vector3 From{};
    Mathematics::Vector3 Direction{0.0f, 1.0f, 0.0f};
    float Radius = 0.018f;
    float Distance = 0.0f;
    float Liters = 0.0f;
};

struct EffectsResult
{
    std::vector<ContactPatch> Patches;
    std::vector<AlltagEffectEvent> Events;
};

EffectsResult EffectsBetween(const AlltagPlan& previous,
                             const AlltagPlan& current,
                             const AlltagRigidFrame& frame = AlltagRigidFrame::Identity(),
                             float wetness = 0.0f,
                             float snow = 0.0f,
                             float dirt = 0.0f);

struct StackRow
{
    std::string Id;
    std::array<float, 16> Matrix{};
};

bool StackObjects(const std::vector<AlltagPlan>& plans,
                  std::vector<StackRow>& outRows,
                  std::string* outError = nullptr,
                  const AlltagRigidFrame& frame = AlltagRigidFrame::Identity());

struct BikeFitQuery
{
    int32_t Slot = 0;
    float Radius = 0.34f;
    float TireWidth = 0.042f;
    float BarWidth = 0.61f;
    float Wheelbase = 1.07f;
    std::vector<int32_t> OccupiedSlots;
};

struct BikeFitResult
{
    bool Ok = false;
    std::string Reason;
    int32_t Slot = 0;
    Mathematics::Vector3 Front{};
    Mathematics::Vector3 Rear{};
    Mathematics::Vector3 Entry{};
    Mathematics::Vector3 Direction{0.0f, 0.0f, -1.0f};
};

BikeFitResult FitBicycle(const AlltagPlan& bikeRackPlan, const BikeFitQuery& query = {});

PolygonXZ MakeRectPolygon(float minX, float minZ, float maxX, float maxZ);

} // namespace GameEngine::AlltagJs
