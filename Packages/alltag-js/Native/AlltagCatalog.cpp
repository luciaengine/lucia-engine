#include "AlltagCatalog.h"
#include "AlltagMath.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

namespace GameEngine::AlltagJs
{

const AlltagRigidFrame* AlltagObjectPose::FindRig(const std::string& name) const noexcept
{
    for (const auto& entry : Rigs)
    {
        if (entry.Name == name)
            return &entry.Frame;
    }
    return nullptr;
}

const AlltagAnchor* AlltagObjectPose::FindAnchor(const std::string& id) const noexcept
{
    for (const auto& a : Anchors)
    {
        if (a.Id == id)
            return &a;
    }
    return nullptr;
}

const AlltagContact* AlltagObjectPose::FindContact(const std::string& id) const noexcept
{
    for (const auto& c : Contacts)
    {
        if (c.Id == id)
            return &c;
    }
    return nullptr;
}

namespace
{

const FlatMap<std::string_view, std::size_t>& KindLookupTable()
{
    static const FlatMap<std::string_view, std::size_t> kTable = []() {
        FlatMap<std::string_view, std::size_t> map;
        map.Reserve(kAlltagCatalogCount);
        for (std::size_t i = 0; i < kAlltagCatalogCount; ++i)
            map.InsertOrAssign(std::string_view(kAlltagCatalog[i].Kind), i);
        return map;
    }();
    return kTable;
}

// Cargo tray rim/section matching upstream src/garden/tray.js
std::array<float, 3> WheelbarrowRim(float a, float t, float inset = 0.0f) noexcept
{
    const float x = std::sin(a);
    const float z = std::cos(a);
    const float x6 = x * x * x * x * x * x;
    const float z6 = z * z * z * z * z * z;
    const float r = std::pow(x6 + z6, -1.0f / 6.0f);
    const float w = 0.207f + 0.114f * t + 0.009f * std::sin(t * Math::kPi) - inset;
    const float d = 0.266f + 0.227f * t - inset;
    return {{
        x * r * w * (0.981f + 0.022f * z),
        0.336f + t * (0.293f + 0.039f * r * z),
        0.006f + 0.066f * t + z * r * d,
    }};
}

std::array<float, 3> WheelbarrowSection(float a, float h) noexcept
{
    const float x = std::sin(a);
    const float z = std::cos(a);
    const float x6 = x * x * x * x * x * x;
    const float z6 = z * z * z * z * z * z;
    const float r = std::pow(x6 + z6, -1.0f / 6.0f);
    return WheelbarrowRim(a, h / (0.293f + 0.039f * r * z), 0.00175f);
}

const std::array<float, 123>& WheelbarrowVolumeTable() noexcept
{
    static const std::array<float, 123> kTable = []() {
        constexpr float kHeap = 0.305f;
        constexpr float kStep = 0.002f;
        std::array<float, 123> table{};
        float previous = 0.0f;
        float cylinder = 0.0f;
        for (std::size_t i = 0; i < table.size(); ++i)
        {
            const float h = 0.003f + static_cast<float>(i) * kStep;
            float area = 0.0f;
            auto last = WheelbarrowSection(0.0f, h);
            for (int j = 1; j <= 72; ++j)
            {
                const float a = static_cast<float>(j) * Math::kPi / 36.0f;
                const auto p = WheelbarrowSection(a, h);
                area += 0.5f * (last[2] * p[0] - last[0] * p[2]);
                last = p;
            }
            if (i > 0)
                cylinder += (previous + area) * 0.5f * kStep;
            table[i] = 1000.0f * (cylinder + 0.5f * area * (h - 0.003f) * kHeap);
            previous = area;
        }
        return table;
    }();
    return kTable;
}

std::string MakeDefaultId(std::string_view kind, uint32_t seed)
{
    std::string id(kind);
    id.push_back('-');
    id += std::to_string(seed);
    return id;
}

struct PoseBuilder
{
    AlltagObjectPose Result;
    AlltagRigidFrame WorldFrame;
    const AlltagPlan& Plan;

    void SetRig(const char* name, const AlltagRigidFrame& frame)
    {
        for (auto& entry : Result.Rigs)
        {
            if (entry.Name == name)
            {
                entry.Frame = frame;
                return;
            }
        }
        Result.Rigs.push_back({name, frame});
    }

    AlltagRigidFrame Basis(std::string_view rig) const noexcept
    {
        for (const auto& entry : Result.Rigs)
        {
            if (entry.Name == rig)
                return Math::Compose(WorldFrame, entry.Frame);
        }
        return WorldFrame;
    }

    struct Located
    {
        Mathematics::Vector3 Position;
        Mathematics::Vector3 Direction;
        Mathematics::Vector3 Up;
    };

    Located Locate(const Mathematics::Vector3& p,
                   std::string_view rig = "fixed",
                   const Mathematics::Vector3& direction = Math::kAxisZ,
                   const Mathematics::Vector3& up = Math::kAxisY) const noexcept
    {
        const AlltagRigidFrame f = Basis(rig);
        const Mathematics::Vector3 forward = Math::SafeNormalize(Math::TransformDir(f, direction), Math::kAxisZ);
        Mathematics::Vector3 side = Math::Cross(Math::TransformDir(f, up), forward);
        if (Math::Length(side) < 1e-6f)
            side = Math::Cross(Math::TransformDir(f, Math::kAxisZ), forward);
        if (Math::Length(side) < 1e-6f)
            side = Math::Cross(Math::TransformDir(f, Math::kAxisX), forward);
        return {
            Math::TransformPoint(f, p),
            forward,
            Math::SafeNormalize(Math::Cross(forward, side), Math::kAxisY),
        };
    }

    void Anchor(std::string id,
                std::string role,
                const Mathematics::Vector3& p,
                std::string rig = "fixed",
                const Mathematics::Vector3& direction = Math::kAxisZ,
                const Mathematics::Vector3& up = Math::kAxisY)
    {
        const Located l = Locate(p, rig, direction, up);
        Result.Anchors.push_back({std::move(id), std::move(role), std::move(rig), l.Position, l.Direction, l.Up});
    }

    void Contact(std::string id,
                 const Mathematics::Vector3& p,
                 std::string rig = "fixed",
                 float radius = 0.018f,
                 bool active = true,
                 std::string role = "ground",
                 const Mathematics::Vector3& direction = Math::kAxisZ,
                 const Mathematics::Vector3& up = Math::kAxisY)
    {
        const Located l = Locate(p, rig, direction, up);
        Result.Contacts.push_back({std::move(id), std::move(role), std::move(rig), l.Position, l.Direction, l.Up, radius, active});
    }

    void FourFeet(float x, float z, const std::string& rig = "fixed", float y = 0.0f)
    {
        for (int i : {-1, 1})
        {
            for (int j : {-1, 1})
            {
                Contact("foot." + std::to_string(i) + "." + std::to_string(j),
                        Mathematics::Vector3(static_cast<float>(i) * x, y, static_cast<float>(j) * z),
                        rig);
            }
        }
    }

    void Box(std::string id,
             const Mathematics::Vector3& center,
             const Mathematics::Vector3& extent,
             std::string rig = "fixed",
             bool isSpace = false)
    {
        const Located l = Locate(center, rig);
        AlltagBox b{std::move(id), std::move(rig), l.Position, l.Direction, l.Up, extent};
        if (isSpace)
            Result.Spaces.push_back(std::move(b));
        else
            Result.Collision.push_back(std::move(b));
    }

    void Surface(std::string id,
                 const Mathematics::Vector3& center,
                 float width,
                 float depth,
                 std::string rig = "fixed")
    {
        const Located l = Locate(center, rig);
        Result.Surfaces.push_back({std::move(id), std::move(rig), l.Position, l.Direction, l.Up, width, depth});
    }

