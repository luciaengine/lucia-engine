// Adapted from uraimo/NeDO.cpp v0.7.1 src/gpu.cpp (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// Ported from Dawn C++ API to standard WebGPU C API (wgpu-native) for macOS Metal / Vulkan / WebGPU.
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#include "Upstream/core.hpp"

#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#if defined(GE_NEDO_HAS_WGPU)
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>
#endif

namespace GameEngine::NedoBaker::Upstream
{
namespace
{

#if defined(GE_NEDO_HAS_WGPU)

std::mutex g_GpuMutex;
WGPUInstance g_Instance = nullptr;
WGPUAdapter g_Adapter = nullptr;
WGPUDevice g_Device = nullptr;
WGPUQueue g_Queue = nullptr;
bool g_AdapterHasF16 = false;
std::string g_AdapterName;

std::mutex g_ErrorMutex;
std::string g_Error;

WGPUStringView ToSv(std::string_view s) noexcept
{
    if (s.empty())
        return WGPU_STRING_VIEW_INIT;
    return WGPUStringView{s.data(), s.size()};
}

void ClearGpuError()
{
    std::lock_guard<std::mutex> lock(g_ErrorMutex);
    g_Error.clear();
}

void RecordGpuError(WGPUStringView msg)
{
    std::lock_guard<std::mutex> lock(g_ErrorMutex);
    if (g_Error.empty())
        g_Error.assign(msg.data ? msg.data : "Unknown WebGPU error", msg.length);
}

void CheckGpuError()
{
    std::lock_guard<std::mutex> lock(g_ErrorMutex);
    if (!g_Error.empty())
        throw std::runtime_error("WebGPU: " + g_Error);
}

void WaitForFlag(bool& done)
{
    while (!done)
    {
        if (g_Device)
            wgpuDevicePoll(g_Device, 1u, nullptr);
        else
            std::this_thread::yield();
        if (!done)
            std::this_thread::yield();
    }
    CheckGpuError();
}

void EnsureDeviceInitializedLocked(bool requestFp32Only)
{
    if (g_Device && (requestFp32Only || g_AdapterHasF16 || !g_AdapterHasF16))
    {
        ClearGpuError();
        return;
    }

    ClearGpuError();
    WGPUInstanceDescriptor idesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
    g_Instance = wgpuCreateInstance(&idesc);
    check(g_Instance != nullptr, "Failed to create WebGPU instance");

    struct AdapterResult
    {
        WGPUAdapter Adapter = nullptr;
        std::string Error;
    } adapterRes;

    WGPURequestAdapterOptions aopts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    aopts.powerPreference = WGPUPowerPreference_HighPerformance;
#ifdef __APPLE__
    aopts.backendType = WGPUBackendType_Metal;
#else
    aopts.backendType = WGPUBackendType_Vulkan;
#endif
    WGPURequestAdapterCallbackInfo aci = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    aci.mode = WGPUCallbackMode_AllowSpontaneous;
    aci.userdata1 = &adapterRes;
    aci.callback = [](WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView msg, void* ud1, void*) {
        auto* r = static_cast<AdapterResult*>(ud1);
        if (status == WGPURequestAdapterStatus_Success)
            r->Adapter = adapter;
        else if (msg.data && msg.length > 0)
            r->Error.assign(msg.data, msg.length);
    };
    wgpuInstanceRequestAdapter(g_Instance, &aopts, aci);
    if (!adapterRes.Adapter)
    {
        aopts.backendType = WGPUBackendType_Undefined;
        wgpuInstanceRequestAdapter(g_Instance, &aopts, aci);
    }
    check(adapterRes.Adapter != nullptr,
          adapterRes.Error.empty() ? "No WebGPU GPU adapter found" : adapterRes.Error.c_str());
    g_Adapter = adapterRes.Adapter;

    WGPUSupportedFeatures feats{};
    wgpuAdapterGetFeatures(g_Adapter, &feats);
    g_AdapterHasF16 = false;
    for (std::size_t i = 0; i < feats.featureCount; ++i)
    {
        if (feats.features[i] == WGPUFeatureName_ShaderF16)
        {
            g_AdapterHasF16 = true;
            break;
        }
    }
    wgpuSupportedFeaturesFreeMembers(feats);

    WGPULimits adapterLimits = WGPU_LIMITS_INIT;
    wgpuAdapterGetLimits(g_Adapter, &adapterLimits);

    std::vector<WGPUFeatureName> requiredFeatures;
    if (g_AdapterHasF16)
        requiredFeatures.push_back(WGPUFeatureName_ShaderF16);

    struct DeviceResult
    {
        WGPUDevice Device = nullptr;
        std::string Error;
    } deviceRes;

    WGPUDeviceDescriptor ddesc = WGPU_DEVICE_DESCRIPTOR_INIT;
    ddesc.label = ToSv("NedoBakerDevice");
    ddesc.requiredFeatureCount = requiredFeatures.size();
    ddesc.requiredFeatures = requiredFeatures.empty() ? nullptr : requiredFeatures.data();
    ddesc.requiredLimits = &adapterLimits;
    ddesc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
    ddesc.deviceLostCallbackInfo.callback =
        [](WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView msg, void*, void*) {
            if (reason != WGPUDeviceLostReason_Destroyed)
                RecordGpuError(msg);
        };
    ddesc.uncapturedErrorCallbackInfo.callback =
        [](WGPUDevice const*, WGPUErrorType, WGPUStringView msg, void*, void*) {
            RecordGpuError(msg);
        };

    WGPURequestDeviceCallbackInfo dci = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    dci.mode = WGPUCallbackMode_AllowSpontaneous;
    dci.userdata1 = &deviceRes;
    dci.callback = [](WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView msg, void* ud1, void*) {
        auto* r = static_cast<DeviceResult*>(ud1);
        if (status == WGPURequestDeviceStatus_Success)
            r->Device = device;
        else if (msg.data && msg.length > 0)
            r->Error.assign(msg.data, msg.length);
    };
    wgpuAdapterRequestDevice(g_Adapter, &ddesc, dci);
    if (!deviceRes.Device && g_AdapterHasF16)
    {
        // Retry without ShaderF16 if driver rejected device creation with it.
        g_AdapterHasF16 = false;
        ddesc.requiredFeatureCount = 0;
        ddesc.requiredFeatures = nullptr;
        deviceRes = {};
        wgpuAdapterRequestDevice(g_Adapter, &ddesc, dci);
    }
    check(deviceRes.Device != nullptr,
          deviceRes.Error.empty() ? "No WebGPU device available" : deviceRes.Error.c_str());
    g_Device = deviceRes.Device;
    g_Queue = wgpuDeviceGetQueue(g_Device);
    check(g_Queue != nullptr, "Failed to obtain WebGPU queue");

    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
    if (wgpuAdapterGetInfo(g_Adapter, &info) == WGPUStatus_Success)
    {
        const std::string dev(info.device.data ? info.device.data : "", info.device.length);
        const std::string desc(info.description.data ? info.description.data : "", info.description.length);
        g_AdapterName = dev + (desc.empty() ? "" : (" / " + desc));
        wgpuAdapterInfoFreeMembers(info);
    }
    if (g_AdapterName.empty())
        g_AdapterName = "WebGPU Adapter";
}

using Clock = std::chrono::steady_clock;
constexpr U kHashCells = 32768;

struct Kernel
{
    string name, module, signature;
    vector<string> resources;
    U binding(U i) const { return name == "finalize_pair_indirect" && i == 4 ? 7 : i; }
};

const Kernel kKernels[] = {
#include "Upstream/kernels.inc"
};

struct Compute
{
    Scene& s;
    std::map<string, WGPUBuffer> buffers;
    vector<WGPUBuffer> ownedBuffers;
    std::map<string, WGPUComputePipeline> pipelines;
    std::map<string, WGPUBindGroup> groups;
    vector<WGPUBindGroupLayout> layouts;
    vector<WGPUPipelineLayout> pipelineLayouts;
    vector<WGPUShaderModule> modules;
    struct FrameSlot
    {
        WGPUBuffer staging = nullptr;
        Floats pins;
    } frames[2];
    WGPUComputePassEncoder pass = nullptr;
    U n, g, f, h, e, grid, steps = 0;
    float invDt;
    Floats pins, targets, forces;
    bool surface;
    Words primitives;
    Words springs;

