#include "WebAudioEngine.h"

#include "Logger/Logger.h"

#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

float ClampFinite(float v, float fallback)
{
    return std::isfinite(v) ? v : fallback;
}

float SampleBufferChannel(const std::vector<float>& channelData, double pos, uint32_t loopStartSample,
                          uint32_t loopEndSample, bool loop)
{
    const uint32_t len = static_cast<uint32_t>(channelData.size());
    if (len == 0)
        return 0.0f;
    if (loop)
    {
        const uint32_t ls = std::min(loopStartSample, len - 1);
        const uint32_t le = (loopEndSample > ls && loopEndSample <= len) ? loopEndSample : len;
        const double loopLen = static_cast<double>(le - ls);
        const double ld = static_cast<double>(le);
        if (pos >= ld)
        {
            if (pos < ld + loopLen * 2.0)
            {
                do
                {
                    pos -= loopLen;
                } while (pos >= ld);
            }
            else
            {
                pos = static_cast<double>(ls) + std::fmod(pos - static_cast<double>(ls), loopLen);
            }
        }
    }
    if (pos < 0.0 || pos >= static_cast<double>(len))
        return 0.0f;
    const uint32_t i0 = static_cast<uint32_t>(pos);
    const uint32_t i1 = (i0 + 1 < len) ? (i0 + 1) : (loop ? loopStartSample : i0);
    const float frac = static_cast<float>(pos - static_cast<double>(i0));
    return channelData[i0] * (1.0f - frac) + channelData[i1] * frac;
}

void MiniaudioDataCallback(ma_device* pDevice, void* pOutput, const void* /*pInput*/, ma_uint32 frameCount)
{
    if (!pDevice || !pOutput)
        return;
    auto* engine = static_cast<WebAudioEngine*>(pDevice->pUserData);
    auto* out = static_cast<float*>(pOutput);
    if (!engine || !engine->IsRunning() || engine->IsOutputMuted())
    {
        std::memset(out, 0, static_cast<size_t>(frameCount) * 2u * sizeof(float));
        if (engine)
            engine->ClearOutputRms();
        return;
    }
    engine->RenderFrames(out, frameCount);
}

} // namespace

float WebAudioEngine::ParamTrack::EvaluateAt(double t, double dt)
{
    if (Events.empty())
        return CurrentValue;

    size_t lastActive = Events.size();
    for (size_t i = 0; i < Events.size(); ++i)
    {
        if (Events[i].Time <= t)
            lastActive = i;
        else
            break;
    }
    if (lastActive == Events.size())
        return CurrentValue;

    for (size_t i = 0; i <= lastActive; ++i)
    {
        if (Events[i].Kind == ParamEventKind::SetValue && !Events[i].Applied)
        {
            CurrentValue = Events[i].Value;
            Events[i].Applied = true;
        }
    }

    if (lastActive + 1 < Events.size())
    {
        const ParamEvent& nextEv = Events[lastActive + 1];
        if (nextEv.Kind == ParamEventKind::LinearRamp)
        {
            const ParamEvent& startEv = Events[lastActive];
            const double span = std::max(1e-9, nextEv.Time - startEv.Time);
            const double alpha = std::clamp((t - startEv.Time) / span, 0.0, 1.0);
            CurrentValue = static_cast<float>(startEv.Value + (nextEv.Value - startEv.Value) * alpha);
            if (lastActive > 0)
                Events.erase(Events.begin(), Events.begin() + static_cast<std::ptrdiff_t>(lastActive));
            return CurrentValue;
        }
        if (nextEv.Kind == ParamEventKind::ExponentialRamp)
        {
            const ParamEvent& startEv = Events[lastActive];
            const double v0 = std::max(1e-6, static_cast<double>(std::abs(startEv.Value)));
            const double v1 = std::max(1e-6, static_cast<double>(std::abs(nextEv.Value)));
            const double span = std::max(1e-9, nextEv.Time - startEv.Time);
            const double alpha = std::clamp((t - startEv.Time) / span, 0.0, 1.0);
            CurrentValue = static_cast<float>(v0 * std::pow(v1 / v0, alpha));
            if (lastActive > 0)
                Events.erase(Events.begin(), Events.begin() + static_cast<std::ptrdiff_t>(lastActive));
            return CurrentValue;
        }
    }

    if (Events[lastActive].Kind == ParamEventKind::SetTarget)
    {
        const double tc = std::max(1e-5, Events[lastActive].TimeConstant);
        const double decay = std::exp(-dt / tc);
        CurrentValue = static_cast<float>(Events[lastActive].Value + (CurrentValue - Events[lastActive].Value) * decay);
    }

    if (lastActive > 0)
        Events.erase(Events.begin(), Events.begin() + static_cast<std::ptrdiff_t>(lastActive));

    return CurrentValue;
}

WebAudioEngine::WebAudioEngine() = default;

WebAudioEngine::~WebAudioEngine()
{
    Shutdown();
}

