#pragma once

#include "Assets/RuntimeAssetMetadata.h"
#include "Assets/TextureLevelFile.h"
#include "AssetCore/Asset.h"
#include "AssetCore/NineSlice.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine {

class AssetRegistry;
class ByteBuffer;
struct AssetLoadState;
struct AssetLoadStep;

/**
 * @brief Texture format types
 */
enum class TextureFormat {
    Unknown,
    R8,
    RG8,
    RGB8,
    RGBA8,
    R16F,
    RG16F,
    RGB16F,
    RGBA16F,
    R32F,
    RG32F,
    RGB32F,
    RGBA32F,
    // GPU block-compressed payloads (4x4 blocks). sRGB-ness is carried by
    // TextureColorSpace, not the format: the GPU view format (e.g. BC7_SRGB
    // vs BC7_UNORM) is chosen at upload time. BC1/BC4 use 8 bytes/block, the
    // rest 16. Produced by the import cook (TextureCook) and by authored
    // KTX2/BasisU containers (BC7 transcode target). BC3 comes only from DDS and KTX1 files.
    BC1,
    BC3,
    BC4,
    BC5,
    BC6H,
    BC7,
    ASTC4x4,
    ETC2RGBA8,
    ASTC5x5,
    ASTC6x6,
    ASTC8x8
};

// Block edge dimension in texels for a block-compressed format; 1 for uncompressed.
constexpr uint32 TextureFormatBlockDim(TextureFormat fmt)
{
    switch (fmt)
    {
    case TextureFormat::ASTC5x5:
        return 5;
    case TextureFormat::ASTC6x6:
        return 6;
    case TextureFormat::ASTC8x8:
        return 8;
    case TextureFormat::BC1:
    case TextureFormat::BC3:
    case TextureFormat::BC4:
    case TextureFormat::BC5:
    case TextureFormat::BC6H:
    case TextureFormat::BC7:
    case TextureFormat::ASTC4x4:
    case TextureFormat::ETC2RGBA8:
        return 4;
    default:
        return 1;
    }
}

// True when the format holds GPU block-compressed blocks (not addressable as
// per-pixel channels).
inline bool IsBlockCompressedTextureFormat(TextureFormat fmt)
{
    return TextureFormatBlockDim(fmt) > 1;
}

// The bytes of one block of a block-compressed format; 0 for any other format.
constexpr uint32 TextureFormatBlockBytes(TextureFormat fmt)
{
    switch (fmt)
    {
    case TextureFormat::BC1:
    case TextureFormat::BC4:
        return 8;
    case TextureFormat::BC3:
    case TextureFormat::BC5:
    case TextureFormat::BC6H:
    case TextureFormat::BC7:
    case TextureFormat::ASTC4x4:
    case TextureFormat::ASTC5x5:
    case TextureFormat::ASTC6x6:
    case TextureFormat::ASTC8x8:
    case TextureFormat::ETC2RGBA8:
        return 16;
    default:
        return 0;
    }
}

// GPU transcode target for universal-container textures (KTX2 BasisU/UASTC).
// The renderer sets this once at device init from the device's block-compression
// caps; asset decode (worker threads) reads it when picking the libktx transcode
// format. Default RGBA32 preserves the uncompressed pipeline on devices without
// a supported compressed target and before renderer init.
enum class TextureGpuTranscodeTarget : uint8 {
    RGBA32 = 0,
    BC7,
    ASTC4x4,
    ETC2RGBA8
};

/**
 * @brief Texture color space for sRGB/Linear handling.
 *
 * This is an asset-level classification that is used when choosing
 * GPU formats (e.g. RGBA8_SRGB vs RGBA8_UNORM) and for tooling.
 *
 * - Unknown: import/editor has not classified the texture yet.
 * - SRGB:    authored in sRGB space; use *_SRGB GPU formats.
 * - Linear:  non-sRGB data; use linear/UNORM or float formats.
 */
enum class TextureColorSpace : uint8 {
    Unknown = 0,
    SRGB,
    Linear
};

// kTextureColorSpaceMetaKey overrides the extension's color-space guess: "auto", "srgb" or "linear".
// A material bind records "linear" for the session on a data texture; the texture inspector stores a
// person's choice. The upload reads it (TryGetSessionOrStoredMetaValue) to pick *_SRGB or *_UNORM.

// Shared extension default used before per-asset metadata overrides it.
TextureColorSpace GuessTextureColorSpace(const std::string& extensionLower);

