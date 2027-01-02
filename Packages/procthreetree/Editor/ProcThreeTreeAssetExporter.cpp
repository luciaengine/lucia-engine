#include "ProcThreeTreeAssetExporter.h"

#include "Assets/MaterialAsset.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Image/Decode.h"
#include "ProcThreeTreeGlbExporter.h"
#include "ProcThreeTreeMatsynth.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeThumbnails.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/Fnv1a.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

/// Writes an uncompressed RGBA8 TGA file (zero external encoder dependency, natively imported by Lucia).
bool WriteTextureTga(const std::filesystem::path& path, const ProcThreeTree::GeneratedTexture& tex)
{
    if (tex.Mips.empty() || tex.Width == 0 || tex.Height == 0)
        return false;
    const auto& mip0 = tex.Mips.front();
    if (mip0.Data.size() < static_cast<size_t>(mip0.Width) * mip0.Height * 4u)
        return false;

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;

    uint8_t header[18]{};
    header[2] = 2; // uncompressed true-color
    header[12] = static_cast<uint8_t>(mip0.Width & 0xFFu);
    header[13] = static_cast<uint8_t>((mip0.Width >> 8) & 0xFFu);
    header[14] = static_cast<uint8_t>(mip0.Height & 0xFFu);
    header[15] = static_cast<uint8_t>((mip0.Height >> 8) & 0xFFu);
    header[16] = 32; // BGRA32
    header[17] = 0x28; // top-left origin, 8-bit alpha
    out.write(reinterpret_cast<const char*>(header), sizeof(header));

    const size_t pixels = static_cast<size_t>(mip0.Width) * mip0.Height;
    std::vector<uint8_t> bgra(pixels * 4u);
    for (size_t i = 0; i < pixels; ++i)
    {
        bgra[i * 4u + 0u] = mip0.Data[i * 4u + 2u];
        bgra[i * 4u + 1u] = mip0.Data[i * 4u + 1u];
        bgra[i * 4u + 2u] = mip0.Data[i * 4u + 0u];
        bgra[i * 4u + 3u] = mip0.Data[i * 4u + 3u];
    }
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return out.good();
}

void WriteTextureSet(const std::filesystem::path& dir, const std::string& prefix,
                     const ProcThreeTree::GeneratedTextureSet& set,
                     std::vector<std::filesystem::path>& written)
{
    if (!set.HasData())
        return;
    const auto a = dir / (prefix + "_albedo.tga");
    const auto n = dir / (prefix + "_normal.tga");
    const auto o = dir / (prefix + "_orm.tga");
    if (WriteTextureTga(a, set.Albedo)) written.push_back(a);
    if (WriteTextureTga(n, set.Normal)) written.push_back(n);
    if (WriteTextureTga(o, set.Orm)) written.push_back(o);
}

std::string MeshToObj(const Mesh& mesh, const std::string& name, const std::string& matName)
{
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(5);
    ss << "o " << name << "\n";
    ss << "usemtl " << matName << "\n";
    // Convert Lucia LH mesh to standard RH OBJ (mirror Z and flip triangle winding).
    for (const auto& v : mesh.Vertices)
        ss << "v " << v.Position[0] << " " << v.Position[1] << " " << -v.Position[2] << "\n";
    for (const auto& v : mesh.Vertices)
        ss << "vt " << v.TexCoords[0] << " " << (1.0f - v.TexCoords[1]) << "\n";
    for (const auto& v : mesh.Vertices)
        ss << "vn " << v.Normal[0] << " " << v.Normal[1] << " " << -v.Normal[2] << "\n";
    for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const uint32_t a = mesh.Indices[i] + 1u;
        const uint32_t b = mesh.Indices[i + 2] + 1u;
        const uint32_t c = mesh.Indices[i + 1] + 1u;
        ss << "f " << a << "/" << a << "/" << a << " "
           << b << "/" << b << "/" << b << " "
           << c << "/" << c << "/" << c << "\n";
    }
    return ss.str();
}

} // namespace

std::string ProcThreeTreeAssetExporter::SlugifyName(const std::string& name)
{
    std::string out;
    out.reserve(name.size());
    for (char c : name)
    {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc))
            out.push_back(static_cast<char>(std::tolower(uc)));
        else if (out.empty() || out.back() != '_')
            out.push_back('_');
    }
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    return out.empty() ? "treegen_asset" : out;
}

