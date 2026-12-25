#include "ProcThreeTreeMatsynth.h"

#if GE_PROCTHREETREE_HAS_MATSYNTH
#include "ProcThreeTreeMatsynthFFI.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace GameEngine::ProcThreeTree
{
namespace
{

#if GE_PROCTHREETREE_HAS_MATSYNTH
std::string GetLastFfiError(const char* fallback)
{
    const char* err = matsynth_last_error();
    if (err && err[0] != '\0')
        return std::string(err);
    return fallback ? std::string(fallback) : std::string("Matsynth error");
}

void CopyPackedMaterial(const MatsynthMaterialOut& src,
                        std::string_view presetName,
                        uint64_t seed,
                        MatsynthMaterialResult& outResult)
{
    outResult = {};
    outResult.PresetName = std::string(presetName);
    outResult.Size = src.width;
    outResult.Seed = seed;
    outResult.MinHeightMeters = src.min_height_m;
    outResult.MaxHeightMeters = src.max_height_m;

    const std::string base = outResult.PresetName;
    if (src.albedo_rgba8 && src.width > 0 && src.height > 0)
        outResult.Maps.Albedo = BuildGeneratedTextureWithMips(
            base + "_albedo", src.width, src.height, true, true, src.albedo_rgba8);
    if (src.normal_rgba8 && src.width > 0 && src.height > 0)
        outResult.Maps.Normal = BuildGeneratedTextureWithMips(
            base + "_normal", src.width, src.height, false, true, src.normal_rgba8);
    if (src.orm_rgba8 && src.width > 0 && src.height > 0)
        outResult.Maps.Orm = BuildGeneratedTextureWithMips(
            base + "_orm", src.width, src.height, false, true, src.orm_rgba8);
    if (src.height_u16 && src.width > 0 && src.height > 0)
    {
        const size_t count = static_cast<size_t>(src.width) * src.height;
        outResult.HeightU16.assign(src.height_u16, src.height_u16 + count);
    }
}
#endif

float SrgbToLinear(float c)
{
    if (c <= 0.04045f)
        return c / 12.92f;
    return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float c)
{
    c = std::clamp(c, 0.0f, 1.0f);
    if (c <= 0.0031308f)
        return 12.92f * c;
    return 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

GeneratedMip DownsampleMip(const GeneratedMip& prev, bool srgb)
{
    GeneratedMip next{};
    next.Width = std::max(1u, prev.Width / 2u);
    next.Height = std::max(1u, prev.Height / 2u);
    next.Data.resize(static_cast<size_t>(next.Width) * next.Height * 4u);

    for (uint32_t y = 0; y < next.Height; ++y)
    {
        const uint32_t sy0 = std::min(y * 2u, prev.Height - 1u);
        const uint32_t sy1 = std::min(y * 2u + 1u, prev.Height - 1u);
        for (uint32_t x = 0; x < next.Width; ++x)
        {
            const uint32_t sx0 = std::min(x * 2u, prev.Width - 1u);
            const uint32_t sx1 = std::min(x * 2u + 1u, prev.Width - 1u);
            const uint32_t coords[4][2] = {{sx0, sy0}, {sx1, sy0}, {sx0, sy1}, {sx1, sy1}};

            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (const auto& c : coords)
            {
                const size_t idx = (static_cast<size_t>(c[1]) * prev.Width + c[0]) * 4u;
                for (int ch = 0; ch < 3; ++ch)
                {
                    const float v = static_cast<float>(prev.Data[idx + ch]) / 255.0f;
                    acc[ch] += srgb ? SrgbToLinear(v) : v;
                }
                acc[3] += static_cast<float>(prev.Data[idx + 3]) / 255.0f;
            }

            const size_t dst = (static_cast<size_t>(y) * next.Width + x) * 4u;
            for (int ch = 0; ch < 3; ++ch)
            {
                const float avg = acc[ch] * 0.25f;
                const float out = srgb ? LinearToSrgb(avg) : avg;
                next.Data[dst + ch] = static_cast<uint8_t>(std::clamp(out * 255.0f + 0.5f, 0.0f, 255.0f));
            }
            next.Data[dst + 3] = static_cast<uint8_t>(std::clamp(acc[3] * 0.25f * 255.0f + 0.5f, 0.0f, 255.0f));
        }
    }
    return next;
}

} // namespace

uint32_t ClampMatsynthSize(uint32_t size)
{
    uint32_t clamped = std::clamp(size, 64u, 2048u);
    uint32_t pow2 = 64u;
    while (pow2 < clamped && pow2 < 2048u)
        pow2 <<= 1u;
    if (pow2 > clamped && pow2 > 64u)
    {
        const uint32_t lower = pow2 >> 1u;
        return (clamped - lower <= pow2 - clamped) ? lower : pow2;
    }
    return pow2;
}

GeneratedTexture BuildGeneratedTextureWithMips(std::string name,
                                               uint32_t width,
                                               uint32_t height,
                                               bool srgb,
                                               bool repeat,
                                               const uint8_t* rgba8)
{
    GeneratedTexture tex{};
    tex.Name = std::move(name);
    tex.Width = width;
    tex.Height = height;
    tex.Srgb = srgb;
    tex.Repeat = repeat;
    if (!rgba8 || width == 0 || height == 0)
        return tex;

    GeneratedMip mip0{};
    mip0.Width = width;
    mip0.Height = height;
    const size_t byteCount = static_cast<size_t>(width) * height * 4u;
    mip0.Data.resize(byteCount);
    std::memcpy(mip0.Data.data(), rgba8, byteCount);
    tex.Mips.push_back(std::move(mip0));

    while (tex.Mips.back().Width > 1u || tex.Mips.back().Height > 1u)
        tex.Mips.push_back(DownsampleMip(tex.Mips.back(), srgb));

    return tex;
}

bool IsMatsynthAvailable()
{
#if GE_PROCTHREETREE_HAS_MATSYNTH
    return true;
#else
    return false;
#endif
}

const std::vector<MatsynthPresetInfo>& ListMatsynthPresets()
{
    static const std::vector<MatsynthPresetInfo> kCatalog = []() {
        std::vector<MatsynthPresetInfo> list;
#if GE_PROCTHREETREE_HAS_MATSYNTH
        const uint32_t count = matsynth_preset_count();
        list.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            MatsynthPresetMeta meta{};
            if (matsynth_preset_info(i, &meta) != 0 && meta.name)
            {
                MatsynthPresetInfo info{};
                info.Name = meta.name;
                info.DisplayName = meta.display_name ? meta.display_name : info.Name;
                info.Category = meta.category ? meta.category : "ground";
                info.Description = meta.description ? meta.description : "";
                info.IsCore = (meta.is_core != 0);
                list.push_back(std::move(info));
            }
        }
#endif
        return list;
    }();
    return kCatalog;
}

std::optional<MatsynthPresetInfo> FindMatsynthPreset(std::string_view name)
{
    const auto& list = ListMatsynthPresets();
    for (const auto& entry : list)
    {
        if (entry.Name == name)
            return entry;
    }
    return std::nullopt;
}

bool GenerateMatsynthMaterial(std::string_view presetName,
                              uint32_t size,
                              uint64_t seed,
                              MatsynthMaterialResult& outResult,
                              std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)presetName;
    (void)size;
    (void)seed;
    (void)outResult;
    outError = "Matsynth backend is not enabled in this build.";
    return false;
#else
    const std::string nameStr(presetName);
    if (nameStr.empty())
    {
        outError = "Matsynth preset name is empty.";
        return false;
    }
    const uint32_t n = std::clamp(size, 16u, 4096u);
    MatsynthMaterialOut raw{};
    if (matsynth_generate(nameStr.c_str(), n, seed, &raw) == 0)
    {
        outError = GetLastFfiError("matsynth_generate failed");
        matsynth_material_free(&raw);
        return false;
    }
    CopyPackedMaterial(raw, nameStr, seed, outResult);
    matsynth_material_free(&raw);
    return true;
#endif
}