// Parse a color-space meta string. Returns true and sets `out` for an explicit
// "srgb"/"linear"; returns false for "auto"/empty/unrecognized (caller keeps the guess).
bool ParseTextureColorSpaceMeta(const std::string& value, TextureColorSpace& out);

// Canonical meta string for an explicit color space ("srgb"/"linear"); "auto" for Unknown.
const char* TextureColorSpaceMetaValue(TextureColorSpace cs);

// kTextureSwizzleMetaKey stores a channel swizzle applied at upload. The value
// is a 4-character string, one source per output channel (R,G,B,A), each of:
// 'r' 'g' 'b' 'a' (source channel), '0' (zero) or '1' (one). "rgba" = identity.
// Editable in the texture inspector; useful for single-channel / repacked maps.

// Parse a swizzle string into 4 source chars (out[0..3] for R,G,B,A). Returns true
// only for a VALID, NON-identity swizzle (caller applies it); false for empty /
// "rgba" / malformed (caller leaves the texture untouched).
bool ParseTextureSwizzleMeta(const std::string& value, char out[4]);

// The NineSlice POD + NineSliceFill enum live in Assets/NineSlice.h (a small
// dependency-free header) so the UI texture cache and primitive path can use them
// without pulling in texture-format / GPU headers. The metadata key + parse/format
// helpers below bind that layout to a texture asset's AssetDatabase KV entry.

// kTextureNineSliceMetaKey stores the 9-slice layout above. Value is a compact
// versioned CSV, parsed/formatted by the
// functions below. Editable in the texture inspector; read by the UI renderer when
// the texture is used as a background image.

// Parse a 9-slice meta string into `out`. Returns true for a valid, enabled slice
// (caller applies it); false for empty / disabled / malformed (caller treats the
// texture as un-sliced). Cut values are clamped to non-decreasing order on parse.
bool ParseTextureNineSliceMeta(const std::string& value, NineSlice& out);

// Format a NineSlice into its canonical meta string (round-trips through Parse).
std::string TextureNineSliceMetaValue(const NineSlice& slice);

/**
 * @brief Texture filtering modes
 */
enum class TextureFilter {
    Nearest,
    Linear,
    NearestMipmapNearest,
    LinearMipmapNearest,
    NearestMipmapLinear,
    LinearMipmapLinear
};

/**
 * @brief Texture wrap modes
 */
enum class TextureWrap {
    Repeat,
    MirroredRepeat,
    ClampToEdge,
    ClampToBorder
};

/**
 * @brief One mip level within TextureAsset pixel data (byte range into
 * GetPixelData() plus the level's texel dimensions).
 */
struct TextureMipDesc {
    uint64 Offset = 0;
    uint64 Size = 0;
    uint32 Width = 0;
    uint32 Height = 0;
};

/// The pixels of a texture with the values that describe them, all from one payload
/// (TextureAsset::AcquirePixels). A reload does not change a value in it.
struct TexturePixels
{
    std::shared_ptr<const uint8[]> Pixels; ///< Null when the texture has none.
    uint64 DataSize = 0;                   ///< The bytes of all levels.
    uint64 Level0Bytes = 0;                ///< The bytes of level 0, which starts at byte 0.
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 Channels = 0;
    TextureFormat Format = TextureFormat::Unknown;
    TextureColorSpace ColorSpace = TextureColorSpace::Unknown;
    uint64 PayloadGeneration = 0; ///< TextureAsset::GetPayloadGeneration of this payload.
};

/**
 * @brief Texture asset implementation
 */
class TextureAsset : public Asset {
public:
    TextureAsset(const GUID& guid, const std::filesystem::path& path);
    virtual ~TextureAsset();

    /**
     * @brief Set/get the process-wide GPU transcode target for container
     * formats (KTX2). Set once by the renderer after device caps are known.
     */
    static void SetGpuTranscodeTarget(TextureGpuTranscodeTarget target, bool requireBlockAlignedBase = false);
    static TextureGpuTranscodeTarget GetGpuTranscodeTarget();

    /// Reads the base level size of the DDS, KTX1 or KTX2 file at `file` from its header. Reads at most the
    /// first 148 bytes and no texels. False when the file is none of them, when its header is damaged or
    /// cut short, or when it is a DDS or KTX1 file that does not load. Logs nothing.
    static bool ReadContainerSize(const std::filesystem::path& file, uint32& width, uint32& height);

