#pragma once

#include "KimodoConstraintSolver.h"
#include "KimodoMotionComponent.h"
#include "KimodoSkeletonMap.h"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace GameEngine::KimodoMotion
{

/// Configuration for connecting to an optional external user-run motion inference server.
struct KimodoRemoteEndpointConfig
{
    std::string EndpointUrl;
    uint32 TimeoutMs = 15000u;
    bool Enabled = false;
    KimodoSkeletonKind SkeletonKind = KimodoSkeletonKind::Soma;
    bool Core30Only = true;
};

/// Exports a synthesized KimodoMotionClip as a standards-compliant BVH ASCII file string.
bool ExportKimodoMotionToBvh(const KimodoMotionClip& clip, std::string& outBvh);

/// Exports a synthesized KimodoMotionClip to BVH with optional canonical standard T-pose rest offsets.
bool ExportKimodoMotionToBvh(const KimodoMotionClip& clip, bool standardTPose, std::string& outBvh);

/// Parses a BVH ASCII clip back into a KimodoMotionClip.
bool ParseKimodoMotionFromBvh(std::string_view bvh,
                              KimodoMotionClip& outClip,
                              std::string* outError = nullptr);

/// Serializes a KimodoMotionRequest to JSON suitable for an external motion backend.
std::string SerializeKimodoRequestJson(const KimodoMotionRequest& request);

/// Parses a serialized KimodoMotionRequest JSON document.
bool ParseKimodoRequestJson(std::string_view json,
                            KimodoMotionRequest& outRequest,
                            std::string* outError = nullptr);

/// Serializes a synthesized KimodoMotionClip response to JSON.
std::string SerializeKimodoResponseJson(const KimodoMotionClip& clip);

/// Parses a KimodoMotionClip JSON response emitted by an external server or local export.
bool ParseKimodoResponseJson(std::string_view json,
                             KimodoMotionClip& outClip,
                             std::string* outError = nullptr);

/// Serializes all authored constraints and constraint options on `comp` to JSON.
std::string SerializeKimodoConstraintsJson(const Components::KimodoMotion& comp);

/// Loads authored constraints and constraint options from JSON onto `outComp`.
bool ParseKimodoConstraintsJson(std::string_view json,
                                Components::KimodoMotion& outComp,
                                std::string* outError = nullptr);

/// Resolves a sanitized export file path inside `exportDir` with the requested extension.
std::filesystem::path ResolveKimodoExportPath(const std::filesystem::path& exportDir,
                                              std::string_view name,
                                              std::string_view defaultStem,
                                              std::string_view extension);

/// Saves `clip` to disk as BVH or JSON.
bool SaveKimodoMotionFile(const KimodoMotionClip& clip,
                          const std::filesystem::path& path,
                          KimodoMotionExportFormat format,
                          bool standardTPoseBvh,
                          std::string* outError = nullptr);

/// Loads a motion clip from a BVH or JSON file on disk.
bool LoadKimodoMotionFile(const std::filesystem::path& path,
                          KimodoMotionClip& outClip,
                          std::string* outError = nullptr);

/// Saves authored constraints from `comp` to a JSON file on disk.
bool SaveKimodoConstraintsFile(const Components::KimodoMotion& comp,
                               const std::filesystem::path& path,
                               std::string* outError = nullptr);

/// Loads authored constraints from a JSON file on disk onto `outComp`.
bool LoadKimodoConstraintsFile(const std::filesystem::path& path,
                               Components::KimodoMotion& outComp,
                               std::string* outError = nullptr);

/// Adapter exposing a synthesized KimodoMotionClip through IKimodoMotionProvider.
class ClipKimodoMotionProvider final : public IKimodoMotionProvider
{
  public:
    explicit ClipKimodoMotionProvider(KimodoMotionClip clip = {});

    void SetClip(KimodoMotionClip clip);
    const KimodoMotionClip& GetClip() const { return m_Clip; }

    KimodoSkeletonKind GetSkeletonKind() const override { return m_Clip.SkeletonKind; }
    bool EvaluateFrame(float timeSeconds, KimodoJointFrame& outFrame) const override;

  private:
    KimodoMotionClip m_Clip;
};

/// Pluggable external inference client seam with clean-room local synthesis fallback.
/// No external neural weights or runtime binaries are bundled.
class RemoteKimodoMotionProvider final : public IKimodoMotionProvider
{
  public:
    using TransportFn = std::function<bool(const std::string& endpointUrl,
                                           const std::string& requestJson,
                                           std::string& outResponseJson,
                                           std::string& outError)>;

    explicit RemoteKimodoMotionProvider(KimodoRemoteEndpointConfig config = {});

    void SetConfig(KimodoRemoteEndpointConfig config) { m_Config = std::move(config); }
    const KimodoRemoteEndpointConfig& GetConfig() const { return m_Config; }

    void SetTransport(TransportFn transport) { m_Transport = std::move(transport); }

    /// Requests a motion clip from the configured external transport when enabled,
    /// otherwise falls back cleanly to local two-stage kinematic synthesis.
    bool GenerateClip(const KimodoMotionRequest& request,
                      KimodoMotionClip& outClip,
                      std::string* outError = nullptr);

    KimodoSkeletonKind GetSkeletonKind() const override { return m_Config.SkeletonKind; }
    bool EvaluateFrame(float timeSeconds, KimodoJointFrame& outFrame) const override;

    bool UsedRemoteLastCall() const { return m_UsedRemoteLastCall; }

  private:
    KimodoRemoteEndpointConfig m_Config;
    TransportFn m_Transport;
    KimodoMotionClip m_CachedClip;
    bool m_UsedRemoteLastCall = false;
};

} // namespace GameEngine::KimodoMotion
