#include "GodotMaterialConverter.h"

#include "Components/Rendering/LightPhotometry.h"
#include "GodotProjectParser.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Types/Color.h"
#include "Types/Fnv1a.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <vector>

namespace GameEngine::GodotImport
{
namespace
{

using nlohmann::json;

std::string SanitizeFileStem(std::string_view raw, std::string_view fallback)
{
    std::string out;
    out.reserve(raw.size());
    for (const char ch : raw)
    {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) || ch == '_' || ch == '-')
            out.push_back(ch);
        else
            out.push_back('_');
    }
    while (!out.empty() && out.front() == '_')
        out.erase(out.begin());
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    if (out.empty())
        out.assign(fallback);
    return out;
}

std::string MakeGenericRelativePath(const std::string& baseRel, std::string_view subDir, std::string_view fileName)
{
    std::string out = baseRel;
    while (!out.empty() && out.back() == '/')
        out.pop_back();
    if (!out.empty())
        out.push_back('/');
    out.append(subDir);
    out.push_back('/');
    out.append(fileName);
    return out;
}

const GodotExtResource* FindExtResource(const std::vector<GodotExtResource>& list, std::string_view id)
{
    for (const GodotExtResource& ext : list)
    {
        if (ext.Id == id)
            return &ext;
    }
    return nullptr;
}

std::filesystem::path ResolveTextureFromProperty(const GodotPropertyMap& props,
                                                 std::string_view key,
                                                 const std::vector<GodotExtResource>& extResources,
                                                 const GodotProjectInfo* project)
{
    if (!project)
        return {};
    const GodotValue* val = props.Find(std::string(key));
    if (!val)
        return {};
    const GodotExtResourceRef* ref = val->TryExtRef();
    if (!ref)
        return {};
    const GodotExtResource* ext = FindExtResource(extResources, ref->Id);
    if (!ext)
        return {};
    return ResolveGodotResourcePath(*project, ext->Path);
}

bool ReadBinaryFile(const std::filesystem::path& path, std::vector<uint8_t>& outBytes)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
        return false;
    const std::streamsize size = file.tellg();
    if (size <= 0)
        return false;
    outBytes.resize(static_cast<size_t>(size));
    file.seekg(0, std::ios::beg);
    return file.read(reinterpret_cast<char*>(outBytes.data()), size).good();
}

