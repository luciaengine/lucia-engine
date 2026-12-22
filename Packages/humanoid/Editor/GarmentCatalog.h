#pragma once

#include "CharacterDocument.h"
#include "FabricInspection.h"
#include "StarterRig.h"
#include "Tailoring.h"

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
enum class GarmentToolMode : int
{
    Select = 0,
    Pull = 1,
    Pin = 2
};

struct GarmentPin
{
    int Garment = -1;
    glm::vec3 RestPos{};
    glm::vec3 TargetPos{};
    float Radius = 0.14f;
    bool Pinned = false;
};

struct GarmentTestState
{
    std::vector<GarmentPin> Pins;

    static GarmentTestState Read(const nlohmann::json& model)
    {
        GarmentTestState state;
        if (!model.is_object() || !model.contains("asset") || !model["asset"].is_object())
            return state;
        const auto& asset = model["asset"];
        if (!asset.contains("extras") || !asset["extras"].is_object())
            return state;
        const auto& extras = asset["extras"];
        if (!extras.contains("garmentTests") || !extras["garmentTests"].is_array())
            return state;
        const auto& arr = extras["garmentTests"];
        for (const auto& entry : arr)
        {
            if (state.Pins.size() >= 32 || !entry.is_object())
                continue;
            GarmentPin pin;
            if (entry.contains("garment") && entry["garment"].is_number_integer())
                pin.Garment = std::clamp(entry["garment"].get<int>(), -1, 4);
            if (entry.contains("rest") && entry["rest"].is_array() && entry["rest"].size() == 3 &&
                std::ranges::all_of(entry["rest"], [](const nlohmann::json& v) { return v.is_number(); }))
            {
                pin.RestPos = {entry["rest"][0].get<float>(), entry["rest"][1].get<float>(),
                               entry["rest"][2].get<float>()};
            }
            if (entry.contains("target") && entry["target"].is_array() && entry["target"].size() == 3 &&
                std::ranges::all_of(entry["target"], [](const nlohmann::json& v) { return v.is_number(); }))
            {
                pin.TargetPos = {entry["target"][0].get<float>(), entry["target"][1].get<float>(),
                                 entry["target"][2].get<float>()};
            }
            if (entry.contains("radius") && entry["radius"].is_number())
                pin.Radius = std::clamp(entry["radius"].get<float>(), 0.02f, 0.8f);
            if (entry.contains("pinned") && entry["pinned"].is_boolean())
                pin.Pinned = entry["pinned"].get<bool>();
            if (std::isfinite(pin.RestPos.x + pin.RestPos.y + pin.RestPos.z +
                              pin.TargetPos.x + pin.TargetPos.y + pin.TargetPos.z))
            {
                state.Pins.push_back(pin);
            }
        }
        return state;
    }

    void Write(nlohmann::json& model) const
    {
        if (!model.is_object())
            return;
        if (Pins.empty())
        {
            if (model.contains("asset") && model["asset"].is_object() &&
                model["asset"].contains("extras") && model["asset"]["extras"].is_object())
                model["asset"]["extras"].erase("garmentTests");
            return;
        }
        auto& extras = model["asset"]["extras"];
        if (!extras.is_object())
            extras = nlohmann::json::object();
        nlohmann::json arr = nlohmann::json::array();
        const size_t limit = std::min<size_t>(Pins.size(), 32);
        for (size_t i = 0; i < limit; ++i)
        {
            const auto& p = Pins[i];
            arr.push_back({
                {"garment", std::clamp(p.Garment, -1, 4)},
                {"rest", {p.RestPos.x, p.RestPos.y, p.RestPos.z}},
                {"target", {p.TargetPos.x, p.TargetPos.y, p.TargetPos.z}},
                {"radius", std::clamp(p.Radius, 0.02f, 0.8f)},
                {"pinned", p.Pinned}
            });
        }
        extras["garmentTests"] = std::move(arr);
    }

