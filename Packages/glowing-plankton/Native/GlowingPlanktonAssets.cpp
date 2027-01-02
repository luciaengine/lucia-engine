// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../Licenses/LICENSE.txt.
#include "GlowingPlanktonAssets.h"

#include "Image/Decode.h"
#include "Logger/Logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace GameEngine::GlowingPlankton
{
namespace
{

constexpr float kDom = 12.0f;
constexpr float kDomCx = 0.0f;
constexpr float kDomCz = -5.2f;

bool ReadAllBytes(const std::filesystem::path& path, std::vector<std::uint8_t>& out)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    const auto size = file.tellg();
    if (size <= 0)
        return false;
    out.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), size));
}

bool LoadRgbaImage(const std::filesystem::path& path,
                   bool flipY,
                   RgbaImageData& out,
                   std::string* outError)
{
    std::vector<std::uint8_t> bytes;
    if (!ReadAllBytes(path, bytes))
    {
        if (outError)
            *outError = "Failed to read image file: " + path.string();
        return false;
    }

    const Image::Image8 decoded =
        Image::Decode8(bytes, path.filename().string(), Image::DecodeChannels::Rgba);
    if (!decoded.Valid)
    {
        if (outError)
            *outError = "Failed to decode image file: " + path.string();
        return false;
    }

    out.Width = static_cast<std::uint32_t>(decoded.Width);
    out.Height = static_cast<std::uint32_t>(decoded.Height);
    out.Pixels.assign(decoded.Pixels.begin(), decoded.Pixels.end());

    if (flipY && out.Height > 1u)
    {
        const std::size_t rowBytes = static_cast<std::size_t>(out.Width) * 4u;
        std::vector<std::uint8_t> tmp(rowBytes);
        for (std::uint32_t y = 0u; y < out.Height / 2u; ++y)
        {
            std::uint8_t* a = out.Pixels.data() + static_cast<std::size_t>(y) * rowBytes;
            std::uint8_t* b = out.Pixels.data() + static_cast<std::size_t>(out.Height - 1u - y) * rowBytes;
            std::memcpy(tmp.data(), a, rowBytes);
            std::memcpy(a, b, rowBytes);
            std::memcpy(b, tmp.data(), rowBytes);
        }
    }
    return true;
}

float Snorm16ToFloat(std::int16_t v) noexcept
{
    return std::max(-1.0f, static_cast<float>(v) / 32767.0f);
}

} // namespace

float PlanktonAssetBundle::SampleShore(float x, float z) const noexcept
{
    if (!Shore.Valid())
        return -0.6f;
    const std::int32_t w = static_cast<std::int32_t>(Shore.Width);
    const std::int32_t h = static_cast<std::int32_t>(Shore.Height);
    const std::int32_t i = static_cast<std::int32_t>(std::floor(((x - kDomCx) / kDom + 0.5f) * static_cast<float>(w)));
    const std::int32_t j = static_cast<std::int32_t>(std::floor(((z - kDomCz) / kDom + 0.5f) * static_cast<float>(h)));
    if (i < 0 || j < 0 || i >= w || j >= h)
        return -0.6f;
    const std::size_t idx = (static_cast<std::size_t>(j) * Shore.Width + static_cast<std::size_t>(i)) * 4u;
    return (static_cast<float>(Shore.Pixels[idx]) / 255.0f - 0.5f) * 1.2f;
}

std::filesystem::path ResolveDataDirectory()
{
    std::vector<std::filesystem::path> candidates;
    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec)
    {
        candidates.push_back(cwd / "Assets/Packages/glowing-plankton/Data");
        candidates.push_back(cwd / "Packages/glowing-plankton/Assets/Data");
        candidates.push_back(cwd / "glowing-plankton/Assets/Data");
    }
#if defined(GE_GLOWING_PLANKTON_DATA_DIR)
    candidates.push_back(std::filesystem::path(GE_GLOWING_PLANKTON_DATA_DIR));
#endif
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "rocks.json", ec) &&
            std::filesystem::exists(candidate / "rocks.bin", ec))
        {
            return candidate;
        }
    }
    return {};
}

bool LoadAssetBundle(PlanktonAssetBundle& outBundle, std::string* outError)
{
    const std::filesystem::path dir = ResolveDataDirectory();
    if (dir.empty())
    {
        if (outError)
            *outError = "Could not locate Glowing Plankton data directory (rocks.json / rocks.bin).";
        return false;
    }
    return LoadAssetBundleFromDir(dir, outBundle, outError);
}

