// Ported from jeantimex/Intertidal web/src/core/gpu.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalGpu.h"

#include "Logger/Logger.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <regex>
#include <sstream>
#include <unordered_set>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace GameEngine::Intertidal
{
namespace
{

const std::unordered_set<std::string>& UnfilterableTextureNames()
{
    static const std::unordered_set<std::string> kNames{"previousDepth", "rockDepthTexture", "depthTexture"};
    return kNames;
}

std::filesystem::path ExecutableDirectory()
{
#if defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0)
    {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0)
            return std::filesystem::path(buf.c_str()).parent_path();
    }
#endif
    std::error_code ec;
    return std::filesystem::current_path(ec);
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
WGPUStringView ToSv(std::string_view s) noexcept
{
    if (s.empty())
        return WGPU_STRING_VIEW_INIT;
    return WGPUStringView{s.data(), s.size()};
}

WGPUBlendState MakeBlendState(RenderBlendMode mode, bool& outEnabled) noexcept
{
    WGPUBlendState state = WGPU_BLEND_STATE_INIT;
    outEnabled = (mode != RenderBlendMode::None);
    if (!outEnabled)
        return state;

    state.alpha.operation = WGPUBlendOperation_Add;
    state.alpha.srcFactor = WGPUBlendFactor_Zero;
    state.alpha.dstFactor = WGPUBlendFactor_One;

    switch (mode)
    {
    case RenderBlendMode::Add:
        state.color = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_One};
        break;
    case RenderBlendMode::Over:
        state.color = {WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_OneMinusSrcAlpha};
        break;
    case RenderBlendMode::PremultipliedLayer:
        state.color = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha};
        break;
    case RenderBlendMode::AddKeepHighest:
        state.color = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_One};
        state.alpha = {WGPUBlendOperation_Max, WGPUBlendFactor_One, WGPUBlendFactor_One};
        break;
    case RenderBlendMode::None:
        break;
    }
    return state;
}

void ReleaseProgramLayouts(GpuProgram& program)
{
    if (program.PipelineLayout)
    {
        wgpuPipelineLayoutRelease(program.PipelineLayout);
        program.PipelineLayout = nullptr;
    }
    for (WGPUBindGroupLayout layout : program.BindGroupLayouts)
    {
        if (layout)
            wgpuBindGroupLayoutRelease(layout);
    }
    program.BindGroupLayouts.clear();
    for (auto& [key, bg] : program.BindGroupCache)
    {
        if (bg)
            wgpuBindGroupRelease(bg);
    }
    program.BindGroupCache.clear();
}
#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace

std::filesystem::path ResolveDefaultShadersDirectory()
{
    std::vector<std::filesystem::path> candidates;
    const std::filesystem::path exeDir = ExecutableDirectory();
    if (!exeDir.empty())
    {
        candidates.push_back(exeDir / "Packages" / "intertidal" / "Assets" / "Shaders");
        candidates.push_back(exeDir / ".." / "Resources" / "Packages" / "intertidal" / "Assets" / "Shaders");
        candidates.push_back(exeDir / ".." / "Packages" / "intertidal" / "Assets" / "Shaders");
    }

    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec && !cwd.empty())
    {
        candidates.push_back(cwd / "Packages" / "intertidal" / "Assets" / "Shaders");
    }

#if defined(GE_INTERTIDAL_SHADERS_DIR)
    candidates.emplace_back(GE_INTERTIDAL_SHADERS_DIR);
#endif

    for (const auto& path : candidates)
    {
        std::error_code checkEc;
        if (std::filesystem::is_directory(path, checkEc) &&
            std::filesystem::is_regular_file(path / "shared" / "common.wgsl", checkEc))
        {
            return std::filesystem::weakly_canonical(path, checkEc);
        }
    }
    return {};
}

bool ShaderLibrary::LoadFromDirectory(const std::filesystem::path& directory, std::string* outError)
{
    m_Files.clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec))
    {
        if (outError)
            *outError = "Intertidal shader directory not found: " + directory.string();
        return false;
    }

    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory, ec))
    {
        if (!entry.is_regular_file(ec))
            continue;
        if (entry.path().extension() != ".wgsl")
            continue;

        const std::string stem = entry.path().stem().string();
        if (m_Files.find(stem) != m_Files.end())
        {
            if (outError)
                *outError = "Duplicate WGSL shader name: " + stem;
            return false;
        }

        std::ifstream file(entry.path(), std::ios::binary);
        if (!file)
        {
            if (outError)
                *outError = "Failed to open WGSL shader: " + entry.path().string();
            return false;
        }
        std::ostringstream ss;
        ss << file.rdbuf();
        m_Files.emplace(stem, ss.str());
    }

    if (m_Files.empty())
    {
        if (outError)
            *outError = "No WGSL shaders found in: " + directory.string();
        return false;
    }
    return true;
}

bool ShaderLibrary::Contains(std::string_view name) const
{
    return m_Files.find(std::string(name)) != m_Files.end();
}

const std::string* ShaderLibrary::Find(std::string_view name) const
{
    const auto it = m_Files.find(std::string(name));
    return (it != m_Files.end()) ? &it->second : nullptr;
}

bool ShaderLibrary::Join(const std::vector<std::string_view>& names, std::string& outCode,
                         std::string* outError) const
{
    outCode.clear();
    std::size_t total = 0u;
    for (std::string_view name : names)
    {
        const std::string* src = Find(name);
        if (!src)
        {
            if (outError)
                *outError = "Missing WGSL shader: " + std::string(name);
            return false;
        }
        total += src->size() + 1u;
    }
    outCode.reserve(total);
    for (std::string_view name : names)
    {
        outCode.append(*Find(name));
        outCode.push_back('\n');
    }
    return true;
}

std::string StripWgslComments(std::string_view code)
{
    std::string out;
    out.reserve(code.size());
    std::size_t i = 0u;
    const std::size_t n = code.size();
    int blockDepth = 0;

    while (i < n)
    {
        if (blockDepth == 0 && i + 1u < n && code[i] == '/' && code[i + 1u] == '/')
        {
            i += 2u;
            while (i < n && code[i] != '\n')
                ++i;
            continue;
        }
        if (i + 1u < n && code[i] == '/' && code[i + 1u] == '*')
        {
            ++blockDepth;
            i += 2u;
            continue;
        }
        if (blockDepth > 0 && i + 1u < n && code[i] == '*' && code[i + 1u] == '/')
        {
            --blockDepth;
            i += 2u;
            continue;
        }
        if (blockDepth == 0)
            out.push_back(code[i]);
        else if (code[i] == '\n')
            out.push_back('\n');
        ++i;
    }
    return out;
}

