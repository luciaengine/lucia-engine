// Ported from jeantimex/Intertidal web/src/render/rock.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalRockVolume.h"

#include <array>
#include <cmath>
#include <cstring>

namespace GameEngine::Intertidal
{

#if defined(GE_INTERTIDAL_HAS_WGPU)
namespace
{

constexpr std::array<float, 3> kRockOrigin{-0.92f, -0.3f, 0.0f};
constexpr std::array<float, 3> kRockSize{3.84f, 3.6f, 0.96f};
constexpr std::uint32_t kSlabSlices = 8u;
constexpr std::array<std::int32_t, 6> kJumps{16, 8, 4, 2, 1, 1};
constexpr float kShapeShare = 0.8f;

const char* kSceneSdfBakeWgsl = R"wgsl(
struct Slab {
  origin: vec3f,
  voxel: f32,
  size: vec3u,
  firstSlice: u32,
}

struct SceneCfg {
  obstacleCount: u32,
  hasTerrain: u32,
  seabedZ: f32,
  obstaclePadding: f32,
  domainMax: vec3f,
  meshCount: u32,
}

struct SceneObstacle {
  centerShape: vec4f,
  halfExtentsRadius: vec4f,
  axisX: vec4f,
  axisY: vec4f,
  axisZ: vec4f,
}

struct SceneMeshRange {
  aabbMinStart: vec4f,
  aabbMaxCount: vec4f,
}

struct SceneTriangle {
  v0: vec4f,
  v1: vec4f,
  v2: vec4f,
}

@group(0) @binding(0) var<uniform> slab: Slab;
@group(0) @binding(1) var<uniform> sceneCfg: SceneCfg;
@group(0) @binding(2) var<storage, read> obstacles: array<SceneObstacle>;
@group(0) @binding(3) var<storage, read> terrainHeights: array<f32>;
@group(0) @binding(4) var<storage, read_write> packed: array<u32>;
@group(0) @binding(5) var<storage, read> meshRanges: array<SceneMeshRange>;
@group(0) @binding(6) var<storage, read> triangles: array<SceneTriangle>;

fn sample_terrain(xy: vec2f) -> f32 {
  let uv = clamp(xy / max(sceneCfg.domainMax.xy, vec2f(1e-4)), vec2f(0.0), vec2f(1.0));
  let gridPos = uv * 63.0;
  let i0 = vec2u(floor(gridPos));
  let i1 = min(i0 + vec2u(1u, 1u), vec2u(63u, 63u));
  let f = fract(gridPos);
  let h00 = terrainHeights[i0.y * 64u + i0.x];
  let h10 = terrainHeights[i0.y * 64u + i1.x];
  let h01 = terrainHeights[i1.y * 64u + i0.x];
  let h11 = terrainHeights[i1.y * 64u + i1.x];
  return mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y);
}

fn obstacle_sdf(p: vec3f, ob: SceneObstacle) -> f32 {
  let rel = p - ob.centerShape.xyz;
  let q = vec3f(dot(rel, ob.axisX.xyz), dot(rel, ob.axisY.xyz), dot(rel, ob.axisZ.xyz));
  let he = max(ob.halfExtentsRadius.xyz, vec3f(0.01));
  let shape = i32(round(ob.centerShape.w));
  if (shape == 1) {
    let k0 = length(q / he);
    if (k0 < 1e-4) {
      return -min(he.x, min(he.y, he.z));
    }
    let k1 = length(q / (he * he));
    return k0 * (k0 - 1.0) / max(k1, 1e-5);
  }
  if (shape == 2) {
    let r = max(he.x, he.y);
    let d2 = vec2f(length(q.xy) - r, abs(q.z) - he.z);
    return min(max(d2.x, d2.y), 0.0) + length(max(d2, vec2f(0.0)));
  }
  if (shape == 3) {
    let r = max(he.x, he.y);
    let halfCyl = max(he.z - r, 0.0);
    let qz = clamp(q.z, -halfCyl, halfCyl);
    return length(vec3f(q.x, q.y, q.z - qz)) - r;
  }
  let r = min(ob.halfExtentsRadius.w, min(he.x, min(he.y, he.z)) * 0.5);
  let b = abs(q) - max(he - vec3f(r), vec3f(0.001));
  return length(max(b, vec3f(0.0))) + min(max(b.x, max(b.y, b.z)), 0.0) - r;
}

fn aabb_dist(p: vec3f, bmin: vec3f, bmax: vec3f) -> f32 {
  let d = max(max(bmin - p, p - bmax), vec3f(0.0));
  return length(d);
}

fn dot2(v: vec3f) -> f32 {
  return dot(v, v);
}

fn ud_triangle_sq(p: vec3f, a: vec3f, b: vec3f, c: vec3f) -> f32 {
  let ba = b - a;
  let pa = p - a;
  let cb = c - b;
  let pb = p - b;
  let ac = a - c;
  let pc = p - c;
  let nor = cross(ba, ac);

  let s0 = sign(dot(cross(ba, nor), pa)) + sign(dot(cross(cb, nor), pb)) + sign(dot(cross(ac, nor), pc));
  if (s0 < 2.0) {
    let d0 = dot2(ba * clamp(dot(ba, pa) / max(dot2(ba), 1e-10), 0.0, 1.0) - pa);
    let d1 = dot2(cb * clamp(dot(cb, pb) / max(dot2(cb), 1e-10), 0.0, 1.0) - pb);
    let d2 = dot2(ac * clamp(dot(ac, pc) / max(dot2(ac), 1e-10), 0.0, 1.0) - pc);
    return min(min(d0, d1), d2);
  }
  let nd = dot(nor, pa);
  return (nd * nd) / max(dot2(nor), 1e-10);
}

fn ray_hits_tri_z(p: vec3f, a: vec3f, b: vec3f, c: vec3f) -> bool {
  let e1 = b.xy - a.xy;
  let e2 = c.xy - a.xy;
  let det = e1.x * e2.y - e1.y * e2.x;
  if (abs(det) < 1e-9) {
    return false;
  }
  let rel = p.xy - a.xy;
  let invDet = 1.0 / det;
  let u = (rel.x * e2.y - rel.y * e2.x) * invDet;
  if (u < 0.0 || u > 1.0) {
    return false;
  }
  let v = (e1.x * rel.y - e1.y * rel.x) * invDet;
  if (v < 0.0 || u + v > 1.0) {
    return false;
  }
  let zHit = a.z + (b.z - a.z) * u + (c.z - a.z) * v;
  return zHit > p.z;
}

fn eval_scene_sdf(p: vec3f) -> f32 {
  var d = p.z - sceneCfg.seabedZ;
  if (sceneCfg.hasTerrain != 0u) {
    let terrainH = sample_terrain(p.xy);
    d = min(d, p.z - terrainH);
  }
  const OBSTACLE_CONTACT_INSET = 0.008;
  for (var i = 0u; i < sceneCfg.obstacleCount; i = i + 1u) {
    d = min(d, obstacle_sdf(p, obstacles[i]) + OBSTACLE_CONTACT_INSET - sceneCfg.obstaclePadding);
  }
  for (var m = 0u; m < sceneCfg.meshCount; m = m + 1u) {
    let mr = meshRanges[m];
    let boxD = aabb_dist(p, mr.aabbMinStart.xyz, mr.aabbMaxCount.xyz) - sceneCfg.obstaclePadding;
    if (boxD >= d) {
      continue;
    }
    let start = u32(round(mr.aabbMinStart.w));
    let count = u32(round(mr.aabbMaxCount.w));
    var minDistSq = 1.0e8;
    var crossings = 0u;
    for (var t = 0u; t < count; t = t + 1u) {
      let tri = triangles[start + t];
      minDistSq = min(minDistSq, ud_triangle_sq(p, tri.v0.xyz, tri.v1.xyz, tri.v2.xyz));
      if (boxD <= 0.0 && ray_hits_tri_z(p, tri.v0.xyz, tri.v1.xyz, tri.v2.xyz)) {
        crossings = crossings + 1u;
      }
    }
    var md = sqrt(minDistSq);
    if ((crossings & 1u) != 0u) {
      md = -md;
    }
    d = min(d, md + OBSTACLE_CONTACT_INSET - sceneCfg.obstaclePadding);
  }
  return d;
}

@compute @workgroup_size(8, 8, 1)
fn main(@builtin(global_invocation_id) gid: vec3u) {
  let x0 = gid.x * 2u;
  if (x0 >= slab.size.x || gid.y >= slab.size.y || gid.z >= 8u) {
    return;
  }
  let zIdx = gid.z + slab.firstSlice;
  if (zIdx >= slab.size.z) {
    return;
  }
  let p0 = slab.origin + (vec3f(f32(x0), f32(gid.y), f32(zIdx)) + 0.5) * slab.voxel;
  let p1 = slab.origin + (vec3f(f32(min(x0 + 1u, slab.size.x - 1u)), f32(gid.y), f32(zIdx)) + 0.5) * slab.voxel;
  let d0 = eval_scene_sdf(p0);
  let d1 = eval_scene_sdf(p1);
  let outIndex = (gid.z * slab.size.y + gid.y) * slab.size.x + x0;
  packed[outIndex / 2u] = pack2x16float(vec2f(d0, d1));
}
)wgsl";

} // namespace