    void Access(float depth = 0.66f, float width = -1.0f, const std::string& rig = "fixed")
    {
        const float w = width > 0.0f ? width : std::max(0.56f, Plan.Size.x);
        Box("operate",
            Mathematics::Vector3(0.0f, 0.52f, (Plan.Size.z + depth) * 0.5f),
            Mathematics::Vector3(w, 1.04f, depth),
            rig,
            true);
    }
};

// Looks up a named control slot (Control0/1/2) on an AlltagPlan.
float GetControl(const AlltagPlan& plan, std::string_view name, float fallback = 0.0f) noexcept
{
    const AlltagCatalogEntry& entry = GetCatalogEntry(plan.KindIndex);
    if (entry.Control0 && name == entry.Control0) return plan.Control0;
    if (entry.Control1 && name == entry.Control1) return plan.Control1;
    if (entry.Control2 && name == entry.Control2) return plan.Control2;
    return fallback;
}

void PoseGarden(PoseBuilder& pb, const AlltagCatalogEntry& entry)
{
    const std::string_view kind(entry.Kind);
    const auto& size = pb.Plan.Size;

    if (kind == "wheelbarrow")
    {
        const float lift = Math::Clamp(GetControl(pb.Plan, "lift"));
        const float distance = GetControl(pb.Plan, "distance");
        const float load = Math::Clamp(GetControl(pb.Plan, "load"));
        constexpr float kRadius = 0.19f;
        const Mathematics::Vector3 axle(0.0f, 0.19f, 0.56f);
        const Mathematics::Vector3 a(0.0f, 0.19f, 0.56f + distance);
        const AlltagRigidFrame frameRig = Math::Hinge(Math::kAxisX, lift * 0.32f, axle, a);
        pb.SetRig("frame", frameRig);
        pb.SetRig("cargo", frameRig);
        pb.Result.Cargo = ComputeCargoLevel(load * 75.0f);
        pb.SetRig("wheel", Math::Hinge(Math::kAxisX, distance / kRadius, axle, a));
        pb.SetRig("travel", Math::Translate(Mathematics::Vector3(0.0f, 0.0f, distance)));
        pb.Contact("tyre", Mathematics::Vector3(0.0f, 0.0f, axle.z), "travel", 0.043f);
        pb.Anchor("axle", "joint", axle, "frame", Math::kAxisX);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            pb.Contact("skid." + std::to_string(s),
                       Mathematics::Vector3(fs * 0.224f, 0.0f, -0.331f),
                       "frame", 0.024f, lift == 0.0f);
            pb.Anchor("grip." + std::to_string(s), "hand",
                      Mathematics::Vector3(fs * 0.266f, 0.55f, -0.754f),
                      "frame", Mathematics::Vector3(0.0f, 0.16f, -0.987117f));
            pb.Box("shaft." + std::to_string(s),
                   Mathematics::Vector3(fs * 0.23f, 0.426f, -0.487f),
                   Mathematics::Vector3(0.12f, 0.32f, 0.704f), "frame");
        }
        if (load <= 0.0f)
            pb.Surface("tray", Mathematics::Vector3(0.0f, 0.339f, 0.022f), 0.388f, 0.482f, "frame");
        else
            pb.Anchor("load", "cargo",
                      Mathematics::Vector3(0.0f, 0.339f + pb.Result.Cargo.Depth + pb.Result.Cargo.Heap, 0.04f),
                      "cargo", Math::kAxisY, Math::kAxisZ);
        pb.Box("basin", Mathematics::Vector3(0.0f, 0.485f, 0.08f), Mathematics::Vector3(0.66f, 0.35f, 0.98f), "frame");
        pb.Box("tyre", Mathematics::Vector3(0.0f, kRadius, 0.56f), Mathematics::Vector3(0.103f, 0.38f, 0.38f), "travel");
        pb.Box("operator", Mathematics::Vector3(0.0f, 0.68f, -1.115f), Mathematics::Vector3(0.69f, 1.36f, 0.63f), "frame", true);
        pb.Box("hoist", Mathematics::Vector3(0.0f, 0.565f, -0.38f), Mathematics::Vector3(0.67f, 1.13f, 1.17f), "travel", true);
        pb.Result.WheelAngle = distance / kRadius;
    }
    else if (entry.IsTool)
    {
        const float h = size.y;
        const float shaftR = entry.ShaftRadius > 0.0f ? entry.ShaftRadius : 0.016f;
        const float socket = entry.SocketHeight > 0.0f ? entry.SocketHeight : 0.16f;
        pb.Anchor("grip", "hand", Mathematics::Vector3(0.0f, h - 0.19f, 0.0f), "fixed", Math::kAxisY, Math::kAxisZ);
        pb.Anchor("eye", "mount", Mathematics::Vector3(0.0f, h - 0.046f, 0.0f), "fixed", Math::kAxisZ);
        pb.Anchor("rest", "support", Mathematics::Vector3(0.0f, h - 0.006f, -shaftR));
        const float edgeZ = kind == "rake" ? 0.075f : (kind == "hoe" ? 0.121f : (kind == "spade" || kind == "shovel" ? 0.017f : 0.0f));
        const bool isHung = pb.Plan.Attachment == AlltagAttachmentMode::Hung;
        const bool isLean = pb.Plan.Attachment == AlltagAttachmentMode::Leaning;
        pb.Contact("edge", Mathematics::Vector3(0.0f, 0.0f, edgeZ), "fixed", 0.006f, !isHung);
        if (isHung)
            pb.Contact("hook", Mathematics::Vector3(0.0f, h - 0.046f, 0.0f), "fixed", 0.005f, true, "hook", Math::kAxisY, Math::kAxisZ);
        if (isLean)
            pb.Contact("wall", Mathematics::Vector3(0.0f, h - 0.006f, -shaftR), "fixed", 0.013f, true, "wall", Math::kAxisY, Math::kAxisZ);
        pb.Box("shaft", Mathematics::Vector3(0.0f, (socket + h) * 0.5f, 0.0f), Mathematics::Vector3(0.038f, h - socket, 0.038f));
        const float headZ = kind == "rake" ? 0.04f : (kind == "hoe" ? 0.061f : 0.0f);
        pb.Box("head", Mathematics::Vector3(0.0f, socket * 0.5f, headZ), Mathematics::Vector3(size.x, socket, size.z));
        pb.Access(0.45f, 0.4f);
    }
    else if (kind == "wateringCan")
    {
        const float tilt = Math::Clamp(GetControl(pb.Plan, "tilt"));
        const float fill = Math::Clamp(GetControl(pb.Plan, "fill", 0.5f));
        constexpr float kR = 0.121f;
        constexpr float kBase = 0.014f;
        constexpr float kLip = 0.286f;
        constexpr float kCap = 10.0f;
        const Mathematics::Vector3 outlet(0.445f, 0.313f, 0.0f);
        const float turn = -tilt * 1.16f;
        const Mathematics::Vector3 base(kR + 0.001f, 0.0f, 0.0f);
        const float rise = 0.342f * std::sin(tilt * Math::kHalfPi);
        const AlltagRigidFrame vessel = Math::Hinge(Math::kAxisZ, turn, base,
                                                    Mathematics::Vector3(base.x, base.y + rise, base.z));
        pb.SetRig("vessel", vessel);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            pb.Contact("rim." + std::to_string(s), Mathematics::Vector3(fs * (kR + 0.001f), 0.0f, 0.0f), "vessel", 0.009f, tilt == 0.0f);
            pb.Contact("base." + std::to_string(s), Mathematics::Vector3(0.0f, 0.0f, fs * (kR + 0.001f)), "vessel", 0.009f, tilt == 0.0f);
        }
        pb.Anchor("bail", "hand", Mathematics::Vector3(0.0f, 0.405f, 0.0f), "vessel", Math::kAxisX);
        pb.Anchor("side", "hand", Mathematics::Vector3(-0.209f, 0.162f, 0.0f), "vessel", Math::kAxisY, Math::kAxisX);
        pb.Anchor("rose", "outlet", outlet, "vessel", Mathematics::Vector3(0.8f, 0.6f, 0.0f), Mathematics::Vector3(-0.6f, 0.8f, 0.0f));
        pb.Anchor("mouth", "fill", Mathematics::Vector3(0.0f, kLip, 0.0f), "vessel", Math::kAxisY, Math::kAxisZ);
        pb.Box("can", Mathematics::Vector3(0.0f, 0.211f, 0.0f), Mathematics::Vector3(0.253f, 0.422f, 0.253f), "vessel");
        pb.Box("spout", Mathematics::Vector3(0.289f, 0.197f, 0.0f), Mathematics::Vector3(0.39f, 0.336f, 0.097f), "vessel");
        pb.Box("handle", Mathematics::Vector3(-0.17f, 0.169f, 0.0f), Mathematics::Vector3(0.113f, 0.22f, 0.038f), "vessel");
        pb.Box("pour", Mathematics::Vector3(0.29f, 0.43f, 0.0f), Mathematics::Vector3(0.6f, 0.86f, 0.33f), "vessel", true);
        const Mathematics::Vector3 vertical = Math::InverseTransformDir(vessel, pb.Plan.Up);
        pb.Result.Water = ComputeWaterPlane(kR, kR, kBase, kLip, kCap, fill, vertical);
        const float outletLevel = outlet.x * vertical.x + (outlet.y - kBase) * vertical.y + outlet.z * vertical.z;
        pb.Result.Water.OutletHead = pb.Result.Water.Liters > 0.0f
            ? std::max(0.0f, pb.Result.Water.Level - outletLevel)
            : 0.0f;
    }
    else if (kind == "crate")
    {
        const int bottles = static_cast<int>(std::round(Math::Clamp(GetControl(pb.Plan, "bottles"), 0.0f, 15.0f)));
        pb.FourFeet(0.23f, 0.144f);
        for (int s : {-1, 1})
            pb.Anchor("handle." + std::to_string(s), "hand", Mathematics::Vector3(static_cast<float>(s) * 0.251f, 0.245f, 0.0f));
        if (bottles == 0)
        {
            pb.Surface("rim", Mathematics::Vector3(0.0f, 0.272f, 0.0f), size.x, size.z);
            pb.Anchor("register", "stack", Mathematics::Vector3(0.0f, 0.272f, 0.0f));
        }
        pb.Surface("floor", Mathematics::Vector3(0.0f, 0.033f, 0.0f), 0.472f, 0.312f);
        for (int n = 0; n < 15; ++n)
        {
            pb.Anchor("cell." + std::to_string(n), "cargo",
                      Mathematics::Vector3((static_cast<float>(n % 5) - 2.0f) * 0.09f, 0.033f,
                                           (static_cast<float>(n / 5) - 1.0f) * 0.094f));
        }
        pb.Box("box", Mathematics::Vector3(0.0f, 0.139f, 0.0f), size);
        if (bottles > 0)
            pb.Box("necks", Mathematics::Vector3(0.0f, 0.294f, 0.0f), Mathematics::Vector3(0.43f, 0.112f, 0.265f));
        pb.Box("carry", Mathematics::Vector3(0.0f, 0.255f, 0.0f), Mathematics::Vector3(0.83f, 0.26f, 0.38f), "fixed", true);
    }
    else if (kind == "foldingChair")
    {
        const float t = Math::Clamp(GetControl(pb.Plan, "fold"));
        constexpr float kHalfRail = 0.306f;
        constexpr float kOpen = 0.81f;
        constexpr float kClosed = 0.134f;
        constexpr float kFoot = 0.014f;
        constexpr float kSeatDepth = 0.421f;
        const float angle = kOpen + (kClosed - kOpen) * t;
        const float h = kHalfRail * std::cos(angle);
        const float d = kHalfRail * std::sin(angle);
        const Mathematics::Vector3 pivot(0.0f, h + kFoot, 0.0f);
        const Mathematics::Vector3 rear(0.0f, 2.0f * h + kFoot, -d);
        pb.SetRig("outer", Math::Hinge(Math::kAxisX, -angle, Math::kOrigin, pivot));
        pb.SetRig("inner", Math::Hinge(Math::kAxisX, angle, Math::kOrigin, pivot));
        pb.SetRig("back", Math::Hinge(Math::kAxisX, -0.213f - 0.07f * t, Math::kOrigin, rear));
        pb.SetRig("seat", Math::Hinge(Math::kAxisX, -t * 1.52f, Math::kOrigin, rear));
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            pb.Contact("front." + std::to_string(s), Mathematics::Vector3(fs * 0.236f, 0.0f, d));
            pb.Contact("rear." + std::to_string(s), Mathematics::Vector3(fs * 0.207f, 0.0f, -d));
            pb.Anchor("pivot." + std::to_string(s), "joint", Mathematics::Vector3(fs * 0.222f, 0.0f, 0.0f), "outer", Math::kAxisX);
            pb.Box("inner." + std::to_string(s), Mathematics::Vector3(fs * 0.207f, 0.0f, 0.0f), Mathematics::Vector3(0.026f, 0.628f, 0.026f), "inner");
            pb.Box("outer." + std::to_string(s), Mathematics::Vector3(fs * 0.236f, 0.0f, 0.0f), Mathematics::Vector3(0.026f, 0.628f, 0.026f), "outer");
        }
        pb.Box("seat", Mathematics::Vector3(0.0f, 0.024f, 0.225f), Mathematics::Vector3(0.395f, 0.031f, kSeatDepth), "seat");
        pb.Box("back", Mathematics::Vector3(0.0f, 0.223f, 0.0f), Mathematics::Vector3(0.488f, 0.392f, 0.04f), "back");
        pb.Anchor("hinge", "joint", Math::kOrigin, "seat", Math::kAxisX);
        pb.Anchor("carry", "hand", Mathematics::Vector3(0.0f, 0.353f, 0.0f), "back", Math::kAxisX);
        if (t == 0.0f)
        {
            pb.Surface("seat", Mathematics::Vector3(0.0f, 0.04f, 0.225f), 0.395f, kSeatDepth, "seat");
            pb.Anchor("sit", "seat", Mathematics::Vector3(0.0f, 0.04f, 0.225f), "seat");
        }
        pb.Box("fold", Mathematics::Vector3(0.0f, 0.55f, 0.0f), Mathematics::Vector3(0.53f, 1.1f, 0.64f), "fixed", true);
        pb.Access(0.58f);
        pb.Result.FoldAngle = angle;
    }
    else if (kind == "bucket")
    {
        const float handle = Math::Clamp(GetControl(pb.Plan, "handle", 0.13f));
        const float fill = Math::Clamp(GetControl(pb.Plan, "fill"));
        const Mathematics::Vector3 pivot(0.0f, 0.247f, 0.0f);
        pb.SetRig("handle", Math::HingeInPlace(Math::kAxisX, (1.0f - handle) * 2.68f, pivot));
        pb.Anchor("grip", "hand", Mathematics::Vector3(0.0f, 0.429f, 0.0f), "handle", Math::kAxisX);
        pb.Anchor("pivot", "joint", pivot, "fixed", Math::kAxisX);
        pb.Anchor("mouth", "fill", Mathematics::Vector3(0.0f, 0.292f, 0.0f), "fixed", Math::kAxisY, Math::kAxisZ);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            pb.Contact("edge.x." + std::to_string(s), Mathematics::Vector3(fs * 0.114f, 0.0f, 0.0f));
            pb.Contact("edge.z." + std::to_string(s), Mathematics::Vector3(0.0f, 0.0f, fs * 0.114f));
        }
        pb.Box("pail", Mathematics::Vector3(0.0f, 0.147f, 0.0f), Mathematics::Vector3(0.302f, 0.294f, 0.302f));
        pb.Box("bail", Mathematics::Vector3(0.0f, 0.416f, 0.0f), Mathematics::Vector3(0.21f, 0.04f, 0.031f), "handle");
        pb.Box("swing", Mathematics::Vector3(0.0f, 0.254f, 0.096f), Mathematics::Vector3(0.34f, 0.4f, 0.226f), "fixed", true);
        pb.Result.Water = ComputeWaterPlane(0.114f, 0.146f, 0.014f, 0.289f, 11.5f, fill, pb.Plan.Up);
    }
    else if (kind == "hose")
    {
        const std::array<Mathematics::Vector3, 7> path = {{
            {-0.6f, 0.02f, -0.26f}, {-0.35f, 0.012f, -0.19f}, {0.11f, 0.012f, -0.23f},
            {0.46f, 0.012f, -0.16f}, {0.576f, 0.012f, 0.09f}, {0.374f, 0.012f, 0.264f}, {0.091f, 0.02f, 0.162f}
        }};
        pb.Anchor("inlet", "inlet", path.front(), "fixed", Math::SafeNormalize(path[0] - path[1]));
        pb.Anchor("outlet", "outlet", path.back(), "fixed", Math::SafeNormalize(path[6] - path[5]));
        for (std::size_t i = 0; i < path.size(); ++i)
        {
            pb.Contact("hose." + std::to_string(i),
                       Mathematics::Vector3(path[i].x, path[i].y - 0.012f, path[i].z),
                       "fixed", 0.012f, path[i].y <= 0.013f);
            if (i > 0)
            {
                const Mathematics::Vector3 a = path[i - 1];
                const Mathematics::Vector3 b = path[i];
                pb.Box("run." + std::to_string(i),
                       (a + b) * 0.5f,
                       Mathematics::Vector3(std::fabs(a.x - b.x) + 0.04f,
                                            std::fabs(a.y - b.y) + 0.04f,
                                            std::fabs(a.z - b.z) + 0.04f));
            }
        }
    }
    else if (kind == "hoseReel")
    {
        const float turn = Math::Clamp(GetControl(pb.Plan, "turn"));
        const Mathematics::Vector3 pivot(0.0f, 0.279f, 0.0f);
        pb.SetRig("drum", Math::HingeInPlace(Math::kAxisX, turn * Math::kTwoPi, pivot));
        pb.FourFeet(0.194f, 0.178f);
        pb.Anchor("handle", "hand", Mathematics::Vector3(0.0f, 0.533f, -0.135f), "fixed", Math::kAxisX);
        pb.Anchor("crank", "hand", Mathematics::Vector3(0.263f, 0.396f, 0.0f), "drum", Math::kAxisX);
        pb.Anchor("outlet", "outlet", Mathematics::Vector3(-0.237f, 0.279f, 0.0f), "fixed", Mathematics::Vector3(-1.0f, 0.0f, 0.0f));
        pb.Box("body", Mathematics::Vector3(0.0f, 0.272f, 0.0f), size);
        pb.Box("crank", Mathematics::Vector3(0.258f, 0.397f, 0.0f), Mathematics::Vector3(0.126f, 0.04f, 0.04f), "drum");
        pb.Box("wind", Mathematics::Vector3(0.428f, 0.297f, 0.0f), Mathematics::Vector3(0.4f, 0.51f, 0.51f), "fixed", true);
    }
    else if (kind == "stepLadder")
    {
        const float fold = Math::Clamp(GetControl(pb.Plan, "fold"));
        constexpr float kLen = 1.55f;
        constexpr float kAngle = 0.287f;
        constexpr float kPad = 0.018f;
        const float a = kAngle * (1.0f - fold) + 0.026f * fold;
        const float h = kPad + kLen * std::cos(a);
        const float d = kLen * std::sin(a);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            const char* rig = s > 0 ? "stairs" : "prop";
            const float x = s > 0 ? 0.232f : 0.187f;
            pb.SetRig(rig, Math::Hinge(Math::kAxisX, -fs * a, Math::kOrigin, Mathematics::Vector3(0.0f, h, 0.0f)));
            for (int t : {-1, 1})
                pb.Contact("foot." + std::to_string(s) + "." + std::to_string(t),
                           Mathematics::Vector3(static_cast<float>(t) * x, 0.0f, fs * d));
            pb.Box(rig, Mathematics::Vector3(0.0f, -kLen * 0.5f, 0.0f),
                   Mathematics::Vector3(s > 0 ? 0.512f : 0.412f, kLen, 0.042f), rig);
        }
        pb.Anchor("hinge", "joint", Mathematics::Vector3(0.0f, h, 0.0f), "fixed", Math::kAxisX);
        if (fold == 0.0f)
        {
            for (int i = 1; i <= 5; ++i)
            {
                pb.Surface("rung." + std::to_string(i),
                           Mathematics::Vector3(0.0f, h - static_cast<float>(i) * 0.262f * std::cos(a) + 0.012f,
                                                static_cast<float>(i) * 0.262f * std::sin(a)),
                           0.44f, 0.084f);
            }
        }
        pb.Access();
        pb.Box("sweep", Mathematics::Vector3(0.0f, 0.81f, 0.0f), Mathematics::Vector3(0.56f, 1.64f, 0.94f), "fixed", true);
        pb.Result.FoldAngle = a;
    }
    else if (kind == "toolRack")
    {
        for (int i = 0; i < 3; ++i)
            pb.Anchor("hook." + std::to_string(i), "mount", Mathematics::Vector3(static_cast<float>(i - 1) * 0.37f, 0.055f, 0.113f));
        const bool mounted = pb.Plan.Attachment == AlltagAttachmentMode::Mounted;
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            pb.Anchor("mount." + std::to_string(s), "fastener", Mathematics::Vector3(0.558f * fs, 0.05f, 0.0f),
                      "fixed", Mathematics::Vector3(0.0f, 0.0f, -1.0f));
            pb.Contact("lag." + std::to_string(s), Mathematics::Vector3(0.558f * fs, 0.05f, 0.0f),
                       "fixed", 0.009f, mounted, "wall", Math::kAxisY, Math::kAxisZ);
        }
        pb.Box("rail", Mathematics::Vector3(0.0f, 0.052f, 0.076f), size);
        pb.Access();
    }
}