uint8_t SampleChannelBilinear(const Image::Image8& img, uint32_t channel, float u, float v)
{
    if (img.Width == 0 || img.Height == 0 || img.Channels == 0)
        return 255u;
    const uint32_t safeCh = std::min(channel, img.Channels - 1u);
    const float fx = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(img.Width - 1u);
    const float fy = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(img.Height - 1u);
    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t y0 = static_cast<uint32_t>(fy);
    const uint32_t x1 = std::min(x0 + 1u, img.Width - 1u);
    const uint32_t y1 = std::min(y0 + 1u, img.Height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    auto at = [&](uint32_t x, uint32_t y) -> float {
        const size_t idx = (static_cast<size_t>(y) * img.Width + x) * img.Channels + safeCh;
        return static_cast<float>(img.Pixels[idx]);
    };
    const float top = at(x0, y0) * (1.0f - tx) + at(x1, y0) * tx;
    const float bot = at(x0, y1) * (1.0f - tx) + at(x1, y1) * tx;
    const float val = top * (1.0f - ty) + bot * ty;
    return static_cast<uint8_t>(std::clamp(val + 0.5f, 0.0f, 255.0f));
}

uint32_t GodotTextureChannelIndex(const GodotPropertyMap& props, std::string_view key)
{
    const GodotValue* val = props.Find(std::string(key));
    if (!val)
        return 0u;
    // Godot TextureChannel enum: 0=R, 1=G, 2=B, 3=A, 4=Grayscale (fallback R).
    const int64_t ch = val->AsInt(0);
    if (ch >= 0 && ch <= 3)
        return static_cast<uint32_t>(ch);
    return 0u;
}

std::string PackMetallicRoughnessPng(const std::filesystem::path& roughnessPath,
                                     uint32_t roughnessChannel,
                                     const std::filesystem::path& metallicPath,
                                     uint32_t metallicChannel,
                                     float roughnessScalar,
                                     float metallicScalar,
                                     std::string_view nameHint,
                                     GodotMaterialEmitContext& ctx)
{
    const std::string cacheKey = PathToUtf8(roughnessPath) + "|" + std::to_string(roughnessChannel) + "|" +
                                 PathToUtf8(metallicPath) + "|" + std::to_string(metallicChannel) + "|" +
                                 std::to_string(roughnessScalar) + "|" + std::to_string(metallicScalar);
    if (const std::string* cached = ctx.PackedMrTextures.Find(cacheKey))
        return *cached;

    Image::Image8 roughImg;
    Image::Image8 metalImg;
    bool hasRough = false;
    bool hasMetal = false;

    std::vector<uint8_t> bytes;
    if (!roughnessPath.empty() && ReadBinaryFile(roughnessPath, bytes))
    {
        roughImg = Image::Decode8(bytes, PathToUtf8(roughnessPath), Image::DecodeChannels::Rgba);
        hasRough = roughImg.Valid;
    }
    bytes.clear();
    if (!metallicPath.empty() && ReadBinaryFile(metallicPath, bytes))
    {
        metalImg = Image::Decode8(bytes, PathToUtf8(metallicPath), Image::DecodeChannels::Rgba);
        hasMetal = metalImg.Valid;
    }

    if (!hasRough && !hasMetal)
        return {};

    const uint32_t width = std::max(hasRough ? roughImg.Width : 0u, hasMetal ? metalImg.Width : 0u);
    const uint32_t height = std::max(hasRough ? roughImg.Height : 0u, hasMetal ? metalImg.Height : 0u);
    if (width == 0 || height == 0)
        return {};

    const uint8_t defaultRough = static_cast<uint8_t>(std::clamp(roughnessScalar * 255.0f + 0.5f, 0.0f, 255.0f));
    const uint8_t defaultMetal = static_cast<uint8_t>(std::clamp(metallicScalar * 255.0f + 0.5f, 0.0f, 255.0f));

    std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4u, 255u);
    for (uint32_t y = 0; y < height; ++y)
    {
        const float v = height > 1u ? static_cast<float>(y) / static_cast<float>(height - 1u) : 0.0f;
        for (uint32_t x = 0; x < width; ++x)
        {
            const float u = width > 1u ? static_cast<float>(x) / static_cast<float>(width - 1u) : 0.0f;
            const size_t dst = (static_cast<size_t>(y) * width + x) * 4u;
            const uint8_t g = hasRough ? SampleChannelBilinear(roughImg, roughnessChannel, u, v) : defaultRough;
            const uint8_t b = hasMetal ? SampleChannelBilinear(metalImg, metallicChannel, u, v) : defaultMetal;
            rgba[dst + 0] = 255u; // R (unused by metallicRoughnessMap)
            rgba[dst + 1] = g;    // G = roughness
            rgba[dst + 2] = b;    // B = metallic
            rgba[dst + 3] = 255u;
        }
    }

    const uint64_t hash = Hashing::Fnv1a64(cacheKey);
    const std::string fileName = SanitizeFileStem(nameHint, "material") + "_" +
                                 std::to_string(hash & 0xFFFFu) + "_mr.png";
    const std::string relPath = MakeGenericRelativePath(ctx.RelativeDestination, "Textures", fileName);
    const std::filesystem::path dstPath = ctx.StageAssetsRoot / PathFromUtf8(relPath);

    std::error_code ec;
    std::filesystem::create_directories(dstPath.parent_path(), ec);
    if (!Image::WritePngFile(dstPath, rgba, width, height))
    {
        if (ctx.Report)
            ctx.Report->Warnings.push_back("Failed to write packed metallic-roughness texture: " + relPath);
        return {};
    }

    ctx.PackedMrTextures.InsertOrAssign(cacheKey, relPath);
    if (ctx.Report)
    {
        ctx.Report->EmittedFiles.push_back(dstPath);
        ++ctx.Report->TexturesEmitted;
    }
    return relPath;
}

