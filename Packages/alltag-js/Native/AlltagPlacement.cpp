#include "AlltagPlacement.h"
#include "AlltagCatalog.h"
#include "AlltagMath.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace GameEngine::AlltagJs
{
namespace
{

float Dist2D(const AlltagVec2& a, const AlltagVec2& b) noexcept
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

float Orient2D(const AlltagVec2& a, const AlltagVec2& b, const AlltagVec2& c) noexcept
{
    return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
}

bool PointInPolygon(const AlltagVec2& p, const PolygonXZ& poly) noexcept
{
    if (poly.size() < 3u)
        return false;
    bool inside = false;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        const AlltagVec2& a = poly[i];
        const AlltagVec2& b = poly[(i + 1u) % poly.size()];
        if (std::fabs(Orient2D(a, b, p)) < 1e-6f && Dist2D(a, p) + Dist2D(b, p) < Dist2D(a, b) + 1e-5f)
            return true;
        if ((a.z > p.z) != (b.z > p.z))
        {
            const float xCross = (b.x - a.x) * (p.z - a.z) / (b.z - a.z) + a.x;
            if (p.x < xCross)
                inside = !inside;
        }
    }
    return inside;
}

bool SegmentsCross(const AlltagVec2& a, const AlltagVec2& b, const AlltagVec2& c, const AlltagVec2& d) noexcept
{
    return (Orient2D(a, b, c) * Orient2D(a, b, d) < -1e-10f) &&
           (Orient2D(c, d, a) * Orient2D(c, d, b) < -1e-10f);
}

bool PolygonsCross(const PolygonXZ& p, const PolygonXZ& q) noexcept
{
    for (std::size_t i = 0; i < p.size(); ++i)
    {
        const AlltagVec2& a = p[i];
        const AlltagVec2& b = p[(i + 1u) % p.size()];
        for (std::size_t j = 0; j < q.size(); ++j)
        {
            const AlltagVec2& c = q[j];
            const AlltagVec2& d = q[(j + 1u) % q.size()];
            if (SegmentsCross(a, b, c, d))
                return true;
        }
    }
    return false;
}

bool PolygonsOverlap(const PolygonXZ& a, const PolygonXZ& b) noexcept
{
    if (a.empty() || b.empty())
        return false;
    for (const auto& p : a)
        if (PointInPolygon(p, b)) return true;
    for (const auto& p : b)
        if (PointInPolygon(p, a)) return true;
    return PolygonsCross(a, b);
}

bool PolygonContains(const PolygonXZ& outer, const PolygonXZ& inner) noexcept
{
    for (const auto& p : inner)
        if (!PointInPolygon(p, outer)) return false;
    return !PolygonsCross(inner, outer);
}

PolygonXZ BoxOutlineXZ(const AlltagBox& box)
{
    const Mathematics::Vector3 right = Math::SafeNormalize(Math::Cross(box.Up, box.Direction), Math::kAxisX);
    std::array<AlltagVec2, 8> pts{};
    for (int i = 0; i < 8; ++i)
    {
        const float sx = (i & 1) ? 0.5f : -0.5f;
        const float sy = (i & 2) ? 0.5f : -0.5f;
        const float sz = (i & 4) ? 0.5f : -0.5f;
        const Mathematics::Vector3 p = box.Position +
            right * (sx * box.Size.x) +
            box.Up * (sy * box.Size.y) +
            box.Direction * (sz * box.Size.z);
        pts[static_cast<std::size_t>(i)] = {p.x, p.z};
    }

    std::sort(pts.begin(), pts.end(), [](const AlltagVec2& a, const AlltagVec2& b) {
        return a.x < b.x || (a.x == b.x && a.z < b.z);
    });

    auto halfHull = [](const std::array<AlltagVec2, 8>& sorted, bool rev) {
        PolygonXZ h;
        for (std::size_t k = 0; k < sorted.size(); ++k)
        {
            const AlltagVec2& p = sorted[rev ? (sorted.size() - 1u - k) : k];
            while (h.size() > 1u && Orient2D(h[h.size() - 2u], h.back(), p) <= 1e-6f)
                h.pop_back();
            h.push_back(p);
        }
        if (!h.empty())
            h.pop_back();
        return h;
    };

    PolygonXZ hull = halfHull(pts, false);
    PolygonXZ upper = halfHull(pts, true);
    hull.insert(hull.end(), upper.begin(), upper.end());
    return hull;
}

PolygonXZ DoorSwingPolygon(const SiteDoorSwing& door)
{
    const float span = std::fabs(door.ToAngle - door.FromAngle);
    const int n = std::max(4, static_cast<int>(std::ceil(span / 0.12f)));
    const float r = door.Radius / std::max(0.1f, std::cos((door.ToAngle - door.FromAngle) / (2.0f * static_cast<float>(n))));
    PolygonXZ poly;
    poly.reserve(static_cast<std::size_t>(n) + 2u);
    poly.push_back(door.Hinge);
    for (int i = 0; i <= n; ++i)
    {
        const float a = door.FromAngle + (door.ToAngle - door.FromAngle) * (static_cast<float>(i) / static_cast<float>(n));
        poly.push_back({door.Hinge.x + r * std::cos(a), door.Hinge.z + r * std::sin(a)});
    }
    return poly;
}

AlltagRigidFrame MakeTangentFrame(float x, float z, float yaw, const Mathematics::Vector3& normal, float h) noexcept
{
    const Mathematics::Vector3 y = Math::SafeNormalize(normal, Math::kAxisY);
    const Mathematics::Vector3 heading(std::sin(yaw), 0.0f, std::cos(yaw));
    const Mathematics::Vector3 xAxis = Math::SafeNormalize(Math::Cross(y, heading), Math::kAxisX);
    AlltagRigidFrame f{};
    f.X = xAxis;
    f.Y = y;
    f.Z = Math::Cross(xAxis, y);
    f.Origin = Mathematics::Vector3(x, h, z);
    return f;
}

bool FitGroundFrame(const SiteSurvey& site, float x, float z, float yaw, const AlltagPlan& plan, AlltagRigidFrame& outFrame)
{
    const auto heightFn = site.HeightAt ? site.HeightAt : std::function<float(float, float)>([](float, float) { return 0.0f; });
    const float h = heightFn(x, z);
    constexpr float kD = 0.02f;
    Mathematics::Vector3 n = site.NormalAt
        ? site.NormalAt(x, z)
        : Mathematics::Vector3(heightFn(x - kD, z) - heightFn(x + kD, z), 2.0f * kD,
                               heightFn(x, z - kD) - heightFn(x, z + kD));
    if (!std::isfinite(h) || !Math::IsFinite(n) || n.y <= 0.0f)
        return false;

    AlltagRigidFrame f = MakeTangentFrame(x, z, yaw, n, h);
    const float threshold = std::cos(site.MaxSlopeDeg * Math::kDegToRad);
    if (!site.HeightAt)
    {
        if (f.Y.y < threshold) return false;
        outFrame = f;
        return true;
    }

    const AlltagObjectPose rest = DescribeObject(plan);
    std::vector<Mathematics::Vector3> localContacts;
    for (const auto& c : rest.Contacts)
        if (c.Active && c.Role == "ground")
            localContacts.push_back(c.Position);

    // Least-squares plane fit through the active ground contacts.
    if (localContacts.size() >= 3u)
    {
        for (int pass = 0; pass < 4; ++pass)
        {
            Mathematics::Vector3 mean(0.0f, 0.0f, 0.0f);
            std::vector<Mathematics::Vector3> pts;
            pts.reserve(localContacts.size());
            for (const auto& lc : localContacts)
            {
                const Mathematics::Vector3 wp = Math::TransformPoint(f, lc);
                const float py = heightFn(wp.x, wp.z);
                if (!std::isfinite(py)) return false;
                pts.emplace_back(wp.x, py, wp.z);
                mean = mean + pts.back();
            }
            mean = mean * (1.0f / static_cast<float>(pts.size()));
            float xx = 0.0f, xz = 0.0f, zz = 0.0f, xy = 0.0f, zy = 0.0f;
            for (const auto& p : pts)
            {
                const float u = p.x - mean.x;
                const float v = p.y - mean.y;
                const float w = p.z - mean.z;
                xx += u * u;
                xz += u * w;
                zz += w * w;
                xy += u * v;
                zy += w * v;
            }
            const float den = xx * zz - xz * xz;
            if (den < 1e-8f) break;
            const float dx = (xy * zz - zy * xz) / den;
            const float dz = (zy * xx - xy * xz) / den;
            f = MakeTangentFrame(x, z, yaw, Mathematics::Vector3(-dx, 1.0f, -dz),
                                 mean.y + (x - mean.x) * dx + (z - mean.z) * dz);
        }
    }

    if (!localContacts.empty())
    {
        float minOff = 1e9f;
        float maxOff = -1e9f;
        for (const auto& lc : localContacts)
        {
            const Mathematics::Vector3 wp = Math::TransformPoint(f, lc);
            const float off = heightFn(wp.x, wp.z) - wp.y;
            minOff = std::min(minOff, off);
            maxOff = std::max(maxOff, off);
        }
        if (!std::isfinite(maxOff) || (maxOff - minOff) > site.Tolerance)
            return false;
        f.Origin.y += maxOff;
    }

    if (f.Y.y < threshold)
        return false;
    outFrame = f;
    return true;
}

struct SupportResult
{
    AlltagRigidFrame Frame;
    AlltagAttachmentMode Mode = AlltagAttachmentMode::Ground;
    std::string Fixture;
    PolygonXZ Area;
};

bool ResolveSupport(const SiteSurvey& site,
                    const AlltagPlan& plan,
                    const PlacementCandidate& c,
                    SupportResult& out)
{
    const AlltagCatalogEntry& entry = GetCatalogEntry(plan.KindIndex);
    const auto heightFn = site.HeightAt ? site.HeightAt : std::function<float(float, float)>([](float, float) { return 0.0f; });

    if (!c.Socket.empty())
    {
        for (const auto& sock : site.Sockets)
        {
            if (sock.Id == c.Socket && sock.Role == "hook" && entry.IsTool)
            {
                const AlltagObjectPose rest = DescribeObject(plan);
                const AlltagAnchor* eye = rest.FindAnchor("eye");
                if (!eye) return false;
                const float yaw = std::atan2(sock.Direction.x, sock.Direction.z);
                const AlltagRigidFrame f = Math::Hinge(Math::kAxisY, yaw, eye->Position, sock.Position);
                AlltagPlan testPlan = plan;
                testPlan.Attachment = AlltagAttachmentMode::Hung;
                const AlltagObjectPose posed = DescribeObject(testPlan, f);
                for (const auto& k : posed.Contacts)
                    if (k.Position.y < heightFn(k.Position.x, k.Position.z) - 0.001f)
                        return false;
                out = {f, AlltagAttachmentMode::Hung, sock.Id, {}};
                return true;
            }
        }
        return false;
    }

    if (!c.Wall.empty() && (entry.IsTool || plan.Kind == "toolRack"))
    {
        for (const auto& wall : site.Walls)
        {
            if (wall.Id != c.Wall) continue;
            const float dx = wall.B.x - wall.A.x;
            const float dz = wall.B.z - wall.A.z;
            const float length = std::hypot(dx, dz);
            if (std::min(c.Along, 1.0f - c.Along) * length < plan.Size.x * 0.5f)
                return false;
            const float yaw = std::atan2(-dz, dx);
            const float wx = wall.A.x + c.Along * dx;
            const float wz = wall.A.z + c.Along * dz;
            if (plan.Kind == "toolRack")
            {
                if (c.Height < 0.1f || c.Height + plan.Size.y > wall.Height) return false;
                const float wy = heightFn(wx, wz) + c.Height;
                out = {Math::Hinge(Math::kAxisY, yaw, Math::kOrigin, Mathematics::Vector3(wx, wy, wz)),
                       AlltagAttachmentMode::Mounted, wall.Id, {}};
                return true;
            }
            const float r = entry.ShaftRadius > 0.0f ? entry.ShaftRadius : 0.016f;
            const AlltagRigidFrame home = Math::Compose(Math::Hinge(Math::kAxisY, yaw), Math::Hinge(Math::kAxisX, -0.15f));
            const Mathematics::Vector3 wallPt(wx, 0.0f, wz);
            const Mathematics::Vector3 topOff = Math::TransformPoint(home, Mathematics::Vector3(0.0f, plan.Size.y - 0.006f, -r));
            AlltagRigidFrame f = home;
            f.Origin = wallPt - topOff;
            AlltagPlan testPlan = plan;
            testPlan.Attachment = AlltagAttachmentMode::Leaning;
            const AlltagObjectPose posed = DescribeObject(testPlan, f);
            if (!posed.Contacts.empty())
                f.Origin.y += heightFn(posed.Contacts[0].Position.x, posed.Contacts[0].Position.z) - posed.Contacts[0].Position.y;
            if (f.Origin.y + plan.Size.y > heightFn(wx, wz) + wall.Height) return false;
            out = {f, AlltagAttachmentMode::Leaning, wall.Id, {}};
            return true;
        }
        return false;
    }

    const float x = c.HasAt ? c.At.x : 0.0f;
    const float z = c.HasAt ? c.At.z : 0.0f;
    float yaw = c.Yaw;
    if (plan.Kind == "timetable" || plan.Kind == "stopSign")
    {
        if (!site.HasWaiting) return false;
        yaw = std::atan2(site.Waiting.x - x, site.Waiting.z - z);
    }

    if (!c.Surface.empty())
    {
        for (const auto& s : site.Surfaces)
        {
            if (s.Id != c.Surface) continue;
            const Mathematics::Vector3 n = Math::SafeNormalize(s.Normal, Math::kAxisY);
            if (n.y < std::cos(site.MaxSlopeDeg * Math::kDegToRad)) return false;
            out = {MakeTangentFrame(x, z, yaw, n, s.Y), AlltagAttachmentMode::Resting, s.Id, s.Area};
            return true;
        }
        return false;
    }

    AlltagRigidFrame gf{};
    if (!FitGroundFrame(site, x, z, yaw, plan, gf))
        return false;
    out = {gf, AlltagAttachmentMode::Ground, {}, {}};
    return true;
}

bool PolyListIntersects(const std::vector<PolygonXZ>& a, const std::vector<PolygonXZ>& b) noexcept
{
    for (const auto& p : a)
        for (const auto& q : b)
            if (PolygonsOverlap(p, q))
                return true;
    return false;
}

void ExtractVolumes(const AlltagObjectPose& pose, std::vector<PolygonXZ>& occupied, std::vector<PolygonXZ>& clearance)
{
    occupied.clear();
    clearance.clear();
    occupied.reserve(pose.Collision.size());
    clearance.reserve(pose.Spaces.size());
    for (const auto& b : pose.Collision)
        occupied.push_back(BoxOutlineXZ(b));
    for (const auto& s : pose.Spaces)
        clearance.push_back(BoxOutlineXZ(s));
}

std::vector<PlacementCandidate> GenerateCandidates(const SiteSurvey& site,
                                                   const PlacementRequest& item,
                                                   const AlltagPlan& plan,
                                                   uint32_t seed)
{
    if (!item.Candidates.empty())
        return item.Candidates;
    const AlltagCatalogEntry& entry = GetCatalogEntry(plan.KindIndex);
    std::vector<PlacementCandidate> out;

    if (plan.Kind == "toolRack")
    {
        for (const auto& w : site.Walls)
        {
            PlacementCandidate c{};
            c.Wall = w.Id;
            c.Along = 0.5f;
            out.push_back(std::move(c));
        }
        return out;
    }
    if (entry.IsTool)
    {
        for (const auto& s : site.Sockets)
        {
            if (s.Role == "hook")
            {
                PlacementCandidate c{};
                c.Socket = s.Id;
                out.push_back(std::move(c));
            }
        }
        for (const auto& w : site.Walls)
        {
            for (float along : {0.5f, 0.25f, 0.75f})
            {
                PlacementCandidate c{};
                c.Wall = w.Id;
                c.Along = along;
                out.push_back(std::move(c));
            }
        }
        return out;
    }

    if (plan.Kind == "wateringCan")
    {
        for (const auto& s : site.Sockets)
        {
            if (s.Role != "water") continue;
            for (int i = 0; i < 8; ++i)
            {
                const float a = static_cast<float>(i) * Math::kPi * 0.25f;
                PlacementCandidate c{};
                c.HasAt = true;
                c.At = {s.Position.x + 0.54f * std::sin(a), s.Position.z + 0.54f * std::cos(a)};
                c.Yaw = a;
                out.push_back(std::move(c));
            }
        }
    }

    std::vector<SiteArea> areas = site.Areas;
    for (const auto& sh : site.Shelters)
    {
        SiteArea copy = sh;
        copy.Role = "shelter";
        areas.push_back(std::move(copy));
    }
    if (site.Areas.empty() && !site.Bounds.empty())
        areas.push_back({"bounds", site.Bounds, "", 0.0f});

    const std::string prefer = !item.Prefer.empty()
        ? item.Prefer
        : (plan.Kind == "wheelbarrow" ? "shelter" : "");

    for (const auto& a : areas)
    {
        if (a.Area.empty()) continue;
        float minX = a.Area[0].x, maxX = a.Area[0].x;
        float minZ = a.Area[0].z, maxZ = a.Area[0].z;
        for (const auto& p : a.Area)
        {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minZ = std::min(minZ, p.z);
            maxZ = std::max(maxZ, p.z);
        }
        for (int i = 0; i < 14; ++i)
        {
            const float u = i == 0 ? 0.5f : Math::SampleUnit(seed, a.Id, std::to_string(i) + ":x");
            const float v = i == 0 ? 0.5f : Math::SampleUnit(seed, a.Id, std::to_string(i) + ":z");
            PlacementCandidate c{};
            c.HasAt = true;
            c.At = {minX + u * (maxX - minX), minZ + v * (maxZ - minZ)};
            c.Yaw = a.Yaw;
            c.Priority = (!prefer.empty() && a.Role == prefer) ? 1.0f : 0.0f;
            c.Area = a.Area;
            out.push_back(std::move(c));
        }
    }
    return out;
}

std::vector<PlacementRequest> DefaultRequests(const SiteSurvey& site, AlltagPlacementGroup group)
{
    AlltagPlacementGroup resolved = group;
    if (resolved == AlltagPlacementGroup::Auto)
    {
        bool isMarket = false;
        for (const auto& a : site.Areas)
            if (a.Role == "market") isMarket = true;
        for (const auto& s : site.Surfaces)
            if (s.Role == "counter") isMarket = true;
        resolved = site.HasWaiting ? AlltagPlacementGroup::Stop
                 : (isMarket ? AlltagPlacementGroup::Market : AlltagPlacementGroup::Yard);
    }

    const char* prefix = "yard/";
    std::vector<const char*> kinds;
    if (resolved == AlltagPlacementGroup::Market)
    {
        prefix = "market/";
        kinds = {"fruitCrate", "scale", "basket", "milkCan", "chalkboard", "stool"};
    }
    else if (resolved == AlltagPlacementGroup::Stop)
    {
        prefix = "stop/";
        kinds = {"stopSign", "timetable", "bikeRack", "wireBin", "newsBox"};
    }
    else
    {
        kinds = {"wateringCan", "wheelbarrow", "spade", "rake", "crate", "foldingChair"};
    }

    std::vector<PlacementRequest> reqs;
    reqs.reserve(kinds.size());
    for (const char* k : kinds)
    {
        PlacementRequest r{};
        r.Id = std::string(prefix) + k;
        r.Kind = k;
        reqs.push_back(std::move(r));
    }
    return reqs;
}

} // namespace

