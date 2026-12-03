#include "Rendering/Materials/MaterialHelper.h"

#include "Rendering/ShaderCache/ShaderPackageIO.h"

namespace GameEngine::Rendering
{

ComputePipelineId MaterialHelper::InternComputePackage(IDevice& device, const char* pkgPath,
                                                       const char* debugName,
                                                       std::unique_ptr<ShaderMeta>& outMeta,
                                                       DescriptorSetLayoutDesc& outSet0, std::string* outError)
{
    ShaderPackage pkg{};
    std::string loadError;
    if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &loadError))
    {
        if (outError != nullptr)
            *outError = std::string("cannot load ") + pkgPath + ": " + loadError;
        return {};
    }
    auto stage = pkg.stageBytes.find("cs");
    if (stage == pkg.stageBytes.end() || stage->second.empty())
    {
        if (outError != nullptr)
            *outError = std::string(pkgPath) + " has no compute stage";
        return {};
    }
    outMeta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(stage->second));
    desc.DebugName = debugName;
    outSet0 = DescriptorSetLayoutDesc{};
    const MaterialBuilder::LayoutPatchFn keepSet0 = [&outSet0](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
    {
        if (setIndex == 0)
            outSet0 = layout;
    };
    ApplyShaderMetaToComputeDesc(device, *outMeta, desc, MaterialBuilder::MergeMode::Auto,
                                 MaterialBuilder::PushConstantPolicy{}, keepSet0,
                                 outError);
    return device.InternComputePipeline(std::move(desc));
}

} // namespace GameEngine::Rendering