bool WebAudioEngine::Initialize(bool enableHardwareOutput, uint32_t sampleRate)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_HardwareEnabled = enableHardwareOutput;
    m_SampleRate = sampleRate > 0 ? sampleRate : 48000;
    m_RenderedSamples.store(0, std::memory_order_release);
    m_LastOutputRms.store(0.0f, std::memory_order_release);
    m_QuantumCounter = 0;
    m_Nodes.clear();
    m_Buffers.clear();
    m_NextId = 1;

    m_DestinationId = m_NextId++;
    DspNode dest{};
    dest.Id = m_DestinationId;
    dest.Type = AudioNodeType::Destination;
    m_Nodes.emplace(m_DestinationId, std::move(dest));

    m_State.store(0, std::memory_order_release); // suspended until Resume()

    if (m_HardwareEnabled && !m_DeviceInitialized)
    {
        auto dev = std::make_unique<ma_device>();
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 2;
        cfg.sampleRate = m_SampleRate;
        cfg.dataCallback = MiniaudioDataCallback;
        cfg.pUserData = this;

        if (ma_device_init(nullptr, &cfg, dev.get()) == MA_SUCCESS)
        {
            m_Device = std::move(dev);
            m_DeviceInitialized = true;
        }
        else
        {
            Logger::Log::Warning("[WebAudioEngine] miniaudio playback device unavailable; running offline.");
            m_HardwareEnabled = false;
        }
    }
    return true;
}

void WebAudioEngine::Shutdown()
{
    std::unique_ptr<ma_device> devToClose;
    bool uninitDevice = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_State.store(2, std::memory_order_release);
        m_OutputMuted.store(false, std::memory_order_release);
        m_LastOutputRms.store(0.0f, std::memory_order_release);
        if (m_DeviceInitialized && m_Device)
        {
            ma_device_stop(m_Device.get());
            devToClose = std::move(m_Device);
            m_DeviceInitialized = false;
            uninitDevice = true;
        }
        m_Nodes.clear();
        m_Buffers.clear();
        m_DestinationId = 0;
    }
    if (uninitDevice && devToClose)
        ma_device_uninit(devToClose.get());
}

bool WebAudioEngine::Resume()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_State.load(std::memory_order_acquire) == 2)
        return false;
    m_State.store(1, std::memory_order_release);
    if (m_HardwareEnabled && m_DeviceInitialized && m_Device)
    {
        if (ma_device_start(m_Device.get()) != MA_SUCCESS)
            Logger::Log::Warning("[WebAudioEngine] ma_device_start failed.");
    }
    return true;
}

bool WebAudioEngine::Suspend()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_State.load(std::memory_order_acquire) == 2)
        return false;
    m_State.store(0, std::memory_order_release);
    if (m_HardwareEnabled && m_DeviceInitialized && m_Device)
        ma_device_stop(m_Device.get());
    return true;
}

void WebAudioEngine::Close()
{
    Shutdown();
}

void WebAudioEngine::SetOutputMuted(bool muted)
{
    m_OutputMuted.store(muted, std::memory_order_release);
    if (muted)
        m_LastOutputRms.store(0.0f, std::memory_order_release);
}

double WebAudioEngine::CurrentTime() const
{
    return static_cast<double>(m_RenderedSamples.load(std::memory_order_acquire)) /
           static_cast<double>(m_SampleRate > 0 ? m_SampleRate : 48000);
}

size_t WebAudioEngine::ActiveNodeCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Nodes.size();
}

size_t WebAudioEngine::ActiveSourceCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    size_t count = 0;
    for (const auto& [id, node] : m_Nodes)
    {
        if ((node.Type == AudioNodeType::Oscillator || node.Type == AudioNodeType::BufferSource) &&
            node.Started && !node.Stopped)
        {
            ++count;
        }
    }
    return count;
}

uint32_t WebAudioEngine::CreateBuffer(uint32_t channels, uint32_t length, uint32_t sampleRate)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    AudioBufferData buf;
    buf.Id = m_NextId++;
    buf.SampleRate = sampleRate > 0 ? sampleRate : m_SampleRate;
    const uint32_t clampedCh = std::clamp(channels, 1u, 8u);
    buf.Channels.resize(clampedCh, std::vector<float>(length, 0.0f));
    const uint32_t id = buf.Id;
    m_Buffers.emplace(id, std::move(buf));
    return id;
}

void WebAudioEngine::DestroyBuffer(uint32_t bufferId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Buffers.erase(bufferId);
}

bool WebAudioEngine::SetBufferChannelData(uint32_t bufferId, uint32_t channel, const float* samples, size_t count)
{
    if (!samples)
        return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Buffers.find(bufferId);
    if (it == m_Buffers.end() || channel >= it->second.Channels.size())
        return false;
    auto& dst = it->second.Channels[channel];
    const size_t n = std::min(count, dst.size());
    std::memcpy(dst.data(), samples, n * sizeof(float));
    return true;
}

