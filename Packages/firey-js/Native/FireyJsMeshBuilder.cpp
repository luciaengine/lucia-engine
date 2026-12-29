#include "FireyJsMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "FireyJsSimulation.h"
#include "FireyJsThermal.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace GameEngine::FireyJs
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v) noexcept
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

Vertex MakeVertex(const Mathematics::Vector3& pos,
                  const Mathematics::Vector3& normal,
                  float u,
                  float v) noexcept
{
    Vertex vert{};
    vert.Position[0] = pos.x;
    vert.Position[1] = pos.y;
    vert.Position[2] = pos.z;
    vert.Normal[0] = normal.x;
    vert.Normal[1] = normal.y;
    vert.Normal[2] = normal.z;
    vert.TexCoords[0] = u;
    vert.TexCoords[1] = v;
    vert.Tangent[0] = 1.0f;
    vert.Tangent[1] = 0.0f;
    vert.Tangent[2] = 0.0f;
    vert.Tangent[3] = 1.0f;
    return vert;
}

void AppendRevolution(Mesh& mesh,
                      int32_t radialSegs,
                      int32_t heightSegs,
                      auto&& radiusAndOffset)
{
    const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
    const int32_t cols = radialSegs + 1;
    for (int32_t iy = 0; iy <= heightSegs; ++iy)
    {
        const float v = static_cast<float>(iy) / static_cast<float>(heightSegs);
        for (int32_t ix = 0; ix <= radialSegs; ++ix)
        {
            const float u = static_cast<float>(ix) / static_cast<float>(radialSegs);
            const float angle = u * kTau;
            Mathematics::Vector3 p{};
            radiusAndOffset(u, v, angle, p);
            mesh.Vertices.push_back(MakeVertex(p, {0.0f, 1.0f, 0.0f}, u, v));
        }
    }

    for (int32_t iy = 0; iy < heightSegs; ++iy)
    {
        for (int32_t ix = 0; ix < radialSegs; ++ix)
        {
            const uint32_t i0 = base + static_cast<uint32_t>(iy * cols + ix);
            const uint32_t i1 = i0 + 1u;
            const uint32_t i2 = i0 + static_cast<uint32_t>(cols);
            const uint32_t i3 = i2 + 1u;
            mesh.Indices.push_back(i0);
            mesh.Indices.push_back(i2);
            mesh.Indices.push_back(i1);
            mesh.Indices.push_back(i1);
            mesh.Indices.push_back(i2);
            mesh.Indices.push_back(i3);
        }
    }
}

void AppendBox(Mesh& mesh,
               const Mathematics::Vector3& center,
               const Mathematics::Vector3& halfExtents)
{
    const float hx = halfExtents.x;
    const float hy = halfExtents.y;
    const float hz = halfExtents.z;

    const Mathematics::Vector3 p000(center.x - hx, center.y - hy, center.z - hz);
    const Mathematics::Vector3 p100(center.x + hx, center.y - hy, center.z - hz);
    const Mathematics::Vector3 p110(center.x + hx, center.y + hy, center.z - hz);
    const Mathematics::Vector3 p010(center.x - hx, center.y + hy, center.z - hz);
    const Mathematics::Vector3 p001(center.x - hx, center.y - hy, center.z + hz);
    const Mathematics::Vector3 p101(center.x + hx, center.y - hy, center.z + hz);
    const Mathematics::Vector3 p111(center.x + hx, center.y + hy, center.z + hz);
    const Mathematics::Vector3 p011(center.x - hx, center.y + hy, center.z + hz);

    auto pushQuad = [&](const Mathematics::Vector3& a,
                        const Mathematics::Vector3& b,
                        const Mathematics::Vector3& c,
                        const Mathematics::Vector3& d,
                        const Mathematics::Vector3& n) {
        const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
        mesh.Vertices.push_back(MakeVertex(a, n, 0.0f, 0.0f));
        mesh.Vertices.push_back(MakeVertex(b, n, 1.0f, 0.0f));
        mesh.Vertices.push_back(MakeVertex(c, n, 1.0f, 1.0f));
        mesh.Vertices.push_back(MakeVertex(d, n, 0.0f, 1.0f));
        mesh.Indices.push_back(base + 0u);
        mesh.Indices.push_back(base + 1u);
        mesh.Indices.push_back(base + 2u);
        mesh.Indices.push_back(base + 0u);
        mesh.Indices.push_back(base + 2u);
        mesh.Indices.push_back(base + 3u);
    };

    pushQuad(p011, p111, p110, p010, { 0.0f,  1.0f,  0.0f});
    pushQuad(p000, p100, p101, p001, { 0.0f, -1.0f,  0.0f});
    pushQuad(p001, p101, p111, p011, { 0.0f,  0.0f,  1.0f});
    pushQuad(p100, p000, p010, p110, { 0.0f,  0.0f, -1.0f});
    pushQuad(p101, p100, p110, p111, { 1.0f,  0.0f,  0.0f});
    pushQuad(p000, p001, p011, p010, {-1.0f,  0.0f,  0.0f});
}