ExportOutputSummary ProcThreeTreeAssetExporter::ExportFormat(const std::filesystem::path& projectAssetsDir,
                                                             const std::string& species,
                                                             const std::string& recipeJson,
                                                             const std::string& format)
{
    ExportOutputSummary summary{};
    const std::string slug = SlugifyName(species);
    summary.OutputDirectory = projectAssetsDir / "TreeGen" / slug;

    ProcThreeTree::ExportResult res{};
    std::string error;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().ExportAsset(recipeJson, format, "{}", res, error))
    {
        summary.Message = "Export failed: " + error;
        return summary;
    }

    if (format == "obj" || format == "objmtl")
    {
        const auto objPath = summary.OutputDirectory / (slug + ".obj");
        const auto mtlPath = summary.OutputDirectory / "material.mtl";
        if (WriteTextFile(objPath, res.Text)) summary.WrittenFiles.push_back(objPath);
        if (WriteTextFile(mtlPath, res.Mtl)) summary.WrittenFiles.push_back(mtlPath);
        WriteTextureSet(summary.OutputDirectory, "bark", res.BarkMaps, summary.WrittenFiles);
        WriteTextureSet(summary.OutputDirectory, "leaf", res.LeafMaps, summary.WrittenFiles);
    }
    else
    {
        std::string ext = format;
        if (format == "leaftransforms") ext = "leaves.json";
        else if (format == "glsl") ext = "shader.json";
        const auto path = summary.OutputDirectory / (slug + "." + ext);
        if (WriteTextFile(path, res.Text)) summary.WrittenFiles.push_back(path);
    }

    if (!summary.WrittenFiles.empty())
    {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(summary.WrittenFiles);
        summary.Success = true;
        summary.Message = "Exported " + std::to_string(summary.WrittenFiles.size()) +
                          " file(s) to " + summary.OutputDirectory.string();
    }
    else
    {
        summary.Message = "Failed to write export files to " + summary.OutputDirectory.string();
    }
    return summary;
}

ExportOutputSummary ProcThreeTreeAssetExporter::BakeToProjectAssets(const std::filesystem::path& projectAssetsDir,
                                                                    const std::string& species,
                                                                    const std::string& recipeJson)
{
    ExportOutputSummary summary{};
    const std::string slug = SlugifyName(species);
    summary.OutputDirectory = projectAssetsDir / "TreeGen" / slug;

    ProcThreeTree::GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = true;
    opts.GenerateMaps = true;

    ProcThreeTree::GeneratedAsset asset{};
    std::string error;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GenerateAsset(recipeJson, opts, asset, error))
    {
        summary.Message = "Bake failed: " + error;
        return summary;
    }

    const auto recipePath = summary.OutputDirectory / (slug + ".recipe.json");
    if (WriteTextFile(recipePath, asset.RecipeJson))
        summary.WrittenFiles.push_back(recipePath);

    if (!asset.Wood.Vertices.empty())
    {
        const auto p = summary.OutputDirectory / (slug + "_wood.obj");
        if (WriteTextFile(p, MeshToObj(asset.Wood, "Wood", "bark")))
            summary.WrittenFiles.push_back(p);
    }
    if (!asset.CutWood.Vertices.empty())
    {
        const auto p = summary.OutputDirectory / (slug + "_cutwood.obj");
        if (WriteTextFile(p, MeshToObj(asset.CutWood, "CutWood", "cut")))
            summary.WrittenFiles.push_back(p);
    }
    if (!asset.Foliage.Vertices.empty())
    {
        const auto p = summary.OutputDirectory / (slug + "_foliage.obj");
        if (WriteTextFile(p, MeshToObj(asset.Foliage, "Foliage", "leaf")))
            summary.WrittenFiles.push_back(p);
    }
    WriteTextureSet(summary.OutputDirectory, "bark", asset.BarkMaps, summary.WrittenFiles);
    WriteTextureSet(summary.OutputDirectory, "leaf", asset.LeafMaps, summary.WrittenFiles);
    if (asset.CutMaps.HasData())
        WriteTextureSet(summary.OutputDirectory, "cut", asset.CutMaps, summary.WrittenFiles);

    if (!summary.WrittenFiles.empty())
    {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(summary.WrittenFiles);
        summary.Success = true;
        summary.Message = "Baked " + std::to_string(summary.WrittenFiles.size()) +
                          " asset file(s) to " + summary.OutputDirectory.string();
    }
    else
    {
        summary.Message = "Failed to bake assets.";
    }
    return summary;
}