    explicit Compute(Scene& scene)
        : s(scene)
        , n(s.verts)
        , g(static_cast<U>(s.cloth.size()))
        , f(s.faces)
        , h(s.hinges)
        , e(s.edges)
        , grid(n / 64)
        , invDt(s.steps * s.fps)
        , pins(n * 4)
        , targets(s.animated ? n * 4 : 0)
        , surface(s.surfaceContacts())
        , springs((s.springs.size() + s.attachments.size()) * 20)
    {
        initialize();
        for (auto k : kKernels)
        {
            if (s.fp32 && (k.module == "nnEncodeF16" || k.module == "nnUpdateF16"))
            {
                k.module.resize(k.module.size() - 3);
                for (auto& resource : k.resources)
                    if (resource == "nedo-weights-f16")
                        resource = "nedo-weights-fp32";
            }
            if (!surface && k.module.starts_with("analyticSurface"))
                continue;
            if (k.name.starts_with("anim_body_") && !s.animated)
                continue;
            if (k.name == "eval_surface_attachments" && s.attachments.empty())
                continue;
            if (k.name == "dat_bounds" && !s.cachedBounds)
                continue;
            compile(k);
        }
        CheckGpuError();
    }

    ~Compute()
    {
        if (pass)
        {
            wgpuComputePassEncoderRelease(pass);
            pass = nullptr;
        }
        for (auto& [_, bg] : groups)
            if (bg)
                wgpuBindGroupRelease(bg);
        for (auto& [_, pl] : pipelines)
            if (pl)
                wgpuComputePipelineRelease(pl);
        for (auto pl : pipelineLayouts)
            if (pl)
                wgpuPipelineLayoutRelease(pl);
        for (auto l : layouts)
            if (l)
                wgpuBindGroupLayoutRelease(l);
        for (auto m : modules)
            if (m)
                wgpuShaderModuleRelease(m);
        for (auto& fr : frames)
            if (fr.staging)
                wgpuBufferRelease(fr.staging);
        for (auto b : ownedBuffers)
            if (b)
                wgpuBufferRelease(b);
    }