std::vector<WgslBindingSlot> ParseWgslBindings(std::string_view code)
{
    const std::string stripped = StripWgslComments(code);
    static const std::regex kPattern(
        R"(@group\((\d+)\)\s+@binding\((\d+)\)\s+var(?:<([^>]+)>)?\s+(\w+)\s*:\s*([^;]+);)");

    std::vector<WgslBindingSlot> slots;
    auto begin = std::sregex_iterator(stripped.begin(), stripped.end(), kPattern);
    auto end = std::sregex_iterator();
    for (auto it = begin; it != end; ++it)
    {
        const std::smatch& m = *it;
        WgslBindingSlot slot{};
        slot.Group = static_cast<std::uint32_t>(std::stoul(m[1].str()));
        slot.Binding = static_cast<std::uint32_t>(std::stoul(m[2].str()));
        const std::string space = m[3].str();
        slot.Name = m[4].str();
        const std::string type = m[5].str();

        if (space.find("uniform") != std::string::npos)
        {
            slot.Kind = WgslBindingKind::UniformBuffer;
        }
        else if (space.find("storage") != std::string::npos)
        {
            slot.Kind = (space.find("read_write") != std::string::npos)
                            ? WgslBindingKind::StorageBufferReadWrite
                            : WgslBindingKind::StorageBufferReadOnly;
        }
        else if (type.find("sampler") != std::string::npos)
        {
            slot.Kind = WgslBindingKind::Sampler;
        }
        else if (type.find("texture_storage_3d") != std::string::npos)
        {
            slot.Kind = WgslBindingKind::StorageTexture3DRgba16FloatWrite;
        }
        else if (type.find("texture_3d") != std::string::npos)
        {
            slot.Kind = WgslBindingKind::SampledTexture3D;
        }
        else if (UnfilterableTextureNames().count(slot.Name) != 0u)
        {
            slot.Kind = WgslBindingKind::UnfilterableTexture2D;
        }
        else
        {
            slot.Kind = WgslBindingKind::SampledTexture2D;
        }
        slots.push_back(std::move(slot));
    }
    return slots;
}

bool ParseWgslWorkgroupSize(std::string_view code, std::string_view entryPoint,
                            std::array<std::uint32_t, 3>& outSize)
{
    const std::string stripped = StripWgslComments(code);
    const std::string expr =
        R"(@workgroup_size\(([^)]+)\)\s+fn\s+)" + std::string(entryPoint) + R"(\b)";
    const std::regex pattern(expr);
    std::smatch match;
    if (!std::regex_search(stripped, match, pattern))
        return false;

    outSize = {1u, 1u, 1u};
    const std::string args = match[1].str();
    std::size_t pos = 0u;
    std::size_t dim = 0u;
    while (pos < args.size() && dim < 3u)
    {
        const std::size_t comma = args.find(',', pos);
        const std::string token =
            args.substr(pos, (comma == std::string::npos) ? args.size() - pos : comma - pos);
        std::size_t start = 0u;
        while (start < token.size() && std::isspace(static_cast<unsigned char>(token[start])))
            ++start;
        if (start < token.size())
            outSize[dim++] = std::max(1u, static_cast<std::uint32_t>(std::stoul(token.substr(start))));
        if (comma == std::string::npos)
            break;
        pos = comma + 1u;
    }
    return true;
}

#if defined(GE_INTERTIDAL_HAS_WGPU)

GpuProgram::~GpuProgram()
{
    ReleaseProgramLayouts(*this);
}

GpuKernel::~GpuKernel()
{
    if (Pipeline)
    {
        wgpuComputePipelineRelease(Pipeline);
        Pipeline = nullptr;
    }
}

GpuDraw::~GpuDraw()
{
    if (Pipeline)
    {
        wgpuRenderPipelineRelease(Pipeline);
        Pipeline = nullptr;
    }
}

IntertidalGpu::IntertidalGpu() = default;

IntertidalGpu::~IntertidalGpu()
{
    Shutdown();
}

