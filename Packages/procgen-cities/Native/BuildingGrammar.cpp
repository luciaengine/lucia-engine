#include "BuildingGrammar.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

void AppendTriangle(
    BuildingMesh& mesh,
    const Mathematics::Vector3& a,
    const Mathematics::Vector3& b,
    const Mathematics::Vector3& c,
    MeshPartTag tag)
{
    const Mathematics::Vector3 e1 = b - a;
    const Mathematics::Vector3 e2 = c - a;
    const Mathematics::Vector3 normal = Mathematics::Vector3::Cross(e1, e2).NormalizeOr(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Positions.size());
    mesh.Positions.push_back(a);
    mesh.Positions.push_back(b);
    mesh.Positions.push_back(c);
    mesh.Normals.push_back(normal);
    mesh.Normals.push_back(normal);
    mesh.Normals.push_back(normal);
    mesh.Indices.push_back(base);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
    mesh.TriangleTags.push_back(tag);
}

void AppendQuad(
    BuildingMesh& mesh,
    const Mathematics::Vector3& a,
    const Mathematics::Vector3& b,
    const Mathematics::Vector3& c,
    const Mathematics::Vector3& d,
    MeshPartTag tag)
{
    AppendTriangle(mesh, a, b, c, tag);
    AppendTriangle(mesh, a, c, d, tag);
}

Mathematics::Vector3 ToWorld(const Mathematics::Vector2& p, float y)
{
    return Mathematics::Vector3(p.x, y, p.y);
}

void AppendPanel(BuildingMesh& mesh, const Mathematics::Vector2& left, const Mathematics::Vector2& right,
                 float bottom, float top, MeshPartTag tag)
{
    AppendQuad(mesh, ToWorld(left, bottom), ToWorld(left, top), ToWorld(right, top), ToWorld(right, bottom), tag);
}

RoofType ChooseRoofType(ZoneType zone, const BuildingGrammarParams& params, DeterministicRng& rng)
{
    if (!params.EnableRoofVariety || zone == ZoneType::Commercial)
        return RoofType::Flat;
    const float roll = rng.NextFloat01();
    if (roll < 0.34f)
        return RoofType::Flat;
    if (roll < 0.68f)
        return RoofType::Gabled;
    return RoofType::Hipped;
}

OrientedBox2D InsetFootprint(const OrientedBox2D& box, float inset)
{
    OrientedBox2D out = box;
    out.HalfWidth = std::max(1.25f, box.HalfWidth - inset);
    out.HalfDepth = std::max(1.25f, box.HalfDepth - inset);
    return out;
}

