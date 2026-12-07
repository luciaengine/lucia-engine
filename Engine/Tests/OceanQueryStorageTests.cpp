#include "Ocean/OceanCollisionProvider.h"
#include "Ocean/OceanGPUQuery.h"
#include "Ocean/OceanRenderFeature.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Ocean
{
namespace
{
// Each GPU sample is 100 m above its point, so no fallback gives it.
constexpr float32 kGPUSampleHeight = 100.0f;
} // namespace

// The device side of the GPU query with no device: the readiness that Initialize gives, the bookkeeping of
// RecordDispatch, and the poll of a dispatched request.
struct OceanGPUQueryTestAccess
{
    struct Dispatched
    {
        OceanGPUQueryToken Token = 0u;
        std::vector<OceanSurfaceQueryPoint> Points;
    };

    static void MarkReady(OceanRenderFeature& feature) { feature.m_GPUQueryReady = true; }

    static std::size_t WaitingCount(OceanGPUQuery& query)
    {
        std::lock_guard<std::mutex> lock(query.m_Mutex);
        return query.m_Pending.size();
    }

    // The results that a poll stored and no take removed.
    static std::size_t StoredCount(OceanGPUQuery& query)
    {
        std::lock_guard<std::mutex> lock(query.m_Mutex);
        std::size_t stored = 0u;
        for (const auto& [token, awaited] : query.m_Awaited)
        {
            if (awaited.Returned)
                ++stored;
        }
        return stored;
    }

    static Dispatched Dispatch(OceanGPUQuery& query)
    {
        std::lock_guard<std::mutex> lock(query.m_Mutex);
        Dispatched dispatched{query.m_Active.Token, query.m_Active.Points};
        query.m_Active = {};
        return dispatched;
    }

    static void Return(OceanGPUQuery& query, const Dispatched& dispatched)
    {
        std::vector<OceanSurfaceSample> samples(dispatched.Points.size());
        for (std::size_t point = 0u; point < samples.size(); ++point)
        {
            samples[point].Valid = true;
            samples[point].Source = OceanQuerySource::GPUQuery;
            samples[point].PositionWS =
                Mathematics::Vector3(dispatched.Points[point].X, kGPUSampleHeight, dispatched.Points[point].Z);
            samples[point].Height = kGPUSampleHeight;
        }
        query.StoreResult(dispatched.Token, std::move(samples));
    }
};

namespace
{
constexpr uint32 kProbeCount = 4u;
// Meters that a body moves along X in one frame.
constexpr float32 kFrameDrift = 0.01f;
constexpr uint32 kGPUQueryFrames = 100u;
// The frames from a dispatch to the poll that reads it: the dispatch of frame F is polled in frame F + 2.
constexpr uint32 kGPUReturnFrames = 2u;
// Frames after the last submit: each dispatch returns, and the next update takes a result that a body waits for.
constexpr uint32 kSettleFrames = 2u * kGPUReturnFrames;

OceanParamsGPU MakeOneWaveParams(float32 time)
{
    OceanParamsGPU params{};
    params.Time = time;
    params.GerstnerWaveCount = 1u;
    params.Waves[0].DirectionX = 1.0f;
    params.Waves[0].Amplitude = 0.5f;
    params.Waves[0].Wavelength = 8.0f;
    params.Waves[0].Speed = 1.0f;
    return params;
}

void FillProbes(uint32 batch, float32 offset, std::span<OceanSurfaceQueryPoint, kProbeCount> probes)
{
    const float32 x = static_cast<float32>(batch) * 10.0f + offset;
    probes[0] = {x + 0.5f, 0.5f};
    probes[1] = {x + 0.5f, -0.5f};
    probes[2] = {x - 0.5f, 0.5f};
    probes[3] = {x - 0.5f, -0.5f};
}

// One body's step of the buoyancy system: it submits its four probes.
OceanCollisionQueryHandle SubmitBody(OceanFeatureCollisionProvider& provider, uint32 body, float32 offset)
{
    OceanSurfaceQueryPoint probes[kProbeCount]{};
    FillProbes(body, offset, probes);
    OceanCollisionQueryDesc query{};
    query.Owner = body + 1u;
    query.MinimumSpatialLength = 0.25f;
    query.Points = probes;
    query.Count = kProbeCount;
    query.Fields = OceanQueryField::All;
    return provider.Submit(query);
}

// Water with one Gerstner wave, and a GPU query that takes requests, as after Initialize with a device.
void MakeWaterWithGPUQuery(OceanRenderFeature& feature)
{
    feature.SetHasOcean(true);
    feature.SetParams(MakeOneWaveParams(0.0f));
    OceanGPUQueryTestAccess::MarkReady(feature);
}

// The render node's part of the GPU query in each frame with water: it polls, then takes one request with
// PrepareNext and dispatches it. The poll reads every ready dispatch.
class GPUQueryRender
{
public:
    explicit GPUQueryRender(OceanGPUQuery& query) : m_Query(query) {}

    // The points of this frame's dispatch, or none. The dispatch is ready kGPUReturnFrames frames later.
    std::vector<OceanSurfaceQueryPoint> Render(uint32 frame)
    {
        while (!m_InFlight.empty() && m_InFlight.front().ReadyFrame <= frame)
        {
            OceanGPUQueryTestAccess::Return(m_Query, m_InFlight.front().Request);
            m_InFlight.pop_front();
        }
        std::vector<OceanSurfaceQueryPoint> dispatched;
        if (m_Query.PrepareNext(OceanParamsGPU{}, OceanCascadeLayoutGPU{}, false) != 0u)
        {
            m_InFlight.push_back({frame + kGPUReturnFrames, OceanGPUQueryTestAccess::Dispatch(m_Query)});
            dispatched = m_InFlight.back().Request.Points;
        }
        return dispatched;
    }

private:
    struct InFlight
    {
        uint32 ReadyFrame = 0u;
        OceanGPUQueryTestAccess::Dispatched Request;
    };

    OceanGPUQuery& m_Query;
    std::deque<InFlight> m_InFlight;
};

// One frame with water: `bodyCount` bodies submit, the provider updates, and the render node polls and dispatches.
void RunFrame(OceanFeatureCollisionProvider& provider, GPUQueryRender& render, uint32 bodyCount, uint32 frame)
{
    for (uint32 body = 0u; body < bodyCount; ++body)
        SubmitBody(provider, body, static_cast<float32>(frame) * kFrameDrift);
    provider.Update();
    render.Render(frame);
}

// Each owner keeps at most one outstanding request, including a result ready for the next update.
TEST(OceanQueryStorageTests, BodiesThatSubmitInEachFrameKeepBoundedGPURequestsAndResults)
{
    for (const uint32 bodyCount : {1u, 2u, 64u})
    {
        SCOPED_TRACE(testing::Message() << bodyCount << " bodies");
        OceanRenderFeature feature;
        MakeWaterWithGPUQuery(feature);
        auto& provider = static_cast<OceanFeatureCollisionProvider&>(feature.GetCollisionProvider());
        OceanGPUQuery& query = feature.GetGPUQuery();
        GPUQueryRender render(query);

        std::size_t mostWaiting = 0u;
        std::size_t mostStored = 0u;
        for (uint32 frame = 0u; frame < kGPUQueryFrames; ++frame)
        {
            RunFrame(provider, render, bodyCount, frame);
            mostWaiting = std::max(mostWaiting, OceanGPUQueryTestAccess::WaitingCount(query));
            mostStored = std::max(mostStored, OceanGPUQueryTestAccess::StoredCount(query));
        }
        EXPECT_LE(mostWaiting, bodyCount) << "requests that wait, at most, in " << kGPUQueryFrames << " frames";
        EXPECT_LE(mostStored, bodyCount) << "results in the store, at most, in " << kGPUQueryFrames << " frames";
    }
}

// A removed body leaves nothing: its request that waits leaves the queue, and the result of its request in flight
// is dropped when it returns.
TEST(OceanQueryStorageTests, ARemovedBodyLeavesNoGPURequestOrResult)
{
    OceanRenderFeature feature;
    MakeWaterWithGPUQuery(feature);
    auto& provider = static_cast<OceanFeatureCollisionProvider&>(feature.GetCollisionProvider());
    OceanGPUQuery& query = feature.GetGPUQuery();
    GPUQueryRender render(query);

    const OceanCollisionQueryHandle inFlight = SubmitBody(provider, 0u, 0.0f);
    const OceanCollisionQueryHandle waiting = SubmitBody(provider, 1u, 0.0f);
    provider.Update();
    render.Render(0u);
    ASSERT_EQ(OceanGPUQueryTestAccess::WaitingCount(query), 1u);

    EXPECT_TRUE(provider.Cancel(inFlight));
    EXPECT_TRUE(provider.Cancel(waiting));
    EXPECT_EQ(OceanGPUQueryTestAccess::WaitingCount(query), 0u);
    for (uint32 frame = 1u; frame < 1u + kSettleFrames; ++frame)
    {
        provider.Update();
        render.Render(frame);
    }
    EXPECT_EQ(OceanGPUQueryTestAccess::StoredCount(query), 0u);
}

// Clear ends the GPU request of each body: the request that waits leaves the queue, and the result of the request in
// flight is dropped when it returns.
TEST(OceanQueryStorageTests, ClearLeavesNoGPURequestOrResult)
{
    OceanRenderFeature feature;
    MakeWaterWithGPUQuery(feature);
    auto& provider = static_cast<OceanFeatureCollisionProvider&>(feature.GetCollisionProvider());
    OceanGPUQuery& query = feature.GetGPUQuery();
    GPUQueryRender render(query);

    SubmitBody(provider, 0u, 0.0f);
    SubmitBody(provider, 1u, 0.0f);
    provider.Update();
    render.Render(0u);
    ASSERT_EQ(OceanGPUQueryTestAccess::WaitingCount(query), 1u);

    provider.Clear();
    EXPECT_EQ(OceanGPUQueryTestAccess::WaitingCount(query), 0u);
    for (uint32 frame = 1u; frame < 1u + kSettleFrames; ++frame)
    {
        provider.Update();
        render.Render(frame);
    }
    EXPECT_EQ(OceanGPUQueryTestAccess::StoredCount(query), 0u);
}

TEST(OceanQueryStorageTests, RepeatedSubmissionsDeliverDelayedGPUResultsAndDispatchTheLatestPoints)
{
    OceanRenderFeature feature;
    MakeWaterWithGPUQuery(feature);
    auto& provider = static_cast<OceanFeatureCollisionProvider&>(feature.GetCollisionProvider());
    provider.SetMode(OceanCollisionProviderMode::GPUQueries);
    GPUQueryRender render(feature.GetGPUQuery());
    OceanCollisionQueryHandle handle{};
    for (uint32 frame = 0; frame <= kGPUReturnFrames; ++frame)
    {
        handle = SubmitBody(provider, 0u, 0.0f);
        provider.Update();
        const auto dispatched = render.Render(frame);
        EXPECT_EQ(dispatched.size(), frame == 0 ? kProbeCount : 0u);
    }
    SubmitBody(provider, 0u, 3.0f);
    provider.Update();
    OceanSurfaceSample samples[kProbeCount]{};
    ASSERT_TRUE(provider.CopyResults(handle, samples, nullptr, kProbeCount));
    EXPECT_EQ(samples[0].Source, OceanQuerySource::GPUQuery);
    EXPECT_FLOAT_EQ(samples[0].PositionWS.x, 0.5f);
    const auto next = render.Render(kGPUReturnFrames + 1);
    ASSERT_EQ(next.size(), kProbeCount);
    EXPECT_FLOAT_EQ(next[0].X, 3.5f);
}

// A body that submits once and waits reads the GPU result of its points.
TEST(OceanQueryStorageTests, ABodyThatSubmitsOnceReadsItsGPUResult)
{
    OceanRenderFeature feature;
    MakeWaterWithGPUQuery(feature);
    auto& provider = static_cast<OceanFeatureCollisionProvider&>(feature.GetCollisionProvider());
    OceanGPUQuery& query = feature.GetGPUQuery();
    GPUQueryRender render(query);

    const OceanCollisionQueryHandle handle = SubmitBody(provider, 0u, 0.0f);
    for (uint32 frame = 0u; frame <= kGPUReturnFrames; ++frame)
    {
        provider.Update();
        render.Render(frame);
    }
    provider.Update();

    OceanSurfaceSample surface[kProbeCount]{};
    ASSERT_TRUE(provider.CopyResults(handle, surface, nullptr, kProbeCount));
    for (uint32 point = 0u; point < kProbeCount; ++point)
    {
        EXPECT_EQ(surface[point].Source, OceanQuerySource::GPUQuery) << "point " << point;
        EXPECT_EQ(surface[point].PositionWS.y, kGPUSampleHeight) << "point " << point;
    }
    EXPECT_EQ(OceanGPUQueryTestAccess::WaitingCount(query), 0u);
    EXPECT_EQ(OceanGPUQueryTestAccess::StoredCount(query), 0u);
}

} // namespace
} // namespace GameEngine::Ocean
