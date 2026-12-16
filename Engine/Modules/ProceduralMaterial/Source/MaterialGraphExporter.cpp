// Procedural material graph exporter adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "ProceduralMaterial/MaterialGraphCompiler.h"
#include "ProceduralMaterial/MaterialGraphExporter.h"

#include "Image/Encode.h"
#include "Mathematics/Interpolation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace GameEngine::ProceduralMaterial
{
namespace
{

uint8 LinearToSrgbByte(float32 v)
{
    const float32 c = Math::Clamp01(v);
    const float32 s = c <= 0.0031308f ? (c * 12.92f)
                                      : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8>(std::lround(Math::Clamp01(s) * 255.0f));
}

uint8 LinearToByte(float32 v)
{
    return static_cast<uint8>(std::lround(Math::Clamp01(v) * 255.0f));
}

bool WriteRgbaBufferPng(const std::filesystem::path& path, const MaterialImageBuffer& buf,
                        bool encodeSrgb)
{
    std::vector<uint8_t> rgba(static_cast<size_t>(buf.Width) * buf.Height * 4u);
    for (uint32 y = 0; y < buf.Height; ++y)
    {
        for (uint32 x = 0; x < buf.Width; ++x)
        {
            const ColorLinear c = buf.ColorAt(x, y);
            const size_t dst = (static_cast<size_t>(y) * buf.Width + x) * 4u;
            rgba[dst + 0u] = encodeSrgb ? LinearToSrgbByte(c.r) : LinearToByte(c.r);
            rgba[dst + 1u] = encodeSrgb ? LinearToSrgbByte(c.g) : LinearToByte(c.g);
            rgba[dst + 2u] = encodeSrgb ? LinearToSrgbByte(c.b) : LinearToByte(c.b);
            rgba[dst + 3u] = LinearToByte(c.a);
        }
    }
    return Image::WritePngFile(path, rgba, buf.Width, buf.Height);
}

bool WriteMetallicRoughnessPng(const std::filesystem::path& path, uint32 size,
                               const MaterialImageBuffer& metallic,
                               const MaterialImageBuffer& roughness,
                               float32 defaultMetallic, float32 defaultRoughness)
{
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4u);
    for (uint32 y = 0; y < size; ++y)
    {
        for (uint32 x = 0; x < size; ++x)
        {
            const float32 m = !metallic.Empty() ? metallic.ValueAt(x, y) : defaultMetallic;
            const float32 r = !roughness.Empty() ? roughness.ValueAt(x, y) : defaultRoughness;
            const size_t dst = (static_cast<size_t>(y) * size + x) * 4u;
            rgba[dst + 0u] = 255u;
            rgba[dst + 1u] = LinearToByte(r);
            rgba[dst + 2u] = LinearToByte(m);
            rgba[dst + 3u] = 255u;
        }
    }
    return Image::WritePngFile(path, rgba, size, size);
}

} // namespace