bool IntertidalGpu::Initialize(const std::filesystem::path& shadersDir, std::string* outError)
{
    Shutdown();

    if (!m_Shaders.LoadFromDirectory(shadersDir, outError))
        return false;

    WGPUInstanceDescriptor idesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
    m_Instance = wgpuCreateInstance(&idesc);
    if (!m_Instance)
    {
        if (outError)
            *outError = "wgpuCreateInstance failed.";
        return false;
    }

    struct AdapterResult
    {
        WGPUAdapter Adapter = nullptr;
        std::string Error;
    } adapterRes;

    WGPURequestAdapterOptions aopts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    aopts.powerPreference = WGPUPowerPreference_HighPerformance;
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
    wgpuInstanceRequestAdapter(m_Instance, &aopts, aci);
    if (!adapterRes.Adapter)
    {
        if (outError)
            *outError = adapterRes.Error.empty() ? "No WebGPU adapter found." : adapterRes.Error;
        Shutdown();
        return false;
    }
    m_Adapter = adapterRes.Adapter;

    WGPULimits adapterLimits = WGPU_LIMITS_INIT;
    wgpuAdapterGetLimits(m_Adapter, &adapterLimits);

    WGPUSupportedFeatures feats{};
    wgpuAdapterGetFeatures(m_Adapter, &feats);
    std::vector<WGPUFeatureName> requiredFeatures;
    for (std::size_t i = 0; i < feats.featureCount; ++i)
    {
        if (feats.features[i] == WGPUFeatureName_TimestampQuery)
        {
            requiredFeatures.push_back(WGPUFeatureName_TimestampQuery);
            m_HasTimestamps = true;
            break;
        }
    }
    wgpuSupportedFeaturesFreeMembers(feats);

    struct DeviceResult
    {
        WGPUDevice Device = nullptr;
        std::string Error;
    } deviceRes;

    WGPUDeviceDescriptor ddesc = WGPU_DEVICE_DESCRIPTOR_INIT;
    ddesc.label = ToSv("IntertidalDevice");
    ddesc.requiredFeatureCount = requiredFeatures.size();
    ddesc.requiredFeatures = requiredFeatures.empty() ? nullptr : requiredFeatures.data();
    ddesc.requiredLimits = &adapterLimits;
    ddesc.uncapturedErrorCallbackInfo.userdata1 = this;
    ddesc.uncapturedErrorCallbackInfo.callback =
        [](WGPUDevice const*, WGPUErrorType type, WGPUStringView msg, void* ud1, void*) {
            const std::string text(msg.data ? msg.data : "", msg.length);
            if (auto* self = static_cast<IntertidalGpu*>(ud1))
            {
                std::lock_guard<std::mutex> lock(self->m_ErrorMutex);
                self->m_LastError = text;
                self->m_PendingErrors.push_back(text);
            }
            Logger::Log::Error("[IntertidalGPU] Error type={} msg='{}'", static_cast<int>(type), text);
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
    wgpuAdapterRequestDevice(m_Adapter, &ddesc, dci);
    if (!deviceRes.Device)
    {
        if (outError)
            *outError = deviceRes.Error.empty() ? "wgpuAdapterRequestDevice failed." : deviceRes.Error;
        Shutdown();
        return false;
    }

    m_Device = deviceRes.Device;
    m_Queue = wgpuDeviceGetQueue(m_Device);
    m_Limits = WGPU_LIMITS_INIT;
    wgpuDeviceGetLimits(m_Device, &m_Limits);
    return m_Queue != nullptr;
}

void IntertidalGpu::Shutdown()
{
    for (int i = 0; i < 2; ++i)
    {
        ResetReadbackSlot(i, true);
        if (m_ReadbackSlots[i].Buffer)
        {
            wgpuBufferRelease(m_ReadbackSlots[i].Buffer);
            m_ReadbackSlots[i].Buffer = nullptr;
            m_ReadbackSlots[i].BufferSize = 0u;
        }
    }
    if (m_SceneColorReadbackBuf)
    {
        wgpuBufferRelease(m_SceneColorReadbackBuf);
        m_SceneColorReadbackBuf = nullptr;
        m_SceneColorReadbackSize = 0u;
    }
    if (m_SceneDepthReadbackBuf)
    {
        wgpuBufferRelease(m_SceneDepthReadbackBuf);
        m_SceneDepthReadbackBuf = nullptr;
        m_SceneDepthReadbackSize = 0u;
    }
    for (auto& [code, mod] : m_ShaderModules)
    {
        if (mod)
            wgpuShaderModuleRelease(mod);
    }
    m_ShaderModules.clear();

    if (m_Queue)
    {
        wgpuQueueRelease(m_Queue);
        m_Queue = nullptr;
    }
    if (m_Device)
    {
        wgpuDeviceRelease(m_Device);
        m_Device = nullptr;
    }
    if (m_Adapter)
    {
        wgpuAdapterRelease(m_Adapter);
        m_Adapter = nullptr;
    }
    if (m_Instance)
    {
        wgpuInstanceRelease(m_Instance);
        m_Instance = nullptr;
    }
    m_Limits = WGPU_LIMITS_INIT;
    m_HasTimestamps = false;
    m_LastSubmissionIndex = 0u;
    m_HasSubmissionIndex = false;
}

GpuBuffer IntertidalGpu::CreateStorageBuffer(std::string_view label, std::uint64_t bytes,
                                             WGPUBufferUsage extraUsage)
{
    GpuBuffer out{};
    if (!m_Device)
        return out;
    const std::uint64_t aligned = ((std::max<std::uint64_t>(bytes, 16u) + 15u) / 16u) * 16u;
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.size = aligned;
    desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc | extraUsage;
    out.Handle = wgpuDeviceCreateBuffer(m_Device, &desc);
    out.SizeBytes = aligned;
    out.Id = m_NextResourceId++;
    out.Label = std::string(label);
    return out;
}

GpuBuffer IntertidalGpu::CreateUniformBuffer(std::string_view label, std::uint64_t bytes)
{
    GpuBuffer out{};
    if (!m_Device)
        return out;
    const std::uint64_t aligned = ((std::max<std::uint64_t>(bytes, 16u) + 15u) / 16u) * 16u;
    WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.size = aligned;
    desc.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    out.Handle = wgpuDeviceCreateBuffer(m_Device, &desc);
    out.SizeBytes = aligned;
    out.Id = m_NextResourceId++;
    out.Label = std::string(label);
    return out;
}

void IntertidalGpu::DestroyBuffer(GpuBuffer& buffer)
{
    if (buffer.Handle)
    {
        wgpuBufferDestroy(buffer.Handle);
        wgpuBufferRelease(buffer.Handle);
        buffer.Handle = nullptr;
    }
    buffer.SizeBytes = 0u;
    buffer.Id = 0u;
}

GpuTexture IntertidalGpu::CreateTexture2D(std::string_view label, std::uint32_t width, std::uint32_t height,
                                          WGPUTextureFormat format, WGPUTextureUsage usage)
{
    GpuTexture out{};
    if (!m_Device || width == 0u || height == 0u)
        return out;
    WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.dimension = WGPUTextureDimension_2D;
    desc.size = {width, height, 1u};
    desc.mipLevelCount = 1u;
    desc.sampleCount = 1u;
    desc.format = format;
    desc.usage = usage;
    out.Handle = wgpuDeviceCreateTexture(m_Device, &desc);
    if (!out.Handle)
        return out;
    WGPUTextureViewDescriptor vdesc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    out.DefaultView = wgpuTextureCreateView(out.Handle, &vdesc);
    out.ViewId = m_NextResourceId++;
    out.Width = width;
    out.Height = height;
    out.Depth = 1u;
    out.Format = format;
    out.Label = std::string(label);
    return out;
}

GpuTexture IntertidalGpu::CreateTexture3D(std::string_view label, std::uint32_t width, std::uint32_t height,
                                          std::uint32_t depth, WGPUTextureFormat format,
                                          WGPUTextureUsage usage)
{
    GpuTexture out{};
    if (!m_Device || width == 0u || height == 0u || depth == 0u)
        return out;
    WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.dimension = WGPUTextureDimension_3D;
    desc.size = {width, height, depth};
    desc.mipLevelCount = 1u;
    desc.sampleCount = 1u;
    desc.format = format;
    desc.usage = usage;
    out.Handle = wgpuDeviceCreateTexture(m_Device, &desc);
    if (!out.Handle)
        return out;
    WGPUTextureViewDescriptor vdesc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    out.DefaultView = wgpuTextureCreateView(out.Handle, &vdesc);
    out.ViewId = m_NextResourceId++;
    out.Width = width;
    out.Height = height;
    out.Depth = depth;
    out.Format = format;
    out.Label = std::string(label);
    return out;
}

void IntertidalGpu::DestroyTexture(GpuTexture& texture)
{
    if (texture.DefaultView)
    {
        wgpuTextureViewRelease(texture.DefaultView);
        texture.DefaultView = nullptr;
    }
    if (texture.Handle)
    {
        wgpuTextureDestroy(texture.Handle);
        wgpuTextureRelease(texture.Handle);
        texture.Handle = nullptr;
    }
    texture.ViewId = 0u;
    texture.Width = 0u;
    texture.Height = 0u;
    texture.Depth = 0u;
}

GpuSampler IntertidalGpu::CreateLinearClampSampler(std::string_view label)
{
    GpuSampler out{};
    if (!m_Device)
        return out;
    WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.magFilter = WGPUFilterMode_Linear;
    desc.minFilter = WGPUFilterMode_Linear;
    desc.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    desc.addressModeU = WGPUAddressMode_ClampToEdge;
    desc.addressModeV = WGPUAddressMode_ClampToEdge;
    desc.addressModeW = WGPUAddressMode_ClampToEdge;
    desc.maxAnisotropy = 1u;
    out.Handle = wgpuDeviceCreateSampler(m_Device, &desc);
    out.Id = m_NextResourceId++;
    return out;
}

void IntertidalGpu::DestroySampler(GpuSampler& sampler)
{
    if (sampler.Handle)
    {
        wgpuSamplerRelease(sampler.Handle);
        sampler.Handle = nullptr;
    }
    sampler.Id = 0u;
}

void IntertidalGpu::WriteBuffer(const GpuBuffer& buffer, std::uint64_t offset, const void* data,
                                std::uint64_t size)
{
    if (!m_Queue || !buffer.Handle || !data || size == 0u)
        return;
    wgpuQueueWriteBuffer(m_Queue, buffer.Handle, offset, data, static_cast<std::size_t>(size));
}

WGPUCommandEncoder IntertidalGpu::CreateCommandEncoder(std::string_view label)
{
    if (!m_Device)
        return nullptr;
    WGPUCommandEncoderDescriptor desc = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    return wgpuDeviceCreateCommandEncoder(m_Device, &desc);
}

void IntertidalGpu::Submit(WGPUCommandEncoder encoder)
{
    if (!m_Queue || !encoder)
        return;
    WGPUCommandBufferDescriptor desc = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(encoder, &desc);
    wgpuCommandEncoderRelease(encoder);
    if (cb)
    {
        m_LastSubmissionIndex = wgpuQueueSubmitForIndex(m_Queue, 1u, &cb);
        m_HasSubmissionIndex = true;
        wgpuCommandBufferRelease(cb);
    }
}

void IntertidalGpu::Poll(bool waitForWork)
{
    if (m_Device)
        wgpuDevicePoll(m_Device, waitForWork ? 1u : 0u, nullptr);
}

void IntertidalGpu::WaitForLastSubmission()
{
    if (!m_Device)
        return;
    if (m_HasSubmissionIndex)
        wgpuDevicePoll(m_Device, 1u, &m_LastSubmissionIndex);
    else
        wgpuDevicePoll(m_Device, 1u, nullptr);
}

WGPUShaderModule IntertidalGpu::GetOrCreateShaderModule(const std::string& label, const std::string& code,
                                                        std::string* outError)
{
    if (auto it = m_ShaderModules.find(code); it != m_ShaderModules.end())
        return it->second;

    WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
    wgsl.code = ToSv(code);
    WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    desc.nextInChain = &wgsl.chain;
    desc.label = ToSv(label);
    WGPUShaderModule mod = wgpuDeviceCreateShaderModule(m_Device, &desc);
    if (!mod)
    {
        if (outError)
            *outError = "Failed to compile WGSL module: " + label;
        return nullptr;
    }
    m_ShaderModules.emplace(code, mod);
    return mod;
}

bool IntertidalGpu::BuildProgramMetadata(GpuProgram& program, const std::string& code,
                                         WGPUShaderStage visibility, std::string* outError)
{
    const std::vector<WgslBindingSlot> flat = ParseWgslBindings(code);
    std::uint32_t maxGroup = 0u;
    bool hasAny = !flat.empty();
    for (const auto& s : flat)
        maxGroup = std::max(maxGroup, s.Group);

    const std::size_t groupCount = hasAny ? static_cast<std::size_t>(maxGroup) + 1u : 0u;
    program.SlotsByGroup.assign(groupCount, {});
    std::vector<std::vector<WGPUBindGroupLayoutEntry>> entries(groupCount);

    for (const auto& slot : flat)
    {
        WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        entry.binding = slot.Binding;
        entry.visibility = visibility;

        switch (slot.Kind)
        {
        case WgslBindingKind::UniformBuffer:
            entry.buffer.type = WGPUBufferBindingType_Uniform;
            break;
        case WgslBindingKind::StorageBufferReadOnly:
            entry.buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
            break;
        case WgslBindingKind::StorageBufferReadWrite:
            entry.buffer.type = WGPUBufferBindingType_Storage;
            break;
        case WgslBindingKind::Sampler:
            entry.sampler.type = WGPUSamplerBindingType_Filtering;
            break;
        case WgslBindingKind::SampledTexture2D:
            entry.texture.sampleType = WGPUTextureSampleType_Float;
            entry.texture.viewDimension = WGPUTextureViewDimension_2D;
            break;
        case WgslBindingKind::SampledTexture3D:
            entry.texture.sampleType = WGPUTextureSampleType_Float;
            entry.texture.viewDimension = WGPUTextureViewDimension_3D;
            break;
        case WgslBindingKind::UnfilterableTexture2D:
            entry.texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
            entry.texture.viewDimension = WGPUTextureViewDimension_2D;
            break;
        case WgslBindingKind::StorageTexture3DRgba16FloatWrite:
            entry.storageTexture.access = WGPUStorageTextureAccess_WriteOnly;
            entry.storageTexture.format = WGPUTextureFormat_RGBA16Float;
            entry.storageTexture.viewDimension = WGPUTextureViewDimension_3D;
            break;
        }

        program.SlotsByGroup[slot.Group].push_back(slot);
        entries[slot.Group].push_back(entry);
    }

    program.BindGroupLayouts.reserve(groupCount);
    for (std::size_t g = 0; g < groupCount; ++g)
    {
        const std::string glabel = program.Label + ":" + std::to_string(g);
        WGPUBindGroupLayoutDescriptor bglDesc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        bglDesc.label = ToSv(glabel);
        bglDesc.entryCount = entries[g].size();
        bglDesc.entries = entries[g].empty() ? nullptr : entries[g].data();
        WGPUBindGroupLayout layout = wgpuDeviceCreateBindGroupLayout(m_Device, &bglDesc);
        if (!layout)
        {
            if (outError)
                *outError = "Failed to create bind group layout: " + glabel;
            return false;
        }
        program.BindGroupLayouts.push_back(layout);
    }

    WGPUPipelineLayoutDescriptor plDesc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    plDesc.label = ToSv(program.Label);
    plDesc.bindGroupLayoutCount = program.BindGroupLayouts.size();
    plDesc.bindGroupLayouts =
        program.BindGroupLayouts.empty() ? nullptr : program.BindGroupLayouts.data();
    program.PipelineLayout = wgpuDeviceCreatePipelineLayout(m_Device, &plDesc);
    if (!program.PipelineLayout)
    {
        if (outError)
            *outError = "Failed to create pipeline layout: " + program.Label;
        return false;
    }
    return true;
}

std::unique_ptr<GpuKernel> IntertidalGpu::CompileCompute(const std::vector<std::string_view>& shaders,
                                                         std::string_view entryPoint,
                                                         const ShaderConstantList& constants,
                                                         std::string* outError)
{
    if (!m_Device || shaders.empty())
        return nullptr;

    std::string code;
    if (!m_Shaders.Join(shaders, code, outError))
        return nullptr;

    return CompileComputeFromSource(shaders.back(), code, entryPoint, constants, outError);
}

std::unique_ptr<GpuKernel> IntertidalGpu::CompileComputeFromSource(std::string_view labelBase,
                                                                   const std::string& code,
                                                                   std::string_view entryPoint,
                                                                   const ShaderConstantList& constants,
                                                                   std::string* outError)
{
    if (!m_Device || code.empty())
        return nullptr;

    const std::string label = std::string(labelBase) + "." + std::string(entryPoint);
    WGPUShaderModule mod = GetOrCreateShaderModule(std::string(labelBase), code, outError);
    if (!mod)
        return nullptr;

    auto kernel = std::make_unique<GpuKernel>();
    kernel->Label = label;
    if (!BuildProgramMetadata(*kernel, code, WGPUShaderStage_Compute, outError))
        return nullptr;

    if (!ParseWgslWorkgroupSize(code, entryPoint, kernel->WorkgroupSize))
    {
        if (outError)
            *outError = "Failed to parse @workgroup_size for " + label;
        return nullptr;
    }

    std::vector<WGPUConstantEntry> constEntries;
    constEntries.reserve(constants.size());
    for (const auto& [k, v] : constants)
    {
        WGPUConstantEntry entry = WGPU_CONSTANT_ENTRY_INIT;
        entry.key = ToSv(k);
        entry.value = v;
        constEntries.push_back(entry);
    }

    WGPUComputePipelineDescriptor desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.layout = kernel->PipelineLayout;
    desc.compute.module = mod;
    desc.compute.entryPoint = ToSv(entryPoint);
    desc.compute.constantCount = constEntries.size();
    desc.compute.constants = constEntries.empty() ? nullptr : constEntries.data();

    kernel->Pipeline = wgpuDeviceCreateComputePipeline(m_Device, &desc);
    if (!kernel->Pipeline)
    {
        if (outError)
            *outError = "Failed to create compute pipeline: " + label;
        return nullptr;
    }
    return kernel;
}

std::unique_ptr<GpuDraw> IntertidalGpu::CompileRender(const std::vector<std::string_view>& shaders,
                                                      const std::vector<GpuColorTargetDesc>& targets,
                                                      const GpuRenderOptions& options,
                                                      std::string* outError)
{
    if (!m_Device || shaders.empty())
        return nullptr;

    std::vector<std::string_view> list;
    if (options.VertexEntry.empty())
        list.push_back("fullscreen");
    list.insert(list.end(), shaders.begin(), shaders.end());

    std::string code;
    if (!m_Shaders.Join(list, code, outError))
        return nullptr;

    return CompileRenderFromSource(shaders.back(), code, targets, options, outError);
}

std::unique_ptr<GpuDraw> IntertidalGpu::CompileRenderFromSource(std::string_view labelView,
                                                                const std::string& code,
                                                                const std::vector<GpuColorTargetDesc>& targets,
                                                                const GpuRenderOptions& options,
                                                                std::string* outError)
{
    if (!m_Device || code.empty())
        return nullptr;

    const std::string label(labelView);
    WGPUShaderModule mod = GetOrCreateShaderModule(label, code, outError);
    if (!mod)
        return nullptr;

    const WGPUShaderStage stage =
        WGPUShaderStage_Fragment | (options.VertexEntry.empty() ? WGPUShaderStage_None : WGPUShaderStage_Vertex);

    auto draw = std::make_unique<GpuDraw>();
    draw->Label = label;
    if (!BuildProgramMetadata(*draw, code, stage, outError))
        return nullptr;

    std::vector<WGPUConstantEntry> constEntries;
    constEntries.reserve(options.Constants.size());
    for (const auto& [k, v] : options.Constants)
    {
        WGPUConstantEntry entry = WGPU_CONSTANT_ENTRY_INIT;
        entry.key = ToSv(k);
        entry.value = v;
        constEntries.push_back(entry);
    }

    std::vector<WGPUBlendState> blendStates(targets.size());
    std::vector<WGPUColorTargetState> colorTargets(targets.size());
    for (std::size_t i = 0; i < targets.size(); ++i)
    {
        colorTargets[i] = WGPU_COLOR_TARGET_STATE_INIT;
        colorTargets[i].format = targets[i].Format;
        colorTargets[i].writeMask = WGPUColorWriteMask_All;
        bool blendEnabled = false;
        blendStates[i] = MakeBlendState(targets[i].Blend, blendEnabled);
        if (blendEnabled)
            colorTargets[i].blend = &blendStates[i];
    }

    WGPUFragmentState fragState = WGPU_FRAGMENT_STATE_INIT;
    fragState.module = mod;
    fragState.entryPoint = ToSv(options.FragmentEntry.empty() ? "main" : options.FragmentEntry);
    fragState.constantCount = constEntries.size();
    fragState.constants = constEntries.empty() ? nullptr : constEntries.data();
    fragState.targetCount = colorTargets.size();
    fragState.targets = colorTargets.empty() ? nullptr : colorTargets.data();

    WGPUDepthStencilState depthState = WGPU_DEPTH_STENCIL_STATE_INIT;
    if (options.UseDepth)
    {
        depthState.format = WGPUTextureFormat_Depth32Float;
        depthState.depthWriteEnabled = WGPUOptionalBool_True;
        depthState.depthCompare = WGPUCompareFunction_Less;
    }

    WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    desc.label = ToSv(label);
    desc.layout = draw->PipelineLayout;
    desc.vertex.module = mod;
    desc.vertex.entryPoint = ToSv(options.VertexEntry.empty() ? "vs" : options.VertexEntry);
    desc.primitive.topology =
        options.TriangleStrip ? WGPUPrimitiveTopology_TriangleStrip : WGPUPrimitiveTopology_TriangleList;
    desc.primitive.cullMode = WGPUCullMode_None;
    desc.multisample.count = 1u;
    desc.multisample.mask = 0xFFFFFFFFu;
    desc.fragment = &fragState;
    if (options.UseDepth)
        desc.depthStencil = &depthState;

    draw->Pipeline = wgpuDeviceCreateRenderPipeline(m_Device, &desc);
    if (!draw->Pipeline)
    {
        if (outError)
            *outError = "Failed to create render pipeline: " + label;
        return nullptr;
    }
    return draw;
}

WGPUBindGroup IntertidalGpu::GetOrCreateBindGroup(GpuProgram& program, std::size_t groupIndex,
                                                  const GpuResourceMap& resources, std::string* outError)
{
    const auto& slots = program.SlotsByGroup[groupIndex];
    std::string key;
    key.reserve(16u + slots.size() * 18u);
    key.append(std::to_string(groupIndex));
    key.push_back(':');

    std::vector<WGPUBindGroupEntry> entries;
    entries.reserve(slots.size());
    for (const auto& slot : slots)
    {
        const auto it = resources.find(slot.Name);
        if (it == resources.end())
        {
            if (outError)
                *outError = "Missing GPU resource '" + slot.Name + "' for program " + program.Label;
            Logger::Log::Error("[IntertidalGPU] Missing resource '{}' for '{}'", slot.Name, program.Label);
            return nullptr;
        }
        const GpuResourceBinding& res = it->second;
        key.append(std::to_string(res.Id));
        key.push_back(',');

        WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
        entry.binding = slot.Binding;
        switch (res.Type)
        {
        case GpuResourceBinding::Kind::Buffer:
            entry.buffer = res.Buffer;
            entry.offset = 0u;
            entry.size = WGPU_WHOLE_SIZE;
            break;
        case GpuResourceBinding::Kind::TextureView:
            entry.textureView = res.TextureView;
            break;
        case GpuResourceBinding::Kind::Sampler:
            entry.sampler = res.Sampler;
            break;
        }
        entries.push_back(entry);
    }

    if (auto cached = program.BindGroupCache.find(key); cached != program.BindGroupCache.end())
        return cached->second;

    WGPUBindGroupDescriptor bgDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgDesc.entryCount = entries.size();
    bgDesc.entries = entries.empty() ? nullptr : entries.data();
    bgDesc.layout = program.BindGroupLayouts[groupIndex];
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(m_Device, &bgDesc);
    if (!bg)
    {
        if (outError)
            *outError = "Failed to create bind group for " + program.Label;
        return nullptr;
    }
    program.BindGroupCache.emplace(std::move(key), bg);
    return bg;
}

bool IntertidalGpu::BindCompute(WGPUComputePassEncoder pass, GpuProgram& program,
                                const GpuResourceMap& resources, std::string* outError)
{
    for (std::size_t g = 0; g < program.SlotsByGroup.size(); ++g)
    {
        WGPUBindGroup bg = GetOrCreateBindGroup(program, g, resources, outError);
        if (!bg)
            return false;
        wgpuComputePassEncoderSetBindGroup(pass, static_cast<std::uint32_t>(g), bg, 0u, nullptr);
    }
    return true;
}

bool IntertidalGpu::BindRender(WGPURenderPassEncoder pass, GpuProgram& program,
                               const GpuResourceMap& resources, std::string* outError)
{
    for (std::size_t g = 0; g < program.SlotsByGroup.size(); ++g)
    {
        WGPUBindGroup bg = GetOrCreateBindGroup(program, g, resources, outError);
        if (!bg)
            return false;
        wgpuRenderPassEncoderSetBindGroup(pass, static_cast<std::uint32_t>(g), bg, 0u, nullptr);
    }
    return true;
}

void IntertidalGpu::ForgetBindGroups(GpuProgram& program)
{
    for (auto& [key, bg] : program.BindGroupCache)
    {
        if (bg)
            wgpuBindGroupRelease(bg);
    }
    program.BindGroupCache.clear();
}

void IntertidalGpu::Run(WGPUComputePassEncoder pass, GpuKernel& kernel, const GpuResourceMap& resources,
                        const std::array<std::uint32_t, 3>& items)
{
    if (!pass || !kernel.Pipeline || items[0] == 0u || items[1] == 0u || items[2] == 0u)
        return;
    wgpuComputePassEncoderSetPipeline(pass, kernel.Pipeline);
    if (!BindCompute(pass, kernel, resources))
        return;
    const auto wgX = (items[0] + kernel.WorkgroupSize[0] - 1u) / kernel.WorkgroupSize[0];
    const auto wgY = (items[1] + kernel.WorkgroupSize[1] - 1u) / kernel.WorkgroupSize[1];
    const auto wgZ = (items[2] + kernel.WorkgroupSize[2] - 1u) / kernel.WorkgroupSize[2];
    wgpuComputePassEncoderDispatchWorkgroups(pass, wgX, wgY, wgZ);
}

void IntertidalGpu::RunIndirect(WGPUComputePassEncoder pass, GpuKernel& kernel,
                                const GpuResourceMap& resources, const GpuBuffer& argsBuffer,
                                std::uint64_t offset)
{
    if (!pass || !kernel.Pipeline || !argsBuffer.Handle)
        return;
    wgpuComputePassEncoderSetPipeline(pass, kernel.Pipeline);
    if (!BindCompute(pass, kernel, resources))
        return;
    wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, argsBuffer.Handle, offset);
}

