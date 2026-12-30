// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "Audio/VehicleAudioSynth.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float32 kTau = 2.0f * std::numbers::pi_v<float32>;
constexpr size_t kDelayBufferSize = 16384u;
constexpr uint32 kDelayMask = static_cast<uint32>(kDelayBufferSize - 1u);
constexpr float32 kCylinderPower[6] = {1.0f, 0.72f, 0.89f, 0.78f, 1.12f, 0.68f};
constexpr float32 kCylinderTiming[6] = {0.019f, -0.039f, 0.035f, -0.011f, -0.026f, 0.021f};

float32 DecayCoeff(float32 seconds, float32 sampleRate) noexcept
{
    return std::exp(-1.0f / std::max(1.0f, seconds * sampleRate));
}

float32 SlewCoeff(float32 seconds, float32 sampleRate) noexcept
{
    return 1.0f - DecayCoeff(seconds, sampleRate);
}

float32 PoleCoeff(float32 hz, float32 sampleRate) noexcept
{
    return 1.0f - std::exp((-kTau * hz) / std::max(1.0f, sampleRate));
}

} // namespace

void VehicleAudioSynth::ResonanceFilter::Configure(float32 sampleRate, float32 frequencyHz, float32 qFactor) noexcept
{
    const float32 clampedFreq = std::clamp(frequencyHz, 20.0f, 0.45f * sampleRate);
    const float32 w = (clampedFreq * kTau) / std::max(1.0f, sampleRate);
    const float32 a = std::sin(w) / std::max(0.05f, 2.0f * qFactor);
    B = a / (1.0f + a);
    C = (2.0f * std::cos(w)) / (1.0f + a);
    D = (1.0f - a) / (1.0f + a);
    Reset();
}

void VehicleAudioSynth::ResonanceFilter::Reset() noexcept
{
    X1 = 0.0f;
    X2 = 0.0f;
    Y1 = 0.0f;
    Y2 = 0.0f;
}

float32 VehicleAudioSynth::ResonanceFilter::Process(float32 input) noexcept
{
    const float32 y = B * (input - X2) + C * Y1 - D * Y2;
    X2 = X1;
    X1 = input;
    Y2 = Y1;
    Y1 = y;
    return y;
}

VehicleAudioSynth::VehicleAudioSynth(uint32 sampleRate)
    : m_SampleRate(std::max(8000u, sampleRate))
    , m_DelayBuffer(kDelayBufferSize, 0.0f)
{
    Reset();
}

void VehicleAudioSynth::ConfigureFilters() noexcept
{
    const float32 sr = static_cast<float32>(m_SampleRate);
    m_DelayLeft = std::min<uint32>(static_cast<uint32>(std::lround(0.0467f * sr)), kDelayMask);
    m_DelayRight = std::min<uint32>(static_cast<uint32>(std::lround(0.0731f * sr)), kDelayMask);
    m_DelayTail = std::min<uint32>(static_cast<uint32>(std::lround(0.126f * sr)), kDelayMask);

    m_Shell.Configure(sr, 84.0f, 1.62f);
    m_Collector.Configure(sr, 184.0f, 1.45f);
    m_Bore.Configure(sr, 510.0f, 1.75f);
    m_Valves.Configure(sr, 1190.0f, 1.8f);
    m_Chest.Configure(sr, 128.0f, 1.6f);
    m_Plenum.Configure(sr, 260.0f, 0.96f);
    m_Overrun.Configure(sr, 368.0f, 2.2f);
    m_Wastegate.Configure(sr, 2860.0f, 0.87f);
    m_Rubber.Configure(sr, 1100.0f, 1.25f);
    m_Rattle.Configure(sr, 620.0f, 1.1f);
    m_StoneL.Configure(sr, 1860.0f, 4.0f);
    m_StoneR.Configure(sr, 1490.0f, 5.0f);

    m_MudFilter.Configure(sr, 310.0f, 2.4f);
    m_SnowFilter.Configure(sr, 2100.0f, 1.6f);
    m_SlushFilter.Configure(sr, 1250.0f, 1.2f);
    m_IceFilter.Configure(sr, 3650.0f, 3.8f);
    m_SandDryFilter.Configure(sr, 1650.0f, 0.9f);
    m_SandWetFilter.Configure(sr, 940.0f, 1.15f);
    m_GrassFilter.Configure(sr, 2450.0f, 1.35f);
    m_WaterFilter.Configure(sr, 1750.0f, 1.1f);
}