bool LoadAssetBundleFromDir(const std::filesystem::path& dataDir,
                            PlanktonAssetBundle& outBundle,
                            std::string* outError)
{
    outBundle = {};

    // 1. rocks.json
    std::vector<std::uint8_t> metaBytes;
    if (!ReadAllBytes(dataDir / "rocks.json", metaBytes))
    {
        if (outError)
            *outError = "Failed to read rocks.json from " + dataDir.string();
        return false;
    }
    const nlohmann::json meta = nlohmann::json::parse(metaBytes.begin(), metaBytes.end(), nullptr, false);
    if (meta.is_discarded() || !meta.contains("vbytes") || !meta.contains("nidx") || !meta.contains("parts"))
    {
        if (outError)
            *outError = "Invalid rocks.json metadata";
        return false;
    }
    const std::size_t vbytes = meta.at("vbytes").get<std::size_t>();
    const std::size_t nidx = meta.at("nidx").get<std::size_t>();
    if (vbytes % 20u != 0u)
    {
        if (outError)
            *outError = "Unexpected rock vertex stride in rocks.json";
        return false;
    }

    // 2. rocks.bin
    std::vector<std::uint8_t> rockBytes;
    if (!ReadAllBytes(dataDir / "rocks.bin", rockBytes) || rockBytes.size() < vbytes + nidx * 4u)
    {
        if (outError)
            *outError = "Failed to read valid rocks.bin";
        return false;
    }
    const std::size_t vertCount = vbytes / 20u;
    outBundle.RockVertices.resize(vertCount);
    for (std::size_t i = 0u; i < vertCount; ++i)
    {
        std::int16_t raw[10]{};
        std::memcpy(raw, rockBytes.data() + i * 20u, 20u);
        RockVertex& v = outBundle.RockVertices[i];
        v.px = Snorm16ToFloat(raw[0]);
        v.py = Snorm16ToFloat(raw[1]);
        v.pz = Snorm16ToFloat(raw[2]);
        v.ao = Snorm16ToFloat(raw[3]);
        v.nx = Snorm16ToFloat(raw[4]);
        v.ny = Snorm16ToFloat(raw[5]);
        v.nz = Snorm16ToFloat(raw[6]);
        v.nw = Snorm16ToFloat(raw[7]);
        v.u = Snorm16ToFloat(raw[8]);
        v.v = Snorm16ToFloat(raw[9]);
    }
    outBundle.RockIndices.resize(nidx);
    std::memcpy(outBundle.RockIndices.data(), rockBytes.data() + vbytes, nidx * 4u);

    for (const auto& partJson : meta.at("parts"))
    {
        RockPart part{};
        part.Name = partJson.at("name").get<std::string>();
        part.StartIndex = partJson.at("start").get<std::uint32_t>();
        part.IndexCount = partJson.at("count").get<std::uint32_t>();
        outBundle.RockParts.push_back(std::move(part));
    }

    // 3. stars.bin
    std::vector<std::uint8_t> starBytes;
    if (!ReadAllBytes(dataDir / "stars.bin", starBytes) || starBytes.size() % 28u != 0u)
    {
        if (outError)
            *outError = "Failed to read valid stars.bin";
        return false;
    }
    const std::size_t starCount = starBytes.size() / 28u;
    outBundle.Stars.resize(starCount);
    std::memcpy(outBundle.Stars.data(), starBytes.data(), starCount * sizeof(StarVertex));

    // 4. Shared textures (milky.jpg flipped vertically per upstream photo(A.milky, { flip: true })).
    if (!LoadRgbaImage(dataDir / "shore.png", false, outBundle.Shore, outError) ||
        !LoadRgbaImage(dataDir / "milky.jpg", true, outBundle.Milky, outError) ||
        !LoadRgbaImage(dataDir / "peb_d.jpg", false, outBundle.PebDiffuse, outError) ||
        !LoadRgbaImage(dataDir / "peb_n.jpg", false, outBundle.PebNormal, outError))
    {
        return false;
    }

    // 5. Per-rock diffuse/normal pairs
    outBundle.RockDiffuse.resize(outBundle.RockParts.size());
    outBundle.RockNormal.resize(outBundle.RockParts.size());
    for (std::size_t i = 0u; i < outBundle.RockParts.size(); ++i)
    {
        const std::string& name = outBundle.RockParts[i].Name;
        if (!LoadRgbaImage(dataDir / (name + "_d.jpg"), false, outBundle.RockDiffuse[i], outError) ||
            !LoadRgbaImage(dataDir / (name + "_n.jpg"), false, outBundle.RockNormal[i], outError))
        {
            return false;
        }
    }

    Logger::Log::Info("[GlowingPlankton] Loaded assets: {} rock verts, {} indices, {} stars from {}",
                      outBundle.RockVertices.size(), outBundle.RockIndices.size(),
                      outBundle.Stars.size(), dataDir.string());
    return true;
}

} // namespace GameEngine::GlowingPlankton