bool IntertidalGpu::ReadbackTextureRgba8(const GpuTexture& texture, std::vector<std::uint8_t>& outPixels)
{
    outPixels.clear();
    if (!m_Device || !m_Queue || !texture.Handle || texture.Width == 0u || texture.Height == 0u)
        return false;

    const std::uint32_t w = texture.Width;
    const std::uint32_t h = texture.Height;
    const std::uint32_t rowPitch = ((w * 4u) + 255u) & ~255u;
    const std::uint64_t totalBytes = static_cast<std::uint64_t>(rowPitch) * h;

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    bd.size = totalBytes;
    WGPUBuffer staging = wgpuDeviceCreateBuffer(m_Device, &bd);
    if (!staging)
        return false;

    WGPUCommandEncoder enc = CreateCommandEncoder("IntertidalReadback");
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = texture.Handle;
    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = staging;
    dst.layout.bytesPerRow = rowPitch;
    dst.layout.rowsPerImage = h;
    WGPUExtent3D copySize{w, h, 1u};
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &copySize);
    Submit(enc);

    struct MapState
    {
        bool Done = false;
        WGPUMapAsyncStatus Status = WGPUMapAsyncStatus_Error;
    } state;

    WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    mci.mode = WGPUCallbackMode_AllowSpontaneous;
    mci.userdata1 = &state;
    mci.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* ud1, void*) {
        auto* s = static_cast<MapState*>(ud1);
        s->Status = status;
        s->Done = true;
    };
    wgpuBufferMapAsync(staging, WGPUMapMode_Read, 0u, static_cast<std::size_t>(totalBytes), mci);
    while (!state.Done)
        Poll(true);

    bool ok = false;
    if (state.Status == WGPUMapAsyncStatus_Success)
    {
        if (const auto* mapped = static_cast<const std::uint8_t*>(
                wgpuBufferGetConstMappedRange(staging, 0u, static_cast<std::size_t>(totalBytes))))
        {
            outPixels.resize(static_cast<std::size_t>(w) * h * 4u);
            for (std::uint32_t y = 0; y < h; ++y)
            {
                std::memcpy(outPixels.data() + static_cast<std::size_t>(y) * w * 4u,
                            mapped + static_cast<std::size_t>(y) * rowPitch,
                            static_cast<std::size_t>(w) * 4u);
            }
            ok = true;
        }
        wgpuBufferUnmap(staging);
    }
    wgpuBufferRelease(staging);
    return ok;
}