void VehicleAudioSynth::Reset()
{
    m_Target = {};
    m_HasTarget = false;
    m_LastGear = 1;
    m_Seed = 918273u;
    m_Cylinder = 0u;
    m_TimeSinceUpdate = 0.0f;

    m_Master = 0.0f;
    m_Gas = 0.0f;
    m_Rpm = 935.0f;
    m_Speed = 0.0f;
    m_Charge = 0.0f;
    m_Nitro = 0.0f;
    m_Squeal = 0.0f;
    m_Gravel = 0.0f;
    m_Spray = 0.0f;
    m_Road = 0.0f;
    m_Woods = 0.0f;
    m_SurfaceMud = 0.0f;
    m_SurfaceSnow = 0.0f;
    m_SurfaceSlush = 0.0f;
    m_SurfaceIce = 0.0f;
    m_SurfaceDrySand = 0.0f;
    m_SurfaceWetSand = 0.0f;
    m_SurfaceGrass = 0.0f;
    m_SurfaceWater = 0.0f;

    m_Phase = 0.0f;
    m_Turbine = 0.0f;
    m_Whine = 0.0f;
    m_Scrub = 0.0f;
    m_Late = 0.0f;
    m_PulseA = 0.0f;
    m_PulseB = 0.0f;
    m_Throat = 0.0f;
    m_Pipe = 0.0f;
    m_Hiss = 0.0f;
    m_Chamber = 0.0f;
    m_Intake = 0.0f;
    m_BackPressure = 0.0f;
    m_Spark = 0.0f;
    m_Release = 0.0f;
    m_Hit = 0.0f;
    m_Clunk = 0.0f;
    m_AirL = 0.0f;
    m_AirR = 0.0f;
    m_Spin = 0.0f;
    m_Hunt = 0.0f;
    m_Dc = 0.0f;
    m_Surge = 0.0f;
    m_FlutterPhase = 0.0f;
    m_DuctLow = 0.0f;
    m_DuctBand = 0.0f;
    m_KickL = 0.0f;
    m_KickR = 0.0f;
    m_SquelchPhase = 0.0f;
    m_WakeLow = 0.0f;
    m_CrustBurst = 0.0f;

    std::fill(m_DelayBuffer.begin(), m_DelayBuffer.end(), 0.0f);
    m_DelayCursor = 0u;
    ConfigureFilters();
}

void VehicleAudioSynth::SetFrame(const VehicleAudioFrame& frame)
{
    if (m_HasTarget && frame.Gear != m_LastGear)
        m_Clunk = 0.68f;
    if (frame.Lift > 0.1f)
        m_Release = std::max(m_Release, frame.Lift);
    if (frame.Audible && m_HasTarget && m_Target.Audible && frame.Lift > 0.38f && m_Target.Lift <= 0.38f)
    {
        m_Surge = std::min(1.0f, 1.6f * (frame.Lift - 0.3f));
        m_FlutterPhase = 0.71f;
    }
    if (frame.Audible && frame.AfterfireStrength > 0.0f && (!m_HasTarget || m_Target.AfterfireStrength <= 0.0f))
        m_Spark = 2.8f * frame.AfterfireStrength;
    if (frame.Impact > (m_HasTarget ? m_Target.Impact : 0.0f) + 0.08f)
        m_Hit = frame.Impact;

    m_LastGear = frame.Gear;
    m_Target = frame;
    m_HasTarget = true;
    m_TimeSinceUpdate = 0.0f;
}

float32 VehicleAudioSynth::NextNoise() noexcept
{
    return Hashing::PcgHashUnit(++m_Seed) * 2.0f - 1.0f;
}

