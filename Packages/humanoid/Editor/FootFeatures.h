#pragma once

#include "CharacterDocument.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Humanoid
{
/// Persistent foot & toe shape/pose settings stored under `model["asset"]["extras"]["footFeatures"]`.
struct FootFeatures
{
    // Index 0 = Big toe (0 mm reference), indices 1..4 = toes 2..5 in [-35, +25] mm.
    std::array<float, 5> ToeOffsetsMm{0.f, -5.f, -12.f, -20.f, -29.f};
    float ArchHeight = 0.35f;    // 0..1
    float InstepHeight = 0.45f;  // 0..1
    float ForefootWidth = 0.50f; // 0..1
    float ToeSpread = 0.25f;     // 0..1
    float ToeCurl = 0.0f;        // 0..1
    float AnklePitch = 0.0f;     // -30..30 deg
    bool IncludeToePose = true;

    static FootFeatures Read(const nlohmann::json& model)
    {
        FootFeatures f;
        if (!model.is_object() || !model.contains("asset") || !model["asset"].is_object())
            return f;
        const auto& asset = model["asset"];
        if (!asset.contains("extras") || !asset["extras"].is_object())
            return f;
        const auto& extras = asset["extras"];
        if (!extras.contains("footFeatures") || !extras["footFeatures"].is_object())
            return f;
        const auto& j = extras["footFeatures"];
        auto readF = [&](const char* k, float& out, float lo, float hi) {
            if (j.contains(k) && j[k].is_number())
                out = std::clamp(j[k].get<float>(), lo, hi);
        };
        if (j.contains("toeOffsetsMm") && j["toeOffsetsMm"].is_array())
        {
            f.ToeOffsetsMm[0] = 0.f;
            for (size_t i = 1; i < 5 && i < j["toeOffsetsMm"].size(); ++i)
                if (j["toeOffsetsMm"][i].is_number())
                    f.ToeOffsetsMm[i] = std::clamp(j["toeOffsetsMm"][i].get<float>(), -35.f, 25.f);
        }
        readF("archHeight", f.ArchHeight, 0.f, 1.f);
        readF("instepHeight", f.InstepHeight, 0.f, 1.f);
        readF("forefootWidth", f.ForefootWidth, 0.f, 1.f);
        readF("toeSpread", f.ToeSpread, 0.f, 1.f);
        readF("toeCurl", f.ToeCurl, 0.f, 1.f);
        readF("anklePitch", f.AnklePitch, -30.f, 30.f);
        if (j.contains("includeToePose") && j["includeToePose"].is_boolean())
            f.IncludeToePose = j["includeToePose"].get<bool>();
        return f;
    }

    void Write(nlohmann::json& model) const
    {
        if (!model.is_object())
            return;
        auto& extras = model["asset"]["extras"];
        if (!extras.is_object())
            extras = nlohmann::json::object();
        std::array<float, 5> clamped = ToeOffsetsMm;
        clamped[0] = 0.f;
        for (size_t i = 1; i < 5; ++i)
            clamped[i] = std::clamp(clamped[i], -35.f, 25.f);
        extras["footFeatures"] = {
            {"toeOffsetsMm", clamped},
            {"archHeight", std::clamp(ArchHeight, 0.f, 1.f)},
            {"instepHeight", std::clamp(InstepHeight, 0.f, 1.f)},
            {"forefootWidth", std::clamp(ForefootWidth, 0.f, 1.f)},
            {"toeSpread", std::clamp(ToeSpread, 0.f, 1.f)},
            {"toeCurl", std::clamp(ToeCurl, 0.f, 1.f)},
            {"anklePitch", std::clamp(AnklePitch, -30.f, 30.f)},
            {"includeToePose", IncludeToePose}
        };
    }
};

inline void ApplyFootQuickShape(FootFeatures& f, int kind)
{
    if (kind == 0) // Slender
    {
        f.ForefootWidth = 0.25f;
        f.ArchHeight = 0.62f;
        f.InstepHeight = 0.58f;
        f.ToeSpread = 0.12f;
        f.ToeCurl = 0.05f;
    }
    else if (kind == 1) // Curled
    {
        f.ToeCurl = 0.58f;
        f.ToeSpread = 0.10f;
        f.ArchHeight = 0.50f;
    }
    else if (kind == 2) // Rounded
    {
        f.ForefootWidth = 0.72f;
        f.ArchHeight = 0.30f;
        f.InstepHeight = 0.42f;
        f.ToeSpread = 0.42f;
        f.ToeCurl = 0.08f;
    }
}

inline void ApplyToeOutlinePreset(FootFeatures& f, int kind)
{
    if (kind == 0) // Tapered
        f.ToeOffsetsMm = {0.f, -6.f, -13.f, -21.f, -30.f};
    else if (kind == 1) // Second leads
        f.ToeOffsetsMm = {0.f, 10.f, 3.f, -10.f, -22.f};
    else if (kind == 2) // Level front
        f.ToeOffsetsMm = {0.f, 0.f, -2.f, -6.f, -13.f};
}

struct ShippedFootPreset
{
    const char* Name = "";
    FootFeatures Features{};
};

inline std::array<ShippedFootPreset, 4> ShippedFootPresets()
{
    ShippedFootPreset a;
    a.Name = "Defined instep";
    a.Features.ArchHeight = 0.72f;
    a.Features.InstepHeight = 0.76f;
    a.Features.ForefootWidth = 0.42f;
    a.Features.ToeOffsetsMm = {0.f, -5.f, -12.f, -20.f, -28.f};

    ShippedFootPreset b;
    b.Name = "Soft Porcelain";
    b.Features.ArchHeight = 0.48f;
    b.Features.InstepHeight = 0.52f;
    b.Features.ForefootWidth = 0.48f;
    b.Features.ToeSpread = 0.18f;
    b.Features.ToeOffsetsMm = {0.f, 4.f, -2.f, -12.f, -22.f};

    ShippedFootPreset c;
    c.Name = "Forefoot contact";
    c.Features.ArchHeight = 0.24f;
    c.Features.InstepHeight = 0.34f;
    c.Features.ForefootWidth = 0.74f;
    c.Features.ToeSpread = 0.48f;
    c.Features.ToeOffsetsMm = {0.f, 0.f, -2.f, -7.f, -14.f};

    ShippedFootPreset d;
    d.Name = "Slender study";
    d.Features.ArchHeight = 0.65f;
    d.Features.InstepHeight = 0.60f;
    d.Features.ForefootWidth = 0.26f;
    d.Features.ToeSpread = 0.12f;
    d.Features.ToeCurl = 0.16f;
    d.Features.ToeOffsetsMm = {0.f, 11.f, 3.f, -10.f, -23.f};

    return {a, b, c, d};
}

inline void ApplyShippedFootPreset(CharacterDocument& doc, const ShippedFootPreset& preset, bool includeToePose)
{
    auto cur = FootFeatures::Read(doc.Model);
    const float prevCurl = cur.ToeCurl;
    const float prevPitch = cur.AnklePitch;
    cur = preset.Features;
    cur.IncludeToePose = includeToePose;
    if (!includeToePose)
    {
        cur.ToeCurl = prevCurl;
        cur.AnklePitch = prevPitch;
    }
    cur.Write(doc.Model);
}

inline float ToeOutlineNormY(float mm)
{
    // +25 mm maps near top (0.14), 0 mm sits at baseline (0.48), -35 mm sits near bottom (0.86)
    return std::clamp(0.48f - (mm / 35.f) * 0.36f, 0.10f, 0.88f);
}

/// Renders an RGBA8 interactive toe silhouette card matching upstream's Toe outline widget.
inline std::vector<uint8_t> RenderToeOutlineDiagram(const FootFeatures& f, int w, int h)
{
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 0);
    auto setPx = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return;
        const size_t k = (static_cast<size_t>(y) * w + x) * 4;
        px[k] = r;
        px[k + 1] = g;
        px[k + 2] = b;
        px[k + 3] = a;
    };
    auto blendPx = [&](int x, int y, float r, float g, float b, float a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.f)
            return;
        const size_t k = (static_cast<size_t>(y) * w + x) * 4;
        px[k] = static_cast<uint8_t>(std::clamp(px[k] * (1.f - a) + r * 255.f * a, 0.f, 255.f));
        px[k + 1] = static_cast<uint8_t>(std::clamp(px[k + 1] * (1.f - a) + g * 255.f * a, 0.f, 255.f));
        px[k + 2] = static_cast<uint8_t>(std::clamp(px[k + 2] * (1.f - a) + b * 255.f * a, 0.f, 255.f));
        px[k + 3] = 255;
    };

    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            setPx(x, y, 26, 26, 30);

    // Dotted horizontal Big-toe baseline (0 mm)
    const int baseY = static_cast<int>(h * ToeOutlineNormY(0.f));
    for (int x = 8; x < w - 8; ++x)
        if ((x / 4) % 2 == 0)
            blendPx(x, baseY, 0.55f, 0.55f, 0.62f, 0.55f);

    // Subtle reference lines at +15mm and -15mm
    for (float mm : {15.f, -15.f})
    {
        const int gy = static_cast<int>(h * ToeOutlineNormY(mm));
        for (int x = 8; x < w - 8; ++x)
            if ((x / 6) % 2 == 0)
                blendPx(x, gy, 0.35f, 0.35f, 0.40f, 0.25f);
    }

    constexpr std::array<float, 5> kToeWidthRatio{0.135f, 0.112f, 0.104f, 0.095f, 0.084f};
    for (int i = 0; i < 5; ++i)
    {
        const float cx = w * (0.12f + 0.19f * i);
        const float rw = w * kToeWidthRatio[i] * 0.5f;
        const float topY = h * ToeOutlineNormY(i == 0 ? 0.f : f.ToeOffsetsMm[i]);
        const float botY = h * 0.98f;
        const int x0 = std::max(0, static_cast<int>(std::floor(cx - rw - 2)));
        const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + rw + 2)));
        const int y0 = std::max(0, static_cast<int>(std::floor(topY - 2)));
        const int y1 = std::min(h - 1, static_cast<int>(std::ceil(botY)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const float dx = std::abs(x - cx);
                float dist = -1.f;
                if (y < topY + rw)
                {
                    const float dy = (topY + rw) - y;
                    dist = std::sqrt(dx * dx + dy * dy) - rw;
                }
                else
                {
                    dist = dx - rw;
                }
                if (dist <= 0.f)
                {
                    const float shade = 0.22f - 0.06f * (static_cast<float>(y - y0) / std::max(1, y1 - y0));
                    blendPx(x, y, shade, shade, shade + 0.02f, 1.f);
                    if (dist >= -1.6f)
                        blendPx(x, y, 0.62f, 0.60f, 0.66f, 0.85f);
                }
            }
        // Dashed red offset indicator when toe differs from Big-toe baseline
        if (i > 0 && std::abs(f.ToeOffsetsMm[i]) > 2.f)
        {
            const int ya = std::min(baseY, static_cast<int>(topY));
            const int yb = std::max(baseY, static_cast<int>(topY));
            for (int y = ya; y <= yb; ++y)
                if (((y - ya) / 3) % 2 == 0)
                    blendPx(static_cast<int>(cx), y, 0.88f, 0.30f, 0.28f, 0.9f);
        }
    }
    return px;
}