bool IntertidalGpu::ReadbackTexturesHdrAndDepth(const GpuTexture& hdrTex,
                                                std::vector<std::uint8_t>& outHdrRgba16f,
                                                const GpuTexture& depthTex,
                                                std::vector<std::uint8_t>& outDepthR32f)
{
    outHdrRgba16f.clear();
    outDepthR32f.clear();
    if (!m_Device || !m_Queue || !hdrTex.Handle || !depthTex.Handle ||
        hdrTex.Width == 0u || hdrTex.Height == 0u ||
        hdrTex.Width != depthTex.Width || hdrTex.Height != depthTex.Height)
    {
        return false;
    }

    const std::uint32_t w = hdrTex.Width;
    const std::uint32_t h = hdrTex.Height;
    const std::uint32_t hdrSrcPitch = w * 8u;
    const std::uint32_t hdrRowPitch = (hdrSrcPitch + 255u) & ~255u;
    const std::uint64_t hdrTotalBytes = static_cast<std::uint64_t>(hdrRowPitch) * h;

    const std::uint32_t depthSrcPitch = w * 4u;
    const std::uint32_t depthRowPitch = (depthSrcPitch + 255u) & ~255u;
    const std::uint64_t depthTotalBytes = static_cast<std::uint64_t>(depthRowPitch) * h;

    auto ensureBuffer = [this](WGPUBuffer& buf, std::uint64_t& capacity, std::uint64_t needed) {
        if (buf && capacity >= needed)
            return true;
        if (buf)
        {
            wgpuBufferRelease(buf);
            buf = nullptr;
            capacity = 0u;
        }
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
        bd.size = needed;
        buf = wgpuDeviceCreateBuffer(m_Device, &bd);
        if (!buf)
            return false;
        capacity = needed;
        return true;
    };

    if (!ensureBuffer(m_SceneColorReadbackBuf, m_SceneColorReadbackSize, hdrTotalBytes) ||
        !ensureBuffer(m_SceneDepthReadbackBuf, m_SceneDepthReadbackSize, depthTotalBytes))
    {
        return false;
    }

    WGPUCommandEncoder enc = CreateCommandEncoder("IntertidalSceneReadback");
    {
        WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        src.texture = hdrTex.Handle;
        WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        dst.buffer = m_SceneColorReadbackBuf;
        dst.layout.bytesPerRow = hdrRowPitch;
        dst.layout.rowsPerImage = h;
        WGPUExtent3D copySize{w, h, 1u};
        wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &copySize);
    }
    {
        WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        src.texture = depthTex.Handle;
        WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        dst.buffer = m_SceneDepthReadbackBuf;
        dst.layout.bytesPerRow = depthRowPitch;
        dst.layout.rowsPerImage = h;
        WGPUExtent3D copySize{w, h, 1u};
        wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &copySize);
    }
    Submit(enc);

    struct MapState
    {
        bool Done = false;
        WGPUMapAsyncStatus Status = WGPUMapAsyncStatus_Error;
    } hdrState, depthState;

    auto makeCb = [](MapState* s) {
        WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        mci.mode = WGPUCallbackMode_AllowSpontaneous;
        mci.userdata1 = s;
        mci.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* ud1, void*) {
            auto* st = static_cast<MapState*>(ud1);
            st->Status = status;
            st->Done = true;
        };
        return mci;
    };

    wgpuBufferMapAsync(m_SceneColorReadbackBuf, WGPUMapMode_Read, 0u,
                       static_cast<std::size_t>(hdrTotalBytes), makeCb(&hdrState));
    wgpuBufferMapAsync(m_SceneDepthReadbackBuf, WGPUMapMode_Read, 0u,
                       static_cast<std::size_t>(depthTotalBytes), makeCb(&depthState));
    while (!hdrState.Done || !depthState.Done)
        Poll(true);

    bool ok = false;
    if (hdrState.Status == WGPUMapAsyncStatus_Success &&
        depthState.Status == WGPUMapAsyncStatus_Success)
    {
        const auto* hdrMapped = static_cast<const std::uint8_t*>(
            wgpuBufferGetConstMappedRange(m_SceneColorReadbackBuf, 0u,
                                          static_cast<std::size_t>(hdrTotalBytes)));
        const auto* depthMapped = static_cast<const std::uint8_t*>(
            wgpuBufferGetConstMappedRange(m_SceneDepthReadbackBuf, 0u,
                                          static_cast<std::size_t>(depthTotalBytes)));
        if (hdrMapped && depthMapped)
        {
            outHdrRgba16f.resize(static_cast<std::size_t>(hdrSrcPitch) * h);
            outDepthR32f.resize(static_cast<std::size_t>(depthSrcPitch) * h);
            for (std::uint32_t y = 0; y < h; ++y)
            {
                std::memcpy(outHdrRgba16f.data() + static_cast<std::size_t>(y) * hdrSrcPitch,
                            hdrMapped + static_cast<std::size_t>(y) * hdrRowPitch,
                            hdrSrcPitch);
                std::memcpy(outDepthR32f.data() + static_cast<std::size_t>(y) * depthSrcPitch,
                            depthMapped + static_cast<std::size_t>(y) * depthRowPitch,
                            depthSrcPitch);
            }
            ok = true;
        }
    }

    if (hdrState.Status == WGPUMapAsyncStatus_Success)
        wgpuBufferUnmap(m_SceneColorReadbackBuf);
    if (depthState.Status == WGPUMapAsyncStatus_Success)
        wgpuBufferUnmap(m_SceneDepthReadbackBuf);
    return ok;
}

