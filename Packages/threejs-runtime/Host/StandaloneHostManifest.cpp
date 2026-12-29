#include "StandaloneHostManifest.h"

#include "Types/FlatSet.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

#include <nlohmann/json.hpp>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

bool ValidateContainedRegularFile(const std::filesystem::path& canonicalRoot,
                                  std::string_view relativePath,
                                  std::string_view label,
                                  std::string& outError)
{
    if (!IsSafeBundleRelativePath(relativePath))
    {
        outError = std::string(label) + " path is unsafe or escapes the bundle root: '" +
                   std::string(relativePath) + "'.";
        return false;
    }

    const std::optional<std::filesystem::path> relativeFsPath = PathFromUtf8IfValid(relativePath);
    if (!relativeFsPath.has_value())
    {
        outError = std::string(label) + " path is not valid UTF-8: '" + std::string(relativePath) + "'.";
        return false;
    }

    std::error_code fsError;
    const std::filesystem::path resolved = std::filesystem::weakly_canonical(canonicalRoot / *relativeFsPath, fsError);
    if (fsError)
    {
        outError = "Could not resolve " + std::string(label) + " path '" + std::string(relativePath) +
                   "': " + fsError.message();
        return false;
    }
    if (RelativePathUnderRoot(resolved, canonicalRoot).empty())
    {
        outError = std::string(label) + " path escapes the bundle root after resolution: '" +
                   std::string(relativePath) + "'.";
        return false;
    }
    if (!std::filesystem::is_regular_file(resolved, fsError) || fsError)
    {
        outError = std::string(label) + " file is missing or not a regular file: '" +
                   std::string(relativePath) + "'.";
        return false;
    }
    return true;
}

bool ParseManifestDimension(const nlohmann::json& document,
                            const char* fieldName,
                            uint32_t& outDimension,
                            std::string& outError)
{
    if (!document.contains(fieldName))
        return true;

    const nlohmann::json& field = document[fieldName];
    if (!field.is_number_unsigned())
    {
        outError = "Manifest field '" + std::string(fieldName) + "' must be an unsigned integer.";
        return false;
    }
    const uint64_t dimension = field.get<uint64_t>();
    if (dimension < StandaloneHostOptions::kMinViewportDimension ||
        dimension > StandaloneHostOptions::kMaxViewportDimension)
    {
        outError = "Manifest field '" + std::string(fieldName) + "' is out of range [" +
                   std::to_string(StandaloneHostOptions::kMinViewportDimension) + ", " +
                   std::to_string(StandaloneHostOptions::kMaxViewportDimension) + "].";
        return false;
    }
    outDimension = static_cast<uint32_t>(dimension);
    return true;
}

} // namespace

bool IsSafeBundleRelativePath(std::string_view relativePath)
{
    if (!IsContainedRelativePath(relativePath))
        return false;
    if (ContainsIgnoreCase(relativePath, "%2e") ||
        ContainsIgnoreCase(relativePath, "%2f") ||
        ContainsIgnoreCase(relativePath, "%5c"))
    {
        return false;
    }
    return true;
}