MatsynthSurface::~MatsynthSurface()
{
#if GE_PROCTHREETREE_HAS_MATSYNTH
    if (m_Handle)
        matsynth_surface_destroy(m_Handle);
#endif
    m_Handle = nullptr;
}

MatsynthSurface::MatsynthSurface(MatsynthSurface&& other) noexcept
    : m_Handle(other.m_Handle)
    , m_PresetName(std::move(other.m_PresetName))
    , m_Size(other.m_Size)
    , m_Seed(other.m_Seed)
{
    other.m_Handle = nullptr;
    other.m_Size = 0;
}

MatsynthSurface& MatsynthSurface::operator=(MatsynthSurface&& other) noexcept
{
    if (this == &other)
        return *this;
#if GE_PROCTHREETREE_HAS_MATSYNTH
    if (m_Handle)
        matsynth_surface_destroy(m_Handle);
#endif
    m_Handle = other.m_Handle;
    m_PresetName = std::move(other.m_PresetName);
    m_Size = other.m_Size;
    m_Seed = other.m_Seed;
    other.m_Handle = nullptr;
    other.m_Size = 0;
    return *this;
}

std::optional<MatsynthSurface> MatsynthSurface::Create(std::string_view presetName,
                                                       uint32_t size,
                                                       uint64_t seed,
                                                       std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)presetName;
    (void)size;
    (void)seed;
    outError = "Matsynth backend is not enabled in this build.";
    return std::nullopt;
