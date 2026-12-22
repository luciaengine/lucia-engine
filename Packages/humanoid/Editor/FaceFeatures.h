#pragma once

#include "CharacterDocument.h"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Humanoid
{
enum class TeethPreviewMode : int
{
    Inspect = 0,
    Smile = 1,
    Laugh = 2
};

/// Persistent facial feature settings (teeth, eyelashes, regions, neck/head transform)
/// stored under `model["asset"]["extras"]["faceFeatures"]`.
struct FaceFeatures
{
    // Teeth & smile style
    bool ShowTeeth = true;
    TeethPreviewMode Preview = TeethPreviewMode::Inspect;
    float JawOpen = 0.f;
    float WornDown = 0.f;
    float CentralGap = 0.f;
    float UpperArchWidth = 0.5f;
    float UpperIncisorHeight = 0.5f;
    float LowerArchHeight = 0.5f;
    float CanineProminence = 0.5f;
    float MolarWidth = 0.5f;
    float GumExposure = 0.f;
    float SmileWidth = 0.f;
    float CornerLift = 0.f;
    float LowerTeeth = 0.f;
    float Asymmetry = 0.f;
    float LipThinning = 0.f;
    float CheekLift = 0.f;
    std::array<float, 3> TeethColor{0.93f, 0.90f, 0.82f};
    float TeethRoughness = 0.22f;

    // Eyelashes
    bool ShowEyelashes = true;
    float LashLength = 0.5f;
    float LashCurl = 0.5f;
    float LashDensity = 0.65f;
    float LashThickness = 0.45f;
    float LowerLashes = 0.35f;
    std::array<float, 3> LashColor{0.10f, 0.08f, 0.07f};

    // Face shape balance, region intensities, neck fit & head transform
    bool FaceBalance = false;
    float SurfaceSmoothing = 0.f;
    float NeckLength = 0.f; // -1..1 mapped to ~ +/-25 mm
    float NeckWidth = 0.f;  // -1..1 mapped to ~ +/-25 %
    float HeadScale = 0.f;  // -1..1 mapped to ~ +/-15 %
    float HeadPitch = 0.f;  // degrees (-25..25)
    float HeadYaw = 0.f;    // degrees (-35..35)
    float HeadRoll = 0.f;   // degrees (-25..25)
    // Skeleton, Tissue, Brow shape, Eyes & lids, Brows, Lips
    std::array<float, 6> Regions{};

    static constexpr std::array<const char*, 6> RegionLabels{
        "Skeleton", "Tissue", "Brow shape", "Eyes & lids", "Brows", "Lips"};

    struct ExpressionState
    {
        float JawOpen = 0.f;
        float SmileWidth = 0.f;
        float CornerLift = 0.f;
        float GumExposure = 0.f;
    };

    /// Preview-only expression offsets (Inspect/Smile/Laugh) without modifying saved values.
    ExpressionState EffectiveExpression() const
    {
        ExpressionState s{JawOpen, SmileWidth, CornerLift, GumExposure};
        if (Preview == TeethPreviewMode::Smile)
        {
            s.JawOpen = std::max(s.JawOpen, 0.42f);
            s.SmileWidth = std::clamp(s.SmileWidth + 0.45f, -1.f, 1.f);
            s.CornerLift = std::clamp(s.CornerLift + 0.55f, -1.f, 1.f);
            s.GumExposure = std::clamp(s.GumExposure + 0.15f, 0.f, 1.f);
        }
        else if (Preview == TeethPreviewMode::Laugh)
        {
            s.JawOpen = std::max(s.JawOpen, 0.78f);
            s.SmileWidth = std::clamp(s.SmileWidth + 0.65f, -1.f, 1.f);
            s.CornerLift = std::clamp(s.CornerLift + 0.75f, -1.f, 1.f);
            s.GumExposure = std::clamp(s.GumExposure + 0.35f, 0.f, 1.f);
        }
        return s;
    }

    static FaceFeatures Read(const nlohmann::json& model)
    {
        FaceFeatures f;
        if (!model.is_object() || !model.contains("asset") || !model["asset"].is_object())
            return f;
        const auto& asset = model["asset"];
        if (!asset.contains("extras") || !asset["extras"].is_object())
            return f;
        const auto& extras = asset["extras"];
        if (!extras.contains("faceFeatures") || !extras["faceFeatures"].is_object())
            return f;
        const auto& j = extras["faceFeatures"];
        auto readBool = [&](const char* key, bool& out) {
            if (j.contains(key) && j[key].is_boolean())
                out = j[key].get<bool>();
        };
        auto readFloat = [&](const char* key, float& out, float lo, float hi) {
            if (j.contains(key) && j[key].is_number())
                out = std::clamp(j[key].get<float>(), lo, hi);
        };
        auto readColor = [&](const char* key, std::array<float, 3>& out) {
            if (j.contains(key) && j[key].is_array() && j[key].size() == 3)
                for (size_t i = 0; i < 3; ++i)
                    if (j[key][i].is_number())
                        out[i] = std::clamp(j[key][i].get<float>(), 0.f, 1.f);
        };

        readBool("showTeeth", f.ShowTeeth);
        if (j.contains("preview") && j["preview"].is_number_integer())
            f.Preview = static_cast<TeethPreviewMode>(std::clamp(j["preview"].get<int>(), 0, 2));
        readFloat("jawOpen", f.JawOpen, 0.f, 1.f);
        readFloat("wornDown", f.WornDown, 0.f, 1.f);
        readFloat("centralGap", f.CentralGap, 0.f, 1.f);
        readFloat("upperArchWidth", f.UpperArchWidth, 0.f, 1.f);
        readFloat("upperIncisorHeight", f.UpperIncisorHeight, 0.f, 1.f);
        readFloat("lowerArchHeight", f.LowerArchHeight, 0.f, 1.f);
        readFloat("canineProminence", f.CanineProminence, 0.f, 1.f);
        readFloat("molarWidth", f.MolarWidth, 0.f, 1.f);
        readFloat("gumExposure", f.GumExposure, 0.f, 1.f);
        readFloat("smileWidth", f.SmileWidth, -1.f, 1.f);
        readFloat("cornerLift", f.CornerLift, -1.f, 1.f);
        readFloat("lowerTeeth", f.LowerTeeth, 0.f, 1.f);
        readFloat("asymmetry", f.Asymmetry, -1.f, 1.f);
        readFloat("lipThinning", f.LipThinning, 0.f, 1.f);
        readFloat("cheekLift", f.CheekLift, 0.f, 1.f);
        readColor("teethColor", f.TeethColor);
        readFloat("teethRoughness", f.TeethRoughness, 0.05f, 1.f);

        readBool("showEyelashes", f.ShowEyelashes);
        readFloat("lashLength", f.LashLength, 0.f, 1.f);
        readFloat("lashCurl", f.LashCurl, 0.f, 1.f);
        readFloat("lashDensity", f.LashDensity, 0.f, 1.f);
        readFloat("lashThickness", f.LashThickness, 0.f, 1.f);
        readFloat("lowerLashes", f.LowerLashes, 0.f, 1.f);
        readColor("lashColor", f.LashColor);

        readBool("faceBalance", f.FaceBalance);
        readFloat("surfaceSmoothing", f.SurfaceSmoothing, 0.f, 1.f);
        readFloat("neckLength", f.NeckLength, -1.f, 1.f);
        readFloat("neckWidth", f.NeckWidth, -1.f, 1.f);
        readFloat("headScale", f.HeadScale, -1.f, 1.f);
        readFloat("headPitch", f.HeadPitch, -25.f, 25.f);
        readFloat("headYaw", f.HeadYaw, -35.f, 35.f);
        readFloat("headRoll", f.HeadRoll, -25.f, 25.f);
        if (j.contains("regions") && j["regions"].is_array())
            for (size_t i = 0; i < f.Regions.size() && i < j["regions"].size(); ++i)
                if (j["regions"][i].is_number())
                    f.Regions[i] = std::clamp(j["regions"][i].get<float>(), -1.f, 1.f);
        return f;
    }

    void Write(nlohmann::json& model) const
    {
        if (!model.is_object())
            return;
        auto& extras = model["asset"]["extras"];
        if (!extras.is_object())
            extras = nlohmann::json::object();
        extras["faceFeatures"] = {
            {"showTeeth", ShowTeeth},
            {"preview", static_cast<int>(Preview)},
            {"jawOpen", std::clamp(JawOpen, 0.f, 1.f)},
            {"wornDown", std::clamp(WornDown, 0.f, 1.f)},
            {"centralGap", std::clamp(CentralGap, 0.f, 1.f)},
            {"upperArchWidth", std::clamp(UpperArchWidth, 0.f, 1.f)},
            {"upperIncisorHeight", std::clamp(UpperIncisorHeight, 0.f, 1.f)},
            {"lowerArchHeight", std::clamp(LowerArchHeight, 0.f, 1.f)},
            {"canineProminence", std::clamp(CanineProminence, 0.f, 1.f)},
            {"molarWidth", std::clamp(MolarWidth, 0.f, 1.f)},
            {"gumExposure", std::clamp(GumExposure, 0.f, 1.f)},
            {"smileWidth", std::clamp(SmileWidth, -1.f, 1.f)},
            {"cornerLift", std::clamp(CornerLift, -1.f, 1.f)},
            {"lowerTeeth", std::clamp(LowerTeeth, 0.f, 1.f)},
            {"asymmetry", std::clamp(Asymmetry, -1.f, 1.f)},
            {"lipThinning", std::clamp(LipThinning, 0.f, 1.f)},
            {"cheekLift", std::clamp(CheekLift, 0.f, 1.f)},
            {"teethColor", TeethColor},
            {"teethRoughness", std::clamp(TeethRoughness, 0.05f, 1.f)},
            {"showEyelashes", ShowEyelashes},
            {"lashLength", std::clamp(LashLength, 0.f, 1.f)},
            {"lashCurl", std::clamp(LashCurl, 0.f, 1.f)},
            {"lashDensity", std::clamp(LashDensity, 0.f, 1.f)},
            {"lashThickness", std::clamp(LashThickness, 0.f, 1.f)},
            {"lowerLashes", std::clamp(LowerLashes, 0.f, 1.f)},
            {"lashColor", LashColor},
            {"faceBalance", FaceBalance},
            {"surfaceSmoothing", std::clamp(SurfaceSmoothing, 0.f, 1.f)},
            {"neckLength", std::clamp(NeckLength, -1.f, 1.f)},
            {"neckWidth", std::clamp(NeckWidth, -1.f, 1.f)},
            {"headScale", std::clamp(HeadScale, -1.f, 1.f)},
            {"headPitch", std::clamp(HeadPitch, -25.f, 25.f)},
            {"headYaw", std::clamp(HeadYaw, -35.f, 35.f)},
            {"headRoll", std::clamp(HeadRoll, -25.f, 25.f)},
            {"regions", Regions}
        };
    }
};

struct ShippedFacePreset
{
    const char* Name = "";
    float FaceWidth = 0.f;
    float Jaw = 0.f;
    float NoseLength = 0.f;
    float MouthWidth = 0.f;
    float Smile = 0.f;
    float BrowLift = 0.f;
    float IrisScale = 0.f;
    std::array<float, 3> SkinColor{0.66f, 0.32f, 0.18f};
    std::array<float, 3> LipsColor{0.34f, 0.048f, 0.043f};
    std::array<float, 3> IrisColor{0.08f, 0.25f, 0.22f};
    float Exposure = 1.0f;
    FaceFeatures Features{};
};

inline std::array<ShippedFacePreset, 4> ShippedFacePresets()
{
    ShippedFacePreset neutral;
    neutral.Name = "Neutral";
    neutral.FaceWidth = 0.0f;
    neutral.Jaw = 0.0f;
    neutral.NoseLength = 0.0f;
    neutral.MouthWidth = 0.0f;
    neutral.Smile = 0.0f;
    neutral.BrowLift = 0.0f;
    neutral.IrisScale = 0.0f;
    neutral.SkinColor = {0.66f, 0.32f, 0.18f};
    neutral.LipsColor = {0.34f, 0.048f, 0.043f};
    neutral.IrisColor = {0.10f, 0.26f, 0.24f};
    neutral.Exposure = 1.0f;

    ShippedFacePreset anime;
    anime.Name = "Anime";
    anime.FaceWidth = -0.18f;
    anime.Jaw = -0.45f;
    anime.NoseLength = -0.35f;
    anime.MouthWidth = -0.25f;
    anime.Smile = 0.32f;
    anime.BrowLift = 0.25f;
    anime.IrisScale = 0.90f;
    anime.SkinColor = {0.82f, 0.56f, 0.42f};
    anime.LipsColor = {0.58f, 0.15f, 0.18f};
    anime.IrisColor = {0.28f, 0.12f, 0.55f};
    anime.Exposure = 1.06f;
    anime.Features.LashLength = 0.85f;
    anime.Features.LashCurl = 0.80f;
    anime.Features.LashDensity = 0.90f;
    anime.Features.LashThickness = 0.72f;
    anime.Features.UpperIncisorHeight = 0.42f;
    anime.Features.Regions = {-0.25f, 0.30f, 0.15f, 0.65f, 0.20f, -0.10f};

    ShippedFacePreset sora;
    sora.Name = "Sora";
    sora.FaceWidth = -0.10f;
    sora.Jaw = -0.25f;
    sora.NoseLength = 0.12f;
    sora.MouthWidth = 0.15f;
    sora.Smile = 0.18f;
    sora.BrowLift = 0.05f;
    sora.IrisScale = 0.30f;
    sora.SkinColor = {0.72f, 0.42f, 0.27f};
    sora.LipsColor = {0.46f, 0.10f, 0.11f};
    sora.IrisColor = {0.15f, 0.09f, 0.05f};
    sora.Exposure = 1.02f;
    sora.Features.LashLength = 0.65f;
    sora.Features.LashCurl = 0.68f;
    sora.Features.CanineProminence = 0.65f;
    sora.Features.CheekLift = 0.22f;
    sora.Features.Regions = {0.10f, 0.25f, -0.10f, 0.20f, 0.05f, 0.22f};

    ShippedFacePreset lexi;
    lexi.Name = "Lexi";
    lexi.FaceWidth = 0.14f;
    lexi.Jaw = 0.22f;
    lexi.NoseLength = 0.28f;
    lexi.MouthWidth = 0.30f;
    lexi.Smile = 0.10f;
    lexi.BrowLift = -0.12f;
    lexi.IrisScale = 0.15f;
    lexi.SkinColor = {0.58f, 0.28f, 0.16f};
    lexi.LipsColor = {0.40f, 0.08f, 0.09f};
    lexi.IrisColor = {0.14f, 0.24f, 0.12f};
    lexi.Exposure = 0.96f;
    lexi.Features.LashLength = 0.72f;
    lexi.Features.LashThickness = 0.62f;
    lexi.Features.NeckLength = 0.18f;
    lexi.Features.Regions = {0.32f, 0.15f, 0.25f, 0.10f, -0.18f, 0.35f};

    return {neutral, anime, sora, lexi};
}

inline void ApplyShippedFacePreset(CharacterDocument& doc, const ShippedFacePreset& preset,
                                   bool includeLighting, float& exposure)
{
    auto& model = doc.Model;
    if (model.contains("meshes") && model["meshes"].is_array())
    {
        for (auto& mesh : model["meshes"])
        {
            if (!mesh.contains("name") || !mesh.contains("weights") || !mesh["weights"].is_array())
                continue;
            const auto name = mesh["name"].get<std::string>();
            auto& w = mesh["weights"];
            auto setW = [&](size_t idx, float v) {
                if (idx < w.size())
                    w[idx] = std::clamp(v, 0.f, 1.f);
            };
            if (name == "Face")
            {
                setW(0, 0.5f + preset.FaceWidth * 0.5f);
                setW(1, 0.5f + preset.Jaw * 0.5f);
            }
            else if (name == "Nose")
            {
                setW(0, 0.5f + preset.NoseLength * 0.5f);
            }
            else if (name == "Mouth")
            {
                setW(0, 0.5f + preset.MouthWidth * 0.5f);
                setW(1, std::clamp(preset.Smile, 0.f, 1.f));
            }
            else if (name == "Left brow" || name == "Right brow")
            {
                setW(0, 0.5f + preset.BrowLift * 0.5f);
            }
            else if (name == "Left iris" || name == "Right iris")
            {
                setW(0, std::clamp(preset.IrisScale, 0.f, 1.f));
            }
        }
    }
    if (model.contains("materials") && model["materials"].is_array())
    {
        for (auto& mat : model["materials"])
        {
            if (!mat.contains("name") || !mat.contains("pbrMetallicRoughness"))
                continue;
            const auto name = mat["name"].get<std::string>();
            auto& pbr = mat["pbrMetallicRoughness"];
            if (name == "Skin")
                pbr["baseColorFactor"] = {preset.SkinColor[0], preset.SkinColor[1], preset.SkinColor[2], 1.f};
            else if (name == "Lips")
                pbr["baseColorFactor"] = {preset.LipsColor[0], preset.LipsColor[1], preset.LipsColor[2], 1.f};
            else if (name == "Iris")
                pbr["baseColorFactor"] = {preset.IrisColor[0], preset.IrisColor[1], preset.IrisColor[2], 1.f};
        }
    }
    if (model.contains("asset") && model["asset"].is_object() &&
        model.contains("face") && model["face"].is_array() && model["face"].size() >= 7)
    {
        model["face"][0] = preset.FaceWidth;
        model["face"][1] = preset.Jaw;
        model["face"][3] = preset.NoseLength;
        model["face"][5] = preset.MouthWidth;
    }
    if (model.contains("asset") && model["asset"].is_object())
    {
        auto& extras = model["asset"]["extras"];
        if (!extras.is_object())
            extras = nlohmann::json::object();
        // Also populate imported-face weights when present so non-Starter models respond to presets.
        if (!model.contains("face") && (!model.contains("meshes") || model["meshes"].size() <= 4 ||
            !model["meshes"][0].contains("weights")))
        {
            std::vector<float> lf(10, 0.f);
            lf[0] = std::clamp(preset.FaceWidth, -1.f, 1.f);
            lf[1] = std::clamp(preset.Jaw, -1.f, 1.f);
            lf[3] = std::clamp(preset.NoseLength, -1.f, 1.f);
            lf[5] = std::clamp(preset.MouthWidth, -1.f, 1.f);
            extras["luciaFace"] = lf;
        }
    }
    preset.Features.Write(model);
    if (includeLighting)
        exposure = preset.Exposure;
}

struct TeethHandleSpec
{
    const char* Label = "";
    float NormX = 0.5f;
    float NormY = 0.5f;
    bool Horizontal = false;
    float (*Get)(const FaceFeatures&) = nullptr;
    void (*Set)(FaceFeatures&, float) = nullptr;
};

inline std::array<TeethHandleSpec, 8> TeethHandles()
{
    return {{
        {"Upper gap", 0.50f, 0.36f, true,
         [](const FaceFeatures& f) { return f.CentralGap; },
         [](FaceFeatures& f, float v) { f.CentralGap = std::clamp(v, 0.f, 1.f); }},
        {"Upper height", 0.50f, 0.22f, false,
         [](const FaceFeatures& f) { return f.UpperIncisorHeight; },
         [](FaceFeatures& f, float v) { f.UpperIncisorHeight = std::clamp(v, 0.f, 1.f); }},
        {"Upper width", 0.26f, 0.36f, true,
         [](const FaceFeatures& f) { return f.UpperArchWidth; },
         [](FaceFeatures& f, float v) { f.UpperArchWidth = std::clamp(v, 0.f, 1.f); }},
        {"Canines", 0.72f, 0.39f, false,
         [](const FaceFeatures& f) { return f.CanineProminence; },
         [](FaceFeatures& f, float v) { f.CanineProminence = std::clamp(v, 0.f, 1.f); }},
        {"Lower height", 0.50f, 0.73f, false,
         [](const FaceFeatures& f) { return f.LowerArchHeight; },
         [](FaceFeatures& f, float v) { f.LowerArchHeight = std::clamp(v, 0.f, 1.f); }},
        {"Lower width", 0.30f, 0.60f, true,
         [](const FaceFeatures& f) { return f.LowerTeeth; },
         [](FaceFeatures& f, float v) { f.LowerTeeth = std::clamp(v, 0.f, 1.f); }},
        {"Molars", 0.85f, 0.51f, true,
         [](const FaceFeatures& f) { return f.MolarWidth; },
         [](FaceFeatures& f, float v) { f.MolarWidth = std::clamp(v, 0.f, 1.f); }},
        {"Wear", 0.50f, 0.50f, false,
         [](const FaceFeatures& f) { return f.WornDown; },
         [](FaceFeatures& f, float v) { f.WornDown = std::clamp(v, 0.f, 1.f); }},
    }};
}

/// Renders an RGBA8 interactive arch diagram showing gums, 10 upper teeth, and 10 lower teeth.
inline std::vector<uint8_t> RenderTeethArchDiagram(const FaceFeatures& f, int w, int h)
{
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4, 0);
    auto setPx = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return;
        const size_t k = (static_cast<size_t>(y) * w + x) * 4;
        pixels[k] = r;
        pixels[k + 1] = g;
        pixels[k + 2] = b;
        pixels[k + 3] = a;
    };
    auto blendPx = [&](int x, int y, float r, float g, float b, float a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.f)
            return;
        const size_t k = (static_cast<size_t>(y) * w + x) * 4;
        pixels[k] = static_cast<uint8_t>(std::clamp(pixels[k] * (1.f - a) + r * 255.f * a, 0.f, 255.f));
        pixels[k + 1] = static_cast<uint8_t>(std::clamp(pixels[k + 1] * (1.f - a) + g * 255.f * a, 0.f, 255.f));
        pixels[k + 2] = static_cast<uint8_t>(std::clamp(pixels[k + 2] * (1.f - a) + b * 255.f * a, 0.f, 255.f));
        pixels[k + 3] = 255;
    };

    // Dark studio card background with subtle vignette
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const float u = (x - w * 0.5f) / (w * 0.5f);
            const float v = (y - h * 0.5f) / (h * 0.5f);
            const float d = std::min(1.f, u * u + v * v);
            const uint8_t bg = static_cast<uint8_t>(30.f - 10.f * d);
            setPx(x, y, bg, bg, static_cast<uint8_t>(bg + 3));
        }

    const float cx = w * 0.5f;
    const float cy = h * 0.51f;
    const float archRx = w * (0.35f + 0.08f * (f.UpperArchWidth - 0.5f) + 0.05f * (f.MolarWidth - 0.5f));
    const float gumRy = h * (0.34f + 0.08f * f.GumExposure);

    // Inner oral cavity shadow
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const float nx = (x - cx) / (archRx * 0.96f);
            const float ny = (y - cy) / (gumRy * 0.58f);
            const float r2 = nx * nx + ny * ny;
            if (r2 < 1.f)
                blendPx(x, y, 0.14f, 0.05f, 0.06f, 0.92f * (1.f - r2 * r2));
        }

    // Upper and lower gums
    for (int row = 0; row < 2; ++row)
    {
        const float dir = row == 0 ? -1.f : 1.f;
        const float baseY = cy + dir * h * (0.14f + 0.04f * f.GumExposure);
        const float ry = h * (0.20f + 0.04f * f.GumExposure);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const float nx = (x - cx) / (archRx * 0.98f);
                const float ny = (y - baseY) / ry;
                const float dist = nx * nx + ny * ny;
                if (dist > 1.f)
                    continue;
                if (row == 0 && y > static_cast<int>(cy - h * 0.01f))
                    continue;
                if (row == 1 && y < static_cast<int>(cy + h * 0.01f))
                    continue;
                const float shade = 0.72f + 0.28f * (1.f - std::sqrt(dist));
                const float ridge = 0.05f * std::sin(nx * 24.f);
                blendPx(x, y, std::clamp(0.76f * shade + ridge, 0.f, 1.f),
                        std::clamp(0.39f * shade, 0.f, 1.f),
                        std::clamp(0.37f * shade, 0.f, 1.f), 1.f);
            }
    }

    auto drawTooth = [&](float tx, float ty, float tw, float th, bool upper, bool canine) {
        const int x0 = static_cast<int>(std::floor(tx - tw * 0.5f));
        const int x1 = static_cast<int>(std::ceil(tx + tw * 0.5f));
        const int y0 = static_cast<int>(std::floor(ty - th * 0.5f));
        const int y1 = static_cast<int>(std::ceil(ty + th * 0.5f));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const float u = (x - tx) / std::max(1.f, tw * 0.5f);
                const float v = (y - ty) / std::max(1.f, th * 0.5f);
                // Rounded rectangular tooth crown with optional canine point
                const float tip = canine && ((upper && v > 0.f) || (!upper && v < 0.f))
                                      ? 0.25f * f.CanineProminence * std::abs(v)
                                      : 0.f;
                const float corner = std::pow(std::abs(u) + tip, 4.f) + std::pow(std::abs(v), 4.f);
                if (corner > 1.f)
                    continue;
                const float rootGrad = upper ? std::clamp((v + 1.f) * 0.5f, 0.f, 1.f)
                                             : std::clamp((1.f - v) * 0.5f, 0.f, 1.f);
                const float spec = std::exp(-((u + 0.18f) * (u + 0.18f) * 9.f + (v - (upper ? -0.15f : 0.15f)) * (v - (upper ? -0.15f : 0.15f)) * 5.f));
                const float shade = 0.72f + 0.22f * (1.f - u * u) + 0.10f * rootGrad;
                const float r = std::clamp(f.TeethColor[0] * shade + 0.16f * spec, 0.f, 1.f);
                const float g = std::clamp(f.TeethColor[1] * shade + 0.15f * spec - 0.04f * (1.f - rootGrad), 0.f, 1.f);
                const float b = std::clamp(f.TeethColor[2] * shade + 0.12f * spec - 0.08f * (1.f - rootGrad), 0.f, 1.f);
                const float edgeAlpha = std::clamp((1.f - corner) * 5.f, 0.f, 1.f);
                blendPx(x, y, r, g, b, edgeAlpha);
            }
    };

    const float gapPx = f.CentralGap * w * 0.055f;
    const float wearScale = 1.f - 0.42f * f.WornDown;
    constexpr int kHalfCount = 5;
    for (int side : {-1, 1})
    {
        for (int i = 0; i < kHalfCount; ++i)
        {
            const float norm = (i + 0.5f) / kHalfCount;
            const float curve = 1.f - norm * norm * 0.28f;
            const float baseSlot = w * 0.072f * (0.85f + 0.25f * f.UpperArchWidth);
            const float tx = cx + side * (gapPx * 0.5f + baseSlot * (i + 0.52f) * (1.f - norm * 0.10f));
            const bool isCanine = (i == 2);
            const float upperW = baseSlot * (i == 0 ? 1.04f : i == 1 ? 0.84f : 0.90f) * (1.f - 0.08f * f.CentralGap);
            const float upperH = h * (0.20f + 0.11f * f.UpperIncisorHeight) * wearScale *
                                 (isCanine ? (0.94f + 0.16f * f.CanineProminence) : (i == 0 ? 1.04f : 0.88f)) * curve;
            const float upperY = cy - h * 0.015f - upperH * 0.5f - h * 0.025f * (1.f - curve) + h * 0.02f * f.GumExposure;
            drawTooth(tx, upperY, upperW, upperH, true, isCanine);

            const float lowerW = baseSlot * (i <= 1 ? 0.78f : 0.86f) * (1.f - 0.05f * f.CentralGap);
            const float lowerH = h * (0.16f + 0.10f * f.LowerArchHeight) * wearScale *
                                 (isCanine ? (0.96f + 0.12f * f.CanineProminence) : 0.88f) * curve;
            const float lowerY = cy + h * 0.018f + lowerH * 0.5f + h * 0.02f * (1.f - curve) - h * 0.02f * f.LowerTeeth;
            drawTooth(tx, lowerY, lowerW, lowerH, false, isCanine);
        }
    }

    return pixels;
}