    /** The next batch of reads of a texture load (AssetParser::NextLoadStep), from the files read so far. A cook
     * reads the source's digest (only its facts when they equal its record's), then the artifacts that digest keys,
     * and the source only on a miss; the decode gets the artifacts it adopts and the cook plan that names them. */
    static AssetLoadStep NextLoadStep(const AssetMetadata& metadata, AssetLoadState& state,
                                      const AssetRegistry& registry);

    /**
     * @brief Load texture from file
     */
    bool Load() override;

    /**
     * @brief Load texture from memory data (for async loading)
     */
    bool LoadFromData(std::span<const uint8> data) override;

    /**
     * @brief Unload texture from memory
     */
    void Unload() override;

    /**
     * @brief Textures hot-reload through the async pipeline: decode on a
     * worker, adopt the decoded payload in place on the main thread.
     */
    bool SupportsAsyncReload() const override { return true; }

    /**
     * @brief Get texture width
     */
    uint32 GetWidth() const { return m_Width; }

    /**
     * @brief Get texture height
     */
    uint32 GetHeight() const { return m_Height; }

    /**
     * @brief Get number of channels
     */
    uint32 GetChannels() const { return m_Channels; }

    /**
     * @brief Get texture format
     */
    TextureFormat GetFormat() const { return m_Format; }

	    /**
	     * @brief Get texture color space (sRGB vs Linear).
	     */
	    TextureColorSpace GetColorSpace() const { return m_ColorSpace; }


    /**
     * @brief Get raw pixel data
     */
    const uint8* GetPixelData() const { return m_PixelData.get(); }

    /// The pixels of GetPixelData() with their dimensions and format, from one payload. The pixels
    /// are valid while the caller holds them. After ReleaseLevelPixels, they are the pixels of
    /// another holder, or a blocking read of GetLevelFile() gives them. Any thread.
    TexturePixels AcquirePixels() const;

    /**
     * @brief Get data size in bytes
     */
    uint64 GetDataSize() const { return m_DataSize; }

    /**
     * @brief Check if texture has mipmaps
     */
    bool HasMipmaps() const { return m_HasMipmaps; }

    /**
     * @brief Get number of mipmap levels
     */
    uint32 GetMipmapLevels() const { return m_MipmapLevels; }

    /**
     * @brief Per-mip byte ranges into GetPixelData(). Non-empty only for
     * container formats that author mip chains (KTX2, DDS); level 0 first.
     */
    const std::vector<TextureMipDesc>& GetMipChain() const { return m_MipChain; }

    /**
     * @brief True when GetPixelData() holds GPU block-compressed blocks
     * (not addressable as per-pixel channels).
     */
    bool IsBlockCompressed() const { return IsBlockCompressedTextureFormat(m_Format); }

    /**
     * @brief True when the payload came from a cook artifact that already baked
     * the per-asset swizzle meta into the pixels; upload must not re-apply it.
     */
    bool IsSwizzleBaked() const { return m_SwizzleBaked; }

    /**
     * @brief The BC4 normal-variance companion the cook wrote beside this normal map
     * (HasNormalVarianceCompanion), or null. Its level j holds sigma of mip j + 1 in R.
     */
    const TextureAsset* GetNormalVarianceCompanion() const { return m_NormalVarianceCompanion.get(); }

    /// A number that names the payload: no other texture and no other payload of this texture has
    /// it. A reload or an unload gives a new one. A reader that keeps data that it made from the
    /// pixels compares it to know when that data is old.
    uint64 GetPayloadGeneration() const { return m_PayloadGeneration.load(std::memory_order_acquire); }

    /// Where each level of GetMipChain() is in a file, byte for byte. Null when no file holds the
    /// payload as it is in memory (TextureLevelFile::Parse).
    const TextureLevelFile* GetLevelFile() const { return m_LevelFile ? &*m_LevelFile : nullptr; }

    /// Frees the pixels of this texture and its companion when GetLevelFile() names where they are.
    /// The mip chain and the dimensions stay. A holder of AcquirePixels() keeps its pixels.
    /// A reader of GetPixelData() must be on the thread that calls this.
    void ReleaseLevelPixels();

    /// Makes GetPixelData() valid again after ReleaseLevelPixels, for this texture and its
    /// companion: a blocking read of the whole file when no holder has the pixels. False, with no
    /// pixels, when a file does not read or holds another container.
    bool RestoreLevelPixels();