    WGPUBuffer allocate(const string& key, size_t bytes, WGPUBufferUsage mode = WGPUBufferUsage_Storage)
    {
        WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
        d.label = ToSv(key);
        d.size = std::max<size_t>(16, (bytes + 3u) & ~size_t(3u));
        d.usage = mode | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
        WGPUBuffer buf = wgpuDeviceCreateBuffer(g_Device, &d);
        check(buf != nullptr, "Failed to allocate WebGPU buffer");
        ownedBuffers.push_back(buf);
        buffers[key] = buf;
        return buf;
    }

    template <class T>
    void upload(const string& key, const vector<T>& data)
    {
        if (data.empty())
            return;
        WGPUBuffer buf = buffers.at(key);
        check(data.size() * sizeof(T) <= wgpuBufferGetSize(buf), "Upload too large");
        wgpuQueueWriteBuffer(g_Queue, buf, 0, data.data(), data.size() * sizeof(T));
    }

    void uniform(const string& name, Words data)
    {
        if (!buffers.contains(name))
            allocate(name, data.size() * 4, WGPUBufferUsage_Uniform);
        upload(name, data);
    }

    void initialize()
    {
        auto& b = s.buffers;
        auto& counters = b["counters"];
        counters.resize(96);
        counters[78] = counters[87] = bits(1);
        counters[80] = counters[81] = counters[82] = ~0u;
        auto& refresh = b["refreshFlag"];
        refresh.resize(16);
        refresh[4] = refresh[5] = refresh[6] = ~0u;
        refresh[10] = bits(1);
        b["finalizeGateArgs"] = b["ctrlIndirectArgs"] = {0, 1, 1, 0};
        b["indirectArgs"].resize(64);
        for (auto& [key, v] : b)
        {
            WGPUBufferUsage mode = WGPUBufferUsage_Storage;
            if (key.ends_with("Args"))
                mode |= WGPUBufferUsage_Indirect;
            allocate(key, v.size() * 4, mode);
            upload(key, v);
        }
        for (auto k : {"velCurr", "velPrev", "inertial", "pinTargets", "extForce", "gradBuf", "rawGrad",
                       "histGrad", "histUpd", "direction", "proposed", "dispBuf"})
            allocate(k, n * 16);
        if (s.animated)
        {
            allocate("animNextTarget", n * 16);
            uniform("uAnimPredict", {n, 1, bits(1), 0});
            uniform("uAnimRest", {f, 0, 0, 0});
            uniform("uAnimLap", {e, 0, 0, 0});
        }
        else
            buffers["animNextTarget"] = buffers.at("posMass");
        if (!s.attachments.empty())
            uniform("uSurface", {U(s.attachments.size()), 0, 0, 0});
        Floats velocities;
        for (const auto& l : s.cloth)
            if (!l.velocities.empty())
            {
                if (velocities.empty())
                    velocities.resize(4 * n);
                for (U i = 0; i < l.pose.count; i++)
                {
                    auto v = l.velocities.data() + 3 * i;
                    std::copy_n(v, 3, velocities.data() + 4 * (l.offset + i));
                }
            }
        upload("velCurr", velocities);
        upload("velPrev", velocities);
        allocate("bodyAabbs", g * 32);
        allocate("bodyCull", g * 512);
        allocate("wakeSticky", 16);
        allocate("h0AndV", n * (s.fp32 ? 768 : 384));
        allocate("groupStats", s.groups * 16);
        const bool indexedPool = s.groups > g || (s.deterministic && s.scaleScope == "component");
        U slots = s.deterministic ? (indexedPool ? n : n / 32) : s.groups * 32;
        allocate("poolBuckets", slots * 96 * 4);
        allocate("fixedForces", s.deterministic ? n * 32 : 32);
        buffers["forceAccum"] = buffers.at(s.deterministic ? "fixedForces" : "gradBuf");
        allocate("faceCornerGrad", f * 48);
        allocate("hingeCornerGrad", std::max(1u, h) * 64);
        for (auto k : {"hinges", "hingeMat", "stitchesBuf", "tets"})
            if (!buffers.contains(k))
                allocate(k, 32);
        allocate("faceCenters", f * 32);
        allocate("edgeCenters", e * 32);
        allocate("faceOrder", f * 256);
        allocate("edgeOrder", e * 256);
        allocate("faceHashMeta", 272);
        allocate("edgeHashMeta", 272);
        allocate("hashCounts", kHashCells * 8);
        allocate("hashOffsets", (kHashCells + 3 + g) * 8);
        allocate("hashBlockSums", 1024);
        const U vt = s.vtBufferSize, ee = s.eeBufferSize;
        allocate("vtPairsRaw", vt * 8);
        allocate("eePairsRaw", ee * 8);
        allocate("vtPairs", vt * 8);
        allocate("eePairs", ee * 8);
        allocate("fractionsU32", n * 4);
        allocate("analyticColliders", std::max<size_t>(16, s.primitives.size()) * 112);
        allocate("datBounds", s.cachedBounds ? (n + f + e) * 32 : 32);
        uniform("uBounds", {n, f, e, 0});
        allocate("springsBuf", std::max<size_t>(5120, springs.size() * 4));
        allocate("pinDatCorr", n * 24);
        allocate("packedPos", n * 12);
        allocate("packedNormU32", n * 12);
        allocate("diagU32", 16);

        WGPUBufferDescriptor stage = WGPU_BUFFER_DESCRIPTOR_INIT;
        stage.label = ToSv("NedoReadbackStaging");
        stage.size = n * 16 + 32 * s.steps;
        stage.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
        for (auto& frame : frames)
        {
            frame.staging = wgpuDeviceCreateBuffer(g_Device, &stage);
            check(frame.staging != nullptr, "Failed to allocate readback staging buffer");
        }

        double radius = s.queryRadius(), limit = .5 * s.datGamma * radius;
        auto dt = bits(1. / invDt), friction = bits(s.frictionEps / invDt), body = bits(s.bodyRadius),
             cloth = bits(s.clothRadius), query = bits(radius), gamma = bits(s.datGamma);
        for (size_t i = 0; i < s.colliders.size(); i++)
        {
            auto& m = s.colliders[i].mesh;
            auto key = "trimesh-" + std::to_string(i + 1) + "-";
            allocate(key + "planes", n * 48);
            allocate(key + "motion", s.colliders[i].pose.count * 12);
            allocate(key + "bvh", m.triangles.size() / 3 * 64);
            allocate(key + "verts", s.colliders[i].pose.count * 32);
            allocate(key + "tris", m.triangles.size() / 3 * 16);
            uniform(key + "uniform", {0,
                                      0,
                                      0,
                                      bits(s.colliders[i].friction),
                                      0,
                                      0,
                                      0,
                                      bits(s.colliders[i].queryDistance),
                                      0,
                                      0,
                                      0,
                                      bits(1),
                                      0,
                                      0,
                                      0,
                                      bits(1),
                                      body,
                                      bits(s.bodyStiffness()),
                                      friction,
                                      n,
                                      s.colliders[i].filter,
                                      U(closedSurface(m.triangles)),
                                      0,
                                      0});
        }
        uniform("uPredict", Words(12));
        uniform("uVertexBase", Words(12));
        uniform("uClothStretch", {f, bits(invDt), 0, 0});
        uniform("uClothBend", {h, 0, 0, 0});
        uniform("uGather", {n, 0, 0, 0});
        U indexed = s.scaleScope == "component";
        uniform("uNnReduce",
                {n, s.groups, indexed, U(s.deterministic), bits(std::log(limit)), 0, 0, 0});
        uniform("uNnStage", {n, s.groups, n / 32, 32, bits(std::log(limit)), U(indexedPool),
                             U(s.deterministic), 0});
        uniform("uScan", {kHashCells, kHashCells + 3, kHashCells / 256, 0});
        uniform("uUtilHashCells", {kHashCells * 2, 0, 0, 0});
        uniform("uUtilVerts", {n, 0, 0, 0});
        uniform("uExportForce", {n, f, 0, 1});
        uniform("uConstraints", {U(springs.size() / 20), U(s.stitches.size()), bits(invDt), 0});
        uniform("uContactEval",
                {cloth, bits(s.clothStiffness), friction, bits(s.edgeEps), vt, ee, body,
                 bits(s.bodyStiffness())});
        uniform("uHashFace", {f, 0, query, kHashCells, 31, 5, 10, 29});
        uniform("uHashEdge", {e, 1, query, kHashCells, 31, 5, 10, 29});
        uniform("uQueryVt", {n, f, query, vt, kHashCells, 31, 5, 10, 29, 0, 0, 0});
        uniform("uQueryEe", {e, query, bits(s.edgeEps), ee, kHashCells, 31, 5, 10, 29, kHashCells + 3, 0, 0});
        uniform("uDatInitPredict", {n, U(s.primitives.size()), gamma, body, 1, 0, 0, 0});
        uniform("uDatInitIter", {n, U(s.primitives.size()), gamma, body, 0, 0, 0, 0});
        uniform("uDatPair", {gamma, vt, ee, s.cachedBounds ? n : 0});
        uniform("uDatEdgePair", {gamma, vt, ee, s.cachedBounds ? n + f : 0});
        uniform("uBucketCompact", {vt, ee, 0, 0});
        U cutoff = s.animated ? bits(std::max(s.clothRadius, s.bodyRadius)) : cloth;
        uniform("uDriftCutoff", {n, query, cutoff, vt, ee, 0, 0, 0});
        U i = 0;
        for (auto name : {"uDatCommitInit", "uDatCommitIter", "uDatCommitRetry"})
            uniform(name, {n, bits(limit), bits(limit * (1 - 1e-6)), i++});
        uniform("uDatPinSweepRetry", {gamma, vt, ee, n, bits(.75 * limit), bits(limit), 0, 0});
        uniform("uDatPinSweepFinal", {gamma, vt, ee, n, 0, bits(limit), 0, 0});
        uniform("uIndirectForce", {n, f, e, vt, ee, 1, kHashCells, 0, 0, query, cutoff, 0});
        uniform("uIndirectCond", {n, f, e, vt, ee, 0, kHashCells, 0, 0, query, cutoff, 0});
        uniform("uBroadphase",
                {g, n, U(s.primitives.size()), (kHashCells + 3) * 2, dt, bits(.05 + radius), 0, 0});
    }