void BindTextureSlot(json& texturesJson,
                     std::string_view slotName,
                     const std::string& relPath,
                     bool hasUvTransform,
                     float scaleX,
                     float scaleY,
                     float offsetX,
                     float offsetY)
{
    if (relPath.empty())
        return;
    json slot = json::object();
    slot["path"] = relPath;
    if (hasUvTransform)
    {
        slot["tiling"] = json::array({scaleX, scaleY});
        slot["offset"] = json::array({offsetX, offsetY});
    }
    texturesJson[std::string(slotName)] = std::move(slot);
}

bool WriteTextFileAtomic(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

} // namespace

std::string StageGodotTexture(const std::filesystem::path& sourcePath, GodotMaterialEmitContext& ctx)
{
    if (sourcePath.empty())
        return {};
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec))
    {
        if (ctx.Report)
            ctx.Report->Warnings.push_back("Missing Godot texture: " + PathToUtf8(sourcePath));
        return {};
    }

    const std::string key = PathToUtf8(sourcePath.lexically_normal());
    if (const std::string* existing = ctx.CopiedTextures.Find(key))
        return *existing;

    const std::string stem = SanitizeFileStem(sourcePath.stem().string(), "texture");
    const std::string ext = ToLowerAscii(sourcePath.extension().string());
    const uint64_t hash = Hashing::Fnv1a64(key);
    const std::string fileName = stem + "_" + std::to_string(hash & 0xFFFFu) + ext;
    const std::string relPath = MakeGenericRelativePath(ctx.RelativeDestination, "Textures", fileName);
    const std::filesystem::path dstPath = ctx.StageAssetsRoot / PathFromUtf8(relPath);

    std::filesystem::create_directories(dstPath.parent_path(), ec);
    std::filesystem::copy_file(sourcePath, dstPath, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        if (ctx.Report)
            ctx.Report->Warnings.push_back("Failed to copy texture '" + key + "': " + ec.message());
        return {};
    }

    ctx.CopiedTextures.InsertOrAssign(key, relPath);
    if (ctx.Report)
    {
        ctx.Report->EmittedFiles.push_back(dstPath);
        ++ctx.Report->TexturesEmitted;
    }
    return relPath;
}