void PoseMarket(PoseBuilder& pb, const AlltagCatalogEntry& entry)
{
    const std::string_view kind(entry.Kind);
    const auto& size = pb.Plan.Size;

    if (kind == "foldingTable")
    {
        const float fold = Math::Clamp(GetControl(pb.Plan, "fold"));
        constexpr float kLen = 1.2f, kW = 0.68f, kH = 0.74f, kTop = 0.024f, kFrameX = 0.43f, kFootZ = 0.265f;
        const float angle = 1.24f * fold;
        const float pivotY = kH - kTop - 0.018f;
        pb.SetRig("tableLeft", Math::HingeInPlace(Math::kAxisZ, angle, Mathematics::Vector3(-kFrameX, pivotY, 0.0f)));
        pb.SetRig("tableRight", Math::HingeInPlace(Math::kAxisZ, -angle, Mathematics::Vector3(kFrameX, pivotY, 0.0f)));
        pb.Box("top", Mathematics::Vector3(0.0f, kH - kTop * 0.5f, 0.0f), Mathematics::Vector3(kLen, kTop, kW));
        pb.Surface("table", Mathematics::Vector3(0.0f, kH, 0.0f), kLen, kW);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            const char* rig = s < 0 ? "tableLeft" : "tableRight";
            const char* sideName = s < 0 ? "left" : "right";
            const float zOff = fs * 0.035f;
            for (int f : {-1, 1})
            {
                pb.Contact(std::string("foot.") + sideName + "." + std::to_string(f),
                           Mathematics::Vector3(fs * kFrameX, 0.0f, static_cast<float>(f) * kFootZ + zOff),
                           rig, 0.018f, fold < 0.001f);
                pb.Anchor(std::string("hinge.") + sideName + "." + std::to_string(f), "joint",
                          Mathematics::Vector3(fs * kFrameX, pivotY, static_cast<float>(f) * 0.178f + zOff), "fixed", Math::kAxisZ);
            }
            pb.Box(std::string("frame.") + sideName,
                   Mathematics::Vector3(fs * kFrameX, pivotY * 0.5f, zOff),
                   Mathematics::Vector3(0.052f, kH * 0.92f, 2.0f * (kFootZ + 0.035f) + 0.04f), rig);
        }
        pb.Anchor("carry", "hand", Mathematics::Vector3(0.0f, kH + 0.025f, 0.0f));
        if (fold < 0.999f) pb.Access(0.72f, 1.1f);
        pb.Result.FoldAngle = angle;
    }
    else if (kind == "stool")
    {
        for (int i = 0; i < 3; ++i)
        {
            const float a = static_cast<float>(i) * Math::kTwoPi / 3.0f;
            pb.Contact("foot." + std::to_string(i), Mathematics::Vector3(std::cos(a) * 0.207f, 0.0f, std::sin(a) * 0.207f));
        }
        pb.Box("seat", Mathematics::Vector3(0.0f, 0.447f, 0.0f), Mathematics::Vector3(0.29f, 0.03f, 0.29f));
        pb.Surface("seat", Mathematics::Vector3(0.0f, 0.462f, 0.0f), 0.25f, 0.25f);
        pb.Anchor("sit", "seat", Mathematics::Vector3(0.0f, 0.462f, 0.0f));
        pb.Anchor("stack", "stack", Mathematics::Vector3(0.0f, 0.224f, 0.0f));
        pb.Access(0.44f, 0.45f);
    }
    else if (kind == "mug")
    {
        pb.FourFeet(0.036f, 0.036f);
        pb.Box("mug", Mathematics::Vector3(-0.018f, 0.0525f, 0.0f), size);
        pb.Anchor("handle", "hand", Mathematics::Vector3(-0.091f, 0.055f, 0.0f), "fixed", Mathematics::Vector3(-1.0f, 0.0f, 0.0f));
        pb.Anchor("mouth", "fill", Mathematics::Vector3(0.0f, 0.105f, 0.0f), "fixed", Math::kAxisY);
        pb.Access(0.24f, 0.24f);
    }
    else if (kind == "basket")
    {
        pb.FourFeet(0.135f, 0.095f);
        pb.Box("body", Mathematics::Vector3(0.0f, 0.146f, 0.0f), Mathematics::Vector3(0.354f, 0.305f, 0.268f));
        pb.Anchor("handle", "hand", Mathematics::Vector3(0.0f, 0.556f, 0.0f), "fixed", Math::kAxisX);
        pb.Anchor("rim", "edge", Mathematics::Vector3(0.0f, 0.305f, 0.0f));
        pb.Access(0.38f, 0.42f);
    }
    else if (kind == "fruitCrate")
    {
        pb.FourFeet(0.257f, 0.158f);
        pb.Surface("floor", Mathematics::Vector3(0.0f, 0.032f, 0.0f), 0.555f, 0.355f);
        pb.Surface("stackRim", Mathematics::Vector3(0.0f, 0.17f, 0.0f), 0.60f, 0.40f);
        pb.Anchor("stack", "stack", Mathematics::Vector3(0.0f, 0.17f, 0.0f));
        pb.Anchor("handle.left", "hand", Mathematics::Vector3(-0.294f, 0.11f, 0.0f), "fixed", Mathematics::Vector3(-1.0f, 0.0f, 0.0f));
        pb.Anchor("handle.right", "hand", Mathematics::Vector3(0.294f, 0.11f, 0.0f), "fixed", Math::kAxisX);
        pb.Box("crate", Mathematics::Vector3(0.0f, size.y * 0.5f, 0.0f), size);
        pb.Access(0.46f, 0.58f);
    }
    else if (kind == "sack")
    {
        pb.FourFeet(0.05f, 0.045f);
        pb.Box("body", Mathematics::Vector3(0.0f, 0.258f, 0.0f), Mathematics::Vector3(size.x * 0.91f, 0.516f, size.z * 0.91f));
        pb.Anchor("tie", "hand", Mathematics::Vector3(0.0f, 0.516f, 0.0f), "fixed", Math::kAxisY, Math::kAxisZ);
        pb.Access(0.35f, 0.38f);
    }
    else if (kind == "scale")
    {
        const float load = Math::Clamp(GetControl(pb.Plan, "load", 6.0f), 0.0f, 15.0f);
        pb.FourFeet(0.114f, 0.09f);
        const Mathematics::Vector3 pivot(0.0f, 0.429f, -0.126f);
        const float angle = -0.28f - (load / 15.0f) * 4.35f;
        pb.SetRig("needle", Math::HingeInPlace(Math::kAxisZ, angle, pivot));
        pb.Box("base", Mathematics::Vector3(0.0f, 0.085f, -0.025f), Mathematics::Vector3(0.29f, 0.17f, 0.27f));
        pb.Box("dial", Mathematics::Vector3(0.0f, pivot.y, pivot.z - 0.01f), Mathematics::Vector3(0.22f, 0.22f, 0.035f));
        pb.Surface("platform", Mathematics::Vector3(0.0f, 0.215f, -0.025f), 0.235f, 0.22f);
        pb.Anchor("weigh", "load", Mathematics::Vector3(0.0f, 0.227f, -0.025f));
        pb.Anchor("readout", "readout", Mathematics::Vector3(pivot.x, pivot.y, pivot.z + 0.012f), "fixed", Mathematics::Vector3(0.0f, 0.16f, 0.987f));
        pb.Access(0.40f, 0.38f);
        pb.Result.NeedleAngle = angle;
    }
    else if (kind == "handcart")
    {
        const float travel = GetControl(pb.Plan, "distance");
        const float steer = Math::Clamp(GetControl(pb.Plan, "steer"), -0.8f, 0.8f);
        constexpr float kR = 0.155f, kCY = 0.159f, kTrack = 0.67f, kWB = 0.538f, kRearZ = -0.235f, kFrontZ = 0.303f;
        const AlltagRigidFrame travelRig = Math::Translate(Mathematics::Vector3(0.0f, 0.0f, travel));
        const Mathematics::Vector3 pivot(0.0f, kCY, kFrontZ);
        const AlltagRigidFrame steerRig = Math::Compose(travelRig, Math::HingeInPlace(Math::kAxisY, steer, pivot));
        pb.SetRig("travel", travelRig);
        pb.SetRig("frontSteer", steerRig);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            const Mathematics::Vector3 fpos(fs * kTrack * 0.5f, kCY, kFrontZ);
            const Mathematics::Vector3 rpos(fs * kTrack * 0.5f, kCY, kRearZ);
            pb.SetRig(s < 0 ? "frontWheel.-1" : "frontWheel.1", Math::Compose(steerRig, Math::HingeInPlace(Math::kAxisX, travel / kR, fpos)));
            pb.SetRig(s < 0 ? "rearWheel.-1" : "rearWheel.1", Math::Compose(travelRig, Math::HingeInPlace(Math::kAxisX, travel / kR, rpos)));
            pb.Contact("wheel.front." + std::to_string(s), Mathematics::Vector3(fpos.x, 0.0f, fpos.z), "frontSteer", 0.025f);
            pb.Contact("wheel.rear." + std::to_string(s), Mathematics::Vector3(rpos.x, 0.0f, rpos.z), "travel", 0.025f);
            pb.Anchor("grip." + std::to_string(s), "hand", Mathematics::Vector3(fs * 0.15f, 0.74f, 0.78f), "frontSteer");
        }
        pb.Surface("bed", Mathematics::Vector3(0.0f, 0.208f, 0.0f), 0.58f, 0.76f, "travel");
        pb.Box("bed", Mathematics::Vector3(0.0f, 0.365f, 0.0f), Mathematics::Vector3(0.58f, 0.31f, 0.76f), "travel");
        pb.Box("handle", Mathematics::Vector3(0.0f, 0.45f, 0.54f), Mathematics::Vector3(0.45f, 0.58f, 0.48f), "frontSteer");
        pb.Anchor("drawbar", "hand", Mathematics::Vector3(0.0f, 0.74f, 0.78f), "frontSteer");
        pb.Access(0.78f, 0.76f, "travel");
        pb.Result.WheelAngle = travel / kR;
        if (std::fabs(steer) >= 1e-4f)
        {
            pb.Result.HasTurnRadius = true;
            pb.Result.TurnRadius = kWB / std::tan(std::fabs(steer));
        }
    }
    else if (kind == "gloves")
    {
        pb.Contact("glove.left", Mathematics::Vector3(-0.101f, 0.0f, 0.0f), "fixed", 0.028f);
        pb.Contact("glove.right", Mathematics::Vector3(0.101f, 0.0f, 0.0f), "fixed", 0.028f);
        pb.Box("pair", Mathematics::Vector3(0.0f, size.y * 0.5f, 0.0f), size);
        pb.Access(0.3f, 0.48f);
    }
    else if (kind == "milkCan")
    {
        pb.FourFeet(0.109f, 0.109f);
        pb.Box("can", Mathematics::Vector3(0.0f, 0.291f, 0.0f), Mathematics::Vector3(0.286f, 0.594f, 0.286f));
        pb.Anchor("mouth", "fill", Mathematics::Vector3(0.0f, 0.594f, 0.0f), "fixed", Math::kAxisY);
        pb.Access(0.5f, 0.4f);
    }
    else if (kind == "bottle")
    {
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            pb.Contact("base.x." + std::to_string(s), Mathematics::Vector3(fs * 0.031f, 0.0f, 0.0f), "fixed", 0.003f);
            pb.Contact("base.z." + std::to_string(s), Mathematics::Vector3(0.0f, 0.0f, fs * 0.031f), "fixed", 0.003f);
        }
        pb.Anchor("neck", "hand", Mathematics::Vector3(0.0f, 0.246f, 0.0f), "fixed", Math::kAxisY);
        pb.Anchor("mouth", "outlet", Mathematics::Vector3(0.0f, 0.3f, 0.0f), "fixed", Math::kAxisY);
        pb.Box("body", Mathematics::Vector3(0.0f, 0.15f, 0.0f), size);
    }
    else if (kind == "chalkboard")
    {
        const float fold = Math::Clamp(GetControl(pb.Plan, "fold"));
        constexpr float kLen = 1.074f;
        const float a = 0.241f * (1.0f - fold) + 0.037f * fold;
        const float h = kLen * std::cos(a);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            const char* rig = s > 0 ? "board" : "brace";
            pb.SetRig(rig, Math::Hinge(Math::kAxisX, -fs * a,
                                       Mathematics::Vector3(0.0f, kLen, 0.0f),
                                       Mathematics::Vector3(0.0f, h + 0.006f, 0.0f)));
            const float x = s > 0 ? 0.251f : 0.207f;
            for (int t : {-1, 1})
                pb.Contact("toe." + std::to_string(s) + "." + std::to_string(t),
                           Mathematics::Vector3(static_cast<float>(t) * x, 0.0f, fs * kLen * std::sin(a)));
            pb.Box("frame." + std::to_string(s), Mathematics::Vector3(0.0f, 0.536f, 0.0f),
                   Mathematics::Vector3(2.0f * x + 0.04f, kLen, 0.042f), rig);
        }
        pb.Anchor("hinge", "joint", Mathematics::Vector3(0.0f, kLen, 0.0f), "board", Math::kAxisX);
        pb.Anchor("face", "display", Mathematics::Vector3(0.0f, 0.654f, 0.0396f), "board");
        pb.Access(0.44f);
        pb.Result.FoldAngle = a;
    }
    else if (kind == "marketStall")
    {
        pb.FourFeet(0.879f, 0.348f);
        pb.Surface("counter", Mathematics::Vector3(0.0f, 0.836f, 0.0f), 1.97f, 0.78f);
        for (int s : {-1, 1})
        {
            for (int t : {-1, 1})
            {
                const float fs = static_cast<float>(s);
                const float ft = static_cast<float>(t);
                pb.Anchor("tie." + std::to_string(s) + "." + std::to_string(t), "mount",
                          Mathematics::Vector3(fs * 0.879f, 1.96f, ft * 0.348f));
                pb.Box("leg." + std::to_string(s) + "." + std::to_string(t),
                       Mathematics::Vector3(fs * 0.879f, 1.03f, ft * 0.348f),
                       Mathematics::Vector3(0.055f, 2.06f, 0.055f));
            }
        }
        pb.Box("counter", Mathematics::Vector3(0.0f, 0.424f, 0.0f), Mathematics::Vector3(1.97f, 0.822f, 0.8f));
        pb.Box("canopy", Mathematics::Vector3(0.0f, 2.168f, 0.0f), Mathematics::Vector3(2.24f, 0.42f, 1.68f));
        pb.Box("sales", Mathematics::Vector3(0.0f, 0.77f, -0.834f), Mathematics::Vector3(1.98f, 1.54f, 0.825f), "fixed", true);
        pb.Access(0.54f, 1.94f);
    }
}