    void compile(const Kernel& k)
    {
        string source = shaders.at(k.module);
        if (k.module == "nnEncodeF16" || k.module == "nnUpdateF16")
            source += shaders.at("nnGemmF16");
        if (!k.resources.empty() && k.resources.back() == "forceAccum")
            source += shaders.at(s.deterministic ? "fixedForceAdd" : "floatForceAdd");

        WGPUShaderSourceWGSL code = WGPU_SHADER_SOURCE_WGSL_INIT;
        code.code = ToSv(source);
        WGPUShaderModuleDescriptor sd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
        sd.nextInChain = &code.chain;
        sd.label = ToSv(k.module);
        WGPUShaderModule mod = wgpuDeviceCreateShaderModule(g_Device, &sd);
        check(mod != nullptr, "Failed to create WGSL shader module");
        modules.push_back(mod);

        WGPUComputePipelineDescriptor d = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        d.label = ToSv(k.name);
        d.compute.module = mod;
        d.compute.entryPoint = ToSv(k.name);

        if (!k.signature.empty())
        {
            vector<WGPUBindGroupLayoutEntry> entries;
            entries.reserve(k.signature.size());
            for (char c : k.signature)
            {
                WGPUBindGroupLayoutEntry x = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
                x.binding = k.binding(static_cast<U>(entries.size()));
                x.visibility = WGPUShaderStage_Compute;
                x.buffer.type = c == 'U'   ? WGPUBufferBindingType_Uniform
                                : c == 'R' ? WGPUBufferBindingType_ReadOnlyStorage
                                           : WGPUBufferBindingType_Storage;
                entries.push_back(x);
            }
            WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
            desc.entryCount = entries.size();
            desc.entries = entries.data();
            WGPUBindGroupLayout layout = wgpuDeviceCreateBindGroupLayout(g_Device, &desc);
            check(layout != nullptr, "Failed to create bind group layout");
            layouts.push_back(layout);

            WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
            pl.bindGroupLayoutCount = 1;
            pl.bindGroupLayouts = &layout;
            WGPUPipelineLayout pLayout = wgpuDeviceCreatePipelineLayout(g_Device, &pl);
            check(pLayout != nullptr, "Failed to create pipeline layout");
            pipelineLayouts.push_back(pLayout);
            d.layout = pLayout;
        }

        WGPUComputePipeline pipeline = wgpuDeviceCreateComputePipeline(g_Device, &d);
        check(pipeline != nullptr, "Failed to create compute pipeline");
        pipelines[k.name] = pipeline;
        CheckGpuError();

        auto bind = [&](const string& variant, const vector<string>& keys) {
            vector<WGPUBindGroupEntry> entries;
            entries.reserve(keys.size());
            for (const auto& key : keys)
            {
                if (!buffers.contains(key))
                    throw std::runtime_error("Missing buffer " + key);
                WGPUBindGroupEntry item = WGPU_BIND_GROUP_ENTRY_INIT;
                item.buffer = buffers.at(key);
                item.binding = k.binding(static_cast<U>(entries.size()));
                item.size = wgpuBufferGetSize(item.buffer);
                entries.push_back(item);
            }
            WGPUBindGroupLayout bgl = wgpuComputePipelineGetBindGroupLayout(pipeline, 0);
            WGPUBindGroupDescriptor bg = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
            bg.layout = bgl;
            bg.entryCount = entries.size();
            bg.entries = entries.data();
            WGPUBindGroup group = wgpuDeviceCreateBindGroup(g_Device, &bg);
            wgpuBindGroupLayoutRelease(bgl);
            check(group != nullptr, "Failed to create bind group");
            groups[k.name + variant] = group;
        };

        if (k.name.starts_with("trimesh_"))
        {
            for (size_t i = 0; i < s.colliders.size(); ++i)
            {
                auto keys = k.resources;
                for (auto& key : keys)
                    if (key.starts_with("trimesh-"))
                        key.replace(8, 1, std::to_string(i + 1));
                bind(std::to_string(i), keys);
            }
            return;
        }
        bind("", k.resources);
        auto variant = [&](const string& suffix, const string& key) {
            auto v = k.resources;
            v[0] = key;
            bind(suffix, v);
        };
        if (k.name == "prepare_refresh_indirect")
            variant("cond", "uIndirectCond");
        if (k.name == "dat_apply_commit")
        {
            variant("init", "uDatCommitInit");
            variant("iter", "uDatCommitIter");
        }
        if (k.name == "dat_init" || k.name.starts_with("dat_analytic_surface"))
            variant("iter", "uDatInitIter");
        if (k.name.starts_with("dat_pin_sweep"))
            variant("final", "uDatPinSweepFinal");
        if (!k.resources.empty() && k.resources[0] == "uHashFace")
            bind("edge", {"uHashEdge", "candPin", "surfEdges", "edgeCenters", "hashCounts",
                          "edgeHashMeta", "edgeOrder", "hashOffsets"});
    }

