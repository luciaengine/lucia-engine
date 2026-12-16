#include "Inspectors/MaterialInspectorSections.h"

#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Core/Engine.h"
#include "Editor/Materials/MaterialBlendMode.h"
#include "Editor/Settings/Render/RenderProjectSettings.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialDeformationMargins.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialBatchCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "ProceduralMaterial/MaterialGraphPresets.h"
#include "Rendering/Materials/MaterialAlphaMode.h"
#include "Rendering/Materials/MaterialBlend/MaterialBlend.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/InspectorNotice.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Editor
{

namespace
{

constexpr const char* kPatternSymmetryTooltip =
    "The turns and mirrors that leave the pattern the same. Square: a square grid or square stones, the same "
    "after a quarter turn. Rectangular: a grid of oblong tiles, the same after a half turn or a mirror. "
    "None: brick rows, planks, herringbone and photo textures. A Spline Paving's Blend seam bends the tile "
    "lines of a Square or Rectangular pattern and fades a None pattern.";

constexpr const char* kTextureFilterTooltip =
    "How the material samples its textures. Trilinear: smooth across mip levels and sharp at grazing angles. "
    "Bilinear: no blend between mip levels. Point: the nearest texel, for pixel art. Trilinear, No "
    "Anisotropy: an atlas whose reads stay inside one tile, such as an impostor's views.";

// The Texture Filter row's options, in the enum's order: the filter and the name the row shows.
struct TextureFilterOption
{
    MaterialTextureFilter Filter;
    const char* Label;
};

constexpr TextureFilterOption kTextureFilterOptions[] = {
    {MaterialTextureFilter::Trilinear, "Trilinear"},
    {MaterialTextureFilter::Bilinear, "Bilinear"},
    {MaterialTextureFilter::Point, "Point"},
    {MaterialTextureFilter::TrilinearIsotropic, "Trilinear, No Anisotropy"},
};

constexpr const char* kBlendTooltip =
    "How the material's color mixes with what is behind it. A mesh uses it when Alpha Mode is Blend, and picking "
    "another option sets Alpha Mode to Blend. Particles always use it.";

// Under the row while the material does not draw with Blend; {} is the Alpha Mode row's value. Particle renderers
// draw their material with Blend whatever it says (ParticleMaterials.cpp, BuildParticleRenderMaterialDocument).
constexpr const char* kBlendUnusedNote =
    "Blend has no effect on a mesh while Alpha Mode is {}. Set Alpha Mode to Blend to use it. Particles always "
    "use it.";

struct BlendOption
{
    MaterialRows::MaterialBlendMode Mode;
    const char* Description;
};

// In the order of MaterialBlendMode: AddMaterialBlendRow selects an option by its mode's index.
constexpr std::array<BlendOption, 3> kBlendOptions = {{
    {MaterialRows::MaterialBlendMode::Alpha,
     "Covers what is behind it in proportion to its opacity. For smoke, dust and most transparent surfaces."},
    {MaterialRows::MaterialBlendMode::Premultiplied,
     "Like Alpha, and adds its color at full strength. For textures saved with color already multiplied by "
     "opacity, such as fire and smoke in one texture."},
    {MaterialRows::MaterialBlendMode::Additive,
     "Adds its color, scaled by its opacity, to what is behind it, so it only brightens. For flames, sparks and "
     "glows."},
}};

consteval bool OptionsFollowModeOrder()
{
    for (std::size_t index = 0; index < kBlendOptions.size(); ++index)
        if (static_cast<std::size_t>(kBlendOptions[index].Mode) != index)
            return false;
    return true;
}
static_assert(OptionsFollowModeOrder(), "kBlendOptions lists the modes in the order of MaterialBlendMode");

constexpr const char* kCustomBlendDescription =
    "A blend from the material file that this list does not offer. Edit it in the file.";

constexpr const char* kDeformationTooltip = "What moves the vertices of this material: its shader graph or its "
                                            "vertex modifier file.";

constexpr const char* kEnvelopeTooltip =
    "The deformation envelope: the farthest distance that this material moves a vertex. A vertex modifier file "
    "declares it with '// @deformationEnvelope <meters>'; a shader graph cannot declare it. Culling widens the "
    "bounds of each instance by it, so a moving instance is not culled while a part of it is on screen.";

std::string CustomBlendText(const MaterialBlendState& blend)
{
    return std::format("Blend from the file: srcColor = {}, dstColor = {}, colorOp = {}, srcAlpha = {}, "
                       "dstAlpha = {}, alphaOp = {}. Edit it in the material file, or pick an option to replace it.",
                       MaterialBlendFactorToString(blend.SrcColorFactor),
                       MaterialBlendFactorToString(blend.DstColorFactor), MaterialBlendOpToString(blend.ColorOp),
                       MaterialBlendFactorToString(blend.SrcAlphaFactor),
                       MaterialBlendFactorToString(blend.DstAlphaFactor), MaterialBlendOpToString(blend.AlphaOp));
}

} // namespace

std::unique_ptr<Foldout> MakeMaterialPropertiesFoldout()
{
    auto foldout = std::make_unique<Foldout>();
    foldout->SetTitle("Material Properties");
    foldout->AddClass("material-properties-foldout");
    foldout->AddClass("rp-foldout");
    foldout->GetHeader()->AddClass("material-properties-header");
    foldout->GetContentContainer()->AddClass("material-properties-content");
    foldout->SetExpanded(true);
    return foldout;
}

std::unique_ptr<Foldout> MakeMaterialSection(const std::string& title, bool expanded)
{
    auto section = std::make_unique<Foldout>();
    section->SetTitle(title);
    section->AddClass("rp-foldout");
    section->GetHeader()->AddClass("material-section-header");
    section->GetContentContainer()->AddClass("material-section-content");
    section->SetExpanded(expanded);
    return section;
}

Label* AddMaterialLine(UIElement* parent, const std::string& text)
{
    auto line = std::make_unique<Label>();
    line->AddClass("inspector-text");
    line->AddClass("material-line");
    line->SetText(text);
    Label* raw = line.get();
    parent->AddChild(std::move(line));
    return raw;
}

Label* AddMaterialWarning(UIElement* parent, const std::string& text)
{
    // Not an inspector-text line: the asset view softens that class's colour with a rule more
    // specific than the warning's own, which would turn the warning grey.
    auto line = std::make_unique<Label>();
    line->AddClass("inspector-warning");
    line->AddClass("material-warning");
    line->SetText(text);
    Label* raw = line.get();
    parent->AddChild(std::move(line));
    return raw;
}

Dropdown* AddMaterialPatternSymmetryRow(UIElement* parent, MaterialPatternSymmetry symmetry)
{
    std::vector<Dropdown::Option> options;
    for (const MaterialPatternSymmetry option :
         {MaterialPatternSymmetry::None, MaterialPatternSymmetry::Rectangular, MaterialPatternSymmetry::Square})
    {
        const std::string name = MaterialPatternSymmetryToString(option);
        options.push_back({name, name});
    }
    return InspectorUI::AddDropdownRow(parent, "Pattern Symmetry", options, static_cast<int>(symmetry),
                                       kPatternSymmetryTooltip);
}

Dropdown* AddMaterialTextureFilterRow(UIElement* parent, MaterialTextureFilter filter)
{
    std::vector<Dropdown::Option> options;
    int selected = -1;
    for (const TextureFilterOption& option : kTextureFilterOptions)
    {
        if (option.Filter == filter)
            selected = static_cast<int>(options.size());
        options.push_back({MaterialTextureFilterToString(option.Filter), option.Label});
    }
    return InspectorUI::AddDropdownRow(parent, "Texture Filter", options, selected, kTextureFilterTooltip);
}

Dropdown* AddMaterialBlendRow(UIElement* parent, const MaterialDocument& doc)
{
    const MaterialRows::MaterialBlendMode current = MaterialRows::BlendModeOf(doc.blend);
    std::vector<Dropdown::Option> options;
    for (const BlendOption& blendOption : kBlendOptions)
    {
        Dropdown::Option option;
        option.value = std::string(MaterialRows::BlendModeName(blendOption.Mode));
        option.label = option.value;
        option.description = blendOption.Description;
        options.push_back(std::move(option));
    }
    const bool custom = current == MaterialRows::MaterialBlendMode::Custom;
    if (custom)
    {
        Dropdown::Option option;
        option.value = std::string(MaterialRows::BlendModeName(MaterialRows::MaterialBlendMode::Custom));
        option.label = option.value;
        option.description = kCustomBlendDescription;
        options.push_back(std::move(option));
    }
    Dropdown* dropdown =
        InspectorUI::AddDropdownRow(parent, "Blend", options, static_cast<int>(current), kBlendTooltip);
    // Both notices can show at once (a Custom block on an Opaque or Mask material): the Custom line comes first.
    if (custom)
        InspectorUI::AddNotice(parent, CustomBlendText(*doc.blend), EditorUI::InspectorNotice::Kind::Information);
    const MaterialAlphaMode drawnAlphaMode = Engine::Renderer::GetEffectiveMaterialAlphaMode(doc);
    if (drawnAlphaMode != MaterialAlphaMode::Blend)
        InspectorUI::AddNotice(parent, std::format(kBlendUnusedNote, MaterialAlphaModeToString(drawnAlphaMode)),
                               EditorUI::InspectorNotice::Kind::Information);
    return dropdown;
}

void MakeMaterialRowInactive(const InspectorDrag::SliderWithFloatValueRow& row)
{
    if (row.Row)
        row.Row->SetEnabled(false);
    if (row.Label)
        row.Label->SetEnabled(false);
    if (row.Slider)
        row.Slider->SetEnabled(false);
    if (row.ValueField)
        row.ValueField->SetEnabled(false);
}

void AddMaterialDeformationRows(UIElement* parent, const Engine::Renderer::Material& runtime)
{
    namespace R = Rendering;
    if (!Engine::Renderer::MaterialHasVertexModifier(runtime))
        return;
    const bool fullOutput =
        R::HasKeyword(runtime.GetVariantKey().materialKeywords, R::MaterialKeyword::HasVertexOutputMod);
    // The value names the source of the motion first, so a narrow column still tells a graph from a modifier file.
    if (fullOutput)
        InspectorUI::AddReadoutRow(parent, "Deformation", kDeformationTooltip, "Vertex modifier (whole output)",
                                   "The vertex modifier writes the whole vertex output. The draw path it belongs "
                                   "to culls its own geometry, so the deformation envelope is optional.");
    else if (Engine::Renderer::MaterialModifierIsShaderGraph(runtime))
        InspectorUI::AddReadoutRow(parent, "Deformation", kDeformationTooltip, "Shader graph",
                                   "The shader graph's Vertex Output node moves each vertex position. A shader graph "
                                   "cannot declare a deformation envelope, so culling does not widen the bounds "
                                   "of its instances.");
    else
        InspectorUI::AddReadoutRow(parent, "Deformation", kDeformationTooltip, "Vertex modifier",
                                   "The vertex modifier moves each vertex position. Culling widens the bounds of "
                                   "its instances by the deformation envelope the modifier declares.");

    // A modifier that writes the whole vertex output culls in its own draw path: no envelope row without a declaration.
    const R::DeformationEnvelopeDeclaration& envelope = runtime.GetDeformationEnvelope();
    if (!envelope.Declared && fullOutput)
        return;
    const Engine::Renderer::DeformationMargin margin = Engine::Renderer::ResolveDeformationMargin(runtime);
    std::string text;
    std::string tooltip = margin.Problem;
    if (!envelope.Declared)
        text = "Not declared: no culling margin";
    else if (!margin.Problem.empty())
        text = "Refused: no culling margin";
    else if (envelope.ScaledBy.empty())
    {
        text = std::format("{:g} m", envelope.Meters);
        tooltip = std::format("Culling widens the bounds of each instance by {:g} m.", envelope.Meters);
    }
    else
    {
        text = std::format("{:g} m ({:g} m × {})", margin.Meters, envelope.Meters, envelope.ScaledBy);
        tooltip = std::format("The declared {:g} m times the property {}: culling widens the bounds of each "
                              "instance by {:g} m.",
                              envelope.Meters, envelope.ScaledBy, margin.Meters);
    }
    InspectorUI::AddReadoutRow(parent, "Deformation Envelope", kEnvelopeTooltip, text, tooltip.c_str());
}

namespace
{

uint32_t NonZeroVirtualMaterialBundleId(const GUID& guid, const std::string& bundleKey)
{
    uint8 raw[GUID::kSize]{};
    if (!guid.IsNull())
        guid.WriteBytes(raw);
    return PageStreaming::DeriveVirtualMaterialBundleId(
        guid.IsNull() ? std::span<const uint8>{} : std::span<const uint8>{raw},
        bundleKey);
}

std::filesystem::path ResolveMaterialTextureSlotPath(const MaterialDocument& doc, const char* slotName,
                                                     const std::filesystem::path& assetRoot,
                                                     const AssetRegistry& registry)
{
    namespace fs = std::filesystem;
    if (const auto texIt = doc.textures.find(slotName);
        texIt != doc.textures.end() && !texIt->second.empty())
    {
        const GUID texGuid(texIt->second);
        if (!texGuid.IsNull())
        {
            AssetMetadata meta{};
            if (registry.TryGetAssetMetadata(texGuid, meta) && !meta.Path.empty())
            {
                const fs::path resolved = registry.ResolveRelativeAssetPath(meta.Path);
                if (!resolved.empty() && fs::exists(resolved))
                    return resolved;
                if (!assetRoot.empty() && fs::exists(assetRoot / meta.Path))
                    return assetRoot / meta.Path;
            }
        }
        const fs::path rawPath(texIt->second);
        if (rawPath.is_absolute() && fs::exists(rawPath))
            return rawPath;
        if (!assetRoot.empty() && fs::exists(assetRoot / rawPath))
            return assetRoot / rawPath;
    }

    if (const auto pathIt = doc.texturePaths.find(slotName);
        pathIt != doc.texturePaths.end() && !pathIt->second.empty())
    {
        const fs::path rel(pathIt->second);
        if (rel.is_absolute() && fs::exists(rel))
            return rel;
        if (!assetRoot.empty() && fs::exists(assetRoot / rel))
            return assetRoot / rel;
        const fs::path resolved = registry.ResolveRelativeAssetPath(rel);
        if (!resolved.empty() && fs::exists(resolved))
            return resolved;
    }

    return {};
}

std::filesystem::path ResolveVmatOutputPath(const std::filesystem::path& assetRoot,
                                            const std::string& bundleRelPath)
{
    namespace fs = std::filesystem;
    const fs::path raw(bundleRelPath);
    if (raw.is_absolute() || assetRoot.empty())
        return raw;
    const fs::path normalized = raw.lexically_normal();
    const std::string gen = normalized.generic_string();
    if (gen.rfind("Assets/", 0u) == 0u)
        return assetRoot / gen.substr(7u);
    return assetRoot / normalized;
}

std::string DeriveDefaultVmatRelativePath(const MaterialAsset* mat, const std::filesystem::path& assetRoot)
{
    namespace fs = std::filesystem;
    if (mat && !mat->GetPath().empty())
    {
        fs::path matPath = mat->GetPath();
        std::error_code ec;
        if (!assetRoot.empty())
        {
            fs::path rel = fs::relative(matPath, assetRoot, ec);
            if (!ec && !rel.empty() && rel.generic_string().rfind("..", 0u) != 0u)
                return rel.replace_extension(".vmat").generic_string();
        }
        return "VirtualMaterials/" + matPath.stem().string() + ".vmat";
    }
    return "VirtualMaterials/material.vmat";
}

} // namespace

void AddMaterialVirtualMaterialSection(UIElement* parent, MaterialAsset* mat, const MaterialDocument& doc,
                                       const SaveMaterialDocumentFn& saveDoc)
{
    if (!parent || !mat)
        return;

    const bool expanded =
        !doc.virtualMaterialBundle.empty() || !doc.proceduralMaterialGraph.empty();
    std::unique_ptr<Foldout> section = MakeMaterialSection("Virtual Material", expanded);
    UIElement* content = section->GetContentContainer();

    constexpr const char* kBundleTooltip =
        "Asset-relative path to a cooked virtual material bundle (.vmat) for GPU page streaming.";
    TextField* bundleField = InspectorUI::AddTextRow(content, "Bundle (.vmat)", doc.virtualMaterialBundle, kBundleTooltip);
    if (bundleField)
    {
        bundleField->SetOnValueChanged([doc, saveDoc](const std::string& value)
        {
            if (value == doc.virtualMaterialBundle)
                return;
            MaterialDocument updated = doc;
            updated.virtualMaterialBundle = value;
            if (value.empty())
                updated.virtualMaterialBundleId = 0u;
            if (saveDoc)
                saveDoc(updated, "Edit Virtual Material Bundle", "Bundle (.vmat)");
        });
    }

    constexpr const char* kProcGraphTooltip =
        "Optional asset-relative .matgraph.json procedural material graph cooked directly to .vmat.";
    if (TextField* procField = InspectorUI::AddTextRow(
            content, "Procedural Graph", doc.proceduralMaterialGraph, kProcGraphTooltip))
    {
        procField->SetOnValueChanged([doc, saveDoc](const std::string& value)
        {
            if (value == doc.proceduralMaterialGraph)
                return;
            MaterialDocument updated = doc;
            updated.proceduralMaterialGraph = value;
            if (saveDoc)
                saveDoc(updated, "Edit Procedural Material Graph", "Procedural Graph");
        });
    }

    struct ProceduralBakeUiState
    {
        ProceduralMaterial::ProceduralMaterialPreset Preset =
            ProceduralMaterial::ProceduralMaterialPreset::BrickWall;
        uint32_t Resolution = 1024u;
    };
    auto bakeUi = std::make_shared<ProceduralBakeUiState>();

    std::vector<Dropdown::Option> presetOptions;
    for (const auto& info : ProceduralMaterial::ListProceduralMaterialPresets())
        presetOptions.push_back({std::string(info.Key), std::string(info.DisplayName)});
    if (Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
            content, "Procedural Preset", presetOptions, 0,
            "Starter PBR procedural graph generated if no Procedural Graph file is assigned."))
    {
        presetDropdown->SetOnValueChanged([bakeUi](const std::string& value)
        {
            ProceduralMaterial::ProceduralMaterialPreset parsed{};
            if (ProceduralMaterial::TryParseProceduralMaterialPreset(value, parsed))
                bakeUi->Preset = parsed;
        });
    }

    std::vector<Dropdown::Option> resOptions{
        {"512", "512 x 512"},
        {"1024", "1024 x 1024"},
        {"2048", "2048 x 2048"},
    };
    if (Dropdown* resDropdown = InspectorUI::AddDropdownRow(
            content, "Bake Resolution", resOptions, 1,
            "Output texture resolution when baking a procedural graph directly into .vmat."))
    {
        resDropdown->SetOnValueChanged([bakeUi](const std::string& value)
        {
            if (value == "512")
                bakeUi->Resolution = 512u;
            else if (value == "2048")
                bakeUi->Resolution = 2048u;
            else
                bakeUi->Resolution = 1024u;
        });
    }

    constexpr const char* kWrapTooltip =
        "Gutter and UV sampling mode for cooked .vmat pages. Clamp is for unique UV atlases; "
        "Repeat seamlessly wraps modulo [0, 1] across tile borders.";
    std::vector<Dropdown::Option> wrapOptions{
        {MaterialVirtualWrapModeToString(MaterialVirtualWrapMode::Clamp), "Clamp (Atlas UV)"},
        {MaterialVirtualWrapModeToString(MaterialVirtualWrapMode::Repeat), "Repeat (Seamless Tile)"},
    };
    if (Dropdown* wrapDropdown = InspectorUI::AddDropdownRow(
            content, "Wrap Mode", wrapOptions, static_cast<int>(doc.virtualMaterialWrapMode), kWrapTooltip))
    {
        wrapDropdown->SetOnValueChanged([doc, saveDoc](const std::string& value)
        {
            const MaterialVirtualWrapMode chosen = MaterialVirtualWrapModeFromString(value);
            if (chosen == doc.virtualMaterialWrapMode)
                return;
            MaterialDocument updated = doc;
            updated.virtualMaterialWrapMode = chosen;
            if (saveDoc)
                saveDoc(updated, "Edit Virtual Material Wrap Mode", "Wrap Mode");
        });
    }

    uint32_t effectiveBundleId = doc.virtualMaterialBundleId;
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
    {
        if (const Engine::Renderer::Material* runtime = rs->Materials().Registry().Find(mat->GetGUID()))
        {
            if (runtime->GetVirtualMaterialBundleId() != 0u)
                effectiveBundleId = runtime->GetVirtualMaterialBundleId();
        }
    }

    const std::string idReadout = effectiveBundleId != 0u
                                      ? std::format("0x{:08X} ({})", effectiveBundleId, effectiveBundleId)
                                      : std::string("Unassigned");
    InspectorUI::AddReadoutRow(content, "Bundle Id",
                               "Runtime virtual material directory bundle identifier.",
                               idReadout, nullptr);

    std::string residencyText = "Live Residency: inactive";
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
    {
        if (const auto* vm = rs->GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>())
        {
            const auto report = vm->ReportDiagnostics();
            uint32_t activeViews = 0u;
            uint32_t residentPages = 0u;
            uint64_t uploads = 0u;
            for (const auto& view : report.Views)
            {
                if (effectiveBundleId != 0u &&
                    std::find(view.ResidentBundleIds.begin(), view.ResidentBundleIds.end(),
                              effectiveBundleId) != view.ResidentBundleIds.end())
                {
                    ++activeViews;
                    residentPages += view.ResidentFinePages;
                    uploads += view.TotalPagesUploaded;
                }
            }
            if (activeViews > 0u)
            {
                residencyText = std::format("Live Residency: {} view(s), {} fine pages, {} uploads",
                                            activeViews, residentPages, uploads);
            }
            else if (!doc.virtualMaterialBundle.empty())
            {
                residencyText = "Live Residency: awaiting view demand";
            }
        }
    }
    Label* statusLine = AddMaterialLine(content, residencyText);

    if (Button* cookBtn = InspectorUI::AddActionButton(
            content, "material-vmat-action-row", "Cook .vmat Bundle",
            [mat, doc, saveDoc, statusLine]()
            {
                namespace fs = std::filesystem;
                AssetRegistry& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
                fs::path assetRoot = EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
                if (assetRoot.empty())
                    assetRoot = registry.GetAssetRoot();

                fs::path albedo = ResolveMaterialTextureSlotPath(doc, "albedoMap", assetRoot, registry);
                if (albedo.empty())
                    albedo = ResolveMaterialTextureSlotPath(doc, "baseColorMap", assetRoot, registry);
                if (albedo.empty())
                {
                    if (statusLine)
                        statusLine->SetText("Cook skipped: assign an Albedo texture slot first.");
                    Logger::Log::Warning("MaterialInspector: cannot cook .vmat without an Albedo texture");
                    return;
                }

                fs::path normal = ResolveMaterialTextureSlotPath(doc, "normalMap", assetRoot, registry);
                fs::path orm = ResolveMaterialTextureSlotPath(doc, "metallicRoughnessMap", assetRoot, registry);
                if (orm.empty())
                    orm = ResolveMaterialTextureSlotPath(doc, "roughnessMap", assetRoot, registry);
                if (orm.empty())
                    orm = ResolveMaterialTextureSlotPath(doc, "aoMap", assetRoot, registry);
                if (orm.empty())
                    orm = ResolveMaterialTextureSlotPath(doc, "metallicMap", assetRoot, registry);

                const std::string bundleRel = !doc.virtualMaterialBundle.empty()
                                                  ? doc.virtualMaterialBundle
                                                  : DeriveDefaultVmatRelativePath(mat, assetRoot);
                const fs::path outVmat = ResolveVmatOutputPath(assetRoot, bundleRel);
                const uint32_t bundleId = doc.virtualMaterialBundleId != 0u
                                              ? doc.virtualMaterialBundleId
                                              : NonZeroVirtualMaterialBundleId(mat->GetGUID(), bundleRel);

                const Rendering::VirtualMaterialProjectSettings vmSettings =
                    LoadProjectVirtualMaterialSettings(EngineCore::GetInstance().GetWorkspaceRoot());

                Engine::Renderer::VirtualMaterialFileCookRequest req{};
                req.BundleId = bundleId;
                req.AlbedoPath = albedo;
                req.NormalPath = normal;
                req.OrmPath = orm;
                req.OutputVmatPath = outVmat;
                req.Encoding = vmSettings.Encoding;
                req.WrapMode = doc.virtualMaterialWrapMode == MaterialVirtualWrapMode::Repeat
                                   ? PageStreaming::VirtualMaterialWrapMode::Repeat
                                   : PageStreaming::VirtualMaterialWrapMode::Clamp;
                req.FallbackToRgba8 = true;
                req.JobPool = EngineCore::GetInstance().FindJobSystem();
                req.Parallel = true;

                std::string cookErr;
                if (!Engine::Renderer::CookVirtualMaterialBundleFromFiles(req, cookErr))
                {
                    if (statusLine)
                        statusLine->SetText("Cook failed: " + cookErr);
                    Logger::Log::Error("MaterialInspector: failed cooking '{}': {}", outVmat.string(), cookErr);
                    return;
                }

                if (auto* rs = EngineCore::GetInstance().GetRenderServices())
                {
                    if (auto* vm = rs->GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>())
                        vm->ReloadBundleFromFile(outVmat);
                }

                MaterialDocument updated = doc;
                updated.virtualMaterialBundle = bundleRel;
                updated.virtualMaterialBundleId = bundleId;
                if (saveDoc)
                    saveDoc(updated, "Cook Virtual Material Bundle", "Cook .vmat Bundle");
            }))
    {
        cookBtn->AddClass("inspector-button");
    }

    if (Button* procBakeBtn = InspectorUI::AddActionButton(
            content, "material-vmat-proc-action-row", "Bake Procedural -> .vmat",
            [mat, doc, saveDoc, statusLine, bakeUi]()
            {
                namespace fs = std::filesystem;
                AssetRegistry& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
                fs::path assetRoot = EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
                if (assetRoot.empty())
                    assetRoot = registry.GetAssetRoot();

                const std::string stem = (mat && !mat->GetPath().empty())
                                             ? mat->GetPath().stem().string()
                                             : std::string("procedural");

                std::string graphRel = doc.proceduralMaterialGraph;
                fs::path graphAbs;
                if (!graphRel.empty())
                    graphAbs = ResolveVmatOutputPath(assetRoot, graphRel);

                std::error_code ec;
                if (graphAbs.empty() || !fs::exists(graphAbs, ec) || ec)
                {
                    graphRel = "Materials/Procedural/" + stem + ".matgraph.json";
                    graphAbs = ResolveVmatOutputPath(assetRoot, graphRel);
                    if (graphAbs.has_parent_path())
                        fs::create_directories(graphAbs.parent_path(), ec);
                    const ProceduralMaterial::MaterialGraphDocument presetDoc =
                        ProceduralMaterial::BuildProceduralMaterialPreset(bakeUi->Preset,
                                                                          bakeUi->Resolution, 1u);
                    const std::string jsonText =
                        ProceduralMaterial::SerializeMaterialGraphJson(presetDoc);
                    std::ofstream out(graphAbs, std::ios::binary | std::ios::trunc);
                    if (!out.is_open())
                    {
                        if (statusLine)
                            statusLine->SetText("Procedural bake failed: could not write graph");
                        return;
                    }
                    out.write(jsonText.data(), static_cast<std::streamsize>(jsonText.size()));
                    if (!out.good())
                    {
                        if (statusLine)
                            statusLine->SetText("Procedural bake failed: error writing graph");
                        return;
                    }
                }

                const std::string bundleRel = !doc.virtualMaterialBundle.empty()
                                                  ? doc.virtualMaterialBundle
                                                  : DeriveDefaultVmatRelativePath(mat, assetRoot);
                const fs::path outVmat = ResolveVmatOutputPath(assetRoot, bundleRel);
                const uint32_t bundleId = doc.virtualMaterialBundleId != 0u
                                              ? doc.virtualMaterialBundleId
                                              : NonZeroVirtualMaterialBundleId(mat->GetGUID(), bundleRel);

                const bool hadExistingBundle = !doc.virtualMaterialBundle.empty();
                const MaterialVirtualWrapMode effectiveWrap =
                    hadExistingBundle ? doc.virtualMaterialWrapMode : MaterialVirtualWrapMode::Repeat;

                const Rendering::VirtualMaterialProjectSettings vmSettings =
                    LoadProjectVirtualMaterialSettings(EngineCore::GetInstance().GetWorkspaceRoot());

                Engine::Renderer::VirtualMaterialProceduralCookRequest req{};
                req.BundleId = bundleId;
                req.GraphJsonPath = graphAbs;
                req.OutputVmatPath = outVmat;
                req.SizeOverride = bakeUi->Resolution;
                req.Encoding = vmSettings.Encoding;
                req.WrapMode = effectiveWrap == MaterialVirtualWrapMode::Repeat
                                   ? PageStreaming::VirtualMaterialWrapMode::Repeat
                                   : PageStreaming::VirtualMaterialWrapMode::Clamp;
                req.FallbackToRgba8 = true;
                req.JobPool = EngineCore::GetInstance().FindJobSystem();
                req.Parallel = true;

                std::string cookErr;
                if (!Engine::Renderer::CookVirtualMaterialBundleFromProceduralGraphFile(req,
                                                                                         cookErr))
                {
                    if (statusLine)
                        statusLine->SetText("Procedural bake failed: " + cookErr);
                    Logger::Log::Error("MaterialInspector: failed procedural bake '{}': {}",
                                       outVmat.string(), cookErr);
                    return;
                }

                if (statusLine)
                {
                    statusLine->SetText(
                        std::format("Baked {} ({}px) -> {}", graphRel, bakeUi->Resolution, bundleRel));
                }

                if (auto* rs = EngineCore::GetInstance().GetRenderServices())
                {
                    if (auto* vm = rs->GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>())
                        vm->ReloadBundleFromFile(outVmat);
                }

                MaterialDocument updated = doc;
                updated.proceduralMaterialGraph = graphRel;
                updated.virtualMaterialBundle = bundleRel;
                updated.virtualMaterialBundleId = bundleId;
                updated.virtualMaterialWrapMode = effectiveWrap;
                if (saveDoc)
                {
                    saveDoc(updated, "Bake Procedural Material to .vmat",
                            "Bake Procedural -> .vmat");
                }
            }))
    {
        procBakeBtn->AddClass("inspector-button");
    }

    if (Button* cookAllBtn = InspectorUI::AddActionButton(
            content, "material-vmat-batch-row", "Cook All .vmat Bundles",
            [statusLine]()
            {
                const std::filesystem::path wsRoot = EngineCore::GetInstance().GetWorkspaceRoot();
                const AssetRegistry& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
                Engine::Renderer::RenderServices* rs = EngineCore::GetInstance().GetRenderServices();
                const Engine::Renderer::VirtualMaterialBatchCookStats batch =
                    Engine::Renderer::CookProjectVirtualMaterialBundles(wsRoot, registry, rs, false);
                if (statusLine)
                {
                    statusLine->SetText(std::format(
                        "Batch: {} scanned, {} cooked, {} reused, {} failed",
                        batch.MaterialsScanned, batch.BundlesCooked, batch.BundlesReused,
                        batch.BundlesFailed));
                }
            }))
    {
        cookAllBtn->AddClass("inspector-button");
    }

    InspectorUI::AddControl(parent, std::move(section));
}

} // namespace GameEngine::Editor
