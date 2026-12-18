// ModelMaterialBridge implementation: converts ModelAsset::Material to MaterialDocument.

#include "Engine/Rendering/ModelMaterialBridge.h"
#include "AssetCore/SubassetDeriveKeys.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine
{
namespace Engine::Renderer
{
namespace
{
bool IsIdentityTransform(const std::array<float, 8>& st)
{
    return st[0] == 1.0f && st[1] == 0.0f && st[2] == 0.0f &&
           st[4] == 0.0f && st[5] == 1.0f && st[6] == 0.0f;
}

// An emission component as a file stores it, made usable: negative, NaN and infinite values read 0.
float CleanEmissionComponent(float value)
{
    return std::isfinite(value) && value > 0.0f ? value : 0.0f;
}

// The imported emission color as the material's emission: the color normalized to a [0, 1] color in
// `emissive` and its brightness in nits in `emissionLuminance`, a peak of 1 being reference white.
// The importer has already folded the source's emission factor and strength into the color; the
// surface multiplies it with the emissive texture. Black writes nothing, which the defaults read as
// no emission (luminance 0), a bound texture included. An imported emission is physical: showing it
// whatever the view's exposure is the author's choice in the material.
void AddEmission(MaterialDocument& doc, const ImportedMaterialData& material)
{
    const float color[3] = {CleanEmissionComponent(material.EmissiveColor[0]),
                            CleanEmissionComponent(material.EmissiveColor[1]),
                            CleanEmissionComponent(material.EmissiveColor[2])};
    const float peak = std::max({color[0], color[1], color[2]});
    if (peak <= 0.0f)
        return;
    doc.properties["emissive"] = std::vector<float>{color[0] / peak, color[1] / peak, color[2] / peak};
    doc.properties["emissionLuminance"] = Components::kReferenceWhiteNits * peak;
    doc.properties["emissiveExposureWeight"] = kDefaultEmissiveExposureWeight;
}

float UnitFactor(float value)
{
    return std::isfinite(value) ? Math::Clamp01(value) : 0.0f;
}

void AddImportedPhysicalFactors(MaterialDocument& doc, const ImportedMaterialData& material)
{
    if (const auto& sheen = material.Sheen)
    {
        const auto& factor = sheen->ColorFactor;
        const std::vector<float> color{UnitFactor(factor.r), UnitFactor(factor.g), UnitFactor(factor.b)};
        if (std::ranges::any_of(color, [](float value) { return value > 0.0f; }))
        {
            doc.properties["enableSheen"] = true;
            doc.properties["sheenColor"] = color;
            doc.properties["sheenRoughness"] = UnitFactor(sheen->RoughnessFactor);
        }
    }

    if (const auto& coat = material.Clearcoat; coat && UnitFactor(coat->Factor) > 0.0f)
    {
        doc.properties["enableClearCoat"] = true;
        doc.properties["clearCoat"] = UnitFactor(coat->Factor);
        doc.properties["clearCoatRoughness"] = UnitFactor(coat->RoughnessFactor);
    }

    if (const auto& anisotropy = material.Anisotropy; anisotropy && UnitFactor(anisotropy->Strength) > 0.0f)
    {
        doc.properties["enableAnisotropy"] = true;
        doc.properties["anisotropy"] = UnitFactor(anisotropy->Strength);
        doc.properties["anisotropyRotation"] = std::isfinite(anisotropy->Rotation) ? anisotropy->Rotation : 0.0f;
    }

    if (const auto& film = material.Iridescence; film && UnitFactor(film->Factor) > 0.0f)
    {
        doc.properties["enableIridescence"] = true;
        doc.properties["thinFilmWeight"] = UnitFactor(film->Factor);
        doc.properties["thinFilmIor"] = std::isfinite(film->Ior) ? std::max(1.0f, film->Ior) : 1.3f;
        doc.properties["thinFilmThickness"] = CleanEmissionComponent(film->ThicknessMaximum);
    }

    if (!material.Transmission || UnitFactor(material.Transmission->Factor) == 0.0f)
        return;

    doc.properties["enableTransmission"] = true;
    doc.properties["transmissionWeight"] = UnitFactor(material.Transmission->Factor);
    doc.properties["transmissionColor"] = std::vector<float>{
        UnitFactor(material.DiffuseColor[0]), UnitFactor(material.DiffuseColor[1]), UnitFactor(material.DiffuseColor[2])};
    const auto& volume = material.Volume;
    if (volume && CleanEmissionComponent(volume->ThicknessFactor) > 0.0f)
    {
        const auto& attenuation = volume->AttenuationColor;
        doc.properties["enableTransmissionThick"] = true;
        doc.properties["refractionDistance"] = volume->ThicknessFactor;
        doc.properties["attenuationColor"] = std::vector<float>{
            UnitFactor(attenuation.r), UnitFactor(attenuation.g), UnitFactor(attenuation.b)};
        // The shader uses zero to disable absorption. glTF uses infinite attenuation distance.
        doc.properties["attenuationDistance"] = CleanEmissionComponent(volume->AttenuationDistance);
    }
}

void AddTextureTransform(MaterialDocument& doc,
                         const char* textureName,
                         const std::array<float, 8>& st)
{
    if (!IsIdentityTransform(st))
        doc.textureTransforms[textureName] = st;
}

enum class PhysicalMap
{
    SheenColor,
    SheenRoughness,
    CoatWeight,
    CoatRoughness,
    Anisotropy,
    FilmWeight,
    FilmThickness,
    Transmission,
    VolumeThickness,
    Count
};

using PhysicalMapRefs = std::array<const ImportedMaterialTexture*, static_cast<size_t>(PhysicalMap::Count)>;

PhysicalMapRefs ImportedPhysicalMaps(const ImportedMaterialData& material)
{
    const auto* sheen = material.Sheen ? &*material.Sheen : nullptr;
    const auto* coat = material.Clearcoat ? &*material.Clearcoat : nullptr;
    const auto* anisotropy = material.Anisotropy ? &*material.Anisotropy : nullptr;
    const auto* film = material.Iridescence ? &*material.Iridescence : nullptr;
    const auto* transmission = material.Transmission ? &*material.Transmission : nullptr;
    const auto* volume = material.Volume ? &*material.Volume : nullptr;
    return {
        sheen ? &sheen->ColorTexture : nullptr,
        sheen ? &sheen->RoughnessTexture : nullptr,
        coat ? &coat->Texture : nullptr,
        coat ? &coat->RoughnessTexture : nullptr,
        anisotropy ? &anisotropy->Texture : nullptr,
        film ? &film->Texture : nullptr,
        film ? &film->ThicknessTexture : nullptr,
        transmission ? &transmission->Texture : nullptr,
        volume ? &volume->ThicknessTexture : nullptr,
    };
}

bool HasImportedPhysicalTextures(const ImportedMaterialData& material)
{
    if (material.Clearcoat && !material.Clearcoat->NormalTexture.Reference.empty())
        return true;
    const auto refs = ImportedPhysicalMaps(material);
    return std::any_of(refs.begin(), refs.end(), [](const auto* ref) { return ref && !ref->Reference.empty(); });
}

bool SameSampling(const ImportedMaterialTexture& a, const ImportedMaterialTexture& b)
{
    return a.Reference == b.Reference && a.TexCoord == b.TexCoord && a.Transform == b.Transform;
}

bool SupportedPhysicalTexture(const ImportedMaterialTexture& texture)
{
    return texture.TexCoord >= 0 && texture.TexCoord <= 1 &&
        std::all_of(texture.Transform.begin(), texture.Transform.end(), [](float value) { return std::isfinite(value); });
}

void AddImportedPhysicalBinding(MaterialDocument& doc, const std::string& slot, const ImportedMaterialTexture& texture)
{
    doc.textures[slot] = texture.Reference.c_str();
    auto transform = texture.Transform;
    transform[3] = static_cast<float>(texture.TexCoord);
    if (texture.TexCoord != 0 || !IsIdentityTransform(transform))
        doc.textureTransforms[slot] = transform;
}

void AddImportedPhysicalTextures(MaterialDocument& doc, const ImportedMaterialData& material)
{
    constexpr uint32_t kFirstPhysicalSlot = 6;
    constexpr uint32_t kPhysicalSlotCount = 6;
    constexpr size_t kMapsPerWord = 5;
    const auto refs = ImportedPhysicalMaps(material);
    const auto* color = refs[static_cast<size_t>(PhysicalMap::SheenColor)];
    const auto* coatNormal = material.Clearcoat ? &material.Clearcoat->NormalTexture : nullptr;
    std::array<const ImportedMaterialTexture*, kPhysicalSlotCount> slots{};
    std::array<uint32_t, 2> packedSlots{};
    uint32_t slotCount = 0;
    for (size_t map = 0; map < refs.size(); ++map)
    {
        const auto* texture = refs[map];
        if (!texture || texture->Reference.empty())
            continue;
        if (!SupportedPhysicalTexture(*texture))
        {
            Logger::Log::Warning("glTF material '{}': extension maps require finite UV transforms on UV0 or UV1; texture bindings refused.",
                                 doc.materialName);
            return;
        }

        // An alpha read may share the sRGB sheen view. RGB data requires a linear view.
        const bool sameColorSource = map != 0 && color && color->Reference == texture->Reference;
        const bool canShareColor = map == static_cast<size_t>(PhysicalMap::SheenRoughness) &&
            sameColorSource && SameSampling(*color, *texture);
        if (sameColorSource && !canShareColor)
        {
            Logger::Log::Warning("glTF material '{}': one image needs separate sheen color and data views; texture bindings refused.",
                                 doc.materialName);
            return;
        }

        uint32_t slot = 0;
        while (slot < slotCount && !SameSampling(*slots[slot], *texture))
            ++slot;
        if (slot == kPhysicalSlotCount)
        {
            Logger::Log::Warning("glTF material '{}': more than six distinct extension textures require slots; texture bindings refused.",
                                 doc.materialName);
            return;
        }
        if (slot == slotCount)
            slots[slotCount++] = texture;
        packedSlots[map / kMapsPerWord] |= (slot + kFirstPhysicalSlot) << ((map % kMapsPerWord) * 4u);
    }

    if (coatNormal && !coatNormal->Reference.empty() && !SupportedPhysicalTexture(*coatNormal))
    {
        Logger::Log::Warning("glTF material '{}': coat normal requires a finite UV transform on UV0 or UV1; texture bindings refused.",
                             doc.materialName);
        return;
    }

    for (uint32_t slot = 0; slot < slotCount; ++slot)
    {
        const std::string name = slots[slot] == color ? "gltfSheenColorMap" : "gltfDataMap" + std::to_string(slot);
        AddImportedPhysicalBinding(doc, name, *slots[slot]);
    }

    float coatNormalScale = 1.0f;
    if (coatNormal && !coatNormal->Reference.empty())
    {
        AddImportedPhysicalBinding(doc, "coatNormalMap", *coatNormal);
        if (material.Clearcoat->Factor > 0.0f)
            doc.properties["enableCoatNormal"] = true;
        if (std::isfinite(material.Clearcoat->NormalScale))
            coatNormalScale = material.Clearcoat->NormalScale;
    }
    const float minimumFilmThickness = material.Iridescence
        ? CleanEmissionComponent(material.Iridescence->ThicknessMinimum) : 0.0f;

    // Two 20-bit words fit exactly in floats. A zero nibble means no texture.
    doc.properties["userVec0"] = std::vector<float>{
        static_cast<float>(packedSlots[0]), static_cast<float>(packedSlots[1]), minimumFilmThickness, coatNormalScale};
}

// The standard surface samples emissive and AO maps as well; only separate
// roughness and metallic maps need the extended surface, which has no
// combined metallic-roughness slot.
bool NeedsExtendedSurface(const ImportedMaterialData& material)
{
    return !material.RoughnessTexture.empty() || !material.MetallicTexture.empty();
}
} // namespace

void ModelMaterialBridge::EnablePhysicalLobes(MaterialDocument& document, PhysicalLobes lobes)
{
    if (lobes == PhysicalLobes::None)
        return;
    for (const char* lobe : {"enableClearCoat", "enableSheen", "enableAnisotropy", "enableIridescence"})
        document.properties[lobe] = true;
    if (lobes == PhysicalLobes::Transmissive)
        document.properties["enableTransmissionThick"] = true;
}

GUID ModelMaterialBridge::DeriveMaterialGuid(const GUID& modelGuid, uint32_t materialIndex)
{
    // Key layout lives in AssetCore/SubassetDeriveKeys.h; the journal persists
    // the keys so container renames can cascade redirects for these GUIDs.
    return GUID::Derive(modelGuid, ModelMaterialDeriveKey(materialIndex));
}

ConvertedModelMaterial ModelMaterialBridge::Convert(const GUID& modelGuid,
                                                    uint32_t materialIndex,
                                                    const ImportedMaterialData& material)
{
    ConvertedModelMaterial result{};
    result.materialIndex = materialIndex;
    result.derivedGuid = DeriveMaterialGuid(modelGuid, materialIndex);

    // --- MaterialDocument ---

    MaterialDocument& doc = result.document;
    doc.schemaVersion = 3;
    doc.materialName = SlotName(material, materialIndex);

    // Lighting model: glTF materials are PBR by default.
    doc.lightingModel = "StandardPBR";

    const bool hasExtendedTextures = NeedsExtendedSurface(material);
    doc.surfaceShader = SurfaceShaderOf(material);

    // --- Properties ---

    // Base color (diffuseColor in ModelAsset is float[4]).
    doc.properties["baseColor"] = std::vector<float>{
        material.DiffuseColor[0],
        material.DiffuseColor[1],
        material.DiffuseColor[2],
        material.DiffuseColor[3]};

    // Metallic-roughness.
    doc.properties["metallic"] = material.Metallic;
    doc.properties["roughness"] = material.Roughness;

    AddEmission(doc, material);
    AddImportedPhysicalFactors(doc, material);

    // Alpha cutoff (relevant when AlphaMode == Mask).
    doc.properties["alphaCutoff"] = material.AlphaCutoff;

    // --- Textures ---

    if (!material.DiffuseTexture.empty())
    {
        doc.textures["albedoMap"] = std::string(material.DiffuseTexture.c_str());
        AddTextureTransform(doc, "albedoMap", material.DiffuseTextureTransform);
    }

    if (!material.NormalTexture.empty())
    {
        doc.textures["normalMap"] = std::string(material.NormalTexture.c_str());
        AddTextureTransform(doc, "normalMap", material.NormalTextureTransform);
    }

    if (!material.SpecularTexture.empty() && !hasExtendedTextures)
    {
        doc.textures["metallicRoughnessMap"] = std::string(material.SpecularTexture.c_str());
        AddTextureTransform(doc, "metallicRoughnessMap", material.SpecularTextureTransform);
    }

    if (!material.EmissiveTexture.empty())
    {
        doc.textures["emissiveMap"] = std::string(material.EmissiveTexture.c_str());
        AddTextureTransform(doc, "emissiveMap", material.EmissiveTextureTransform);
    }

    if (!material.OcclusionTexture.empty())
    {
        doc.textures["aoMap"] = std::string(material.OcclusionTexture.c_str());
        AddTextureTransform(doc, "aoMap", material.OcclusionTextureTransform);
    }

    if (!material.RoughnessTexture.empty())
    {
        doc.textures["roughnessMap"] = std::string(material.RoughnessTexture.c_str());
        AddTextureTransform(doc, "roughnessMap", material.RoughnessTextureTransform);
    }

    if (!material.MetallicTexture.empty())
    {
        doc.textures["metallicMap"] = std::string(material.MetallicTexture.c_str());
        AddTextureTransform(doc, "metallicMap", material.MetallicTextureTransform);
    }

    if (doc.surfaceShader == "Surfaces/standard_pbr_gltf.glsl")
        AddImportedPhysicalTextures(doc, material);

    // --- Render state ---

    doc.doubleSided = material.DoubleSided;
    doc.ignoreVertexColor = material.IgnoresVertexColor;

    switch (material.AlphaMode)
    {
    case AlphaMode::Mask:
        doc.alphaMode = MaterialAlphaMode::Mask;
        break;
    case AlphaMode::Blend:
        doc.alphaMode = MaterialAlphaMode::Blend;
        break;
    default:
        doc.alphaMode = MaterialAlphaMode::Opaque;
        break;
    }

    return result;
}

std::string ModelMaterialBridge::SlotName(const ImportedMaterialData& material, uint32_t materialIndex)
{
    return material.Name.empty() ? "EmbeddedMaterial_" + std::to_string(materialIndex)
                                 : std::string(material.Name.c_str());
}

std::string_view ModelMaterialBridge::SurfaceShaderOf(const ImportedMaterialData& material)
{
    if (material.ForestCanopyCoverage && material.AlphaMode == AlphaMode::Mask && !material.DiffuseTexture.empty())
        return "Surfaces/forest_canopy.glsl";
    if (NeedsExtendedSurface(material))
        return "Surfaces/standard_pbr_extended.glsl";
    if (HasImportedPhysicalTextures(material))
        return "Surfaces/standard_pbr_gltf.glsl";
    return "Surfaces/standard_pbr.glsl";
}

std::vector<ConvertedModelMaterial> ModelMaterialBridge::ConvertAll(
    const GUID& modelGuid,
    const std::vector<ImportedMaterialData>& materials)
{
    std::vector<ConvertedModelMaterial> results;
    results.reserve(materials.size());

    for (uint32_t i = 0; i < static_cast<uint32_t>(materials.size()); ++i)
    {
        results.push_back(Convert(modelGuid, i, materials[i]));
    }

    return results;
}

} // namespace Engine::Renderer
} // namespace GameEngine