void BuildFlameVolume(Mesh& mesh,
                      const Components::FireyEffect& comp,
                      const FireyScenePreset& preset,
                      int32_t radialSegs,
                      int32_t heightSegs,
                      float thermalScale)
{
    const float radius = std::max(0.01f, comp.Width * 0.5f);
    const float height = std::max(0.02f, comp.Height * (0.35f + 0.65f * thermalScale));
    const float phase = SampleRandom01(comp.Seed + 173u) * kTau;

    WindHistory wind(true);
    wind.Begin(0.0, comp.WindX * 0.085f, comp.WindZ * 0.085f);
    wind.Begin(std::max(0.01, static_cast<double>(comp.TimeSeconds)), comp.WindX * 0.085f, comp.WindZ * 0.085f);

    if (comp.IncludeHardware)
    {
        AppendRevolution(mesh, std::max(10, radialSegs), 3, [&](float /*u*/, float v, float angle, Mathematics::Vector3& out) {
            const float r = radius * (0.78f + 0.24f * v);
            const float y = -0.14f * radius + v * 0.18f * radius;
            out = {std::cos(angle) * r, y, std::sin(angle) * r};
        });
    }

    const int32_t tongueCount = (preset.Kind == FireyEmitterKind::Wick || preset.Kind == FireyEmitterKind::Spark) ? 1 : 3;
    for (int32_t t = 0; t < tongueCount; ++t)
    {
        const float tFrac = static_cast<float>(t) / static_cast<float>(tongueCount);
        const float tAngle = tFrac * kTau + phase * 0.3f;
        const float offsetR = (tongueCount == 1) ? 0.0f : radius * 0.24f;
        const float baseX = std::cos(tAngle) * offsetR;
        const float baseZ = std::sin(tAngle) * offsetR;
        const float localHeight = height * (t == 0 ? 1.0f : (0.72f + 0.18f * SampleRandom01(comp.Seed + static_cast<uint32_t>(t * 97))));
        const float localRadius = radius * (t == 0 ? 0.72f : 0.46f);

        AppendRevolution(mesh, radialSegs, heightSegs, [&](float /*u*/, float v, float angle, Mathematics::Vector3& out) {
            const float age = v * 0.528f / std::max(0.2f, preset.Speed);
            const float gust = GustFactor(comp.TimeSeconds, age, phase + static_cast<float>(t) * 1.9f);
            const WindSample w = wind.Over(age);
            const float bend = v * v;
            const float flutter = 1.0f + 0.16f * std::sin(angle * 3.0f + v * 7.5f - comp.TimeSeconds * 5.2f + phase) * v;
            const float taper = std::pow(std::max(0.0f, 1.0f - v), 0.72f) * (0.42f + 0.58f * std::sin(std::min(1.0f, v * 1.25f) * 2.2f));
            const float r = std::max(0.002f, localRadius * taper * flutter);
            const float swirlX = std::sin(v * 5.4f + comp.TimeSeconds * 3.6f + tAngle) * localRadius * 0.18f * v;
            const float swirlZ = std::cos(v * 4.8f + comp.TimeSeconds * 3.1f + tAngle) * localRadius * 0.18f * v;
            out.x = baseX + std::cos(angle) * r + swirlX + w.X * gust * height * 0.85f * bend;
            out.y = v * localHeight;
            out.z = baseZ + std::sin(angle) * r + swirlZ + w.Z * gust * height * 0.85f * bend;
        });
    }

    // Add deterministic spark shards around wood/arc/magic emitters.
    const int32_t sparkCount = std::clamp(static_cast<int32_t>(std::round(preset.Sparks * comp.Sparks * 0.12f)), 0, 12);
    for (int32_t s = 0; s < sparkCount; ++s)
    {
        const SplitEvent ev = ComputeSplitEvent(comp.Seed, s, preset.Kind, preset.Id);
        if (ev.Strength <= 0.01f)
            continue;
        const float halfSize = std::max(0.008f, radius * 0.045f);
        const float sy = (ev.Y + std::fmod(comp.TimeSeconds * 0.55f + static_cast<float>(s) * 0.17f, 1.0f)) * height * 0.9f;
        AppendBox(mesh,
                  {ev.X * radius * 2.0f + comp.WindX * 0.05f * sy, sy, ev.Z * radius * 2.0f + comp.WindZ * 0.05f * sy},
                  {halfSize, halfSize * 1.4f, halfSize});
    }
}