IntertidalRockVolume::IntertidalRockVolume(IntertidalGpu& gpu)
    : m_Gpu(gpu)
{
}

IntertidalRockVolume::~IntertidalRockVolume()
{
    Destroy();
}

bool IntertidalRockVolume::Compile(std::string* outError)
{
    if (m_Compiled)
        return true;

    const std::vector<std::string_view> shape{"common", "terrain", "slab", "bake"};
    const std::vector<std::string_view> clearance{"slab", "clearance"};

    m_SeedKernel = m_Gpu.CompileCompute(clearance, "seed", {}, outError);
    m_FieldKernel = m_Gpu.CompileCompute(shape, "rock", {}, outError);
    m_SettleKernel = m_Gpu.CompileCompute(shape, "settle", {}, outError);
    m_SpreadKernel = m_Gpu.CompileCompute(clearance, "spread", {}, outError);
    m_LimitKernel = m_Gpu.CompileCompute(clearance, "limit", {}, outError);
    m_SceneSdfKernel = m_Gpu.CompileComputeFromSource("scene_sdf_bake", kSceneSdfBakeWgsl, "main", {}, outError);

    m_Compiled = m_SeedKernel && m_FieldKernel && m_SettleKernel && m_SpreadKernel &&
                 m_LimitKernel && m_SceneSdfKernel;
    return m_Compiled;
}