struct FaceMeasurements
{
    float IpdMm = 63.f;
    float FaceWidthMm = 138.f;
    float NoseLengthMm = 52.f;
    float JawWidthMm = 108.f;
    float MouthWidthMm = 50.f;
    float HeadHeightMm = 216.f;
    float NeckLengthMm = 92.f;
};

inline FaceMeasurements ComputeFaceMeasurements(const CharacterDocument& doc, const FaceFeatures& f)
{
    float wWidth = 0.f, wJaw = 0.f, wNose = 0.f, wMouth = 0.f;
    if (doc.Model.contains("meshes") && doc.Model["meshes"].is_array())
    {
        for (const auto& mesh : doc.Model["meshes"])
        {
            if (!mesh.contains("name") || !mesh.contains("weights") || !mesh["weights"].is_array())
                continue;
            const auto name = mesh["name"].get<std::string>();
            const auto& w = mesh["weights"];
            if (name == "Face" && !w.empty() && w[0].is_number())
                wWidth = w[0].get<float>();
            if (name == "Face" && w.size() > 1 && w[1].is_number())
                wJaw = w[1].get<float>();
            if (name == "Nose" && !w.empty() && w[0].is_number())
                wNose = w[0].get<float>();
            if (name == "Mouth" && !w.empty() && w[0].is_number())
                wMouth = w[0].get<float>();
        }
    }
    const float headMul = 1.f + 0.15f * f.HeadScale;
    FaceMeasurements m;
    m.IpdMm = (62.f + 6.f * f.Regions[0] + 4.f * wWidth) * headMul;
    m.FaceWidthMm = (132.f + 22.f * wWidth + 10.f * f.Regions[0] + 6.f * f.Regions[1]) * headMul;
    m.NoseLengthMm = (46.f + 16.f * wNose + 4.f * f.Regions[0]) * headMul;
    m.JawWidthMm = (100.f + 24.f * wJaw + 8.f * f.Regions[0]) * headMul;
    m.MouthWidthMm = (44.f + 16.f * wMouth + 6.f * f.SmileWidth + 4.f * f.Regions[5]) * headMul;
    m.HeadHeightMm = (210.f + 14.f * f.Regions[0] + 8.f * f.Regions[1]) * headMul;
    m.NeckLengthMm = 92.f + 26.f * f.NeckLength;
    return m;
}
}
