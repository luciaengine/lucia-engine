// Acoustic scene, volumetric occlusion, and optional Steam Audio loader adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#include "Audio/AcousticScene.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace GameEngine::Audio
{
namespace
{

bool RayTriangleAnyHit(const Mathematics::Vector3& origin, const Mathematics::Vector3& dir,
                       float32 maxT, const Mathematics::Vector3& v0,
                       const Mathematics::Vector3& v1, const Mathematics::Vector3& v2,
                       float32& outT)
{
    const Mathematics::Vector3 e1 = v1 - v0;
    const Mathematics::Vector3 e2 = v2 - v0;
    const Mathematics::Vector3 pvec = Mathematics::Vector3::Cross(dir, e2);
    const float32 det = Mathematics::Vector3::Dot(e1, pvec);
    if (std::fabs(det) < 1.0e-8f)
        return false;

    const float32 invDet = 1.0f / det;
    const Mathematics::Vector3 tvec = origin - v0;
    const float32 u = Mathematics::Vector3::Dot(tvec, pvec) * invDet;
    if (u < 0.0f || u > 1.0f)
        return false;

    const Mathematics::Vector3 qvec = Mathematics::Vector3::Cross(tvec, e1);
    const float32 v = Mathematics::Vector3::Dot(dir, qvec) * invDet;
    if (v < 0.0f || u + v > 1.0f)
        return false;

    const float32 t = Mathematics::Vector3::Dot(e2, qvec) * invDet;
    if (t <= 1.0e-4f || t >= maxT - 1.0e-4f)
        return false;

    outT = t;
    return true;
}

void BuildOrthonormalBasis(const Mathematics::Vector3& forward, Mathematics::Vector3& outRight,
                           Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref =
        std::fabs(forward.y) < 0.9f ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
                                    : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = Mathematics::Vector3::Cross(ref, forward)
                   .NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = Mathematics::Vector3::Cross(forward, outRight)
                .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

} // namespace

AcousticScene::~AcousticScene()
{
    UnloadSteamAudio();
}

const char* AcousticScene::DefaultSteamAudioLibraryName()
{
#ifdef _WIN32
    return "phonon.dll";
#elif defined(__APPLE__)
    return "libphonon.dylib";
#else
    return "libphonon.so";
#endif
}

void AcousticScene::ClearGeometry()
{
    m_Materials.clear();
    m_Triangles.clear();
    m_Fingerprint = 0;
}

uint32 AcousticScene::AddMesh(std::span<const Mathematics::Vector3> vertices,
                              std::span<const uint32> indices,
                              const AcousticMaterial& material)
{
    const uint32 matIdx = static_cast<uint32>(m_Materials.size());
    m_Materials.push_back(material);

    for (size_t i = 0; i + 2u < indices.size(); i += 3u)
    {
        const uint32 i0 = indices[i + 0u];
        const uint32 i1 = indices[i + 1u];
        const uint32 i2 = indices[i + 2u];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
            continue;
        m_Triangles.push_back(Triangle{vertices[i0], vertices[i1], vertices[i2], matIdx});
    }
    RecomputeFingerprint();
    return matIdx;
}

void AcousticScene::RecomputeFingerprint()
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(m_Triangles.size()));
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(m_Materials.size()));
    for (const AcousticMaterial& m : m_Materials)
        h = Hashing::Fnv1a64Value(h, m);
    for (const Triangle& t : m_Triangles)
    {
        h = Hashing::Fnv1a64Value(h, t.V0.x);
        h = Hashing::Fnv1a64Value(h, t.V0.y);
        h = Hashing::Fnv1a64Value(h, t.V0.z);
        h = Hashing::Fnv1a64Value(h, t.V1.x);
        h = Hashing::Fnv1a64Value(h, t.V1.y);
        h = Hashing::Fnv1a64Value(h, t.V1.z);
        h = Hashing::Fnv1a64Value(h, t.V2.x);
        h = Hashing::Fnv1a64Value(h, t.V2.y);
        h = Hashing::Fnv1a64Value(h, t.V2.z);
        h = Hashing::Fnv1a64Value(h, t.MaterialIndex);
    }
    m_Fingerprint = h;
}