uint32_t WebAudioEngine::CreateNode(AudioNodeType type)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    DspNode node{};
    node.Id = m_NextId++;
    node.Type = type;
    node.Gain.CurrentValue = 1.0f;
    node.Frequency.CurrentValue = (type == AudioNodeType::BiquadFilter) ? 350.0f : 440.0f;
    node.Detune.CurrentValue = 0.0f;
    node.Q.CurrentValue = (type == AudioNodeType::BiquadFilter) ? 1.0f : 0.0f;
    node.Pan.CurrentValue = 0.0f;
    node.PlaybackRate.CurrentValue = 1.0f;
    node.Threshold.CurrentValue = -24.0f;
    node.Knee.CurrentValue = 30.0f;
    node.Ratio.CurrentValue = 12.0f;
    node.Attack.CurrentValue = 0.003f;
    node.Release.CurrentValue = 0.25f;

    const uint32_t id = node.Id;
    m_Nodes.emplace(id, std::move(node));
    return id;
}

void WebAudioEngine::Connect(uint32_t srcNodeId, uint32_t dstNodeId)
{
    if (srcNodeId == dstNodeId)
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto dstIt = m_Nodes.find(dstNodeId);
    if (dstIt == m_Nodes.end() || m_Nodes.find(srcNodeId) == m_Nodes.end())
        return;
    auto& inputs = dstIt->second.Inputs;
    if (std::find(inputs.begin(), inputs.end(), srcNodeId) == inputs.end())
        inputs.push_back(srcNodeId);
}

void WebAudioEngine::ConnectToParam(uint32_t srcNodeId, uint32_t dstNodeId, AudioParamId param)
{
    if (srcNodeId == dstNodeId)
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto dstIt = m_Nodes.find(dstNodeId);
    if (dstIt == m_Nodes.end() || m_Nodes.find(srcNodeId) == m_Nodes.end())
        return;
    ParamTrack& track = [&]() -> ParamTrack& {
        switch (param)
        {
        case AudioParamId::Gain: return dstIt->second.Gain;
        case AudioParamId::Frequency: return dstIt->second.Frequency;
        case AudioParamId::Detune: return dstIt->second.Detune;
        case AudioParamId::Q: return dstIt->second.Q;
        case AudioParamId::Pan: return dstIt->second.Pan;
        case AudioParamId::PlaybackRate: return dstIt->second.PlaybackRate;
        case AudioParamId::Threshold: return dstIt->second.Threshold;
        case AudioParamId::Knee: return dstIt->second.Knee;
        case AudioParamId::Ratio: return dstIt->second.Ratio;
        case AudioParamId::Attack: return dstIt->second.Attack;
        case AudioParamId::Release: return dstIt->second.Release;
        }
        return dstIt->second.Gain;
    }();
    if (std::find(track.ModulatorNodeIds.begin(), track.ModulatorNodeIds.end(), srcNodeId) ==
        track.ModulatorNodeIds.end())
    {
        track.ModulatorNodeIds.push_back(srcNodeId);
    }
}

void WebAudioEngine::Disconnect(uint32_t srcNodeId, uint32_t dstNodeId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (dstNodeId == 0)
    {
        for (auto& [id, node] : m_Nodes)
        {
            auto& inputs = node.Inputs;
            inputs.erase(std::remove(inputs.begin(), inputs.end(), srcNodeId), inputs.end());
            auto removeMod = [srcNodeId](ParamTrack& tr) {
                tr.ModulatorNodeIds.erase(std::remove(tr.ModulatorNodeIds.begin(), tr.ModulatorNodeIds.end(), srcNodeId),
                                          tr.ModulatorNodeIds.end());
            };
            removeMod(node.Gain);
            removeMod(node.Frequency);
            removeMod(node.Detune);
            removeMod(node.Q);
            removeMod(node.Pan);
            removeMod(node.PlaybackRate);
        }
        return;
    }
    const auto dstIt = m_Nodes.find(dstNodeId);
    if (dstIt != m_Nodes.end())
    {
        auto& inputs = dstIt->second.Inputs;
        inputs.erase(std::remove(inputs.begin(), inputs.end(), srcNodeId), inputs.end());
    }
}

namespace
{

auto& SelectParamTrack(auto& node, AudioParamId param)
{
    switch (param)
    {
    case AudioParamId::Gain: return node.Gain;
    case AudioParamId::Frequency: return node.Frequency;
    case AudioParamId::Detune: return node.Detune;
    case AudioParamId::Q: return node.Q;
    case AudioParamId::Pan: return node.Pan;
    case AudioParamId::PlaybackRate: return node.PlaybackRate;
    case AudioParamId::Threshold: return node.Threshold;
    case AudioParamId::Knee: return node.Knee;
    case AudioParamId::Ratio: return node.Ratio;
    case AudioParamId::Attack: return node.Attack;
    case AudioParamId::Release: return node.Release;
    }
    return node.Gain;
}

} // namespace

void WebAudioEngine::SetParamValue(uint32_t nodeId, AudioParamId param, float value)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Nodes.find(nodeId);
    if (it == m_Nodes.end())
        return;
    auto& track = SelectParamTrack(it->second, param);
    track.CurrentValue = ClampFinite(value, track.CurrentValue);
    track.Events.clear();
}