bool ExportMaterialGraph(const CompiledMaterialGraph& graph, const std::filesystem::path& outputDir,
                         std::string_view baseName, ExportedMaterialFiles& outFiles,
                         std::string& outError, const MaterialEvalOptions& options)
{
    if (baseName.empty())
    {
        outError = "Export baseName must not be empty";
        return false;
    }

    BakedMaterialOutputs maps;
    if (!EvaluateMaterialGraph(graph, maps, options))
    {
        outError = "Failed to evaluate material graph";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);
    if (ec)
    {
        outError = "Failed to create output directory: " + ec.message();
        return false;
    }

    outFiles = ExportedMaterialFiles{};
    const std::string stem(baseName);

    nlohmann::json matJson;
    matJson["name"] = graph.Name;
    matJson["baseColorFactor"] = {graph.Material.BaseColor.r, graph.Material.BaseColor.g,
                                  graph.Material.BaseColor.b, graph.Material.BaseColor.a};
    matJson["metallicFactor"] = graph.Material.Metallic;
    matJson["roughnessFactor"] = graph.Material.Roughness;
    matJson["emissiveFactor"] = {graph.Material.Emissive.x, graph.Material.Emissive.y,
                                 graph.Material.Emissive.z};
    matJson["emissiveStrength"] = graph.Material.EmissiveStrength;
    matJson["normalScale"] = graph.Material.NormalScale;
    matJson["occlusionStrength"] = graph.Material.OcclusionStrength;
    matJson["alphaCutoff"] = graph.Material.AlphaCutoff;
    matJson["doubleSided"] = graph.Material.DoubleSided;
    matJson["worldSizeMeters"] = {graph.Material.WorldSizeMeters.x,
                                  graph.Material.WorldSizeMeters.y};

    if (!maps.BaseColor.Empty())
    {
        const std::string file = stem + "_baseColor.png";
        const std::filesystem::path path = outputDir / file;
        if (!WriteRgbaBufferPng(path, maps.BaseColor, true))
        {
            outError = "Failed to write " + path.string();
            return false;
        }
        outFiles.WrittenTextures.push_back(path);
        matJson["baseColorTexture"] = file;
    }
    if (!maps.Normal.Empty())
    {
        const std::string file = stem + "_normal.png";
        const std::filesystem::path path = outputDir / file;
        if (!WriteRgbaBufferPng(path, maps.Normal, false))
        {
            outError = "Failed to write " + path.string();
            return false;
        }
        outFiles.WrittenTextures.push_back(path);
        matJson["normalTexture"] = file;
    }
    if (!maps.Metallic.Empty() || !maps.Roughness.Empty())
    {
        const std::string file = stem + "_metallicRoughness.png";
        const std::filesystem::path path = outputDir / file;
        if (!WriteMetallicRoughnessPng(path, maps.Size, maps.Metallic, maps.Roughness,
                                       graph.Material.Metallic, graph.Material.Roughness))
        {
            outError = "Failed to write " + path.string();
            return false;
        }
        outFiles.WrittenTextures.push_back(path);
        matJson["metallicRoughnessTexture"] = file;
    }
    if (!maps.Occlusion.Empty())
    {
        const std::string file = stem + "_occlusion.png";
        const std::filesystem::path path = outputDir / file;
        if (!WriteRgbaBufferPng(path, maps.Occlusion, false))
        {
            outError = "Failed to write " + path.string();
            return false;
        }
        outFiles.WrittenTextures.push_back(path);
        matJson["occlusionTexture"] = file;
    }
    if (!maps.Height.Empty())
    {
        const std::string file = stem + "_height.png";
        const std::filesystem::path path = outputDir / file;
        if (!WriteRgbaBufferPng(path, maps.Height, false))
        {
            outError = "Failed to write " + path.string();
            return false;
        }
        outFiles.WrittenTextures.push_back(path);
        matJson["heightTexture"] = file;
    }
    if (!maps.Emissive.Empty())
    {
        const std::string file = stem + "_emissive.png";
        const std::filesystem::path path = outputDir / file;
        if (!WriteRgbaBufferPng(path, maps.Emissive, true))
        {
            outError = "Failed to write " + path.string();
            return false;
        }
        outFiles.WrittenTextures.push_back(path);
        matJson["emissiveTexture"] = file;
    }

    const std::filesystem::path matPath = outputDir / (stem + ".mat");
    std::ofstream matFile(matPath, std::ios::binary);
    if (!matFile)
    {
        outError = "Failed to write material file " + matPath.string();
        return false;
    }
    matFile << matJson.dump(2);
    outFiles.MaterialJsonPath = matPath;
    return true;
}

bool BakeMaterialGraphFile(const std::filesystem::path& graphJsonPath,
                           const std::filesystem::path& outputDir,
                           ExportedMaterialFiles& outFiles, std::string& outError,
                           const MaterialEvalOptions& options)
{
    std::ifstream file(graphJsonPath, std::ios::binary);
    if (!file)
    {
        outError = "Failed to open material graph file: " + graphJsonPath.string();
        return false;
    }

    const std::string jsonText((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    CompiledMaterialGraph compiled;
    if (!CompileMaterialGraphJson(jsonText, compiled, outError))
        return false;

    std::string baseName = graphJsonPath.stem().string();
    static constexpr std::string_view kFmatSuffix = ".fmat";
    if (baseName.size() > kFmatSuffix.size() && std::string_view(baseName).ends_with(kFmatSuffix))
        baseName.erase(baseName.size() - kFmatSuffix.size());
    if (baseName.empty())
        baseName = "material";

    return ExportMaterialGraph(compiled, outputDir, baseName, outFiles, outError, options);
}

} // namespace GameEngine::ProceduralMaterial