    static void Clear(nlohmann::json& model)
    {
        if (!model.is_object() || !model.contains("asset") || !model["asset"].is_object())
            return;
        auto& asset = model["asset"];
        if (!asset.contains("extras") || !asset["extras"].is_object())
            return;
        asset["extras"].erase("garmentTests");
        asset["extras"].erase("activeGarmentTint");
        asset["extras"].erase("activeGarmentFabric");
    }

    glm::vec3 Apply(glm::vec3 pos, int garment) const
    {
        if (Pins.empty())
            return pos;
        glm::vec3 delta(0.f);
        float pinWeight = 0.f;
        for (const auto& pin : Pins)
        {
            if (pin.Garment >= 0 && garment >= 0 && pin.Garment != garment)
                continue;
            const float radius = std::max(0.02f, pin.Radius);
            const float dist = glm::distance(pos, pin.RestPos);
            if (dist >= radius)
                continue;
            const float w = 1.f - glm::smoothstep(0.f, radius, dist);
            if (pin.Pinned)
                pinWeight = std::max(pinWeight, w);
            else
                delta += (pin.TargetPos - pin.RestPos) * w;
        }
        return pos + delta * (1.f - 0.85f * pinWeight);
    }
};

struct CatalogGarment
{
    const char* Id = "";
    const char* Name = "";
    const char* Region = "";
    int FabricIndex = 0; // index into Tailoring::Fabrics (Cotton/Silk/Wool/Denim)
    std::array<float, 3> Color{0.5f, 0.5f, 0.5f};
    int Slot = 1; // 0=Scarf, 1=Jacket, 2=Belt, 3=Pants, 4=Skirt
    bool Skirt = false;
    Tailoring::Panel Fit{};
    int IconKind = 0;
};

inline std::array<CatalogGarment, 8> BuiltinGarmentCatalog()
{
    return {{
        {"foldover_sweater", "Foldover sweater", "Upper torso", 2, {0.68f, 0.69f, 0.72f}, 1, false,
         {0.12f, 0.06f, 0.04f, 0.08f}, 0},
        {"knife_pleated_skirt", "Knife-pleated skirt", "Waist & hips", 0, {0.42f, 0.56f, 0.34f}, 4, true,
         {0.02f, 0.06f, 0.24f, 0.04f}, 1},
        {"sheer_tights", "Sheer tights", "Legs", 1, {0.28f, 0.27f, 0.31f}, 3, false,
         {-0.08f, -0.10f, -0.12f, 0.02f}, 2},
        {"satin_garter", "Satin garter", "Waist & thigh", 1, {0.76f, 0.75f, 0.78f}, 2, false,
         {0.0f, 0.02f, 0.04f, 0.0f}, 3},
        {"onyx_moto_jacket", "Onyx moto jacket", "Outerwear", 3, {0.11f, 0.11f, 0.13f}, 1, false,
         {0.18f, 0.10f, 0.08f, 0.02f}, 4},
        {"slouch_knit", "Slouch knit", "Upper torso", 2, {0.23f, 0.25f, 0.28f}, 1, false,
         {0.20f, 0.18f, 0.14f, 0.12f}, 5},
        {"heather_plaid_skirt", "Heather plaid skirt", "Waist & hips", 2, {0.32f, 0.31f, 0.29f}, 4, true,
         {0.0f, 0.05f, 0.22f, 0.06f}, 6},
        {"ink_plaid_skirt", "Ink plaid skirt", "Waist & hips", 2, {0.16f, 0.19f, 0.25f}, 4, true,
         {0.0f, 0.04f, 0.20f, 0.04f}, 7},
    }};
}

inline const CatalogGarment* FindCatalogGarment(std::string_view id)
{
    static const auto kCatalog = BuiltinGarmentCatalog();
    for (const auto& item : kCatalog)
        if (id == item.Id)
            return &item;
    return nullptr;
}