    void bind(const string& key, const string& mode)
    {
        wgpuComputePassEncoderSetPipeline(pass, pipelines.at(key));
        wgpuComputePassEncoderSetBindGroup(pass, 0, groups.at(key + mode), 0, nullptr);
    }

    void run(const string& key, U count, const string& mode = "")
    {
        if (count)
        {
            bind(key, mode);
            wgpuComputePassEncoderDispatchWorkgroups(pass, count, 1, 1);
        }
    }

    void indirect(const string& key, U offset, const string& mode = "",
                  const string& args = "indirectArgs")
    {
        bind(key, mode);
        wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, buffers.at(args), offset);
    }

    void refresh(bool force = false)
    {
        run("prepare_refresh_indirect", 1, force ? "" : "cond");
        indirect("cond_zero_u32", 84);
        for (auto k : {"hash_centers_extent", "hash_keys_histogram"})
        {
            indirect(k, 24);
            indirect(k, 36, "edge");
        }
        indirect("scan_blocks", 60);
        indirect("scan_block_sums", 72);
        indirect("scan_add_offsets", 60);
        indirect("hash_scatter", 24);
        indirect("hash_scatter", 36, "edge");
        indirect("query_vt", 48);
        indirect("query_ee", 36);
        indirect("cond_copy_vec4", 48);
        indirect("finalize_pair_indirect", 0, "", "finalizeGateArgs");
        indirect("bucket_scatter_vt", 96);
        indirect("bucket_scatter_ee", 108);
    }