struct FootMeasurements
{
    float LengthMm = 248.f;
    float ForefootWidthMm = 92.f;
    float InstepHeightMm = 64.f;
    float EuSize = 39.f;
    float UsSize = 7.5f;
    std::array<float, 5> ToeOffsetsMm{};
};

inline FootMeasurements ComputeFootMeasurements(const CharacterDocument& doc, const FootFeatures& f)
{
    float footLenW = 0.f;
    if (doc.Model.contains("meshes") && doc.Model["meshes"].is_array())
    {
        for (const auto& mesh : doc.Model["meshes"])
            if (mesh.contains("name") && mesh["name"] == "Left foot" &&
                mesh.contains("weights") && mesh["weights"].is_array() && !mesh["weights"].empty() &&
                mesh["weights"][0].is_number())
                footLenW = mesh["weights"][0].get<float>();
    }
    const float maxToe = std::max({0.f, f.ToeOffsetsMm[1], f.ToeOffsetsMm[2], f.ToeOffsetsMm[3], f.ToeOffsetsMm[4]});
    FootMeasurements m;
    m.LengthMm = 236.f + 42.f * footLenW + maxToe;
    m.ForefootWidthMm = 82.f + 22.f * f.ForefootWidth;
    m.InstepHeightMm = 56.f + 18.f * f.InstepHeight + 6.f * f.ArchHeight;
    m.EuSize = std::round((m.LengthMm * 0.15f + 1.5f) * 2.f) * 0.5f;
    m.UsSize = std::round((m.EuSize - 31.5f) * 2.f) * 0.5f;
    m.ToeOffsetsMm = f.ToeOffsetsMm;
    return m;
}
}
