// Ported from jeantimex/Intertidal web/src/sim/sim.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalSim.h"

#include "IntertidalWaves.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Intertidal
{

#if defined(GE_INTERTIDAL_HAS_WGPU)
namespace
{

constexpr std::uint32_t kSortEvery = 12u;
constexpr float kAdaptiveSlots = 0.6f;
constexpr float kOverRelaxation = 1.8f;
constexpr float kSoundPerSubstep = 0.6f;
constexpr float kSphShortestStep = 1.0f / 120.0f;
constexpr float kFoamMapCell = 0.006f;
constexpr float kStirRadius = 0.07f;
constexpr std::uint32_t kParticleRow = 65536u;

constexpr std::uint64_t kParamsBytes = 720u;
constexpr std::uint64_t kParticleBytes = 16u;
constexpr std::uint64_t kMotionBytes = 48u;
constexpr std::uint64_t kMatrixRowBytes = 44u;
constexpr std::uint64_t kWhitewaterBytes = 32u;
constexpr std::uint64_t kMistBytes = 32u;
constexpr std::uint64_t kDropBytes = 32u;

constexpr std::uint64_t kMaxDrops = 400000u;
constexpr std::uint64_t kMaxDomes = 300000u;

const char* kShiftParticlesWgsl = R"wgsl(
struct ShiftCfg {
  shiftDomain: vec4f, // xy = delta shift in local metres, zw = domain size (X, Y)
  counts: vec4f,      // x = cell dx, y = maxParticles, z = maxWhitewater, w = maxMist/maxDrops
}
struct Particle {
  position: vec3f,
  id: u32,
}
struct FreeSlots {
  count: atomic<i32>,
  slots: array<u32>,
}
@group(0) @binding(0) var<uniform> shiftCfg: ShiftCfg;
@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
@group(0) @binding(2) var<storage, read_write> freeSlots: FreeSlots;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid: vec3u) {
  let maxP = u32(shiftCfg.counts.y);
  let i = gid.y * 65536u + gid.x;
  if (i >= maxP) {
    return;
  }
  var p = particles[i].position;
  if (p.x <= 0.0) {
    return;
  }
  p.x = p.x - shiftCfg.shiftDomain.x;
  p.y = p.y - shiftCfg.shiftDomain.y;
  let pad = max(shiftCfg.counts.x, 0.005);
  if (p.x <= pad || p.x >= shiftCfg.shiftDomain.z - pad ||
      p.y <= pad || p.y >= shiftCfg.shiftDomain.w - pad) {
    particles[i].position = vec3f(-1.0, 0.0, 0.0);
    let top = atomicAdd(&freeSlots.count, 1);
    if (top >= 0 && u32(top) < maxP) {
      freeSlots.slots[top] = i;
    } else {
      atomicSub(&freeSlots.count, 1);
    }
    return;
  }
  particles[i].position = p;
}
)wgsl";

const char* kShiftWhitewaterWgsl = R"wgsl(
struct ShiftCfg {
  shiftDomain: vec4f,
  counts: vec4f,
}
struct Whitewater {
  position: vec3f,
  life: f32,
  velocity: vec3f,
  bits: u32,
}
@group(0) @binding(0) var<uniform> shiftCfg: ShiftCfg;
@group(0) @binding(1) var<storage, read_write> whitewater: array<Whitewater>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid: vec3u) {
  let maxW = u32(shiftCfg.counts.z);
  let i = gid.y * 65536u + gid.x;
  if (i >= maxW) {
    return;
  }
  if (whitewater[i].life <= 0.0) {
    return;
  }
  var p = whitewater[i].position;
  p.x = p.x - shiftCfg.shiftDomain.x;
  p.y = p.y - shiftCfg.shiftDomain.y;
  if (p.x <= 0.0 || p.x >= shiftCfg.shiftDomain.z || p.y <= 0.0 || p.y >= shiftCfg.shiftDomain.w) {
    whitewater[i].life = 0.0;
    return;
  }
  whitewater[i].position = p;
}
)wgsl";

const char* kShiftMistWgsl = R"wgsl(
struct ShiftCfg {
  shiftDomain: vec4f,
  counts: vec4f,
}
struct Mist {
  position: vec3f,
  life: f32,
  velocity: vec3f,
  id: u32,
}
@group(0) @binding(0) var<uniform> shiftCfg: ShiftCfg;
@group(0) @binding(1) var<storage, read_write> mist: array<Mist>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid: vec3u) {
  let maxM = u32(shiftCfg.counts.w);
  let i = gid.y * 65536u + gid.x;
  if (i >= maxM) {
    return;
  }
  if (mist[i].life <= 0.0) {
    return;
  }
  var p = mist[i].position;
  p.x = p.x - shiftCfg.shiftDomain.x;
  p.y = p.y - shiftCfg.shiftDomain.y;
  if (p.x <= 0.0 || p.x >= shiftCfg.shiftDomain.z || p.y <= 0.0 || p.y >= shiftCfg.shiftDomain.w) {
    mist[i].life = 0.0;
    return;
  }
  mist[i].position = p;
}
)wgsl";

const char* kShiftDropsWgsl = R"wgsl(
struct ShiftCfg {
  shiftDomain: vec4f,
  counts: vec4f,
}
struct Drop {
  position: vec3f,
  radius: f32,
  velocity: vec3f,
  id: u32,
}
@group(0) @binding(0) var<uniform> shiftCfg: ShiftCfg;
@group(0) @binding(1) var<storage, read_write> dropList: array<Drop>;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid: vec3u) {
  let maxD = u32(shiftCfg.counts.w);
  let i = gid.y * 65536u + gid.x;
  if (i >= maxD) {
    return;
  }
  if (dropList[i].radius <= 0.0) {
    return;
  }
  var p = dropList[i].position;
  p.x = p.x - shiftCfg.shiftDomain.x;
  p.y = p.y - shiftCfg.shiftDomain.y;
  if (p.x <= 0.0 || p.x >= shiftCfg.shiftDomain.z || p.y <= 0.0 || p.y >= shiftCfg.shiftDomain.w) {
    dropList[i].radius = 0.0;
    return;
  }
  dropList[i].position = p;
}
)wgsl";

const char* kOpenBasinExitBandWgsl = R"wgsl(
// Absorbing exit sponge along the left (small x) and back (large y) faces of open-basin pockets.
// Matches wave_band's width and falloff so water leaves cleanly without piling up against solid walls.
fn exit_band(p: vec2f) -> f32 {
  return max(smooth_ramp(0.24, 0.05, p.x), smooth_ramp(DOMAIN.y - 0.24, DOMAIN.y - 0.05, p.y));
}
)wgsl";

const char* kOpenBasinGridTailWgsl = R"wgsl(
@group(0) @binding(2) var<storage, read_write> gridVelocity: array<vec4f>;

@compute @workgroup_size(4, 4, 8)
fn main(@builtin(workgroup_id) workgroup: vec3u, @builtin(local_invocation_id) local: vec3u) {
  let cell = tile_cell(workgroup, local);
  if (any(cell >= params.gridSize)) {
    return;
  }

  let corner = vec3f(cell) * params.dx;
  let half = 0.5 * params.dx;
  let band = exit_band(corner.xy + half);
  if (band <= 0.0) {
    return;
  }

  let index = cell_index(cell);
  let prev = gridVelocity[index];
  let bits = u32(prev.w);
  let touched = vec3<bool>((bits & 1u) != 0u, (bits & 2u) != 0u, (bits & 4u) != 0u);
  if (!(any(touched) || band > 0.9)) {
    return;
  }

  let wave = vec3f(
    wave_velocity(corner + vec3f(0.0, half, half)).x,
    wave_velocity(corner + vec3f(half, 0.0, half)).y,
    wave_velocity(corner + vec3f(half, half, 0.0)).z,
  );
  let v = select(select(prev.xyz, wave, band > 0.9), mix(prev.xyz, wave, wave_blend(band, params.dt)), touched);
  gridVelocity[index] = vec4f(v, prev.w);
}
)wgsl";