    void project(bool neural, bool retry, bool sweep, bool last)
    {
        if (neural)
            run("nn_propose_dat_init", grid);
        else if (retry)
            indirect("dat_init", 48, "iter");
        else
            run("dat_init", grid);
        if (surface)
        {
            if (retry)
            {
                indirect("dat_analytic_surface", 24, "iter");
                indirect("dat_analytic_surface_apply", 48, "iter");
            }
            else
            {
                const string mode = neural ? "iter" : "";
                run("dat_analytic_surface", ceilDiv(f, 64), mode);
                run("dat_analytic_surface_apply", grid, mode);
            }
        }
        if (sweep)
        {
            string mode = last ? "final" : "";
            indirect("dat_pin_sweep_vt", retry ? 96 : 0, mode);
            indirect("dat_pin_sweep_ee", retry ? 108 : 12, mode);
            if (retry)
                indirect("dat_pin_sweep_apply", 48, mode);
            else
                run("dat_pin_sweep_apply", grid, mode);
        }
        if (!retry)
        {
            indirect("reduce_drift_disp_dat", 204);
            indirect("finalize_dat_cutoff", 0, "", "ctrlIndirectArgs");
        }
        if (s.cachedBounds)
            indirect("dat_bounds", retry ? 228 : 216);
        indirect("dat_vt_truncate", retry ? 180 : 156);
        indirect("dat_ee_truncate", retry ? 192 : 168);
        string mode = neural ? "iter" : sweep && !last ? "" : "init";
        if (retry)
            indirect("dat_apply_commit", 48, mode);
        else
            run("dat_apply_commit", grid, mode);
        refresh();
    }

    void iterate()
    {
        run("vertex_base_grad", grid);
        for (size_t i = 0; i < s.colliders.size(); ++i)
            run("trimesh_bvh_contact", grid, std::to_string(i));
        run("cloth_stretch_elements", ceilDiv(f, 64));
        run("cloth_bend_elements", ceilDiv(h, 64));
        run("gather_corner_grad_pair", grid);
        if (s.animated)
            run("anim_body_laplacian", ceilDiv(e, 64));
        run("eval_surface_attachments", ceilDiv(static_cast<U>(s.attachments.size()), 64));
        run("eval_constraints", ceilDiv(static_cast<U>(std::max(springs.size() / 20, s.stitches.size())), 64));
        indirect("cloth_vt_gradient", 132);
        indirect("cloth_ee_gradient", 144);
        if (surface)
            run("analytic_surface_grad", ceilDiv(f, 64));
        run("nn_reduce_peak", ceilDiv(n, 128));
        run("nn_reduce_per_group", s.groups);
        run("nn_encode", n / 32);
        run("nn_update", n / 32);
        run("nn_scale_head", s.groups);
        project(true, false, false, true);
    }