void BuildThrusterPlume(Mesh& mesh,
                        const Components::FireyEffect& comp,
                        const FireyScenePreset& preset,
                        int32_t radialSegs,
                        int32_t heightSegs)
{
    const float radius = std::max(0.15f, comp.Width * 0.22f);
    const float plumeLen = std::max(0.4f, comp.Height * (0.45f + 0.55f * comp.Intensity));
    const bool isHall = (preset.Kind == FireyEmitterKind::Hall);
    const bool isVacuum = (preset.Kind == FireyEmitterKind::Vacuum);
    const float diamonds = (preset.Kind == FireyEmitterKind::Afterburner) ? 5.0f
                         : (preset.Kind == FireyEmitterKind::Methalox ? 4.0f : 0.0f);

    if (comp.IncludeHardware)
    {
        const float nozzleLen = radius * (isHall ? 1.4f : (isVacuum ? 2.6f : 2.1f));
        AppendRevolution(mesh, radialSegs, 8, [&](float /*u*/, float v, float angle, Mathematics::Vector3& out) {
            const float bell = isHall
                ? radius * (0.85f + 0.15f * v)
                : radius * (0.36f + 0.64f * std::pow(v, 0.72f));
            out = {std::cos(angle) * bell, -nozzleLen * (1.0f - v), std::sin(angle) * bell};
        });
    }

    const float pressureExpand = isVacuum ? (1.0f + (1.0f - comp.AmbientPressure) * 1.45f) : (1.0f + 0.3f * (1.0f - comp.AmbientPressure));
    AppendRevolution(mesh, radialSegs, heightSegs, [&](float /*u*/, float v, float angle, Mathematics::Vector3& out) {
        const float diamondWave = (diamonds > 0.0f)
            ? (1.0f + 0.18f * std::sin(v * kTau * diamonds - comp.TimeSeconds * 18.0f) * (1.0f - v))
            : 1.0f;
        const float profile = isHall
            ? (0.95f + 0.42f * v) * (1.0f - 0.55f * v * v)
            : (isVacuum ? (0.92f + pressureExpand * std::pow(v, 0.55f)) * (1.0f - 0.55f * v * v)
                        : (0.92f - 0.68f * v) * diamondWave);
        const float r = std::max(0.01f, radius * profile);
        out = {std::cos(angle) * r, v * plumeLen, std::sin(angle) * r};
    });
}