DirectAcousticPath AcousticScene::EvaluateDirectPath(const Mathematics::Vector3& source,
                                                       const Mathematics::Vector3& listener,
                                                       float32 sourceRadius,
                                                       uint32 rayCount) const
{
    DirectAcousticPath path;
    const Mathematics::Vector3 delta = source - listener;
    const float32 distSq = Mathematics::Vector3::Dot(delta, delta);
    if (distSq <= 1.0e-8f)
        return path;

    path.Distance = std::sqrt(distSq);
    // Physically motivated 3-band air absorption (low, mid, high).
    path.AirAbsorption.x = std::exp(-0.0002f * path.Distance);
    path.AirAbsorption.y = std::exp(-0.0012f * path.Distance);
    path.AirAbsorption.z = std::exp(-0.0055f * path.Distance);

    if (m_Triangles.empty() || rayCount == 0u)
        return path;

    const Mathematics::Vector3 mainDir = delta * (1.0f / path.Distance);
    Mathematics::Vector3 right{};
    Mathematics::Vector3 up{};
    BuildOrthonormalBasis(mainDir, right, up);

    const uint32 samples = std::clamp(rayCount, 1u, 64u);
    uint32 unoccluded = 0u;
    Mathematics::Vector3 transSum{};
    constexpr float32 kGoldenAngle = 2.39996323f;

    for (uint32 i = 0; i < samples; ++i)
    {
        Mathematics::Vector3 target = source;
        if (i > 0u && sourceRadius > 0.0f)
        {
            const float32 r =
                sourceRadius * std::sqrt((static_cast<float32>(i) + 0.5f) / static_cast<float32>(samples));
            const float32 theta = static_cast<float32>(i) * kGoldenAngle;
            target = source + right * (r * std::cos(theta)) + up * (r * std::sin(theta));
        }

        const Mathematics::Vector3 rayDelta = target - listener;
        const float32 rayDist = rayDelta.Length();
        if (rayDist <= 1.0e-6f)
        {
            ++unoccluded;
            transSum.x += 1.0f;
            transSum.y += 1.0f;
            transSum.z += 1.0f;
            continue;
        }
        const Mathematics::Vector3 rayDir = rayDelta * (1.0f / rayDist);

        float32 bestT = rayDist;
        int32 hitMat = -1;
        for (const Triangle& tri : m_Triangles)
        {
            float32 t = 0.0f;
            if (RayTriangleAnyHit(listener, rayDir, bestT, tri.V0, tri.V1, tri.V2, t))
            {
                bestT = t;
                hitMat = static_cast<int32>(tri.MaterialIndex);
            }
        }
        if (hitMat < 0)
        {
            ++unoccluded;
            transSum.x += 1.0f;
            transSum.y += 1.0f;
            transSum.z += 1.0f;
        }
        else
        {
            const AcousticMaterial& mat = m_Materials[static_cast<size_t>(hitMat)];
            transSum.x += Math::Clamp01(mat.TransmissionLow);
            transSum.y += Math::Clamp01(mat.TransmissionMid);
            transSum.z += Math::Clamp01(mat.TransmissionHigh);
        }
    }

    const float32 invSamples = 1.0f / static_cast<float32>(samples);
    path.Occlusion = static_cast<float32>(unoccluded) * invSamples;
    path.Transmission = transSum * invSamples;
    return path;
}