void PoseStreet(PoseBuilder& pb, const AlltagCatalogEntry& entry)
{
    const std::string_view kind(entry.Kind);
    const auto& size = pb.Plan.Size;

    if (kind == "wireBin")
    {
        const float pull = Math::Clamp(GetControl(pb.Plan, "pull"));
        const float dist = pull * 0.48f;
        pb.SetRig("insert", Math::Translate(Mathematics::Vector3(0.0f, 0.0f, dist)));
        pb.FourFeet(0.235f, 0.235f);
        pb.Surface("rim", Mathematics::Vector3(0.0f, 0.84f, 0.0f), 0.50f, 0.47f);
        pb.Surface("liner.floor", Mathematics::Vector3(0.0f, 0.12f, 0.0f), 0.40f, 0.38f, "insert");
        pb.Box("cage", Mathematics::Vector3(0.0f, 0.42f, 0.0f), Mathematics::Vector3(0.54f, 0.84f, 0.54f));
        pb.Box("insert", Mathematics::Vector3(0.0f, 0.40f, 0.0f), Mathematics::Vector3(0.40f, 0.68f, 0.38f), "insert");
        pb.Access(0.50f, 0.72f);
        pb.Result.InsertPullDistance = dist;
    }
    else if (kind == "ashBin")
    {
        const float lid = Math::Clamp(GetControl(pb.Plan, "lid"));
        pb.SetRig("lid", Math::HingeInPlace(Math::kAxisX, -lid * 1.28f, Mathematics::Vector3(0.0f, 1.075f, -0.07f)));
        pb.Contact("post-base", Math::kOrigin, "fixed", 0.055f);
        pb.Box("body", Mathematics::Vector3(0.0f, 0.84f, 0.0f), Mathematics::Vector3(0.34f, 0.47f, 0.34f));
        pb.Box("lid", Mathematics::Vector3(0.0f, 1.105f, 0.0f), Mathematics::Vector3(0.34f, 0.10f, 0.34f), "lid");
        pb.Access(0.48f, 0.5f);
    }
    else if (kind == "dustbin")
    {
        const float lid = Math::Clamp(GetControl(pb.Plan, "lid"));
        pb.SetRig("lid", Math::HingeInPlace(Math::kAxisX, -lid * 1.18f, Mathematics::Vector3(0.0f, 0.745f, -0.245f)));
        pb.FourFeet(0.23f, 0.23f);
        pb.Box("body", Mathematics::Vector3(0.0f, 0.38f, 0.0f), Mathematics::Vector3(0.58f, 0.68f, 0.58f));
        pb.Box("lid", Mathematics::Vector3(0.0f, 0.772f, 0.0f), Mathematics::Vector3(0.60f, 0.12f, 0.60f), "lid");
        pb.Access(0.62f, 0.85f);
    }
    else if (kind == "mailbox")
    {
        const float flap = Math::Clamp(GetControl(pb.Plan, "flap"));
        pb.SetRig("flap", Math::HingeInPlace(Math::kAxisX, -flap * 0.95f, Mathematics::Vector3(0.0f, 1.105f, 0.203f)));
        pb.Contact("post", Math::kOrigin, "fixed", 0.045f);
        pb.Anchor("letter-slot", "mail", Mathematics::Vector3(0.0f, 1.04f, 0.216f));
        pb.Box("pillar.shell", Mathematics::Vector3(0.0f, 0.90f, 0.0f), Mathematics::Vector3(0.46f, 0.78f, 0.46f));
        pb.Box("letter-flap", Mathematics::Vector3(0.0f, 1.055f, 0.215f), Mathematics::Vector3(0.30f, 0.065f, 0.016f), "flap");
        pb.Access(0.64f, 0.74f);
    }
    else if (kind == "bikeRack")
    {
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            for (int t : {-1, 1})
                pb.Contact("outer-foot." + std::to_string(s) + "." + std::to_string(t),
                           Mathematics::Vector3(fs * 0.70f, 0.0f, static_cast<float>(t) * 0.43f), "fixed", 0.05f);
            pb.Anchor("wheel." + std::to_string(s), "wheel",
                      Mathematics::Vector3(fs * 0.43f, 0.34f, -0.08f), "fixed", Math::kAxisZ, Math::kAxisX);
            pb.Anchor("lock." + std::to_string(s), "lock",
                      Mathematics::Vector3(fs * 0.20f, 0.73f, -0.18f), "fixed", Math::kAxisX, Math::kAxisY);
            pb.Surface("wheel.channel." + std::to_string(s), Mathematics::Vector3(fs * 0.43f, 0.0f, 0.0f), 0.11f, 0.86f);
        }
        pb.Box("centre.locking.hoop", Mathematics::Vector3(0.0f, 0.40f, -0.18f), Mathematics::Vector3(0.43f, 0.80f, 0.05f));
        pb.Box("rear.crossbar", Mathematics::Vector3(0.0f, 0.022f, -0.43f), Mathematics::Vector3(1.40f, 0.032f, 0.032f));
        pb.Access(0.82f, 1.52f);
    }
    else if (kind == "bikeHoop")
    {
        for (int s : {-1, 1})
            pb.Contact("foot." + std::to_string(s), Mathematics::Vector3(static_cast<float>(s) * 0.36f, 0.0f, 0.0f), "fixed", 0.04f);
        pb.Box("hoop", Mathematics::Vector3(0.0f, 0.41f, 0.0f), size);
        pb.Access(0.95f, 1.08f);
    }
    else if (kind == "bollard")
    {
        pb.Contact("base", Math::kOrigin, "fixed", 0.09f);
        pb.Anchor("top", "obstacle", Mathematics::Vector3(0.0f, 0.80f, 0.0f));
        pb.Box("bollard", Mathematics::Vector3(0.0f, 0.415f, 0.0f), Mathematics::Vector3(0.264f, 0.83f, 0.264f));
    }
    else if (kind == "posterStand")
    {
        pb.FourFeet(0.36f, 0.18f);
        pb.Surface("display", Mathematics::Vector3(0.0f, 1.31f, 0.24f), 0.74f, 1.03f);
        pb.Box("poster-frame", Mathematics::Vector3(0.0f, 1.31f, 0.19f), Mathematics::Vector3(0.82f, 1.20f, 0.09f));
        pb.Access(0.78f, 1.0f);
    }
    else if (kind == "posterColumn")
    {
        pb.Contact("base", Math::kOrigin, "fixed", 0.24f);
        for (int i = 0; i < 3; ++i)
        {
            const float yaw = static_cast<float>(i) * Math::kTwoPi / 3.0f;
            pb.Anchor("poster." + std::to_string(i), "display",
                      Mathematics::Vector3(std::sin(yaw) * 0.491f, 1.61f, std::cos(yaw) * 0.491f),
                      "fixed", Mathematics::Vector3(std::sin(yaw), 0.0f, std::cos(yaw)));
        }
        pb.Box("column", Mathematics::Vector3(0.0f, 1.24f, 0.0f), Mathematics::Vector3(1.04f, 2.48f, 1.04f));
        pb.Access(0.72f, 1.28f);
    }
    else if (kind == "timetable")
    {
        pb.Contact("post-base", Math::kOrigin, "fixed", 0.055f);
        pb.Anchor("schedule", "read", Mathematics::Vector3(0.0f, 1.57f, 0.24f));
        pb.Box("case", Mathematics::Vector3(0.0f, 1.57f, 0.13f), Mathematics::Vector3(0.52f, 0.98f, 0.20f));
        pb.Access(0.72f, 0.76f);
    }
    else if (kind == "stopSign")
    {
        pb.Contact("post-base", Math::kOrigin, "fixed", 0.045f);
        pb.Anchor("stop-mark", "sign", Mathematics::Vector3(0.0f, 1.63f, 0.093f));
        pb.Box("sign-pole", Mathematics::Vector3(0.0f, 1.06f, 0.0f), Mathematics::Vector3(0.056f, 2.12f, 0.056f));
        pb.Box("sign-face", Mathematics::Vector3(0.0f, 1.63f, 0.068f), Mathematics::Vector3(0.55f, 0.55f, 0.084f));
        pb.Access(0.64f, 0.72f);
    }
    else if (kind == "newsBox")
    {
        const float hatch = Math::Clamp(GetControl(pb.Plan, "hatch"));
        pb.SetRig("hatch", Math::HingeInPlace(Math::kAxisX, -hatch * 0.98f, Mathematics::Vector3(0.0f, 0.44f, 0.226f)));
        pb.Contact("foot", Math::kOrigin, "fixed", 0.08f);
        pb.Box("cabinet", Mathematics::Vector3(0.0f, 0.77f, 0.0f), Mathematics::Vector3(0.54f, 1.38f, 0.42f));
        pb.Box("delivery-hatch", Mathematics::Vector3(0.0f, 0.345f, 0.232f), Mathematics::Vector3(0.39f, 0.19f, 0.024f), "hatch");
        pb.Access(0.67f, 0.75f);
    }
    else if (kind == "phoneBooth")
    {
        const float door = Math::Clamp(GetControl(pb.Plan, "door"));
        pb.SetRig("door", Math::HingeInPlace(Math::kAxisY, -door * 1.15f, Mathematics::Vector3(-0.455f, 0.16f, 0.49f)));
        pb.FourFeet(0.46f, 0.43f);
        pb.Anchor("door-handle", "hand", Mathematics::Vector3(0.37f, 1.03f, 0.50f), "door", Math::kAxisX);
        pb.Anchor("telephone", "use", Mathematics::Vector3(0.415f, 1.28f, -0.05f));
        pb.Box("booth", Mathematics::Vector3(0.0f, 1.195f, 0.0f), Mathematics::Vector3(1.10f, 2.39f, 1.02f));
        pb.Box("door", Mathematics::Vector3(0.0f, 1.155f, 0.45f), Mathematics::Vector3(0.91f, 1.99f, 0.10f), "door");
        pb.Access(1.06f, 1.20f);
    }
    else if (kind == "handPump")
    {
        const float stroke = Math::Clamp(GetControl(pb.Plan, "stroke", 0.5f));
        const Mathematics::Vector3 pivot(0.0f, 1.58f, -0.04f);
        const float angle = 0.36f + (stroke - 0.5f) * 0.44f;
        pb.SetRig("lever", Math::HingeInPlace(Math::kAxisX, angle, pivot));
        pb.FourFeet(0.19f, 0.20f);
        pb.Anchor("lever-grip", "hand", Mathematics::Vector3(0.0f, pivot.y, -0.79f), "lever");
        pb.Anchor("spout", "outlet", Mathematics::Vector3(0.0f, 1.10f, 0.43f), "fixed", Mathematics::Vector3(0.0f, -0.96f, 0.28f));
        pb.Box("pump", Mathematics::Vector3(0.0f, 0.79f, 0.0f), Mathematics::Vector3(0.41f, 1.56f, 0.41f));
        pb.Box("lever", Mathematics::Vector3(0.0f, pivot.y, -0.46f), Mathematics::Vector3(0.16f, 0.14f, 0.97f), "lever");
        pb.Access(0.94f, 0.82f);
        pb.Result.StrokeAngle = angle;
    }
}

