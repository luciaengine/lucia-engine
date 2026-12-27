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

    m_Compiled = m_SeedKernel && m_FieldKernel && m_SettleKernel && m_SpreadKernel && m_LimitKernel;
    return m_Compiled;
}

bool IntertidalRockVolume::Bake(float voxel, const std::function<void(float)>& progress,
                                std::string* outError)
{
    if (m_Texture.Handle && std::abs(voxel - m_Voxel) < 1e-6f)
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
    m_Voxel = voxel;
    ++m_Version;
    if (progress)
        progress(1.0f);
    return true;
}

void IntertidalRockVolume::Destroy()
{
    m_Gpu.DestroyTexture(m_Texture);
    m_Voxel = 0.0f;
}

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
