// PrimitiveGenerator implementation: generates standard 3D primitives and
// registers them through MeshGPURegistry with well-known GUIDs.

#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Assets/MeshGeometryUtils.h"
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Transcendental.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/FlatMap.h"
#include "Types/StringUtils.h"

#include <array>
#include <cstddef>
#include <memory>
#include <mutex>

namespace GameEngine
{
namespace Engine::Renderer
{
using namespace ::GameEngine::Rendering;
using Mathematics::AABB;
using Mathematics::Vector2;
using Mathematics::Vector3;

namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr Vector3 kUp{0.0f, 1.0f, 0.0f};

Vertex MakeVertex(const Vector3& position, const Vector3& normal, const Vector2& uv)
{
    Vertex out{};
    out.Position[0] = position.x; out.Position[1] = position.y; out.Position[2] = position.z;
    out.Normal[0] = normal.x;     out.Normal[1] = normal.y;     out.Normal[2] = normal.z;
    out.TexCoords[0] = uv.x;      out.TexCoords[1] = uv.y;
    return out;
}

void ComputeMeshBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
        return;
    AABB bounds = AABB::Empty();
    for (const Vertex& vertex : mesh.Vertices)
        bounds.Expand({vertex.Position[0], vertex.Position[1], vertex.Position[2]});
    mesh.MinBounds[0] = bounds.min.x;
    mesh.MinBounds[1] = bounds.min.y;
    mesh.MinBounds[2] = bounds.min.z;
    mesh.MaxBounds[0] = bounds.max.x;
    mesh.MaxBounds[1] = bounds.max.y;
    mesh.MaxBounds[2] = bounds.max.z;
}

void FinalizePrimitiveMesh(Mesh& mesh)
{
    GenerateMeshTangents(mesh);
    ComputeMeshBounds(mesh);
}

} // namespace

// --- Well-known GUIDs ---

GUID PrimitiveGenerator::CubeGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/primitive/cube");
    return kGuid;
}
GUID PrimitiveGenerator::SphereGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/primitive/sphere");
    return kGuid;
}
GUID PrimitiveGenerator::CapsuleGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/primitive/capsule");
    return kGuid;
}
GUID PrimitiveGenerator::PlaneGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/primitive/plane");
    return kGuid;
}
// Particle extraction asks for this GUID in every frame: it is derived once.
GUID PrimitiveGenerator::PlaneSpriteUvGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/primitive/plane_sprite_uv");
    return kGuid;
}
GUID PrimitiveGenerator::GroundGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/primitive/ground");
    return kGuid;
}
GUID PrimitiveGenerator::DefaultMaterialGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/material/default_unlit");
    return kGuid;
}
GUID PrimitiveGenerator::ReflectionProbeTestMaterialGuid()
{
    static const GUID kGuid = GUID::Derive(GUID::Null(), "engine/material/reflection_probe_test");
    return kGuid;
}

GUID PrimitiveGenerator::GuidFromName(std::string_view name)
{
    if (EqualsIgnoreCase(name, "cube"))
        return CubeGuid();
    if (EqualsIgnoreCase(name, "sphere"))
        return SphereGuid();
    if (EqualsIgnoreCase(name, "capsule"))
        return CapsuleGuid();
    if (EqualsIgnoreCase(name, "plane"))
        return PlaneGuid();
    if (EqualsIgnoreCase(name, "planespriteuv"))
        return PlaneSpriteUvGuid();
    if (EqualsIgnoreCase(name, "plane_sprite"))
        return PlaneSpriteUvGuid();
    if (EqualsIgnoreCase(name, "plane_sprite_uv"))
        return PlaneSpriteUvGuid();
    if (EqualsIgnoreCase(name, "ground"))
        return GroundGuid();
    return GUID::Null();
}

std::string_view PrimitiveGenerator::NameFromGuid(const GUID& guid)
{
    if (guid == CubeGuid())    return "Cube";
    if (guid == SphereGuid())  return "Sphere";
    if (guid == CapsuleGuid()) return "Capsule";
    if (guid == PlaneGuid())        return "Plane";
    if (guid == PlaneSpriteUvGuid()) return "PlaneSpriteUv";
    if (guid == GroundGuid())        return "Ground";
    return {};
}

namespace
{
// A built-in material's name, or empty. It stays apart from NameFromGuid so that IsPrimitive means a mesh only.
std::string_view BuiltInMaterialName(const GUID& guid)
{
    if (guid == PrimitiveGenerator::DefaultMaterialGuid())             return "Default Material";
    if (guid == PrimitiveGenerator::ReflectionProbeTestMaterialGuid()) return "Reflection Probe Test Material";
    return {};
}
} // namespace

std::string_view PrimitiveGenerator::BuiltInAssetName(const GUID& guid)
{
    if (const std::string_view mesh = NameFromGuid(guid); !mesh.empty())
        return mesh;
    return BuiltInMaterialName(guid);
}

bool PrimitiveGenerator::IsPrimitive(const GUID& guid)
{
    return !NameFromGuid(guid).empty();
}

Components::MeshRenderer PrimitiveGenerator::MakePrimitiveMeshRenderer(
    RenderServices* rs, const GUID& meshGuid, const GUID& materialGuid)
{
    Components::MeshRenderer mr{};
    if (rs)
    {
        auto meshHandle = rs->GetMeshGPURegistry().FindHandle(
            Rendering::MeshGPUKey{meshGuid, 0});
        mr.meshGpuHandleId = meshHandle.IsValid() ? static_cast<uint64>(meshHandle) : 0;
    }
    // Store GUIDs for portable scene serialization.
    mr.modelAssetGuid.Set(meshGuid);
    mr.materialAssetGuid.Set(materialGuid);
    mr.RenderLayers = Rendering::RenderLayerMask::Default();
    return mr;
}

Components::LocalBounds PrimitiveGenerator::MakePrimitiveLocalBounds(
    RenderServices* rs, const GUID& meshGuid)
{
    // Fast path: if a registered MeshGPUEntry exists for this GUID, its
    // bounds are derived from the actual generated geometry (whatever
    // params were used at GenerateXxx-time). Use those directly so a
    // caller who registered a non-default-sized primitive gets correct
    // bounds.
    if (rs)
    {
        const auto* entry = rs->GetMeshGPURegistry().FindByKey(
            Rendering::MeshGPUKey{meshGuid, 0u});
        if (entry)
        {
            Components::LocalBounds lb{};
            lb.Box = entry->bounds;
            return lb;
        }
    }

    // Fallback: default-parameter geometry for the GUID. Matches the
    // bounds RegisterAll would produce (since RegisterAll calls each
    // GenerateXxx with no args, which in turn uses defaults), so the
    // fallback path is identical to the registry-lookup path for
    // default-parameter primitives. Diverges only if a caller
    // explicitly registered with non-default params AND skipped passing
    // rs to this factory.
    Components::LocalBounds lb{};
    lb.Box.center = {0.0f, 0.0f, 0.0f};

    if (meshGuid == CapsuleGuid())
    {
        // Default capsule: radius 0.5, halfHeight 0.5 → total height 2.0
        // (cylinder length 1.0 + 2 hemisphere caps of radius 0.5).
        lb.Box.halfExtents = {0.5f, 1.0f, 0.5f};
    }
    else if (meshGuid == PlaneGuid() || meshGuid == PlaneSpriteUvGuid() || meshGuid == GroundGuid())
    {
        // Plane is flat in XZ; zero Y extent. The slab test handles the
        // degenerate axis correctly (tMin == tMax on Y when origin.y is
        // exactly on the plane), so a zero-height AABB is fine for picking.
        lb.Box.halfExtents = {0.5f, 0.0f, 0.5f};
    }
    else
    {
        // Cube, Sphere, and any unknown GUID default to the unit cube
        // (halfExtents 0.5,0.5,0.5) — matches the geometry of both the
        // default cube primitive and the default sphere primitive
        // (radius 0.5 inscribes a unit cube).
        lb.Box.halfExtents = {0.5f, 0.5f, 0.5f};
    }
    return lb;
}