    /// Frees the CPU pixels of any loaded, disk-backed texture (cooked level file or source image
    /// file) while keeping its metadata and AssetState::Loaded. A holder of AcquirePixels() keeps
    /// its pixels, and subsequent AcquirePixels() or RestoreLevelPixels() reloads them on demand.
    /// No-op for textures without an existing backing file on disk.
    void ReleaseUploadedPixels();

    /// The SVG text an asset loaded from, with its intrinsic size in CSS px
    /// (its width/height or viewBox). Immutable once built; a reload swaps the
    /// asset's pointer to a new one. Rasterize it at any size with
    /// RasterizeSvgToRgbaAtDimensions (Assets/SvgRasterizer.h).
    struct SvgSource
    {
        std::string Text;
        float32 Width = 0.0f;
        float32 Height = 0.0f;
    };

    /**
     * @brief The SVG source the asset holds right now, null for a non-SVG
     * asset. Safe from any thread; two snapshots compare equal by pointer
     * exactly when no reload happened between them, which is how a consumer
     * that baked from one tells a stale result from a current one.
     */
    std::shared_ptr<const SvgSource> SnapshotSvgSource() const;

    /**
     * @brief Set texture filtering
     */
    void SetFilter(TextureFilter minFilter, TextureFilter magFilter);

    /**
     * @brief Set texture wrapping
     */
    void SetWrap(TextureWrap wrapS, TextureWrap wrapT);

protected:
    /// Decodes `data` into a staged texture and adopts its payload. A decode that fails keeps the
    /// payload of this texture, and no other thread sees the texture without one.
    bool ReloadFromData(std::span<const uint8> data) override;
    bool AdoptReloadedPayload(Asset& staged) override;

private:
    enum class AlphaCoveragePolicy { Disabled, Enabled, Invalid };

    /**
     * @brief Derived-cache cook path for raster sources (PNG/JPG/TGA/BMP/HDR):
     * resolve per-asset cook settings from AssetDatabase meta, then load the
     * cached KTX2 artifact (or, inside an AssetManager load context, cook +
     * cache it) instead of raw-decoding the source. Returns false (caller falls
     * back to the raw decode) outside an AssetManager context, for authored
     * containers, or when the cook would be byte-identical to the raw path. Invalid policy forbids fallback; enabled policy requires actual
     * decoded pixels and forbids placeholder success. See Assets/TextureCook.h.
     * Empty `sourceBytes` only adopts: the plan comes from the file (or the reader's plan), and a miss returns false.
     */
    bool TryLoadViaCook(std::span<const uint8> sourceBytes, const String& extensionLower,
                        AlphaCoveragePolicy& coveragePolicy);

    /**
     * @brief Reads the source image file at GetPath() and loads it through the cook, or
     * decodes it with the Image module (the file's own channels; float for .hdr).
     */
    bool DecodeSourceFile();

    // Nullopt for authored input; packaged input succeeds or fails without raw fallback.
    std::optional<bool> LoadPackagedTexture(const std::span<const uint8>* data);

    // Replace a loaded block-compressed payload with its decode, every level, for a CPU reader
    // of a package (whose source the export removed): RGBA32F for BC6H, RGBA8 otherwise.
    bool DecodeBlockPayloadToPixels();
    bool ExpandMisalignedBlockPayload();

    /**
     * @brief Loads the source image file's bytes through the cook, or decodes them with
     * the Image module (the file's own channels; float for .hdr).
     */
    bool DecodeSourceBytes(std::span<const uint8> data);

    /// Frees m_PixelData while keeping m_BorrowedPixels alive for existing holders.
    void ReleasePixelBuffer();
    /// The pixels that GetLevelFile() names, read from the file. Null when it does not read or
    /// holds another container. m_PixelMutex held.
    std::shared_ptr<uint8[]> ReadLevelPixels() const;
    /// Decodes CPU pixels again from GetPath() for non-container source images. Null when no
    /// backing file exists or its dimensions/format changed. m_PixelMutex held.
    std::shared_ptr<uint8[]> ReadSourcePixels() const;
    /// The pixels of the asset, of a holder of AcquirePixels(), or of the file, in that order.
    /// m_PixelMutex held.
    std::shared_ptr<uint8[]> BorrowPixelsLocked() const;

    /**
     * @brief Load DDS texture
     */
    bool LoadDDS();

    /**
     * @brief Load DDS texture from memory data
     */
    bool LoadDDSFromData(std::span<const uint8> data);

#if defined(GE_HAVE_KTX)
    /**
     * @brief Load KTX/KTX2 texture from file
     */
    bool LoadWithKTX();