std::string EmitGodotMaterial(std::string_view typeName,
                              const GodotPropertyMap& props,
                              const std::vector<GodotExtResource>& extResources,
                              const std::vector<GodotSubResource>& /*subResources*/,
                              std::string_view nameHint,
                              GodotMaterialEmitContext& ctx)
{
    const bool isOrm = (typeName == "ORMMaterial3D");
    const bool isStandard = (typeName == "StandardMaterial3D" || typeName.empty());
    if (!isOrm && !isStandard)
    {
        if (ctx.Report)
            ctx.Report->Warnings.push_back("Unsupported Godot material type '" + std::string(typeName) +
                                           "' on '" + std::string(nameHint) + "'; skipped.");
        return {};
    }

    std::string matName = std::string(nameHint);
    if (const GodotValue* rn = props.Find("resource_name"))
    {
        if (const std::string* s = rn->TryString(); s && !s->empty())
            matName = *s;
    }
    if (matName.empty())
        matName = "GodotMaterial";

    // Build deterministic cache key from name hint + properties count/hash.
    std::string keySource = std::string(typeName) + "|" + std::string(nameHint) + "|" + matName + "|";
    props.ForEach([&](const std::string& k, const GodotValue& v) {
        keySource += k + ":" + std::to_string(static_cast<int>(v.Type)) + ";";
        if (const auto* s = v.TryString()) keySource += *s;
        else if (const auto* er = v.TryExtRef()) keySource += er->Id;
        else if (const auto* c = v.TryColor()) keySource += std::to_string(c->r) + "," + std::to_string(c->g) + "," + std::to_string(c->b) + "," + std::to_string(c->a);
        else if (const auto* v3 = v.TryVec3()) keySource += std::to_string(v3->x) + "," + std::to_string(v3->y) + "," + std::to_string(v3->z);
        else if (v.Type == GodotValue::Kind::Float64 || v.Type == GodotValue::Kind::Int64) keySource += std::to_string(v.AsDouble());
        else if (v.Type == GodotValue::Kind::Bool) keySource += v.AsBool() ? "1" : "0";
    });
    if (const std::string* cached = ctx.EmittedMaterials.Find(keySource))
        return *cached;

    const bool unshaded = props.Find("shading_mode") && props.Find("shading_mode")->AsInt(1) == 0;
    const int64_t transparency = props.Find("transparency") ? props.Find("transparency")->AsInt(0) : 0;
    const int64_t cullMode = props.Find("cull_mode") ? props.Find("cull_mode")->AsInt(0) : 0;

    std::string alphaMode = "Opaque";
    if (transparency == 1 || transparency == 4)
        alphaMode = "Blend";
    else if (transparency == 2 || transparency == 3)
        alphaMode = "Mask";

    ColorLinear baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    if (const GodotValue* albedoVal = props.Find("albedo_color"))
    {
        if (const ColorSRGB* c = albedoVal->TryColor())
            baseColor = c->ToLinear();
    }

    const float metallic = props.Find("metallic") ? props.Find("metallic")->AsFloat(0.0f) : (isOrm ? 1.0f : 0.0f);
    const float roughness = props.Find("roughness") ? props.Find("roughness")->AsFloat(1.0f) : 1.0f;

    float uvScaleX = 1.0f, uvScaleY = 1.0f, uvOffsetX = 0.0f, uvOffsetY = 0.0f;
    if (const GodotValue* sVal = props.Find("uv1_scale"))
    {
        if (const Mathematics::Vector3* s = sVal->TryVec3())
        {
            uvScaleX = s->x;
            uvScaleY = s->y;
        }
    }
    if (const GodotValue* oVal = props.Find("uv1_offset"))
    {
        if (const Mathematics::Vector3* o = oVal->TryVec3())
        {
            uvOffsetX = o->x;
            uvOffsetY = o->y;
        }
    }
    const bool hasUvTransform = (uvScaleX != 1.0f || uvScaleY != 1.0f || uvOffsetX != 0.0f || uvOffsetY != 0.0f);

    json doc = json::object();
    doc["schemaVersion"] = 3;
    doc["materialName"] = matName;
    doc["lightingModel"] = unshaded ? "Unlit" : "StandardPBR";
    doc["surfaceShader"] = unshaded ? "Surfaces/unlit_solid.glsl" : "Surfaces/standard_pbr.glsl";
    doc["alphaMode"] = alphaMode;
    doc["doubleSided"] = (cullMode == 2);

    json propsJson = json::object();
    propsJson["baseColor"] = json::array({baseColor.r, baseColor.g, baseColor.b, baseColor.a});
    if (alphaMode == "Mask")
    {
        const float cutoff = props.Find("alpha_scissor_threshold")
                                 ? props.Find("alpha_scissor_threshold")->AsFloat(0.5f)
                                 : 0.5f;
        propsJson["alphaCutoff"] = std::clamp(cutoff, 0.0f, 1.0f);
    }
    if (!unshaded)
    {
        propsJson["metallic"] = std::clamp(metallic, 0.0f, 1.0f);
        propsJson["roughness"] = std::clamp(roughness, 0.0f, 1.0f);
    }

    const bool emissionEnabled = props.Find("emission_enabled") && props.Find("emission_enabled")->AsBool(false);
    if (!unshaded && emissionEnabled)
    {
        ColorLinear emissionColor{0.0f, 0.0f, 0.0f, 1.0f};
        if (const GodotValue* eVal = props.Find("emission"))
        {
            if (const ColorSRGB* ec = eVal->TryColor())
                emissionColor = ec->ToLinear();
        }
        const float energy = props.Find("emission_energy_multiplier")
                                 ? props.Find("emission_energy_multiplier")->AsFloat(1.0f)
                                 : 1.0f;
        propsJson["emissive"] = json::array({emissionColor.r, emissionColor.g, emissionColor.b});
        propsJson["emissionLuminance"] = std::max(0.0f, energy) * Components::kReferenceWhiteNits;
    }

    doc["properties"] = std::move(propsJson);

    json texturesJson = json::object();
    const std::filesystem::path albedoSrc = ResolveTextureFromProperty(props, "albedo_texture", extResources, ctx.Project);
    if (!albedoSrc.empty())
    {
        BindTextureSlot(texturesJson, "albedoMap", StageGodotTexture(albedoSrc, ctx),
                        hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
    }

    if (!unshaded)
    {
        const bool normalEnabled = props.Find("normal_enabled") && props.Find("normal_enabled")->AsBool(false);
        if (normalEnabled)
        {
            const std::filesystem::path normalSrc =
                ResolveTextureFromProperty(props, "normal_texture", extResources, ctx.Project);
            if (!normalSrc.empty())
            {
                BindTextureSlot(texturesJson, "normalMap", StageGodotTexture(normalSrc, ctx),
                                hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
            }
        }

        if (emissionEnabled)
        {
            const std::filesystem::path emissiveSrc =
                ResolveTextureFromProperty(props, "emission_texture", extResources, ctx.Project);
            if (!emissiveSrc.empty())
            {
                BindTextureSlot(texturesJson, "emissiveMap", StageGodotTexture(emissiveSrc, ctx),
                                hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
            }
        }

        if (isOrm)
        {
            const std::filesystem::path ormSrc =
                ResolveTextureFromProperty(props, "orm_texture", extResources, ctx.Project);
            if (!ormSrc.empty())
            {
                const std::string ormRel = StageGodotTexture(ormSrc, ctx);
                // ORMMaterial3D packs R=AO, G=Roughness, B=Metallic — identical to Lucia's slots.
                BindTextureSlot(texturesJson, "metallicRoughnessMap", ormRel,
                                hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
                BindTextureSlot(texturesJson, "aoMap", ormRel,
                                hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
            }
        }
        else
        {
            const bool aoEnabled = props.Find("ao_enabled") && props.Find("ao_enabled")->AsBool(false);
            if (aoEnabled)
            {
                const std::filesystem::path aoSrc =
                    ResolveTextureFromProperty(props, "ao_texture", extResources, ctx.Project);
                if (!aoSrc.empty())
                {
                    BindTextureSlot(texturesJson, "aoMap", StageGodotTexture(aoSrc, ctx),
                                    hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
                }
            }

            const std::filesystem::path roughSrc =
                ResolveTextureFromProperty(props, "roughness_texture", extResources, ctx.Project);
            const std::filesystem::path metalSrc =
                ResolveTextureFromProperty(props, "metallic_texture", extResources, ctx.Project);
            if (!roughSrc.empty() || !metalSrc.empty())
            {
                const uint32_t roughCh = GodotTextureChannelIndex(props, "roughness_texture_channel");
                const uint32_t metalCh = GodotTextureChannelIndex(props, "metallic_texture_channel");
                const std::string mrRel = PackMetallicRoughnessPng(
                    roughSrc, roughCh, metalSrc, metalCh, roughness, metallic, matName, ctx);
                if (!mrRel.empty())
                {
                    BindTextureSlot(texturesJson, "metallicRoughnessMap", mrRel,
                                    hasUvTransform, uvScaleX, uvScaleY, uvOffsetX, uvOffsetY);
                    // PackMetallicRoughnessPng bakes both scalar fallbacks into the packed texture.
                    doc["properties"]["roughness"] = 1.0f;
                    doc["properties"]["metallic"] = 1.0f;
                }
            }
        }
    }

    doc["textures"] = std::move(texturesJson);

    const uint64_t hash = Hashing::Fnv1a64(keySource);
    const std::string fileName = SanitizeFileStem(matName, "material") + "_" +
                                 std::to_string(hash & 0xFFFFu) + ".material";
    const std::string relMatPath = MakeGenericRelativePath(ctx.RelativeDestination, "Materials", fileName);
    const std::filesystem::path dstPath = ctx.StageAssetsRoot / PathFromUtf8(relMatPath);

    if (!WriteTextFileAtomic(dstPath, doc.dump(2) + "\n"))
    {
        if (ctx.Report)
            ctx.Report->Errors.push_back("Failed to write material: " + relMatPath);
        return {};
    }

    ctx.EmittedMaterials.InsertOrAssign(keySource, relMatPath);
    if (ctx.Report)
    {
        ctx.Report->EmittedFiles.push_back(dstPath);
        ++ctx.Report->MaterialsEmitted;
    }
    return relMatPath;
}

} // namespace GameEngine::GodotImport