bool IntertidalRockVolume::Bake(float voxel, const std::function<void(float)>& progress,
                                std::string* outError)
{
    if (m_Texture.Handle && !m_SceneBaked && std::abs(voxel - m_Voxel) < 1e-6f)
        return true;
    if (!m_Compiled && !Compile(outError))
        return false;

    const auto width = static_cast<std::uint32_t>(std::lround(kRockSize[0] / voxel));
    const auto height = static_cast<std::uint32_t>(std::lround(kRockSize[1] / voxel));
    const auto depth = static_cast<std::uint32_t>(std::lround(kRockSize[2] / voxel));
    const std::uint64_t sliceCells = static_cast<std::uint64_t>(width) * height;
    const std::array<std::uint32_t, 3> halfSize{width / 2u, height / 2u, depth / 2u};

    GpuBuffer slab = m_Gpu.CreateUniformBuffer("slab", 32u);
    GpuBuffer packed = m_Gpu.CreateStorageBuffer("slabPacked", sliceCells * kSlabSlices * 2u);
    GpuBuffer raw = m_Gpu.CreateStorageBuffer("raw", sliceCells * kSlabSlices * 4u);
    GpuBuffer below = m_Gpu.CreateStorageBuffer("below", sliceCells * 4u);
    GpuBuffer clearances[2]{
        m_Gpu.CreateStorageBuffer("clearance0", (sliceCells * depth) / 2u),
        m_Gpu.CreateStorageBuffer("clearance1", (sliceCells * depth) / 2u),
    };

    GpuTexture texture = m_Gpu.CreateTexture3D(
        "rock", width, height, depth, WGPUTextureFormat_R16Float,
        WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc);
    if (!texture.Handle)
    {
        if (outError)
            *outError = "Failed to allocate 3D rock SDF texture.";
        return false;
    }

    std::array<std::uint8_t, 32> slabBytes{};
    const float slabFloats[4]{kRockOrigin[0], kRockOrigin[1], kRockOrigin[2], voxel};
    std::memcpy(slabBytes.data(), slabFloats, sizeof(slabFloats));
    std::uint32_t slabInts[4]{width, height, depth, 0u};
    std::memcpy(slabBytes.data() + 16u, slabInts, sizeof(slabInts));

    auto sweep = [&](float from, const std::function<void(WGPUComputePassEncoder)>& work) {
        for (std::uint32_t z = 0u; z < depth; z += kSlabSlices)
        {
            std::memcpy(slabBytes.data() + 28u, &z, sizeof(z));
            m_Gpu.WriteBuffer(slab, 0u, slabBytes.data(), slabBytes.size());

            WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("RockBakeSlab");
            WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
            WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);
            work(pass);
            wgpuComputePassEncoderEnd(pass);
            wgpuComputePassEncoderRelease(pass);

            WGPUTexelCopyBufferInfo src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
            src.buffer = packed.Handle;
            src.layout.bytesPerRow = width * 2u;
            src.layout.rowsPerImage = height;

            WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            dst.texture = texture.Handle;
            dst.origin = {0u, 0u, z};

            WGPUExtent3D copySize{width, height, std::min(kSlabSlices, depth - z)};
            wgpuCommandEncoderCopyBufferToTexture(enc, &src, &dst, &copySize);
            m_Gpu.Submit(enc);

            if ((z % 32u) == 0u)
            {
                m_Gpu.Poll(true);
                if (progress)
                {
                    const float span = (from > 0.0f) ? ((1.0f - kShapeShare) * 0.5f) : kShapeShare;
                    progress(from + (static_cast<float>(z) / static_cast<float>(depth)) * span);
                }
            }
        }
    };

    // Stage 1: evaluate terrain SDF and propagate vertical support upwards.
    sweep(0.0f, [&](WGPUComputePassEncoder pass) {
        GpuResourceMap bindings{
            {"slab", GpuResourceBinding::FromBuffer(slab)},
            {"raw", GpuResourceBinding::FromBuffer(raw)},
            {"below", GpuResourceBinding::FromBuffer(below)},
            {"packed", GpuResourceBinding::FromBuffer(packed)},
        };
        m_Gpu.Run(pass, *m_FieldKernel, bindings, {width, height, kSlabSlices});
        m_Gpu.Run(pass, *m_SettleKernel, bindings, {width / 2u, height, 1u});
    });

    // Stages 2 and 3: jump-flood clearance outside (+1) and inside (-1).
    auto makeFloodBindings = [&](std::size_t i, const GpuBuffer& task) -> GpuResourceMap {
        return GpuResourceMap{
            {"slab", GpuResourceBinding::FromBuffer(slab)},
            {"rockTexture", GpuResourceBinding::FromTexture(texture)},
            {"packed", GpuResourceBinding::FromBuffer(packed)},
            {"src", GpuResourceBinding::FromBuffer(clearances[i % 2u])},
            {"dst", GpuResourceBinding::FromBuffer(clearances[(i + 1u) % 2u])},
            {"task", GpuResourceBinding::FromBuffer(task)},
        };
    };

    std::vector<GpuBuffer> taskBuffers;
    auto makeTask = [&](float side, std::int32_t stride) -> GpuBuffer {
        GpuBuffer task = m_Gpu.CreateUniformBuffer("rockTask", 16u);
        std::array<std::uint8_t, 16> bytes{};
        std::memcpy(bytes.data(), &side, sizeof(side));
        std::memcpy(bytes.data() + 4u, &stride, sizeof(stride));
        m_Gpu.WriteBuffer(task, 0u, bytes.data(), bytes.size());
        taskBuffers.push_back(task);
        return task;
    };

    struct SideSpec
    {
        float Side;
        float FromProgress;
    };
    const std::array<SideSpec, 2> sides{{{1.0f, kShapeShare}, {-1.0f, (1.0f + kShapeShare) * 0.5f}}};

    for (const SideSpec& spec : sides)
    {
        std::vector<GpuBuffer> jumps;
        jumps.reserve(kJumps.size());
        for (std::int32_t stride : kJumps)
            jumps.push_back(makeTask(spec.Side, stride));

        const GpuBuffer& anyTask = jumps[0];
        WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("RockClearanceJFA");
        WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);

        m_Gpu.ForgetBindGroups(*m_SeedKernel);
        m_Gpu.ForgetBindGroups(*m_SpreadKernel);
        m_Gpu.ForgetBindGroups(*m_LimitKernel);

        m_Gpu.Run(pass, *m_SeedKernel, makeFloodBindings(1u, anyTask), halfSize);
        for (std::size_t i = 0; i < jumps.size(); ++i)
            m_Gpu.Run(pass, *m_SpreadKernel, makeFloodBindings(i, jumps[i]), halfSize);

        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);
        m_Gpu.Submit(enc);

        sweep(spec.FromProgress, [&](WGPUComputePassEncoder slabPass) {
            m_Gpu.Run(slabPass, *m_LimitKernel, makeFloodBindings(kJumps.size(), anyTask),
                      {width / 2u, height, kSlabSlices});
        });
    }

    m_Gpu.Poll(true);

    // Clear bind group caches referencing destroyed scratch buffers.
    m_Gpu.ForgetBindGroups(*m_FieldKernel);
    m_Gpu.ForgetBindGroups(*m_SettleKernel);
    m_Gpu.ForgetBindGroups(*m_SeedKernel);
    m_Gpu.ForgetBindGroups(*m_SpreadKernel);
    m_Gpu.ForgetBindGroups(*m_LimitKernel);

    m_Gpu.DestroyBuffer(packed);
    m_Gpu.DestroyBuffer(raw);
    m_Gpu.DestroyBuffer(below);
    m_Gpu.DestroyBuffer(slab);
    m_Gpu.DestroyBuffer(clearances[0]);
    m_Gpu.DestroyBuffer(clearances[1]);
    for (GpuBuffer& t : taskBuffers)
        m_Gpu.DestroyBuffer(t);

    m_Gpu.DestroyTexture(m_Texture);
    m_Texture = texture;
    m_TexWidth = width;
    m_TexHeight = height;
    m_TexDepth = depth;
    m_Voxel = voxel;
    m_SceneBaked = false;
    ++m_Version;
    if (progress)
        progress(1.0f);
    return true;
}