void BuildMoltenSurface(Mesh& mesh,
                        const Components::FireyEffect& comp,
                        const FireyScenePreset& preset,
                        int32_t segs,
                        const FireyThermalState& thermal)
{
    const float halfW = std::max(0.4f, comp.Width * 0.5f);
    const float heightAmp = std::max(0.08f, comp.Height * 0.35f);
    const int32_t grid = std::clamp(segs, 10, 36);
    const uint32_t base = static_cast<uint32_t>(mesh.Vertices.size());
    const int32_t stride = grid + 1;
    const bool isAsh = (preset.Kind == FireyEmitterKind::Pyroclastic);
    const float flowActivity = isAsh ? 1.0f : (0.15f + 0.85f * thermal.Liquid);

    for (int32_t j = 0; j <= grid; ++j)
    {
        const float vz = static_cast<float>(j) / static_cast<float>(grid);
        const float z = (vz * 2.0f - 1.0f) * halfW;
        for (int32_t i = 0; i <= grid; ++i)
        {
            const float ux = static_cast<float>(i) / static_cast<float>(grid);
            const float x = (ux * 2.0f - 1.0f) * halfW;
            const float radial = std::hypot(ux * 2.0f - 1.0f, vz * 2.0f - 1.0f);
            float y = 0.0f;
            if (isAsh)
            {
                const float dome = std::max(0.0f, 1.0f - radial * 0.82f);
                const float billow = 0.25f * std::sin(x * 1.9f + comp.TimeSeconds * 1.4f) * std::cos(z * 1.7f - comp.TimeSeconds * 1.1f);
                y = heightAmp * (dome * dome * 2.4f + std::max(0.0f, billow) * dome);
            }
            else
            {
                const float bank = SmoothStep(0.65f, 1.05f, radial) * heightAmp * 1.15f;
                const float wave = (std::sin(x * 2.3f - comp.TimeSeconds * 1.8f * flowActivity) +
                                    0.6f * std::cos(z * 2.7f + comp.TimeSeconds * 1.3f * flowActivity)) * 0.22f * heightAmp;
                const float crustRidge = thermal.Crust * 0.14f * heightAmp *
                    std::sin(x * 5.2f + z * 3.1f + static_cast<float>(comp.Seed % 19u));
                y = bank + wave + crustRidge + heightAmp * 0.25f;
            }
            mesh.Vertices.push_back(MakeVertex({x, y, z}, {0.0f, 1.0f, 0.0f}, ux, vz));
        }
    }

    for (int32_t j = 0; j < grid; ++j)
    {
        for (int32_t i = 0; i < grid; ++i)
        {
            const uint32_t i0 = base + static_cast<uint32_t>(j * stride + i);
            const uint32_t i1 = i0 + 1u;
            const uint32_t i2 = i0 + static_cast<uint32_t>(stride);
            const uint32_t i3 = i2 + 1u;
            mesh.Indices.push_back(i0);
            mesh.Indices.push_back(i2);
            mesh.Indices.push_back(i1);
            mesh.Indices.push_back(i1);
            mesh.Indices.push_back(i2);
            mesh.Indices.push_back(i3);
        }
    }
}

void BuildMetalwork(Mesh& mesh,
                    const Components::FireyEffect& comp,
                    const FireyScenePreset& preset,
                    int32_t radialSegs,
                    int32_t heightSegs)
{
    const float width = std::max(0.2f, comp.Width);
    const float height = std::max(0.15f, comp.Height);

    if (comp.IncludeHardware)
    {
        // Forge / anvil / crucible base block
        AppendBox(mesh, {0.0f, 0.14f * height, 0.0f}, {0.5f * width, 0.14f * height, 0.35f * width});
        // Heated billet strip sampled from 1D thermal conduction
        FireyThermalStrip strip(static_cast<FireyThermalMaterial>(comp.ThermalMaterial), 16, 0.1f, 0.42f);
        std::vector<float> power(16, 0.0f);
        std::vector<float> cooling(16, comp.Cooling);
        for (size_t i = 0; i < 16; ++i)
        {
            const float u = static_cast<float>(i) / 15.0f;
            power[i] = comp.HeatInput * SmoothStep(0.22f, 0.85f, u);
        }
        strip.Step(std::min(12.0f, comp.TimeSeconds), power, cooling);
        const auto& heat = strip.Heat();
        for (size_t i = 0; i < 16; ++i)
        {
            const float u = static_cast<float>(i) / 15.0f;
            const float x = (u - 0.5f) * width * 0.9f;
            const float puff = 1.0f + 0.35f * heat[i];
            AppendBox(mesh, {x, 0.34f * height, 0.0f}, {width * 0.026f, 0.045f * height * puff, width * 0.06f * puff});
        }
    }

    BuildFlameVolume(mesh, comp, preset, radialSegs, heightSegs, 0.65f + 0.35f * comp.HeatInput);
}

} // namespace