void WebAudioEngine::SetParamEvent(uint32_t nodeId, AudioParamId param, ParamEventKind kind, double timeSec, float value,
                                   double timeConstant)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Nodes.find(nodeId);
    if (it == m_Nodes.end())
        return;
    auto& track = SelectParamTrack(it->second, param);
    if (track.Events.empty())
        track.Events.push_back({ParamEventKind::SetValue, CurrentTime(), track.CurrentValue, 0.0});
    ParamEvent ev;
    ev.Kind = kind;
    ev.Time = std::max(0.0, timeSec);
    ev.Value = ClampFinite(value, track.CurrentValue);
    ev.TimeConstant = std::max(0.0, timeConstant);
    const auto pos = std::upper_bound(track.Events.begin(), track.Events.end(), ev.Time,
                                      [](double t, const ParamEvent& item) { return t < item.Time; });
    track.Events.insert(pos, ev);
}

void WebAudioEngine::CancelScheduledValues(uint32_t nodeId, AudioParamId param, double startTimeSec, bool hold)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Nodes.find(nodeId);
    if (it == m_Nodes.end())
        return;
    auto& track = SelectParamTrack(it->second, param);
    const float heldValue = hold ? track.EvaluateAt(startTimeSec, 0.0) : track.CurrentValue;
    track.Events.erase(std::remove_if(track.Events.begin(), track.Events.end(),
                                      [startTimeSec](const ParamEvent& ev) { return ev.Time >= startTimeSec; }),
                       track.Events.end());
    if (hold)
        track.CurrentValue = heldValue;
}

void WebAudioEngine::SetOscillatorType(uint32_t nodeId, OscillatorWaveform waveform)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (const auto it = m_Nodes.find(nodeId); it != m_Nodes.end())
        it->second.OscType = waveform;
}

void WebAudioEngine::SetBiquadType(uint32_t nodeId, BiquadFilterMode mode)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (const auto it = m_Nodes.find(nodeId); it != m_Nodes.end())
        it->second.FilterMode = mode;
}

void WebAudioEngine::SetSourceBuffer(uint32_t nodeId, uint32_t bufferId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (const auto it = m_Nodes.find(nodeId); it != m_Nodes.end())
        it->second.BufferId = bufferId;
}

void WebAudioEngine::SetSourceLoop(uint32_t nodeId, bool loop, double loopStartSec, double loopEndSec)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (const auto it = m_Nodes.find(nodeId); it != m_Nodes.end())
    {
        it->second.Loop = loop;
        it->second.LoopStart = std::max(0.0, loopStartSec);
        it->second.LoopEnd = std::max(0.0, loopEndSec);
    }
}

void WebAudioEngine::StartSource(uint32_t nodeId, double whenSec, double offsetSec, double durationSec)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Nodes.find(nodeId);
    if (it == m_Nodes.end())
        return;
    DspNode& node = it->second;
    node.Started = true;
    node.Stopped = false;
    node.StartTime = std::max(0.0, whenSec);
    node.StartOffset = std::max(0.0, offsetSec);
    node.PlayDuration = durationSec;
    double srcRate = static_cast<double>(m_SampleRate);
    if (node.BufferId != 0)
    {
        if (const auto bufIt = m_Buffers.find(node.BufferId);
            bufIt != m_Buffers.end() && bufIt->second.SampleRate > 0)
        {
            srcRate = static_cast<double>(bufIt->second.SampleRate);
        }
    }
    node.SampleCursor = node.StartOffset * srcRate;
    node.RemainingDuration = durationSec;
}

void WebAudioEngine::StopSource(uint32_t nodeId, double whenSec)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (const auto it = m_Nodes.find(nodeId); it != m_Nodes.end())
        it->second.StopTime = std::max(0.0, whenSec);
}

void WebAudioEngine::PushWorkletSamples(uint32_t nodeId, const float* left, const float* right, uint32_t frameCount)
{
    if (!left || frameCount == 0)
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Nodes.find(nodeId);
    if (it == m_Nodes.end() || it->second.Type != AudioNodeType::WorkletStream)
        return;
    DspNode& node = it->second;
    const float* rhs = right ? right : left;
    node.WorkletRingL.insert(node.WorkletRingL.end(), left, left + frameCount);
    node.WorkletRingR.insert(node.WorkletRingR.end(), rhs, rhs + frameCount);
    constexpr size_t kMaxRingSamples = 48000;
    if (node.WorkletRingL.size() > kMaxRingSamples)
    {
        const size_t drop = node.WorkletRingL.size() - kMaxRingSamples;
        node.WorkletRingL.erase(node.WorkletRingL.begin(), node.WorkletRingL.begin() + static_cast<ptrdiff_t>(drop));
        node.WorkletRingR.erase(node.WorkletRingR.begin(), node.WorkletRingR.begin() + static_cast<ptrdiff_t>(drop));
    }
}