bool LoadStandaloneHostManifestFromJson(std::string_view jsonText,
                                        StandaloneHostManifest& outManifest,
                                        std::string& outError)
{
    outError.clear();
    const nlohmann::json document = nlohmann::json::parse(jsonText.begin(), jsonText.end(), nullptr, false);
    if (document.is_discarded() || !document.is_object())
    {
        outError = "Bundle manifest must be a valid JSON object.";
        return false;
    }

    StandaloneHostManifest parsed{};
    if (document.contains("schemaVersion"))
    {
        const nlohmann::json& versionField = document["schemaVersion"];
        if (!versionField.is_number_unsigned())
        {
            outError = "Manifest field 'schemaVersion' must be an unsigned integer.";
            return false;
        }
        parsed.SchemaVersion = versionField.get<uint32_t>();
        if (parsed.SchemaVersion != StandaloneHostManifest::kSupportedSchemaVersion)
        {
            outError = "Unsupported manifest schemaVersion " + std::to_string(parsed.SchemaVersion) +
                       " (expected " + std::to_string(StandaloneHostManifest::kSupportedSchemaVersion) + ").";
            return false;
        }
    }

    if (!document.contains("entry") || !document["entry"].is_string())
    {
        outError = "Manifest field 'entry' is required and must be a string.";
        return false;
    }
    parsed.Entry = document["entry"].get<std::string>();
    if (!IsSafeBundleRelativePath(parsed.Entry))
    {
        outError = "Manifest field 'entry' contains an unsafe path: '" + parsed.Entry + "'.";
        return false;
    }

    if (document.contains("title"))
    {
        if (!document["title"].is_string())
        {
            outError = "Manifest field 'title' must be a string.";
            return false;
        }
        parsed.Title = document["title"].get<std::string>();
    }

    if (document.contains("renderer"))
    {
        if (!document["renderer"].is_string())
        {
            outError = "Manifest field 'renderer' must be a string.";
            return false;
        }
        const std::string rendererText = document["renderer"].get<std::string>();
        if (!ParseHostRendererMode(rendererText, parsed.DefaultRenderer))
        {
            outError = "Manifest field 'renderer' must be 'webgpu' or 'pathtrace', got '" +
                       rendererText + "'.";
            return false;
        }
    }

    if (!ParseManifestDimension(document, "width", parsed.Width, outError) ||
        !ParseManifestDimension(document, "height", parsed.Height, outError))
    {
        return false;
    }

    if (document.contains("assets"))
    {
        const nlohmann::json& assetsField = document["assets"];
        if (!assetsField.is_array())
        {
            outError = "Manifest field 'assets' must be an array of relative path strings.";
            return false;
        }
        FlatSet<std::string> seenAssets;
        parsed.Assets.reserve(assetsField.size());
        for (const nlohmann::json& assetEntry : assetsField)
        {
            if (!assetEntry.is_string())
            {
                outError = "Every entry in manifest field 'assets' must be a string.";
                return false;
            }
            const std::string assetPath = assetEntry.get<std::string>();
            if (!IsSafeBundleRelativePath(assetPath))
            {
                outError = "Manifest asset path is unsafe or escapes the bundle root: '" + assetPath + "'.";
                return false;
            }
            if (!seenAssets.Insert(assetPath))
            {
                outError = "Manifest contains duplicate asset path: '" + assetPath + "'.";
                return false;
            }
            parsed.Assets.push_back(assetPath);
        }
    }

    if (document.contains("pathTracing"))
    {
        const nlohmann::json& pt = document["pathTracing"];
        if (!pt.is_object())
        {
            outError = "Manifest field 'pathTracing' must be an object.";
            return false;
        }
        parsed.PathTracing.HasConfig = true;
        if (pt.contains("enabled") && pt["enabled"].is_boolean())
            parsed.PathTracing.Enabled = pt["enabled"].get<bool>();
        if (pt.contains("maxBounces") && pt["maxBounces"].is_number_unsigned())
            parsed.PathTracing.MaxBounces = std::clamp(pt["maxBounces"].get<uint32_t>(), 1u, 12u);
        if (pt.contains("samplesPerPixel") && pt["samplesPerPixel"].is_number_unsigned())
            parsed.PathTracing.SamplesPerPixel = std::clamp(pt["samplesPerPixel"].get<uint32_t>(), 1u, 16u);
        if (pt.contains("accumulate") && pt["accumulate"].is_boolean())
            parsed.PathTracing.Accumulate = pt["accumulate"].get<bool>();
        if (pt.contains("denoise") && pt["denoise"].is_boolean())
            parsed.PathTracing.Denoise = pt["denoise"].get<bool>();
        if (pt.contains("denoiseStrength") && pt["denoiseStrength"].is_number())
            parsed.PathTracing.DenoiseStrength = std::clamp(pt["denoiseStrength"].get<float>(), 0.0f, 2.0f);
        if (pt.contains("denoiseIterations") && pt["denoiseIterations"].is_number_unsigned())
            parsed.PathTracing.DenoiseIterations = std::clamp(pt["denoiseIterations"].get<uint32_t>(), 1u, 5u);
        if (pt.contains("skyIntensity") && pt["skyIntensity"].is_number())
            parsed.PathTracing.SkyIntensity = std::clamp(pt["skyIntensity"].get<float>(), 0.05f, 16.0f);
        if (pt.contains("radianceClamp") && pt["radianceClamp"].is_number())
            parsed.PathTracing.RadianceClamp = std::clamp(pt["radianceClamp"].get<float>(), 1.0f, 256.0f);
        if (pt.contains("exposure") && pt["exposure"].is_number())
            parsed.PathTracing.Exposure = std::clamp(pt["exposure"].get<float>(), 0.05f, 32.0f);
    }

    outManifest = std::move(parsed);
    return true;
}