ExportOutputSummary ProcThreeTreeAssetExporter::BakeGrassTile(const std::filesystem::path& projectAssetsDir,
                                                              const std::string& preset,
                                                              const std::string& configJson)
{
    ExportOutputSummary summary{};
    const std::string slug = "grass_" + SlugifyName(preset);
    summary.OutputDirectory = projectAssetsDir / "TreeGen" / slug;

    ProcThreeTree::GrassTileAsset asset{};
    std::string error;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GenerateGrassTile(configJson, asset, error))
    {
        summary.Message = "Grass tile bake failed: " + error;
        return summary;
    }

    if (!asset.Ground.Vertices.empty())
    {
        const auto p = summary.OutputDirectory / (slug + "_ground.obj");
        if (WriteTextFile(p, MeshToObj(asset.Ground, "Ground", "ground")))
            summary.WrittenFiles.push_back(p);
    }
    if (!asset.Foliage.Vertices.empty())
    {
        const auto p = summary.OutputDirectory / (slug + "_blades.obj");
        if (WriteTextFile(p, MeshToObj(asset.Foliage, "GrassBlades", "grass")))
            summary.WrittenFiles.push_back(p);
    }
    WriteTextureSet(summary.OutputDirectory, "ground", asset.GroundMaps, summary.WrittenFiles);

    if (!summary.WrittenFiles.empty())
    {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(summary.WrittenFiles);
        summary.Success = true;
        summary.Message = "Baked grass tile (" + std::to_string(asset.Blades) + " blades) to " +
                          summary.OutputDirectory.string();
    }
    return summary;
}

ExportOutputSummary ProcThreeTreeAssetExporter::BakeHangingPlant(const std::filesystem::path& projectAssetsDir,
                                                                 const std::string& species,
                                                                 const std::string& configJson)
{
    ExportOutputSummary summary{};
    const std::string slug = "hanging_" + SlugifyName(species);
    summary.OutputDirectory = projectAssetsDir / "TreeGen" / slug;

    ProcThreeTree::HangingPlantAsset asset{};
    std::string error;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GenerateHangingPlant(configJson, asset, error))
    {
        summary.Message = "Hanging plant bake failed: " + error;
        return summary;
    }

    const auto p = summary.OutputDirectory / (slug + ".obj");
    if (WriteTextFile(p, MeshToObj(asset.Foliage, "HangingPlant", "leaf")))
        summary.WrittenFiles.push_back(p);
    WriteTextureSet(summary.OutputDirectory, "leaf", asset.LeafMaps, summary.WrittenFiles);

    if (!summary.WrittenFiles.empty())
    {
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(summary.WrittenFiles);
        summary.Success = true;
        summary.Message = "Baked hanging plant (" + std::to_string(asset.Leaves) + " leaves) to " +
                          summary.OutputDirectory.string();
    }
    return summary;
}

std::filesystem::path ProcThreeTreeAssetExporter::ResolvePreviewCacheDir()
{
    const auto dir = std::filesystem::temp_directory_path() / "lucia-procthreetree-preview-v3";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void ProcThreeTreeAssetExporter::PrunePreviewCacheIfNeeded(uint64_t maxBytes)
{
    const std::filesystem::path dir = ResolvePreviewCacheDir();
    struct CachedFile
    {
        std::filesystem::path Path;
        uint64_t Size = 0;
        std::filesystem::file_time_type Mtime{};
    };
    std::vector<CachedFile> files;
    uint64_t totalBytes = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
    {
        if (ec)
            break;
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".glb")
        {
            ec.clear();
            continue;
        }
        const uint64_t sz = entry.file_size(ec);
        if (ec)
        {
            ec.clear();
            continue;
        }
        const auto mtime = entry.last_write_time(ec);
        if (ec)
            ec.clear();
        files.push_back(CachedFile{entry.path(), sz, mtime});
        totalBytes += sz;
    }
    if (totalBytes <= maxBytes)
        return;

    std::sort(files.begin(), files.end(), [](const CachedFile& a, const CachedFile& b) {
        return a.Mtime < b.Mtime;
    });
    for (const CachedFile& f : files)
    {
        if (totalBytes <= maxBytes)
            break;
        std::filesystem::remove(f.Path, ec);
        if (!ec)
            totalBytes = (totalBytes > f.Size) ? (totalBytes - f.Size) : 0u;
        ec.clear();
    }
}

