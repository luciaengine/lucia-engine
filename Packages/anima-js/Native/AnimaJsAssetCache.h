#pragma once

#include "AnimaJsTypes.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace GameEngine::AnimaJs
{

inline constexpr const char* kAnimaUpstreamRawBase =
    "https://raw.githubusercontent.com/lucia-engine/animaJS/main/";

struct AnimaDecodedTexture
{
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    std::vector<uint8_t> Rgba8;
    uint64_t ContentHash = 0u;
};

struct AnimaGlbPart
{
    std::string Part;
    std::string Side;
    std::string Role;
    float Pivot[3] = {0.0f, 0.0f, 0.0f};
    std::vector<float> Positions;
    std::vector<float> Normals;
    std::vector<float> Colors;
    std::vector<float> TexCoords;
    std::vector<uint32_t> Indices;
    uint32_t Copies = 1u;
    bool HasVertexColors = false;
    bool HasTexCoords = false;
};

struct AnimaGlbSpeciesAsset
{
    std::string SpeciesKey;
    float Span = 0.0f;
    float Foot = 0.0f;
    bool HasFoot = false;
    float Head = 0.0f;
    float HipWidth = 0.0f;
    float Roughness = 0.68f;
    float Metallic = 0.0f;
    bool DoubleSided = false;
    bool IsSculpted = false;
    uint32_t TotalVertices = 0u;
    std::vector<AnimaGlbPart> Parts;
    std::shared_ptr<const AnimaDecodedTexture> AlbedoTexture;
};

enum class AnimaAssetState : uint8_t
{
    NotRequested = 0,
    Downloading,
    Ready,
    Failed
};

struct AnimaSpeciesAssetQuery
{
    std::shared_ptr<const AnimaGlbSpeciesAsset> Asset;
    AnimaAssetState State = AnimaAssetState::NotRequested;
    std::string SourceFileName;
    std::string ErrorMessage;
};

/// Returns true for the 12 species that have sculpted textured hero GLBs in extras/sculpts/.
bool HasSculptedVariant(std::string_view speciesKey) noexcept;

/// Relative path inside lucia-engine/animaJS (e.g. "assets/insects.glb" or "assets/animals-woodlandEdge.glb").
std::string GetPackRelativePath(AnimalPack pack);

/// Relative path inside lucia-engine/animaJS (e.g. "extras/sculpts/domestic-cat.glb").
std::string GetSculptRelativePath(std::string_view speciesKey);

/// Full raw GitHub URL on lucia-engine/animaJS/main.
std::string GetPackUrl(AnimalPack pack);

/// Full raw GitHub URL on lucia-engine/animaJS/main.
std::string GetSculptUrl(std::string_view speciesKey);

/// Strict bounds-checked glTF 2.0 binary GLB parser for multi-scene animal/insect packs.
bool ParseAnimaGlbPack(
    std::span<const uint8_t> bytes,
    std::unordered_map<std::string, std::shared_ptr<AnimaGlbSpeciesAsset>>& outSpecies,
    std::string* outError = nullptr);

/// Strict bounds-checked glTF 2.0 binary GLB parser for single-species sculpted hero GLBs.
bool ParseAnimaGlbSculpt(
    std::span<const uint8_t> bytes,
    std::string_view speciesKey,
    std::shared_ptr<AnimaGlbSpeciesAsset>& outAsset,
    std::string* outError = nullptr);

/// Thread-safe persistent disk cache and bounded background downloader for animaJS GLBs.
class AnimaJsAssetCache
{
public:
    static AnimaJsAssetCache& Get();

    AnimaJsAssetCache() = default;
    ~AnimaJsAssetCache();

    AnimaJsAssetCache(const AnimaJsAssetCache&) = delete;
    AnimaJsAssetCache& operator=(const AnimaJsAssetCache&) = delete;

    std::filesystem::path GetCacheDirectory() const;
    void SetCacheDirectoryOverride(const std::filesystem::path& dir);

    /// Monotonically incremented whenever a pack or sculpt finishes loading into memory.
    uint64_t GetCacheRevision() const noexcept
    {
        return m_CacheRevision.load(std::memory_order_acquire);
    }

    /// Queries the cached asset for a species. When not cached locally and allowNetworkDownload
    /// is true, enqueues a non-blocking background download from lucia-engine/animaJS.
    AnimaSpeciesAssetQuery GetSpeciesAsset(uint16_t speciesIndex,
                                           bool preferSculpted = true,
                                           bool allowNetworkDownload = true);

    /// Polls disk cache for a file downloaded by another module (e.g. Editor triggering Runtime).
    /// Returns true if the asset transitioned to Ready in memory.
    bool PollDiskAvailability(uint16_t speciesIndex, bool preferSculpted = true);

    /// Clears any cached failure state and starts a background download.
    void RetrySpeciesDownload(uint16_t speciesIndex, bool preferSculpted = true);

    /// Synchronously downloads (if missing on disk) and parses the GLB into memory.
    /// Intended for offline tools/bakers, never the main Editor thread.
    bool DownloadAndCacheSync(uint16_t speciesIndex,
                              bool preferSculpted = true,
                              std::string* outError = nullptr);

private:
    struct FileState
    {
        AnimaAssetState State = AnimaAssetState::NotRequested;
        std::string Error;
        bool Parsed = false;
    };

    void EnsureShutdownFlag();
    std::filesystem::path GetCacheDirectoryLocked() const;
    std::filesystem::path ResolveDiskPathLocked(const std::string& relPath) const;
    bool LoadFromDiskLocked(const std::string& relPath,
                            bool isSculpt,
                            std::string_view speciesKey,
                            std::string* outError);
    void StartBackgroundDownload(const std::string& relPath,
                                 bool isSculpt,
                                 std::string speciesKey);
    void JoinWorkers();

    mutable std::mutex m_Mutex;
    std::filesystem::path m_CacheDirOverride;
    std::unordered_map<std::string, FileState> m_FileStates;
    std::unordered_map<std::string, std::shared_ptr<const AnimaGlbSpeciesAsset>> m_PackAssets;
    std::unordered_map<std::string, std::shared_ptr<const AnimaGlbSpeciesAsset>> m_SculptAssets;
    std::unordered_map<std::string, int> m_PackAssetLod;
    std::atomic<uint64_t> m_CacheRevision{1u};
    std::atomic<bool> m_Shutdown{false};
    std::atomic<uint32_t> m_ActiveWorkers{0u};
    std::atomic<uint64_t> m_TempFileSeq{0u};
    std::vector<std::thread> m_Workers;
};

} // namespace GameEngine::AnimaJs