inline const char* CatalogSlotMaterialName(const nlohmann::json& materials, int slot)
{
    constexpr const char* names[] = {"Scarf", "Jacket", "Belt", "Denim", "Skirt"};
    const int idx = std::clamp(slot, 0, 4);
    if (idx == 2)
    {
        if (materials.empty() ||
            !materials.back().contains("name") ||
            !materials.back()["name"].is_string() ||
            materials.back()["name"].get<std::string>() != "Belt")
            return "Boots";
    }
    return names[idx];
}

inline void ApplyCatalogGarment(CharacterDocument& doc, StarterSettings& settings,
                                FabricInspection& fabric, const CatalogGarment& item, bool isStarter)
{
    auto& extras = doc.Model["asset"]["extras"];
    if (!extras.is_object())
        extras = nlohmann::json::object();
    extras["activeGarmentCatalog"] = item.Id;

    if (isStarter)
    {
        if (item.Skirt && !settings.Skirt)
            SetSkirt(doc, settings, true);
        auto pattern = Tailoring::Read(doc.Model);
        const int slot = std::clamp(item.Slot, 0, 4);
        pattern.Panels[slot] = {item.Fit, item.Fit};
        pattern.Material[slot] = std::clamp(item.FabricIndex, 0, int(Tailoring::Fabrics.size()) - 1);
        pattern.Store(doc.Model);
        if (doc.Model.contains("materials") && doc.Model["materials"].is_array())
        {
            const std::string target = CatalogSlotMaterialName(doc.Model["materials"], slot);
            for (auto& mat : doc.Model["materials"])
            {
                if (!mat.is_object() || !mat.contains("name") || !mat["name"].is_string())
                    continue;
                if (mat["name"].get<std::string>() != target)
                    continue;
                auto& pbr = mat["pbrMetallicRoughness"];
                if (!pbr.is_object())
                    pbr = nlohmann::json::object();
                pbr["baseColorFactor"] = {item.Color[0], item.Color[1], item.Color[2], 1.f};
                pbr["roughnessFactor"] = Tailoring::Fabrics[pattern.Material[slot]].Roughness;
            }
        }
        fabric.Selected = slot;
        fabric.Visible[slot] = true;
    }
    else
    {
        extras["activeGarmentTint"] = {item.Color[0], item.Color[1], item.Color[2], float(item.Slot)};
        extras["activeGarmentFabric"] = item.FabricIndex;
        fabric.Selected = std::clamp(item.Slot, 0, 4);
        fabric.Visible[fabric.Selected] = true;
    }
}