std::filesystem::path ProcThreeTreeAssetExporter::ResolvePresetPreviewGlbPath(const std::string& species,
                                                                              const std::string& variant)
{
    const std::string slug = SlugifyName(species);
    const std::string fileName = variant.empty() ? (slug + ".glb") : (slug + "_" + SlugifyName(variant) + ".glb");
    return ResolvePreviewCacheDir() / fileName;
}

std::string ProcThreeTreeAssetExporter::VegetationRecipeVariant(std::string_view recipe)
{
    return "stylized-" + std::to_string(Hashing::Fnv1a64(recipe));
}

std::string ProcThreeTreeAssetExporter::VegetationPreviewVariant(std::string_view recipe)
{
    // Bump when rendering changes for unchanged recipes. Saved presets and
    // baked assets keep their project paths across preview revisions.
    return "v3-" + VegetationRecipeVariant(recipe);
}

bool ProcThreeTreeAssetExporter::EnsurePresetPreviewGlb(const std::string& species,
                                                        const std::string& variant,
                                                        const std::string& recipeJson,
                                                        std::filesystem::path& outGlbPath,
                                                        std::string* outError)
{
    outGlbPath = ResolvePresetPreviewGlbPath(species, variant);
    std::error_code ec;
    if (std::filesystem::exists(outGlbPath, ec) && !ec && std::filesystem::file_size(outGlbPath, ec) > 0 && !ec)
        return true;

    std::string previewRecipe = recipeJson;
    nlohmann::json parsed = nlohmann::json::parse(recipeJson, nullptr, false);
    if (parsed.is_object())
    {
        parsed["resolution"] = 256;
        previewRecipe = parsed.dump();
    }

    ProcThreeTree::GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = false;
    opts.GenerateMaps = true;

    ProcThreeTree::GeneratedAsset asset{};
    std::string error;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GenerateAsset(previewRecipe, opts, asset, error))
    {
        if (outError)
            *outError = error;
        return false;
    }
    const bool ok = ProcThreeTree::ExportGeneratedAssetToGlb(asset, outGlbPath, outError);
    if (ok)
        PrunePreviewCacheIfNeeded();
    return ok;
}

