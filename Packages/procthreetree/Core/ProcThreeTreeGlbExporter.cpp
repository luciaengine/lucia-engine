#include "ProcThreeTreeGlbExporter.h"

#include "Image/Encode.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace GameEngine::ProcThreeTree
{
namespace
{

void AppendPadding4(std::vector<uint8_t>& buf, uint8_t padByte)
{
    while ((buf.size() & 3u) != 0u)
        buf.push_back(padByte);
}

int AppendRaw(std::vector<uint8_t>& bin, nlohmann::json& bufferViews,
              const void* data, size_t bytes, int target)
{
    AppendPadding4(bin, 0u);
    const size_t offset = bin.size();
    const auto* ptr = static_cast<const uint8_t*>(data);
    bin.insert(bin.end(), ptr, ptr + bytes);

    nlohmann::json bv = {
        {"buffer", 0},
        {"byteOffset", offset},
        {"byteLength", bytes},
    };
    if (target != 0)
        bv["target"] = target;
    const int idx = static_cast<int>(bufferViews.size());
    bufferViews.push_back(std::move(bv));
    return idx;
}

int AppendPngTexture(const GeneratedTexture& tex,
                     std::vector<uint8_t>& bin,
                     nlohmann::json& bufferViews,
                     nlohmann::json& images,
                     nlohmann::json& textures)
{
    if (tex.Mips.empty() || tex.Width == 0 || tex.Height == 0)
        return -1;
    const GeneratedMip& mip0 = tex.Mips.front();
    const size_t expected = static_cast<size_t>(mip0.Width) * static_cast<size_t>(mip0.Height) * 4u;
    if (mip0.Width == 0 || mip0.Height == 0 || mip0.Data.size() < expected)
        return -1;

    const std::vector<uint8_t> png =
        Image::EncodePng(std::span<const uint8_t>(mip0.Data.data(), expected), mip0.Width, mip0.Height);
    if (png.empty())
        return -1;

    const int bvIdx = AppendRaw(bin, bufferViews, png.data(), png.size(), 0);
    const int imgIdx = static_cast<int>(images.size());
    images.push_back({
        {"bufferView", bvIdx},
        {"mimeType", "image/png"},
    });

    const int texIdx = static_cast<int>(textures.size());
    textures.push_back({
        {"sampler", tex.Repeat ? 0 : 1},
        {"source", imgIdx},
    });
    return texIdx;
}

int AppendMaterial(const char* name,
                   const GeneratedTextureSet& maps,
                   bool alphaMask,
                   float alphaCutoff,
                   bool doubleSided,
                   std::vector<uint8_t>& bin,
                   nlohmann::json& bufferViews,
                   nlohmann::json& images,
                   nlohmann::json& textures,
                   nlohmann::json& materials)
{
    const int baseTex = AppendPngTexture(maps.Albedo, bin, bufferViews, images, textures);
    const int normTex = AppendPngTexture(maps.Normal, bin, bufferViews, images, textures);
    const int ormTex = AppendPngTexture(maps.Orm, bin, bufferViews, images, textures);

    nlohmann::json pbr = {
        {"baseColorFactor", {1.0f, 1.0f, 1.0f, 1.0f}},
        {"roughnessFactor", ormTex >= 0 ? 1.0f : 0.85f},
        {"metallicFactor", ormTex >= 0 ? 1.0f : 0.0f},
    };
    if (baseTex >= 0)
        pbr["baseColorTexture"] = {{"index", baseTex}};
    if (ormTex >= 0)
        pbr["metallicRoughnessTexture"] = {{"index", ormTex}};

    nlohmann::json mat = {
        {"name", name},
        {"pbrMetallicRoughness", std::move(pbr)},
        {"doubleSided", doubleSided},
    };
    if (normTex >= 0)
        mat["normalTexture"] = {{"index", normTex}};
    if (ormTex >= 0)
        mat["occlusionTexture"] = {{"index", ormTex}};
    if (alphaMask)
    {
        mat["alphaMode"] = "MASK";
        mat["alphaCutoff"] = std::clamp(alphaCutoff, 0.05f, 0.95f);
    }

    const int matIdx = static_cast<int>(materials.size());
    materials.push_back(std::move(mat));
    return matIdx;
}

// Two quadrature pairs animate the slow stem bend and faster, phase-shifted tip motion.
// The live renderer instead drives the same weights from weather and interaction volumes.
void AppendBreeze(const Mesh& mesh, const GeneratedAsset& asset, bool fixed, std::vector<uint8_t>& bin,
                  nlohmann::json& views, nlohmann::json& accessors, nlohmann::json& primitive)
{
    using Mathematics::Vector3;
    constexpr float kTurn = std::numbers::pi_v<float> * 2;
    const auto& bounds = asset.Bounds;
    const float height = std::max(0.01f, bounds.halfExtents.y * 2);
    const float bottom = std::max(0.0f, bounds.center.y - bounds.halfExtents.y);
    std::vector<Vector3> offsets(mesh.Vertices.size());
    for (int target = 0; target < 4; ++target)
    {
        Vector3 minimum{}, maximum{};
        for (size_t i = 0; i < offsets.size(); ++i)
        {
            const Vertex& v = mesh.Vertices[i];
            // Wood UV1 can carry a parent bark chart. Only foliage flutters.
            const float weight = &mesh == &asset.Wood ? 0.0f : mesh.TexCoords1[i * 2];
            const float h = std::clamp((v.Position[1] - bottom) / height, 0.0f, 1.0f);
            const float phase = target < 2 ? 0.4f * v.Position[0] + h : kTurn * mesh.TexCoords1[i * 2 + 1];
            const float amplitude = (target % 2 ? std::sin(phase) : std::cos(phase)) * std::min(height, 2.0f);
            Vector3 delta;
            if (!fixed && weight >= 0)
            {
                if (asset.MatParams.PixelArt)
                {
                    const float pitch = std::max(0.000001f, mesh.TexCoords1[i * 2 + 1]);
                    const float cycle = kTurn * target * 0.25f + v.Position[2] * 180 / height;
                    const float steps = std::clamp(0.021f * height / pitch, 1.4f, 4.0f);
                    delta.x = pitch * std::round(steps * weight * weight * std::sin(cycle + weight));
                }
                else if (target < 2)
                {
                    const float bend = asset.MatParams.FixedBase ? 0.64f * weight : 1.0f;
                    delta.x = amplitude * 0.043f * h * h * bend;
                }
                else
                    delta = Vector3{0.011f, 0.009f, asset.MatParams.IsCard ? 0.f : 0.014f} *
                            (amplitude * weight * std::min(1.0f, h * 5));
            }
            offsets[i] = delta;
            for (int axis = 0; axis < 3; ++axis)
            {
                minimum[axis] = std::min(minimum[axis], delta[axis]);
                maximum[axis] = std::max(maximum[axis], delta[axis]);
            }
        }
        const int view = AppendRaw(bin, views, offsets.data(), offsets.size() * sizeof(Vector3), 34962);
        primitive["targets"].push_back({{"POSITION", accessors.size()}});
        accessors.push_back({{"bufferView", view}, {"componentType", 5126}, {"type", "VEC3"},
                             {"count", offsets.size()}, {"min", {minimum.x,minimum.y,minimum.z}},
                             {"max", {maximum.x,maximum.y,maximum.z}}});
    }
}

nlohmann::json BreezeClip(bool pixel, std::vector<uint8_t>& bin, nlohmann::json& views, nlohmann::json& accessors)
{
    constexpr int kKeys = 65;
    constexpr float kDuration = 4;
    std::vector<float> times;
    std::vector<float> weights;
    for (int i = 0; i < kKeys; ++i)
    {
        const float u = static_cast<float>(i) / (kKeys - 1);
        const float phase = i == kKeys - 1 ? 0.0f : u * std::numbers::pi_v<float> * 2;
        times.push_back(u * kDuration);
        if (pixel)
        {
            // One baked grid pose per key. A rest beat separates changes in direction.
            constexpr int kPoses[] = {-1, 0, 0, 1, 1, 0, -1, 2, 2, 3, 3, 2, -1, 0, 1, 0};
            const int pose = kPoses[(i / 4) % 16];
            for (int target = 0; target < 4; ++target)
                weights.push_back(target == pose ? 1.0f : 0.0f);
            continue;
        }
        weights.insert(weights.end(), {std::sin(phase), std::cos(phase), std::sin(phase * 3), std::cos(phase * 3)});
    }
    const size_t input = accessors.size();
    const int timeView = AppendRaw(bin, views, times.data(), times.size() * sizeof(float), 0);
    const int weightView = AppendRaw(bin, views, weights.data(), weights.size() * sizeof(float), 0);
    accessors.push_back({{"bufferView", timeView}, {"componentType", 5126}, {"type", "SCALAR"},
                         {"count", times.size()}, {"min", {0}}, {"max", {kDuration}}});
    accessors.push_back({{"bufferView", weightView}, {"componentType", 5126}, {"type", "SCALAR"},
                         {"count", weights.size()}});
    nlohmann::json clip;
    clip["name"] = "Breeze";
    clip["samplers"].push_back({{"input", input}, {"output", input + 1}, {"interpolation", pixel ? "STEP" : "LINEAR"}});
    clip["channels"].push_back({{"sampler", 0}, {"target", {{"node", 0}, {"path", "weights"}}}});
    return clip;
}

void AppendPrimitive(const Mesh& mesh,
                     int materialIndex,
                     bool emitVertexColors,
                     std::vector<uint8_t>& bin,
                     nlohmann::json& bufferViews,
                     nlohmann::json& accessors,
                     nlohmann::json& primitives)
{
    const size_t vCount = mesh.Vertices.size();
    const size_t iCount = mesh.Indices.size();
    if (vCount == 0 || iCount == 0)
        return;

    std::vector<float> pos(vCount * 3u);
    std::vector<float> norm(vCount * 3u);
    std::vector<float> uv(vCount * 2u);
    std::vector<float> tan(vCount * 4u);
    std::array<float, 3> minPos = {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()};
    std::array<float, 3> maxPos = {
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest()};

    for (size_t i = 0; i < vCount; ++i)
    {
        const Vertex& v = mesh.Vertices[i];
        for (int k = 0; k < 3; ++k)
        {
            pos[i * 3u + static_cast<size_t>(k)] = v.Position[k];
            norm[i * 3u + static_cast<size_t>(k)] = v.Normal[k];
            minPos[static_cast<size_t>(k)] = std::min(minPos[static_cast<size_t>(k)], v.Position[k]);
            maxPos[static_cast<size_t>(k)] = std::max(maxPos[static_cast<size_t>(k)], v.Position[k]);
        }
        uv[i * 2u + 0u] = v.TexCoords[0];
        uv[i * 2u + 1u] = v.TexCoords[1];
        for (int k = 0; k < 4; ++k)
            tan[i * 4u + static_cast<size_t>(k)] = v.Tangent[k];
    }

    auto pushAccessor = [&](int bvIdx, int componentType, size_t count, const char* type) -> int {
        const int idx = static_cast<int>(accessors.size());
        accessors.push_back({
            {"bufferView", bvIdx},
            {"componentType", componentType},
            {"count", count},
            {"type", type},
        });
        return idx;
    };

    const int posBv = AppendRaw(bin, bufferViews, pos.data(), pos.size() * sizeof(float), 34962);
    const int posAcc = static_cast<int>(accessors.size());
    accessors.push_back({
        {"bufferView", posBv},
        {"componentType", 5126},
        {"count", vCount},
        {"type", "VEC3"},
        {"min", {minPos[0], minPos[1], minPos[2]}},
        {"max", {maxPos[0], maxPos[1], maxPos[2]}},
    });

    const int normBv = AppendRaw(bin, bufferViews, norm.data(), norm.size() * sizeof(float), 34962);
    const int normAcc = pushAccessor(normBv, 5126, vCount, "VEC3");

    const int uvBv = AppendRaw(bin, bufferViews, uv.data(), uv.size() * sizeof(float), 34962);
    const int uvAcc = pushAccessor(uvBv, 5126, vCount, "VEC2");

    const int tanBv = AppendRaw(bin, bufferViews, tan.data(), tan.size() * sizeof(float), 34962);
    const int tanAcc = pushAccessor(tanBv, 5126, vCount, "VEC4");

    nlohmann::json attrs = {
        {"POSITION", posAcc},
        {"NORMAL", normAcc},
        {"TEXCOORD_0", uvAcc},
        {"TANGENT", tanAcc},
    };

    if (emitVertexColors && mesh.Color0.size() == vCount * 4u)
    {
        std::vector<uint8_t> colors(vCount * 4u);
        for (size_t i = 0; i < vCount * 4u; ++i)
        {
            const float c = std::clamp(mesh.Color0[i], 0.0f, 1.0f);
            colors[i] = static_cast<uint8_t>(std::lround(c * 255.0f));
        }
        const int colBv = AppendRaw(bin, bufferViews, colors.data(), colors.size(), 34962);
        const int colAcc = static_cast<int>(accessors.size());
        accessors.push_back({
            {"bufferView", colBv},
            {"componentType", 5121},
            {"normalized", true},
            {"count", vCount},
            {"type", "VEC4"},
        });
        attrs["COLOR_0"] = colAcc;
    }

    int idxAcc = -1;
    if (vCount <= 65535u)
    {
        std::vector<uint16_t> idx16(iCount);
        for (size_t i = 0; i < iCount; ++i)
            idx16[i] = static_cast<uint16_t>(mesh.Indices[i]);
        const int idxBv =
            AppendRaw(bin, bufferViews, idx16.data(), idx16.size() * sizeof(uint16_t), 34963);
        idxAcc = pushAccessor(idxBv, 5123, iCount, "SCALAR");
    }
    else
    {
        const int idxBv =
            AppendRaw(bin, bufferViews, mesh.Indices.data(), iCount * sizeof(uint32_t), 34963);
        idxAcc = pushAccessor(idxBv, 5125, iCount, "SCALAR");
    }

    primitives.push_back({
        {"attributes", std::move(attrs)},
        {"indices", idxAcc},
        {"material", materialIndex},
        {"mode", 4},
    });
}

} // namespace

bool ExportGeneratedAssetToGlb(const GeneratedAsset& asset,
                               const std::filesystem::path& outputPath,
                               std::string* outError)
{
    const bool hasWood = !asset.Wood.Vertices.empty() && !asset.Wood.Indices.empty();
    const bool hasCut = !asset.CutWood.Vertices.empty() && !asset.CutWood.Indices.empty();
    const bool hasFoliage = !asset.Foliage.Vertices.empty() && !asset.Foliage.Indices.empty();
    if (!hasWood && !hasCut && !hasFoliage)
    {
        if (outError)
            *outError = "Cannot export empty ProcThreeTree asset to GLB.";
        return false;
    }

    std::vector<uint8_t> bin;
    nlohmann::json bufferViews = nlohmann::json::array();
    nlohmann::json accessors = nlohmann::json::array();
    nlohmann::json images = nlohmann::json::array();
    nlohmann::json textures = nlohmann::json::array();
    nlohmann::json materials = nlohmann::json::array();
    nlohmann::json primitives = nlohmann::json::array();

    if (hasWood)
    {
        const int matIdx = AppendMaterial(
            "Bark", asset.BarkMaps, /*alphaMask=*/false, 0.5f,
            /*doubleSided=*/true, bin, bufferViews, images, textures, materials);
        AppendPrimitive(asset.Wood, matIdx, asset.MatParams.HasVertexColorsWood,
                        bin, bufferViews, accessors, primitives);
    }

    if (hasCut)
    {
        const GeneratedTextureSet& cutMaps = asset.CutMaps.HasData() ? asset.CutMaps : asset.BarkMaps;
        const int matIdx = AppendMaterial(
            "CutWood", cutMaps, /*alphaMask=*/false, 0.5f,
            /*doubleSided=*/true, bin, bufferViews, images, textures, materials);
        AppendPrimitive(asset.CutWood, matIdx, /*emitVertexColors=*/false,
                        bin, bufferViews, accessors, primitives);
    }

    if (hasFoliage)
    {
        const int matIdx = AppendMaterial(
            "Foliage", asset.LeafMaps, /*alphaMask=*/!asset.MatParams.IsRock,
            asset.MatParams.AlphaCutoff, /*doubleSided=*/true,
            bin, bufferViews, images, textures, materials);
        AppendPrimitive(asset.Foliage, matIdx, asset.MatParams.HasVertexColorsFoliage,
                        bin, bufferViews, accessors, primitives);
    }

    nlohmann::json clip;
    if (asset.Kind == "stylized" && !hasCut &&
        asset.Wood.TexCoords1.size() == asset.Wood.Vertices.size() * 2 &&
        asset.Foliage.TexCoords1.size() == asset.Foliage.Vertices.size() * 2)
    {
        if (hasWood)
            AppendBreeze(asset.Wood, asset, asset.MatParams.FixedBase, bin, bufferViews, accessors, primitives[0]);
        if (hasFoliage)
            AppendBreeze(asset.Foliage, asset, false, bin, bufferViews, accessors, primitives.back());
        clip = BreezeClip(asset.MatParams.PixelArt, bin, bufferViews, accessors);
    }
    AppendPadding4(bin, 0u);

    const std::string meshName = asset.Species.empty() ? "TreeGeneratorAsset" : asset.Species;
    nlohmann::json gltf = {
        {"asset", {{"version", "2.0"}, {"generator", "Lucia Tree Generator"}}},
        {"scene", 0},
        {"scenes", nlohmann::json::array({{{"nodes", {0}}}})},
        {"nodes", nlohmann::json::array({{{"mesh", 0}, {"name", meshName}}})},
        {"meshes", nlohmann::json::array({{{"name", meshName}, {"primitives", std::move(primitives)}}})},
        {"samplers", nlohmann::json::array({
                         {{"magFilter", 9729}, {"minFilter", 9987}, {"wrapS", 10497}, {"wrapT", 10497}},
                         {{"magFilter", 9729}, {"minFilter", 9987}, {"wrapS", 33071}, {"wrapT", 33071}},
                     })},
        {"materials", std::move(materials)},
        {"buffers", nlohmann::json::array({{{"byteLength", bin.size()}}})},
        {"bufferViews", std::move(bufferViews)},
        {"accessors", std::move(accessors)},
    };
    if (!clip.is_null())
    {
        gltf["animations"].push_back(std::move(clip));
        gltf["meshes"][0]["weights"] = {0, 0, 0, 0};
        // Convert the left-handed scene frame to the right-handed export frame once.
        gltf["nodes"][0]["scale"] = {1, 1, -1};
    }
    if (asset.MatParams.PixelArt)
    {
        for (auto& sampler : gltf["samplers"])
        {
            sampler["magFilter"] = 9728;
            sampler["minFilter"] = 9728;
        }
    }
    if (asset.MatParams.Unlit)
    {
        gltf["extensionsUsed"] = {"KHR_materials_unlit"};
        for (auto& material : gltf["materials"])
            material["extensions"]["KHR_materials_unlit"] = nlohmann::json::object();
    }
    if (!images.empty())
        gltf["images"] = std::move(images);
    if (!textures.empty())
        gltf["textures"] = std::move(textures);

    std::string jsonStr = gltf.dump();
    std::vector<uint8_t> jsonBytes(jsonStr.begin(), jsonStr.end());
    AppendPadding4(jsonBytes, static_cast<uint8_t>(' '));

    const uint32_t totalLength =
        12u + 8u + static_cast<uint32_t>(jsonBytes.size()) + 8u + static_cast<uint32_t>(bin.size());

    std::error_code ec;
    if (outputPath.has_parent_path())
        std::filesystem::create_directories(outputPath.parent_path(), ec);

    std::filesystem::path tmpPath = outputPath;
    tmpPath += ".tmp";
    {
        std::ofstream file(tmpPath, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
        {
            if (outError)
                *outError = "Failed to open temporary GLB path: " + tmpPath.string();
            return false;
        }
        auto writeU32 = [&](uint32_t v) { file.write(reinterpret_cast<const char*>(&v), 4); };
        writeU32(0x46546C67u);
        writeU32(2u);
        writeU32(totalLength);
        writeU32(static_cast<uint32_t>(jsonBytes.size()));
        writeU32(0x4E4F534Au);
        file.write(reinterpret_cast<const char*>(jsonBytes.data()),
                   static_cast<std::streamsize>(jsonBytes.size()));
        writeU32(static_cast<uint32_t>(bin.size()));
        writeU32(0x004E4942u);
        file.write(reinterpret_cast<const char*>(bin.data()),
                   static_cast<std::streamsize>(bin.size()));
        if (!file.good())
        {
            if (outError)
                *outError = "Write error while saving GLB: " + tmpPath.string();
            file.close();
            std::filesystem::remove(tmpPath, ec);
            return false;
        }
    }

    std::filesystem::rename(tmpPath, outputPath, ec);
    if (ec)
    {
        std::filesystem::remove(outputPath, ec);
        ec.clear();
        std::filesystem::rename(tmpPath, outputPath, ec);
        if (ec)
        {
            if (outError)
                *outError = "Failed to finalize GLB at " + outputPath.string() + ": " + ec.message();
            std::filesystem::remove(tmpPath, ec);
            return false;
        }
    }
    return true;
}

} // namespace GameEngine::ProcThreeTree
