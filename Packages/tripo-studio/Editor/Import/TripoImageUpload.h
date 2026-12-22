#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::TripoStudio
{
class TripoConnection;

/// The result of uploading a local project image to Tripo Studio.
struct ImageUploadResult
{
    /// The token, asset id, upload id, or object key returned by Tripo Studio.
    std::string ReferenceKey;
    std::string ReferenceValue;
    std::string Error;
};

/// Uploads a local PNG, JPEG, or WebP image to Tripo Studio via its MCP upload-grant tool and a
/// binary HTTP PUT to the signed URL. The Tripo OAuth token is never sent to the upload URL.
class TripoImageUpload
{
public:
    /// Uploads `imagePath` using the tool schemas in `tools` (the array returned by `tools/list`).
    /// Blocks on the network: call from a blocking job.
    static ImageUploadResult Run(TripoConnection& connection,
                                 const std::filesystem::path& imagePath,
                                 const nlohmann::json& tools,
                                 const std::atomic<bool>& cancel);

    /// Validates that `uploadUrl` is HTTPS, or loopback HTTP only when `serverUrl` is itself
    /// loopback (for local tests).
    static bool IsAllowedUploadUrl(std::string_view uploadUrl, std::string_view serverUrl);
};
} // namespace GameEngine::TripoStudio