const char* kOpenBasinParticlesTailWgsl = R"wgsl(
@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
@group(0) @binding(5) var<storage, read> cellCounts: array<u32>;
@group(0) @binding(6) var<storage, read_write> freeSlots: FreeSlots;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let i = list_index(id);
  if (i >= params.maxParticles) {
    return;
  }
  var particle = particles[i];
  let p = particle.position;
  if (p.x <= 0.0) {
    return;
  }

  let band = exit_band(p.xy);
  if (band <= 0.25) {
    return;
  }

  let cell = clamp(vec3u(p * params.invDx), vec3u(0u), params.gridSize - 1u);
  let cellIndex = cell_index(cell);
  let countEntry = cellCounts[cellIndex];
  let crowd = f32(particle_count(countEntry));
  let random = hash1(particle.id ^ (params.stepIndex * 7919u));

  var remove = false;
  if (band > 0.55 && p.z > SEA_LEVEL - 0.2) {
    remove = remove || p.z > wave_height(p.xy) + 0.35 * params.dx;
  }

  let limit = select(9.5 + 2.5 * params.calm, 15.0, countEntry >= HEAVY);
  if (band > 0.30 && crowd > limit) {
    remove = remove || random < 0.55 * (crowd - limit) / crowd;
  }

  if ((p.x < 2.2 * params.dx || p.y > DOMAIN.y - 2.6 * params.dx) && crowd > 8.5) {
    remove = remove || random < 0.75 * (crowd - 8.0) / crowd;
  }

  if (remove) {
    particle.position = vec3f(-1.0);
    particles[i] = particle;
    let top = atomicAdd(&freeSlots.count, 1);
    if (top >= 0 && u32(top) < params.maxParticles) {
      freeSlots.slots[top] = i;
    } else {
      atomicSub(&freeSlots.count, 1);
    }
  }
}
)wgsl";

const char* kOpenBasinTopUpTailWgsl = R"wgsl(
@group(0) @binding(1) var<storage, read_write> particles: array<Particle>;
@group(0) @binding(2) var<storage, read> solidDistance: array<f32>;
@group(0) @binding(3) var<storage, read> openFractions: array<vec4f>;
@group(0) @binding(4) var<storage, read> cellCounts: array<u32>;
@group(0) @binding(5) var<storage, read_write> freeSlots: FreeSlots;
@group(0) @binding(6) var<storage, read_write> motions: array<Motion>;
@group(0) @binding(7) var<storage, read> fillLevels: array<f32>;

override ADAPTIVE: bool = false;

fn spawn(cell: vec3u, cellIndex: u32, count: u32, heavy: bool) {
  let reserve = i32(params.maxParticles / 16u);
  for (var i = 0u; i < count; i++) {
    if (heavy && i % HEAVY_WEIGHT != 0u) {
      continue;
    }
    if (atomicLoad(&freeSlots.count) < reserve) {
      return;
    }
    let n = select(i, i / HEAVY_WEIGHT * 7u, heavy);
    let hash = hash3(i32(cellIndex), i32(n), i32(params.stepIndex));
    let random = vec3f(vec3u(hash & 1023u, (hash >> 10u) & 1023u, hash >> 22u)) / 1024.0;
    let position = (vec3f(cell) + (vec3f(vec3u(n & 1u, (n >> 1u) & 1u, n >> 2u)) + random) * 0.5) * params.dx;

    let corner = vec3u(position * params.invDx + 0.5);
    if (solidDistance[cell_index(corner)] < 0.1 * params.dx) {
      continue;
    }

    let top = atomicSub(&freeSlots.count, 1) - 1;
    if (top < reserve) {
      atomicAdd(&freeSlots.count, 1);
      return;
    }

    let slot = freeSlots.slots[top];
    particles[slot] = Particle(position, select(hash, (hash & ~HEAVY) | select(0u, HEAVY, heavy), ADAPTIVE));
    motions[slot] = Motion(wave_velocity(position), 0.0, vec2f(0), vec2f(0), 0.0, 0.0, vec2f(0));
  }
}

@compute @workgroup_size(4, 4, 8)
fn main(@builtin(global_invocation_id) cell: vec3u) {
  if (any(cell >= params.gridSize - 1u) || any(cell < vec3u(1))) {
    return;
  }

  let index = cell_index(cell);
  let center = (vec2f(cell.xy) + 0.5) * params.dx;
  let top = f32(cell.z + 1u) * params.dx;
  if (exit_band(center) < 0.55 || wave_band(center) >= 0.55 || top > SEA_LEVEL + 0.25 || openFractions[index].w < 0.5) {
    return;
  }
  if (atomicLoad(&freeSlots.count) < i32(params.maxParticles / 16u)) {
    return;
  }

  if (ADAPTIVE && fillLevels[index] >= 0.985 && top < wave_height(center) - 4.0 * params.dx) {
    if (cellCounts[index] == 0u) {
      spawn(cell, index, HEAVY_WEIGHT, true);
    }
    return;
  }
  let count = particle_count(cellCounts[index]);
  if (f32(count) >= 5.0 + params.calm || top > wave_height(center) + 0.5 * params.dx) {
    return;
  }
  spawn(cell, index, 8u - count, false);
}
)wgsl";

bool CompileJoinedWithTail(IntertidalGpu& gpu, IntertidalKernelSet& out, const std::string& name,
                           const std::vector<std::string_view>& shaders, const char* tail,
                           const ShaderConstantList& constants, std::string* outError)
{
    std::vector<std::string_view> full{"common", "records", "grid"};
    full.insert(full.end(), shaders.begin(), shaders.end());
    std::string code;
    if (!gpu.Shaders().Join(full, code, outError))
        return false;
    code.push_back('\n');
    code.append(kOpenBasinExitBandWgsl);
    code.push_back('\n');
    code.append(tail);
    auto kernel = gpu.CompileComputeFromSource(name, code, "main", constants, outError);
    if (!kernel)
        return false;
    out.Kernels[name] = std::move(kernel);
    return true;
}

constexpr std::size_t kParamStepIndexWord = 11u;
constexpr std::size_t kParamFoamMapCellWord = 14u;
constexpr std::size_t kParamTimeWord = 19u;
constexpr std::size_t kParamPointerWord = 24u;
constexpr std::size_t kParamSettingsWord = 160u;
constexpr std::size_t kParamFoamLifeWord = 164u;
constexpr std::size_t kParamSubstepWord = 175u;
constexpr std::size_t kParamUsualParticlesWord = 176u;

std::uint32_t RoundUpToRow(double count) noexcept
{
    const auto r = static_cast<std::uint64_t>(std::ceil(count / static_cast<double>(kParticleRow)));
    return static_cast<std::uint32_t>(r * kParticleRow);
}

std::uint64_t CellProduct(const std::array<std::uint32_t, 3>& size) noexcept
{
    return static_cast<std::uint64_t>(size[0]) * size[1] * size[2];
}

std::uint32_t ComputeMaxParticles(const IntertidalQualitySpec& spec,
                                  IntertidalSolver solver,
                                  const std::array<std::uint32_t, 3>& gridSize,
                                  bool openBasin,
                                  std::uint64_t maxStorageBindingBytes) noexcept
{
    const std::uint32_t usualParticles = RoundUpToRow(spec.Particles);
    const double share = (solver == IntertidalSolver::Adaptive) ? kAdaptiveSlots : 1.0;
    const std::uint32_t baseMax = RoundUpToRow(static_cast<double>(usualParticles) * share);
    if (!openBasin)
        return baseMax;

    const double cols = static_cast<double>(gridSize[0]) * static_cast<double>(gridSize[1]);
    const double layers = std::ceil(0.32 / static_cast<double>(spec.Dx));
    const double needed =
        (solver == IntertidalSolver::Adaptive)
            ? cols * (std::min(layers, 6.0) * 8.0 + std::max(0.0, layers - 6.0) * 2.0) * 1.20
            : cols * layers * 8.0 * 1.15;
    const std::uint32_t openMax = RoundUpToRow(needed);
    const std::uint64_t rowsAllowed = std::max<std::uint64_t>(
        1u, (maxStorageBindingBytes / kMotionBytes) / kParticleRow);
    const auto maxAllowed = static_cast<std::uint32_t>(rowsAllowed * kParticleRow);
    return std::min(std::max(baseMax, openMax), maxAllowed);
}

bool CompileOne(IntertidalGpu& gpu, IntertidalKernelSet& out, const std::string& name,
                const std::vector<std::string_view>& shaders, std::string_view entry,
                const ShaderConstantList& constants, std::string* outError)
{
    std::vector<std::string_view> full{"common", "records", "grid"};
    full.insert(full.end(), shaders.begin(), shaders.end());
    auto kernel = gpu.CompileCompute(full, entry, constants, outError);
    if (!kernel)
        return false;
    out.Kernels[name] = std::move(kernel);
    return true;
}

} // namespace