namespace
{

bool WriteRgba8Tga(const std::filesystem::path& path, uint32_t width, uint32_t height, const uint8_t* rgba8)
{
    if (!rgba8 || width == 0 || height == 0)
        return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;

    uint8_t header[18]{};
    header[2] = 2;
    header[12] = static_cast<uint8_t>(width & 0xFFu);
    header[13] = static_cast<uint8_t>((width >> 8) & 0xFFu);
    header[14] = static_cast<uint8_t>(height & 0xFFu);
    header[15] = static_cast<uint8_t>((height >> 8) & 0xFFu);
    header[16] = 32;
    header[17] = 0x28;
    out.write(reinterpret_cast<const char*>(header), sizeof(header));

    const size_t pixels = static_cast<size_t>(width) * height;
    std::vector<uint8_t> bgra(pixels * 4u);
    for (size_t i = 0; i < pixels; ++i)
    {
        bgra[i * 4u + 0u] = rgba8[i * 4u + 2u];
        bgra[i * 4u + 1u] = rgba8[i * 4u + 1u];
        bgra[i * 4u + 2u] = rgba8[i * 4u + 0u];
        bgra[i * 4u + 3u] = rgba8[i * 4u + 3u];
    }
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return out.good();
}

bool WriteHeightU16AsGrayTga(const std::filesystem::path& path,
                             uint32_t width,
                             uint32_t height,
                             const std::vector<uint16_t>& heightU16)
{
    const size_t pixels = static_cast<size_t>(width) * height;
    if (heightU16.size() < pixels || pixels == 0)
        return false;
    std::vector<uint8_t> rgba(pixels * 4u);
    for (size_t i = 0; i < pixels; ++i)
    {
        const uint8_t g = static_cast<uint8_t>(heightU16[i] >> 8u);
        rgba[i * 4u + 0u] = g;
        rgba[i * 4u + 1u] = g;
        rgba[i * 4u + 2u] = g;
        rgba[i * 4u + 3u] = 255u;
    }
    return WriteRgba8Tga(path, width, height, rgba.data());
}

void EnsurePreviewAssetSourceRegistered()
{
    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    constexpr const char* kPreviewSourceAlias = "procthreetree_preview";
    if (assets.GetSourceRoot(kPreviewSourceAlias).empty())
    {
        AssetSourceDesc source{};
        source.Alias = kPreviewSourceAlias;
        source.Root = ProcThreeTreeAssetExporter::ResolvePreviewCacheDir();
        source.DerivedIdentity = true;
        source.RequiresScan = false;
        source.RegisterFileWatcher = false;
        source.TracksTombstones = false;
        source.CooksDerivedArtifactsOnMiss = false;
        source.AutoGenerateModelLods = false;
        (void)assets.RegisterSource(source);
    }
}

std::string MakeRelativeTexturePath(const std::filesystem::path& filePath,
                                    const std::filesystem::path& projectAssetsDir)
{
    std::error_code ec;
    if (!projectAssetsDir.empty())
    {
        const auto rel = std::filesystem::relative(filePath, projectAssetsDir.parent_path(), ec);
        if (!ec && !rel.empty() && rel.generic_string().rfind("..", 0) != 0)
            return rel.generic_string();
    }
    const auto previewRoot = ProcThreeTreeAssetExporter::ResolvePreviewCacheDir();
    if (!previewRoot.empty())
    {
        const auto rel = std::filesystem::relative(filePath, previewRoot, ec);
        if (!ec && !rel.empty() && rel.generic_string().rfind("..", 0) != 0)
            return rel.generic_string();
    }
    return filePath.filename().generic_string();
}

void BindTextureSlot(MaterialDocument& doc,
                     const char* slot,
                     const std::filesystem::path& filePath,
                     const std::filesystem::path& projectAssetsDir)
{
    const std::string relPath = MakeRelativeTexturePath(filePath, projectAssetsDir);
    doc.texturePaths[slot] = relPath;

    if (auto guid = EngineCore::GetInstance().GetAssetManager().GetRegistry().GetOrCreateAssetGUID(filePath);
        !guid.IsNull())
    {
        doc.textures[slot] = guid.ToString();
        return;
    }
    doc.textures[slot] = relPath;
}

std::filesystem::path ResolvePackageCatalogAtlasPath(int32_t page)
{
    const std::string fileName = "catalog_thumbs_" + std::to_string(page) + ".png";
    const std::filesystem::path rel = std::filesystem::path("Packages") / "procthreetree" /
                                      "Assets" / "Editor" / "UI" / "Thumbnails" / fileName;
    std::error_code ec;
    const std::filesystem::path root = EngineCore::GetInstance().GetAssetManager().GetSourceRoot("procthreetree");
    if (!root.empty())
    {
        const std::filesystem::path candidate = root / "Editor" / "UI" / "Thumbnails" / fileName;
        if (std::filesystem::exists(candidate, ec) && !ec)
            return candidate;
    }
    const std::filesystem::path fromSource = std::filesystem::path(GE_PROCTHREETREE_SOURCE_ROOT) / rel;
    if (std::filesystem::exists(fromSource, ec) && !ec)
        return fromSource;
    return {};
}

} // namespace