    /**
     * @brief Load KTX/KTX2 texture from memory data. `file` names the file that holds `data`,
     * for GetLevelFile(); empty when no file does.
     */
    bool LoadWithKTXFromData(std::span<const uint8> data, const std::filesystem::path& file,
                             TextureGpuTranscodeTarget target = GetGpuTranscodeTarget());

    /// Loads the KTX1 file in `data`, which starts with the KTX1 identifier.
    bool LoadKtx1FromData(std::span<const uint8> data);

    /// Loads the KTX2 file in `data`. A container with no Basis payload, no supercompression and no
    /// gaps between its levels puts them in place inside `data`, which becomes the payload with no
    /// copy. Any other container copies its levels into a new payload.
    bool LoadWithKTXFromOwnedData(ByteBuffer data, const std::filesystem::path& file);

    /// Keeps `levelFile` as GetLevelFile() when its levels are the levels of the mip chain and its
    /// file has `fileBytes` bytes on the disk. Clears GetLevelFile() otherwise.
    void AdoptLevelFile(std::optional<TextureLevelFile> levelFile, uint64 fileBytes);

    /// Read (ReadAssetDecodeInputFile) and load a cooked normal-variance companion; null when it
    /// is absent or not BC4.
    std::unique_ptr<TextureAsset> LoadVarianceCompanion(const std::filesystem::path& file) const;

    /// Load the companion an export wrote beside a packaged normal map's payload. False (and
    /// an error) when the texture's settings call for one and it is missing or corrupt.
    bool LoadPackagedVarianceCompanion(const AssetRegistry& registry, const std::filesystem::path& payload);

    /**
     * @brief Adopts the cooked container at `artifact` (TryLoadViaCook's hit path), together with
     * `varianceCompanion` when that path is not empty. A missing or empty file is a miss; a corrupt
     * one is logged and dropped, so the caller recooks.
     */
    bool AdoptCookArtifact(const std::filesystem::path& artifact, const std::filesystem::path& varianceCompanion,
                           bool swizzleBaked);

    /**
     * @brief Shared tail of the KTX loaders: transcode, adopt the mip chain and DFD color space.
     * The caller destroys the ktx texture. A non-null `file` holds the image data
     * (LoadWithKTXFromOwnedData) and becomes the payload in place when its levels have no gaps.
     */
    bool PopulateFromKtxTexture(void* ktxTexture2Ptr, const char* sourceName, ByteBuffer* file,
                                TextureGpuTranscodeTarget targetFormat);
#endif


    /// Rasterize an SVG string via ThorVG at the asset's own raster size,
    /// populate the pixel data members and keep the source for SnapshotSvgSource.
    bool LoadFromSvgData(const std::string& svgText, const String& extensionLower);

    /**
     * @brief Determine format from file data
     */
    TextureFormat DetermineFormat(int channels, bool isHDR) const;

private:
	    uint32 m_Width;
	    uint32 m_Height;
	    uint32 m_Channels;
	    TextureFormat m_Format;
	    TextureColorSpace m_ColorSpace;
	    std::shared_ptr<uint8[]> m_PixelData;
	    // The pixels that the holders of AcquirePixels() keep alive after a release.
	    mutable std::weak_ptr<uint8[]> m_BorrowedPixels;
	    // After the load, guards the payload for AcquirePixels against a release, a reload and an
	    // unload: the pixels, the dimensions, the format, the mip chain and the level file.
	    mutable std::mutex m_PixelMutex;
	    uint64 m_DataSize;
	    bool m_HasMipmaps;
	    bool m_SwizzleBaked = false;
	    uint32 m_MipmapLevels;
	    std::vector<TextureMipDesc> m_MipChain;
	    std::unique_ptr<TextureAsset> m_NormalVarianceCompanion;
	    std::optional<TextureLevelFile> m_LevelFile;
	    static uint64 NextPayloadGeneration();
	    std::atomic<uint64> m_PayloadGeneration{NextPayloadGeneration()};
	    TextureFilter m_MinFilter;
	    TextureFilter m_MagFilter;
	    TextureWrap m_WrapS;
	    TextureWrap m_WrapT;
	    std::shared_ptr<const SvgSource> m_SvgSource;
	    mutable std::mutex m_SvgSourceMutex;

    DISALLOW_COPY_AND_ASSIGN(TextureAsset);
};

} // namespace GameEngine