void PoseCollectionFallback(PoseBuilder& pb, const AlltagCatalogEntry& entry)
{
    const auto& s = pb.Plan.Size;
    const float hx = std::max(0.02f, s.x * 0.42f);
    const float hz = std::max(0.02f, s.z * 0.42f);

    if (s.x > 0.16f && s.z > 0.16f)
        pb.FourFeet(hx, hz);
    else
        pb.Contact("base", Math::kOrigin, "fixed", std::max(0.01f, std::min(s.x, s.z) * 0.35f));

    // Expose an articulated rig driven by PrimaryControl for all supplemental items.
    if (entry.Control0 && entry.Control0[0] != '\0')
    {
        const float angle = pb.Plan.Control0 * 1.1f;
        pb.SetRig("active", Math::HingeInPlace(Math::kAxisX, angle, Mathematics::Vector3(0.0f, s.y * 0.55f, 0.0f)));
        pb.Anchor("control", "joint", Mathematics::Vector3(0.0f, s.y * 0.55f, 0.0f), "active", Math::kAxisX);
        pb.Result.FoldAngle = angle;
    }

    pb.Anchor("handle", "hand", Mathematics::Vector3(0.0f, s.y * 0.75f, 0.0f));
    pb.Surface("top", Mathematics::Vector3(0.0f, s.y, 0.0f), s.x, s.z);
    if (entry.StackPitch > 0.0f)
        pb.Anchor("register", "stack", Mathematics::Vector3(0.0f, entry.StackPitch, 0.0f));

    pb.Box("envelope", Mathematics::Vector3(0.0f, s.y * 0.5f, 0.0f), s);
    pb.Access(std::max(0.35f, s.z * 0.6f), std::max(0.45f, s.x));
}

} // namespace