RoomReverbEstimate AcousticScene::EvaluateRoomReverb(const Mathematics::Vector3& listenerPosition,
                                                       uint32 rayCount,
                                                       float32 maxRayDistance) const
{
    RoomReverbEstimate est{};
    if (m_Triangles.empty() || rayCount == 0u || maxRayDistance <= 0.0f)
        return est;

    const uint32 samples = std::clamp(rayCount, 4u, 64u);
    constexpr float32 kGoldenAngle = 2.39996323f;

    uint32 hitCount = 0u;
    float32 distanceSum = 0.0f;
    float32 absorptionSum = 0.0f;

    for (uint32 i = 0; i < samples; ++i)
    {
        const float32 y = 1.0f - (2.0f * (static_cast<float32>(i) + 0.5f) / static_cast<float32>(samples));
        const float32 radiusAtY = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float32 theta = kGoldenAngle * static_cast<float32>(i);
        const Mathematics::Vector3 dir{
            std::cos(theta) * radiusAtY,
            y,
            std::sin(theta) * radiusAtY,
        };

        float32 bestT = maxRayDistance;
        int32 hitMat = -1;
        for (const Triangle& tri : m_Triangles)
        {
            float32 t = 0.0f;
            if (RayTriangleAnyHit(listenerPosition, dir, bestT, tri.V0, tri.V1, tri.V2, t))
            {
                bestT = t;
                hitMat = static_cast<int32>(tri.MaterialIndex);
            }
        }

        if (hitMat >= 0)
        {
            ++hitCount;
            distanceSum += bestT;
            const AcousticMaterial& mat = m_Materials[static_cast<size_t>(hitMat)];
            absorptionSum += Math::Clamp01(mat.Absorption);
        }
    }

    if (hitCount == 0u)
        return est;

    est.EnclosureRatio = static_cast<float32>(hitCount) / static_cast<float32>(samples);
    est.MeanFreePathMeters = distanceSum / static_cast<float32>(hitCount);
    const float32 meanAbsorption = absorptionSum / static_cast<float32>(hitCount);

    const float32 sizeNorm = Math::Clamp01(est.MeanFreePathMeters / std::max(4.0f, maxRayDistance * 0.75f));
    est.RoomSize = 0.15f + 0.80f * sizeNorm;
    est.Damping = std::clamp(0.15f + meanAbsorption * 0.75f, 0.10f, 0.90f);
    est.WetMix = Math::Clamp01(est.EnclosureRatio * (0.18f + 0.37f * (1.0f - meanAbsorption * 0.5f)));
    return est;
}

bool AcousticScene::TryLoadSteamAudio(const std::filesystem::path& libraryOverride)
{
    UnloadSteamAudio();
    const std::filesystem::path path = libraryOverride.empty()
                                           ? std::filesystem::path(DefaultSteamAudioLibraryName())
                                           : libraryOverride;
#ifdef _WIN32
    m_PhononLibrary = static_cast<void*>(LoadLibraryW(path.c_str()));
    if (m_PhononLibrary == nullptr)
        return false;
    const void* sym = reinterpret_cast<const void*>(
        GetProcAddress(static_cast<HMODULE>(m_PhononLibrary), "iplContextCreate"));
#else
    m_PhononLibrary = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (m_PhononLibrary == nullptr)
        return false;
    const void* sym = dlsym(m_PhononLibrary, "iplContextCreate");
#endif
    if (sym == nullptr)
    {
        UnloadSteamAudio();
        return false;
    }
    return true;
}

void AcousticScene::UnloadSteamAudio()
{
    if (m_PhononLibrary == nullptr)
        return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(m_PhononLibrary));
#else
    dlclose(m_PhononLibrary);
#endif
    m_PhononLibrary = nullptr;
}

// ── Schroeder/FDN stereo reverb ────────────────────────────────────────────