uint64_t HashFireyComponent(const Components::FireyEffect& comp)
{
    Components::FireyEffect clean = comp;
    SanitizeFireyComponent(clean);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.Seed);
    h = Hashing::HashCombine(h, clean.Scene);
    h = Hashing::HashCombine(h, clean.Palette);
    h = Hashing::HashCombine(h, clean.Quality);
    h = Hashing::HashCombine(h, clean.ThermalMaterial);
    h = HashFloatBits(h, clean.Width);
    h = HashFloatBits(h, clean.Height);
    h = HashFloatBits(h, clean.Intensity);
    h = HashFloatBits(h, clean.Smoke);
    h = HashFloatBits(h, clean.Sparks);
    h = HashFloatBits(h, clean.WindX);
    h = HashFloatBits(h, clean.WindZ);
    h = HashFloatBits(h, clean.AmbientPressure);
    h = HashFloatBits(h, clean.HeatInput);
    h = HashFloatBits(h, clean.Cooling);
    h = HashFloatBits(h, clean.Oxygen);
    h = HashFloatBits(h, clean.TimeSeconds);
    h = HashFloatBits(h, clean.AudioGain);
    h = HashFloatBits(h, clean.DistanceMeters);
    h = HashFloatBits(h, clean.Pan);
    h = Hashing::HashCombine(h, clean.Lit ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.IncludeHardware ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.Revision);
    return h == 0u ? 1u : h;
}

FireyCpuMesh BuildFireyMesh(const Components::FireyEffect& comp)
{
    Components::FireyEffect clean = comp;
    SanitizeFireyComponent(clean);

    const FireyScenePreset& preset = GetFireyScenePreset(static_cast<FireySceneId>(clean.Scene));
    const FireyPalette& palette = GetFireyPalette(static_cast<FireyPaletteId>(clean.Palette));
    const FireyQualitySpec& qSpec = GetFireyQuality(static_cast<FireyQuality>(clean.Quality));

    FireyThermalBody body(static_cast<FireyThermalMaterial>(clean.ThermalMaterial),
                          static_cast<int32_t>(clean.Seed),
                          0.2f);
    body.Step(std::min(20.0f, clean.TimeSeconds),
              clean.Lit ? clean.HeatInput : 0.0f,
              clean.Cooling,
              clean.Oxygen);
    const FireyThermalState& thermal = body.State();

    const int32_t radialSegs = std::clamp(qSpec.Slices / 2, 8, 28);
    const int32_t heightSegs = std::clamp(qSpec.Slices / 2, 8, 28);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "FireyJs_" + std::string(preset.Key);

    switch (preset.Kind)
    {
    case FireyEmitterKind::Afterburner:
    case FireyEmitterKind::Methalox:
    case FireyEmitterKind::Vacuum:
    case FireyEmitterKind::Hall:
        BuildThrusterPlume(*mesh, clean, preset, radialSegs, heightSegs);
        break;
    case FireyEmitterKind::Lava:
    case FireyEmitterKind::Pyroclastic:
        BuildMoltenSurface(*mesh, clean, preset, radialSegs, thermal);
        break;
    case FireyEmitterKind::Metalwork:
        BuildMetalwork(*mesh, clean, preset, radialSegs, heightSegs);
        break;
    default:
    {
        const float energy = clean.Lit ? (0.35f + 0.65f * clean.Intensity) : 0.12f;
        BuildFlameVolume(*mesh, clean, preset, radialSegs, heightSegs, energy);
        break;
    }
    }

    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(*mesh);
    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    const Mathematics::Vector3 thermalRgb = SampleThermalStateColor(thermal);
    const bool useThermalColor = (preset.Kind == FireyEmitterKind::Lava ||
                                  preset.Kind == FireyEmitterKind::Metalwork);
    const Mathematics::Vector3 rawColor = useThermalColor
        ? thermalRgb
        : Mathematics::Vector3(
              palette.Body.x * 0.22f + palette.Core.x * 0.08f,
              palette.Body.y * 0.22f + palette.Core.y * 0.08f,
              palette.Body.z * 0.22f + palette.Core.z * 0.08f);

    FireyCpuMesh out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashFireyComponent(clean);
    out.BaseColor = {
        std::clamp(rawColor.x, 0.02f, 1.0f),
        std::clamp(rawColor.y, 0.02f, 1.0f),
        std::clamp(rawColor.z, 0.02f, 1.0f),
        1.0f,
    };
    out.Roughness = (preset.Kind == FireyEmitterKind::Lava) ? (0.35f + 0.55f * thermal.Crust) : 0.42f;
    out.Metallic = (preset.Kind == FireyEmitterKind::Metalwork) ? 0.68f : 0.05f;
    out.DoubleSided = (preset.Kind == FireyEmitterKind::Lava ||
                       preset.Kind == FireyEmitterKind::Pyroclastic);
    return out;
}

} // namespace GameEngine::FireyJs