PolygonXZ MakeRectPolygon(float minX, float minZ, float maxX, float maxZ)
{
    return {{minX, minZ}, {maxX, minZ}, {maxX, maxZ}, {minX, maxZ}};
}

PlaceSetResult PlaceSet(const SiteSurvey& site, const PlaceSetOptions& options)
{
    PlaceSetResult out{};
    const Mathematics::Vector3 vertical = Math::SafeNormalize(site.Up, Math::kAxisY);
    const float density = Math::Clamp(options.Density, 0.0f, 1.0f);

    std::vector<PolygonXZ> occupied;
    std::vector<PolygonXZ> clearance;
    auto addPolys = [&](const std::vector<PolygonXZ>& list) {
        occupied.insert(occupied.end(), list.begin(), list.end());
    };
    addPolys(site.Occupied);
    addPolys(site.Paths);
    addPolys(site.Lanes);
    addPolys(site.Sightlines);
    addPolys(site.Edges);
    for (const auto& d : site.Doors)
        occupied.push_back(DoorSwingPolygon(d));

    FlatSet<std::string> taken;
    for (const auto& row : options.Preserve)
    {
        if (row.SiteId != site.Id) continue;
        PlacementRow copy = row;
        const AlltagObjectPose pose = DescribeObject(copy.Plan, copy.Local);
        ExtractVolumes(pose, copy.Occupied, copy.Clearance);
        copy.Matrix = Math::ToMatrixColumnMajor(Math::Compose(site.Frame, copy.Local));
        occupied.insert(occupied.end(), copy.Occupied.begin(), copy.Occupied.end());
        clearance.insert(clearance.end(), copy.Clearance.begin(), copy.Clearance.end());
        taken.Insert(copy.Id);
        out.Placed.push_back(std::move(copy));
    }

    const std::vector<PlacementRequest> requests = options.HasExplicitItems
        ? options.Items
        : DefaultRequests(site, options.Group);

    std::vector<Mathematics::Vector3> waterSockets;
    for (const auto& s : site.Sockets)
        if (s.Role == "water")
            waterSockets.push_back(s.Position);

    FlatSet<std::string> requested;
    for (const auto& item : requests)
    {
        if (item.Id.empty() || !requested.Insert(item.Id))
            continue;
        if (taken.Contains(item.Id))
            continue;

        auto reject = [&](const char* reason) {
            out.Rejected.push_back({item.Id, item.Kind, reason});
        };

        const uint32_t key = Math::HashKeys(options.Seed, site.Id, item.Id);
        if (Math::SampleUnit(key, "density") >= density)
        {
            reject("density");
            continue;
        }
        std::size_t kindIdx = 0u;
        if (!FindCatalogIndex(item.Kind, kindIdx))
        {
            reject("unavailable");
            continue;
        }
        const AlltagCatalogEntry& entry = GetCatalogEntry(kindIdx);
        AlltagStyle style = options.Style;
        if (item.HasWearOverride)
            style.Wear = Math::Clamp(item.WearOverride, 0.0f, 1.0f);
        const AlltagPlan basePlan = PlanObjectByIndex(kindIdx, key, item.Id, &style);

        if ((item.Kind == "timetable" || item.Kind == "stopSign") && !site.HasWaiting)
        {
            reject("no-waiting-area");
            continue;
        }
        if (item.Kind == "wateringCan" && waterSockets.empty())
        {
            reject("no-water");
            continue;
        }

        const auto choices = GenerateCandidates(site, item, basePlan, key);
        const bool needsSupport = entry.IsTool || item.Kind == "toolRack";
        const char* reason = needsSupport ? "no-support" : "no-area";
        bool hasBest = false;
        float bestScore = -1e9f;
        PlacementRow bestRow{};

        for (std::size_t i = 0; i < choices.size(); ++i)
        {
            SupportResult sup{};
            if (!ResolveSupport(site, basePlan, choices[i], sup))
            {
                reason = needsSupport ? "no-support" : "unsuitable-ground";
                continue;
            }
            const Mathematics::Vector3 localUp = Math::InverseTransformDir(sup.Frame, vertical);
            if (localUp.y < 0.5f)
            {
                reason = "unsuitable-ground";
                continue;
            }
            AlltagPlan adjusted = basePlan;
            adjusted.Up = localUp;
            if (!sup.Fixture.empty() && needsSupport)
            {
                adjusted.Attachment = sup.Mode;
                adjusted.FixtureId = sup.Fixture;
            }
            const AlltagObjectPose pose = DescribeObject(adjusted, sup.Frame);
            std::vector<PolygonXZ> itemOcc;
            std::vector<PolygonXZ> itemClr;
            ExtractVolumes(pose, itemOcc, itemClr);

            if (!site.Bounds.empty())
            {
                bool insideBounds = true;
                for (const auto& p : itemOcc)
                    if (!PolygonContains(site.Bounds, p)) insideBounds = false;
                for (const auto& p : itemClr)
                    if (!PolygonContains(site.Bounds, p)) insideBounds = false;
                if (!insideBounds)
                {
                    reason = "outside";
                    continue;
                }
            }
            const PolygonXZ& areaPoly = !sup.Area.empty() ? sup.Area : choices[i].Area;
            if (!areaPoly.empty())
            {
                bool insideArea = true;
                for (const auto& p : itemOcc)
                    if (!PolygonContains(areaPoly, p)) insideArea = false;
                if (!insideArea)
                {
                    reason = "outside";
                    continue;
                }
            }

            float reach = 0.0f;
            if (item.Kind == "wateringCan")
            {
                const AlltagAnchor* mouth = pose.FindAnchor("mouth");
                if (mouth)
                {
                    float bestDist = 1e9f;
                    for (const auto& w : waterSockets)
                        bestDist = std::min(bestDist, Math::Length(w - mouth->Position));
                    reach = bestDist;
                    if (reach > item.Reach)
                    {
                        reason = "out-of-reach";
                        continue;
                    }
                }
            }

            if (PolyListIntersects(itemOcc, occupied) ||
                PolyListIntersects(itemClr, occupied) ||
                PolyListIntersects(itemOcc, clearance))
            {
                reason = "blocked";
                continue;
            }

            const float score = choices[i].Priority * 10.0f - reach +
                                Math::SampleUnit(key, std::to_string(i), "rank") * 0.19f;
            if (!hasBest || score > bestScore)
            {
                hasBest = true;
                bestScore = score;
                bestRow = PlacementRow{
                    item.Id,
                    site.Id,
                    std::move(adjusted),
                    sup.Frame,
                    Math::ToMatrixColumnMajor(Math::Compose(site.Frame, sup.Frame)),
                    sup.Mode,
                    sup.Fixture,
                    std::move(itemOcc),
                    std::move(itemClr),
                };
            }
        }

        if (hasBest)
        {
            occupied.insert(occupied.end(), bestRow.Occupied.begin(), bestRow.Occupied.end());
            clearance.insert(clearance.end(), bestRow.Clearance.begin(), bestRow.Clearance.end());
            taken.Insert(bestRow.Id);
            out.Placed.push_back(std::move(bestRow));
        }
        else
        {
            reject(reason);
        }
    }

    return out;
}