bool IntertidalGpu::ReadbackBufferBytes(const GpuBuffer& buffer, std::uint64_t offset, std::uint64_t size,
                                        std::vector<std::uint8_t>& outBytes)
{
    outBytes.clear();
    if (!m_Device || !m_Queue || !buffer.Handle || size == 0u)
        return false;

    const std::uint64_t alignedSize = (size + 3u) & ~3u;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    bd.size = alignedSize;
    WGPUBuffer staging = wgpuDeviceCreateBuffer(m_Device, &bd);
    if (!staging)
        return false;

    WGPUCommandEncoder enc = CreateCommandEncoder("IntertidalBufferReadback");
    wgpuCommandEncoderCopyBufferToBuffer(enc, buffer.Handle, offset, staging, 0u, alignedSize);
    Submit(enc);

    struct MapState
    {
        bool Done = false;
        WGPUMapAsyncStatus Status = WGPUMapAsyncStatus_Error;
    } state;

    WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    mci.mode = WGPUCallbackMode_AllowSpontaneous;
    mci.userdata1 = &state;
    mci.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* ud1, void*) {
        auto* st = static_cast<MapState*>(ud1);
        st->Status = status;
        st->Done = true;
    };
    wgpuBufferMapAsync(staging, WGPUMapMode_Read, 0u, static_cast<std::size_t>(alignedSize), mci);
    while (!state.Done)
        Poll(true);

    bool ok = false;
    if (state.Status == WGPUMapAsyncStatus_Success)
    {
        if (const auto* mapped = static_cast<const std::uint8_t*>(
                wgpuBufferGetConstMappedRange(staging, 0u, static_cast<std::size_t>(alignedSize))))
        {
            outBytes.assign(mapped, mapped + static_cast<std::size_t>(size));
            ok = true;
        }
        wgpuBufferUnmap(staging);
    }
    wgpuBufferRelease(staging);
    return ok;
}