void EmitRoofGeometry(
    BuildingMesh& mesh,
    const OrientedBox2D& topFootprint,
    float topY,
    RoofType roofType,
    float pitch)
{
    const auto c2 = topFootprint.GetCorners();
    const Mathematics::Vector3 p0 = ToWorld(c2[0], topY);
    const Mathematics::Vector3 p1 = ToWorld(c2[1], topY);
    const Mathematics::Vector3 p2 = ToWorld(c2[2], topY);
    const Mathematics::Vector3 p3 = ToWorld(c2[3], topY);

    if (roofType == RoofType::Flat)
    {
        // Outward normal (0, +1, 0) in right-handed Y-up space.
        AppendQuad(mesh, p0, p3, p2, p1, MeshPartTag::Roof);
        // Subtle perimeter parapet wall around flat roof.
        const float parapetH = 0.45f;
        const Mathematics::Vector3 q0(p0.x, topY + parapetH, p0.z);
        const Mathematics::Vector3 q1(p1.x, topY + parapetH, p1.z);
        const Mathematics::Vector3 q2(p2.x, topY + parapetH, p2.z);
        const Mathematics::Vector3 q3(p3.x, topY + parapetH, p3.z);
        AppendQuad(mesh, p0, q0, q1, p1, MeshPartTag::Roof);
        AppendQuad(mesh, p1, q1, q2, p2, MeshPartTag::Roof);
        AppendQuad(mesh, p2, q2, q3, p3, MeshPartTag::Roof);
        AppendQuad(mesh, p3, q3, q0, p0, MeshPartTag::Roof);
        return;
    }

    const bool alongU = topFootprint.HalfWidth >= topFootprint.HalfDepth;
    const float minorHalf = alongU ? topFootprint.HalfDepth : topFootprint.HalfWidth;
    const float majorHalf = alongU ? topFootprint.HalfWidth : topFootprint.HalfDepth;
    const float ridgeHeight = std::max(0.6f, minorHalf * pitch);
    const Mathematics::Vector2 majorAxis = alongU ? topFootprint.AxisU : topFootprint.AxisV;

    if (roofType == RoofType::Gabled)
    {
        const Mathematics::Vector3 rA = ToWorld(topFootprint.Center - majorAxis * majorHalf, topY + ridgeHeight);
        const Mathematics::Vector3 rB = ToWorld(topFootprint.Center + majorAxis * majorHalf, topY + ridgeHeight);
        if (alongU)
        {
            AppendQuad(mesh, p0, rA, rB, p1, MeshPartTag::Roof);
            AppendQuad(mesh, p2, rB, rA, p3, MeshPartTag::Roof);
            AppendTriangle(mesh, p3, rA, p0, MeshPartTag::Wall);
            AppendTriangle(mesh, p1, rB, p2, MeshPartTag::Wall);
        }
        else
        {
            AppendQuad(mesh, p1, rA, rB, p2, MeshPartTag::Roof);
            AppendQuad(mesh, p3, rB, rA, p0, MeshPartTag::Roof);
            AppendTriangle(mesh, p0, rA, p1, MeshPartTag::Wall);
            AppendTriangle(mesh, p2, rB, p3, MeshPartTag::Wall);
        }
        return;
    }

    // Hipped roof: inset ridge ends inward along the major axis.
    const float hipInset = std::min(minorHalf * 0.85f, majorHalf * 0.75f);
    const float ridgeHalf = std::max(0.25f, majorHalf - hipInset);
    const Mathematics::Vector3 rA = ToWorld(topFootprint.Center - majorAxis * ridgeHalf, topY + ridgeHeight);
    const Mathematics::Vector3 rB = ToWorld(topFootprint.Center + majorAxis * ridgeHalf, topY + ridgeHeight);

    if (alongU)
    {
        AppendQuad(mesh, p0, rA, rB, p1, MeshPartTag::Roof);
        AppendQuad(mesh, p2, rB, rA, p3, MeshPartTag::Roof);
        AppendTriangle(mesh, p3, rA, p0, MeshPartTag::Roof);
        AppendTriangle(mesh, p1, rB, p2, MeshPartTag::Roof);
    }
    else
    {
        AppendQuad(mesh, p1, rA, rB, p2, MeshPartTag::Roof);
        AppendQuad(mesh, p3, rB, rA, p0, MeshPartTag::Roof);
        AppendTriangle(mesh, p0, rA, p1, MeshPartTag::Roof);
        AppendTriangle(mesh, p2, rB, p3, MeshPartTag::Roof);
    }
}

} // namespace