bool IntertidalRockVolume::BakeScene(float voxel, const IntertidalSceneSdfInput& input,
                                     std::string* outError)
{
    if (!m_Compiled && !Compile(outError))
        return false;

    const auto width = static_cast<std::uint32_t>((std::lround(kRockSize[0] / voxel) + 1l) & ~1l);
    const auto height = static_cast<std::uint32_t>(std::lround(kRockSize[1] / voxel));
    const auto depth = static_cast<std::uint32_t>(std::lround(kRockSize[2] / voxel));
    const std::uint64_t sliceCells = static_cast<std::uint64_t>(width) * height;

    const bool reuse = m_Texture.Handle && m_TexWidth == width && m_TexHeight == height && m_TexDepth == depth;
    GpuTexture texture = reuse ? m_Texture
                               : m_Gpu.CreateTexture3D(
                                     "rock", width, height, depth, WGPUTextureFormat_R16Float,
                                     WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst |
                                         WGPUTextureUsage_CopySrc);
    if (!texture.Handle)
    {
        if (outError)
            *outError = "Failed to allocate 3D scene SDF texture.";
        return false;
    }

    GpuBuffer slab = m_Gpu.CreateUniformBuffer("slab", 32u);
    GpuBuffer cfg = m_Gpu.CreateUniformBuffer("sceneCfg", 32u);
    const std::uint64_t obsCount = input.Obstacles.size();
    const std::uint64_t obsBytes = std::max<std::uint64_t>(1u, obsCount) * sizeof(IntertidalSceneObstacle);
    GpuBuffer obsBuf = m_Gpu.CreateStorageBuffer("obstacles", obsBytes);
    const std::uint64_t meshCount = input.MeshRanges.size();
    const std::uint64_t meshBytes = std::max<std::uint64_t>(1u, meshCount) * sizeof(IntertidalSceneMeshRange);
    GpuBuffer meshRangeBuf = m_Gpu.CreateStorageBuffer("meshRanges", meshBytes);
    const std::uint64_t triCount = input.Triangles.size();
    const std::uint64_t triBytes = std::max<std::uint64_t>(1u, triCount) * sizeof(IntertidalSceneTriangle);
    GpuBuffer triBuf = m_Gpu.CreateStorageBuffer("triangles", triBytes);
    GpuBuffer terrainBuf = m_Gpu.CreateStorageBuffer(
        "terrainHeights", static_cast<std::uint64_t>(input.TerrainHeightsZ.size()) * sizeof(float));
    GpuBuffer packed = m_Gpu.CreateStorageBuffer("slabPacked", sliceCells * kSlabSlices * 2u);

    if (obsCount > 0u)
    {
        m_Gpu.WriteBuffer(obsBuf, 0u, input.Obstacles.data(),
                          obsCount * sizeof(IntertidalSceneObstacle));
    }
    if (meshCount > 0u)
    {
        m_Gpu.WriteBuffer(meshRangeBuf, 0u, input.MeshRanges.data(),
                          meshCount * sizeof(IntertidalSceneMeshRange));
    }
    if (triCount > 0u)
    {
        m_Gpu.WriteBuffer(triBuf, 0u, input.Triangles.data(),
                          triCount * sizeof(IntertidalSceneTriangle));
    }
    m_Gpu.WriteBuffer(terrainBuf, 0u, input.TerrainHeightsZ.data(),
                      input.TerrainHeightsZ.size() * sizeof(float));

    std::array<std::uint8_t, 32> cfgBytes{};
    const std::uint32_t cfgInts[2]{static_cast<std::uint32_t>(obsCount), input.HasTerrainHeights ? 1u : 0u};
    const float cfgFloats[5]{input.SeabedZ, input.ObstaclePadding, 2.076f, 1.74f, 0.876f};
    const std::uint32_t cfgMeshCount = static_cast<std::uint32_t>(meshCount);
    std::memcpy(cfgBytes.data(), cfgInts, sizeof(cfgInts));
    std::memcpy(cfgBytes.data() + 8u, cfgFloats, sizeof(cfgFloats));
    std::memcpy(cfgBytes.data() + 28u, &cfgMeshCount, sizeof(cfgMeshCount));
    m_Gpu.WriteBuffer(cfg, 0u, cfgBytes.data(), cfgBytes.size());

    std::array<std::uint8_t, 32> slabBytes{};
    const float slabFloats[4]{kRockOrigin[0], kRockOrigin[1], kRockOrigin[2], voxel};
    const std::uint32_t slabInts[4]{width, height, depth, 0u};
    std::memcpy(slabBytes.data(), slabFloats, sizeof(slabFloats));
    std::memcpy(slabBytes.data() + 16u, slabInts, sizeof(slabInts));

    GpuResourceMap bindings{
        {"slab", GpuResourceBinding::FromBuffer(slab)},
        {"sceneCfg", GpuResourceBinding::FromBuffer(cfg)},
        {"obstacles", GpuResourceBinding::FromBuffer(obsBuf)},
        {"terrainHeights", GpuResourceBinding::FromBuffer(terrainBuf)},
        {"packed", GpuResourceBinding::FromBuffer(packed)},
        {"meshRanges", GpuResourceBinding::FromBuffer(meshRangeBuf)},
        {"triangles", GpuResourceBinding::FromBuffer(triBuf)},
    };

    m_Gpu.ForgetBindGroups(*m_SceneSdfKernel);
    for (std::uint32_t z = 0u; z < depth; z += kSlabSlices)
    {
        std::memcpy(slabBytes.data() + 28u, &z, sizeof(z));
        m_Gpu.WriteBuffer(slab, 0u, slabBytes.data(), slabBytes.size());

        WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("SceneSdfBakeSlab");
        WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
        WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);
        m_Gpu.Run(pass, *m_SceneSdfKernel, bindings, {width / 2u, height, kSlabSlices});
        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);

        WGPUTexelCopyBufferInfo src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        src.buffer = packed.Handle;
        src.layout.bytesPerRow = width * 2u;
        src.layout.rowsPerImage = height;

        WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        dst.texture = texture.Handle;
        dst.origin = {0u, 0u, z};

        WGPUExtent3D copySize{width, height, std::min(kSlabSlices, depth - z)};
        wgpuCommandEncoderCopyBufferToTexture(enc, &src, &dst, &copySize);
        m_Gpu.Submit(enc);
    }
    m_Gpu.Poll(true);

    m_Gpu.ForgetBindGroups(*m_SceneSdfKernel);
    m_Gpu.DestroyBuffer(packed);
    m_Gpu.DestroyBuffer(triBuf);
    m_Gpu.DestroyBuffer(meshRangeBuf);
    m_Gpu.DestroyBuffer(terrainBuf);
    m_Gpu.DestroyBuffer(obsBuf);
    m_Gpu.DestroyBuffer(cfg);
    m_Gpu.DestroyBuffer(slab);

    if (!reuse)
    {
        m_Gpu.DestroyTexture(m_Texture);
        m_Texture = texture;
        m_TexWidth = width;
        m_TexHeight = height;
        m_TexDepth = depth;
    }
    m_Voxel = voxel;
    m_SceneBaked = true;
    ++m_Version;
    return true;
}

void IntertidalRockVolume::Destroy()
{
    m_Gpu.DestroyTexture(m_Texture);
    m_TexWidth = 0u;
    m_TexHeight = 0u;
    m_TexDepth = 0u;
    m_Voxel = 0.0f;
    m_SceneBaked = false;
}

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