    void advance(U frame, U sub)
    {
        double fraction = double(sub + 1) / s.steps;
        if (!s.forces.empty())
        {
            s.sampleForces(frame, sub, forces);
            upload("extForce", forces);
        }
        if (!sub)
        {
            auto [x, y, z] = s.gravity[frame];
            uniform("uPredict",
                    {bits(1. / invDt), bits(invDt), bits(x), bits(y), bits(z), bits(std::hypot(x, y, z)),
                     s.initialization == "inertial"  ? 0u
                     : s.initialization == "gravity" ? 2u
                                                     : 1u,
                     n, 1, 0, 0, 0});
            uniform("uVertexBase",
                    {bits(invDt * invDt), bits(x), bits(y), bits(z), bits(s.bodyRadius),
                     bits(s.bodyStiffness()), bits(s.frictionEps / invDt), n, U(s.primitives.size()), f, 0, 0});
        }
        for (size_t i = 0; i < s.colliders.size(); i++)
        {
            auto& c = s.colliders[i];
            auto& mesh = c.mesh;
            c.pose.sample(frame, fraction, mesh.positions);
            auto prefix = "trimesh-" + std::to_string(i + 1) + "-";
            if (c.pose.data.size() > mesh.positions.size())
            {
                auto prev = steps ? mesh.previous.data() : c.pose.data.data();
                Floats delta(mesh.positions.size());
                for (size_t j = 0; j < delta.size(); ++j)
                    delta[j] = mesh.positions[j] - prev[j];
                upload(prefix + "motion", delta);
            }
            if (mesh.update(s.cachedBounds))
            {
                upload(prefix + "bvh", mesh.nodes);
                if (!s.cachedBounds || !steps)
                    upload(prefix + "tris", mesh.ordered);
                upload(prefix + "verts", mesh.vertices);
            }
        }
        primitives.clear();
        double motion = 0;
        for (const auto& c : s.primitives)
            motion = std::max(motion, c.pack(frame, sub, s.steps, primitives));
        upload("analyticColliders", primitives);
        for (auto& layer : s.cloth)
            if (!layer.lining)
            {
                layer.pose.sample(frame, fraction, layer.current);
                if (layer.animated)
                {
                    for (U i = 0; i < layer.pose.count; i++)
                    {
                        auto ptr = targets.data() + 4 * (layer.offset + i);
                        auto src = layer.current.data() + 3 * i;
                        auto prev = steps ? ptr : layer.pose.data.data() + 3 * i;
                        motion = std::max(motion, std::hypot(double(src[0]) - prev[0],
                                                             double(src[1]) - prev[1],
                                                             double(src[2]) - prev[2]));
                        std::copy_n(src, 3, ptr);
                    }
                }
                for (U id : layer.pins)
                {
                    auto src = layer.current.data() + 3 * id;
                    auto target = pins.data() + 4 * (id + layer.offset);
                    if (steps)
                        motion = std::max(motion, std::hypot(double(src[0]) - target[0],
                                                             double(src[1]) - target[1],
                                                             double(src[2]) - target[2]));
                    std::copy_n(src, 3, target);
                }
            }
        upload("pinTargets", pins);
        if (s.animated)
            upload("animNextTarget", targets);
        for (size_t i = 0; i < s.springs.size(); i++)
        {
            const auto& a = s.springs[i];
            auto& layer = s.cloth.at(a.layer);
            auto p = &springs[i * 20];
            for (U k = 0; k < 3; k++)
                p[k] = bits(layer.current[3 * a.index + k]);
            p[3] = bits(a.stiffness);
            p[4] = layer.offset + a.index;
            p[5] = p[6] = p[7] = layer.offset;
            p[8] = bits(1);
            p[12] = bits(a.limit);
            p[13] = bits(a.damping);
            p[14] = bits(1);
        }
        for (U i = 0; i < s.attachments.size(); i++)
        {
            const auto& a = s.attachments[i];
            auto p = &springs[20 * (s.springs.size() + i)];
            p[3] = bits(a.stiffness);
            p[4] = s.cloth[a.layer].offset + a.vertex;
            p[8] = bits(1);
            p[12] = bits(a.maxForce);
            p[13] = bits(a.damping);
            p[14] = bits(1);
        }
        upload("springsBuf", springs);

        WGPUCommandEncoderDescriptor encDesc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(g_Device, &encDesc);
        wgpuCommandEncoderClearBuffer(encoder, buffers.at("diagU32"), 0, 12);
        wgpuCommandEncoderClearBuffer(encoder, buffers.at("refreshFlag"), 8, 4);

        WGPUComputePassDescriptor passDesc = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
        pass = wgpuCommandEncoderBeginComputePass(encoder, &passDesc);
        run("reduce_body_aabbs", g);
        run("cull_body_broadphase", ceilDiv(g, 64));
        for (size_t i = 0; i < s.colliders.size(); ++i)
            run("trimesh_query", grid, std::to_string(i));
        run("predict_step", grid);
        if (s.animated)
        {
            run("anim_body_predict", grid);
            run("anim_body_rest_shape", ceilDiv(f, 64));
        }
        if (!steps || g > 1 || !s.reuseContacts)
            refresh(!steps || !s.reuseContacts);
        constexpr U repeats = 8;
        for (U i = 0; i < repeats; i++)
            project(false, i != 0, motion > 0 || surface, i + 1 == repeats);
        for (U i = 0; i < s.iterations; i++)
            iterate();
        run("finalize_step", grid);
        run("export_pack_pos_and_zero_norm", grid);
        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);
        pass = nullptr;

        auto& slot = frames[frame % 2];
        WGPUBuffer staging = slot.staging;
        auto base = n * 16 + sub * 32;
        wgpuCommandEncoderCopyBufferToBuffer(encoder, buffers.at("counters"), 0, staging, base, 16);
        wgpuCommandEncoderCopyBufferToBuffer(encoder, buffers.at("diagU32"), 4, staging, base + 16, 8);
        wgpuCommandEncoderCopyBufferToBuffer(encoder, buffers.at("refreshFlag"), 8, staging, base + 24, 4);
        if (sub + 1 == s.steps)
        {
            slot.pins = pins;
            wgpuCommandEncoderCopyBufferToBuffer(encoder, buffers.at("posMass"), 0, staging, 0, n * 16);
        }