std::size_t GetCatalogCount() noexcept
{
    return kAlltagCatalogCount;
}

const AlltagCatalogEntry& GetCatalogEntry(std::size_t index) noexcept
{
    if (index >= kAlltagCatalogCount)
        return kAlltagCatalog[kAlltagDefaultKindIndex];
    return kAlltagCatalog[index];
}

bool FindCatalogIndex(std::string_view kind, std::size_t& outIndex) noexcept
{
    if (const std::size_t* found = KindLookupTable().Find(kind))
    {
        outIndex = *found;
        return true;
    }
    return false;
}

const AlltagCatalogEntry* FindCatalogEntry(std::string_view kind) noexcept
{
    std::size_t idx = 0u;
    if (!FindCatalogIndex(kind, idx))
        return nullptr;
    return &kAlltagCatalog[idx];
}

std::vector<std::size_t> GetCoreKindIndices()
{
    std::vector<std::size_t> out;
    out.reserve(kAlltagCoreCount);
    for (std::size_t i = 0; i < kAlltagCatalogCount; ++i)
    {
        if (kAlltagCatalog[i].IsCore)
            out.push_back(i);
    }
    return out;
}

std::vector<std::size_t> GetKindIndicesByFamily(AlltagFamily family)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < kAlltagCatalogCount; ++i)
    {
        if (kAlltagCatalog[i].Family == family)
            out.push_back(i);
    }
    return out;
}