void VehicleAudioSynth::RenderFrame(float32& outLeft, float32& outRight) noexcept
{
    if (!m_HasTarget)
    {
        outLeft = 0.0f;
        outRight = 0.0f;
        return;
    }

    const float32 sr = static_cast<float32>(m_SampleRate);
    m_TimeSinceUpdate += 1.0f / sr;
    const bool active = m_Target.Audible && (m_TimeSinceUpdate < 0.4f);
    if (!active && m_Master < 0.0001f)
    {
        outLeft = 0.0f;
        outRight = 0.0f;
        return;
    }

    const float32 speedNorm = std::clamp(m_Target.SpeedNormalized, 0.0f, 1.3f);
    const float32 rolling = Math::SmoothStep(0.017f, 0.24f, speedNorm);
    const float32 targetRpm = std::max(655.0f, m_Target.Rpm);
    const float32 targetLoad = Math::Clamp01(m_Target.Load);
    const float32 targetBoost = Math::Clamp01(m_Target.Boost);
    const float32 targetNitro = Math::Clamp01(m_Target.Nitro);
    const float32 targetWoods = Math::Clamp01(m_Target.AmbientEnclosure);
    const float32 wetDepth = std::max(0.0f, m_Target.PuddleDepth);
    const float32 slide = Math::Clamp01(m_Target.Skid);

    float32 skidWeight = 1.0f;
    float32 gravelTarget = 0.0f;
    float32 sprayTarget = 0.0f;
    float32 mudTarget = 0.0f;
    float32 snowTarget = 0.0f;
    float32 slushTarget = 0.0f;
    float32 iceTarget = 0.0f;
    float32 drySandTarget = 0.0f;
    float32 wetSandTarget = 0.0f;
    float32 grassTarget = 0.0f;
    float32 waterTarget = 0.0f;

    switch (m_Target.Surface)
    {
    case VehicleSurfaceKind::DryAsphalt:
        skidWeight = 1.0f;
        break;
    case VehicleSurfaceKind::DryDirtGravel:
        skidWeight = 0.32f;
        gravelTarget = rolling;
        break;
    case VehicleSurfaceKind::WetPuddle:
        skidWeight = 0.28f;
        sprayTarget = rolling * (0.65f + Math::Clamp01(wetDepth * 14.0f) * 0.75f);
        break;
    case VehicleSurfaceKind::Mud:
        skidWeight = 0.14f;
        mudTarget = rolling * (0.8f + 0.45f * slide);
        sprayTarget = rolling * 0.22f;
        break;
    case VehicleSurfaceKind::Snow:
        skidWeight = 0.22f;
        snowTarget = rolling * (0.75f + 0.5f * slide);
        break;
    case VehicleSurfaceKind::Slush:
        skidWeight = 0.20f;
        slushTarget = rolling * (0.75f + 0.45f * slide);
        sprayTarget = rolling * 0.42f;
        break;
    case VehicleSurfaceKind::Ice:
        skidWeight = 0.52f;
        iceTarget = rolling * (0.7f + 0.85f * slide);
        break;
    case VehicleSurfaceKind::DrySand:
        skidWeight = 0.16f;
        drySandTarget = rolling * (0.8f + 0.5f * slide);
        break;
    case VehicleSurfaceKind::WetSand:
        skidWeight = 0.24f;
        wetSandTarget = rolling * (0.8f + 0.4f * slide);
        sprayTarget = rolling * 0.18f;
        break;
    case VehicleSurfaceKind::GrassFoliage:
        skidWeight = 0.24f;
        grassTarget = rolling * (0.75f + 0.4f * slide);
        break;
    case VehicleSurfaceKind::ShallowWater:
        skidWeight = 0.10f;
        waterTarget = rolling * (0.9f + 0.45f * slide);
        sprayTarget = rolling * 0.85f;
        break;
    default:
        break;
    }

    const float32 targetSkid = rolling * slide * skidWeight;
    const float32 targetRoad = rolling * (0.18f + 0.36f * m_Target.Articulation + 0.27f * slide +
                                          0.31f * Math::SmoothStep(0.11f, 0.70f, speedNorm) +
                                          0.22f * m_Target.RumbleLow + 0.15f * m_Target.RumbleHigh);

    const float32 smooth = SlewCoeff(0.026f, sr);
    const float32 fast = SlewCoeff(0.012f, sr);
    const float32 coast = SlewCoeff(0.074f, sr);
    const float32 close = DecayCoeff(0.00103f, sr);
    const float32 burn = DecayCoeff(0.00057f, sr);
    const float32 pluck = DecayCoeff(0.006f, sr);
    const bool venting = active && (m_Target.Gear != 0) && (targetRpm > 1500.0f) &&
                         (targetLoad < 0.55f || m_Target.Lift > 0.3f);
    const float32 impactDecay = DecayCoeff(0.078f, sr);
    const float32 surgeDecay = DecayCoeff(venting ? 0.22f : 0.012f, sr);
    const float32 releaseDecay = DecayCoeff(0.142f, sr);
    const float32 strikeDecay = DecayCoeff(0.032f, sr);
    const float32 popDecay = DecayCoeff(0.009f, sr);
    const float32 dcPole = PoleCoeff(36.0f, sr);
    const float32 rumblePole = PoleCoeff(290.0f, sr);
    const float32 highPole = PoleCoeff(2750.0f, sr);
    const float32 hissPole = PoleCoeff(1350.0f, sr);
    const float32 windPole = PoleCoeff(218.0f, sr);
    const float32 wobblePole = PoleCoeff(8.0f, sr);
    const float32 wakePole = PoleCoeff(420.0f, sr);

    const float32 n = NextNoise();
    const float32 v = NextNoise();

    m_Master += ((active ? 1.0f : 0.0f) - m_Master) * fast;
    m_Gas += (targetLoad - m_Gas) * fast;
    m_Rpm += (targetRpm - m_Rpm) * smooth;
    m_Speed += (speedNorm - m_Speed) * smooth;
    m_Charge += (targetBoost - m_Charge) * coast;
    m_Nitro += (targetNitro - m_Nitro) * smooth;
    m_Squeal += (targetSkid - m_Squeal) * smooth;
    m_Gravel += (gravelTarget - m_Gravel) * smooth;
    m_Spray += (sprayTarget - m_Spray) * coast;
    m_Road += (targetRoad - m_Road) * fast;
    m_Woods += (targetWoods - m_Woods) * coast;
    m_SurfaceMud += (mudTarget - m_SurfaceMud) * smooth;
    m_SurfaceSnow += (snowTarget - m_SurfaceSnow) * smooth;
    m_SurfaceSlush += (slushTarget - m_SurfaceSlush) * smooth;
    m_SurfaceIce += (iceTarget - m_SurfaceIce) * smooth;
    m_SurfaceDrySand += (drySandTarget - m_SurfaceDrySand) * smooth;
    m_SurfaceWetSand += (wetSandTarget - m_SurfaceWetSand) * smooth;
    m_SurfaceGrass += (grassTarget - m_SurfaceGrass) * smooth;
    m_SurfaceWater += (waterTarget - m_SurfaceWater) * coast;

    m_Hunt += (n - m_Hunt) * wobblePole;
    m_Spin += (v - m_Spin) * rumblePole;

    const float32 rpm = m_Rpm * (1.0f + (0.56f + 0.34f * (1.0f - m_Gas)) * m_Hunt + 0.044f * m_Spin);
    m_Phase += rpm / (20.0f * sr);
    if (m_Phase >= 1.0f + kCylinderTiming[m_Cylinder] + m_Late)
    {
        m_Phase -= 1.0f;
        m_Cylinder = (m_Cylinder + 1u) % 6u;
        m_Late = n * (0.032f + 0.046f * (1.0f - m_Gas));
        const float32 pressure = kCylinderPower[m_Cylinder] * (0.94f + 0.29f * n + 0.17f * v);
        if (m_Gas < 0.08f && rpm > 3500.0f && v > 0.93f)
            m_Spark = 0.75f + 0.25f * n;
        if (m_Cylinder % 2u != 0u)
            m_PulseA += pressure;
        else
            m_PulseB += pressure;
    }

    m_PulseA *= burn;
    m_PulseB *= close;
    const float32 valves = m_PulseA + 0.66f * m_PulseB;
    m_Dc += (valves - m_Dc) * dcPole;
    const float32 pulse = valves - m_Dc + (0.59f * valves + 0.067f) * n;
    m_Throat += (pulse - m_Throat) * highPole;
    m_Pipe += (m_Throat - m_Pipe) * (rumblePole + 0.104f * m_Gas);
    const float32 bass = m_Shell.Process(m_Pipe);

    m_Chamber += (m_PulseA - 0.6f * m_PulseB - m_Chamber) * rumblePole;
    const float32 low = m_Chest.Process(m_Chamber);
    m_BackPressure += (m_Spin - m_BackPressure) * dcPole;
    const float32 breath = (m_Spin - m_BackPressure) * (0.63f + 2.0f * valves);
    const float32 collector = m_Collector.Process(m_Pipe + 0.47f * breath);
    m_Intake += (breath - m_Intake) * highPole;
    const float32 growl = m_Plenum.Process(m_Intake + 0.22f * m_Chamber);
    const float32 body = m_Bore.Process(m_Throat);
    const float32 rasp = m_Valves.Process(m_Throat);

    const float32 motor = (0.62f + 0.41f * m_Gas + 0.22f * m_Charge) *
                          (1.45f * bass + 2.42f * low + 0.76f * collector + 0.44f * body +
                           (0.091f + 0.26f * m_Gas) * rasp + 0.22f * m_Pipe);
    const float32 crank = ((m_Phase + static_cast<float32>(m_Cylinder)) * std::numbers::pi_v<float32>) / 3.0f;
    const float32 induction = (0.034f + 0.052f * m_Gas) * std::sin(2.0f * crank + 0.42f * std::sin(3.0f * crank)) +
                              (0.68f + 0.84f * m_Gas) * growl;

    m_Turbine = std::fmod(m_Turbine + (680.0f + 1820.0f * m_Charge + 150.0f * m_Spin) / sr, 1.0f);
    m_Whine = std::fmod(m_Whine + (m_Speed * 1320.0f) / sr, 1.0f);
    m_Scrub = std::fmod(m_Scrub + (710.0f + 238.0f * m_Squeal + 710.0f * m_Spin) / sr, 1.0f);
    const float32 wheelTone = m_Speed * (0.009f * std::sin(kTau * m_Whine) + 0.005f * std::sin(2.0f * kTau * m_Whine));
    const float32 whine = 0.013f * m_Charge * std::sin(kTau * m_Turbine);

    m_Release *= releaseDecay;
    m_Clunk *= strikeDecay;
    m_Hit *= impactDecay;
    m_Spark *= popDecay;
    const float32 pop = m_Overrun.Process(m_Spark * n) * 2.0f;
    const float32 airJet = m_Wastegate.Process(v);
    const float32 hissLevel = 0.22f * m_Release * (1.0f - 0.68f * m_Surge);
    float32 exhale = airJet * (hissLevel + 0.038f * m_Charge + 0.31f * m_Nitro);

    if (m_Surge > 0.0f)
    {
        m_Surge *= surgeDecay;
        const float32 flutterRate = 5.5f + 8.5f * m_Surge + 15.0f * m_Hunt;
        m_FlutterPhase = std::fmod(m_FlutterPhase + flutterRate / sr, 1.0f);
        const float32 puff = 0.5f + 0.5f * std::sin(kTau * m_FlutterPhase);
        const float32 f = (kTau / sr) * (430.0f + 380.0f * m_Surge);
        m_DuctLow += f * m_DuctBand;
        m_DuctBand += f * (v - m_DuctLow - 0.4f * m_DuctBand);
        exhale += m_Surge * puff * puff * (0.9f * m_DuctBand + 0.32f * m_DuctLow);
        if (m_Surge < 0.015f)
            m_Surge = 0.0f;
    }

    const float32 squeak = (0.13f * std::sin(kTau * m_Scrub) + 0.32f * m_Rubber.Process(n)) * m_Squeal;
    const float32 chassis = (m_Hit + 0.33f * m_Clunk + 0.078f * m_Road) * (m_Spin * 4.1f + 0.87f * m_Rattle.Process(n));

    m_AirL += (n - m_AirL) * windPole;
    m_AirR += (v - m_AirR) * windPole;
    m_Hiss += (v - m_Hiss) * hissPole;

    const float32 stoneRate = (m_Gravel * (39.0f + m_Speed * 130.0f + 80.0f * slide)) / sr;
    if (n > 1.0f - stoneRate)
        m_KickL += 0.28f + 0.7f * v * v;
    if (v > 1.0f - stoneRate)
        m_KickR += 0.28f + 0.7f * n * n;
    m_KickL *= pluck;
    m_KickR *= pluck;
    const float32 chipL = m_StoneL.Process(n * m_KickL);
    const float32 chipR = m_StoneR.Process(v * m_KickR);

    // Surface-specific multi-state tire/ground layers for all 11 states.
    m_SquelchPhase = std::fmod(m_SquelchPhase + (6.0f + 16.0f * m_Speed) / sr, 1.0f);
    const float32 squelchMod = 0.45f + 0.55f * std::sin(kTau * m_SquelchPhase);
    const float32 mudLayer = m_SurfaceMud * (0.95f * m_MudFilter.Process(n * squelchMod) + 0.16f * m_Spin);

    if (n > 1.0f - (m_SurfaceSnow * (18.0f + 95.0f * m_Speed) / sr))
        m_CrustBurst += 0.45f + 0.55f * std::abs(v);
    m_CrustBurst *= DecayCoeff(0.011f, sr);
    const float32 snowLayer = m_SurfaceSnow * (0.62f * m_SnowFilter.Process(n * (0.35f + m_CrustBurst)));
    const float32 slushLayer = m_SurfaceSlush * (0.48f * m_SlushFilter.Process(v) + 0.25f * m_Hiss);
    const float32 iceLayer = m_SurfaceIce * (0.92f * m_IceFilter.Process(n) + 0.18f * std::sin(kTau * m_Scrub * 3.1f));
    const float32 drySandLayer = m_SurfaceDrySand * (0.55f * m_SandDryFilter.Process(n));
    const float32 wetSandLayer = m_SurfaceWetSand * (0.52f * m_SandWetFilter.Process(v));
    const float32 grassLayer = m_SurfaceGrass * (0.44f * m_GrassFilter.Process(n));

    m_WakeLow += (v - m_WakeLow) * wakePole;
    const float32 waterLayer = m_SurfaceWater * (0.85f * m_WakeLow + 0.65f * m_WaterFilter.Process(n));

    const float32 tread = m_Road * (0.15f + 0.28f * m_Gravel) + m_Spray * 0.48f;
    const float32 surfaceMono = mudLayer + snowLayer + slushLayer + iceLayer + drySandLayer +
                                wetSandLayer + grassLayer + waterLayer;
    const float32 air = 1.34f * m_Speed * m_Speed + 0.32f * m_Road + 0.65f * m_Nitro;
    const float32 full = motor + induction + chassis + squeak + whine + wheelTone + exhale + pop + surfaceMono;

    const uint32 j = m_DelayCursor;
    const float32 echoL = m_DelayBuffer[(j - m_DelayLeft) & kDelayMask];
    const float32 echoR = m_DelayBuffer[(j - m_DelayRight) & kDelayMask];
    const float32 reflection = 0.16f + 0.25f * m_Woods;
    m_DelayBuffer[j] = full + m_DelayBuffer[(j - m_DelayTail) & kDelayMask] * 0.24f;
    m_DelayCursor = (j + 1u) & kDelayMask;

    const float32 sprayCrisp = m_Spray * 0.52f * m_WaterFilter.Process(v);
    const float32 mid = full + 0.62f * m_Hiss * tread + sprayCrisp;
    const float32 l = mid + air * m_AirL + 0.71f * chipL + tread * 0.27f * n + echoL * reflection;
    const float32 r = mid + air * m_AirR + 0.71f * chipR + tread * 0.27f * v + echoR * reflection;
    outLeft = m_Master * 0.82f * std::tanh(0.51f * l);
    outRight = m_Master * 0.82f * std::tanh(0.51f * r);
}

void VehicleAudioSynth::RenderStereoInterleaved(std::span<float32> interleavedOut)
{
    const size_t frames = interleavedOut.size() / 2u;
    for (size_t i = 0u; i < frames; ++i)
    {
        float32 l = 0.0f;
        float32 r = 0.0f;
        RenderFrame(l, r);
        interleavedOut[i * 2u] = l;
        interleavedOut[i * 2u + 1u] = r;
    }
}

void VehicleAudioSynth::RenderStereoPlanar(std::span<float32> leftOut, std::span<float32> rightOut)
{
    const size_t frames = std::min(leftOut.size(), rightOut.size());
    for (size_t i = 0u; i < frames; ++i)
        RenderFrame(leftOut[i], rightOut[i]);
}

} // namespace GameEngine::Audio