        WGPUCommandBufferDescriptor cbDesc = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
        WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, &cbDesc);
        wgpuQueueSubmit(g_Queue, 1, &commands);
        wgpuCommandBufferRelease(commands);
        wgpuCommandEncoderRelease(encoder);
        steps++;
        CheckGpuError();
    }

    void read(float* target, Result& result, U frame)
    {
        WGPUBuffer staging = frames[frame % 2].staging;
        const auto& framePins = frames[frame % 2].pins;
        const size_t stagingSize = static_cast<size_t>(wgpuBufferGetSize(staging));
        const bool last = (frame + 1 == s.frames);

        bool done = false;
        WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        mci.mode = WGPUCallbackMode_AllowSpontaneous;
        mci.userdata1 = &done;
        mci.callback = [](WGPUMapAsyncStatus status, WGPUStringView msg, void* ud1, void*) {
            if (status != WGPUMapAsyncStatus_Success)
                RecordGpuError(msg);
            *static_cast<bool*>(ud1) = true;
        };
        wgpuBufferMapAsync(staging, WGPUMapMode_Read, 0, stagingSize, mci);
        WaitForFlag(done);

        const U* data = static_cast<const U*>(wgpuBufferGetConstMappedRange(staging, 0, stagingSize));
        check(data != nullptr, "Readback failed");
        for (U j = 0; j < s.steps; j++)
        {
            auto p = data + 4 * n + j * 8;
            check(p[5] != 2, "Deterministic force accumulator overflow or nonfinite force");
            check(!p[2], "Vertex-triangle contact overflow. Increase vtBufferSize");
            check(!p[3], "Edge-edge contact overflow. Increase eeBufferSize");
            check(!p[5] && !p[6], "Contact overflow or invalid GPU position");
        }
        for (const auto& l : s.cloth)
        {
            for (U i = 0; i < l.pose.count; i++)
            {
                auto p = data + 4 * (l.offset + i);
                for (U k = 0; k < 3; k++)
                {
                    check(std::isfinite(fp(p[k])), "Nonfinite position");
                    if (!l.lining)
                        target[i * 3 + k] = fp(p[k]);
                }
            }
            for (U i : l.pins)
            {
                auto p = target + 3 * i;
                auto q = &framePins[4 * (l.offset + i)];
                result.pinMM = std::max(result.pinMM,
                                        1000. * std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]));
            }
            if (last && l.lining)
            {
                const auto& host = s.cloth.at(l.hostLayer);
                vector<double> gaps;
                gaps.reserve(l.pose.count);
                for (U i = 0; i < l.pose.count; ++i)
                {
                    auto p = data + 4 * (l.offset + i);
                    auto q = data + 4 * (host.offset + l.host[i]);
                    gaps.push_back(1000. * std::hypot(double(fp(p[0])) - fp(q[0]),
                                                      double(fp(p[1])) - fp(q[1]),
                                                      double(fp(p[2])) - fp(q[2])));
                }
                check(!gaps.empty(), "Empty interlining");
                std::sort(gaps.begin(), gaps.end());
                result.linings.push_back({gaps[95 * gaps.size() / 100], gaps.back()});
            }
            if (!l.lining)
                target += l.pose.count * 3;
        }
        wgpuBufferUnmap(staging);
    }
};

#endif // GE_NEDO_HAS_WGPU

} // namespace

string probe(bool& fp32)
{
#if defined(GE_NEDO_HAS_WGPU)
    std::lock_guard<std::mutex> lock(g_GpuMutex);
    EnsureDeviceInitializedLocked(fp32);
    fp32 = fp32 || !g_AdapterHasF16;
    return g_AdapterName;
#else
    fp32 = true;
    throw std::runtime_error("WebGPU backend (wgpu-native) is not enabled in this build.");
#endif
}

Result simulate(Scene& s, bool newer)
{
#if defined(GE_NEDO_HAS_WGPU)
    std::lock_guard<std::mutex> lock(g_GpuMutex);
    auto start = Clock::now();
    Result r;
    EnsureDeviceInitializedLocked(s.fp32);
    s.fp32 = s.fp32 || !g_AdapterHasF16;
    r.adapter = g_AdapterName;
    s.weights(s.fp32 ? (newer ? model08fp32 : model05fp32) : (newer ? model08fp16 : model05fp16));
    Compute compute(s);
    r.xyz.resize(static_cast<size_t>(s.frames) * s.stride);
    auto p = r.xyz.data();
    for (const auto& l : s.cloth)
        if (!l.lining)
            p = std::copy_n(l.pose.data.begin(), 3 * l.pose.count, p);
    auto go = Clock::now();
    r.setup = std::chrono::duration<double>(go - start).count();
    auto read = [&](U frame) {
        compute.read(r.xyz.data() + static_cast<size_t>(frame) * s.stride, r, frame);
    };
    for (U i = 1; i < s.frames; i++)
    {
        for (U j = 0; j < s.steps; j++)
            compute.advance(i, j);
        if (i > 2)
            read(i - 1);
        if (i == 1 || i + 1 == s.frames)
            read(i);
        if (i == 1)
            r.first = std::chrono::duration<double>(Clock::now() - go).count();
    }
    r.seconds = std::chrono::duration<double>(Clock::now() - go).count();
    CheckGpuError();
    return r;
#else
    (void)s;
    (void)newer;
    throw std::runtime_error("WebGPU backend (wgpu-native) is not enabled in this build.");
#endif
}

} // namespace GameEngine::NedoBaker::Upstream