// --- Cube ---

Mesh PrimitiveGenerator::GenerateCube(float halfExtent)
{
    Mesh mesh{};
    mesh.Name = "Cube";
    mesh.Vertices.reserve(24);
    mesh.Indices.reserve(36);
    mesh.MaterialIndex = 0;

    // Six faces, four vertices per face, unique normals per face.
    struct FaceData
    {
        Vector3 Normal;
        std::array<Vector3, 4> Corners;
    };
    const std::array<FaceData, 6> faces = {{
        {{+1.0f, 0.0f, 0.0f}, {{{+halfExtent, -halfExtent, -halfExtent}, {+halfExtent, -halfExtent, +halfExtent}, {+halfExtent, +halfExtent, +halfExtent}, {+halfExtent, +halfExtent, -halfExtent}}}},
        {{-1.0f, 0.0f, 0.0f}, {{{-halfExtent, -halfExtent, +halfExtent}, {-halfExtent, -halfExtent, -halfExtent}, {-halfExtent, +halfExtent, -halfExtent}, {-halfExtent, +halfExtent, +halfExtent}}}},
        {{0.0f, +1.0f, 0.0f}, {{{-halfExtent, +halfExtent, -halfExtent}, {+halfExtent, +halfExtent, -halfExtent}, {+halfExtent, +halfExtent, +halfExtent}, {-halfExtent, +halfExtent, +halfExtent}}}},
        {{0.0f, -1.0f, 0.0f}, {{{-halfExtent, -halfExtent, +halfExtent}, {+halfExtent, -halfExtent, +halfExtent}, {+halfExtent, -halfExtent, -halfExtent}, {-halfExtent, -halfExtent, -halfExtent}}}},
        {{0.0f, 0.0f, +1.0f}, {{{+halfExtent, -halfExtent, +halfExtent}, {-halfExtent, -halfExtent, +halfExtent}, {-halfExtent, +halfExtent, +halfExtent}, {+halfExtent, +halfExtent, +halfExtent}}}},
        {{0.0f, 0.0f, -1.0f}, {{{-halfExtent, -halfExtent, -halfExtent}, {+halfExtent, -halfExtent, -halfExtent}, {+halfExtent, +halfExtent, -halfExtent}, {-halfExtent, +halfExtent, -halfExtent}}}},
    }};
    const std::array<Vector2, 4> uvs = {{{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};

    for (const FaceData& face : faces)
    {
        const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
        for (size_t corner = 0; corner < uvs.size(); ++corner)
            mesh.Vertices.push_back(MakeVertex(face.Corners[corner], face.Normal, uvs[corner]));
        mesh.Indices.push_back(base + 0); mesh.Indices.push_back(base + 2); mesh.Indices.push_back(base + 1);
        mesh.Indices.push_back(base + 0); mesh.Indices.push_back(base + 3); mesh.Indices.push_back(base + 2);
    }

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

// --- Plane ---

namespace
{
// Cells per side of the Plane primitive. Some GPUs lose precision when they interpolate
// texture coordinates and positions across a triangle while one of the triangle's
// vertices crosses the camera's eye plane far to the side. A Plane drawn as one quad and
// scaled to a floor (20 m or 2 km) jumps near the camera by tens of pixels for a frame at
// each crossing. With 32 cells per side, Planes of 20 m, 2 km and 20 km draw without the
// jump, measured on an NVIDIA RTX 5080 with the camera 35 cm and 8 cm above the floor.
constexpr uint32_t kPlaneSegments = 32;

// The XZ square [-h, h] x [-h, h] facing +Y, cut into segments x segments cells:
// (segments + 1)^2 vertices and 2 * segments^2 triangles. Each cell splits on its
// (-X-Z, +X+Z) diagonal.
Mesh GenerateSubdividedPlane(float h, uint32_t segments)
{
    Mesh mesh{};
    mesh.Name = "SubdividedPlane";
    mesh.MaterialIndex = 0;

    const uint32_t stride = segments + 1;
    mesh.Vertices.reserve(static_cast<size_t>(stride) * stride);
    mesh.Indices.reserve(static_cast<size_t>(segments) * segments * 6);

    // Rows step along +Z, columns along +X. u runs from 1 at -X to 0 at +X,
    // v from 0 at -Z to 1 at +Z.
    for (uint32_t row = 0; row <= segments; ++row)
    {
        const float alongZ = static_cast<float>(row) / static_cast<float>(segments);
        for (uint32_t column = 0; column <= segments; ++column)
        {
            const float alongX = static_cast<float>(column) / static_cast<float>(segments);
            mesh.Vertices.push_back(MakeVertex({-h + 2.0f * h * alongX, 0.0f, -h + 2.0f * h * alongZ}, kUp, {1.0f - alongX, alongZ}));
        }
    }

    // Winding: (-X-Z, +X+Z, +X-Z) and (-X-Z, -X+Z, +X+Z), front-facing from +Y.
    for (uint32_t row = 0; row < segments; ++row)
    {
        for (uint32_t column = 0; column < segments; ++column)
        {
            const uint32_t minXMinZ = row * stride + column;
            const uint32_t maxXMinZ = minXMinZ + 1;
            const uint32_t maxXMaxZ = minXMinZ + stride + 1;
            const uint32_t minXMaxZ = minXMinZ + stride;
            mesh.Indices.push_back(minXMinZ); mesh.Indices.push_back(maxXMaxZ); mesh.Indices.push_back(maxXMinZ);
            mesh.Indices.push_back(minXMinZ); mesh.Indices.push_back(minXMaxZ); mesh.Indices.push_back(maxXMaxZ);
        }
    }

    FinalizePrimitiveMesh(mesh);
    return mesh;
}
} // namespace

Mesh PrimitiveGenerator::GeneratePlane(float h)
{
    Mesh mesh = GenerateSubdividedPlane(h, kPlaneSegments);
    mesh.Name = "Plane";
    return mesh;
}

Mesh PrimitiveGenerator::GeneratePlaneSpriteUv(float h)
{
    Mesh mesh{};
    mesh.Name = "PlaneSpriteUv";
    mesh.MaterialIndex = 0;

    // The Plane's square, normal and winding as a single quad; UVs stay sprite-oriented
    // so the first decoded image row (PNG top) matches billboard "up" for the
    // Sprite plane roll (+90° X when using CreateSpriteEntityFromTexture 2D mode)
    // for 2D cameras that look along +Z.
    mesh.Vertices.push_back(MakeVertex({-h, 0.0f, -h}, kUp, {0.0f, 1.0f}));
    mesh.Vertices.push_back(MakeVertex({+h, 0.0f, -h}, kUp, {1.0f, 1.0f}));
    mesh.Vertices.push_back(MakeVertex({+h, 0.0f, +h}, kUp, {1.0f, 0.0f}));
    mesh.Vertices.push_back(MakeVertex({-h, 0.0f, +h}, kUp, {0.0f, 0.0f}));

    mesh.Indices = {0, 2, 1, 0, 3, 2};

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

// --- Sphere ---

Mesh PrimitiveGenerator::GenerateSphere(float radius, uint32_t segments, uint32_t rings)
{
    Mesh mesh{};
    mesh.Name = "Sphere";
    mesh.MaterialIndex = 0;

    // Math::SinCos gives the same vertex bits on every platform.
    for (uint32_t ring = 0; ring <= rings; ++ring)
    {
        const float phi = kPi * static_cast<float>(ring) / static_cast<float>(rings);
        const Math::SinAndCos phiTrig = Math::SinCos(phi);

        for (uint32_t segment = 0; segment <= segments; ++segment)
        {
            const float theta = 2.0f * kPi * static_cast<float>(segment) / static_cast<float>(segments);
            const Math::SinAndCos thetaTrig = Math::SinCos(theta);

            const Vector3 normal{
                phiTrig.Sin * thetaTrig.Cos,
                phiTrig.Cos,
                phiTrig.Sin * thetaTrig.Sin};
            const Vector2 uv{
                static_cast<float>(segment) / static_cast<float>(segments),
                static_cast<float>(ring) / static_cast<float>(rings)};

            mesh.Vertices.push_back(MakeVertex(normal * radius, normal, uv));
        }
    }

    for (uint32_t ring = 0; ring < rings; ++ring)
    {
        for (uint32_t segment = 0; segment < segments; ++segment)
        {
            const uint32_t topLeft = ring * (segments + 1) + segment;
            const uint32_t bottomLeft = topLeft + segments + 1;
            mesh.Indices.push_back(topLeft);     mesh.Indices.push_back(topLeft + 1);    mesh.Indices.push_back(bottomLeft);
            mesh.Indices.push_back(topLeft + 1); mesh.Indices.push_back(bottomLeft + 1); mesh.Indices.push_back(bottomLeft);
        }
    }

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

// --- Capsule ---

Mesh PrimitiveGenerator::GenerateCapsule(float radius, float halfHeight, uint32_t segments, uint32_t rings)
{
    Mesh mesh{};
    mesh.Name = "Capsule";
    mesh.MaterialIndex = 0;

    // Top hemisphere. Math::SinCos gives the same vertex bits on every platform.
    for (uint32_t ring = 0; ring <= rings; ++ring)
    {
        const float phi = (kPi * 0.5f) * static_cast<float>(ring) / static_cast<float>(rings);
        const Math::SinAndCos phiTrig = Math::SinCos(phi);

        for (uint32_t segment = 0; segment <= segments; ++segment)
        {
            const float theta = 2.0f * kPi * static_cast<float>(segment) / static_cast<float>(segments);
            const Math::SinAndCos thetaTrig = Math::SinCos(theta);

            const Vector3 normal{
                phiTrig.Sin * thetaTrig.Cos,
                phiTrig.Cos,
                phiTrig.Sin * thetaTrig.Sin};
            const Vector3 position{
                normal.x * radius,
                normal.y * radius + halfHeight,
                normal.z * radius};
            const Vector2 uv{
                static_cast<float>(segment) / static_cast<float>(segments),
                static_cast<float>(ring) / static_cast<float>(rings * 2 + 1)};

            mesh.Vertices.push_back(MakeVertex(position, normal, uv));
        }
    }

    // Cylinder body (two rings).
    for (int side = 0; side < 2; ++side)
    {
        const float yOffset = (side == 0) ? halfHeight : -halfHeight;
        const float vBase = (side == 0) ? 0.5f - 0.1f : 0.5f + 0.1f;

        for (uint32_t segment = 0; segment <= segments; ++segment)
        {
            const float theta = 2.0f * kPi * static_cast<float>(segment) / static_cast<float>(segments);
            const Math::SinAndCos thetaTrig = Math::SinCos(theta);
            const Vector3 normal{thetaTrig.Cos, 0.0f, thetaTrig.Sin};
            const Vector3 position{normal.x * radius, yOffset, normal.z * radius};
            const Vector2 uv{static_cast<float>(segment) / static_cast<float>(segments), vBase};

            mesh.Vertices.push_back(MakeVertex(position, normal, uv));
        }
    }

    // Bottom hemisphere.
    for (uint32_t ring = 0; ring <= rings; ++ring)
    {
        const float phi = (kPi * 0.5f) + (kPi * 0.5f) * static_cast<float>(ring) / static_cast<float>(rings);
        const Math::SinAndCos phiTrig = Math::SinCos(phi);

        for (uint32_t segment = 0; segment <= segments; ++segment)
        {
            const float theta = 2.0f * kPi * static_cast<float>(segment) / static_cast<float>(segments);
            const Math::SinAndCos thetaTrig = Math::SinCos(theta);

            const Vector3 normal{
                phiTrig.Sin * thetaTrig.Cos,
                phiTrig.Cos,
                phiTrig.Sin * thetaTrig.Sin};
            const Vector3 position{
                normal.x * radius,
                normal.y * radius - halfHeight,
                normal.z * radius};
            const Vector2 uv{
                static_cast<float>(segment) / static_cast<float>(segments),
                0.5f + 0.5f * static_cast<float>(ring) / static_cast<float>(rings)};

            mesh.Vertices.push_back(MakeVertex(position, normal, uv));
        }
    }

    // Indices: top hemisphere.
    const uint32_t stride = segments + 1;
    for (uint32_t ring = 0; ring < rings; ++ring)
    {
        for (uint32_t segment = 0; segment < segments; ++segment)
        {
            const uint32_t topLeft = ring * stride + segment;
            const uint32_t bottomLeft = topLeft + stride;
            mesh.Indices.push_back(topLeft);     mesh.Indices.push_back(topLeft + 1);    mesh.Indices.push_back(bottomLeft);
            mesh.Indices.push_back(topLeft + 1); mesh.Indices.push_back(bottomLeft + 1); mesh.Indices.push_back(bottomLeft);
        }
    }

    // Indices: cylinder body connecting the top hemisphere, cylinder rings, and bottom hemisphere.
    const uint32_t topHemisphereEnd = (rings + 1) * stride;
    const uint32_t cylinderTop = topHemisphereEnd;
    const uint32_t cylinderBottom = cylinderTop + stride;
    const uint32_t bottomHemisphereStart = cylinderBottom + stride;

    // Top hemisphere bottom ring to cylinder top ring.
    {
        const uint32_t hemisphereRow = rings * stride;
        for (uint32_t segment = 0; segment < segments; ++segment)
        {
            const uint32_t topLeft = hemisphereRow + segment;
            const uint32_t bottomLeft = cylinderTop + segment;
            mesh.Indices.push_back(topLeft);     mesh.Indices.push_back(topLeft + 1);    mesh.Indices.push_back(bottomLeft);
            mesh.Indices.push_back(topLeft + 1); mesh.Indices.push_back(bottomLeft + 1); mesh.Indices.push_back(bottomLeft);
        }
    }

    // Cylinder top ring to cylinder bottom ring.
    for (uint32_t segment = 0; segment < segments; ++segment)
    {
        const uint32_t topLeft = cylinderTop + segment;
        const uint32_t bottomLeft = cylinderBottom + segment;
        mesh.Indices.push_back(topLeft);     mesh.Indices.push_back(topLeft + 1);    mesh.Indices.push_back(bottomLeft);
        mesh.Indices.push_back(topLeft + 1); mesh.Indices.push_back(bottomLeft + 1); mesh.Indices.push_back(bottomLeft);
    }

    // Cylinder bottom ring to bottom hemisphere top ring.
    for (uint32_t segment = 0; segment < segments; ++segment)
    {
        const uint32_t topLeft = cylinderBottom + segment;
        const uint32_t bottomLeft = bottomHemisphereStart + segment;
        mesh.Indices.push_back(topLeft);     mesh.Indices.push_back(topLeft + 1);    mesh.Indices.push_back(bottomLeft);
        mesh.Indices.push_back(topLeft + 1); mesh.Indices.push_back(bottomLeft + 1); mesh.Indices.push_back(bottomLeft);
    }

    // Bottom hemisphere.
    for (uint32_t ring = 0; ring < rings; ++ring)
    {
        for (uint32_t segment = 0; segment < segments; ++segment)
        {
            const uint32_t topLeft = bottomHemisphereStart + ring * stride + segment;
            const uint32_t bottomLeft = topLeft + stride;
            mesh.Indices.push_back(topLeft);     mesh.Indices.push_back(topLeft + 1);    mesh.Indices.push_back(bottomLeft);
            mesh.Indices.push_back(topLeft + 1); mesh.Indices.push_back(bottomLeft + 1); mesh.Indices.push_back(bottomLeft);
        }
    }

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

// --- Generation by identity ---

namespace
{
// The GUID -> generator table. Every consumer of "which primitives exist" reads
// this one array, so registration and device-rebuild recovery cannot disagree.
struct PrimitiveDef
{
    GUID (*Guid)();
    Mesh (*Generate)();
};

// Cells per side of the Ground primitive. The default ground is scaled to 6000 m, so a
// cell is 50 m. A texture coordinate or a position interpolated across a kilometer-sized
// triangle drifts by whole pixels near the camera on some GPUs, and the drift changes with
// the pose: the ground's grid lines and shadow edges jump.
constexpr uint32_t kGroundSegments = 120;

Mesh GenerateGround()
{
    Mesh mesh = GenerateSubdividedPlane(0.5f, kGroundSegments);
    mesh.Name = "Ground";
    return mesh;
}

const PrimitiveDef kPrimitiveDefs[] = {
    {&PrimitiveGenerator::CubeGuid,          [] { return PrimitiveGenerator::GenerateCube(); }},
    {&PrimitiveGenerator::SphereGuid,        [] { return PrimitiveGenerator::GenerateSphere(); }},
    {&PrimitiveGenerator::CapsuleGuid,       [] { return PrimitiveGenerator::GenerateCapsule(); }},
    {&PrimitiveGenerator::PlaneGuid,         [] { return PrimitiveGenerator::GeneratePlane(); }},
    {&PrimitiveGenerator::PlaneSpriteUvGuid, [] { return PrimitiveGenerator::GeneratePlaneSpriteUv(); }},
    {&PrimitiveGenerator::GroundGuid,        &GenerateGround},
};
} // namespace

const Mesh* PrimitiveGenerator::CachedMeshByGuid(const GUID& guid)
{
    if (!IsPrimitive(guid))
        return nullptr;

    // Each mesh lives behind its own allocation, so an insertion that moves the map's entries
    // leaves the pointers handed out before it valid.
    static std::mutex s_Mutex;
    static FlatMap<GUID, std::unique_ptr<Mesh>> s_Cache;

    std::lock_guard lock(s_Mutex);
    if (const std::unique_ptr<Mesh>* cached = s_Cache.Find(guid))
        return cached->get();

    Mesh mesh = GenerateByGuid(guid);
    if (mesh.Vertices.empty())
        return nullptr;
    return s_Cache.InsertOrAssign(guid, std::make_unique<Mesh>(std::move(mesh))).get();
}

Mesh PrimitiveGenerator::GenerateByGuid(const GUID& guid)
{
    // GUID::Derive hashes a string, and device-rebuild recovery consults this for
    // every entry with no resident asset — resolve the table's identities once.
    static const std::array<GUID, std::size(kPrimitiveDefs)> kGuids = [] {
        std::array<GUID, std::size(kPrimitiveDefs)> guids{};
        for (size_t i = 0; i < std::size(kPrimitiveDefs); ++i)
            guids[i] = kPrimitiveDefs[i].Guid();
        return guids;
    }();

    for (size_t i = 0; i < kGuids.size(); ++i)
    {
        if (kGuids[i] == guid)
            return kPrimitiveDefs[i].Generate();
    }
    return Mesh{};
}

// --- RegisterAll ---

void PrimitiveGenerator::RegisterAll(RenderServices& rs)
{
    auto& meshReg = rs.GetMeshGPURegistry();

    for (const PrimitiveDef& def : kPrimitiveDefs)
    {
        Rendering::MeshGPUKey key{def.Guid(), 0};
        Mesh mesh = def.Generate();
        // Retain the CPU copy: these are generated meshes with no ModelAsset
        // behind them, so a consumer that reads geometry back on the CPU can
        // reach them ONLY through the registry's own mirror. Without it the
        // DDGI software lane builds a BVH containing no primitives at all —
        // a scene built from cubes and planes then produces zero GI, silently,
        // because that lane omits meshes it cannot resolve rather than failing.
        // A few KB for the small meshes, about 1 MB for the Ground.
        meshReg.RegisterSubmesh(key, mesh, /*retainCpuMesh=*/true);
    }

    // Register a default PBR material for primitives and fallback usage.
    // Uses standard_pbr (same as glTF models) so shader variant caches are
    // shared — primitives pre-warm the variants that models need.
    if (!rs.Materials().Registry().Find(DefaultMaterialGuid()))
    {
        MaterialDocument doc = MaterialDocument::CreateDefaultPBR("Default");
        rs.RegisterAndPrewarmMaterial(DefaultMaterialGuid(), doc);
    }

    if (!rs.Materials().Registry().Find(ReflectionProbeTestMaterialGuid()))
    {
        MaterialDocument doc = MaterialDocument::CreateDefaultPBR("Reflection Probe Test");
        doc.properties["baseColor"] = std::vector<float>{0.82f, 0.9f, 1.0f, 1.0f};
        doc.properties["metallic"] = 1.0f;
        doc.properties["roughness"] = 0.04f;
        rs.RegisterAndPrewarmMaterial(ReflectionProbeTestMaterialGuid(), doc);
    }
}

namespace
{
Vector3 VertexPosPG(const Vertex& v)
{
    return Vector3{v.Position[0], v.Position[1], v.Position[2]};
}

void AddOrientedTrianglePG(Mesh& mesh, uint32_t i0, uint32_t i1, uint32_t i2, const Vector3& refNormal)
{
    const Vector3 p0 = VertexPosPG(mesh.Vertices[i0]);
    const Vector3 p1 = VertexPosPG(mesh.Vertices[i1]);
    const Vector3 p2 = VertexPosPG(mesh.Vertices[i2]);
    if (Vector3::Dot(Vector3::Cross(p1 - p0, p2 - p0), refNormal) < 0.0f)
        std::swap(i1, i2);
    mesh.Indices.push_back(i0);
    mesh.Indices.push_back(i1);
    mesh.Indices.push_back(i2);
}

void SubdividePolyhedron(Mesh& mesh, float radius, uint32_t detail)
{
    for (uint32_t d = 0; d < detail; ++d)
    {
        std::vector<uint32_t> nextIndices;
        nextIndices.reserve(mesh.Indices.size() * 4);
        for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
        {
            const uint32_t a = mesh.Indices[i];
            const uint32_t b = mesh.Indices[i + 1];
            const uint32_t c = mesh.Indices[i + 2];
            const Vector3 va = VertexPosPG(mesh.Vertices[a]);
            const Vector3 vb = VertexPosPG(mesh.Vertices[b]);
            const Vector3 vc = VertexPosPG(mesh.Vertices[c]);

            auto addMid = [&](const Vector3& p, const Vector3& q) -> uint32_t
            {
                const Vector3 n = ((p + q) * 0.5f).NormalizeOr(kUp);
                const float u = 0.5f + std::atan2(n.z, n.x) / (2.0f * kPi);
                const float v = 0.5f - std::asin(std::clamp(n.y, -1.0f, 1.0f)) / kPi;
                const uint32_t idx = static_cast<uint32_t>(mesh.Vertices.size());
                mesh.Vertices.push_back(MakeVertex(n * radius, n, {u, v}));
                return idx;
            };

            const uint32_t ab = addMid(va, vb);
            const uint32_t bc = addMid(vb, vc);
            const uint32_t ca = addMid(vc, va);
            nextIndices.insert(nextIndices.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
        }
        mesh.Indices = std::move(nextIndices);
    }
}
} // namespace

Mesh PrimitiveGenerator::GenerateRoundedBox(const Vector3& halfExtents, float radius, uint32_t segments)
{
    const float hx = std::max(halfExtents.x, 1.0e-4f);
    const float hy = std::max(halfExtents.y, 1.0e-4f);
    const float hz = std::max(halfExtents.z, 1.0e-4f);
    const float r = std::clamp(radius, 0.0f, std::min({hx, hy, hz}) * 0.99f);
    const uint32_t segs = std::max(segments, 1u);
    const uint32_t grid = segs * 2u + 1u;

    // Build a subdivided sphere-like cube and project corners onto inner box + radius sphere.
    Mesh mesh = GenerateSphere(1.0f, grid * 4u, grid * 2u);
    mesh.Name = "RoundedBox";
    const Vector3 inner{hx - r, hy - r, hz - r};
    for (Vertex& v : mesh.Vertices)
    {
        const Vector3 d{v.Position[0], v.Position[1], v.Position[2]};
        const Vector3 clamped{
            std::clamp(d.x * hx, -inner.x, inner.x),
            std::clamp(d.y * hy, -inner.y, inner.y),
            std::clamp(d.z * hz, -inner.z, inner.z)};
        const Vector3 target{d.x * hx, d.y * hy, d.z * hz};
        const Vector3 n = (target - clamped).NormalizeOr(d);
        const Vector3 p = clamped + n * r;
        v.Position[0] = std::clamp(p.x, -hx, hx);
        v.Position[1] = std::clamp(p.y, -hy, hy);
        v.Position[2] = std::clamp(p.z, -hz, hz);
        v.Normal[0] = n.x;
        v.Normal[1] = n.y;
        v.Normal[2] = n.z;
    }
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateCylinder(float radiusTop, float radiusBottom, float height,
                                            uint32_t radialSegments, uint32_t heightSegments, bool openEnded)
{
    Mesh mesh{};
    mesh.Name = "Cylinder";
    mesh.MaterialIndex = 0;

    const uint32_t rSegs = std::max(radialSegments, 3u);
    const uint32_t hSegs = std::max(heightSegments, 1u);
    const float halfH = height * 0.5f;
    const float slope = (radiusBottom - radiusTop) / std::max(height, 1.0e-5f);

    for (uint32_t y = 0; y <= hSegs; ++y)
    {
        const float v = static_cast<float>(y) / static_cast<float>(hSegs);
        const float radius = v * (radiusBottom - radiusTop) + radiusTop;
        const float py = (0.5f - v) * height;
        for (uint32_t x = 0; x <= rSegs; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(rSegs);
            const float theta = u * 2.0f * kPi;
            const Math::SinAndCos sc = Math::SinCos(theta);
            const Vector3 pos{radius * sc.Sin, py, radius * sc.Cos};
            const Vector3 n = Vector3{sc.Sin, slope, sc.Cos}.NormalizeOr(kUp);
            mesh.Vertices.push_back(MakeVertex(pos, n, {u, 1.0f - v}));
        }
    }

    const uint32_t stride = rSegs + 1u;
    for (uint32_t y = 0; y < hSegs; ++y)
    {
        for (uint32_t x = 0; x < rSegs; ++x)
        {
            const uint32_t a = y * stride + x;
            const uint32_t b = (y + 1u) * stride + x;
            const uint32_t c = (y + 1u) * stride + x + 1u;
            const uint32_t d = y * stride + x + 1u;
            const Vector3 refN = Vector3{
                mesh.Vertices[a].Normal[0] + mesh.Vertices[c].Normal[0],
                mesh.Vertices[a].Normal[1] + mesh.Vertices[c].Normal[1],
                mesh.Vertices[a].Normal[2] + mesh.Vertices[c].Normal[2]}.NormalizeOr(kUp);
            AddOrientedTrianglePG(mesh, a, b, d, refN);
            AddOrientedTrianglePG(mesh, b, c, d, refN);
        }
    }

    if (!openEnded)
    {
        auto emitCap = [&](bool top, float radius)
        {
            if (radius <= 1.0e-6f)
                return;
            const Vector3 capNormal = top ? kUp : Vector3{0.0f, -1.0f, 0.0f};
            const float py = top ? halfH : -halfH;
            const uint32_t centerIdx = static_cast<uint32_t>(mesh.Vertices.size());
            mesh.Vertices.push_back(MakeVertex({0.0f, py, 0.0f}, capNormal, {0.5f, 0.5f}));
            const uint32_t ringStart = static_cast<uint32_t>(mesh.Vertices.size());
            for (uint32_t x = 0; x <= rSegs; ++x)
            {
                const float theta = 2.0f * kPi * static_cast<float>(x) / static_cast<float>(rSegs);
                const Math::SinAndCos sc = Math::SinCos(theta);
                mesh.Vertices.push_back(MakeVertex(
                    {radius * sc.Sin, py, radius * sc.Cos},
                    capNormal,
                    {sc.Sin * 0.5f + 0.5f, sc.Cos * 0.5f + 0.5f}));
            }
            for (uint32_t x = 0; x < rSegs; ++x)
                AddOrientedTrianglePG(mesh, centerIdx, ringStart + x, ringStart + x + 1u, capNormal);
        };
        emitCap(true, radiusTop);
        emitCap(false, radiusBottom);
    }

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateCone(float radius, float height,
                                        uint32_t radialSegments, uint32_t heightSegments, bool openEnded)
{
    Mesh mesh = GenerateCylinder(0.0f, radius, height, radialSegments, heightSegments, openEnded);
    mesh.Name = "Cone";
    return mesh;
}

Mesh PrimitiveGenerator::GenerateTorus(float radius, float tube, uint32_t radialSegments, uint32_t tubularSegments)
{
    Mesh mesh{};
    mesh.Name = "Torus";
    mesh.MaterialIndex = 0;

    const uint32_t rSegs = std::max(radialSegments, 3u);
    const uint32_t tSegs = std::max(tubularSegments, 3u);

    for (uint32_t j = 0; j <= rSegs; ++j)
    {
        const float v = static_cast<float>(j) / static_cast<float>(rSegs) * 2.0f * kPi;
        const Math::SinAndCos vsc = Math::SinCos(v);
        for (uint32_t i = 0; i <= tSegs; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(tSegs) * 2.0f * kPi;
            const Math::SinAndCos usc = Math::SinCos(u);
            const float ringR = radius + tube * vsc.Cos;
            const Vector3 pos{ringR * usc.Cos, tube * vsc.Sin, ringR * usc.Sin};
            const Vector3 center{radius * usc.Cos, 0.0f, radius * usc.Sin};
            const Vector3 n = (pos - center).NormalizeOr(kUp);
            mesh.Vertices.push_back(MakeVertex(pos, n, {static_cast<float>(i) / tSegs, static_cast<float>(j) / rSegs}));
        }
    }

    const uint32_t stride = tSegs + 1u;
    for (uint32_t j = 0; j < rSegs; ++j)
    {
        for (uint32_t i = 0; i < tSegs; ++i)
        {
            const uint32_t a = j * stride + i;
            const uint32_t b = (j + 1u) * stride + i;
            const uint32_t c = (j + 1u) * stride + i + 1u;
            const uint32_t d = j * stride + i + 1u;
            const Vector3 refN{
                mesh.Vertices[a].Normal[0], mesh.Vertices[a].Normal[1], mesh.Vertices[a].Normal[2]};
            AddOrientedTrianglePG(mesh, a, b, d, refN);
            AddOrientedTrianglePG(mesh, b, c, d, refN);
        }
    }
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateTorusKnot(float radius, float tube,
                                            uint32_t tubularSegments, uint32_t radialSegments,
                                            uint32_t p, uint32_t q)
{
    Mesh mesh{};
    mesh.Name = "TorusKnot";
    mesh.MaterialIndex = 0;

    const uint32_t tSegs = std::max(tubularSegments, 8u);
    const uint32_t rSegs = std::max(radialSegments, 3u);

    auto curvePoint = [&](float u) -> Vector3
    {
        const float cu = std::cos(u);
        const float su = std::sin(u);
        const float quOverP = static_cast<float>(q) / static_cast<float>(std::max(p, 1u)) * u;
        const float cs = std::cos(quOverP);
        return Vector3{
            radius * (2.0f + cs) * 0.5f * cu,
            radius * std::sin(quOverP) * 0.5f,
            radius * (2.0f + cs) * 0.5f * su};
    };

    for (uint32_t i = 0; i <= tSegs; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(tSegs) * static_cast<float>(std::max(p, 1u)) * 2.0f * kPi;
        const Vector3 p0 = curvePoint(u);
        const Vector3 p1 = curvePoint(u + 0.01f);
        const Vector3 T = (p1 - p0).NormalizeOr({1.0f, 0.0f, 0.0f});
        const Vector3 N = (p1 + p0).NormalizeOr(kUp);
        const Vector3 B = Vector3::Cross(T, N).NormalizeOr({0.0f, 0.0f, 1.0f});
        const Vector3 orthoN = Vector3::Cross(B, T).NormalizeOr(kUp);

        for (uint32_t j = 0; j <= rSegs; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(rSegs) * 2.0f * kPi;
            const Math::SinAndCos vsc = Math::SinCos(v);
            const Vector3 normal = (orthoN * (-vsc.Cos) + B * vsc.Sin).NormalizeOr(kUp);
            const Vector3 pos = p0 + normal * tube;
            mesh.Vertices.push_back(MakeVertex(pos, normal, {static_cast<float>(i) / tSegs, static_cast<float>(j) / rSegs}));
        }
    }

    const uint32_t stride = rSegs + 1u;
    for (uint32_t i = 0; i < tSegs; ++i)
    {
        for (uint32_t j = 0; j < rSegs; ++j)
        {
            const uint32_t a = i * stride + j;
            const uint32_t b = (i + 1u) * stride + j;
            const uint32_t c = (i + 1u) * stride + j + 1u;
            const uint32_t d = i * stride + j + 1u;
            const Vector3 refN{
                mesh.Vertices[a].Normal[0], mesh.Vertices[a].Normal[1], mesh.Vertices[a].Normal[2]};
            AddOrientedTrianglePG(mesh, a, b, d, refN);
            AddOrientedTrianglePG(mesh, b, c, d, refN);
        }
    }
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateRing(float innerRadius, float outerRadius, uint32_t thetaSegments)
{
    Mesh mesh{};
    mesh.Name = "Ring";
    mesh.MaterialIndex = 0;

    const uint32_t segs = std::max(thetaSegments, 3u);
    const float rIn = std::max(0.0f, std::min(innerRadius, outerRadius));
    const float rOut = std::max(rIn + 1.0e-4f, outerRadius);

    for (uint32_t i = 0; i <= segs; ++i)
    {
        const float theta = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(segs);
        const Math::SinAndCos sc = Math::SinCos(theta);
        mesh.Vertices.push_back(MakeVertex({rIn * sc.Cos, 0.0f, rIn * sc.Sin}, kUp,
                                           {0.5f + 0.5f * (rIn / rOut) * sc.Cos, 0.5f + 0.5f * (rIn / rOut) * sc.Sin}));
        mesh.Vertices.push_back(MakeVertex({rOut * sc.Cos, 0.0f, rOut * sc.Sin}, kUp,
                                           {0.5f + 0.5f * sc.Cos, 0.5f + 0.5f * sc.Sin}));
    }
    for (uint32_t i = 0; i < segs; ++i)
    {
        const uint32_t a = i * 2u;
        const uint32_t b = a + 1u;
        const uint32_t c = a + 2u;
        const uint32_t d = a + 3u;
        AddOrientedTrianglePG(mesh, a, b, d, kUp);
        AddOrientedTrianglePG(mesh, a, d, c, kUp);
    }
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateCircle(float radius, uint32_t segments)
{
    Mesh mesh{};
    mesh.Name = "Circle";
    mesh.MaterialIndex = 0;

    const uint32_t segs = std::max(segments, 3u);
    mesh.Vertices.push_back(MakeVertex({0.0f, 0.0f, 0.0f}, kUp, {0.5f, 0.5f}));
    for (uint32_t i = 0; i <= segs; ++i)
    {
        const float theta = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(segs);
        const Math::SinAndCos sc = Math::SinCos(theta);
        mesh.Vertices.push_back(MakeVertex({radius * sc.Cos, 0.0f, radius * sc.Sin}, kUp,
                                           {0.5f + 0.5f * sc.Cos, 0.5f + 0.5f * sc.Sin}));
    }
    for (uint32_t i = 0; i < segs; ++i)
        AddOrientedTrianglePG(mesh, 0u, i + 1u, i + 2u, kUp);
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateIcosahedron(float radius, uint32_t detail)
{
    Mesh mesh{};
    mesh.Name = "Icosahedron";
    mesh.MaterialIndex = 0;

    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    const Vector3 raw[12] = {
        {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0},
        {0, -1, t}, {0, 1, t}, {0, -1, -t}, {0, 1, -t},
        {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (const Vector3& p : raw)
    {
        const Vector3 n = p.Normalize();
        const float u = 0.5f + std::atan2(n.z, n.x) / (2.0f * kPi);
        const float v = 0.5f - std::asin(std::clamp(n.y, -1.0f, 1.0f)) / kPi;
        mesh.Vertices.push_back(MakeVertex(n * radius, n, {u, v}));
    }
    const uint32_t tris[20][3] = {
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
        {1, 5, 9},  {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4},  {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
        {4, 9, 5},  {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
    for (const auto& f : tris)
    {
        const Vector3 refN = (VertexPosPG(mesh.Vertices[f[0]]) + VertexPosPG(mesh.Vertices[f[1]]) +
                              VertexPosPG(mesh.Vertices[f[2]]))
                                 .NormalizeOr(kUp);
        AddOrientedTrianglePG(mesh, f[0], f[1], f[2], refN);
    }
    SubdividePolyhedron(mesh, radius, detail);
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateOctahedron(float radius, uint32_t detail)
{
    Mesh mesh{};
    mesh.Name = "Octahedron";
    mesh.MaterialIndex = 0;

    const Vector3 dirs[6] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const Vector3& n : dirs)
    {
        const float u = 0.5f + std::atan2(n.z, n.x) / (2.0f * kPi);
        const float v = 0.5f - std::asin(std::clamp(n.y, -1.0f, 1.0f)) / kPi;
        mesh.Vertices.push_back(MakeVertex(n * radius, n, {u, v}));
    }
    const uint32_t tris[8][3] = {
        {0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0},
        {0, 4, 3}, {4, 1, 3}, {1, 5, 3}, {5, 0, 3}};
    for (const auto& f : tris)
    {
        const Vector3 refN = (VertexPosPG(mesh.Vertices[f[0]]) + VertexPosPG(mesh.Vertices[f[1]]) +
                              VertexPosPG(mesh.Vertices[f[2]]))
                                 .NormalizeOr(kUp);
        AddOrientedTrianglePG(mesh, f[0], f[1], f[2], refN);
    }
    SubdividePolyhedron(mesh, radius, detail);
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateLathe(std::span<const Vector2> profile, uint32_t segments)
{
    Mesh mesh{};
    mesh.Name = "Lathe";
    mesh.MaterialIndex = 0;
    if (profile.size() < 2)
        return mesh;

    const uint32_t segs = std::max(segments, 3u);
    const size_t pCount = profile.size();

    for (uint32_t i = 0; i <= segs; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(segs);
        const float phi = u * 2.0f * kPi;
        const Math::SinAndCos sc = Math::SinCos(phi);
        for (size_t j = 0; j < pCount; ++j)
        {
            const float r = std::max(0.0f, profile[j].x);
            const float y = profile[j].y;
            const Vector3 pos{r * sc.Sin, y, r * sc.Cos};
            mesh.Vertices.push_back(MakeVertex(pos, kUp, {u, static_cast<float>(j) / static_cast<float>(pCount - 1)}));
        }
    }

    for (uint32_t i = 0; i < segs; ++i)
    {
        for (size_t j = 0; j + 1 < pCount; ++j)
        {
            const uint32_t a = i * static_cast<uint32_t>(pCount) + static_cast<uint32_t>(j);
            const uint32_t b = (i + 1u) * static_cast<uint32_t>(pCount) + static_cast<uint32_t>(j);
            const uint32_t c = b + 1u;
            const uint32_t d = a + 1u;
            const Vector3 avgPos = (VertexPosPG(mesh.Vertices[a]) + VertexPosPG(mesh.Vertices[c])) * 0.5f;
            const Vector3 radialRef{avgPos.x, 0.0f, avgPos.z};
            AddOrientedTrianglePG(mesh, a, b, d, radialRef.LengthSquared() > 1e-6f ? radialRef : kUp);
            AddOrientedTrianglePG(mesh, b, c, d, radialRef.LengthSquared() > 1e-6f ? radialRef : kUp);
        }
    }
    MeshGeometryUtils::RecomputeNormals(mesh);
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateTube(std::span<const Vector3> pathPoints, float radius,
                                      uint32_t radialSegments, bool closed)
{
    Mesh mesh{};
    mesh.Name = "Tube";
    mesh.MaterialIndex = 0;
    if (pathPoints.size() < 2)
        return mesh;

    const uint32_t rSegs = std::max(radialSegments, 3u);
    const size_t nPts = pathPoints.size();

    Vector3 prevT = (pathPoints[1] - pathPoints[0]).NormalizeOr({0.0f, 0.0f, 1.0f});
    Vector3 refUp = std::abs(Vector3::Dot(prevT, kUp)) < 0.99f ? kUp : Vector3{1.0f, 0.0f, 0.0f};
    Vector3 normal = Vector3::Cross(refUp, prevT).NormalizeOr({1.0f, 0.0f, 0.0f});

    for (size_t i = 0; i < nPts; ++i)
    {
        Vector3 tangent;
        if (closed)
            tangent = (pathPoints[(i + 1) % nPts] - pathPoints[(i + nPts - 1) % nPts]).NormalizeOr(prevT);
        else if (i == 0)
            tangent = (pathPoints[1] - pathPoints[0]).NormalizeOr(prevT);
        else if (i + 1 == nPts)
            tangent = (pathPoints[nPts - 1] - pathPoints[nPts - 2]).NormalizeOr(prevT);
        else
            tangent = (pathPoints[i + 1] - pathPoints[i - 1]).NormalizeOr(prevT);

        // Parallel transport normal frame.
        const Vector3 axis = Vector3::Cross(prevT, tangent);
        if (axis.LengthSquared() > 1.0e-8f)
        {
            const float angle = std::acos(std::clamp(Vector3::Dot(prevT, tangent), -1.0f, 1.0f));
            normal = Mathematics::Quaternion::FromAxisAngle(axis.Normalize(), angle).Rotate(normal);
        }
        const Vector3 binormal = Vector3::Cross(tangent, normal).NormalizeOr({0.0f, 0.0f, 1.0f});
        normal = Vector3::Cross(binormal, tangent).NormalizeOr(normal);
        prevT = tangent;

        const float u = static_cast<float>(i) / static_cast<float>(nPts - 1);
        for (uint32_t j = 0; j <= rSegs; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(rSegs);
            const float theta = v * 2.0f * kPi;
            const Math::SinAndCos sc = Math::SinCos(theta);
            const Vector3 radial = (normal * sc.Cos + binormal * sc.Sin).NormalizeOr(normal);
            mesh.Vertices.push_back(MakeVertex(pathPoints[i] + radial * radius, radial, {u, v}));
        }
    }

    const uint32_t stride = rSegs + 1u;
    const size_t ringCount = closed ? nPts : (nPts - 1);
    for (size_t i = 0; i < ringCount; ++i)
    {
        const size_t nextRing = (i + 1) % nPts;
        for (uint32_t j = 0; j < rSegs; ++j)
        {
            const uint32_t a = static_cast<uint32_t>(i) * stride + j;
            const uint32_t b = static_cast<uint32_t>(nextRing) * stride + j;
            const uint32_t c = b + 1u;
            const uint32_t d = a + 1u;
            const Vector3 refN{
                mesh.Vertices[a].Normal[0], mesh.Vertices[a].Normal[1], mesh.Vertices[a].Normal[2]};
            AddOrientedTrianglePG(mesh, a, b, d, refN);
            AddOrientedTrianglePG(mesh, b, c, d, refN);
        }
    }
    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateShapeMesh(std::span<const Vector2> outerRing,
                                           std::span<const std::vector<Vector2>> holes)
{
    Mesh mesh{};
    mesh.Name = "Shape";
    mesh.MaterialIndex = 0;
    const std::vector<uint32_t> tris = MeshGeometryUtils::TriangulatePolygon2D(outerRing, holes);
    if (tris.empty())
        return mesh;

    for (const Vector2& p : outerRing)
        mesh.Vertices.push_back(MakeVertex({p.x, p.y, 0.0f}, {0.0f, 0.0f, -1.0f}, {p.x, p.y}));
    for (const auto& hole : holes)
    {
        for (const Vector2& p : hole)
            mesh.Vertices.push_back(MakeVertex({p.x, p.y, 0.0f}, {0.0f, 0.0f, -1.0f}, {p.x, p.y}));
    }
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
        AddOrientedTrianglePG(mesh, tris[i], tris[i + 1], tris[i + 2], {0.0f, 0.0f, -1.0f});

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

Mesh PrimitiveGenerator::GenerateExtrudedMesh(std::span<const Vector2> outerRing, float depth,
                                              std::span<const std::vector<Vector2>> holes,
                                              float bevelSize, uint32_t bevelSegments)
{
    Mesh mesh{};
    mesh.Name = "Extruded";
    mesh.MaterialIndex = 0;
    const std::vector<uint32_t> tris = MeshGeometryUtils::TriangulatePolygon2D(outerRing, holes);
    if (tris.empty())
        return mesh;

    std::vector<Vector2> allPts(outerRing.begin(), outerRing.end());
    for (const auto& hole : holes)
        allPts.insert(allPts.end(), hole.begin(), hole.end());

    const float halfZ = std::max(depth, 1.0e-4f) * 0.5f;
    const float bevel = std::max(0.0f, bevelSize);
    (void)bevelSegments;
    const float zFront = -halfZ - bevel;
    const float zBack = halfZ + bevel;

    // Front cap (-Z)
    const uint32_t frontBase = static_cast<uint32_t>(mesh.Vertices.size());
    for (const Vector2& p : allPts)
        mesh.Vertices.push_back(MakeVertex({p.x, p.y, zFront}, {0.0f, 0.0f, -1.0f}, {p.x, p.y}));
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
        AddOrientedTrianglePG(mesh, frontBase + tris[i], frontBase + tris[i + 1], frontBase + tris[i + 2], {0.0f, 0.0f, -1.0f});

    // Back cap (+Z)
    const uint32_t backBase = static_cast<uint32_t>(mesh.Vertices.size());
    for (const Vector2& p : allPts)
        mesh.Vertices.push_back(MakeVertex({p.x, p.y, zBack}, {0.0f, 0.0f, 1.0f}, {p.x, p.y}));
    for (size_t i = 0; i + 2 < tris.size(); i += 3)
        AddOrientedTrianglePG(mesh, backBase + tris[i], backBase + tris[i + 1], backBase + tris[i + 2], {0.0f, 0.0f, 1.0f});

    // Side walls for outer ring + each hole ring.
    auto emitWalls = [&](std::span<const Vector2> ring, bool isHole)
    {
        if (ring.size() < 2)
            return;
        double area = 0.0;
        for (size_t i = 0; i < ring.size(); ++i)
        {
            const Vector2& a = ring[i];
            const Vector2& b = ring[(i + 1) % ring.size()];
            area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
        }
        const float ccwSign = (area >= 0.0) ? 1.0f : -1.0f;
        const float holeSign = isHole ? -1.0f : 1.0f;

        for (size_t i = 0; i < ring.size(); ++i)
        {
            const Vector2& a = ring[i];
            const Vector2& b = ring[(i + 1) % ring.size()];
            const Vector2 edge{b.x - a.x, b.y - a.y};
            // For CCW outer ring in XY, outward normal is (edge.y, -edge.x).
            const Vector3 wallNormal = Vector3{edge.y * ccwSign * holeSign, -edge.x * ccwSign * holeSign, 0.0f}.NormalizeOr({1.0f, 0.0f, 0.0f});
            const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
            mesh.Vertices.push_back(MakeVertex({a.x, a.y, zFront}, wallNormal, {0.0f, 0.0f}));
            mesh.Vertices.push_back(MakeVertex({b.x, b.y, zFront}, wallNormal, {1.0f, 0.0f}));
            mesh.Vertices.push_back(MakeVertex({b.x, b.y, zBack}, wallNormal, {1.0f, 1.0f}));
            mesh.Vertices.push_back(MakeVertex({a.x, a.y, zBack}, wallNormal, {0.0f, 1.0f}));
            AddOrientedTrianglePG(mesh, base, base + 1u, base + 2u, wallNormal);
            AddOrientedTrianglePG(mesh, base, base + 2u, base + 3u, wallNormal);
        }
    };

    emitWalls(outerRing, false);
    for (const auto& hole : holes)
        emitWalls(hole, true);

    FinalizePrimitiveMesh(mesh);
    return mesh;
}

} // namespace Engine::Renderer
} // namespace GameEngine