bool IntertidalSim::CompileCore(IntertidalGpu& gpu, IntertidalKernelSet& outKernels, std::string* outError)
{
    outKernels.Kernels.clear();
    return CompileOne(gpu, outKernels, "sampleRock", {"rockbox", "solidgrid"}, "sample_field", {}, outError) &&
           CompileOne(gpu, outKernels, "smoothRock", {"solidblur"}, "blur", {}, outError) &&
           CompileOne(gpu, outKernels, "openFaces", {"solidface"}, "faces", {}, outError) &&
           CompileOne(gpu, outKernels, "clearParticles", {"waves", "seed"}, "reset", {}, outError) &&
           CompileOne(gpu, outKernels, "wipeTiles", {"tile", "wipe"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "listTiles", {"tiles"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "fillLevels", {"tile", "fill"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "waterLevel", {"waves", "level"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "volume", {"volume"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "listBlocks", {"blocks"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "resolve", {"block", "resolve"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "smoothSurface", {"block", "surfblur"}, "blur", {}, outError) &&
           CompileOne(gpu, outKernels, "packSurface", {"block", "surfblur"}, "blur_and_pack", {}, outError) &&
           CompileOne(gpu, outKernels, "occupancy", {"occupancy"}, "main", {}, outError) &&
           [&]() {
               auto kp = gpu.CompileComputeFromSource("shiftParticles", kShiftParticlesWgsl, "main", {}, outError);
               auto kw = gpu.CompileComputeFromSource("shiftWhitewater", kShiftWhitewaterWgsl, "main", {}, outError);
               auto km = gpu.CompileComputeFromSource("shiftMist", kShiftMistWgsl, "main", {}, outError);
               auto kd = gpu.CompileComputeFromSource("shiftDrops", kShiftDropsWgsl, "main", {}, outError);
               if (!kp || !kw || !km || !kd)
                   return false;
               outKernels.Kernels["shiftParticles"] = std::move(kp);
               outKernels.Kernels["shiftWhitewater"] = std::move(kw);
               outKernels.Kernels["shiftMist"] = std::move(km);
               outKernels.Kernels["shiftDrops"] = std::move(kd);
               return true;
           }() &&
           CompileJoinedWithTail(gpu, outKernels, "openBasinGrid", {"tile", "waves"},
                                 kOpenBasinGridTailWgsl, {}, outError) &&
           CompileJoinedWithTail(gpu, outKernels, "openBasinParticles", {"waves"},
                                 kOpenBasinParticlesTailWgsl, {}, outError);
}

bool IntertidalSim::CompileSolver(IntertidalGpu& gpu, IntertidalSolver solver,
                                  IntertidalKernelSet& outKernels, std::string* outError)
{
    outKernels.Kernels.clear();
    if (solver != IntertidalSolver::Sph)
    {
        const double adaptive = (solver == IntertidalSolver::Adaptive) ? 1.0 : 0.0;
        if (solver == IntertidalSolver::Adaptive)
        {
            if (!CompileOne(gpu, outKernels, "mergeTally", {"waves", "deep", "merge"}, "tally", {}, outError) ||
                !CompileOne(gpu, outKernels, "merge", {"waves", "deep", "merge"}, "merge", {}, outError) ||
                !CompileOne(gpu, outKernels, "split", {"waves", "deep", "split"}, "main", {}, outError) ||
                !CompileOne(gpu, outKernels, "pressureErrors", {"matrixlists", "sor"}, "residual", {}, outError) ||
                !CompileOne(gpu, outKernels, "coarsen", {"tile", "matrixlists", "coarsen"}, "main",
                            {{"COARSE", 1.0}}, outError) ||
                !CompileOne(gpu, outKernels, "coarseSweepArgs", {"matrixlists", "args"}, "main",
                            {{"COARSE", 1.0}}, outError) ||
                !CompileOne(gpu, outKernels, "coarseSweep", {"matrixlists", "sor"}, "main",
                            {{"COARSE", 1.0}}, outError) ||
                !CompileOne(gpu, outKernels, "refine", {"tile", "matrixlists", "refine"}, "main",
                            {{"COARSE", 1.0}}, outError))
            {
                return false;
            }
        }

        return CompileOne(gpu, outKernels, "fillBasin", {"waves", "seed"}, "main",
                          {{"INIT", 1.0}, {"ADAPTIVE", adaptive}}, outError) &&
               CompileOne(gpu, outKernels, "topUp", {"waves", "seed"}, "main",
                          {{"ADAPTIVE", adaptive}}, outError) &&
               CompileOne(gpu, outKernels, "sortTally", {"sort"}, "tally", {}, outError) &&
               CompileOne(gpu, outKernels, "sortGroupSums", {"sort"}, "block_sum", {}, outError) &&
               CompileOne(gpu, outKernels, "sortScan", {"sort"}, "scan", {}, outError) &&
               CompileOne(gpu, outKernels, "sortSpread", {"sort"}, "spread", {}, outError) &&
               CompileOne(gpu, outKernels, "sortFreeCount", {"sort"}, "free_count", {}, outError) &&
               CompileOne(gpu, outKernels, "sortPlace", {"sort"}, "place", {}, outError) &&
               CompileOne(gpu, outKernels, "particlesToGrid", {"p2g"}, "main",
                          {{"ADAPTIVE", adaptive}}, outError) &&
               CompileOne(gpu, outKernels, "gridForces", {"tile", "waves", "gridupdate"}, "main", {}, outError) &&
               CompileOne(gpu, outKernels, "pressureRows",
                          {"tile", "freesurface", "matrixlists", "matrix"}, "main", {}, outError) &&
               CompileOne(gpu, outKernels, "sweepArgs", {"matrixlists", "args"}, "main", {}, outError) &&
               CompileOne(gpu, outKernels, "pressureSweep", {"matrixlists", "sor"}, "main", {}, outError) &&
               CompileOne(gpu, outKernels, "applyPressure", {"tile", "freesurface", "project"}, "main", {},
                          outError) &&
               CompileOne(gpu, outKernels, "gridToParticles", {"waves", "solid", "gather", "g2p"}, "main", {},
                          outError) &&
               CompileOne(gpu, outKernels, "splat", {"splat"}, "main", {}, outError) &&
               CompileJoinedWithTail(gpu, outKernels, "openBasinTopUp", {"waves"},
                                     kOpenBasinTopUpTailWgsl, {{"ADAPTIVE", adaptive}}, outError);
    }

    return CompileOne(gpu, outKernels, "sphFillBasin", {"waves", "seed"}, "main",
                      {{"INIT", 1.0}, {"JITTER", 0.2}}, outError) &&
           CompileOne(gpu, outKernels, "sphTopUp", {"waves", "seed"}, "main",
                      {{"JITTER", 0.2}}, outError) &&
           CompileOne(gpu, outKernels, "sphLoad", {"waves", "sphkernel", "sphforces"}, "load", {}, outError) &&
           CompileOne(gpu, outKernels, "sphForces", {"waves", "sphkernel", "sphforces"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "sphGroupSums", {"sphkernel", "sphsort"}, "group_sums", {}, outError) &&
           CompileOne(gpu, outKernels, "sphBlockSums", {"sphkernel", "sphsort"}, "block_sums", {}, outError) &&
           CompileOne(gpu, outKernels, "sphScan", {"sphkernel", "sphsort"}, "scan", {}, outError) &&
           CompileOne(gpu, outKernels, "sphSpread", {"sphkernel", "sphsort"}, "spread", {}, outError) &&
           CompileOne(gpu, outKernels, "sphPlace", {"sphkernel", "sphsort"}, "place", {}, outError) &&
           CompileOne(gpu, outKernels, "sphDensity", {"solid", "sphwalls", "sphkernel", "sphdensity"}, "main",
                      {}, outError) &&
           CompileOne(gpu, outKernels, "sphPressure", {"solid", "sphwalls", "sphkernel", "sphpressure"}, "main",
                      {}, outError) &&
           CompileOne(gpu, outKernels, "sphStore", {"sphstore"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "particlesToGrid", {"p2g"}, "main",
                      {{"SIZE_X", 5.0}, {"SIZE_Y", 3.0}, {"SIZE_Z", 45.0}, {"COLUMNS", 1.0}}, outError) &&
           CompileOne(gpu, outKernels, "sphGrid", {"tile", "sphgrid"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "sphSharpen", {"waves", "solid", "gather", "sphfinish"}, "sharpen", {},
                      outError) &&
           CompileOne(gpu, outKernels, "splat", {"splat"}, "main", {{"COLUMNS", 1.0}}, outError) &&
           CompileOne(gpu, outKernels, "sphFinish", {"waves", "solid", "gather", "sphfinish"}, "main", {},
                      outError);
}

bool IntertidalSim::CompileWhitewater(IntertidalGpu& gpu, IntertidalSolver solver,
                                      IntertidalKernelSet& outKernels, std::string* outError)
{
    outKernels.Kernels.clear();
    const ShaderConstantList moveConsts =
        (solver == IntertidalSolver::Sph)
            ? ShaderConstantList{
                  {"RAFT_AGEING", 1.5},
                  {"LONE_BUBBLE_AGEING", 4.5},
                  {"RAFT_BUBBLE_AGEING", 0.35},
                  {"WALL_ROOM", 1.5},
              }
            : ShaderConstantList{};

    return CompileOne(gpu, outKernels, "emit", {"waves", "droplet", "emit"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "moveMist", {"waves", "solid", "gather", "droplet", "drift"}, "main",
                      {}, outError) &&
           CompileOne(gpu, outKernels, "countWhitewater", {"domesize", "scatter"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "foamLayers", {"raft"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "foamBlur", {"cohere"}, "across", {}, outError) &&
           CompileOne(gpu, outKernels, "foamPotential", {"cohere"}, "main", {}, outError) &&
           CompileOne(gpu, outKernels, "moveWhitewater", {"solid", "gather", "domesize", "diffuse"}, "main",
                      moveConsts, outError) &&
           CompileOne(gpu, outKernels, "listDrops", {"waves", "domesize", "compact"}, "liquid", {}, outError) &&
           CompileOne(gpu, outKernels, "listWhitewater", {"waves", "domesize", "compact"}, "white", {},
                      outError);
}

std::unique_ptr<IntertidalSim> IntertidalSim::Create(IntertidalGpu& gpu,
                                                     const IntertidalKernelSet* coreKernels,
                                                     const IntertidalKernelSet* solverKernels,
                                                     const IntertidalKernelSet* whitewaterKernels,
                                                     IntertidalQuality quality,
                                                     IntertidalSolver solver,
                                                     const GpuTexture& rockTexture,
                                                     const GpuSampler& linearSampler,
                                                     const IntertidalSettings& settings,
                                                     std::string* outError,
                                                     bool openBasin)
{
    IntertidalQualitySpec spec = GetQualitySpec(quality);
    const std::uint32_t usualParticles = RoundUpToRow(spec.Particles);
    const double share = (solver == IntertidalSolver::Adaptive) ? kAdaptiveSlots : 1.0;
    const std::uint32_t baseMax = RoundUpToRow(static_cast<double>(usualParticles) * share);
    const std::uint64_t baseLargest = static_cast<std::uint64_t>(baseMax) * kMotionBytes;
    if (baseLargest > gpu.Limits().maxStorageBufferBindingSize)
    {
        if (outError)
            *outError = "GPU storage buffer binding limit is too small for this quality preset.";
        return nullptr;
    }

    if (solver == IntertidalSolver::Sph)
        spec.Dt = std::max(spec.Dt, kSphShortestStep);

    std::unique_ptr<IntertidalSim> sim(new IntertidalSim(
        gpu, coreKernels, solverKernels, whitewaterKernels, spec, solver, settings,
        openBasin, gpu.Limits().maxStorageBufferBindingSize));
    sim->UploadParams();
    sim->ReadRock(rockTexture, linearSampler);
    sim->Reset();
    return sim;
}

IntertidalSim::IntertidalSim(IntertidalGpu& gpu,
                             const IntertidalKernelSet* coreKernels,
                             const IntertidalKernelSet* solverKernels,
                             const IntertidalKernelSet* whitewaterKernels,
                             const IntertidalQualitySpec& qualitySpec,
                             IntertidalSolver solver,
                             const IntertidalSettings& settings,
                             bool openBasin,
                             std::uint64_t maxStorageBindingBytes)
    : m_Gpu(gpu)
    , m_CoreKernels(coreKernels)
    , m_SolverKernels(solverKernels)
    , m_WhitewaterKernels(whitewaterKernels)
    , m_QualitySpec(qualitySpec)
    , m_Solver(solver)
    , m_Settings(settings)
    , m_OpenBasin(openBasin)
{
    const float dx = m_QualitySpec.Dx;
    for (std::size_t i = 0; i < 3; ++i)
        m_GridSize[i] = static_cast<std::uint32_t>(std::ceil(kDomainSizeMeters[i] / dx - 1e-3f));

    m_Voxel = dx * 0.5f;
    m_SurfaceSize = {m_GridSize[0] * 2u, m_GridSize[1] * 2u, m_GridSize[2] * 2u};
    m_SurfaceSize[0] = ((m_SurfaceSize[0] + 127u) / 128u) * 128u;
    m_VolumeSize = {(m_GridSize[0] + 1u) / 2u, (m_GridSize[1] + 1u) / 2u, (m_GridSize[2] + 1u) / 2u};
    m_TileGridSize = {(m_GridSize[0] + 3u) / 4u, (m_GridSize[1] + 3u) / 4u, (m_GridSize[2] + 7u) / 8u};
    m_FoamMapSize = {
        static_cast<std::uint32_t>(std::ceil(kDomainSizeMeters[0] / kFoamMapCell)),
        static_cast<std::uint32_t>(std::ceil(kDomainSizeMeters[1] / kFoamMapCell)),
    };

    const std::uint32_t usualParticles = RoundUpToRow(m_QualitySpec.Particles);
    m_MaxParticles = ComputeMaxParticles(m_QualitySpec, m_Solver, m_GridSize, openBasin,
                                         maxStorageBindingBytes);
    m_MaxWhitewater = RoundUpToRow(m_QualitySpec.Whitewater);

    auto* u32 = reinterpret_cast<std::uint32_t*>(m_ParamBytes.data());
    auto* f32 = reinterpret_cast<float*>(m_ParamBytes.data());
    u32[0] = m_GridSize[0];
    u32[1] = m_GridSize[1];
    u32[2] = m_GridSize[2];
    u32[3] = m_MaxParticles;
    u32[4] = m_SurfaceSize[0];
    u32[5] = m_SurfaceSize[1];
    u32[6] = m_SurfaceSize[2];
    u32[7] = m_MaxWhitewater;
    u32[8] = m_VolumeSize[0];
    u32[9] = m_VolumeSize[1];
    u32[10] = m_VolumeSize[2];
    u32[11] = 0u;
    u32[12] = m_FoamMapSize[0];
    u32[13] = m_FoamMapSize[1];
    f32[kParamFoamMapCellWord + 0u] = kFoamMapCell;
    f32[kParamFoamMapCellWord + 1u] = dx;
    f32[kParamFoamMapCellWord + 2u] = m_QualitySpec.Dt;
    f32[kParamFoamMapCellWord + 3u] = 1.0f / dx;
    f32[kParamFoamMapCellWord + 4u] = m_Voxel;
    f32[kParamFoamMapCellWord + 5u] = 0.0f;
    f32[kParamUsualParticlesWord] = static_cast<float>(usualParticles);

    // Particle buffers.
    GpuBuffer params = m_Gpu.CreateUniformBuffer("params", kParamsBytes);
    m_Resources["params"] = GpuResourceBinding::FromBuffer(params);
    m_Buffers.emplace("params", std::move(params));
    m_ShiftUniform = m_Gpu.CreateUniformBuffer("shiftCfg", 32u);

    CreateBuffer("particles", static_cast<std::uint64_t>(m_MaxParticles) * kParticleBytes);
    CreateBuffer("motions", static_cast<std::uint64_t>(m_MaxParticles) * kMotionBytes);
    CreateBuffer("freeSlots", (static_cast<std::uint64_t>(m_MaxParticles) + 4u) * 4u);

    // Sort buffers.
    m_BinCount = ((m_GridSize[0] + 3u) / 4u) * ((m_GridSize[1] + 3u) / 4u) *
                     ((m_GridSize[2] + 3u) / 4u) +
                 1u;
    CreateBuffer("sortedParticles", static_cast<std::uint64_t>(m_MaxParticles) * kParticleBytes);
    if (m_Solver != IntertidalSolver::Sph)
    {
        CreateBuffer("sortedMotions", static_cast<std::uint64_t>(m_MaxParticles) * kMotionBytes);
        const std::uint64_t groups = (m_BinCount + 255u) / 256u;
        const std::uint64_t padded = (groups + 3u) / 4u;
        CreateBuffer("binCounts", padded * 4096u);
        CreateBuffer("binSums", padded * 16u);
    }

    // Grid buffers.
    const std::uint64_t cells = CellProduct(m_GridSize);
    CreateBuffer("gridSums", cells * 24u);
    CreateBuffer("cellCounts", cells * 4u);
    CreateBuffer("fillLevels", cells * 4u);
    CreateBuffer("solidDistance", cells * 4u);
    CreateBuffer("openFractions", cells * 16u);
    CreateBuffer("gridVelocity", cells * 16u);
    CreateBuffer("activeCells", cells * 4u);
    CreateBuffer("pressure", cells * 4u);
    CreateBuffer("matrix", 16u + ((cells + 3u) / 4u) * 2u * kMatrixRowBytes);
    CreateBuffer("sweepArgs", 32u, WGPUBufferUsage_Indirect);
    CreateBuffer("waterLevel", 16u);
    if (m_Solver == IntertidalSolver::Adaptive)
    {
        const std::uint64_t blocks =
            static_cast<std::uint64_t>((m_GridSize[0] + 1u) / 2u) *
            ((m_GridSize[1] + 1u) / 2u) * ((m_GridSize[2] + 1u) / 2u);
        CreateBuffer("coarseMatrix", 16u + (blocks + 1u) * kMatrixRowBytes);
        CreateBuffer("coarsePressure", blocks * 4u);
        CreateBuffer("coarseSweepArgs", 32u, WGPUBufferUsage_Indirect);
    }
    CreateBuffer("cellErrors", (m_Solver == IntertidalSolver::Adaptive) ? (cells * 8u) : 16u);

    const std::uint64_t tiles = CellProduct(m_TileGridSize);
    CreateBuffer("tilesNow", tiles * 4u);
    CreateBuffer("tilesBefore", tiles * 4u);
    CreateBuffer("tileList", tiles * 4u);
    CreateBuffer("tileArgs", 16u, WGPUBufferUsage_Indirect);

    // SPH buffers.
    if (m_Solver == IntertidalSolver::Sph)
    {
        const std::uint64_t groups = (cells + 1u + 255u) / 256u;
        CreateBuffer("sphBins", groups * 1024u);
        CreateBuffer("sphGroups", groups * 4u);
        CreateBuffer("sphBlocks", ((groups + 255u) / 256u) * 4u);
        CreateBuffer("sphVelocities", static_cast<std::uint64_t>(m_MaxParticles) * 16u);
        CreateBuffer("sphSortedVelocities", static_cast<std::uint64_t>(m_MaxParticles) * 16u);
        CreateBuffer("sphDensities", static_cast<std::uint64_t>(m_MaxParticles) * 16u);
        CreateBuffer("sphNeighbours", static_cast<std::uint64_t>(m_MaxParticles) * 36u);
    }

    // Whitewater buffers.
    const std::uint64_t mapCells = static_cast<std::uint64_t>(m_FoamMapSize[0]) * m_FoamMapSize[1];
    const std::uint64_t volumeCells = CellProduct(m_VolumeSize);
    CreateBuffer("whitewater", static_cast<std::uint64_t>(m_MaxWhitewater) * kWhitewaterBytes);
    CreateBuffer("whitewaterHead", 16u);
    CreateBuffer("mist", static_cast<std::uint64_t>(kMaxMist) * kMistBytes);
    CreateBuffer("mistHead", 16u);
    CreateBuffer("whitewaterCounts", (mapCells + volumeCells) * 4u);
    CreateBuffer("foamLayers", mapCells * 4u);
    CreateBuffer("foamLayersBlurred", mapCells * 4u);
    CreateBuffer("foamPotential", mapCells * 4u);
    CreateBuffer("bubbleSpots", mapCells * 16u);
    CreateBuffer("wetness", volumeCells * 4u);

    // Surface buffers.
    const std::uint64_t voxels = CellProduct(m_SurfaceSize);
    const std::array<std::uint32_t, 3> blockGrid{
        (m_SurfaceSize[0] + 7u) / 8u,
        (m_SurfaceSize[1] + 7u) / 8u,
        (m_SurfaceSize[2] + 7u) / 8u,
    };
    const std::uint64_t blocks = CellProduct(blockGrid);
    CreateBuffer("densitySums", voxels * 4u);
    CreateBuffer("surfaceDensity", voxels * 4u);
    CreateBuffer("surfaceScratch", voxels * 4u);
    CreateBuffer("packedSurface", voxels * 2u);
    CreateBuffer("blocksNow", blocks * 4u);
    CreateBuffer("blocksBefore", blocks * 4u);
    CreateBuffer("blockList", blocks * 4u);
    CreateBuffer("blockArgs", 16u, WGPUBufferUsage_Indirect);
    CreateBuffer("dropList", kMaxDrops * kDropBytes);
    CreateBuffer("foamList", static_cast<std::uint64_t>(m_MaxWhitewater) * 4u);
    CreateBuffer("domeList", kMaxDomes * 4u);
    CreateBuffer("drawArgs", 64u, WGPUBufferUsage_Indirect);

    CreateVolume(m_SurfaceTexture, "surface", m_SurfaceSize, WGPUTextureFormat_R16Float,
                 WGPUTextureUsage_CopyDst | WGPUTextureUsage_TextureBinding);
    CreateVolume(m_OccupancyTexture, "occupancy", blockGrid, WGPUTextureFormat_RGBA16Float,
                 WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding);
    CreateVolume(m_VolumeTexture, "volume", m_VolumeSize, WGPUTextureFormat_RGBA16Float,
                 WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding);
}

IntertidalSim::~IntertidalSim()
{
    Destroy();
}

GpuKernel* IntertidalSim::FindKernel(const std::string& name) const
{
    if (m_CoreKernels)
    {
        if (GpuKernel* k = m_CoreKernels->Get(name))
            return k;
    }
    if (m_SolverKernels)
    {
        if (GpuKernel* k = m_SolverKernels->Get(name))
            return k;
    }
    if (m_WhitewaterKernels)
    {
        if (GpuKernel* k = m_WhitewaterKernels->Get(name))
            return k;
    }
    return nullptr;
}

GpuBuffer& IntertidalSim::CreateBuffer(const std::string& name, std::uint64_t bytes,
                                       WGPUBufferUsage extraUsage)
{
    GpuBuffer buf = m_Gpu.CreateStorageBuffer(name, bytes, extraUsage);
    m_Resources[name] = GpuResourceBinding::FromBuffer(buf);
    auto [it, _] = m_Buffers.emplace(name, std::move(buf));
    return it->second;
}

GpuTexture& IntertidalSim::CreateVolume(GpuTexture& slot, const std::string& label,
                                        const std::array<std::uint32_t, 3>& size,
                                        WGPUTextureFormat format, WGPUTextureUsage usage)
{
    slot = m_Gpu.CreateTexture3D(label, size[0], size[1], size[2], format, usage);
    return slot;
}

const std::array<GpuBuffer, 2>& IntertidalSim::GetOrCreateHalfSweeps(float relaxation)
{
    const int key = static_cast<int>(std::lround(relaxation * 1000.0f));
    if (auto it = m_HalfSweeps.find(key); it != m_HalfSweeps.end())
        return it->second;

    std::array<GpuBuffer, 2> pair{};
    for (std::uint32_t color = 0u; color < 2u; ++color)
    {
        pair[color] = m_Gpu.CreateUniformBuffer("sweep", 16u);
        std::array<std::uint8_t, 16> bytes{};
        std::memcpy(bytes.data(), &relaxation, sizeof(relaxation));
        std::memcpy(bytes.data() + 4u, &color, sizeof(color));
        m_Gpu.WriteBuffer(pair[color], 0u, bytes.data(), bytes.size());
    }
    auto [it, _] = m_HalfSweeps.emplace(key, std::move(pair));
    return it->second;
}

std::uint32_t IntertidalSim::Substeps() const noexcept
{
    const float raw = (m_QualitySpec.Dt * m_Settings.MotionStiffness) / (kSoundPerSubstep * m_QualitySpec.Dx);
    return std::max(1u, static_cast<std::uint32_t>(std::ceil(raw)));
}

void IntertidalSim::ReadRock(const GpuTexture& rockTexture, const GpuSampler& linearSampler)
{
    WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("IntertidalReadRock");
    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);

    GpuResourceMap sampleBindings = m_Resources;
    sampleBindings["solidIn"] = m_Resources.at("solidDistance");
    sampleBindings["rockTexture"] = GpuResourceBinding::FromTexture(rockTexture);
    sampleBindings["linearSampler"] = GpuResourceBinding::FromSampler(linearSampler);
    m_Gpu.Run(pass, *FindKernel("sampleRock"), sampleBindings, m_GridSize);

    GpuResourceMap blur1 = m_Resources;
    blur1["solidIn"] = m_Resources.at("solidDistance");
    blur1["solidOut"] = m_Resources.at("fillLevels");
    m_Gpu.Run(pass, *FindKernel("smoothRock"), blur1, m_GridSize);

    GpuResourceMap blur2 = m_Resources;
    blur2["solidIn"] = m_Resources.at("fillLevels");
    blur2["solidOut"] = m_Resources.at("solidDistance");
    m_Gpu.Run(pass, *FindKernel("smoothRock"), blur2, m_GridSize);

    GpuResourceMap faceBindings = m_Resources;
    faceBindings["solidIn"] = m_Resources.at("solidDistance");
    m_Gpu.Run(pass, *FindKernel("openFaces"), faceBindings, m_GridSize);

    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    m_Gpu.Submit(enc);
}

void IntertidalSim::UploadParams()
{
    auto* f32 = reinterpret_cast<float*>(m_ParamBytes.data());
    auto* u32 = reinterpret_cast<std::uint32_t*>(m_ParamBytes.data());

    WriteWaves(f32, m_Time, m_Settings.MotionWaves * WaveGainForSolver(m_Solver),
               m_Settings.EmissionAmount, m_WaveOriginOffsetX, m_WaveOriginOffsetY);
    const auto motion = BuildMotionBlock(m_Settings);
    std::copy(motion.begin(), motion.end(), f32 + kParamSettingsWord);
    f32[kParamFoamLifeWord] *= FoamLifeForSolver(m_Solver);
    f32[kParamSubstepWord] = m_QualitySpec.Dt / static_cast<float>(Substeps());
    u32[kParamStepIndexWord] = m_Steps;
    f32[kParamTimeWord] = m_Time;

    f32[kParamPointerWord + 0u] = m_Stir.Position.x;
    f32[kParamPointerWord + 1u] = m_Stir.Position.y;
    f32[kParamPointerWord + 2u] = m_Stir.Position.z;
    f32[kParamPointerWord + 3u] = std::clamp(m_Stir.Radius, 0.03f, 0.45f);
    f32[kParamPointerWord + 4u] = m_Stir.Velocity.x;
    f32[kParamPointerWord + 5u] = m_Stir.Velocity.y;
    f32[kParamPointerWord + 6u] = m_Stir.Velocity.z;
    f32[kParamPointerWord + 7u] = m_Stir.Strength;

    m_Gpu.WriteBuffer(m_Buffers.at("params"), 0u, m_ParamBytes.data(), m_ParamBytes.size());
}

void IntertidalSim::ListAllTiles()
{
    const std::uint32_t w = m_TileGridSize[0];
    const std::uint32_t l = m_TileGridSize[1];
    const std::uint32_t h = m_TileGridSize[2];
    const std::size_t total = static_cast<std::size_t>(w) * l * h;
    std::vector<std::uint32_t> all(total);
    for (std::size_t i = 0; i < total; ++i)
    {
        const std::uint32_t column = static_cast<std::uint32_t>(i / h);
        all[i] = (column % w) | ((column / w) << 10u) | (static_cast<std::uint32_t>(i % h) << 20u);
    }
    m_Gpu.WriteBuffer(m_Buffers.at("tileList"), 0u, all.data(), all.size() * 4u);
    std::fill(all.begin(), all.end(), 1u);
    m_Gpu.WriteBuffer(m_Buffers.at("tilesBefore"), 0u, all.data(), all.size() * 4u);
    const std::uint32_t args[4]{static_cast<std::uint32_t>(total), 1u, 1u, 0u};
    m_Gpu.WriteBuffer(m_Buffers.at("tileArgs"), 0u, args, sizeof(args));
}

void IntertidalSim::Reset()
{
    m_Time = kWaveStartTime;
    m_Steps = 0u;
    UploadParams();

    WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("IntertidalReset");
    const char* clearList[] = {
        "whitewater", "pressure", "waterLevel", "foamLayers",
        "wetness", "whitewaterHead", "mist", "mistHead", "cellCounts",
    };
    for (const char* name : clearList)
    {
        const GpuBuffer& buf = m_Buffers.at(name);
        wgpuCommandEncoderClearBuffer(enc, buf.Handle, 0u, buf.SizeBytes);
    }
    ListAllTiles();

    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);
    m_Gpu.Run(pass, *FindKernel("clearParticles"), m_Resources, LinearDispatchItems(m_MaxParticles));
    const char* fillName = (m_Solver == IntertidalSolver::Sph) ? "sphFillBasin" : "fillBasin";
    m_Gpu.Run(pass, *FindKernel(fillName), m_Resources, m_GridSize);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    m_Gpu.Submit(enc);
}

void IntertidalSim::ShiftParticles(float dxI, float dyI)
{
    if (std::abs(dxI) < 1e-6f && std::abs(dyI) < 1e-6f)
        return;

    UploadParams();
    const std::array<float, 8> cfg{
        dxI, dyI, kDomainSizeMeters[0], kDomainSizeMeters[1],
        m_QualitySpec.Dx,
        static_cast<float>(m_MaxParticles),
        static_cast<float>(m_MaxWhitewater),
        static_cast<float>(kMaxMist),
    };
    m_Gpu.WriteBuffer(m_ShiftUniform, 0u, cfg.data(), sizeof(cfg));

    WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("IntertidalShiftParticles");
    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);

    GpuResourceMap shiftRes = m_Resources;
    shiftRes["shiftCfg"] = GpuResourceBinding::FromBuffer(m_ShiftUniform);

    if (GpuKernel* k = FindKernel("shiftParticles"))
        m_Gpu.Run(pass, *k, shiftRes, LinearDispatchItems(m_MaxParticles));
    if (GpuKernel* k = FindKernel("shiftWhitewater"))
        m_Gpu.Run(pass, *k, shiftRes, LinearDispatchItems(m_MaxWhitewater));
    if (GpuKernel* k = FindKernel("shiftMist"))
        m_Gpu.Run(pass, *k, shiftRes, LinearDispatchItems(kMaxMist));

    const std::array<float, 8> dropCfg{
        dxI, dyI, kDomainSizeMeters[0], kDomainSizeMeters[1],
        m_QualitySpec.Dx,
        static_cast<float>(m_MaxParticles),
        static_cast<float>(m_MaxWhitewater),
        static_cast<float>(kMaxDrops),
    };
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);

    m_Gpu.Submit(enc);

    // Run drops shift with kMaxDrops count so all drop slots update cleanly.
    m_Gpu.WriteBuffer(m_ShiftUniform, 0u, dropCfg.data(), sizeof(dropCfg));
    WGPUCommandEncoder encDrops = m_Gpu.CreateCommandEncoder("IntertidalShiftDrops");
    WGPUComputePassEncoder passDrops = wgpuCommandEncoderBeginComputePass(encDrops, &pd);
    if (GpuKernel* k = FindKernel("shiftDrops"))
        m_Gpu.Run(passDrops, *k, shiftRes, LinearDispatchItems(static_cast<std::uint32_t>(kMaxDrops)));
    wgpuComputePassEncoderEnd(passDrops);
    wgpuComputePassEncoderRelease(passDrops);
    m_Gpu.Submit(encDrops);
}

void IntertidalSim::WipeGrid(WGPUCommandEncoder encoder)
{
    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, &pd);
    m_Gpu.RunIndirect(pass, *FindKernel("wipeTiles"), m_Resources, m_Buffers.at("tileArgs"));
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
}

void IntertidalSim::SortParticles(WGPUCommandEncoder encoder)
{
    const auto allParticles = LinearDispatchItems(m_MaxParticles);
    const std::array<std::uint32_t, 3> allGroups{((m_BinCount + 1023u) / 1024u) * 4u, 1u, 1u};

    const GpuBuffer& binCounts = m_Buffers.at("binCounts");
    wgpuCommandEncoderClearBuffer(encoder, binCounts.Handle, 0u, binCounts.SizeBytes);

    const bool isMerging = (m_Solver == IntertidalSolver::Adaptive && m_Steps > 0u);
    if (isMerging)
    {
        const GpuBuffer& active = m_Buffers.at("activeCells");
        wgpuCommandEncoderClearBuffer(encoder, active.Handle, 0u, active.SizeBytes);
    }

    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, &pd);
    if (isMerging)
    {
        m_Gpu.Run(pass, *FindKernel("mergeTally"), m_Resources, allParticles);
        m_Gpu.Run(pass, *FindKernel("merge"), m_Resources, allParticles);
    }
    m_Gpu.Run(pass, *FindKernel("sortTally"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("sortGroupSums"), m_Resources, allGroups);
    m_Gpu.Run(pass, *FindKernel("sortScan"), m_Resources, {1u, 1u, 1u});
    m_Gpu.Run(pass, *FindKernel("sortSpread"), m_Resources, allGroups);
    m_Gpu.Run(pass, *FindKernel("sortFreeCount"), m_Resources, {1u, 1u, 1u});
    m_Gpu.Run(pass, *FindKernel("sortPlace"), m_Resources, allParticles);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);

    std::swap(m_Resources.at("particles"), m_Resources.at("sortedParticles"));
    std::swap(m_Resources.at("motions"), m_Resources.at("sortedMotions"));
}

void IntertidalSim::SweepPressure(WGPUComputePassEncoder pass, std::uint32_t count, float relaxation,
                                  const std::string& kernelName, const GpuResourceMap* customBindings)
{
    const auto& uniforms = GetOrCreateHalfSweeps(relaxation);
    const GpuResourceMap& base = customBindings ? *customBindings : m_Resources;
    GpuKernel* kernel = FindKernel(kernelName);
    const auto argsIt = base.find("sweepArgs");
    GpuBuffer argsWrap{};
    argsWrap.Handle = argsIt->second.Buffer;

    GpuResourceMap halves[2]{base, base};
    halves[0]["sweep"] = GpuResourceBinding::FromBuffer(uniforms[0]);
    halves[1]["sweep"] = GpuResourceBinding::FromBuffer(uniforms[1]);

    for (std::uint32_t i = 0; i < count; ++i)
    {
        m_Gpu.RunIndirect(pass, *kernel, halves[0], argsWrap, 0u);
        m_Gpu.RunIndirect(pass, *kernel, halves[1], argsWrap, 16u);
    }
}

void IntertidalSim::SolveOnTwoGrids(WGPUComputePassEncoder pass)
{
    SweepPressure(pass, 2u, 1.5f);
    SweepPressure(pass, 1u, 1.5f, "pressureErrors");
    m_Gpu.RunIndirect(pass, *FindKernel("coarsen"), m_Resources, m_Buffers.at("tileArgs"));

    GpuResourceMap coarse = m_Resources;
    coarse["matrix"] = m_Resources.at("coarseMatrix");
    coarse["pressure"] = m_Resources.at("coarsePressure");
    coarse["sweepArgs"] = m_Resources.at("coarseSweepArgs");
    m_Gpu.Run(pass, *FindKernel("coarseSweepArgs"), coarse, {1u, 1u, 1u});
    const std::uint32_t coarseSweeps =
        static_cast<std::uint32_t>(std::lround(static_cast<float>(m_QualitySpec.Sweeps) * 0.5f));
    SweepPressure(pass, coarseSweeps, kOverRelaxation, "coarseSweep", &coarse);
    m_Gpu.RunIndirect(pass, *FindKernel("refine"), m_Resources, m_Buffers.at("tileArgs"));

    SweepPressure(pass, 2u, 1.0f);
    SweepPressure(pass, 2u, 1.5f);
}

void IntertidalSim::StepGrid(WGPUComputePassEncoder pass)
{
    const auto allParticles = LinearDispatchItems(m_MaxParticles);
    m_Gpu.Run(pass, *FindKernel("particlesToGrid"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("listTiles"), m_Resources, m_TileGridSize);
    m_Gpu.RunIndirect(pass, *FindKernel("fillLevels"), m_Resources, m_Buffers.at("tileArgs"));
    m_Gpu.Run(pass, *FindKernel("waterLevel"), m_Resources, {60u, 1u, 1u});
    m_Gpu.RunIndirect(pass, *FindKernel("gridForces"), m_Resources, m_Buffers.at("tileArgs"));
    if (m_OpenBasin)
        m_Gpu.RunIndirect(pass, *FindKernel("openBasinGrid"), m_Resources, m_Buffers.at("tileArgs"));

    m_Gpu.RunIndirect(pass, *FindKernel("pressureRows"), m_Resources, m_Buffers.at("tileArgs"));
    m_Gpu.Run(pass, *FindKernel("sweepArgs"), m_Resources, {1u, 1u, 1u});
    if (m_Solver == IntertidalSolver::Adaptive)
        SolveOnTwoGrids(pass);
    else
        SweepPressure(pass, m_QualitySpec.Sweeps, kOverRelaxation);
    m_Gpu.RunIndirect(pass, *FindKernel("applyPressure"), m_Resources, m_Buffers.at("tileArgs"));

    m_Gpu.Run(pass, *FindKernel("gridToParticles"), m_Resources, allParticles);
    if (m_OpenBasin)
        m_Gpu.Run(pass, *FindKernel("openBasinParticles"), m_Resources, allParticles);
    if (m_Solver == IntertidalSolver::Adaptive)
        m_Gpu.Run(pass, *FindKernel("split"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("topUp"), m_Resources, m_GridSize);
    if (m_OpenBasin)
        m_Gpu.Run(pass, *FindKernel("openBasinTopUp"), m_Resources, m_GridSize);
}

void IntertidalSim::StepSph(WGPUCommandEncoder encoder)
{
    const auto allParticles = LinearDispatchItems(m_MaxParticles);
    const std::uint64_t cells = CellProduct(m_GridSize);
    const auto groups = static_cast<std::uint32_t>((cells + 1u + 255u) / 256u);

    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, &pd);
    m_Gpu.Run(pass, *FindKernel("sphLoad"), m_Resources, allParticles);

    const std::uint32_t substeps = Substeps();
    for (std::uint32_t i = 0; i < substeps; ++i)
    {
        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);

        const GpuBuffer& bins = m_Buffers.at("sphBins");
        wgpuCommandEncoderClearBuffer(encoder, bins.Handle, 0u, bins.SizeBytes);

        pass = wgpuCommandEncoderBeginComputePass(encoder, &pd);
        m_Gpu.Run(pass, *FindKernel("sphForces"), m_Resources, allParticles);
        m_Gpu.Run(pass, *FindKernel("sphGroupSums"), m_Resources, {groups * 256u, 1u, 1u});
        m_Gpu.Run(pass, *FindKernel("sphBlockSums"), m_Resources, {groups, 1u, 1u});
        m_Gpu.Run(pass, *FindKernel("sphScan"), m_Resources, {1u, 1u, 1u});
        m_Gpu.Run(pass, *FindKernel("sphSpread"), m_Resources, {groups * 256u, 1u, 1u});
        m_Gpu.Run(pass, *FindKernel("sphPlace"), m_Resources, allParticles);
        m_Gpu.Run(pass, *FindKernel("sphDensity"), m_Resources, allParticles);
        m_Gpu.Run(pass, *FindKernel("sphPressure"), m_Resources, allParticles);
    }

    m_Gpu.Run(pass, *FindKernel("sphStore"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("particlesToGrid"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("listTiles"), m_Resources, m_TileGridSize);
    m_Gpu.RunIndirect(pass, *FindKernel("sphGrid"), m_Resources, m_Buffers.at("tileArgs"));
    m_Gpu.Run(pass, *FindKernel("sphSharpen"), m_Resources, allParticles);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);

    WipeGrid(encoder);

    pass = wgpuCommandEncoderBeginComputePass(encoder, &pd);
    m_Gpu.Run(pass, *FindKernel("particlesToGrid"), m_Resources, allParticles);
    m_Gpu.RunIndirect(pass, *FindKernel("fillLevels"), m_Resources, m_Buffers.at("tileArgs"));
    m_Gpu.Run(pass, *FindKernel("waterLevel"), m_Resources, {60u, 1u, 1u});
    m_Gpu.RunIndirect(pass, *FindKernel("sphGrid"), m_Resources, m_Buffers.at("tileArgs"));
    m_Gpu.Run(pass, *FindKernel("sphFinish"), m_Resources, allParticles);
    if (m_OpenBasin)
        m_Gpu.Run(pass, *FindKernel("openBasinParticles"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("sphTopUp"), m_Resources, m_GridSize);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
}

void IntertidalSim::Step()
{
    const auto allParticles = LinearDispatchItems(m_MaxParticles);
    const auto allWhitewater = LinearDispatchItems(m_MaxWhitewater);
    const bool sph = (m_Solver == IntertidalSolver::Sph);

    UploadParams();
    WGPUCommandEncoder enc = m_Gpu.CreateCommandEncoder("IntertidalStep");
    if (!sph && (m_Steps % kSortEvery) == 0u)
        SortParticles(enc);

    WipeGrid(enc);
    for (const char* name : {"tilesNow", "whitewaterCounts", "bubbleSpots"})
    {
        const GpuBuffer& buf = m_Buffers.at(name);
        wgpuCommandEncoderClearBuffer(enc, buf.Handle, 0u, buf.SizeBytes);
    }
    wgpuCommandEncoderClearBuffer(enc, m_Buffers.at("tileArgs").Handle, 0u, 4u);
    wgpuCommandEncoderClearBuffer(enc, m_Buffers.at("matrix").Handle, 0u, 16u);
    if (m_Solver == IntertidalSolver::Adaptive)
        wgpuCommandEncoderClearBuffer(enc, m_Buffers.at("coarseMatrix").Handle, 0u, 16u);
    wgpuCommandEncoderClearBuffer(enc, m_Buffers.at("mistHead").Handle, 4u, 4u);

    if (sph)
        StepSph(enc);

    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, &pd);
    if (!sph)
        StepGrid(pass);

    if (HasWhitewater())
    {
        const std::array<std::uint32_t, 3> mapItems{m_FoamMapSize[0], m_FoamMapSize[1], 1u};
        m_Gpu.Run(pass, *FindKernel("emit"), m_Resources, allParticles);
        m_Gpu.Run(pass, *FindKernel("moveMist"), m_Resources, LinearDispatchItems(kMaxMist));
        m_Gpu.Run(pass, *FindKernel("countWhitewater"), m_Resources, allWhitewater);
        m_Gpu.Run(pass, *FindKernel("foamLayers"), m_Resources, mapItems);
        m_Gpu.Run(pass, *FindKernel("foamBlur"), m_Resources, mapItems);
        m_Gpu.Run(pass, *FindKernel("foamPotential"), m_Resources, mapItems);
        m_Gpu.Run(pass, *FindKernel("moveWhitewater"), m_Resources, allWhitewater);
    }

    GpuResourceMap volBindings = m_Resources;
    volBindings["outputTexture"] = GpuResourceBinding::FromTexture(m_VolumeTexture);
    m_Gpu.Run(pass, *FindKernel("volume"), volBindings, m_VolumeSize);

    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    m_Gpu.Submit(enc);

    ++m_Steps;
    m_Time += m_QualitySpec.Dt;
}

void IntertidalSim::BuildSurface(WGPUCommandEncoder encoder)
{
    const auto allParticles = LinearDispatchItems(m_MaxParticles);
    const std::array<std::uint32_t, 3> allBlocks{
        m_OccupancyTexture.Width,
        m_OccupancyTexture.Height,
        m_OccupancyTexture.Depth,
    };

    UploadParams();
    const GpuBuffer& blocksNow = m_Buffers.at("blocksNow");
    wgpuCommandEncoderClearBuffer(encoder, blocksNow.Handle, 0u, blocksNow.SizeBytes);

    const std::uint32_t drawArgs[16]{4u, 0u, 0u, 0u, 4u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 4u, 0u, 0u, 0u};
    m_Gpu.WriteBuffer(m_Buffers.at("drawArgs"), 0u, drawArgs, sizeof(drawArgs));
    const std::uint32_t blockArgs[4]{0u, 2u, 1u, 0u};
    m_Gpu.WriteBuffer(m_Buffers.at("blockArgs"), 0u, blockArgs, sizeof(blockArgs));

    WGPUComputePassDescriptor pd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, &pd);
    const GpuBuffer& blockArgsBuf = m_Buffers.at("blockArgs");

    m_Gpu.Run(pass, *FindKernel("splat"), m_Resources, allParticles);
    m_Gpu.Run(pass, *FindKernel("listBlocks"), m_Resources, allBlocks);
    m_Gpu.RunIndirect(pass, *FindKernel("resolve"), m_Resources, blockArgsBuf);

    GpuResourceMap blur1 = m_Resources;
    blur1["densityIn"] = m_Resources.at("surfaceDensity");
    blur1["densityOut"] = m_Resources.at("surfaceScratch");
    m_Gpu.RunIndirect(pass, *FindKernel("smoothSurface"), blur1, blockArgsBuf);

    GpuResourceMap blur2 = m_Resources;
    blur2["densityIn"] = m_Resources.at("surfaceScratch");
    blur2["densityOut"] = m_Resources.at("surfaceDensity");
    m_Gpu.RunIndirect(pass, *FindKernel("packSurface"), blur2, blockArgsBuf);

    GpuResourceMap occBindings = m_Resources;
    occBindings["densityIn"] = m_Resources.at("surfaceDensity");
    occBindings["outputTexture"] = GpuResourceBinding::FromTexture(m_OccupancyTexture);
    m_Gpu.Run(pass, *FindKernel("occupancy"), occBindings, allBlocks);

    if (HasWhitewater())
    {
        m_Gpu.Run(pass, *FindKernel("listDrops"), m_Resources, allParticles);
        m_Gpu.Run(pass, *FindKernel("listWhitewater"), m_Resources, LinearDispatchItems(m_MaxWhitewater));
    }

    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);

    WGPUTexelCopyBufferInfo src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    src.buffer = m_Buffers.at("packedSurface").Handle;
    src.layout.bytesPerRow = m_SurfaceSize[0] * 2u;
    src.layout.rowsPerImage = m_SurfaceSize[1];

    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = m_SurfaceTexture.Handle;

    WGPUExtent3D copySize{
        std::min(m_GridSize[0] * 2u + 8u, m_SurfaceSize[0]),
        m_SurfaceSize[1],
        m_SurfaceSize[2],
    };
    wgpuCommandEncoderCopyBufferToTexture(encoder, &src, &dst, &copySize);
}

bool IntertidalSim::ReadDiagnostics(float& outWaterLevel, float& outLift, std::int32_t& outFreeSlots,
                                    std::uint32_t& outMaxParticles) const
{
    outWaterLevel = 0.0f;
    outLift = 0.0f;
    outFreeSlots = 0;
    outMaxParticles = m_MaxParticles;
    auto wlIt = m_Buffers.find("waterLevel");
    auto fsIt = m_Buffers.find("freeSlots");
    if (wlIt == m_Buffers.end() || fsIt == m_Buffers.end())
        return false;
    std::vector<std::uint8_t> wlBytes;
    std::vector<std::uint8_t> fsBytes;
    if (!m_Gpu.ReadbackBufferBytes(wlIt->second, 0u, 8u, wlBytes) ||
        !m_Gpu.ReadbackBufferBytes(fsIt->second, 0u, 4u, fsBytes))
    {
        return false;
    }
    std::memcpy(&outLift, wlBytes.data(), 4u);
    std::memcpy(&outWaterLevel, wlBytes.data() + 4u, 4u);
    std::memcpy(&outFreeSlots, fsBytes.data(), 4u);
    return true;
}

void IntertidalSim::ForgetAllBindGroups()
{
    auto forgetSet = [&](const IntertidalKernelSet* set) {
        if (!set)
            return;
        for (const auto& [name, kernel] : set->Kernels)
        {
            if (kernel)
                m_Gpu.ForgetBindGroups(*kernel);
        }
    };
    forgetSet(m_CoreKernels);
    forgetSet(m_SolverKernels);
    forgetSet(m_WhitewaterKernels);
}

void IntertidalSim::Destroy()
{
    ForgetAllBindGroups();
    for (auto& [name, buf] : m_Buffers)
        m_Gpu.DestroyBuffer(buf);
    m_Buffers.clear();
    for (auto& [k, pair] : m_HalfSweeps)
    {
        m_Gpu.DestroyBuffer(pair[0]);
        m_Gpu.DestroyBuffer(pair[1]);
    }
    m_HalfSweeps.clear();
    m_Gpu.DestroyBuffer(m_ShiftUniform);
    m_Resources.clear();
    m_Gpu.DestroyTexture(m_SurfaceTexture);
    m_Gpu.DestroyTexture(m_OccupancyTexture);
    m_Gpu.DestroyTexture(m_VolumeTexture);
}

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