PlacementRow MovePlacement(const PlacementRow& row,
                           const AlltagRigidFrame& local,
                           const AlltagRigidFrame& frame,
                           const Mathematics::Vector3& up)
{
    PlacementRow out = row;
    out.Plan.Up = Math::InverseTransformDir(local, Math::SafeNormalize(up, Math::kAxisY));
    out.Plan.Attachment = AlltagAttachmentMode::Manual;
    out.Plan.FixtureId.clear();
    out.Mode = AlltagAttachmentMode::Manual;
    out.Fixture.clear();
    out.Local = local;
    out.Matrix = Math::ToMatrixColumnMajor(Math::Compose(frame, local));
    const AlltagObjectPose pose = DescribeObject(out.Plan, local);
    ExtractVolumes(pose, out.Occupied, out.Clearance);
    return out;
}

EffectsResult EffectsBetween(const AlltagPlan& previous,
                             const AlltagPlan& current,
                             const AlltagRigidFrame& frame,
                             float wetness,
                             float snow,
                             float dirt)
{
    EffectsResult out{};
    const float w = Math::Clamp(wetness, 0.0f, 1.0f);
    const float sn = Math::Clamp(snow, 0.0f, 1.0f);
    const float dr = Math::Clamp(dirt, 0.0f, 1.0f);

    const AlltagObjectPose before = DescribeObject(previous, frame);
    const AlltagObjectPose after = DescribeObject(current, frame);

    FlatMap<std::string_view, const AlltagContact*> prevContacts;
    for (const auto& c : before.Contacts)
        if (c.Active)
            prevContacts.InsertOrAssign(c.Id, &c);

    for (const auto& c : after.Contacts)
    {
        if (!c.Active) continue;
        out.Patches.push_back({current.Id, c.Id, c.Position, c.Up, c.Radius, w, sn, dr});

        const auto* startPtr = prevContacts.Find(c.Id);
        if (!startPtr)
        {
            AlltagEffectEvent ev{};
            ev.Type = AlltagEffectEventType::Press;
            ev.ObjectId = current.Id;
            ev.PartId = c.Id;
            ev.At = c.Position;
            ev.Direction = c.Up;
            ev.Radius = c.Radius;
            out.Events.push_back(std::move(ev));
        }
        else if (c.Id.rfind("tyre", 0) == 0 || c.Id.rfind("wheel.", 0) == 0)
        {
            const float dist = Math::Length(c.Position - (*startPtr)->Position);
            if (dist > 1e-6f)
            {
                AlltagEffectEvent ev{};
                ev.Type = AlltagEffectEventType::Track;
                ev.ObjectId = current.Id;
                ev.PartId = c.Id;
                ev.At = c.Position;
                ev.From = (*startPtr)->Position;
                ev.Direction = c.Up;
                ev.Radius = c.Radius;
                ev.Distance = dist;
                out.Events.push_back(std::move(ev));
            }
        }
    }

    if (after.Water.Valid)
    {
        const AlltagAnchor* outlet = nullptr;
        const AlltagAnchor* rim = nullptr;
        for (const auto& a : after.Anchors)
        {
            if (a.Role == "outlet") outlet = &a;
            if (a.Role == "spill") rim = &a;
        }
        const float liters = std::max(0.0f, before.Water.Liters - after.Water.Liters);
        const float overflow = outlet
            ? std::min(liters, std::max(0.0f, after.Water.Overflow - before.Water.Overflow))
            : liters;
        auto pushDrip = [&](const AlltagAnchor* src, float amount) {
            if (!src || amount <= 1e-5f) return;
            AlltagEffectEvent ev{};
            ev.Type = AlltagEffectEventType::Drip;
            ev.ObjectId = current.Id;
            ev.PartId = src->Id;
            ev.At = src->Position;
            ev.Direction = src->Direction;
            ev.Liters = amount;
            out.Events.push_back(std::move(ev));
        };
        pushDrip(rim, overflow);
        pushDrip(outlet, liters - overflow);
    }

    return out;
}

