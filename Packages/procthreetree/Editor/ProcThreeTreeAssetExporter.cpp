#include "ProcThreeTreeAssetExporter.h"

#include "Editor/Registries/EditorSceneCommands.h"
#include "ProcThreeTreeGlbExporter.h"
#include "ProcThreeTreeRuntime.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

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

} // namespace GameEngine::ProcThreeTreeEditor
