#include "Rendering/Passes/TonemapPass.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "Mathematics/Interpolation.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/Pipeline/PipelineCache.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/BufferHelpers.h"
#include "Rendering/Utils/CubeLut/CubeLutGpuUpload.h"
#include "Types/FlatMap.h"
#include "Logger/Logger.h"
#include "KeptPassObjects.h"
#include "TonemapAces2Tables.h"

namespace GameEngine {
namespace Rendering {
namespace Passes {

void CleanupTonemapPassForDevice(IDevice* device);

int SelectTonemapOutEncoding(IDevice* device, FinalizeInputSpace inputSpace)
{
	const bool hdrActive = IsHdrOutputModeActive(device->GetActiveHdrOutputMode());

	if (inputSpace == FinalizeInputSpace::EncodedSrgb)
	{
		// No refusal channel exists mid-execute, so the loud channel is an
		// error plus the linear arm: a wrong image with a log line beats a
		// wrong image without one.
		static std::atomic<bool> s_WarnedEncodedInput{false};
		if (!s_WarnedEncodedInput.exchange(true))
		{
			Logger::Log::Error(
				"Tonemap: FinalizeInputSpace::EncodedSrgb is unsupported — tonemap.frag's "
				"chain is defined on scene-linear input only{}. The encode belongs downstream "
				"in the terminal Finalize pass.",
				IsFinalizeSpaceHdrViolation(inputSpace, hdrActive)
					? ", and the encoded arm is SDR-only besides"
					: "");
		}
	}

	if (hdrActive)
		return 4; // HDR linear with headroom; FinalSRGBEncode applies PQ/HLG/scRGB.
	// SDR, unconditionally: display-referred linear, undithered. Whether the ROP
	// or a manual encode applies the OETF changes who quantizes, not who
	// filters — and the pass that quantizes owns the filters, because it is the
	// only one that can see the step.
	return 1;
}


struct TonemapDeviceResources
{
	SamplerHandle sampler{INVALID_SAMPLER_HANDLE};
	// Identity LUT tables, bound when the caller supplies no LUT (tonemap.frag declares the
	// bindings whether or not it samples them).
	CubeLutGpuTextures identityLut{};
	bool identityLutCreated = false; // created once per device; a failed creation is logged, not retried
	// Tonemap divides by pre-exposure even with auto-exposure off. A preview
	// has no exposure snapshot, so the history must start at zero (unit scale).
	BufferHandle exposureBuffer{INVALID_BUFFER_HANDLE};
	// ACES 2 tier tables (generated TonemapAces2Tables.h payload), uploaded once.
	// Lives in a device buffer, never in shader constants: glslang materializes
	// dynamically indexed const arrays into per-invocation scratch memory, which
	// at this size faults the device.
	BufferHandle aces2TablesBuffer{INVALID_BUFFER_HANDLE};
	// The pipeline and its set 0 layout, made at the first declaration on this device.
	GraphicsPipelineId pipelineId{};
	DescriptorSetLayoutDesc set0{};
};

// The set 0 bindings that the record writes, in write order. The order is part of the key of the
// device's cached set.
enum class TonemapSet0Slot : uint32_t
{
	HdrColor,
	Exposure,
	Aces2Tables,
	Lut3d,
	Lut1d,
	Count
};
static constexpr uint32_t kTonemapSet0SlotCount = static_cast<uint32_t>(TonemapSet0Slot::Count);
static constexpr std::array<const char*, kTonemapSet0SlotCount> kTonemapSet0Names = {
	"uHDRColor", "uExposure", "Aces2Tables", "uLut3d", "uLut1d"};

struct TonemapShaderBytes
{
	std::shared_ptr<const std::vector<uint8_t>> vs;
	std::shared_ptr<const std::vector<uint8_t>> fs;
	// The binding of each slot in set 0, from the meta at load. Empty when the shader does not
	// declare the name; the record then does not write that slot.
	std::array<std::optional<uint32_t>, kTonemapSet0SlotCount> set0Bindings{};
	// Reflection meta from the shaderpkg — the single source of truth for the
	// descriptor-set layout and push-constant block. Hand-mirroring the .frag
	// interface here is the drift class that broke the thumbnail tonemap when
	// tonemap.frag gained uExposure (8f8a754a9); layouts and member offsets now
	// come from reflection so a shader edit cannot silently desync this pass.
	ShaderMeta meta;
	bool loaded = false;
	bool warned = false;
};

// Cache tonemap resources per logical device to avoid cross-device handle reuse when
// the Editor creates multiple windows (and therefore multiple IDevice instances).
using DeviceKey = IDevice*;
// FlatMap moves its records at an insert: hold no reference to a record across an insert.
static FlatMap<DeviceKey, TonemapDeviceResources> g_TonemapPerDevice;

// Matches exposure_history.glsl: scale, valid, pre-exposure and previous pre-exposure.
static constexpr uint32_t kTonemapExposureStateBytes = 16u;

static TonemapShaderBytes& GetTonemapShaderBytes(const IDevice& device)
{
	static TonemapShaderBytes s;
	if (!s.loaded)
	{
		ShaderPackage pkg{};
		std::string err;
		if (LoadShaderPkg("Shaders/tonemap.shaderpkg", device.PreferredShaderSource(), pkg, &err))
		{
			auto itVs = pkg.stageBytes.find("vs");
			auto itFs = pkg.stageBytes.find("fs");
			if (itVs != pkg.stageBytes.end())
				s.vs = std::make_shared<const std::vector<uint8_t>>(std::move(itVs->second));
			if (itFs != pkg.stageBytes.end())
				s.fs = std::make_shared<const std::vector<uint8_t>>(std::move(itFs->second));
			s.meta = std::move(pkg.meta);
			for (uint32_t slot = 0; slot < kTonemapSet0SlotCount; ++slot)
			{
				uint32_t binding = 0;
				DescriptorType type{};
				s.set0Bindings[slot].reset();
				if (TryGetSet0BindingByName(s.meta, kTonemapSet0Names[slot], binding, type))
					s.set0Bindings[slot] = binding;
			}
		}
		// Latch only on success — a not-yet-ready loader environment retries
		// instead of permanently disabling the pass; the warning fires once.
		s.loaded = s.vs && !s.vs->empty() && s.fs && !s.fs->empty();
		if (!s.loaded && !s.warned)
		{
			s.warned = true;
			Logger::Log::Warning(
				"Passes::Tonemap: Shaders/tonemap.shaderpkg unavailable ({}); retrying", err);
		}
	}
	return s;
}

static TonemapDeviceResources& GetTonemapDeviceResources(IDevice& device)
{
	if (TonemapDeviceResources* found = g_TonemapPerDevice.Find(&device))
		return *found;
	// The device's GPU objects die at shutdown and at a rebuild after device loss;
	// the cleanup drops this record then.
	device.RegisterPerDeviceCacheCleanup(
		"Passes.Tonemap",
		[](IDevice* d)
		{
			CleanupTonemapPassForDevice(d);
		});
	return g_TonemapPerDevice.GetOrInsert(&device);
}

static TonemapDeviceResources* GetOrCreateTonemapResources(IDevice* device)
{
	if (!device)
		return nullptr;

	auto& res = GetTonemapDeviceResources(*device);
	if (!res.sampler.IsValid())
	{
		SamplerDesc samplerDesc{};
		samplerDesc.minFilter = 1;
		samplerDesc.magFilter = 1;
		samplerDesc.mipFilter = 1;
		samplerDesc.addressModeU = 2; // clamp
		samplerDesc.addressModeV = 2;
		samplerDesc.addressModeW = 2;
		samplerDesc.debugName = "Tonemap.LinearClamp";
		res.sampler = device->CreateSampler(samplerDesc);
	}
	if (!res.exposureBuffer.IsValid())
	{
		BufferDesc expDesc{};
		expDesc.size = kTonemapExposureStateBytes;
		expDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
		expDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
		expDesc.debugName = "Tonemap.DefaultExposure";
		constexpr std::array<uint32_t, 4> history{};
		static_assert(sizeof(history) == kTonemapExposureStateBytes);
		res.exposureBuffer = CreateBufferInitialized(device, expDesc, history.data(), sizeof(history));
	}
	if (!res.identityLutCreated)
	{
		res.identityLutCreated = true;
		res.identityLut = CreateIdentityCubeLutTextures(device);
		if (!res.identityLut.Lut3D.IsValid() || !res.identityLut.Lut1DStrip.IsValid())
			Logger::Log::Error("Passes::Tonemap: the identity Cube LUT tables could not be created; a pass with "
							   "no LUT binds an invalid texture");
	}
	if (!res.aces2TablesBuffer.IsValid())
	{
		BufferDesc tablesDesc{};
		tablesDesc.size = kAces2TablesBytes;
		tablesDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
		tablesDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
		tablesDesc.debugName = "Tonemap.Aces2Tables";
		res.aces2TablesBuffer =
			CreateBufferInitialized(device, tablesDesc, kAces2Tables, kAces2TablesBytes);
	}
	return &res;
}

BufferHandle GetAces2TablesBuffer(IDevice* device)
{
	TonemapDeviceResources* res = GetOrCreateTonemapResources(device);
	return res ? res->aces2TablesBuffer : BufferHandle{};
}

uint32_t GetAces2TablesBufferBytes()
{
	return kAces2TablesBytes;
}

void CleanupTonemapPassForDevice(IDevice* device)
{
	if (!device)
		return;

	TonemapDeviceResources* found = g_TonemapPerDevice.Find(device);
	if (!found)
		return;

	TonemapDeviceResources& res = *found;
	if (res.sampler.IsValid())
	{
		device->DestroySampler(res.sampler);
		res.sampler = SamplerHandle{};
	}
	if (res.exposureBuffer.IsValid())
	{
		device->DestroyBuffer(res.exposureBuffer);
		res.exposureBuffer = BufferHandle{};
	}
	if (res.aces2TablesBuffer.IsValid())
	{
		device->DestroyBuffer(res.aces2TablesBuffer);
		res.aces2TablesBuffer = BufferHandle{};
	}
	if (res.identityLut.Lut3D.IsValid())
		device->DestroyTexture(res.identityLut.Lut3D);
	if (res.identityLut.Lut1DStrip.IsValid())
		device->DestroyTexture(res.identityLut.Lut1DStrip);
	res.identityLut = {};
	res.identityLutCreated = false;
	g_TonemapPerDevice.Erase(device);
}

static bool PrepareTonemapDescriptors(RenderGraph::RGPrepareContext& context,
                                      RenderGraph::RGTexture source,
                                      const DescriptorSetLayoutDesc& layout,
                                      const std::array<std::optional<uint32_t>, kTonemapSet0SlotCount>& set0Bindings,
                                      DescriptorSetHandle& descriptors, CubeLutGpuBindingState lut)
{
    IDevice* device = context.GetDevice();
    if (device == nullptr)
        return false;
    const TextureHandle texture = context.GetTexture(source);
    if (!texture.IsValid())
        return false;
    TonemapDeviceResources* resources = GetOrCreateTonemapResources(device);
    if (!resources || !resources->sampler.IsValid() || !resources->exposureBuffer.IsValid() ||
        !resources->aces2TablesBuffer.IsValid() || !resources->identityLut.Lut3D.IsValid() ||
        !resources->identityLut.Lut1DStrip.IsValid())
        return false;
    DescriptorSetDesc descriptorDesc{};
    descriptorDesc.layout = layout;
    descriptorDesc.transient = true;
    descriptorDesc.debugName = "Tonemap.DS0";
    descriptors = device->CreateDescriptorSet(descriptorDesc);
    if (!descriptors.IsValid())
        return false;
    // uExposure points at the initialized default buffer: tonemap.frag reads it even when
    // useAutoExposure is 0.
    const std::array<DescriptorWrite, kTonemapSet0SlotCount> slotWrites = {{
        {.Type = DescriptorType::CombinedImageSampler, .Texture = texture, .Sampler = resources->sampler},
        {.Type = DescriptorType::StorageBuffer, .Buffer = resources->exposureBuffer, .Range = kTonemapExposureStateBytes},
        {.Type = DescriptorType::StorageBuffer, .Buffer = resources->aces2TablesBuffer, .Range = kAces2TablesBytes},
        {.Type = DescriptorType::CombinedImageSampler,
         .Texture = lut.Lut3D.IsValid() ? lut.Lut3D : resources->identityLut.Lut3D,
         .Sampler = resources->sampler},
        {.Type = DescriptorType::CombinedImageSampler,
         .Texture = lut.Lut1DStrip.IsValid() ? lut.Lut1DStrip : resources->identityLut.Lut1DStrip,
         .Sampler = resources->sampler},
    }};
    std::array<DescriptorWrite, kTonemapSet0SlotCount> writes{};
    uint32_t count = 0;
    for (uint32_t slot = 0; slot < kTonemapSet0SlotCount; ++slot)
    {
        if (!set0Bindings[slot])
            continue;
        writes[count] = slotWrites[slot];
        writes[count].Binding = *set0Bindings[slot];
        ++count;
    }
    device->WriteDescriptorSet(descriptors, std::span(writes.data(), count));
    return true;
}

static void RecordTonemapPass(RenderGraph::RGContext& context, GraphicsPipelineId pipelineId,
                              DescriptorSetHandle descriptors, const NamedPushConstantWriter& pushConstants,
                              uint32_t width, uint32_t rowBegin, uint32_t rowCount)
{
    auto* commands = context.Cmd;
    auto* device = context.GetDevice();
    if (!commands || !device)
        return;
    const PipelineHandle pipeline = device->TryGetWarmGraphicsPipeline(pipelineId, context.BuildCurrentFormatKey());
    if (!pipeline.IsValid())
        return;

    commands->SetPipeline(pipeline);
    if (pushConstants.IsValid())
        pushConstants.Flush(commands);
    commands->SetViewport(0.0f, static_cast<float>(rowBegin), static_cast<float>(width), static_cast<float>(rowCount));
    commands->SetScissor(0, static_cast<int>(rowBegin), static_cast<int>(width), static_cast<int>(rowCount));

    commands->BindDescriptorSet(0, descriptors, pipeline);
    commands->Draw(3, 1);
}

static void DeclareTonemapPass(RenderGraph::RGPassBuilder& pass, GraphicsPipelineId pipelineId,
                               DescriptorSetHandle* descriptors, RenderGraph::RGTexture source,
                               RenderGraph::RGTexture destination, const DescriptorSetLayoutDesc& set0,
                               const std::array<std::optional<uint32_t>, kTonemapSet0SlotCount>& set0Bindings,
                               CubeLutGpuBindingState lut, bool partialRows)
{
    pass.UsePipeline(pipelineId);
    pass.Prepare([descriptors, source, set0, set0Bindings, lut](RenderGraph::RGPrepareContext& context) {
        return PrepareTonemapDescriptors(context, source, set0, set0Bindings, *descriptors, lut);
    });
    pass.Read(source, RenderGraph::RGTextureRead::Sampled);
    RenderGraph::RGAttachmentOps ops{};
    // Full-screen triangle overwrites every pixel.
    ops.Load = partialRows ? RenderGraph::RGLoadOp::Load : RenderGraph::RGLoadOp::DontCare;
    ops.Store = RenderGraph::RGStoreOp::Store;
    pass.AttachColor(0, destination, ops);
}

GraphicsPipelineId GetOrCreateTonemapPipeline(IDevice& device)
{
	TonemapDeviceResources& res = GetTonemapDeviceResources(device);
	if (res.pipelineId.IsValid())
		return res.pipelineId;
	const auto& shaders = GetTonemapShaderBytes(device);
	if (!shaders.vs || shaders.vs->empty() || !shaders.fs || shaders.fs->empty())
		return {}; // loader retries next frame — never latch the failure

	// Layout + push-constant block derived from the shaderpkg's reflection meta
	// (never hand-mirrored — see TonemapShaderBytes). Kept only on success: a
	// failure tries again at the next declaration. Mirrors GetOrCreateSRGBEncodePipeline.
	GraphicsPipelineDesc gd{};
	gd.Kind = GraphicsPipelineKind::VertexFragment;
	gd.VertexShader = shaders.vs;
	gd.PixelShader = shaders.fs;
	gd.Topology = PrimitiveTopology::TriangleList;
	gd.Rasterization.cullMode = CullModeFlagBits::None;
	gd.Rasterization.frontFace = FrontFace::CounterClockwise;
	gd.DepthStencil.depthTestEnable = false;
	gd.DepthStencil.depthWriteEnable = false;
	DynamicStateInfo dyn{};
	dyn.states.push_back(DynamicState::Viewport);
	dyn.states.push_back(DynamicState::Scissor);
	gd.DynamicState = std::move(dyn);
	gd.DebugName = "Tonemap.Pipeline";
	DescriptorSetLayoutDesc set0{};
	{
		std::string metaError;
		if (!MaterialHelper::ApplyShaderMetaToGraphicsDesc(
				device, shaders.meta, gd, MaterialBuilder::MergeMode::Auto, {true, 128},
				[&](uint32_t setIndex, DescriptorSetLayoutDesc& dsl)
				{
					if (setIndex == 0)
						set0 = dsl;
				},
				&metaError))
		{
			static bool s_WarnedMeta = false;
			if (!s_WarnedMeta)
			{
				s_WarnedMeta = true;
				Logger::Log::Warning("Passes::Tonemap: shader meta rejected ({})", metaError);
			}
			return {};
		}
	}
	const GraphicsPipelineId pipelineId = device.InternGraphicsPipeline(std::move(gd));
	if (pipelineId.IsValid())
	{
		// The record keeps this id until the device cleanup, so a pipeline cache clear must not free it.
		device.GetMutablePipelineCache().PinGraphicsPipeline(pipelineId);
		res.pipelineId = pipelineId;
		res.set0 = std::move(set0);
	}
	return pipelineId;
}

void RequestTonemapPipeline(IDevice& device, const PipelineFormatKey& formats)
{
	if (const GraphicsPipelineId pipelineId = GetOrCreateTonemapPipeline(device); pipelineId.IsValid())
		device.RequestGraphicsPipeline(pipelineId, formats);
}

DescriptorSetHandle GetOrCreateTonemapDescriptorSet(IDevice& device, TextureHandle source, const CubeLutGpuBindingState& lut)
{
	const TonemapDeviceResources* res = GetOrCreateTonemapResources(&device);
	if (!res || !res->pipelineId.IsValid() || !res->sampler.IsValid() || !res->exposureBuffer.IsValid())
		return {};
	// uExposure points at the initialized default buffer: tonemap.frag reads it even when
	// useAutoExposure is 0.
	const std::array<DescriptorWrite, kTonemapSet0SlotCount> slotWrites = {{
		{.Type = DescriptorType::CombinedImageSampler, .Texture = source, .Sampler = res->sampler},
		{.Type = DescriptorType::StorageBuffer, .Buffer = res->exposureBuffer, .Range = kTonemapExposureStateBytes},
		{.Type = DescriptorType::StorageBuffer, .Buffer = res->aces2TablesBuffer, .Range = kAces2TablesBytes},
		{.Type = DescriptorType::CombinedImageSampler,
		 .Texture = lut.Lut3D.IsValid() ? lut.Lut3D : res->identityLut.Lut3D,
		 .Sampler = res->sampler},
		{.Type = DescriptorType::CombinedImageSampler,
		 .Texture = lut.Lut1DStrip.IsValid() ? lut.Lut1DStrip : res->identityLut.Lut1DStrip,
		 .Sampler = res->sampler},
	}};
	const auto& bindings = GetTonemapShaderBytes(device).set0Bindings;
	std::array<DescriptorWrite, kTonemapSet0SlotCount> writes{};
	uint32_t count = 0;
	for (uint32_t slot = 0; slot < kTonemapSet0SlotCount; ++slot)
	{
		if (!bindings[slot])
			continue;
		writes[count] = slotWrites[slot];
		writes[count].Binding = *bindings[slot];
		++count;
	}
	return device.GetOrCreateDescriptorSet(res->set0, std::span(writes.data(), count), "Tonemap.DS0");
}

RenderGraph::RGPass AddTonemapPassRG(RenderGraph::RGFrame& frame, RenderGraph::RGTexture source, RenderGraph::RGTexture destination,
                             const TonemapParams& params, const char* passName)
{
	IDevice* device = frame.Device();
	if (!device || !source.IsValid() || !destination.IsValid() || source.Id == destination.Id)
		return {};
	const auto& shaders = GetTonemapShaderBytes(*device);
	if (!shaders.vs || shaders.vs->empty() || !shaders.fs || shaders.fs->empty())
		return {}; // loader retries next frame — never latch the failure
	const GraphicsPipelineId pipelineId = GetOrCreateTonemapPipeline(*device);
	const DescriptorSetLayoutDesc& set0 = GetTonemapDeviceResources(*device).set0;
	if (!pipelineId.IsValid())
		return {};

	// TonemapParams -> push constants by MEMBER NAME against the reflected
	// block, resolved at declaration (the by-value contract). Unnamed members
	// (ditherMode, useAutoExposure) stay zero: outEncoding=1 emits undithered
	// display-referred LINEAR, and this standalone pass never meters.
	NamedPushConstantWriter pushConstants =
		shaders.meta.PushConstants.empty()
			? NamedPushConstantWriter(shaders.meta, std::string{})
			: NamedPushConstantWriter(shaders.meta, shaders.meta.PushConstants[0].Name);
	if (pushConstants.IsValid())
	{
		pushConstants.Add("exposure", params.exposure);
		pushConstants.Add("look", params.look);
		pushConstants.Add("outEncoding", params.outEncoding);
		pushConstants.Add("paperWhiteNits", params.paperWhiteNits);
		pushConstants.Add("maxOutputNits", params.maxOutputNits);
		pushConstants.Add("preserveAlpha", params.preserveAlpha);
        pushConstants.Add("lutIntensity", std::clamp(params.lutIntensity, 0.0f, 1.0f));
        pushConstants.Add("lutInputEncoding", params.lut.InputEncoding);
        pushConstants.Add("lutSize3d", params.lut.Size3D);
        pushConstants.Add("lutSize1d", params.lut.Size1D);
        pushConstants.Add("lutFlags", params.lut.Flags);
        pushConstants.Add("lut1dInMin", params.lut.In1DMin);
        pushConstants.Add("lut1dInMax", params.lut.In1DMax);
        pushConstants.Add("lut3dInMin", params.lut.In3DMin);
        pushConstants.Add("lut3dInMax", params.lut.In3DMax);
	}

	const RenderGraph::RGResourceDesc destinationDesc = frame.Graph().ResourceDesc(destination.Id);
	const uint32_t width = destinationDesc.Width > 0 ? destinationDesc.Width : 1u;
	const uint32_t height = destinationDesc.Height > 0 ? destinationDesc.Height : 1u;
    const bool partialRows = params.targetRowEnd > params.targetRowBegin && params.targetRowEnd <= height &&
                             (params.targetRowBegin > 0 || params.targetRowEnd < height);
    const uint32_t rowBegin = partialRows ? params.targetRowBegin : 0u;
    const uint32_t rowCount = partialRows ? params.targetRowEnd - params.targetRowBegin : height;

	auto* descriptors = frame.AllocatePassData<DescriptorSetHandle>();
	return frame.AddPass(
		passName ? passName : "Tonemap", PassPhase::kFinalize,
		[pipelineId, descriptors, source, destination, &set0, &shaders, lut = params.lut, partialRows](RenderGraph::RGPassBuilder& pass)
		{
		    DeclareTonemapPass(pass, pipelineId, descriptors, source, destination, set0, shaders.set0Bindings, lut, partialRows);
		},
		[pipelineId, descriptors, pushConstants, width, rowBegin, rowCount](RenderGraph::RGContext& context)
		{
		    RecordTonemapPass(context, pipelineId, *descriptors, pushConstants, width, rowBegin, rowCount);
		});
}

} // namespace Passes
} // namespace Rendering
} // namespace GameEngine