bool StackObjects(const std::vector<AlltagPlan>& plans,
                  std::vector<StackRow>& outRows,
                  std::string* outError,
                  const AlltagRigidFrame& frame)
{
    outRows.clear();
    if (plans.empty())
        return true;

    AlltagRigidFrame next = frame;
    for (std::size_t i = 0; i < plans.size(); ++i)
    {
        const AlltagPlan& p = plans[i];
        const AlltagCatalogEntry& entry = GetCatalogEntry(p.KindIndex);
        if (i > 0 && (plans[0].Kind != p.Kind || plans[0].Style.Construction != p.Style.Construction))
        {
            if (outError) *outError = "Incompatible stack";
            return false;
        }
        if (entry.StackPitch <= 0.0f)
        {
            if (outError) *outError = "Object is not stackable";
            return false;
        }
        outRows.push_back({p.Id, Math::ToMatrixColumnMajor(next)});
        const AlltagObjectPose pose = DescribeObject(p);
        bool hasRegister = false;
        for (const auto& a : pose.Anchors)
            if (a.Role == "stack") hasRegister = true;
        if (!hasRegister && i + 1u < plans.size())
        {
            if (outError) *outError = "Stack register is occupied";
            return false;
        }
        next = Math::Compose(next, Math::Hinge(Math::kAxisY, entry.StackYaw, Math::kOrigin,
                                               Mathematics::Vector3(0.0f, entry.StackPitch, 0.0f)));
    }
    return true;
}