ExportOutputSummary ProcThreeTreeAssetExporter::BakeMatsynthMaterial(const std::filesystem::path& projectAssetsDir,
                                                                     const std::string& presetName,
                                                                     uint32_t size,
                                                                     uint64_t seed,
                                                                     const std::filesystem::path& customOutDir)
{
    ExportOutputSummary summary{};
    if (!ProcThreeTree::IsMatsynthAvailable())
    {
        summary.Message = "Matsynth backend is not available in this build.";
        return summary;
    }

    const std::string slug = SlugifyName(presetName);
    const uint32_t clampedSize = ProcThreeTree::ClampMatsynthSize(size);
    summary.OutputDirectory = customOutDir.empty()
                                  ? (projectAssetsDir / "PresetLibrary" / "Materials" / slug)
                                  : customOutDir;

    ProcThreeTree::MatsynthMaterialResult mat{};
    std::string error;
    if (!ProcThreeTree::GenerateMatsynthMaterial(presetName, clampedSize, seed, mat, error))
    {
        summary.Message = "Matsynth bake failed: " + error;
        return summary;
    }

    const auto albedoPath = summary.OutputDirectory / (slug + "_albedo.tga");
    const auto normalPath = summary.OutputDirectory / (slug + "_normal.tga");
    const auto ormPath = summary.OutputDirectory / (slug + "_orm.tga");
    const auto heightPath = summary.OutputDirectory / (slug + "_height.tga");
    const auto matPath = summary.OutputDirectory / (slug + ".material");

    std::vector<std::filesystem::path> texFiles;
    if (WriteTextureTga(albedoPath, mat.Maps.Albedo))
        texFiles.push_back(albedoPath);
    if (WriteTextureTga(normalPath, mat.Maps.Normal))
        texFiles.push_back(normalPath);
    if (WriteTextureTga(ormPath, mat.Maps.Orm))
        texFiles.push_back(ormPath);
    if (WriteHeightU16AsGrayTga(heightPath, mat.Size, mat.Size, mat.HeightU16))
        texFiles.push_back(heightPath);

    if (texFiles.empty())
    {
        summary.Message = "Failed to write Matsynth texture maps to " + summary.OutputDirectory.string();
        return summary;
    }

    if (customOutDir.empty())
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(texFiles);

    std::string displayName = presetName;
    if (const auto info = ProcThreeTree::FindMatsynthPreset(presetName))
        displayName = info->DisplayName;

    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(displayName);
    doc.properties["metallic"] = 0.0f;
    doc.properties["roughness"] = 1.0f;
    doc.properties["reliefDepth"] = 0.02f;
    BindTextureSlot(doc, "albedoMap", albedoPath, projectAssetsDir);
    BindTextureSlot(doc, "normalMap", normalPath, projectAssetsDir);
    BindTextureSlot(doc, "metallicRoughnessMap", ormPath, projectAssetsDir);
    BindTextureSlot(doc, "aoMap", ormPath, projectAssetsDir);
    BindTextureSlot(doc, "heightMap", heightPath, projectAssetsDir);

    const std::string matText = SerializeMaterialDocument(doc).dump(2) + "\n";
    summary.WrittenFiles = texFiles;
    if (WriteTextFile(matPath, matText))
    {
        summary.WrittenFiles.push_back(matPath);
        summary.PrimaryAssetPath = matPath;
        if (customOutDir.empty())
            Editor::EditorSceneCommands::Get().RegisterImportedAssets({matPath});
        summary.Success = true;
        summary.Message = "Saved PBR material " + displayName + " (" + std::to_string(clampedSize) + "px) to " +
                          summary.OutputDirectory.string();
    }
    else
    {
        summary.Message = "Failed to write material file " + matPath.string();
    }
    return summary;
}

std::filesystem::path ProcThreeTreeAssetExporter::ResolveMatsynthThumbPath(const std::string& presetName, uint64_t seed)
{
    const std::string slug = SlugifyName(presetName);
    return ResolvePreviewCacheDir() / "matsynth_thumbs" / (slug + "_" + std::to_string(seed) + ".tga");
}

bool ProcThreeTreeAssetExporter::EnsureMatsynthThumbnail(const std::string& presetName,
                                                         uint64_t seed,
                                                         std::filesystem::path& outThumbPath,
                                                         std::string* outError)
{
    outThumbPath = ResolveMatsynthThumbPath(presetName, seed);
    std::error_code ec;
    if (std::filesystem::exists(outThumbPath, ec) && !ec && std::filesystem::file_size(outThumbPath, ec) > 0 && !ec)
        return true;

    ProcThreeTree::MatsynthMaterialResult mat{};
    std::string err;
    if (!ProcThreeTree::GenerateMatsynthMaterial(presetName, 128u, seed, mat, err))
    {
        if (outError)
            *outError = err;
        return false;
    }
    if (!WriteTextureTga(outThumbPath, mat.Maps.Albedo))
    {
        if (outError)
            *outError = "Failed to write thumbnail TGA.";
        return false;
    }
    return true;
}