void WebAudioEngine::UpdateBiquadCoefficients(DspNode& node, float freq, float q, float gainDb, double& b0, double& b1,
                                              double& b2, double& a1, double& a2) const
{
    const double fs = static_cast<double>(m_SampleRate);
    const double nyquist = fs * 0.49;
    const double clampedF = std::clamp(static_cast<double>(freq), 10.0, nyquist);
    const double w0 = kTwoPi * clampedF / fs;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double clampedQ = std::max(0.001, static_cast<double>(q));
    const double A = std::pow(10.0, static_cast<double>(gainDb) / 40.0);

    double a0 = 1.0;
    double rawB0 = 1.0, rawB1 = 0.0, rawB2 = 0.0, rawA1 = 0.0, rawA2 = 0.0;

    switch (node.FilterMode)
    {
    case BiquadFilterMode::Lowpass:
    {
        const double alpha = sinW0 / (2.0 * clampedQ);
        rawB0 = (1.0 - cosW0) * 0.5;
        rawB1 = 1.0 - cosW0;
        rawB2 = rawB0;
        a0 = 1.0 + alpha;
        rawA1 = -2.0 * cosW0;
        rawA2 = 1.0 - alpha;
        break;
    }
    case BiquadFilterMode::Highpass:
    {
        const double alpha = sinW0 / (2.0 * clampedQ);
        rawB0 = (1.0 + cosW0) * 0.5;
        rawB1 = -(1.0 + cosW0);
        rawB2 = rawB0;
        a0 = 1.0 + alpha;
        rawA1 = -2.0 * cosW0;
        rawA2 = 1.0 - alpha;
        break;
    }
    case BiquadFilterMode::Bandpass:
    {
        const double alpha = sinW0 / (2.0 * clampedQ);
        rawB0 = alpha;
        rawB1 = 0.0;
        rawB2 = -alpha;
        a0 = 1.0 + alpha;
        rawA1 = -2.0 * cosW0;
        rawA2 = 1.0 - alpha;
        break;
    }
    case BiquadFilterMode::Notch:
    {
        const double alpha = sinW0 / (2.0 * clampedQ);
        rawB0 = 1.0;
        rawB1 = -2.0 * cosW0;
        rawB2 = 1.0;
        a0 = 1.0 + alpha;
        rawA1 = -2.0 * cosW0;
        rawA2 = 1.0 - alpha;
        break;
    }
    case BiquadFilterMode::Allpass:
    {
        const double alpha = sinW0 / (2.0 * clampedQ);
        rawB0 = 1.0 - alpha;
        rawB1 = -2.0 * cosW0;
        rawB2 = 1.0 + alpha;
        a0 = 1.0 + alpha;
        rawA1 = -2.0 * cosW0;
        rawA2 = 1.0 - alpha;
        break;
    }
    case BiquadFilterMode::Peaking:
    {
        const double alpha = sinW0 / (2.0 * clampedQ);
        rawB0 = 1.0 + alpha * A;
        rawB1 = -2.0 * cosW0;
        rawB2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        rawA1 = -2.0 * cosW0;
        rawA2 = 1.0 - alpha / A;
        break;
    }
    case BiquadFilterMode::Lowshelf:
    {
        const double alpha = sinW0 / 2.0 * std::sqrt(2.0);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
        rawB0 = A * ((A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha);
        rawB1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW0);
        rawB2 = A * ((A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha);
        a0 = (A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha;
        rawA1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW0);
        rawA2 = (A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha;
        break;
    }
    case BiquadFilterMode::Highshelf:
    {
        const double alpha = sinW0 / 2.0 * std::sqrt(2.0);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
        rawB0 = A * ((A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha);
        rawB1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW0);
        rawB2 = A * ((A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha);
        a0 = (A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha;
        rawA1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW0);
        rawA2 = (A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha;
        break;
    }
    }

    const double invA0 = 1.0 / a0;
    b0 = rawB0 * invA0;
    b1 = rawB1 * invA0;
    b2 = rawB2 * invA0;
    a1 = rawA1 * invA0;
    a2 = rawA2 * invA0;
}

void WebAudioEngine::EvaluateNodeLocked(uint32_t nodeId, uint32_t quantumFrames, double quantumTime, double dtPerFrame)
{
    const auto nodeIt = m_Nodes.find(nodeId);
    if (nodeIt == m_Nodes.end())
        return;
    DspNode& node = nodeIt->second;
    if (node.LastEvalQuantum == m_QuantumCounter || node.Visiting)
        return;
    node.Visiting = true;

    if (node.Left.size() < quantumFrames)
        node.Left.resize(quantumFrames, 0.0f);
    if (node.Right.size() < quantumFrames)
        node.Right.resize(quantumFrames, 0.0f);

    std::fill_n(node.Left.data(), quantumFrames, 0.0f);
    std::fill_n(node.Right.data(), quantumFrames, 0.0f);

    // Sum input nodes
    for (const uint32_t inputId : node.Inputs)
    {
        EvaluateNodeLocked(inputId, quantumFrames, quantumTime, dtPerFrame);
        if (const auto srcIt = m_Nodes.find(inputId); srcIt != m_Nodes.end())
        {
            const DspNode& src = srcIt->second;
            for (uint32_t i = 0; i < quantumFrames; ++i)
            {
                node.Left[i] += src.Left[i];
                node.Right[i] += src.Right[i];
            }
        }
    }

    const double quantumDt = dtPerFrame * static_cast<double>(quantumFrames);

    switch (node.Type)
    {
    case AudioNodeType::Destination:
        break;

    case AudioNodeType::Gain:
    {
        if (node.Gain.IsConstant())
        {
            const float g = node.Gain.CurrentValue;
            if (g == 0.0f)
            {
                std::fill_n(node.Left.data(), quantumFrames, 0.0f);
                std::fill_n(node.Right.data(), quantumFrames, 0.0f);
            }
            else if (g != 1.0f)
            {
                for (uint32_t i = 0; i < quantumFrames; ++i)
                {
                    node.Left[i] *= g;
                    node.Right[i] *= g;
                }
            }
        }
        else if (node.Gain.ModulatorNodeIds.empty())
        {
            for (uint32_t i = 0; i < quantumFrames; ++i)
            {
                const float g = node.Gain.EvaluateAt(quantumTime + static_cast<double>(i) * dtPerFrame, dtPerFrame);
                node.Left[i] *= g;
                node.Right[i] *= g;
            }
        }
        else
        {
            std::vector<float> modSum(quantumFrames, 0.0f);
            for (const uint32_t modId : node.Gain.ModulatorNodeIds)
            {
                EvaluateNodeLocked(modId, quantumFrames, quantumTime, dtPerFrame);
                if (const auto modIt = m_Nodes.find(modId); modIt != m_Nodes.end())
                {
                    const DspNode& mod = modIt->second;
                    for (uint32_t i = 0; i < quantumFrames; ++i)
                        modSum[i] += mod.Left[i];
                }
            }
            for (uint32_t i = 0; i < quantumFrames; ++i)
            {
                const float g =
                    node.Gain.EvaluateAt(quantumTime + static_cast<double>(i) * dtPerFrame, dtPerFrame) + modSum[i];
                node.Left[i] *= g;
                node.Right[i] *= g;
            }
        }
        break;
    }

    case AudioNodeType::StereoPanner:
    {
        if (node.Pan.IsConstant())
        {
            const float pan = std::clamp(node.Pan.CurrentValue, -1.0f, 1.0f);
            const float x = (pan + 1.0f) * 0.5f;
            const float gainL = std::cos(x * static_cast<float>(kPi * 0.5));
            const float gainR = std::sin(x * static_cast<float>(kPi * 0.5));
            for (uint32_t i = 0; i < quantumFrames; ++i)
            {
                const float mono = 0.5f * (node.Left[i] + node.Right[i]);
                node.Left[i] = mono * gainL;
                node.Right[i] = mono * gainR;
            }
        }
        else
        {
            for (uint32_t i = 0; i < quantumFrames; ++i)
            {
                const float pan = std::clamp(
                    node.Pan.EvaluateAt(quantumTime + static_cast<double>(i) * dtPerFrame, dtPerFrame), -1.0f, 1.0f);
                const float x = (pan + 1.0f) * 0.5f;
                const float gainL = std::cos(x * static_cast<float>(kPi * 0.5));
                const float gainR = std::sin(x * static_cast<float>(kPi * 0.5));
                const float mono = 0.5f * (node.Left[i] + node.Right[i]);
                node.Left[i] = mono * gainL;
                node.Right[i] = mono * gainR;
            }
        }
        break;
    }

    case AudioNodeType::BiquadFilter:
    {
        float freq = node.Frequency.EvaluateAt(quantumTime, quantumDt);
        if (!node.Frequency.ModulatorNodeIds.empty())
        {
            for (const uint32_t modId : node.Frequency.ModulatorNodeIds)
            {
                EvaluateNodeLocked(modId, quantumFrames, quantumTime, dtPerFrame);
                if (const auto modIt = m_Nodes.find(modId); modIt != m_Nodes.end() && !modIt->second.Left.empty())
                    freq += modIt->second.Left[0];
            }
        }
        const float detune = node.Detune.EvaluateAt(quantumTime, quantumDt);
        const float effFreq = freq * std::pow(2.0f, detune / 1200.0f);
        const float q = node.Q.EvaluateAt(quantumTime, quantumDt);
        const float gainDb = node.Gain.EvaluateAt(quantumTime, quantumDt);
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        UpdateBiquadCoefficients(node, effFreq, q, gainDb, b0, b1, b2, a1, a2);

        for (uint32_t i = 0; i < quantumFrames; ++i)
        {
            const double inL = static_cast<double>(node.Left[i]);
            const double outL = b0 * inL + node.Z1[0];
            node.Z1[0] = b1 * inL - a1 * outL + node.Z2[0];
            node.Z2[0] = b2 * inL - a2 * outL;
            node.Left[i] = static_cast<float>(outL);

            const double inR = static_cast<double>(node.Right[i]);
            const double outR = b0 * inR + node.Z1[1];
            node.Z1[1] = b1 * inR - a1 * outR + node.Z2[1];
            node.Z2[1] = b2 * inR - a2 * outR;
            node.Right[i] = static_cast<float>(outR);
        }
        break;
    }

    case AudioNodeType::DynamicsCompressor:
    {
        const float thresholdDb = node.Threshold.EvaluateAt(quantumTime, quantumDt);
        const float kneeDb = std::max(0.0f, node.Knee.EvaluateAt(quantumTime, quantumDt));
        const float ratio = std::max(1.0f, node.Ratio.EvaluateAt(quantumTime, quantumDt));
        const float attackSec = std::max(0.0005f, node.Attack.EvaluateAt(quantumTime, quantumDt));
        const float releaseSec = std::max(0.005f, node.Release.EvaluateAt(quantumTime, quantumDt));
        const float atkCoeff = std::exp(-1.0f / (attackSec * static_cast<float>(m_SampleRate)));
        const float relCoeff = std::exp(-1.0f / (releaseSec * static_cast<float>(m_SampleRate)));
        const float halfKnee = kneeDb * 0.5f;
        const float kneeStartLin = std::pow(10.0f, (thresholdDb - halfKnee) / 20.0f) * 0.9999f;

        for (uint32_t i = 0; i < quantumFrames; ++i)
        {
            const float level = std::max(std::abs(node.Left[i]), std::abs(node.Right[i]));
            const float coeff = (level > node.Envelope) ? atkCoeff : relCoeff;
            node.Envelope = coeff * node.Envelope + (1.0f - coeff) * level;

            if (node.Envelope < kneeStartLin && kneeStartLin > 1e-6f)
                continue;

            const float envDb = 20.0f * std::log10(std::max(1e-6f, node.Envelope));
            float gainReductionDb = 0.0f;
            if (kneeDb > 0.0f && envDb > (thresholdDb - halfKnee) && envDb < (thresholdDb + halfKnee))
            {
                const float x = envDb - thresholdDb + halfKnee;
                gainReductionDb = ((1.0f / ratio) - 1.0f) * (x * x) / (2.0f * kneeDb);
            }
            else if (envDb >= thresholdDb + halfKnee)
            {
                gainReductionDb = (thresholdDb + (envDb - thresholdDb) / ratio) - envDb;
            }
            if (gainReductionDb < 0.0f)
            {
                const float linGain = std::pow(10.0f, gainReductionDb / 20.0f);
                node.Left[i] *= linGain;
                node.Right[i] *= linGain;
            }
        }
        break;
    }

    case AudioNodeType::Oscillator:
    {
        if (!node.Started || node.Stopped)
            break;
        const bool constFreqAndDetune = node.Frequency.IsConstant() && node.Detune.IsConstant();
        double constPhaseInc = 0.0;
        if (constFreqAndDetune)
        {
            const float freq = node.Frequency.CurrentValue;
            const float detune = node.Detune.CurrentValue;
            const double effFreq = (detune == 0.0f)
                                       ? std::max(0.0, static_cast<double>(freq))
                                       : std::max(0.0, static_cast<double>(freq) * std::pow(2.0, detune / 1200.0));
            constPhaseInc = effFreq * dtPerFrame;
        }
        for (uint32_t i = 0; i < quantumFrames; ++i)
        {
            const double t = quantumTime + static_cast<double>(i) * dtPerFrame;
            if (t < node.StartTime)
                continue;
            if (node.StopTime >= 0.0 && t >= node.StopTime)
            {
                node.Stopped = true;
                break;
            }
            double phaseInc = constPhaseInc;
            if (!constFreqAndDetune)
            {
                const float freq = node.Frequency.EvaluateAt(t, dtPerFrame);
                const float detune = node.Detune.EvaluateAt(t, dtPerFrame);
                const double effFreq = std::max(0.0, static_cast<double>(freq) * std::pow(2.0, detune / 1200.0));
                phaseInc = effFreq * dtPerFrame;
            }
            const double phase = node.Phase - std::floor(node.Phase);
            float sample = 0.0f;
            switch (node.OscType)
            {
            case OscillatorWaveform::Sine:
                sample = static_cast<float>(std::sin(phase * kTwoPi));
                break;
            case OscillatorWaveform::Square:
                sample = (phase < 0.5) ? 1.0f : -1.0f;
                break;
            case OscillatorWaveform::Sawtooth:
                sample = static_cast<float>(2.0 * phase - 1.0);
                break;
            case OscillatorWaveform::Triangle:
                sample = static_cast<float>(1.0 - 4.0 * std::abs(phase - 0.5));
                break;
            }
            double nextPhase = phase + phaseInc;
            if (nextPhase >= 1.0)
                nextPhase -= std::floor(nextPhase);
            node.Phase = nextPhase;
            node.Left[i] = sample;
            node.Right[i] = sample;
        }
        break;
    }

    case AudioNodeType::BufferSource:
    {
        if (!node.Started || node.Stopped || node.BufferId == 0)
            break;
        const auto bufIt = m_Buffers.find(node.BufferId);
        if (bufIt == m_Buffers.end() || bufIt->second.Channels.empty())
            break;
        const AudioBufferData& buf = bufIt->second;
        const uint32_t chCount = static_cast<uint32_t>(buf.Channels.size());
        const uint32_t len = static_cast<uint32_t>(buf.Channels[0].size());
        if (len == 0)
            break;

        const double rateRatio = static_cast<double>(buf.SampleRate) / static_cast<double>(m_SampleRate);
        const uint32_t loopStart = static_cast<uint32_t>(std::max(0.0, node.LoopStart * buf.SampleRate));
        const uint32_t loopEnd =
            (node.LoopEnd > node.LoopStart) ? static_cast<uint32_t>(node.LoopEnd * buf.SampleRate) : len;
        const bool constRate = node.PlaybackRate.IsConstant();
        const double constStep = std::max(0.01, static_cast<double>(node.PlaybackRate.CurrentValue)) * rateRatio;

        for (uint32_t i = 0; i < quantumFrames; ++i)
        {
            const double t = quantumTime + static_cast<double>(i) * dtPerFrame;
            if (t < node.StartTime)
                continue;
            if (node.StopTime >= 0.0 && t >= node.StopTime)
            {
                node.Stopped = true;
                break;
            }
            if (node.PlayDuration >= 0.0 && (t - node.StartTime) >= node.PlayDuration)
            {
                node.Stopped = true;
                break;
            }
            if (!node.Loop && node.SampleCursor >= static_cast<double>(len))
            {
                node.Stopped = true;
                break;
            }
            const double step = constRate
                                    ? constStep
                                    : (static_cast<double>(std::max(0.01f, node.PlaybackRate.EvaluateAt(t, dtPerFrame))) *
                                       rateRatio);
            const float sL = SampleBufferChannel(buf.Channels[0], node.SampleCursor, loopStart, loopEnd, node.Loop);
            const float sR = (chCount > 1)
                                 ? SampleBufferChannel(buf.Channels[1], node.SampleCursor, loopStart, loopEnd, node.Loop)
                                 : sL;
            node.Left[i] = sL;
            node.Right[i] = sR;
            node.SampleCursor += step;
        }
        break;
    }

    case AudioNodeType::WorkletStream:
    {
        const size_t avail = std::min({static_cast<size_t>(quantumFrames), node.WorkletRingL.size(), node.WorkletRingR.size()});
        for (size_t i = 0; i < avail; ++i)
        {
            node.Left[i] += node.WorkletRingL[i];
            node.Right[i] += node.WorkletRingR[i];
        }
        if (avail > 0)
        {
            node.WorkletRingL.erase(node.WorkletRingL.begin(), node.WorkletRingL.begin() + static_cast<ptrdiff_t>(avail));
            node.WorkletRingR.erase(node.WorkletRingR.begin(), node.WorkletRingR.begin() + static_cast<ptrdiff_t>(avail));
        }
        break;
    }
    }

    node.LastEvalQuantum = m_QuantumCounter;
    node.Visiting = false;
}

void WebAudioEngine::RenderQuantumLocked(uint32_t quantumFrames, float* outStereo)
{
    ++m_QuantumCounter;
    const uint64_t sampleStart = m_RenderedSamples.load(std::memory_order_relaxed);
    const double dtPerFrame = 1.0 / static_cast<double>(m_SampleRate > 0 ? m_SampleRate : 48000);
    const double quantumTime = static_cast<double>(sampleStart) * dtPerFrame;

    EvaluateNodeLocked(m_DestinationId, quantumFrames, quantumTime, dtPerFrame);

    const auto destIt = m_Nodes.find(m_DestinationId);
    if (destIt == m_Nodes.end())
    {
        std::memset(outStereo, 0, static_cast<size_t>(quantumFrames) * 2u * sizeof(float));
        return;
    }

    const DspNode& dest = destIt->second;
    double sumSq = 0.0;
    for (uint32_t i = 0; i < quantumFrames; ++i)
    {
        const float l = std::tanh(dest.Left[i]);
        const float r = std::tanh(dest.Right[i]);
        outStereo[i * 2u + 0u] = l;
        outStereo[i * 2u + 1u] = r;
        sumSq += static_cast<double>(l * l + r * r);
    }

    m_RenderedSamples.store(sampleStart + quantumFrames, std::memory_order_release);
    if (quantumFrames > 0)
    {
        const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(quantumFrames * 2u)));
        m_LastOutputRms.store(rms, std::memory_order_release);
    }
}

void WebAudioEngine::RenderFrames(float* outInterleavedStereo, uint32_t frameCount)
{
    if (!outInterleavedStereo || frameCount == 0)
        return;

    std::unique_lock<std::mutex> lock(m_Mutex, std::try_to_lock);
    if (!lock.owns_lock() || m_State.load(std::memory_order_acquire) != 1 || m_DestinationId == 0)
    {
        std::memset(outInterleavedStereo, 0, static_cast<size_t>(frameCount) * 2u * sizeof(float));
        return;
    }

    uint32_t remaining = frameCount;
    float* cursor = outInterleavedStereo;
    while (remaining > 0)
    {
        const uint32_t chunk = std::min(remaining, kQuantumSize);
        RenderQuantumLocked(chunk, cursor);
        cursor += static_cast<size_t>(chunk) * 2u;
        remaining -= chunk;
    }
}

} // namespace GameEngine::ThreeJsRuntime
