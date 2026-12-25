#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>

namespace GameEngine::Scene
{

enum class BlasInstanceFlags : uint32
{
    None        = 0u,
    Deforming   = 1u << 0, // Skinned, morph-target, or vertex-animated instance
    Prebuilt    = 1u << 1, // Static instance backed by a resident prebuilt BLAS
    ForceUnique = 1u << 2, // Caller explicitly prohibits BLAS sharing
    Opaque      = 1u << 3, // Opaque geometry flag (part of compatibility class)
    NoCulling   = 1u << 4, // Double-sided geometry flag (part of compatibility class)
};

constexpr BlasInstanceFlags operator|(BlasInstanceFlags lhs, BlasInstanceFlags rhs)
{
    return static_cast<BlasInstanceFlags>(static_cast<uint32>(lhs) | static_cast<uint32>(rhs));
}

constexpr BlasInstanceFlags operator&(BlasInstanceFlags lhs, BlasInstanceFlags rhs)
{
    return static_cast<BlasInstanceFlags>(static_cast<uint32>(lhs) & static_cast<uint32>(rhs));
}

constexpr BlasInstanceFlags& operator|=(BlasInstanceFlags& lhs, BlasInstanceFlags rhs)
{
    lhs = lhs | rhs;
    return lhs;
}

constexpr bool HasBlasInstanceFlag(BlasInstanceFlags value, BlasInstanceFlags flag)
{
    return (static_cast<uint32>(value) & static_cast<uint32>(flag)) != 0u;
}

enum class BlasRouting : uint8
{
    Representative, // Elected owner that builds the shared BLAS for its geometry/LOD bucket
    SharedExisting, // Reuses an elected representative's BLAS
    CachedByLod,    // Reuses or populates a discrete cached BLAS keyed by (geometry, minLod, maxLod)
    MergedStatic,   // Packed with other small static instances into a merged static BLAS batch
    Prebuilt,       // Binds a resident prebuilt BLAS without building
    UniqueDynamic,  // Dedicated per-instance BLAS build (dynamic, deforming, or forced unique)
};

struct BlasInstanceInput
{
    uint64                 InstanceId = 0u;
    uint64                 GeometryId = 0u;
    Mathematics::Matrix4x4 Transform = Mathematics::Matrix4x4::Identity();
    Mathematics::AABB      WorldBounds = Mathematics::AABB::Empty();
    uint32                 MinLod = 0u; // Finest required LOD (smaller index = finer detail)
    uint32                 MaxLod = 0u; // Coarsest required LOD (>= MinLod)
    uint32                 TriangleCount = 0u;
    BlasInstanceFlags      Flags = BlasInstanceFlags::None;
    bool                   IsStatic = true;
};

struct BlasSharingConfig
{
    // Maximum allowed per-endpoint LOD difference when routing compatible instances to a representative.
    uint32 MaxSharedLodSpread = 0u;
    // Maximum world-space AABB diagonal (meters) for an eligible small static instance.
    float  SmallStaticMaxDiagonal = 2.0f;
    // Maximum triangle count for an eligible small static instance (0 disables the triangle limit).
    uint32 SmallStaticMaxTriangles = 512u;
    // Minimum number of eligible small static instances before forming a MergedStatic batch.
    uint32 MinMergedStaticCount = 2u;
    // Maximum number of instances packed into one MergedStatic batch.
    uint32 MaxMergedStaticBatchSize = 64u;
    // Number of discrete LOD levels supported in histogram bucketing (clamped to >= 1).
    uint32 MaxLodLevels = 16u;
    // Route lone static instances (outside MergedStatic) to CachedByLod when true.
    bool   CacheLoneStaticByLod = true;
};

struct BlasClassifiedInstance
{
    uint64      InstanceId = 0u;
    uint64      GeometryId = 0u;
    uint32      EffectiveMinLod = 0u;
    uint32      EffectiveMaxLod = 0u;
    BlasRouting Routing = BlasRouting::UniqueDynamic;
    uint64      RepresentativeInstanceId = 0u;
    uint32      BatchOrCacheKey = 0u;
};

struct BlasGeometryClassSummary
{
    uint64 GeometryId = 0u;
    uint32 TotalInstances = 0u;
    uint32 SharedInstances = 0u;
    uint32 CachedByLodInstances = 0u;
    uint32 MergedStaticInstances = 0u;
    uint32 PrebuiltInstances = 0u;
    uint32 UniqueDynamicInstances = 0u;
    uint64 RepresentativeInstanceId = 0u;
    uint32 RepresentativeMinLod = 0u;
    uint32 RepresentativeMaxLod = 0u;
};

struct BlasSharingStats
{
    uint32 TotalInstances = 0u;
    uint32 RepresentativeCount = 0u;
    uint32 SharedExistingCount = 0u;
    uint32 CachedByLodCount = 0u;
    uint32 MergedStaticCount = 0u;
    uint32 MergedStaticBatchCount = 0u;
    uint32 PrebuiltCount = 0u;
    uint32 UniqueDynamicCount = 0u;
    uint32 UniqueBlasBuildsRequired = 0u;
    uint32 SharedOrReusedCount = 0u;
    float  ReductionRatio = 0.0f;
};

struct BlasSharingResult
{
    Vector<BlasClassifiedInstance>   Instances;
    Vector<BlasGeometryClassSummary> GeometryClasses;
    BlasSharingStats                 Stats;
};

/// Classifies a batch of scene instances into BLAS build/reuse routes using deterministic
/// LOD-range histogram election, static small-prop batching, and prebuilt/dynamic separation.
BlasSharingResult ClassifyBlasSharing(std::span<const BlasInstanceInput> instances,
                                      const BlasSharingConfig& config = {});

} // namespace GameEngine::Scene