void IntertidalGpu::ResetReadbackSlot(int idx, bool unmapIfMapped)
{
    ReadbackSlot& slot = m_ReadbackSlots[idx];
    if (unmapIfMapped && slot.Mapped && slot.Buffer)
        wgpuBufferUnmap(slot.Buffer);
    slot.MapPending = false;
    slot.MapReady = false;
    slot.Mapped = false;
    slot.MapStatus = WGPUMapAsyncStatus_Success;
}

bool IntertidalGpu::EnqueueAsyncReadback(const GpuTexture& texture)
{
    if (!m_Device || !m_Queue || !texture.Handle || texture.Width == 0u || texture.Height == 0u)
        return false;

    Poll(false);

    int chosen = -1;
    for (int i = 0; i < 2; ++i)
    {
        if (!m_ReadbackSlots[i].MapPending && !m_ReadbackSlots[i].MapReady && !m_ReadbackSlots[i].Mapped)
        {
            chosen = i;
            break;
        }
    }
    if (chosen < 0)
    {
        std::uint64_t oldest = UINT64_MAX;
        for (int i = 0; i < 2; ++i)
        {
            if (m_ReadbackSlots[i].MapReady && m_ReadbackSlots[i].SubmitSeq < oldest)
            {
                oldest = m_ReadbackSlots[i].SubmitSeq;
                chosen = i;
            }
        }
        if (chosen < 0)
            return false;
        ResetReadbackSlot(chosen, true);
    }

    const std::uint32_t w = texture.Width;
    const std::uint32_t h = texture.Height;
    const std::uint32_t rowPitch = ((w * 4u) + 255u) & ~255u;
    const std::uint64_t totalBytes = static_cast<std::uint64_t>(rowPitch) * h;

    ReadbackSlot& slot = m_ReadbackSlots[chosen];
    if (!slot.Buffer || slot.BufferSize < totalBytes)
    {
        if (slot.Buffer)
            wgpuBufferRelease(slot.Buffer);
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
        bd.size = totalBytes;
        slot.Buffer = wgpuDeviceCreateBuffer(m_Device, &bd);
        if (!slot.Buffer)
            return false;
        slot.BufferSize = totalBytes;
    }

    WGPUCommandEncoder enc = CreateCommandEncoder("IntertidalAsyncReadback");
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = texture.Handle;
    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = slot.Buffer;
    dst.layout.bytesPerRow = rowPitch;
    dst.layout.rowsPerImage = h;
    WGPUExtent3D copySize{w, h, 1u};
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &copySize);
    Submit(enc);

    slot.Width = w;
    slot.Height = h;
    slot.RowPitch = rowPitch;
    slot.SubmitSeq = ++m_ReadbackSeq;
    slot.MapPending = true;
    slot.MapReady = false;
    slot.Mapped = false;
    slot.MapStatus = WGPUMapAsyncStatus_Success;

    WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    mci.mode = WGPUCallbackMode_AllowSpontaneous;
    mci.userdata1 = &slot;
    mci.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* ud1, void*) {
        auto* s = static_cast<ReadbackSlot*>(ud1);
        s->MapStatus = status;
        s->MapPending = false;
        s->MapReady = true;
        s->Mapped = (status == WGPUMapAsyncStatus_Success);
    };
    wgpuBufferMapAsync(slot.Buffer, WGPUMapMode_Read, 0u, static_cast<std::size_t>(totalBytes), mci);
    return true;
}