ReverbProcessor::ReverbProcessor(uint32 sampleRate)
    : m_SampleRate(std::max(8000u, sampleRate))
{
    const float32 scale = static_cast<float32>(m_SampleRate) / 44100.0f;
    static constexpr uint32 kCombDelaysL[4] = {1116u, 1188u, 1277u, 1356u};
    static constexpr uint32 kCombDelaysR[4] = {1139u, 1211u, 1300u, 1379u};
    static constexpr uint32 kAllpassDelaysL[2] = {556u, 441u};
    static constexpr uint32 kAllpassDelaysR[2] = {579u, 464u};

    for (size_t i = 0; i < 4u; ++i)
    {
        m_CombsL[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kCombDelaysL[i]) * scale)),
            0.0f);
        m_CombsR[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kCombDelaysR[i]) * scale)),
            0.0f);
    }
    for (size_t i = 0; i < 2u; ++i)
    {
        m_AllpassL[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kAllpassDelaysL[i]) * scale)),
            0.0f);
        m_AllpassR[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kAllpassDelaysR[i]) * scale)),
            0.0f);
    }
    SetParameters(0.65f, 0.35f, 0.25f);
}

void ReverbProcessor::SetParameters(float32 roomSize, float32 damping, float32 wetMix)
{
    m_Feedback = 0.70f + Math::Clamp01(roomSize) * 0.25f;
    m_Damping = std::clamp(damping, 0.0f, 0.95f) * 0.45f;
    m_WetMix = Math::Clamp01(wetMix);
}

void ReverbProcessor::Reset()
{
    for (auto& c : m_CombsL)
    {
        std::fill(c.Buffer.begin(), c.Buffer.end(), 0.0f);
        c.Index = 0u;
        c.FilterStore = 0.0f;
    }
    for (auto& c : m_CombsR)
    {
        std::fill(c.Buffer.begin(), c.Buffer.end(), 0.0f);
        c.Index = 0u;
        c.FilterStore = 0.0f;
    }
    for (auto& a : m_AllpassL)
    {
        std::fill(a.Buffer.begin(), a.Buffer.end(), 0.0f);
        a.Index = 0u;
    }
    for (auto& a : m_AllpassR)
    {
        std::fill(a.Buffer.begin(), a.Buffer.end(), 0.0f);
        a.Index = 0u;
    }
}

void ReverbProcessor::ProcessStereoBlock(std::span<const float32> monoInput,
                                           std::span<float32> leftOut,
                                           std::span<float32> rightOut)
{
    const size_t n = std::min({monoInput.size(), leftOut.size(), rightOut.size()});
    const float32 dryMix = 1.0f - m_WetMix;
    const float32 damp1 = m_Damping;
    const float32 damp2 = 1.0f - damp1;

    auto processChannel = [&](float32 input, std::array<CombFilter, 4>& combs,
                              std::array<AllpassFilter, 2>& allpasses) -> float32 {
        float32 acc = 0.0f;
        const float32 scaledIn = input * 0.12f;
        for (CombFilter& c : combs)
        {
            const float32 out = c.Buffer[c.Index];
            c.FilterStore = out * damp2 + c.FilterStore * damp1;
            if (std::fabs(c.FilterStore) < 1.0e-18f)
                c.FilterStore = 0.0f;
            c.Buffer[c.Index] = scaledIn + c.FilterStore * m_Feedback;
            c.Index = (c.Index + 1u) % c.Buffer.size();
            acc += out;
        }
        for (AllpassFilter& a : allpasses)
        {
            const float32 bufOut = a.Buffer[a.Index];
            const float32 out = -acc + bufOut;
            a.Buffer[a.Index] = acc + bufOut * 0.5f;
            a.Index = (a.Index + 1u) % a.Buffer.size();
            acc = out;
        }
        return acc;
    };

    for (size_t i = 0; i < n; ++i)
    {
        const float32 in = monoInput[i];
        const float32 wetL = processChannel(in, m_CombsL, m_AllpassL);
        const float32 wetR = processChannel(in, m_CombsR, m_AllpassR);
        leftOut[i] = in * dryMix + wetL * m_WetMix;
        rightOut[i] = in * dryMix + wetR * m_WetMix;
    }
}

} // namespace GameEngine::Audio