std::vector<std::filesystem::path> ProcThreeTreeAssetExporter::CollectMatsynthPreviewCompanionTextures(
    const std::filesystem::path& materialPath)
{
    std::vector<std::filesystem::path> out;
    if (materialPath.empty())
        return out;
    const std::filesystem::path dir = materialPath.parent_path();
    const std::string stem = materialPath.stem().string();
    std::error_code ec;
    for (const char* suffix : {"_albedo.tga", "_normal.tga", "_orm.tga", "_height.tga"})
    {
        const std::filesystem::path candidate = dir / (stem + suffix);
        if (std::filesystem::exists(candidate, ec) && !ec && std::filesystem::file_size(candidate, ec) > 0 && !ec)
            out.push_back(candidate);
    }
    return out;
}

bool ProcThreeTreeAssetExporter::EnsureMatsynthPreviewMaterial(const std::string& presetName,
                                                               uint32_t size,
                                                               uint64_t seed,
                                                               std::filesystem::path& outMaterialPath,
                                                               std::string* outError)
{
    EnsurePreviewAssetSourceRegistered();
    const std::string slug = SlugifyName(presetName);
    const uint32_t clampedSize = ProcThreeTree::ClampMatsynthSize(size);
    const std::filesystem::path dir =
        ResolvePreviewCacheDir() / "matsynth_preview_v2" /
        (slug + "_" + std::to_string(clampedSize) + "_" + std::to_string(seed));
    outMaterialPath = dir / (slug + ".material");
    std::error_code ec;
    if (std::filesystem::exists(outMaterialPath, ec) && !ec && std::filesystem::file_size(outMaterialPath, ec) > 0 && !ec)
    {
        const auto companions = CollectMatsynthPreviewCompanionTextures(outMaterialPath);
        auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
        for (const auto& tex : companions)
            (void)registry.GetOrCreateAssetGUID(tex);
        return true;
    }

    const ExportOutputSummary baked = BakeMatsynthMaterial({}, presetName, clampedSize, seed, dir);
    if (!baked.Success)
    {
        if (outError)
            *outError = baked.Message;
        return false;
    }
    outMaterialPath = baked.PrimaryAssetPath;
    return true;
}

bool ProcThreeTreeAssetExporter::EnsureMatsynthChannelPreview(const std::string& presetName,
                                                              uint32_t size,
                                                              uint64_t seed,
                                                              const std::string& channel,
                                                              std::filesystem::path& outImagePath,
                                                              std::string* outError)
{
    const std::string slug = SlugifyName(presetName);
    const uint32_t clampedSize = ProcThreeTree::ClampMatsynthSize(size);
    const std::string ch = SlugifyName(channel);
    outImagePath = ResolvePreviewCacheDir() / "matsynth_channels" /
                   (slug + "_" + std::to_string(clampedSize) + "_" + std::to_string(seed) + "_" + ch + ".tga");
    std::error_code ec;
    if (std::filesystem::exists(outImagePath, ec) && !ec && std::filesystem::file_size(outImagePath, ec) > 0 && !ec)
        return true;

    ProcThreeTree::MatsynthMaterialResult mat{};
    std::string err;
    if (!ProcThreeTree::GenerateMatsynthMaterial(presetName, clampedSize, seed, mat, err))
    {
        if (outError)
            *outError = err;
        return false;
    }

    if (ch == "albedo")
        return WriteTextureTga(outImagePath, mat.Maps.Albedo);
    if (ch == "normal")
        return WriteTextureTga(outImagePath, mat.Maps.Normal);
    if (ch == "height")
        return WriteHeightU16AsGrayTga(outImagePath, mat.Size, mat.Size, mat.HeightU16);

    const auto& ormMip = mat.Maps.Orm.Mips.front();
    const size_t pixels = static_cast<size_t>(ormMip.Width) * ormMip.Height;
    const size_t srcOffset = (ch == "ao") ? 0u : 1u; // R=AO, G=Roughness
    std::vector<uint8_t> gray(pixels * 4u);
    for (size_t i = 0; i < pixels; ++i)
    {
        const uint8_t v = ormMip.Data[i * 4u + srcOffset];
        gray[i * 4u + 0u] = v;
        gray[i * 4u + 1u] = v;
        gray[i * 4u + 2u] = v;
        gray[i * 4u + 3u] = 255u;
    }
    return WriteRgba8Tga(outImagePath, ormMip.Width, ormMip.Height, gray.data());
}