bool IntertidalGpu::TryConsumeAsyncReadback(std::vector<std::uint8_t>& outPixels,
                                            std::uint32_t& outWidth, std::uint32_t& outHeight)
{
    Poll(false);
    int best = -1;
    std::uint64_t bestSeq = 0u;
    for (int i = 0; i < 2; ++i)
    {
        if (m_ReadbackSlots[i].MapReady && m_ReadbackSlots[i].Mapped)
        {
            if (best < 0 || m_ReadbackSlots[i].SubmitSeq > bestSeq)
            {
                best = i;
                bestSeq = m_ReadbackSlots[i].SubmitSeq;
            }
        }
    }
    if (best < 0)
        return false;

    ReadbackSlot& slot = m_ReadbackSlots[best];
    const std::uint64_t totalBytes = static_cast<std::uint64_t>(slot.RowPitch) * slot.Height;
    bool ok = false;
    if (const auto* mapped = static_cast<const std::uint8_t*>(
            wgpuBufferGetConstMappedRange(slot.Buffer, 0u, static_cast<std::size_t>(totalBytes))))
    {
        outWidth = slot.Width;
        outHeight = slot.Height;
        outPixels.resize(static_cast<std::size_t>(slot.Width) * slot.Height * 4u);
        for (std::uint32_t y = 0; y < slot.Height; ++y)
        {
            std::memcpy(outPixels.data() + static_cast<std::size_t>(y) * slot.Width * 4u,
                        mapped + static_cast<std::size_t>(y) * slot.RowPitch,
                        static_cast<std::size_t>(slot.Width) * 4u);
        }
        ok = true;
    }

    for (int i = 0; i < 2; ++i)
    {
        if (m_ReadbackSlots[i].MapReady)
            ResetReadbackSlot(i, true);
    }
    return ok;
}

bool IntertidalGpu::TryGetNativeMetalTextureInfo(const GpuTexture& texture,
                                                 GpuNativeMetalTextureInfo& outInfo)
{
#if defined(__APPLE__)
    if (!m_Device || !m_Queue || !texture.Handle)
        return false;
    outInfo.NativeDevice = wgpuDeviceGetNativeMetalDevice(m_Device);
    outInfo.NativeQueue = wgpuQueueGetNativeMetalCommandQueue(m_Queue);
    outInfo.NativeTexture = wgpuTextureGetNativeMetalTexture(texture.Handle);
    outInfo.Width = texture.Width;
    outInfo.Height = texture.Height;
    return outInfo.NativeDevice != nullptr && outInfo.NativeTexture != nullptr;
#else
    (void)texture;
    (void)outInfo;
    return false;
#endif
}

std::vector<std::string> IntertidalGpu::DrainErrors()
{
    std::lock_guard<std::mutex> lock(m_ErrorMutex);
    std::vector<std::string> out;
    out.swap(m_PendingErrors);
    return out;
}

std::string IntertidalGpu::LastError() const
{
    std::lock_guard<std::mutex> lock(m_ErrorMutex);
    return m_LastError;
}

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