BikeFitResult FitBicycle(const AlltagPlan& bikeRackPlan, const BikeFitQuery& query)
{
    BikeFitResult res{};
    res.Slot = query.Slot;
    if (bikeRackPlan.Kind != "bikeRack")
    {
        res.Reason = "not-a-bike-rack";
        return res;
    }
    if (query.Slot < 0 || query.Slot >= 2)
    {
        res.Reason = "invalid-slot";
        return res;
    }
    for (int32_t occ : query.OccupiedSlots)
    {
        if (occ == query.Slot)
        {
            res.Reason = "occupied";
            return res;
        }
    }
    constexpr float kWheelRadius = 0.34f;
    constexpr float kWheelWidth = 0.055f;
    if (query.Radius < kWheelRadius - 0.055f || query.Radius > kWheelRadius + 0.026f || query.TireWidth > kWheelWidth)
    {
        res.Reason = "wheel";
        return res;
    }
    if (query.BarWidth > 0.7f || query.Wheelbase + 2.0f * query.Radius > 2.0f)
    {
        res.Reason = "clearance";
        return res;
    }
    const float x = query.Slot == 0 ? -0.43f : 0.43f;
    const AlltagObjectPose pose = DescribeObject(bikeRackPlan);
    const AlltagAnchor* front = nullptr;
    for (const auto& a : pose.Anchors)
        if (a.Role == "wheel" && std::fabs(a.Position.x - x) < 0.001f)
            front = &a;
    if (!front)
    {
        res.Reason = "missing-socket";
        return res;
    }
    res.Ok = true;
    res.Front = Mathematics::Vector3(x, query.Radius, front->Position.z);
    res.Rear = Mathematics::Vector3(x, query.Radius, front->Position.z + query.Wheelbase);
    res.Entry = Mathematics::Vector3(x, query.Radius, 0.46f + query.Radius);
    res.Direction = Mathematics::Vector3(0.0f, 0.0f, -1.0f);
    return res;
}

} // namespace GameEngine::AlltagJs