std::filesystem::path ProcThreeTreeAssetExporter::ResolveSpeciesThumbPath(int32_t catalogId)
{
    return ResolvePreviewCacheDir() / "species_thumbs" / (std::to_string(catalogId) + ".tga");
}

bool ProcThreeTreeAssetExporter::EnsureSpeciesThumbnail(int32_t catalogId,
                                                        std::filesystem::path& outThumbPath,
                                                        std::string* outError)
{
    outThumbPath = ResolveSpeciesThumbPath(catalogId);
    std::error_code ec;
    if (std::filesystem::exists(outThumbPath, ec) && !ec && std::filesystem::file_size(outThumbPath, ec) > 0 && !ec)
        return true;

    const auto slot = ProcThreeTree::TryResolveCatalogThumbSlot(catalogId);
    if (!slot.has_value())
    {
        if (outError)
            *outError = "Catalog ID out of range.";
        return false;
    }

    const std::filesystem::path atlasPath = ResolvePackageCatalogAtlasPath(slot->Page);
    if (atlasPath.empty())
    {
        if (outError)
            *outError = "Species thumbnail atlas not found.";
        return false;
    }

    const Image::Image8* atlasPtr = nullptr;
    {
        static std::mutex s_AtlasMutex;
        static std::unordered_map<int32_t, std::shared_ptr<const Image::Image8>> s_AtlasCache;
        std::lock_guard<std::mutex> lock(s_AtlasMutex);
        auto it = s_AtlasCache.find(slot->Page);
        if (it == s_AtlasCache.end())
        {
            std::ifstream in(atlasPath, std::ios::binary | std::ios::ate);
            if (!in.is_open())
                return false;
            const std::streamsize fileSize = in.tellg();
            if (fileSize <= 0)
                return false;
            std::vector<uint8_t> bytes(static_cast<size_t>(fileSize));
            in.seekg(0, std::ios::beg);
            if (!in.read(reinterpret_cast<char*>(bytes.data()), fileSize))
                return false;

            auto decoded = std::make_shared<Image::Image8>(
                Image::Decode8(bytes, atlasPath.string(), Image::DecodeChannels::Rgba));
            if (!decoded->Valid || decoded->Channels != 4)
            {
                if (outError)
                    *outError = "Failed to decode thumbnail atlas PNG.";
                return false;
            }
            it = s_AtlasCache.emplace(slot->Page, std::move(decoded)).first;
        }
        atlasPtr = it->second.get();
    }

    const Image::Image8& atlas = *atlasPtr;
    const uint32_t tileSize = static_cast<uint32_t>(ProcThreeTree::kCatalogThumbTileSizePx);
    const uint32_t srcX = static_cast<uint32_t>(slot->Col) * tileSize;
    const uint32_t srcY = static_cast<uint32_t>(slot->Row) * tileSize;
    if (srcX + tileSize > atlas.Width || srcY + tileSize > atlas.Height)
    {
        return false;
    }

    std::vector<uint8_t> tile(static_cast<size_t>(tileSize) * tileSize * 4u);
    const uint8_t* srcData = atlas.Pixels.data();
    const size_t srcStride = static_cast<size_t>(atlas.Width) * 4u;
    const size_t dstStride = static_cast<size_t>(tileSize) * 4u;
    for (uint32_t y = 0; y < tileSize; ++y)
        std::memcpy(tile.data() + y * dstStride, srcData + (srcY + y) * srcStride + srcX * 4u, dstStride);

    return WriteRgba8Tga(outThumbPath, tileSize, tileSize, tile.data());
}

} // namespace GameEngine::ProcThreeTreeEditor