GeneratedBuilding GenerateBuilding(
    const BuildingLot& lot,
    const BuildingGrammarParams& rawParams,
    std::uint32_t seed)
{
    BuildingGrammarParams params = rawParams;
    params.Sanitize();

    DeterministicRng rng((static_cast<std::uint64_t>(seed) << 32u) ^
                         (static_cast<std::uint64_t>(lot.Id) * 2654435761ull));

    GeneratedBuilding building;
    building.Id = lot.Id;
    building.LotId = lot.Id;
    building.Zone = lot.Zone;

    const int minFloors = lot.Zone == ZoneType::Commercial
        ? params.CommercialMinFloors
        : params.ResidentialMinFloors;
    const int maxFloors = lot.Zone == ZoneType::Commercial
        ? params.CommercialMaxFloors
        : params.ResidentialMaxFloors;
    const int floorCount = rng.RangeInt(minFloors, maxFloors);

    building.Roof = ChooseRoofType(lot.Zone, params, rng);
    building.Floors.reserve(static_cast<std::size_t>(floorCount));

    float currentElevation = 0.0f;
    for (int f = 0; f < floorCount; ++f)
    {
        BuildingFloor floor;
        floor.FloorIndex = f;
        floor.BaseElevation = currentElevation;
        floor.Height = f == 0 ? params.FloorHeight * 1.15f : params.FloorHeight;

        if (f == 0)
        {
            floor.Role = FloorRole::Podium;
            floor.Footprint = lot.Footprint;
        }
        else if (floorCount >= 5 && f >= floorCount - 2)
        {
            floor.Role = FloorRole::Crown;
            floor.Footprint = InsetFootprint(lot.Footprint, params.PodiumSetback + params.CrownSetback);
        }
        else
        {
            floor.Role = FloorRole::Shaft;
            floor.Footprint = floorCount >= 3
                ? InsetFootprint(lot.Footprint, params.PodiumSetback)
                : lot.Footprint;
        }

        const auto corners = floor.Footprint.GetCorners();
        for (int w = 0; w < 4; ++w)
        {
            const Mathematics::Vector2 a2 = corners[static_cast<std::size_t>(w)];
            const Mathematics::Vector2 b2 = corners[static_cast<std::size_t>((w + 1) % 4)];
            const Mathematics::Vector2 wallVec = b2 - a2;
            const float wallLen = Length2(wallVec);
            if (wallLen < 0.5f)
                continue;

            const Mathematics::Vector2 tangent = wallVec / wallLen;
            // Corners are ordered CCW relative to (AxisU, AxisV), so outward normal is right of tangent.
            const Mathematics::Vector2 outward = PerpRight(tangent);

            const int bayCount = std::max(1, static_cast<int>(std::floor(wallLen / params.BayWidth)));
            const float actualBayWidth = wallLen / static_cast<float>(bayCount);
            const int doorBay = (f == 0 && w == 0) ? (bayCount / 2) : -1;

            for (int b = 0; b < bayCount; ++b)
            {
                const float margin = actualBayWidth * params.WindowMarginRatio;
                const float openingWidth = actualBayWidth - margin * 2.0f;
                const float offset = static_cast<float>(b) * actualBayWidth + margin;

                FacadeBay bay;
                bay.WallIndex = w;
                bay.BayIndex = b;
                bay.OffsetAlongWall = offset;
                bay.Width = openingWidth;

                if (b == doorBay)
                {
                    bay.Kind = FacadeOpeningKind::Door;
                    bay.SillHeight = 0.0f;
                    bay.OpeningHeight = std::min(floor.Height * 0.78f, 2.5f);
                }
                else
                {
                    bay.Kind = FacadeOpeningKind::Window;
                    bay.SillHeight = floor.Height * 0.24f;
                    bay.OpeningHeight = floor.Height * 0.52f;
                }

                const float base = floor.BaseElevation;
                const float top = base + floor.Height;
                const float bottom = base + bay.SillHeight;
                const float head = bottom + bay.OpeningHeight;
                const auto left = a2 + tangent * offset;
                const auto right = left + tangent * openingWidth;
                const auto bayStart = a2 + tangent * (actualBayWidth * b);
                const auto bayEnd = a2 + tangent * (actualBayWidth * (b + 1));
                auto& mesh = building.Mesh;
                AppendPanel(mesh, bayStart, left, base, top, MeshPartTag::Wall);
                AppendPanel(mesh, right, bayEnd, base, top, MeshPartTag::Wall);
                AppendPanel(mesh, left, right, head, top, MeshPartTag::Wall);
                if (bay.Kind == FacadeOpeningKind::Door)
                    AppendPanel(mesh, left, right, bottom, head, MeshPartTag::Door);
                else
                {
                    AppendPanel(mesh, left, right, base, bottom, MeshPartTag::Wall);
                    // Keep the recess inside the corner pier so perpendicular rooms never overlap.
                    const auto depth = outward * std::min(1.2f, margin * 0.95f);
                    const auto backLeft = left - depth;
                    const auto backRight = right - depth;
                    AppendPanel(mesh, backLeft, backRight, bottom, head, MeshPartTag::Window);
                    AppendPanel(mesh, left, backLeft, bottom, head, MeshPartTag::Reveal);
                    AppendPanel(mesh, backRight, right, bottom, head, MeshPartTag::Reveal);
                    AppendQuad(mesh, ToWorld(left, bottom), ToWorld(backLeft, bottom),
                               ToWorld(backRight, bottom), ToWorld(right, bottom), MeshPartTag::Reveal);
                    AppendQuad(mesh, ToWorld(right, head), ToWorld(backRight, head),
                               ToWorld(backLeft, head), ToWorld(left, head), MeshPartTag::Reveal);
                    const auto middle = (left + right) * 0.5f;
                    AppendPanel(mesh, middle - tangent * 0.035f, middle + tangent * 0.035f,
                                bottom, head, MeshPartTag::Mullion);
                }

                floor.Bays.push_back(bay);
            }
        }

        // Top slab cap for this floor volume.
        const float topY = floor.BaseElevation + floor.Height;
        AppendQuad(
            building.Mesh,
            ToWorld(corners[0], topY),
            ToWorld(corners[3], topY),
            ToWorld(corners[2], topY),
            ToWorld(corners[1], topY),
            MeshPartTag::Slab);

        currentElevation = topY;
        building.Floors.push_back(std::move(floor));
    }

    building.TotalHeight = currentElevation;
    if (!building.Floors.empty())
    {
        EmitRoofGeometry(
            building.Mesh,
            building.Floors.back().Footprint,
            building.TotalHeight,
            building.Roof,
            params.RoofPitch);
    }

    return building;
}

std::vector<GeneratedBuilding> GenerateBuildingsForLots(
    const std::vector<BuildingLot>& lots,
    const BuildingGrammarParams& params,
    std::uint32_t seed)
{
    std::vector<GeneratedBuilding> buildings;
    buildings.reserve(lots.size());
    for (const BuildingLot& lot : lots)
        buildings.push_back(GenerateBuilding(lot, params, seed));
    return buildings;
}

} // namespace GameEngine::ProcgenCities