std::vector<std::size_t> GetKindIndicesByCollection(std::string_view collection)
{
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < kAlltagCatalogCount; ++i)
    {
        if (kAlltagCatalog[i].Collection && collection == kAlltagCatalog[i].Collection)
            out.push_back(i);
    }
    return out;
}

std::vector<std::size_t> GetAvailableKindIndices(const AlltagStyle& style)
{
    std::vector<std::size_t> out;
    if (style.Year < 1800 || style.Year > 2200)
        return out;
    out.reserve(kAlltagCatalogCount);
    for (std::size_t i = 0; i < kAlltagCatalogCount; ++i)
        out.push_back(i);
    return out;
}

AlltagPlan PlanObjectByIndex(std::size_t kindIndex,
                             uint32_t seed,
                             std::string_view id,
                             const AlltagStyle* styleOverride)
{
    if (kindIndex >= kAlltagCatalogCount)
        kindIndex = kAlltagDefaultKindIndex;
    const AlltagCatalogEntry& entry = kAlltagCatalog[kindIndex];

    AlltagPlan plan{};
    plan.Revision = 1u;
    plan.KindIndex = static_cast<uint16_t>(kindIndex);
    plan.Kind = entry.Kind;
    plan.Family = entry.Family;
    plan.Id = id.empty() ? MakeDefaultId(entry.Kind, seed) : std::string(id);
    plan.Seed = seed;
    plan.Size = Mathematics::Vector3(entry.Size[0], entry.Size[1], entry.Size[2]);

    if (styleOverride)
    {
        plan.Style = *styleOverride;
        plan.Style.Year = std::clamp(plan.Style.Year, 1800, 2200);
        plan.Style.Wear = Math::Clamp(plan.Style.Wear, 0.0f, 1.0f);
    }
    else
    {
        static constexpr std::array<AlltagFinish, 4> kDefaultFinishes = {{
            AlltagFinish::Pine, AlltagFinish::Oxblood, AlltagFinish::Sea, AlltagFinish::Butter
        }};
        const std::size_t pick = static_cast<std::size_t>(Math::SampleUnit(seed, entry.Kind, "paint") * 4.0f) % 4u;
        plan.Style.Finish = kDefaultFinishes[pick];
        plan.Style.Wear = 0.26f + 0.5f * Math::SampleUnit(seed, entry.Kind, "wear");
        plan.Style.Repaired = Math::SampleUnit(seed, entry.Kind, "repair") < 0.23f;
    }

    plan.Control0 = entry.DefaultControl0;
    plan.Control1 = entry.DefaultControl1;
    plan.Control2 = entry.DefaultControl2;
    plan.Up = Math::kAxisY;
    return plan;
}