#else
    const std::string nameStr(presetName);
    const uint32_t n = std::clamp(size, 16u, 4096u);
    MatsynthSurfaceHandle* handle = matsynth_surface_create(nameStr.c_str(), n, seed);
    if (!handle)
    {
        outError = GetLastFfiError("matsynth_surface_create failed");
        return std::nullopt;
    }
    MatsynthSurface surface;
    surface.m_Handle = handle;
    surface.m_PresetName = nameStr;
    surface.m_Size = n;
    surface.m_Seed = seed;
    return surface;
#endif
}

bool MatsynthSurface::TyreSlide(const std::vector<std::array<float, 2>>& pathMeters,
                                float widthMeters,
                                float loadNewtons,
                                float slip,
                                std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)pathMeters;
    (void)widthMeters;
    (void)loadNewtons;
    (void)slip;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle || pathMeters.empty())
    {
        outError = "Invalid surface handle or empty path.";
        return false;
    }
    if (matsynth_surface_tyre_slide(m_Handle,
                                    &pathMeters[0][0],
                                    static_cast<uint32_t>(pathMeters.size()),
                                    widthMeters,
                                    loadNewtons,
                                    slip) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_tyre_slide failed");
        return false;
    }
    return true;
#endif
}

bool MatsynthSurface::Footstep(float posX, float posY, float headingRad, float sizeMeters, float weightKg, std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)posX; (void)posY; (void)headingRad; (void)sizeMeters; (void)weightKg;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle || matsynth_surface_footstep(m_Handle, posX, posY, headingRad, sizeMeters, weightKg) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_footstep failed");
        return false;
    }
    return true;
#endif
}

bool MatsynthSurface::Splash(float posX, float posY, float radiusMeters, float waterMm, float mud, std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)posX; (void)posY; (void)radiusMeters; (void)waterMm; (void)mud;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle || matsynth_surface_splash(m_Handle, posX, posY, radiusMeters, waterMm, mud) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_splash failed");
        return false;
    }
    return true;
#endif
}

bool MatsynthSurface::Rain(float mm, std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)mm;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle || matsynth_surface_rain(m_Handle, mm) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_rain failed");
        return false;
    }
    return true;
#endif
}

bool MatsynthSurface::Dig(float posX, float posY, float radiusMeters, float depthMeters, std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)posX; (void)posY; (void)radiusMeters; (void)depthMeters;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle || matsynth_surface_dig(m_Handle, posX, posY, radiusMeters, depthMeters) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_dig failed");
        return false;
    }
    return true;
#endif
}

bool MatsynthSurface::Advance(float dtSeconds, std::string& outError)
{
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)dtSeconds;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle || matsynth_surface_advance(m_Handle, dtSeconds) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_advance failed");
        return false;
    }
    return true;
#endif
}

bool MatsynthSurface::Bake(MatsynthMaterialResult& outMaterial,
                           std::vector<MatsynthDirtyRect>& outDirtyRects,
                           std::string& outError)
{
    outDirtyRects.clear();
#if !GE_PROCTHREETREE_HAS_MATSYNTH
    (void)outMaterial;
    outError = "Matsynth backend is not enabled.";
    return false;
#else
    if (!m_Handle)
    {
        outError = "Invalid MatsynthSurface handle.";
        return false;
    }
    MatsynthMaterialOut raw{};
    ::MatsynthDirtyRect* rects = nullptr;
    uint32_t rectCount = 0;
    if (matsynth_surface_bake(m_Handle, &raw, &rects, &rectCount) == 0)
    {
        outError = GetLastFfiError("matsynth_surface_bake failed");
        matsynth_material_free(&raw);
        return false;
    }
    CopyPackedMaterial(raw, m_PresetName, m_Seed, outMaterial);
    if (rects && rectCount > 0)
    {
        outDirtyRects.reserve(rectCount);
        for (uint32_t i = 0; i < rectCount; ++i)
            outDirtyRects.push_back({rects[i].x, rects[i].y, rects[i].w, rects[i].h});
        matsynth_dirty_rects_free(rects, rectCount);
    }
    matsynth_material_free(&raw);
    return true;
#endif
}

} // namespace GameEngine::ProcThreeTree
