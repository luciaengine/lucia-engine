#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Assets
{

struct BundleEntryInput
{
    std::string VirtualPath;
    std::vector<uint8> Bytes;
};

struct BundleManifest
{
    std::string BundleId;
    uint32 BuildNumber = 1;
    std::vector<std::string> Dependencies;
    std::vector<std::string> EntryPaths;
};

struct MountedBundle
{
    BundleManifest Manifest;
    std::string PayloadSha256Hex;
    FlatMap<std::string, std::vector<uint8>> Entries;
};

/// Packs and unpacks `.lbundle` content archives with zlib compression and SHA-256 tamper verification.
class ContentBundleCodec
{
  public:
    static constexpr uint32 kMagic = 0x4C424E44u; // 'LBND'
    static constexpr uint32 kFormatVersion = 1u;

    static bool Pack(const BundleManifest& manifest,
                     const std::vector<BundleEntryInput>& entries,
                     std::vector<uint8>& outArchiveBytes,
                     std::string* outError = nullptr);

    static bool Unpack(const std::vector<uint8>& archiveBytes,
                       MountedBundle& outBundle,
                       std::string* outError = nullptr);
};

/// Tracks bundle startup failures; automatically quarantines a bundle after two consecutive crashes.
class BundleCrashGuard
{
  public:
    static constexpr int32 kStrikeLimit = 2;

    void BeginStartup(std::string_view bundleId);
    void MarkStartupSucceeded(std::string_view bundleId);
    bool IsQuarantined(std::string_view bundleId) const;
    int32 StrikeCount(std::string_view bundleId) const;
    void ResetQuarantine(std::string_view bundleId);

  private:
    FlatMap<std::string, int32> m_Strikes;
};

/// Resolves mounted bundle precedence (newest BuildNumber wins regardless of mount order).
class ContentBundleRegistry
{
  public:
    bool Mount(MountedBundle bundle, BundleCrashGuard* crashGuard = nullptr);
    void Unmount(std::string_view bundleId);

    /// Looks up a virtual asset path across all mounted bundles, returning the copy from the highest BuildNumber.
    const std::vector<uint8>* ResolveAsset(std::string_view virtualPath) const;

    /// Returns true if every dependency of `bundleId` is currently mounted.
    bool AreDependenciesSatisfied(std::string_view bundleId) const;

  private:
    std::vector<MountedBundle> m_Bundles;
};

} // namespace GameEngine::Assets
