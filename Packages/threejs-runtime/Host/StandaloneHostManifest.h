#pragma once

#include "StandaloneHostOptions.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

/// Parsed bundle manifest consumed by the standalone native Three.js host.
struct StandaloneHostManifest
{
    static constexpr uint32_t kSupportedSchemaVersion = 1u;
    static constexpr std::string_view kDefaultManifestFileName = "manifest.json";

    uint32_t SchemaVersion = kSupportedSchemaVersion;
    std::string Title;
    std::string Entry;
    HostRendererMode DefaultRenderer = HostRendererMode::WebGpu;
    uint32_t Width = StandaloneHostOptions::kDefaultWidth;
    uint32_t Height = StandaloneHostOptions::kDefaultHeight;
    std::vector<std::string> Assets;
};

/// Returns true when `relativePath` is a safe '/'-separated relative path confined to a bundle root.
bool IsSafeBundleRelativePath(std::string_view relativePath);

/// Parses and validates a bundle manifest from UTF-8 JSON text.
bool LoadStandaloneHostManifestFromJson(std::string_view jsonText,
                                        StandaloneHostManifest& outManifest,
                                        std::string& outError);

/// Reads, parses, and validates a bundle manifest file from disk.
bool LoadStandaloneHostManifest(const std::filesystem::path& manifestPath,
                                StandaloneHostManifest& outManifest,
                                std::string& outError);

/// Validates that the manifest entry and all asset entries stay inside `bundleRoot` and exist as regular files.
bool ValidateStandaloneHostManifestFiles(const std::filesystem::path& bundleRoot,
                                         const StandaloneHostManifest& manifest,
                                         std::string& outError);

/// Serializes a validated manifest structure to formatted JSON.
std::string SerializeStandaloneHostManifest(const StandaloneHostManifest& manifest);

/// Applies manifest defaults to `inOutOptions` for fields not explicitly set on the command line.
void ApplyManifestDefaults(const StandaloneHostManifest& manifest,
                           const std::filesystem::path& bundleRoot,
                           StandaloneHostOptions& inOutOptions);

} // namespace GameEngine::ThreeJsRuntime