AlltagPlan PlanObject(std::string_view kind,
                      uint32_t seed,
                      std::string_view id,
                      const AlltagStyle* styleOverride)
{
    std::size_t idx = kAlltagDefaultKindIndex;
    FindCatalogIndex(kind, idx);
    return PlanObjectByIndex(idx, seed, id, styleOverride);
}

bool CheckPlan(const AlltagPlan& plan, std::string* outError)
{
    auto fail = [&](const char* msg) {
        if (outError) *outError = msg;
        return false;
    };
    if (plan.Revision != 1u)
        return fail("Unsupported plan revision");
    std::size_t idx = 0u;
    if (!FindCatalogIndex(plan.Kind, idx))
        return fail("Unknown catalog kind");
    if (kAlltagCatalog[idx].Family != plan.Family)
        return fail("Plan family mismatch");
    if (plan.Id.empty())
        return fail("Plan id cannot be empty");
    if (!Math::IsFinite(plan.Size) || plan.Size.x <= 0.0f || plan.Size.y <= 0.0f || plan.Size.z <= 0.0f)
        return fail("Plan size must be three positive meters");
    if (plan.Style.Region.empty() || plan.Style.Year < 1800 || plan.Style.Year > 2200)
        return fail("Invalid plan style metadata");
    if (!std::isfinite(plan.Style.Wear) || plan.Style.Wear < 0.0f || plan.Style.Wear > 1.0f)
        return fail("Wear must be in [0, 1]");
    if (!Math::IsFinite(plan.Up) || Math::SafeNormalize(plan.Up).y < 0.5f)
        return fail("Gravity must be within 60 degrees of local +Y");
    return true;
}

AlltagCargoLevel ComputeCargoLevel(float liters) noexcept
{
    if (!(liters > 0.0f) || !std::isfinite(liters))
        return AlltagCargoLevel{};
    const auto& table = WheelbarrowVolumeTable();
    std::size_t lo = 0u;
    std::size_t hi = table.size() - 1u;
    while (hi > lo + 1u)
    {
        const std::size_t mid = (lo + hi) >> 1u;
        if (table[mid] < liters)
            lo = mid;
        else
            hi = mid;
    }
    const float denom = std::max(1e-6f, table[hi] - table[lo]);
    const float depth = 0.002f * (static_cast<float>(lo) + (liters - table[lo]) / denom);
    return {liters, depth, depth * 0.305f};
}

AlltagWaterPlane ComputeWaterPlane(float bottomRadius,
                                   float topRadius,
                                   float baseY,
                                   float lipY,
                                   float capacityLiters,
                                   float fill,
                                   const Mathematics::Vector3& localUp) noexcept
{
    AlltagWaterPlane out{};
    const float f = Math::Clamp(fill, 0.0f, 1.0f);
    const Mathematics::Vector3 up = Math::SafeNormalize(localUp, Math::kAxisY);
    const float radius = bottomRadius - 0.001f;
    const float top = topRadius - 0.001f;
    const float depth = lipY - baseY;
    if (!(radius > 0.0f && top > 0.0f && depth > 0.0f && capacityLiters > 0.0f))
        return out;

    const float taper = (top - radius) / depth;
    const float slope = std::hypot(up.x, up.z);
    const float factor = slope * radius;
    const float cap = up.y * depth;
    const float quantity = f * capacityLiters;

    out.Valid = true;
    out.Up = up;
    out.Radius = radius;
    out.Taper = taper;
    out.BaseY = baseY;

    if (cap < 1e-5f || quantity <= 0.0f)
    {
        out.Level = -factor;
        out.Liters = 0.0f;
        out.Overflow = quantity;
        return out;
    }

    auto section = [&](float h) noexcept -> float {
        return 1000.0f * Math::kPi * h * (radius * radius + h * taper * (radius + taper * h / 3.0f));
    };

    auto volume = [&](float level) noexcept -> float {
        if (factor < 1e-8f)
            return section(std::min(depth, std::max(0.0f, level / up.y)));
        float sum = 0.0f;
        float area = 0.0f;
        for (int i = 0; i < 64; ++i)
        {
            const float u = (static_cast<float>(i) + 0.5f) / 32.0f - 1.0f;
            const float w = std::sqrt(std::max(0.0f, 1.0f - u * u));
            const float g = up.y + u * slope * taper;
            const float y = (level - factor * u) / (std::fabs(g) < 1e-6f ? (g < 0.0f ? -1e-6f : 1e-6f) : g);
            const float part = section(std::min(depth, std::max(0.0f, y)));
            sum += w * (g >= 0.0f ? part : section(depth) - part);
            area += w;
        }
        return area > 0.0f ? (sum / area) : 0.0f;
    };

    float lo = -factor;
    float hi = cap - slope * top;
    const float limit = volume(hi);
    if (quantity >= limit)
    {
        out.Level = hi;
        out.Liters = limit;
        out.Overflow = quantity - limit;
        return out;
    }
    for (int i = 0; i < 26; ++i)
    {
        const float mid = (lo + hi) * 0.5f;
        if (volume(mid) < quantity)
            lo = mid;
        else
            hi = mid;
    }
    out.Level = hi;
    out.Liters = quantity;
    out.Overflow = 0.0f;
    return out;
}

AlltagObjectPose DescribeObject(const AlltagPlan& plan, const AlltagRigidFrame& frame)
{
    const AlltagCatalogEntry& entry = GetCatalogEntry(plan.KindIndex);
    PoseBuilder pb{{}, frame, plan};
    pb.SetRig("fixed", AlltagRigidFrame::Identity());

    if (entry.IsCore)
    {
        if (entry.Family == AlltagFamily::Garden)
            PoseGarden(pb, entry);
        else if (entry.Family == AlltagFamily::Market)
            PoseMarket(pb, entry);
        else
            PoseStreet(pb, entry);
    }
    else
    {
        PoseCollectionFallback(pb, entry);
    }

    if (pb.Result.Water.Valid)
    {
        const auto& w = pb.Result.Water;
        const float h = entry.LipY - entry.BaseY;
        const float d = std::hypot(w.Up.x, w.Up.z);
        const Mathematics::Vector3 outward = d > 1e-8f
            ? Mathematics::Vector3(-w.Up.x / d, 0.0f, -w.Up.z / d)
            : Math::kAxisX;
        const float rimR = w.Radius + w.Taper * h;
        pb.Anchor("low-rim", "spill",
                  Mathematics::Vector3(outward.x * rimR, entry.LipY, outward.z * rimR),
                  std::string_view(entry.Kind) == "bucket" ? "fixed" : "vessel",
                  outward, Math::kAxisY);
    }

    if (pb.Result.Collision.empty())
        pb.Box("envelope", Mathematics::Vector3(0.0f, plan.Size.y * 0.5f, 0.0f), plan.Size);

    return pb.Result;
}

} // namespace GameEngine::AlltagJs