/// Full-bleed CPU studio thumbnail renderer for catalog garments (no letterboxing bars).
inline std::vector<uint8_t> RenderCatalogGarmentThumbnail(const CatalogGarment& item,
                                                          int width = 128, int height = 128)
{
    width = std::max(16, width);
    height = std::max(16, height);
    std::vector<uint8_t> pixels(size_t(width * height * 4), 255);

    const glm::vec3 base(item.Color[0], item.Color[1], item.Color[2]);
    auto toSrgbByte = [](float linear) -> uint8_t {
        linear = std::clamp(linear, 0.f, 1.f);
        const float s = linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f;
        return uint8_t(std::lround(std::clamp(s, 0.f, 1.f) * 255.f));
    };

    for (int y = 0; y < height; ++y)
    {
        const float v = (y + 0.5f) / float(height);
        for (int x = 0; x < width; ++x)
        {
            const float u = (x + 0.5f) / float(width);
            const float cx = u - 0.5f;
            const float cy = v - 0.5f;
            // Sleek neutral dark-gray studio backdrop with soft radial falloff (matches dark editor theme).
            const float rad = std::sqrt(cx * cx * 1.4f + cy * cy * 1.4f);
            float bg = std::clamp(0.072f - 0.036f * rad - 0.010f * (v - 0.5f), 0.028f, 0.082f);
            // Soft contact shadow below garment
            const float shY = (v - 0.86f) / 0.08f;
            const float shX = cx / 0.28f;
            const float shadow = std::exp(-(shX * shX + shY * shY)) * 0.024f;
            bg = std::max(0.014f, bg - shadow);
            glm::vec3 col(bg, bg, bg * 1.03f);

            bool inside = false;
            float shade = 1.f;
            glm::vec3 tint = base;

            const int kind = item.IconKind;
            if (kind == 0 || kind == 5) // Sweater / Slouch knit
            {
                const float torsoHalfW = (kind == 5) ? 0.18f : 0.16f;
                const bool inTorso = std::abs(cx) < torsoHalfW && v >= 0.20f && v <= 0.78f;
                const float armOff = std::abs(cx) - torsoHalfW;
                const float armDrop = (kind == 5) ? 0.21f : 0.185f;
                const float armY = 0.24f + armOff * (kind == 5 ? 1.5f : 1.7f);
                const bool inSleeves = armOff >= -0.02f && armOff <= armDrop && v >= armY && v <= armY + 0.17f;
                const bool neckHole = std::abs(cx) < 0.085f && v < 0.26f &&
                                      ((cx / 0.085f) * (cx / 0.085f) + ((v - 0.20f) / 0.06f) * ((v - 0.20f) / 0.06f)) < 1.f;
                if ((inTorso || inSleeves) && !neckHole)
                {
                    inside = true;
                    const float rib = 0.93f + 0.07f * std::sin(u * 140.f);
                    const float fold = 0.86f + 0.14f * std::cos(cx * 14.f + v * 6.f);
                    const float knit = 0.96f + 0.04f * std::sin(v * 180.f + u * 20.f);
                    const float collar = (kind == 0 && v < 0.30f && std::abs(cx) < 0.19f) ? 1.08f : 1.f;
                    const float hem = (v > 0.71f) ? 0.85f : 1.f;
                    shade = rib * fold * knit * collar * hem;
                }
            }
            else if (kind == 1 || kind == 6 || kind == 7) // Pleated / Plaid skirts
            {
                const float t = (v - 0.18f) / 0.64f;
                if (t >= 0.f && t <= 1.f)
                {
                    const float halfW = 0.19f + 0.18f * t;
                    if (std::abs(cx) <= halfW)
                    {
                        inside = true;
                        const float normX = cx / std::max(0.01f, halfW);
                        const float pleatFreq = (kind == 1) ? 11.f : 9.f;
                        const float pleat = std::sin(normX * 3.14159f * pleatFreq);
                        const float crease = 0.70f + 0.30f * (0.5f + 0.5f * pleat);
                        const float band = t < 0.10f ? 0.80f : 1.f;
                        shade = crease * band * (1.06f - 0.18f * std::abs(normX));
                        if (kind == 6 || kind == 7)
                        {
                            const float pu = std::fmod(std::abs(normX * 4.f + 10.f), 1.f);
                            const float pv = std::fmod(t * 5.f, 1.f);
                            const bool stripeX = (pu < 0.16f || (pu > 0.48f && pu < 0.56f));
                            const bool stripeY = (pv < 0.14f || (pv > 0.48f && pv < 0.55f));
                            if (stripeX || stripeY)
                                tint = glm::mix(tint, kind == 6 ? glm::vec3(0.68f, 0.66f, 0.63f)
                                                                : glm::vec3(0.55f, 0.62f, 0.74f),
                                                (stripeX && stripeY) ? 0.72f : 0.45f);
                            else if (std::fmod(std::abs(normX * 4.f + 10.f), 1.f) > 0.72f)
                                tint *= 0.80f;
                        }
                        else
                        {
                            // Olive crisp highlight on knife pleats
                            shade *= 0.92f + 0.18f * (pleat > 0.f ? pleat : 0.f);
                        }
                    }
                }
            }
            else if (kind == 2) // Sheer tights
            {
                const float t = (v - 0.14f) / 0.74f;
                if (t >= 0.f && t <= 1.f)
                {
                    const bool waist = t < 0.22f && std::abs(cx) < (0.145f - 0.05f * t);
                    const float legSpread = 0.075f - 0.01f * t;
                    const float legHalf = 0.055f - 0.022f * t;
                    const bool legL = t >= 0.18f && std::abs(cx + legSpread) < legHalf;
                    const bool legR = t >= 0.18f && std::abs(cx - legSpread) < legHalf;
                    if (waist || legL || legR)
                    {
                        inside = true;
                        const float local = waist ? (cx / 0.14f) : ((std::abs(cx) - legSpread) / std::max(0.01f, legHalf));
                        const float sheen = 1.0f - 0.42f * local * local;
                        shade = 0.62f + 0.65f * sheen;
                        col = glm::mix(col, tint * shade, 0.86f);
                        inside = false; // blended sheerly
                    }
                }
            }
            else if (kind == 3) // Satin garter ribbon
            {
                const bool band = std::abs(v - 0.34f) < 0.032f && std::abs(cx) < 0.21f;
                const float bowX = std::abs(cx);
                const float bowL = (bowX > 0.01f && bowX < 0.16f &&
                                    std::abs(v - 0.34f) < (0.045f * std::sin(bowX / 0.16f * 3.14159f) + 0.018f));
                const float tailL = v > 0.35f && v < 0.78f && std::abs(cx + 0.045f + (v - 0.35f) * 0.08f) < 0.028f;
                const float tailR = v > 0.35f && v < 0.72f && std::abs(cx - 0.045f - (v - 0.35f) * 0.10f) < 0.026f;
                const bool knot = std::abs(cx) < 0.035f && std::abs(v - 0.34f) < 0.036f;
                if (band || bowL || tailL || tailR || knot)
                {
                    inside = true;
                    const float silk = 0.85f + 0.25f * std::sin(u * 28.f + v * 16.f);
                    shade = knot ? 0.82f : silk;
                }
            }
            else if (kind == 4) // Onyx moto jacket
            {
                const bool inTorso = std::abs(cx) < 0.155f && v >= 0.18f && v <= 0.76f;
                const float armOff = std::abs(cx) - 0.155f;
                const float armY = 0.22f + armOff * 1.45f;
                const bool inSleeves = armOff >= -0.02f && armOff <= 0.185f && v >= armY && v <= armY + 0.15f;
                const bool vNeck = std::abs(cx) < (0.09f * (1.f - (v - 0.18f) / 0.32f)) && v >= 0.18f && v <= 0.42f;
                if ((inTorso || inSleeves) && !vNeck)
                {
                    inside = true;
                    const float leather = 0.78f + 0.48f * std::pow(std::max(0.f, std::cos(cx * 22.f - v * 9.f)), 4.f);
                    const bool zip = std::abs(cx - (0.04f - (v - 0.18f) * 0.07f)) < 0.008f && v > 0.26f;
                    const bool lapel = v >= 0.19f && v <= 0.36f && std::abs(std::abs(cx) - (0.075f - (v - 0.19f) * 0.22f)) < 0.022f;
                    shade = leather * 0.42f * (lapel ? 1.55f : 1.f);
                    if (zip)
                    {
                        tint = glm::vec3(0.75f, 0.77f, 0.80f);
                        shade = 0.95f;
                    }
                }
            }

            if (inside)
                col = tint * shade;

            const size_t k = size_t((y * width + x) * 4);
            pixels[k + 0] = toSrgbByte(col.r);
            pixels[k + 1] = toSrgbByte(col.g);
            pixels[k + 2] = toSrgbByte(col.b);
            pixels[k + 3] = 255;
        }
    }
    return pixels;
}
}