bool LoadStandaloneHostManifest(const std::filesystem::path& manifestPath,
                                StandaloneHostManifest& outManifest,
                                std::string& outError)
{
    outError.clear();
    std::error_code fsError;
    if (!std::filesystem::is_regular_file(manifestPath, fsError) || fsError)
    {
        outError = "Bundle manifest file does not exist: '" + PathToUtf8(manifestPath) + "'.";
        return false;
    }

    std::ifstream input(manifestPath, std::ios::binary);
    if (!input)
    {
        outError = "Failed to open bundle manifest: '" + PathToUtf8(manifestPath) + "'.";
        return false;
    }

    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input.good() && !input.eof())
    {
        outError = "Failed to read bundle manifest: '" + PathToUtf8(manifestPath) + "'.";
        return false;
    }

    return LoadStandaloneHostManifestFromJson(buffer.str(), outManifest, outError);
}

bool ValidateStandaloneHostManifestFiles(const std::filesystem::path& bundleRoot,
                                         const StandaloneHostManifest& manifest,
                                         std::string& outError)
{
    outError.clear();
    std::error_code fsError;
    if (!std::filesystem::is_directory(bundleRoot, fsError) || fsError)
    {
        outError = "Bundle root directory does not exist: '" + PathToUtf8(bundleRoot) + "'.";
        return false;
    }

    const std::filesystem::path canonicalRoot = std::filesystem::weakly_canonical(bundleRoot, fsError);
    if (fsError)
    {
        outError = "Could not canonicalize bundle root '" + PathToUtf8(bundleRoot) + "': " + fsError.message();
        return false;
    }

    if (!ValidateContainedRegularFile(canonicalRoot, manifest.Entry, "Manifest entry", outError))
        return false;

    for (const std::string& assetPath : manifest.Assets)
    {
        if (!ValidateContainedRegularFile(canonicalRoot, assetPath, "Manifest asset", outError))
            return false;
    }
    return true;
}

std::string SerializeStandaloneHostManifest(const StandaloneHostManifest& manifest)
{
    nlohmann::ordered_json document;
    document["schemaVersion"] = manifest.SchemaVersion;
    if (!manifest.Title.empty())
        document["title"] = manifest.Title;
    document["entry"] = manifest.Entry;
    document["renderer"] = std::string(HostRendererModeToString(manifest.DefaultRenderer));
    document["width"] = manifest.Width;
    document["height"] = manifest.Height;
    document["assets"] = manifest.Assets;
    if (manifest.PathTracing.HasConfig)
    {
        nlohmann::ordered_json pt;
        pt["enabled"] = manifest.PathTracing.Enabled;
        pt["maxBounces"] = manifest.PathTracing.MaxBounces;
        pt["samplesPerPixel"] = manifest.PathTracing.SamplesPerPixel;
        pt["accumulate"] = manifest.PathTracing.Accumulate;
        pt["denoise"] = manifest.PathTracing.Denoise;
        pt["denoiseStrength"] = manifest.PathTracing.DenoiseStrength;
        pt["denoiseIterations"] = manifest.PathTracing.DenoiseIterations;
        pt["skyIntensity"] = manifest.PathTracing.SkyIntensity;
        pt["radianceClamp"] = manifest.PathTracing.RadianceClamp;
        pt["exposure"] = manifest.PathTracing.Exposure;
        document["pathTracing"] = std::move(pt);
    }
    return document.dump(2) + "\n";
}

void ApplyManifestDefaults(const StandaloneHostManifest& manifest,
                           const std::filesystem::path& bundleRoot,
                           StandaloneHostOptions& inOutOptions)
{
    if (inOutOptions.EntryScript.empty() && !manifest.Entry.empty())
        inOutOptions.EntryScript = (bundleRoot / PathFromUtf8(manifest.Entry)).lexically_normal();
    if (!inOutOptions.RendererSpecified)
        inOutOptions.Renderer = manifest.DefaultRenderer;
    if (!inOutOptions.WidthSpecified)
        inOutOptions.Width = manifest.Width;
    if (!inOutOptions.HeightSpecified)
        inOutOptions.Height = manifest.Height;
    if (!inOutOptions.TitleSpecified && !manifest.Title.empty())
        inOutOptions.Title = manifest.Title;
}

} // namespace GameEngine::ThreeJsRuntime
