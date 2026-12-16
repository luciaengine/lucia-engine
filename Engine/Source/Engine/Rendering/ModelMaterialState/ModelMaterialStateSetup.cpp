#include "Engine/Rendering/ModelMaterialState/ModelMaterialStateSetup.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Core/Engine.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ModelMaterialBridge.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/RenderServices.h"

#include <memory>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

std::vector<GUID> BuildModelFollowMaterials(const ModelAsset& model, std::span<const GUID> slotMaterials)
{
    std::vector<GUID> followMaterials(model.GetMeshCount());
    for (uint32 submesh = 0; submesh < model.GetMeshCount(); ++submesh)
    {
        const uint32 materialIndex = model.GetMesh(submesh).MaterialIndex;
        if (materialIndex < slotMaterials.size())
            followMaterials[submesh] = slotMaterials[materialIndex];
    }
    return followMaterials;
}

std::vector<std::vector<GUID>> BuildModelVariantMaterials(const ModelAsset& model,
                                                          const GUID& modelGuid,
                                                          std::span<const GUID> slotMaterials)
{
    const auto& variants = model.GetMaterialVariants();
    std::vector<std::vector<GUID>> out(model.GetMeshCount());
    if (variants.empty())
        return out;

    for (uint32 submesh = 0; submesh < model.GetMeshCount(); ++submesh)
        out[submesh].resize(variants.size(), GUID::Null());

    for (size_t vi = 0; vi < variants.size(); ++vi)
    {
        for (const auto& [meshIdx, matIdx] : variants[vi].MeshMaterialOverrides)
        {
            if (meshIdx >= model.GetMeshCount())
                continue;
            const GUID resolved = (matIdx < slotMaterials.size() && !slotMaterials[matIdx].IsNull())
                                      ? slotMaterials[matIdx]
                                      : ModelMaterialBridge::DeriveMaterialGuid(modelGuid, matIdx);
            out[meshIdx][vi] = resolved;
        }
    }
    return out;
}

std::shared_ptr<const Rendering::ModelMaterialState> KeepModelMaterialState(RenderServices& renderServices,
                                                                            const GUID& modelGuid,
                                                                            const ModelAsset& model)
{
    auto state = std::make_shared<Rendering::ModelMaterialState>();
    state->Converted = std::make_shared<const std::vector<ConvertedModelMaterial>>(
        ModelMaterialBridge::ConvertAll(modelGuid, model.GetMaterials()));
    state->SlotMaterials = ResolveModelSlotMaterials(modelGuid, model);
    state->FollowMaterials = BuildModelFollowMaterials(model, state->SlotMaterials);
    state->VariantMaterials = BuildModelVariantMaterials(model, modelGuid, state->SlotMaterials);
    renderServices.GetMeshGPURegistry().KeepModelMaterials(modelGuid, state);
    return state;
}

void RegisterResidentSlotMaterials(RenderServices& renderServices, const Rendering::ModelMaterialState& state)
{
    AssetManager* assetManager = EngineCore::GetInstance().TryGetAssetManager();
    if (!assetManager)
        return;
    for (uint32 index = 0; index < state.SlotMaterials.size(); ++index)
    {
        const GUID& slotMaterial = state.SlotMaterials[index];
        if (slotMaterial == (*state.Converted)[index].derivedGuid ||
            renderServices.Materials().Registry().Find(slotMaterial))
            continue;
        if (SharedPtr<Asset> resident = assetManager->GetAsset(slotMaterial))
            RegisterLoadedStandaloneMaterial(renderServices, slotMaterial, resident.get());
    }
}

} // namespace GameEngine::Engine::Renderer
