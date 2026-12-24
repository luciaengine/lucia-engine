#pragma once

#include "CharacterDocument.h"
#include "CharacterOutput.h"
#include "../Native/DnaProvider.h"
#include "FaceShape.h"
#include "FaceFeatures.h"
#include "FootFeatures.h"
#include "FabricInspection.h"
#include "GarmentCatalog.h"
#include "Tailoring.h"
#include "../Native/LayerContact.h"
#include "DrawingFit.h"
#include "../Native/FacePlayback.h"
#include "SceneHead.h"
#include "StarterRig.h"
#include "Sculpt.h"
#include "DigitDetail.h"
#include "PreviewRig.h"
#include "Image/PixelImage.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Types/StringUtils.h"
#include "Types/ParseNumber.h"
#include "Types/Fnv1a.h"
#include "Assets/ModelAsset.h"
#include "UndoRedo/UndoRedoService.h"
#include "JobSystem/ParallelAlgorithms.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace GameEngine::Humanoid
{
// A revision owns the editable GLB metadata, never its mesh and texture buffers.
// Replacing the document expires the target even when the same panel stays open.
class AuthoringHistory
{
    using History = Editor::UndoRedoService;
    using Snapshot = History::SnapshotTarget::Snapshot;
    struct Target
    {
        CharacterDocument& Document;
        StarterSettings& Settings;
        std::function<void()> Refresh;
    };
    using Handle = std::weak_ptr<Target>;

    static bool Capture(const Handle& handle, Snapshot& bytes)
    {
        auto target = handle.lock();
        if (!target)
            return false;
        const auto& s = target->Settings;
        bytes = nlohmann::json::to_cbor({target->Document.Model, s.Duration, s.Lift, s.Sway,
                                         s.Damping, s.Skirt, s.Action, s.Detailed});
        return true;
    }

    static bool Restore(const Handle& handle, const Snapshot& bytes)
    {
        auto target = handle.lock();
        if (!target)
            return false;
        auto state = nlohmann::json::from_cbor(bytes);
        const auto current = Tailoring::Read(target->Document.Model);
        const auto restored = Tailoring::Read(state[0]);
        auto geometry = [](const nlohmann::json& model) -> const nlohmann::json& {
            static const nlohmann::json empty;
            const auto& extras = model.at("asset").at("extras");
            return extras.contains("garmentGeometry") ? extras["garmentGeometry"] : empty;
        };
        const bool changedMesh = target->Settings.Skirt != state[5].get<bool>() ||
            (state[0].contains("asset") && state[0]["asset"].contains("extras") &&
             state[0]["asset"]["extras"].contains("humanoid") &&
             (current.Cuts != restored.Cuts || current.Join != restored.Join || current.Pieces != restored.Pieces ||
              current.Seams != restored.Seams ||
              geometry(target->Document.Model) != geometry(state[0])));
        target->Settings = {state[1].get<float>(), state[2].get<float>(), state[3].get<float>(),
                            state[4].get<float>(), state[5].get<bool>(), state[6].get<Motion>(), state[7].get<bool>()};
        target->Document.Model = std::move(state[0]);
        if (changedMesh)
        {
            const auto& saved = target->Document.Model["asset"]["extras"]["humanoid"];
            auto original = target->Settings;
            original.Duration = saved["duration"];
            original.Lift = saved["lift"];
            original.Sway = saved["sway"];
            original.Damping = saved["damping"];
            original.Action = static_cast<Motion>(saved["action"].get<int>());
            RebuildPanels(target->Document,original);
        }
        return true;
    }

    static void Notify(const Handle& handle, Editor::EditChangeKind kind)
    {
        if (auto target = handle.lock(); target && target->Refresh && kind == Editor::EditChangeKind::UndoRedo)
            target->Refresh();
    }

    History::InteractiveEdit m_Edit;
    std::shared_ptr<Target> m_Target;

public:
    void Attach(CharacterDocument& doc, StarterSettings& settings, std::function<void()> refresh)
    {
        m_Target.reset();
        m_Edit.Cancel();
        m_Target = std::make_shared<Target>(Target{doc, settings, std::move(refresh)});
    }

    void Begin(History* undo, const std::string& name)
    {
        if (undo && !m_Edit)
            m_Edit = undo->BeginInteractiveEdit(name, History::SnapshotTarget(Handle(m_Target), Capture, Restore, Notify));
    }

    template <typename Apply>
    void Preview(Apply apply)
    {
        if (m_Edit)
            m_Edit.Preview(apply);
        else
            apply();
    }

    void Commit() { m_Edit.Commit(); }
};

class CharacterPreview
{
    using Json = nlohmann::json;
    std::unique_ptr<ModelAsset> m_Model;
    std::vector<size_t> m_MeshIds;
    struct MaterialMaps
    {
        size_t BaseColor = SIZE_MAX;
        size_t Normal = SIZE_MAX;
        size_t MetallicRoughness = SIZE_MAX;
        size_t Occlusion = SIZE_MAX;
        size_t Emissive = SIZE_MAX;
        float NormalScale = 1.f;
        float OcclusionStrength = 1.f;
        float MetallicFactor = 1.f;
        float RoughnessFactor = 1.f;
        glm::vec3 EmissiveFactor{0.f};
    };

    std::vector<Image::Image8> m_BaseColors;
    std::vector<MaterialMaps> m_MaterialMaps;

    static glm::vec4 SampleImage(const Image::Image8& img, glm::vec2 uv)
    {
        const float fu = uv.x - std::floor(uv.x);
        const float fv = uv.y - std::floor(uv.y);
        const float px = fu * float(img.Width) - .5f;
        const float py = fv * float(img.Height) - .5f;
        const int bx = static_cast<int>(std::floor(px));
        const int by = static_cast<int>(std::floor(py));
        const float wx = px - float(bx);
        const float wy = py - float(by);
        const int w = int(img.Width);
        const int h = int(img.Height);
        const int x0 = bx < 0 ? w - 1 : (bx >= w ? 0 : bx);
        const int y0 = by < 0 ? h - 1 : (by >= h ? 0 : by);
        const int x1 = (x0 + 1 == w) ? 0 : x0 + 1;
        const int y1 = (y0 + 1 == h) ? 0 : y0 + 1;
        const uint8_t* data = img.Pixels.data();
        const uint8_t* p00 = data + (size_t(y0) * size_t(w) + size_t(x0)) * 4;
        const uint8_t* p10 = data + (size_t(y0) * size_t(w) + size_t(x1)) * 4;
        const uint8_t* p01 = data + (size_t(y1) * size_t(w) + size_t(x0)) * 4;
        const uint8_t* p11 = data + (size_t(y1) * size_t(w) + size_t(x1)) * 4;
        const float w00 = (1.f - wx) * (1.f - wy);
        const float w10 = wx * (1.f - wy);
        const float w01 = (1.f - wx) * wy;
        const float w11 = wx * wy;
        return glm::vec4(
            w00 * p00[0] + w10 * p10[0] + w01 * p01[0] + w11 * p11[0],
            w00 * p00[1] + w10 * p10[1] + w01 * p01[1] + w11 * p11[1],
            w00 * p00[2] + w10 * p10[2] + w01 * p01[2] + w11 * p11[2],
            w00 * p00[3] + w10 * p10[3] + w01 * p01[3] + w11 * p11[3]);
    }

    struct Surface
    {
        const Image::Image8* Image = nullptr;
        const Image::Image8* NormalMap = nullptr;
        const Image::Image8* MetallicRoughnessMap = nullptr;
        const Image::Image8* OcclusionMap = nullptr;
        const Image::Image8* EmissiveMap = nullptr;
        float NormalScale = 1.f;
        float OcclusionStrength = 1.f;
        float MetallicFactor = 1.f;
        float RoughnessFactor = 1.f;
        glm::vec3 EmissiveFactor{0.f};
        float Cutoff = 0.f;
        glm::vec2 UV[3]{};
        glm::vec3 Normal[3]{};
        glm::vec3 Tangent{};
        glm::vec3 Bitangent{};
        bool HasTangentFrame = false;
        glm::vec3 Tongue{};
        glm::vec3 DyeColor{0.f};
        float DyeStrength = 0.f;
        glm::vec3 DyeMask{1.f};

        bool HasPbrMaps() const
        {
            return NormalMap || MetallicRoughnessMap || OcclusionMap || EmissiveMap;
        }

        // Repeat across UV seams and filter the mask with the color.
        glm::vec4 Sample(glm::vec2 uv) const
        {
            return SampleImage(*Image, uv);
        }
    };
    struct MeshSurface
    {
        const Image::Image8* Image = nullptr;
        const Image::Image8* NormalMap = nullptr;
        const Image::Image8* MetallicRoughnessMap = nullptr;
        const Image::Image8* OcclusionMap = nullptr;
        const Image::Image8* EmissiveMap = nullptr;
        float NormalScale = 1.f;
        float OcclusionStrength = 1.f;
        float MetallicFactor = 1.f;
        float RoughnessFactor = 1.f;
        glm::vec3 EmissiveFactor{0.f};
        float Cutoff = 0.f;
        size_t MeshId = 0;
        size_t MeshIndex = 0;
        bool PbrShading = false;
        glm::vec3 DyeColor{0.f};
        float DyeStrength = 0.f;
    };

    struct DrawTri
    {
        glm::vec3 A{}, B{}, C{};
        glm::vec3 P{}, Q{}, R{};
        glm::vec3 Color{};
        glm::vec3 LinearTint{1.f};
        glm::vec3 Light{};
        glm::vec2 UV[3]{};
        glm::vec3 Normal[3]{};
        glm::vec3 Tangent{};
        glm::vec3 Bitangent{};
        glm::vec3 EyeRest[3]{};
        glm::vec3 Tongue{};
        glm::vec3 DyeMask{1.f};
        uint32_t SurfaceIdx = 0;
        bool HasTangentFrame = false;
        float Det = 0.f;
        int X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
    };

    std::vector<float> m_Depth;
    std::vector<size_t> m_Parts;
    size_t m_Current = 0;
    std::vector<glm::vec3> m_Points;
    std::vector<uint8> m_Pixels;
    int m_BgW = 0, m_BgH = 0;
    std::vector<uint8> m_BgCache;
    std::vector<MeshSurface> m_MeshSurfaces;
    std::vector<DrawTri> m_DrawTris;
    std::vector<std::vector<uint32_t>> m_BandTris;
    glm::vec3 m_Center{};
    glm::vec3 m_Min{}, m_Max{};
    float m_Span = 2.f;

    static uint8_t LinearToSrgbByte(float c)
    {
        static const std::array<uint8_t, 2049> kLut = [] {
            std::array<uint8_t, 2049> lut{};
            for (size_t i = 0; i < lut.size(); ++i)
            {
                const float x = float(i) / 2048.f;
                const float s = x <= .0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.f / 2.4f) - .055f;
                lut[i] = static_cast<uint8_t>(std::clamp(s * 255.f, 0.f, 255.f));
            }
            return lut;
        }();
        const float clamped = std::clamp(c, 0.f, 1.f);
        return kLut[static_cast<size_t>(clamped * 2048.f + .5f)];
    }

    static glm::vec3 SrgbToLinear(glm::vec3 c)
    {
        c = glm::clamp(c, 0.f, 1.f);
        return c * c;
    }

    static glm::vec3 EvalGgxLight(glm::vec3 N, glm::vec3 V, glm::vec3 L, glm::vec3 lightColor,
                                  glm::vec3 albedo, float metallic, float roughness, glm::vec3 f0)
    {
        const float nDotL = std::max(glm::dot(N, L), 0.f);
        if (nDotL <= 0.f)
            return glm::vec3(0.f);
        const float nDotV = std::max(glm::dot(N, V), 1e-4f);
        const glm::vec3 H = glm::normalize(V + L);
        const float nDotH = std::max(glm::dot(N, H), 0.f);
        const float hDotV = std::max(glm::dot(H, V), 0.f);

        const float a = roughness * roughness;
        const float a2 = a * a;
        const float denom = nDotH * nDotH * (a2 - 1.f) + 1.f;
        const float D = a2 / std::max(3.14159265f * denom * denom, 1e-6f);

        const float k = ((roughness + 1.f) * (roughness + 1.f)) * .125f;
        const float gV = nDotV / (nDotV * (1.f - k) + k);
        const float gL = nDotL / (nDotL * (1.f - k) + k);
        const float G = gV * gL;

        const float om = std::max(1.f - hDotV, 0.f);
        const float om2 = om * om;
        const float fresnelPow = om2 * om2 * om;
        const glm::vec3 F = f0 + (glm::vec3(1.f) - f0) * fresnelPow;

        const glm::vec3 spec = (D * G * F) / std::max(4.f * nDotV * nDotL, 1e-4f);
        const glm::vec3 kD = (glm::vec3(1.f) - F) * (1.f - metallic);
        const glm::vec3 diff = kD * albedo * (1.f / 3.14159265f);
        return (diff + spec) * lightColor * nDotL;
    }

    void RasterizeTri(const DrawTri& tri, const MeshSurface& surf, int bandY0, int bandY1)
    {
        const int yStart = std::max(tri.Y0, bandY0);
        const int yEnd = std::min(tri.Y1, bandY1);
        if (yStart > yEnd || tri.X0 > tri.X1)
            return;

        static const glm::vec3 kKeyDir = glm::normalize(glm::vec3(-.34f, .55f, .76f));
        static const glm::vec3 kFillDir = glm::normalize(glm::vec3(.55f, .25f, .50f));
        static const glm::vec3 kRimDir = glm::normalize(glm::vec3(.0f, .42f, -.90f));
        constexpr glm::vec3 kViewDir(0.f, 0.f, 1.f);

        const glm::vec3 a = tri.A, b = tri.B, c = tri.C;
        const float invDet = 1.f / tri.Det;
        const float dvDx = (c.y - a.y) * invDet;
        const float dvDy = -(c.x - a.x) * invDet;
        const float dwDx = -(b.y - a.y) * invDet;
        const float dwDy = (b.x - a.x) * invDet;

        const glm::vec3 color = tri.Color;
        const bool pbrShading = surf.PbrShading;
        const bool hasSurfaceImage = (surf.Image != nullptr);
        const bool hasUvSrc = hasSurfaceImage || pbrShading;

        float vRow = ((float(tri.X0) - a.x) * (c.y - a.y) - (float(yStart) - a.y) * (c.x - a.x)) * invDet;
        float wRow = ((b.x - a.x) * (float(yStart) - a.y) - (b.y - a.y) * (float(tri.X0) - a.x)) * invDet;
        for (int y = yStart; y <= yEnd; ++y, vRow += dvDy, wRow += dwDy)
        {
            float v = vRow;
            float w = wRow;
            const int rowOff = y * Width;
            for (int x = tri.X0; x <= tri.X1; ++x, v += dvDx, w += dwDx)
            {
                const float u = 1.f - v - w;
                if (u < 0.f || v < 0.f || w < 0.f)
                    continue;
                const int k = rowOff + x;
                const float z = u * a.z + v * b.z + w * c.z;
                if (z <= m_Depth[k])
                    continue;
                glm::vec2 uv{};
                bool hasUv = false;
                glm::vec4 sample(255.f);
                if (hasUvSrc)
                {
                    uv = u * tri.UV[0] + v * tri.UV[1] + w * tri.UV[2];
                    if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
                        continue;
                    hasUv = true;
                }
                if (hasSurfaceImage)
                {
                    sample = SampleImage(*surf.Image, uv);
                    if (sample.a < surf.Cutoff)
                        continue;
                }
                m_Depth[k] = z;
                m_Parts[k] = surf.MeshId;
                m_Points[k] = u * tri.P + v * tri.Q + w * tri.R;
                const bool edge = Wire && std::min({u, v, w}) < .085f;
                if (edge)
                {
                    m_Pixels[k * 4 + 0] = m_Pixels[k * 4 + 1] = m_Pixels[k * 4 + 2] = 30;
                    m_Pixels[k * 4 + 3] = 255;
                    continue;
                }
                if (pbrShading && hasUv)
                {
                    const glm::vec3 baseSrgb = hasSurfaceImage ? glm::vec3(sample) / 255.f : glm::vec3(.62f);
                    glm::vec3 albedo = SrgbToLinear(baseSrgb) * tri.LinearTint;
                    const float triMask = std::clamp(
                        u * tri.DyeMask.x + v * tri.DyeMask.y + w * tri.DyeMask.z, 0.f, 1.f);
                    const float effDye = surf.DyeStrength * triMask;
                    if (effDye > 1e-4f)
                    {
                        const float warmChroma = (baseSrgb.r > baseSrgb.g && baseSrgb.g > baseSrgb.b)
                                                     ? (baseSrgb.r - baseSrgb.b)
                                                     : 0.f;
                        const float skinHairKeep = 1.f - glm::smoothstep(0.055f, 0.13f, warmChroma);
                        const float wDye = effDye * skinHairKeep;
                        if (wDye > 1e-4f)
                        {
                            const float luma = std::max(.22f, glm::dot(baseSrgb, glm::vec3(.299f, .587f, .114f)));
                            const glm::vec3 dyed = SrgbToLinear(glm::clamp(surf.DyeColor * (.50f + .85f * luma), 0.f, 1.f));
                            albedo = glm::mix(albedo, dyed, wDye);
                        }
                    }

                    glm::vec3 N = u * tri.Normal[0] + v * tri.Normal[1] + w * tri.Normal[2];
                    const float nLen = glm::length(N);
                    N = nLen > 1e-5f ? N / nLen : glm::vec3(0.f, 0.f, 1.f);
                    if (glm::dot(N, kViewDir) < 0.f)
                        N = -N;
                    if (surf.NormalMap && tri.HasTangentFrame)
                    {
                        const glm::vec3 raw = glm::vec3(SampleImage(*surf.NormalMap, uv)) * (2.f / 255.f) - 1.f;
                        const glm::vec3 ts(raw.x * surf.NormalScale, raw.y * surf.NormalScale,
                                           std::max(raw.z, 1e-4f));
                        glm::vec3 T = tri.Tangent - N * glm::dot(tri.Tangent, N);
                        const float tLen = glm::length(T);
                        if (tLen > 1e-5f)
                        {
                            T /= tLen;
                            const glm::vec3 crossNt = glm::cross(N, T);
                            const float handed = glm::dot(crossNt, tri.Bitangent) < 0.f ? -1.f : 1.f;
                            const glm::vec3 B = crossNt * handed;
                            const glm::vec3 perturbed = T * ts.x + B * ts.y + N * ts.z;
                            const float pLen = glm::length(perturbed);
                            if (pLen > 1e-5f)
                                N = perturbed / pLen;
                        }
                    }

                    float roughness = surf.RoughnessFactor;
                    float metallic = surf.MetallicFactor;
                    if (surf.MetallicRoughnessMap)
                    {
                        const glm::vec4 mr = SampleImage(*surf.MetallicRoughnessMap, uv);
                        roughness *= mr.g / 255.f;
                        metallic *= mr.b / 255.f;
                    }
                    roughness = std::clamp(roughness, .04f, 1.f);
                    metallic = std::clamp(metallic, 0.f, 1.f);

                    float ao = 1.f;
                    if (surf.OcclusionMap)
                    {
                        const float occ = SampleImage(*surf.OcclusionMap, uv).r / 255.f;
                        ao = glm::mix(1.f, occ, std::clamp(surf.OcclusionStrength, 0.f, 1.f));
                    }

                    const glm::vec3 f0 = glm::mix(glm::vec3(.04f), albedo, metallic);
                    glm::vec3 lit(0.f);
                    lit += EvalGgxLight(N, kViewDir, kKeyDir, glm::vec3(2.35f, 2.28f, 2.18f), albedo, metallic, roughness, f0);
                    lit += EvalGgxLight(N, kViewDir, kFillDir, glm::vec3(.88f, .94f, 1.05f), albedo, metallic, roughness, f0);
                    lit += EvalGgxLight(N, kViewDir, kRimDir, glm::vec3(.52f, .56f, .64f), albedo, metallic, roughness, f0);

                    const float hemi = .5f * N.y + .5f;
                    const glm::vec3 ambient = glm::mix(glm::vec3(.13f, .14f, .17f), glm::vec3(.34f, .36f, .40f), hemi);
                    lit += albedo * (1.f - metallic) * ambient * ao;
                    if (metallic > .02f)
                    {
                        const glm::vec3 R = glm::reflect(-kViewDir, N);
                        const float envHemi = .5f * R.y + .5f;
                        const glm::vec3 env = glm::mix(glm::vec3(.18f, .20f, .24f), glm::vec3(.78f, .82f, .90f), envHemi);
                        lit += f0 * metallic * env * (1.f - .65f * roughness) * ao;
                    }

                    if (surf.EmissiveMap)
                        lit += SrgbToLinear(glm::vec3(SampleImage(*surf.EmissiveMap, uv)) / 255.f) *
                               surf.EmissiveFactor;
                    else if (glm::dot(surf.EmissiveFactor, surf.EmissiveFactor) > 1e-6f)
                        lit += surf.EmissiveFactor;

                    lit *= Exposure;
                    lit = lit / (glm::vec3(1.f) + lit * .35f);
                    m_Pixels[k * 4 + 0] = LinearToSrgbByte(lit.r);
                    m_Pixels[k * 4 + 1] = LinearToSrgbByte(lit.g);
                    m_Pixels[k * 4 + 2] = LinearToSrgbByte(lit.b);
                    m_Pixels[k * 4 + 3] = 255;
                    continue;
                }
                auto pixel = color;
                if (hasSurfaceImage && !Clay)
                    pixel *= glm::vec3(sample) / 255.f;
                if (Face && surf.MeshId == 1 && !Clay)
                {
                    const float forward = 100.f * m_Points[k].z - Face->Eyes.z;
                    pixel = glm::vec3(203, 191, 173) * Exposure *
                            (.25f + .75f * glm::clamp((forward + 2.15f) * .49f, 0.f, 1.f));
                    if (forward < -1.65f)
                        pixel *= glm::vec3(1.f, .51f, .5f);
                    if (glm::dot(tri.Tongue, glm::vec3(u, v, w)) > .01f)
                        pixel *= glm::vec3(.85f, .33f, .41f);
                }
                if (Face && surf.MeshId >= 2 && surf.MeshId < 4 && !Clay)
                {
                    const auto rest = u * tri.EyeRest[0] + v * tri.EyeRest[1] + w * tri.EyeRest[2];
                    const auto offset = (rest - EyeCenters[surf.MeshId - 2]) / Face->Scale -
                                        glm::vec3(.46f * Gaze.x, -.32f * Gaze.y, 0);
                    const float radius = glm::length(glm::vec2(offset));
                    const auto eye = surf.MeshId - 2;
                    const auto eyeUv = glm::vec2(offset.x, -offset.y);
                    if (Sclera[eye].Valid)
                        pixel = glm::vec3(SampleImage(Sclera[eye], .5f + eyeUv / 3.6f)) * Exposure;
                    if (offset.z > 0 && radius < .59f)
                    {
                        if (Iris[eye].Valid)
                        {
                            const auto texel = SampleImage(Iris[eye], .5f + eyeUv / 1.22f);
                            pixel = glm::vec3(texel) * glm::vec3(1.13f, .85f, .65f) * Exposure;
                            pixel *= 1.f - .72f * glm::smoothstep(.48f, .59f, radius);
                        }
                        else
                            pixel = radius < .25f || radius > .54f ? glm::vec3(22, 18, 16) : glm::vec3(89, 61, 43);
                        if (glm::length(glm::vec2(offset) - glm::vec2(-.15f, .22f)) < .07f)
                            pixel = glm::vec3(241);
                    }
                }
                float brightness = u * tri.Light.x + v * tri.Light.y + w * tri.Light.z;
                if (Illustrated)
                    brightness = brightness < .75f ? .62f : brightness < .92f ? .87f : 1.f;
                m_Pixels[k * 4 + 0] = static_cast<uint8>(std::clamp(pixel.r * brightness, 0.f, 255.f));
                m_Pixels[k * 4 + 1] = static_cast<uint8>(std::clamp(pixel.g * brightness, 0.f, 255.f));
                m_Pixels[k * 4 + 2] = static_cast<uint8>(std::clamp(pixel.b * brightness, 0.f, 255.f));
                m_Pixels[k * 4 + 3] = 255;
            }
        }
    }

    void Triangle(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 color,
                  glm::vec3 p, glm::vec3 q, glm::vec3 r, glm::vec3 light, const Surface& surface,
                  bool pbrShading = false, glm::vec3 linearTint = glm::vec3(1.f))
    {
        const float nz = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!std::isfinite(nz) || std::abs(nz) < .001f)
            return;
        DrawTri tri;
        tri.A = a; tri.B = b; tri.C = c;
        tri.P = p; tri.Q = q; tri.R = r;
        tri.Color = 255.f * glm::sqrt(glm::clamp(color, 0.f, 1.f));
        tri.LinearTint = linearTint;
        tri.Light = light;
        tri.UV[0] = surface.UV[0]; tri.UV[1] = surface.UV[1]; tri.UV[2] = surface.UV[2];
        tri.Normal[0] = surface.Normal[0]; tri.Normal[1] = surface.Normal[1]; tri.Normal[2] = surface.Normal[2];
        tri.Tangent = surface.Tangent;
        tri.Bitangent = surface.Bitangent;
        tri.EyeRest[0] = EyeRest[0]; tri.EyeRest[1] = EyeRest[1]; tri.EyeRest[2] = EyeRest[2];
        tri.Tongue = surface.Tongue;
        tri.DyeMask = surface.DyeMask;
        tri.HasTangentFrame = surface.HasTangentFrame;
        tri.Det = nz;
        tri.X0 = static_cast<int>(std::clamp(std::min({a.x, b.x, c.x}), 0.f, float(Width)));
        tri.X1 = static_cast<int>(std::clamp(std::max({a.x, b.x, c.x}), -1.f, float(Width - 1)));
        tri.Y0 = static_cast<int>(std::clamp(std::min({a.y, b.y, c.y}), 0.f, float(Height)));
        tri.Y1 = static_cast<int>(std::clamp(std::max({a.y, b.y, c.y}), -1.f, float(Height - 1)));
        MeshSurface surf;
        surf.Image = surface.Image;
        surf.NormalMap = surface.NormalMap;
        surf.MetallicRoughnessMap = surface.MetallicRoughnessMap;
        surf.OcclusionMap = surface.OcclusionMap;
        surf.EmissiveMap = surface.EmissiveMap;
        surf.NormalScale = surface.NormalScale;
        surf.OcclusionStrength = surface.OcclusionStrength;
        surf.MetallicFactor = surface.MetallicFactor;
        surf.RoughnessFactor = surface.RoughnessFactor;
        surf.EmissiveFactor = surface.EmissiveFactor;
        surf.Cutoff = surface.Cutoff;
        surf.MeshId = m_Current;
        surf.PbrShading = pbrShading;
        surf.DyeColor = surface.DyeColor;
        surf.DyeStrength = surface.DyeStrength;
        RasterizeTri(tri, surf, 0, Height - 1);
    }

public:
    int Width = 600, Height = 320;

    bool Resize(float width, float height, float maxEdge = 1600.f)
    {
        if (width < 1 || height < 1)
            return false;
        const float factor = std::min(1.f, maxEdge / std::max(width, height));
        const int w = std::max(1, int(std::round(width * factor)));
        const int h = std::max(1, int(std::round(height * factor)));
        if (w == Width && h == Height)
            return false;
        Pan *= float(h) / Height;
        Width = w;
        Height = h;
        m_Depth.clear();
        return true;
    }

    struct JointHandle
    {
        glm::vec2 Center;
        size_t Node;
    };
    std::vector<JointHandle> Joints;
    std::optional<size_t> SelectedJoint;
    FabricInspection Fabric;
    std::array<DrapedCloth,5> Cloth;
    std::vector<std::vector<glm::vec3>> PreviousCloth;
    std::vector<glm::mat4> ClothToBind;
    bool SimulateCloth = false, RuntimeCloth = false, ShowHeightRuler = true;
    float ClothPhase = 0, ClothWind = .65f;
    bool Skeleton = false, Wire = false, Illustrated = false, Markers = false;

    /// Returns [0..1] garment-region influence for an anatomical joint name and garment slot.
    static float JointGarmentMaskWeight(std::string_view jointName, int slot)
    {
        const std::string n = ToLowerAscii(jointName);
        auto has = [&](std::string_view tok) { return n.find(tok) != std::string::npos; };
        if (has("head") || has("neck") || has("facial") || has("eye") || has("jaw") ||
            has("hand") || has("wrist") || has("finger") || has("thumb") || has("index") ||
            has("mid") || has("ring") || has("pinky") || has("foot") || has("toe") ||
            has("ankle") || has("root"))
            return 0.f;
        if (slot == 0 || slot == 1)
        {
            if (has("pelvis") || has("hip") || has("thigh") || has("upleg") ||
                has("calf") || has("shin") || has("knee") || has("leg"))
                return 0.f;
            if (has("spine") || has("chest") || has("torso") || has("clavicle") ||
                has("shoulder") || has("upperarm") || has("arm") || has("forearm") ||
                has("elbow") || has("waist"))
                return 1.f;
            return 0.f;
        }
        if (slot == 2)
        {
            if (has("waist") || has("pelvis") || has("hip"))
                return 1.f;
            return 0.f;
        }
        // Lower-body slots (pants / tights / skirt)
        if (has("thigh") || has("upleg") || has("calf") || has("shin") ||
            has("knee") || has("leg") || has("pelvis") || has("hip"))
            return 1.f;
        return 0.f;
    }
    float Yaw = 0, Zoom = 1, Scale = 1, Phase = 0;
    bool Starter = true;
    bool Hair = true, Clothing = true, Clay = false, Rig = false, Perspective = true;
    bool Guide = false, RightHand = false;
    size_t MeshCount() const { return m_MeshIds.size(); }
    size_t InkPixels = 0, NailContacts = 0;
    bool Reference = false, Split = false;
    float Pitch = 0, Exposure = 1;
    glm::vec2 Pan{}, Gaze{};
    struct ReferenceView
    {
        Image::Image8 Photo;
        float Scale = 1.f, Alpha = .5f, Crown = 0.f, Floor = 1.f;
        DrawingFit::Pins Pins{};
        glm::vec2 Offset{};
    };
    std::array<ReferenceView, 4> Drawings;
    bool CalibrateDrawings = true, ProfileArms = false;
    int DrawingIndex = 0, PinIndex = -1;
    bool PinDrawing(glm::vec2 pixel)
    {
        auto& d = Drawing();
        if (!d.Photo.Valid || !Reference || PinIndex < 0 || PinIndex >= int(d.Pins.size()))
            return false;
        const glm::vec2 size(Width,Height), photo(d.Photo.Width,d.Photo.Height);
        const float scale = d.Scale*std::min(size.x/photo.x,size.y/photo.y);
        const auto uv = (pixel-size*(.5f+d.Offset))/(scale*photo)+.5f;
        if (!(uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1) || (Split && pixel.x >= Width*.5f))
            return false;
        d.Pins[PinIndex] = {uv.x,uv.y};
        PinIndex = -1;
        return true;
    }
    ReferenceView& Drawing() { return Drawings[DrawingIndex]; }
    void SelectDrawing(int i)
    {
        PinIndex = -1;
        DrawingIndex = std::clamp(i, 0, 3);
        Yaw = DrawingIndex == 3 ? 180.f : 45.f * DrawingIndex;
        Pitch = 0;
        Reference = Drawing().Photo.Valid;
    }
    Json SaveDrawings() const
    {
        Json views = Json::array();
        for (const auto& d : Drawings)
        {
            if (!d.Photo.Valid)
            {
                views.push_back(nullptr);
                continue;
            }
            const auto png = Image::EncodePng(d.Photo.Pixels,d.Photo.Width,d.Photo.Height);
            if (png.empty())
                return {};
            views.push_back({{"png", Base64Encode(std::span<const uint8_t>(png))},
                             {"pins",d.Pins},{"crown",d.Crown},{"floor",d.Floor},{"scale",d.Scale},{"alpha",d.Alpha},{"x",d.Offset.x},{"y",d.Offset.y}});
        }
        return {{"calibrate",CalibrateDrawings},{"profileArms",ProfileArms},{"views",views},{"index",DrawingIndex},{"show",Reference},{"split",Split}};
    }

    bool LoadDrawings(const Json& data)
    {
        try
        {
            const auto& views = data.at("views");
            const int index = data.at("index").get<int>();
            const bool show = data.at("show").get<bool>(), split = data.at("split").get<bool>();
            if (!views.is_array() || views.size() != Drawings.size() || index < 0 || index >= int(views.size()))
                return false;
            decltype(Drawings) decoded{};
            for (size_t i = 0; i < views.size(); ++i)
            {
                const auto& view = views[i];
                if (view.is_null())
                    continue;
                auto bytes = Base64Decode(view.at("png").get_ref<const std::string&>());
                if (!bytes || bytes->empty())
                    return false;
                auto& d = decoded[i];
                d.Photo = Image::Decode8(*bytes,"Drawing reference",Image::DecodeChannels::Rgba);
                if (!d.Photo.Valid)
                    return false;
                if (view.contains("pins"))
                {
                    view.at("pins").get_to(d.Pins);
                    for (auto pin : d.Pins)
                        for (float v : pin)
                            if (!(v >= 0 && v <= 1))
                                return false;
                }
                d.Crown = view.value("crown",0.f);
                d.Floor = view.value("floor",1.f);
                if (!(d.Crown >= 0 && d.Floor <= 1 && d.Floor-d.Crown >= .05f))
                    return false;
                d.Scale = std::clamp(view.at("scale").get<float>(),.1f,6.f);
                d.Alpha = std::clamp(view.at("alpha").get<float>(),0.f,1.f);
                d.Offset = glm::clamp(glm::vec2(view.at("x").get<float>(),view.at("y").get<float>()),-6.f,6.f);
            }
            const bool calibrate = data.value("calibrate",true), arms = data.value("profileArms",false);
            CalibrateDrawings = calibrate;
            ProfileArms = arms;
            Drawings = std::move(decoded);
            SelectDrawing(index);
            Reference = show && Drawing().Photo.Valid;
            Split = split;
            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    bool Reconstruct(CharacterDocument& doc, bool pose) const
    {
        if (!Starter || Face)
            return false;
        DrawingFit fit;
        for (int i = 0; i < int(Drawings.size()); ++i)
            fit.Measure(Drawings[i].Photo,i,Drawings[i].Crown,Drawings[i].Floor,Drawings[i].Pins);
        return fit.Apply(doc,pose);
    }

    void FitDrawing()
    {
        auto& view = Drawing();
        const auto& photo = view.Photo;
        if (!photo.Valid || m_Depth.empty())
            return;
        glm::vec2 low(Width, Height), high(0), a(photo.Width, photo.Height), b(0);
        for (int y = 0; y < Height; ++y)
            for (int x = 0; x < Width; ++x)
                if (m_Depth[y * Width + x] > -1e20f)
                {
                    low = glm::min(low, glm::vec2(x,y));
                    high = glm::max(high, glm::vec2(x,y));
                }
        const auto first = uint32(view.Crown*(photo.Height-1)), last = uint32(view.Floor*(photo.Height-1));
        for (uint32 y = first; y <= last; ++y)
            for (uint32 x = 0; x < photo.Width; ++x)
            {
                if (DrawingFit::Foreground(photo,size_t(y)*photo.Width+x))
                {
                    a = glm::min(a, glm::vec2(x,y));
                    b = glm::max(b, glm::vec2(x,y));
                }
            }
        if (view.Crown > 0)
            a.y = float(first);
        if (view.Floor < 1)
            b.y = float(last);
        if (b.x < a.x || high.y <= low.y || b.y <= a.y)
            return;
        const float fit = std::min(float(Width) / photo.Width, float(Height) / photo.Height);
        view.Scale = glm::clamp((high.y - low.y) / ((b.y - a.y) * fit), .1f, 6.f);
        const glm::vec2 size(Width, Height);
        view.Offset = .5f * (low + high - size - fit * view.Scale *
                      (a + b - glm::vec2(photo.Width,photo.Height))) / size;
    }
    std::string Frame;
    std::vector<std::pair<glm::vec2, std::string>> Landmarks;

    const std::vector<uint8>& Pixels() const { return m_Pixels; }

    glm::quat Rotation() const
    {
        return glm::angleAxis(glm::radians(Pitch), glm::vec3(1, 0, 0)) *
            glm::angleAxis(glm::radians(Yaw), glm::vec3(0, 1, 0));
    }

    std::optional<FaceShape> Face;
    std::optional<HeadFaceFrame> ImportedFace;
    std::array<glm::vec3, 2> EyeCenters{};

    std::array<Image::Image8, 2> Iris, Sclera;
    FacePlayback Playback;
    StrandGroom Scalp, Brows;
    std::string ScalpSource;
    bool AutoFit = true;

    CharacterDocument SceneModel(const CharacterDocument& doc, const CharacterDocument* body = nullptr,
                                 glm::vec3 offset = {}, void* player = nullptr, PosePlayer sample = nullptr, bool live = false) const
    {
        if (!Face || !m_Model)
            return {};
        auto shape = *Face;
        doc.Model.at("face").get_to(shape.Weights);
        SceneHead output;
        if (body && !output.BindHead(*body,shape,offset))
            return {};
        output.Surface(m_Model->GetMesh(0), 0, shape, &m_BaseColors.front());
        output.Surface(m_Model->GetMesh(1), 1, shape, nullptr);
        for (uint32 eye = 0; eye < 2; ++eye)
        {
            constexpr int size = 512;
            Image::Image8 image;
            image.Width = image.Height = size;
            image.Channels = 4;
            image.Pixels.resize(size * size * 4, 255);
            image.Valid = true;
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x)
                {
                    const auto uv = (glm::vec2(x, y) + .5f) / float(size);
                    const auto irisOffset = (uv - .5f) * 3.6f - glm::vec2(.46f, .32f) * Gaze;
                    const float radius = glm::length(irisOffset);
                    auto color = Sclera[eye].Valid ? glm::vec3(Surface{&Sclera[eye]}.Sample(uv)) : glm::vec3(218);
                    if (radius < .59f)
                        color = Iris[eye].Valid ? glm::vec3(Surface{&Iris[eye]}.Sample(.5f + irisOffset / 1.22f)) :
                                radius < .25f ? glm::vec3(20) : glm::vec3(89, 61, 43);
                    for (int c = 0; c < 3; ++c)
                        image.Pixels[(y * size + x) * 4 + c] = uint8_t(glm::clamp(color[c], 0.f, 255.f));
                }
            output.Surface(m_Model->GetMesh(2 + eye), 2 + eye, shape, &image, EyeCenters[eye]);
        }
        output.Hair(Brows, shape, true);
        output.Hair(Scalp, shape, false);
        if (live && (Playback.Selected >= Playback.Clips.size() || !output.Live(Playback.Clips[Playback.Selected])))
            return {};
        if (!live && sample && (Playback.Selected >= Playback.Clips.size() ||
                       !output.Animate(Playback.Clips[Playback.Selected],player,sample,shape)))
            return {};
        return output.Finish();
    }

    // A face project contains edits only. Verify the open local sources before applying strand indices.
    std::string FaceProject(const CharacterDocument& doc) const
    {
        if (!Face)
            return {};
        return Json{{"type","lucia-face-1"}, {"dna",Hashing::Fnv1a64(doc.Binary.data(),doc.Binary.size())},
                    {"hair",Hashing::Fnv1a64(ScalpSource.data(),ScalpSource.size())}, {"fit",AutoFit},
                    {"shape",doc.Model.at("face")}, {"edits",Scalp.Edits()}, {"strands",Scalp.Count()},
                    {"exposure",Exposure}, {"gaze",{Gaze.x,Gaze.y}}, {"illustrated",Illustrated},
                    {"camera",{Yaw,Pitch,Zoom}}, {"wind",Scalp.Wind}, {"stiffness",Scalp.Stiffness},
                    {"damping",Scalp.Damping}}.dump();
    }

    bool RestoreFaceProject(CharacterDocument& doc, std::string_view bytes)
    {
        if (!Face || bytes.size() > 16000000)
            return false;
        const auto data = Json::parse(bytes,nullptr,false);
        try
        {
            if (!data.is_object() || data.at("type") != "lucia-face-1" ||
                data.at("dna") != Hashing::Fnv1a64(doc.Binary.data(),doc.Binary.size()) ||
                data.at("hair") != Hashing::Fnv1a64(ScalpSource.data(),ScalpSource.size()) ||
                data.at("strands") != Scalp.Count())
                return false;
            const auto& edits = data.at("edits");
            const auto& shape = data.at("shape");
            if (!shape.is_array() || shape.size() != FaceShape::Labels.size() ||
                !std::ranges::all_of(shape, [](const Json& n) { return n.is_number() && n >= -1 && n <= 1; }) ||
                !edits.is_array() || edits.size() > Scalp.Count())
                return false;
            for (const auto& entry : edits)
                if (!entry.is_array() || entry.size() != 6 || !entry[0].is_number_unsigned() ||
                    entry[0] >= Scalp.Count() || !entry[5].is_number_unsigned() || entry[5] > 0xffffffffu ||
                    !std::ranges::all_of(entry, [](const Json& n) { return n.is_number(); }) ||
                    entry[4] < .05f || entry[4] > 1)
                    return false;
            const auto& camera = data.at("camera");
            const auto& gaze = data.at("gaze");
            const auto aim = glm::vec2(gaze.at(0).get<float>(),gaze.at(1).get<float>());
            const auto yaw = camera.at(0).get<float>(), pitch = camera.at(1).get<float>();
            const auto zoom = camera.at(2).get<float>(), exposure = data.at("exposure").get<float>();
            const auto wind = data.at("wind").get<float>(), stiffness = data.at("stiffness").get<float>();
            const auto damping = data.at("damping").get<float>();
            const bool fit = data.at("fit").get<bool>(), ink = data.at("illustrated").get<bool>();
            if (fit != AutoFit && (!m_Model || !FitScalp(fit)))
                return false;
            Scalp.SetEdits(edits);
            doc.Model["groom"] = Scalp.Edits();
            doc.Model["face"] = shape;
            Gaze = glm::clamp(aim,-1.f,1.f);
            Yaw = std::clamp(yaw,-180.f,180.f);
            Pitch = std::clamp(pitch,-90.f,90.f);
            Zoom = std::clamp(zoom,.25f,12.f);
            Exposure = std::clamp(exposure,.2f,2.f);
            Illustrated = ink;
            Scalp.Wind = std::clamp(wind,-1.f,1.f);
            Scalp.Stiffness = std::clamp(stiffness,0.f,1.f);
            Scalp.Damping = std::clamp(damping,0.f,1.f);
            Scalp.ResetMotion();
            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    bool FitScalp(bool fit)
    {
        std::vector<glm::vec3> neutral;
        for (const auto& vertex : m_Model->GetMeshes()[0].Vertices)
            neutral.push_back(glm::make_vec3(vertex.Position));
        const auto eyes = fit ? std::optional(Face->Eyes) : std::nullopt;
        if (!Scalp.Load(ScalpSource, neutral, false, eyes))
            return false;
        AutoFit = fit;
        return true;
    }

    /// Loads sidecar StrandGroom (.hair.strands / .brows.strands) onto an imported
    /// GLB / .humanoid character (such as an imported character with facial eye joints).
    bool LoadSidecarGrooms(std::string_view scalpBytes, std::string_view browBytes)
    {
        if (!m_Model || m_Model->GetMeshes().empty())
            return false;

        // Prefer the dedicated Face/Head mesh when present; otherwise gather all meshes.
        const auto& meshes = m_Model->GetMeshes();
        size_t targetMesh = SIZE_MAX;
        for (size_t i = 0; i < meshes.size(); ++i)
        {
            const std::string lower = ToLowerAscii(meshes[i].Name);
            if (lower == "face" || lower == "head" || lower.find("head") != std::string::npos)
            {
                targetMesh = i;
                break;
            }
        }

        glm::vec3 low(1e9f), high(-1e9f);
        size_t totalVerts = 0;
        const auto scanMesh = [&](const Mesh& m) {
            for (const auto& v : m.Vertices)
            {
                const glm::vec3 p(v.Position[0], v.Position[1], v.Position[2]);
                low = glm::min(low, p);
                high = glm::max(high, p);
            }
            totalVerts += m.Vertices.size();
        };
        if (targetMesh != SIZE_MAX)
            scanMesh(meshes[targetMesh]);
        else
            for (const auto& m : meshes)
                scanMesh(m);
        if (totalVerts == 0)
            return false;

        // Convert meter-space GLB head vertices into StrandGroom centimeters when needed.
        const float toCm = glm::length(high - low) < 5.f ? 100.f : 1.f;
        Head.clear();
        Head.reserve(totalVerts);
        const auto collectMesh = [&](const Mesh& m) {
            for (const auto& v : m.Vertices)
                Head.emplace_back(v.Position[0] * toCm, v.Position[1] * toCm, v.Position[2] * toCm);
        };
        if (targetMesh != SIZE_MAX)
            collectMesh(meshes[targetMesh]);
        else
            for (const auto& m : meshes)
                collectMesh(m);

        std::optional<glm::vec3> eyesCm;
        if (Face)
            eyesCm = Face->Eyes;
        else if (ImportedFace)
            eyesCm = ImportedFace->Eyes * toCm;

        bool loadedAny = false;
        if (!scalpBytes.empty())
        {
            ScalpSource.assign(scalpBytes);
            if (Scalp.Load(ScalpSource, Head, false, eyesCm) ||
                (eyesCm && Scalp.Load(ScalpSource, Head, false, std::nullopt)))
                loadedAny = true;
            else
                ScalpSource.clear();
        }
        if (!browBytes.empty())
        {
            if (Brows.Load(browBytes, Head, true, eyesCm) ||
                (eyesCm && Brows.Load(browBytes, Head, true, std::nullopt)))
                loadedAny = true;
        }
        return loadedAny;
    }

    std::vector<glm::vec3> Head;
    glm::vec3 EyeRest[3]{};

    bool HasHair() const { return HasHairCards() || !Scalp.Empty() || !Brows.Empty(); }

    bool HasHairCards() const { return Face && m_MeshIds.size() > 4; }

    bool LoadHair(CharacterDocument& doc, std::string_view bytes)
    {
        CharacterDocument sidecar;
        CharacterPreview cards;
        std::string error;
        if (!Face || HasHairCards() || !sidecar.Open(bytes, error) || !cards.Load(sidecar))
            return false;
        const auto firstImage = m_BaseColors.size();
        for (auto& image : cards.m_BaseColors)
            m_BaseColors.push_back(std::move(image));
        for (auto& mesh : cards.m_Model->GetMeshesMutable())
        {
            // Sidecar coordinates are baked in meters. Face edits operate in centimeters.
            for (auto& v : mesh.Vertices)
                for (int axis = 0; axis < 3; ++axis)
                    v.Position[axis] *= 100.f;
            const size_t material = mesh.MaterialIndex;
            MaterialMaps maps;
            if (material < cards.m_MaterialMaps.size() && cards.m_MaterialMaps[material].BaseColor < cards.m_BaseColors.size())
                maps.BaseColor = firstImage + cards.m_MaterialMaps[material].BaseColor;
            m_MaterialMaps.push_back(maps);
            m_MeshIds.push_back(doc.Model["meshes"].size());
            doc.Model["meshes"].push_back({{"name", "Hair"}});
            m_Model->GetMeshesMutable().push_back(std::move(mesh));
        }
        return HasHairCards();
    }

    bool LoadFace(CharacterDocument& doc, ReadDna read, Image::Image8 color)
    {
        m_Model = std::make_unique<ModelAsset>(GUID::Generate(), "Face.dna");
        auto receive = [](void* context, const DnaVertex* data, size_t count, const uint32_t* indices, size_t size) {
            auto& view = *static_cast<CharacterPreview*>(context);
            const size_t id = view.m_MeshIds.size();
            if (id >= 4 || !count || !size || size % 3 || *std::max_element(indices, indices + size) >= count)
                return false;
            Mesh mesh;
            mesh.Vertices.resize(count);
            glm::vec3 low(1e9f), high(-1e9f);
            for (size_t i = 0; i < count; ++i)
            {
                const auto& v = data[i];
                auto& target = mesh.Vertices[i];
                const glm::vec3 p(v.X, v.Y, v.Z);
                if (!std::isfinite(glm::dot(p, p)) || !std::isfinite(v.Nx + v.Ny + v.Nz))
                    return false;
                low = glm::min(low, p);
                high = glm::max(high, p);
                target.Position[0] = v.X;
                target.Position[1] = v.Y;
                target.Position[2] = v.Z;
                target.Normal[0] = v.Nx;
                target.Normal[1] = v.Ny;
                target.Normal[2] = v.Nz;
                target.TexCoords[0] = v.U;
                target.TexCoords[1] = v.V;
            }
            if (id >= 2)
                view.EyeCenters[id - 2] = (low + high) * .5f;
            mesh.Indices.assign(indices, indices + size);
            view.m_Model->GetMeshesMutable().push_back(std::move(mesh));
            view.m_MeshIds.push_back(id);
            return true;
        };
        if (!read(doc.Binary.data(), doc.Binary.size(), this, receive) || m_MeshIds.size() != 4)
            return false;
        const float distance = EyeCenters[0].x - EyeCenters[1].x;
        if (distance < 3.f || distance > 10.f)
            return false;
        for (const auto& vertex : m_Model->GetMeshes()[0].Vertices)
            Head.push_back(glm::make_vec3(vertex.Position));
        Face.emplace();
        Face->Scale = distance / 6.4f;
        Face->Eyes = (EyeCenters[0] + EyeCenters[1]) * .5f;
        m_Center = .01f * (Face->Eyes - glm::vec3(0, 1, 5) * Face->Scale);
        m_Span = .33f * Face->Scale;
        m_BaseColors.push_back(std::move(color));
        doc.Model["face"] = Face->Weights;
        for (auto name : {"Face", "Teeth", "Left eye", "Right eye"})
            doc.Model["meshes"].push_back({{"name", name}});
        return true;
    }

    static std::optional<HeadFaceFrame> DetectHeadFaceFrame(const CharacterDocument& doc)
    {
        const auto& model = doc.Model;
        if (!model.contains("nodes") || !model["nodes"].is_array())
            return std::nullopt;
        PreviewRig rig;
        rig.Evaluate(doc, nullptr, 0.f);
        if (rig.World.empty())
            return std::nullopt;

        const auto& nodes = model["nodes"];
        std::optional<size_t> leftIdx, rightIdx, headIdx;
        for (size_t i = 0; i < nodes.size() && i < rig.World.size(); ++i)
        {
            const std::string name = ToLowerAscii(nodes[i].value("name", std::string()));
            if (name == "l_eye" || name == "left_eye" || name == "eye_l" || name == "lefteye" ||
                name == "mixamorig:lefteye" || name == "facial_l_eye" || name == "eye_left")
                leftIdx = i;
            else if (name == "r_eye" || name == "right_eye" || name == "eye_r" || name == "righteye" ||
                     name == "mixamorig:righteye" || name == "facial_r_eye" || name == "eye_right")
                rightIdx = i;
            else if (name == "head" || name == "mixamorig:head" || name == "facial_c_head")
                headIdx = i;
        }
        if (!leftIdx || !rightIdx)
            return std::nullopt;

        // Express eye and head positions in the same X-mirrored space as loaded GLB vertices.
        glm::mat4 mirror(1.f);
        mirror[0][0] = -1.f;
        const glm::vec3 leftEye = glm::vec3(mirror * rig.World[*leftIdx][3]);
        const glm::vec3 rightEye = glm::vec3(mirror * rig.World[*rightIdx][3]);
        const float interocular = glm::length(rightEye - leftEye);
        if (interocular <= 1e-4f)
            return std::nullopt;

        HeadFaceFrame frame;
        frame.Eyes = (leftEye + rightEye) * 0.5f;
        frame.Up = glm::vec3(0.f, 1.f, 0.f);
        const glm::vec3 horiz(rightEye.x - leftEye.x, 0.f, rightEye.z - leftEye.z);
        frame.Right = glm::length(horiz) > 1e-5f ? glm::normalize(horiz) : glm::normalize(rightEye - leftEye);
        frame.Forward = glm::normalize(glm::cross(frame.Up, frame.Right));
        if (headIdx)
        {
            const glm::vec3 headPos = glm::vec3(mirror * rig.World[*headIdx][3]);
            if (glm::dot(frame.Forward, frame.Eyes - headPos) < 0.f)
                frame.Forward = -frame.Forward;
        }
        frame.UnitsPerCm = interocular / 6.4f;
        frame.Shape.Eyes = glm::vec3(0.f);
        frame.Shape.Scale = 1.f;
        return frame;
    }

    bool Load(const CharacterDocument& doc)
    {
        auto model = std::make_unique<ModelAsset>(GUID::Generate(), "Preview.glb");
        const auto data = doc.Encode();
        if (!model->LoadFromData({reinterpret_cast<const uint8*>(data.data()), data.size()}))
            return false;
        PreviousCloth.clear();
        ImportedFace.reset();
        if (!Starter && !Face)
            ImportedFace = DetectHeadFaceFrame(doc);
        m_Model = std::move(model);
        const auto& images = m_Model->GetEmbeddedImages();
        m_BaseColors.clear();
        m_BaseColors.resize(images.size());
        m_MaterialMaps.assign(m_Model->GetMaterialCount(), MaterialMaps{});
        auto decodeEmbedded = [&](std::string_view ref, const char* label) -> size_t {
            if (!IsEmbeddedTextureRef(ref))
                return SIZE_MAX;
            const auto index = ParseUnsigned(ref.substr(kEmbeddedTexturePrefixLen));
            if (!index || *index >= images.size())
                return SIZE_MAX;
            if (!m_BaseColors[*index].Valid)
                m_BaseColors[*index] = Image::Decode8(images[*index].Data, label, Image::DecodeChannels::Rgba);
            return m_BaseColors[*index].Valid ? *index : SIZE_MAX;
        };
        auto decodeGltfTexture = [&](const Json& texInfo, const char* label) -> size_t {
            if (!texInfo.is_object() || !texInfo.contains("index") || !texInfo["index"].is_number_integer())
                return SIZE_MAX;
            const size_t texIdx = texInfo["index"].get<size_t>();
            if (!doc.Model.contains("textures") || !doc.Model["textures"].is_array() ||
                texIdx >= doc.Model["textures"].size())
                return SIZE_MAX;
            const auto& tex = doc.Model["textures"][texIdx];
            if (!tex.is_object() || !tex.contains("source") || !tex["source"].is_number_integer())
                return SIZE_MAX;
            const size_t imgIdx = tex["source"].get<size_t>();
            if (imgIdx >= images.size())
                return SIZE_MAX;
            if (!m_BaseColors[imgIdx].Valid)
                m_BaseColors[imgIdx] = Image::Decode8(images[imgIdx].Data, label, Image::DecodeChannels::Rgba);
            return m_BaseColors[imgIdx].Valid ? imgIdx : SIZE_MAX;
        };
        for (uint32 i = 0; i < m_Model->GetMaterialCount(); ++i)
        {
            const auto& material = m_Model->GetMaterial(i);
            auto& maps = m_MaterialMaps[i];
            maps.BaseColor = decodeEmbedded(material.DiffuseTexture, "Humanoid base color");
            maps.Normal = decodeEmbedded(material.NormalTexture, "Humanoid normal");
            maps.MetallicRoughness = decodeEmbedded(material.RoughnessTexture, "Humanoid metallic roughness");
            if (maps.MetallicRoughness == SIZE_MAX)
                maps.MetallicRoughness = decodeEmbedded(material.MetallicTexture, "Humanoid metallic roughness");
            maps.Occlusion = decodeEmbedded(material.OcclusionTexture, "Humanoid occlusion");
            maps.Emissive = decodeEmbedded(material.EmissiveTexture, "Humanoid emissive");
            if (doc.Model.contains("materials") && i < doc.Model["materials"].size())
            {
                const auto& mat = doc.Model["materials"][i];
                if (maps.Normal == SIZE_MAX && mat.contains("normalTexture"))
                    maps.Normal = decodeGltfTexture(mat["normalTexture"], "Humanoid normal");
                if (maps.Occlusion == SIZE_MAX && mat.contains("occlusionTexture"))
                    maps.Occlusion = decodeGltfTexture(mat["occlusionTexture"], "Humanoid occlusion");
                if (maps.Emissive == SIZE_MAX && mat.contains("emissiveTexture"))
                    maps.Emissive = decodeGltfTexture(mat["emissiveTexture"], "Humanoid emissive");
                if (mat.contains("normalTexture") && mat["normalTexture"].is_object())
                    maps.NormalScale = mat["normalTexture"].value("scale", 1.f);
                if (mat.contains("occlusionTexture") && mat["occlusionTexture"].is_object())
                    maps.OcclusionStrength = mat["occlusionTexture"].value("strength", 1.f);
                if (mat.contains("pbrMetallicRoughness") && mat["pbrMetallicRoughness"].is_object())
                {
                    const auto& pbr = mat["pbrMetallicRoughness"];
                    if (maps.BaseColor == SIZE_MAX && pbr.contains("baseColorTexture"))
                        maps.BaseColor = decodeGltfTexture(pbr["baseColorTexture"], "Humanoid base color");
                    if (maps.MetallicRoughness == SIZE_MAX && pbr.contains("metallicRoughnessTexture"))
                        maps.MetallicRoughness = decodeGltfTexture(pbr["metallicRoughnessTexture"], "Humanoid metallic roughness");
                    maps.MetallicFactor = pbr.value("metallicFactor", 1.f);
                    maps.RoughnessFactor = pbr.value("roughnessFactor", 1.f);
                }
                if (mat.contains("emissiveFactor") && mat["emissiveFactor"].is_array() &&
                    mat["emissiveFactor"].size() == 3)
                {
                    maps.EmissiveFactor = {mat["emissiveFactor"][0].get<float>(),
                                           mat["emissiveFactor"][1].get<float>(),
                                           mat["emissiveFactor"][2].get<float>()};
                }
            }
        }
        m_MeshIds.clear();
        for (size_t i = 0; i < doc.Model["meshes"].size(); ++i)
            for (size_t j = 0; j < doc.Model["meshes"][i]["primitives"].size(); ++j)
                m_MeshIds.push_back(i);
        glm::vec3 low(1e20f), high(-1e20f);
        for (const auto& mesh : m_Model->GetMeshes())
            for (const auto& vertex : mesh.Vertices)
            {
                low = glm::min(low, glm::make_vec3(vertex.Position));
                high = glm::max(high, glm::make_vec3(vertex.Position));
            }
        m_Min = low;
        m_Max = high;
        m_Center = (low + high) * .5f;
        m_Span = std::max({high.y - low.y, .54f * (high.x - low.x), .001f}) * 1.12f;
        return true;
    }

    std::optional<glm::vec3> Pick(int x, int y) const
    {
        if (x < 0 || x >= Width || y < 0 || y >= Height || m_Depth.empty() || m_Depth[y * Width + x] <= -1e20f)
            return {};
        return m_Points[y * Width + x];
    }

    std::optional<size_t> Part(int x, int y) const
    {
        if (!Pick(x, y))
            return {};
        return m_Parts[y * Width + x];
    }

    // Starter panels have one rigid influence per vertex. Store the last
    // resolved drape in bind space, so playing the clip applies the pose once.
    void BakeDrape(CharacterDocument& doc) const
    {
        if (!SimulateCloth || !Clothing || !m_Model || ClothToBind.empty() || doc.Binary.size() < 8)
            return;
        for (size_t i = 0; i < PreviousCloth.size(); ++i)
        {
            const auto& points = PreviousCloth[i];
            if (points.empty())
                continue;
            const auto& mesh = m_Model->GetMesh(static_cast<uint32>(i));
            if (!mesh.IsSkinned() || mesh.Vertices.size() != points.size())
                continue;
            auto& primitive = doc.Model["meshes"].at(m_MeshIds.at(i))["primitives"][0];
            const auto id = primitive["attributes"]["POSITION"].get<size_t>();
            auto& accessor = doc.Model["accessors"].at(id);
            const auto& view = doc.Model["bufferViews"].at(accessor["bufferView"].get<size_t>());
            const size_t offset = view.value("byteOffset",size_t{});
            if (accessor.value("count",size_t{}) != points.size() || offset > doc.Binary.size()-8 ||
                points.size() > (doc.Binary.size()-8-offset)/12)
                continue;
            glm::vec3 low(1.e20f), high(-1.e20f);
            for (size_t k = 0; k < points.size(); ++k)
            {
                const auto& matrix = ClothToBind.at(mesh.Joints0[k*4]);
                const auto point = glm::vec3(matrix*glm::vec4(points[k],1))*glm::vec3(-1,1,1);
                low = glm::min(low,point);
                high = glm::max(high,point);
                std::memcpy(doc.Binary.data()+8+offset+12*k,glm::value_ptr(point),12);
            }
            accessor["min"] = {low.x,low.y,low.z};
            accessor["max"] = {high.x,high.y,high.z};
        }
    }

    // Export a standalone rig. Projects retain every layer, including hidden ones.
    CharacterDocument VisibleRig(CharacterDocument doc) const
    {
        if (!Starter || doc.Binary.empty())
            return doc;
        BakeDrape(doc);
        const auto pattern = Tailoring::Read(doc.Model);
        auto& model = doc.Model;
        auto& meshes = model["meshes"];
        Json retained = Json::array();
        for (auto& node : model["nodes"])
        {
            if (!node.contains("mesh"))
                continue;
            auto& mesh = meshes.at(node["mesh"].get<size_t>());
            const auto name = mesh["name"].get<std::string>();
            const auto garment = FabricInspection::Garment(name);
            const bool toe = name.find("toe ") != std::string::npos;
            if ((garment >= 0 && !Fabric.Visible[garment]) ||
                (!Hair && (name == "Back hair" || name == "Fringe" || name == "Crown")) ||
                (Clothing && toe && name.ends_with(" nail")) ||
                (!Clothing && (name.ends_with("boot") || name == "Belt" || name == "Skirt" || name == "Scarf")))
            {
                node.erase("mesh");
                node.erase("skin");
                continue;
            }
            if (!Clothing && (toe || name.ends_with("foot") || garment >= 0))
                mesh["primitives"][0]["material"] = 0;
            if (Clothing && RuntimeCloth && garment >= 0)
            {
                auto& primitive = mesh["primitives"][0];
                const size_t count = model["accessors"].at(primitive["attributes"]["POSITION"].get<size_t>())["count"];
                const size_t size = count*12;
                const auto view = model["bufferViews"].size();
                const auto zero = model["accessors"].size();
                model["bufferViews"].push_back({{"buffer",0},{"byteOffset",doc.Binary.size()-8},{"byteLength",size}});
                model["accessors"].push_back({{"bufferView",view},{"componentType",5126},{"count",count},
                    {"type","VEC3"},{"min",{0,0,0}},{"max",{0,0,0}}});
                doc.Binary.append(size,'\0');
                const auto length = uint32_t(doc.Binary.size()-8);
                std::memcpy(doc.Binary.data(),&length,4);
                model["buffers"][0]["byteLength"] = length;
                auto add = [&](std::string name,float value) {
                    primitive["targets"].push_back({{"POSITION",zero}});
                    mesh["extras"]["targetNames"].push_back(name);
                    mesh["weights"].push_back(value);
                };
                const auto& fabric = Tailoring::Fabrics[pattern.Material[garment]];
                add("Cloth stiffness",fabric.Stiffness);
                add("Cloth retention",fabric.Damping);
                add("Cloth wind",ClothWind);
                add("Humanoid.Cloth."+std::to_string(pattern.Layer(garment))+std::to_string(garment),1);
            }
            node["mesh"] = retained.size();
            retained.push_back(std::move(mesh));
        }
        meshes = std::move(retained);
        model["asset"].erase("extras");
        return doc;
    }

    std::string SurfaceObj(const CharacterDocument& doc, const StarterSettings& settings)
    {
        CharacterOutput output(false);
        Render(doc, settings, "Body", &output);
        return std::move(output.Text);
    }

    std::string MeasurementCsv(const CharacterDocument& doc, const StarterSettings& settings)
    {
        CharacterOutput output(true);
        Render(doc, settings, "Body", &output);
        return std::move(output.Text);
    }

    template<typename Write>
    bool WriteMaps(const CharacterDocument& doc, Write write) const
    {
        bool any = false;
        for (size_t i = 0; i < m_BaseColors.size(); ++i)
            if (m_BaseColors[i].Valid)
            {
                if (!write("Texture-" + std::to_string(i), m_BaseColors[i]))
                    return false;
                any = true;
            }
        if (Face)
            for (size_t side = 0; side < 2; ++side)
            {
                if (Iris[side].Valid && !write("Iris-" + std::to_string(side), Iris[side]))
                    return false;
                if (Sclera[side].Valid && !write("Sclera-" + std::to_string(side), Sclera[side]))
                    return false;
                any |= Iris[side].Valid || Sclera[side].Valid;
            }
        if (doc.Model.contains("materials"))
        {
            size_t id = 0;
            for (const auto& material : doc.Model["materials"])
            {
                ++id;
                if (!material.contains("pbrMetallicRoughness"))
                    continue;
                const auto& pbr = material["pbrMetallicRoughness"];
                if (!pbr.is_object())
                    continue;
                const auto color = pbr.value("baseColorFactor", Json::array({1,1,1,1}));
                if (!color.is_array() || color.size() != 4 ||
                    !std::ranges::all_of(color, [](const Json& v) { return v.is_number(); }))
                    continue;
                Image::Image8 pixel;
                pixel.Valid = true;
                pixel.Channels = 4;
                pixel.Height = pixel.Width = 1;
                for (int c = 0; c < 4; ++c)
                {
                    const float linear = std::clamp(color[c].get<float>(), 0.f, 1.f);
                    const float srgb = linear <= .0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
                    pixel.Pixels.push_back(static_cast<uint8>(std::lround(255 * (c == 3 ? linear : srgb))));
                }
                if (!write("BaseColorFactor-" + std::to_string(id), pixel))
                    return false;
                any = true;
            }
        }
        return any;
    }

    const std::vector<uint8>& Render(const CharacterDocument& doc, const StarterSettings& settings, std::string_view page,
                                     CharacterOutput* output = nullptr, JobSystem::WorkStealingThreadPool* jobs = nullptr)
    {
        if (m_BgW != Width || m_BgH != Height)
        {
            m_BgW = Width;
            m_BgH = Height;
            m_BgCache.assign(size_t(Width) * size_t(Height) * 4, 0);
            for (int y = 0; y < Height; ++y)
                for (int x = 0; x < Width; ++x)
                {
                    const size_t k = (size_t(y) * size_t(Width) + size_t(x)) * 4;
                    const float u = (x - Width * .5f) / Width, v = (y - Height * .5f) / Height;
                    const auto tone = static_cast<uint8>(55 - 66 * (u * u + v * v));
                    m_BgCache[k] = tone;
                    m_BgCache[k + 1] = tone + 6;
                    m_BgCache[k + 2] = tone + 16;
                    m_BgCache[k + 3] = 255;
                }
        }
        m_Pixels = m_BgCache;
        m_Points.resize(Width * Height);
        m_Depth.assign(Width * Height, -1e20f);
        m_Parts.resize(Width * Height);
        m_MeshSurfaces.clear();
        m_DrawTris.clear();
        if (!m_Model)
            return m_Pixels;
        if (!output && !Frame.empty())
            page = Frame;
        PreviewRig rig;
        rig.Evaluate(doc, Starter ? &settings : nullptr, Phase,
                     Starter && !output && Reference && DrawingIndex == 2 && ProfileArms);
        glm::vec3 center = m_Center;
        float span = m_Span;
        const float modelH = std::max(.1f, m_Max.y - m_Min.y);
        if (!Starter && (page == "Face" || page == "Eyes" || page == "Hair") && span > .7f)
        {
            center.y += span * .38f;
            span *= .29f;
        }
        if (!Starter && page == "Mouth" && ImportedFace)
        {
            center = ImportedFace->Eyes - ImportedFace->Up * (ImportedFace->UnitsPerCm * 5.8f) +
                     ImportedFace->Forward * (ImportedFace->UnitsPerCm * 2.5f);
            span = std::max(.05f, ImportedFace->UnitsPerCm * 14.f);
        }
        if (!Starter && page == "Feet" && modelH > .7f)
        {
            center = {m_Center.x, m_Min.y + .08f * modelH, m_Center.z + .04f * modelH};
            span = .30f * modelH;
        }
        if (Starter)
        {
            if (page == "Face" || page == "Hair" || page == "Eyes" || page == "Mouth")
            {
                center = page == "Mouth" ? glm::vec3(0, 1.49f, .145f) : glm::vec3(0, 1.56f, 0);
                if (!rig.Palettes.empty() && rig.Palettes.front().size() > 4)
                    center = glm::vec3(rig.Palettes.front()[4] * glm::vec4(center, 1));
                span = page == "Mouth" ? .15f : page == "Eyes" ? .22f : .54f;
            }
            if (page == "Hands" || page == "Feet")
            {
                center = page == "Hands" ? glm::vec3(RightHand ? .79f : -.79f, 1.27f, 0) : glm::vec3(0, .08f, .08f);
                span = page == "Hands" ? .21f : .42f;
            }
        }
        const FaceFeatures ff = FaceFeatures::Read(doc.Model);
        const FootFeatures footFeat = FootFeatures::Read(doc.Model);
        const GarmentTestState garmentTests = GarmentTestState::Read(doc.Model);
        bool hasActiveGarmentTint = false;
        glm::vec3 activeGarmentColor(1.f);
        int activeGarmentSlot = -1;
        if (!Starter && doc.Model.contains("asset") && doc.Model["asset"].is_object() &&
            doc.Model["asset"].contains("extras") && doc.Model["asset"]["extras"].is_object())
        {
            const auto& extras = doc.Model["asset"]["extras"];
            if (extras.contains("activeGarmentTint") && extras["activeGarmentTint"].is_array() &&
                extras["activeGarmentTint"].size() >= 4 &&
                std::ranges::all_of(extras["activeGarmentTint"], [](const Json& v) { return v.is_number(); }))
            {
                hasActiveGarmentTint = true;
                activeGarmentColor = {extras["activeGarmentTint"][0].get<float>(),
                                      extras["activeGarmentTint"][1].get<float>(),
                                      extras["activeGarmentTint"][2].get<float>()};
                activeGarmentSlot = std::clamp(int(extras["activeGarmentTint"][3].get<float>()), 0, 4);
            }
        }
        const auto expr = ff.EffectiveExpression();
        const float headScaleMul = 1.f + .15f * ff.HeadScale;
        const glm::vec3 headPivot(0.f, 1.45f, 0.f);
        const glm::mat3 headTurn =
            glm::mat3(glm::angleAxis(glm::radians(ff.HeadYaw), glm::vec3(0, 1, 0)) *
                      glm::angleAxis(glm::radians(ff.HeadPitch), glm::vec3(1, 0, 0)) *
                      glm::angleAxis(glm::radians(ff.HeadRoll), glm::vec3(0, 0, 1)));
        const bool hasHeadXform = std::abs(ff.HeadScale) > 1e-4f || std::abs(ff.HeadYaw) > 1e-4f ||
                                  std::abs(ff.HeadPitch) > 1e-4f || std::abs(ff.HeadRoll) > 1e-4f;
        const bool hasImportedFaceFeat = !Starter && ImportedFace &&
            (hasHeadXform || std::abs(ff.NeckLength) > 1e-4f || std::abs(ff.NeckWidth) > 1e-4f ||
             std::abs(ff.CheekLift) > 1e-4f || std::abs(expr.JawOpen) > 1e-4f ||
             std::abs(expr.SmileWidth) > 1e-4f || std::abs(expr.CornerLift) > 1e-4f ||
             std::any_of(ff.Regions.begin(), ff.Regions.end(), [](float v) { return std::abs(v) > 1e-4f; }));
        const auto isHeadPart = [](const std::string& n) {
            return n == "Face" || n == "Nose" || n == "Mouth" || n == "Crown" || n == "Fringe" ||
                   n.find("hair") != std::string::npos || n.find("eye") != std::string::npos ||
                   n.find("iris") != std::string::npos || n.find("pupil") != std::string::npos ||
                   n.find("glint") != std::string::npos || n.find("brow") != std::string::npos ||
                   n.find("ear") != std::string::npos;
        };
        Scale = Zoom * std::min(Height, Width) / span;
        const auto turn = Rotation();
        const auto project = [&](glm::vec3 pos) {
            glm::vec3 p = turn * (pos - center);
            if (Starter && (page == "Hands" || page == "Feet"))
                p = {p.x, p.z, p.y};
            const float scale = Scale / (Perspective ? std::max(.25f, 1.f - p.z / (span * 4)) : 1.f);
            return p * glm::vec3(scale, -scale, Scale) + glm::vec3(Width / 2 + Pan.x, Height / 2 + Pan.y, 0);
        };
        std::vector<std::pair<glm::vec2, glm::vec2>> bones;
        Landmarks.clear();
        Joints.clear();
        Fabric.Faces = Fabric.Contacts = 0;
        Fabric.Peak = 0;
        const auto strokes = Strokes(doc);
        const auto pattern = Tailoring::Read(doc.Model);
        const auto& model = doc.Model;
        if (Face)
            model.at("face").get_to(Face->Weights);
        if (ImportedFace)
        {
            ImportedFace->Shape.Weights.fill(0.f);
            if (model.contains("asset") && model["asset"].is_object() &&
                model["asset"].contains("extras") && model["asset"]["extras"].is_object() &&
                model["asset"]["extras"].contains("luciaFace") &&
                model["asset"]["extras"]["luciaFace"].is_array())
            {
                const auto& weights = model["asset"]["extras"]["luciaFace"];
                for (size_t wi = 0; wi < FaceShape::Labels.size() && wi < weights.size(); ++wi)
                    if (weights[wi].is_number())
                        ImportedFace->Shape.Weights[wi] = weights[wi].get<float>();
            }
        }
        if (Rig || (Skeleton && page == "Pose"))
            for (const auto& [a, b] : rig.Bones)
            {
                bones.emplace_back(project(a), project(b));
                if (Starter && Skeleton && page == "Pose")
                    Joints.push_back({bones.back().second, rig.BoneNodes[bones.size() - 1]});
            }
        NailContacts = 0;
        std::vector<std::pair<glm::vec3,glm::vec3>> nails;
        LayerContact layers;
        std::array<ClothFoldContact,5> folds;
        std::vector<std::vector<glm::vec3>> nextCloth;
        if (Starter && SimulateCloth)
            nextCloth.resize(m_Model->GetMeshCount());
        std::vector<size_t> drawOrder;
        for (size_t i = 0; i < m_Model->GetMeshCount() && i < m_MeshIds.size(); ++i)
            drawOrder.push_back(i);
        if (Starter && SimulateCloth)
        {
            auto layer = [&](size_t i) {
                const auto& mesh = model["meshes"][m_MeshIds[i]];
                const int id = FabricInspection::Garment(mesh.value("name", std::string{}));
                return id < 0 ? -1 : pattern.Layer(id);
            };
            std::stable_sort(drawOrder.begin(), drawOrder.end(), [&](size_t a, size_t b) {
                return layer(a) < layer(b);
            });
        }
        for (size_t i : drawOrder)
        {
            const auto& mesh = m_Model->GetMeshes()[i];
            m_Current = m_MeshIds[i];
            const auto& def = model["meshes"][m_Current];
            const auto name = def.value("name", std::string{});
            const bool foot = name.ends_with("foot") || name.find("toe ") != std::string::npos;
            const bool inspectFeet = Starter && !output && page == "Feet";
            if (inspectFeet && !foot)
                continue;
            if (Starter && !inspectFeet && Clothing && foot && name.ends_with(" nail"))
                continue;
            const auto detail = Starter ? DigitDetail(model, name) : DigitDetail{};
            const int garment = Starter ? FabricInspection::Garment(name) : -1;
            if (garment >= 0 && SimulateCloth)
                Cloth[garment].Solve(pattern, garment, ClothWind);
            if (garment >= 0 && !Fabric.Visible[garment])
                continue;
            if (!Hair && (name == "Crown" || name == "Fringe" || name.find("hair") != std::string::npos ||
                          name.find("Hair") != std::string::npos))
                continue;
            if (!Clothing && (name == "Skirt" || name == "Scarf" || name == "Belt" ||
                name.find("sleeve") != std::string::npos || name.find("boot") != std::string::npos ||
                name.find("Shirt") != std::string::npos || name.find("Clothing") != std::string::npos))
                continue;
            const bool hasAnimatedPose = Face && Playback.Active && i < Playback.Pose.size() &&
                                         Playback.Pose[i].size() == mesh.Vertices.size();
            bool hasActiveMorph = false;
            std::vector<float> weights;
            if (!mesh.MorphTargets.empty() && def.contains("weights") && def["weights"].is_array())
            {
                weights = def["weights"].get<std::vector<float>>();
                for (float w : weights)
                {
                    if (std::abs(w) > 1e-6f)
                    {
                        hasActiveMorph = true;
                        break;
                    }
                }
            }
            const bool useMorphed = hasAnimatedPose || hasActiveMorph;
            Vector<Vertex> morphedVertices;
            if (useMorphed)
                ApplyMorphTargets(mesh, weights.data(), weights.size(), morphedVertices);
            const Vector<Vertex>& vertices = useMorphed ? morphedVertices : mesh.Vertices;
            const bool animated = hasAnimatedPose && Playback.Pose[i].size() == vertices.size();
            if (animated)
            {
                for (size_t j = 0; j < morphedVertices.size(); ++j)
                {
                    const auto& p = Playback.Pose[i][j];
                    auto& vertex = morphedVertices[j];
                    vertex.Position[0] = p.X;
                    vertex.Position[1] = p.Y;
                    vertex.Position[2] = p.Z;
                    vertex.Normal[0] = vertex.Normal[1] = vertex.Normal[2] = 0;
                }
                for (size_t j = 2; j < mesh.Indices.size(); j += 3)
                {
                    const auto a = mesh.Indices[j - 2], b = mesh.Indices[j - 1], c = mesh.Indices[j];
                    const auto origin = glm::make_vec3(morphedVertices[a].Position);
                    const auto n = glm::cross(glm::make_vec3(morphedVertices[b].Position) - origin,
                                              glm::make_vec3(morphedVertices[c].Position) - origin);
                    for (auto index : {a, b, c})
                        for (int axis = 0; axis < 3; ++axis)
                            morphedVertices[index].Normal[axis] += n[axis];
                }
            }
            Surface surface;
            auto imageAt = [&](size_t idx) -> const Image::Image8* {
                return idx < m_BaseColors.size() && m_BaseColors[idx].Valid ? &m_BaseColors[idx] : nullptr;
            };
            if (!Clay && !Rig && mesh.MaterialIndex < m_Model->GetMaterialCount() &&
                mesh.MaterialIndex < m_MaterialMaps.size())
            {
                const auto& material = m_Model->GetMaterial(mesh.MaterialIndex);
                const auto& maps = m_MaterialMaps[mesh.MaterialIndex];
                surface.Image = imageAt(maps.BaseColor);
                surface.NormalMap = imageAt(maps.Normal);
                surface.MetallicRoughnessMap = imageAt(maps.MetallicRoughness);
                surface.OcclusionMap = imageAt(maps.Occlusion);
                surface.EmissiveMap = imageAt(maps.Emissive);
                surface.NormalScale = maps.NormalScale;
                surface.OcclusionStrength = maps.OcclusionStrength;
                surface.MetallicFactor = maps.MetallicFactor;
                surface.RoughnessFactor = maps.RoughnessFactor;
                surface.EmissiveFactor = maps.EmissiveFactor;
                if (material.AlphaMode == AlphaMode::Mask)
                    surface.Cutoff = material.AlphaCutoff * 255.f;
            }
            if (Face && i == 0 && !Clay && m_BaseColors.front().Valid)
                surface.Image = &m_BaseColors.front();
            if (Face && i >= 4 && (i - 4) < m_MaterialMaps.size())
            {
                if (const auto* img = imageAt(m_MaterialMaps[i - 4].BaseColor))
                {
                    surface.Image = img;
                    surface.Cutoff = 80.f;
                }
            }
            glm::vec3 tint(surface.Image ? 1.f : .62f);
            glm::vec3 linearFactor(1.f);
            const auto slot = Starter && (inspectFeet || !Clothing) && foot && !detail.Nail ? 0u : mesh.MaterialIndex;
            if (model.contains("materials") && slot < model["materials"].size())
            {
                const auto& mat = model["materials"][slot];
                if (mat.contains("pbrMetallicRoughness") && mat["pbrMetallicRoughness"].is_object())
                {
                    const auto& pbr = mat["pbrMetallicRoughness"];
                    if (pbr.contains("baseColorFactor") && pbr["baseColorFactor"].size() == 4)
                    {
                        tint = glm::make_vec3(pbr["baseColorFactor"].get<std::vector<float>>().data());
                        linearFactor = tint;
                    }
                    surface.RoughnessFactor = pbr.value("roughnessFactor", surface.RoughnessFactor);
                    surface.MetallicFactor = pbr.value("metallicFactor", surface.MetallicFactor);
                    tint *= 1.08f - .16f * pbr.value("roughnessFactor", 1.f);
                }
                if (mat.contains("emissiveFactor") && mat["emissiveFactor"].is_array() &&
                    mat["emissiveFactor"].size() == 3)
                {
                    surface.EmissiveFactor = {mat["emissiveFactor"][0].get<float>(),
                                              mat["emissiveFactor"][1].get<float>(),
                                              mat["emissiveFactor"][2].get<float>()};
                }
            }
            const bool pbrShading = surface.HasPbrMaps() && !Clay && !Rig && !Illustrated && !Face;
            if (Clay || Rig || (!Clothing && Starter && (name == "Jacket" || name == "Pants" || name == "Waist")))
                tint = glm::vec3(.62f);
            if (detail.Palm && !Clay && !Rig)
                tint *= glm::mix(glm::vec3(1), glm::vec3(1.16f,.86f,.79f),detail.Values[2]);
            tint *= Rig ? .3f : Exposure;
            std::vector<glm::vec3> points, projected, viewNormals;
            std::vector<float> lighting, dyeWeights;
            if (output)
                output->Begin(name);
            std::vector<glm::vec3> contacts;
            const auto* previous = i < PreviousCloth.size() && PreviousCloth[i].size() == vertices.size()
                ? &PreviousCloth[i] : nullptr;
            const bool parallelVerts = !output && !SimulateCloth && !(Face && i == 0) && vertices.size() >= 1024;
            points.resize(vertices.size());
            projected.resize(vertices.size());
            viewNormals.resize(vertices.size());
            lighting.resize(vertices.size());
            std::vector<float> skinJointDye;
            const bool computeDyeWeights = !Starter && hasActiveGarmentTint && !Clay && !Rig && activeGarmentSlot >= 0;
            if (computeDyeWeights)
            {
                dyeWeights.assign(vertices.size(), 0.f);
                if (mesh.IsSkinned() && m_MeshIds[i] < rig.MeshSkins.size() &&
                    model.contains("skins") && model["skins"].is_array() && model.contains("nodes") && model["nodes"].is_array())
                {
                    const size_t skinIdx = rig.MeshSkins[m_MeshIds[i]];
                    if (skinIdx < model["skins"].size() && model["skins"][skinIdx].contains("joints") &&
                        model["skins"][skinIdx]["joints"].is_array())
                    {
                        const auto& joints = model["skins"][skinIdx]["joints"];
                        skinJointDye.assign(joints.size(), 0.f);
                        for (size_t ji = 0; ji < joints.size(); ++ji)
                        {
                            if (!joints[ji].is_number_unsigned())
                                continue;
                            const size_t nodeIdx = joints[ji].get<size_t>();
                            if (nodeIdx < model["nodes"].size() && model["nodes"][nodeIdx].contains("name") &&
                                model["nodes"][nodeIdx]["name"].is_string())
                            {
                                skinJointDye[ji] = JointGarmentMaskWeight(
                                    model["nodes"][nodeIdx]["name"].get<std::string>(), activeGarmentSlot);
                            }
                        }
                    }
                }
            }
            if (SimulateCloth && garment >= 0)
                contacts.resize(vertices.size());
            const bool isSkinnedMesh = mesh.IsSkinned() && m_MeshIds[i] < rig.MeshSkins.size() &&
                                       rig.MeshSkins[m_MeshIds[i]] < rig.Palettes.size();
            const auto* skinPalette = isSkinnedMesh ? &rig.Palettes[rig.MeshSkins[m_MeshIds[i]]] : nullptr;
            const bool isHeadName = Starter && isHeadPart(name);
            const bool isStarterFace = Starter && name == "Face";
            const bool isStarterMouth = Starter && name == "Mouth";
            const bool isStarterNeck = Starter && name == "Neck";
            const bool isStarterBrow = Starter && name.find("brow") != std::string::npos;
            const bool isStarterEye = Starter && name.find("eye") != std::string::npos;
            const bool isStarterIris = Starter && (name.ends_with("iris") || name.ends_with("pupil") || name.ends_with("glint"));
            const bool isStarterFoot = Starter && name.ends_with("foot");
            const int starterToeIdx = [&]() {
                if (!Starter || !foot || isStarterFoot)
                    return -1;
                const auto toePos = name.find("toe ");
                if (toePos == std::string::npos || toePos + 4 >= name.size())
                    return -1;
                return std::clamp(int(name[toePos + 4] - '1'), 0, 4);
            }();
            auto processVertex = [&](size_t v) {
                auto p = detail.Apply(glm::make_vec3(vertices[v].Position));
                if (ImportedFace)
                {
                    p = ImportedFace->Apply(p);
                    if (hasImportedFaceFeat)
                    {
                        const float unit = std::max(0.001f, ImportedFace->UnitsPerCm);
                        const glm::vec3 rel = (p - ImportedFace->Eyes) / unit;
                        const float headMask = 1.f - glm::smoothstep(10.f, 22.f, glm::length(rel));
                        if (headMask > 1e-4f)
                        {
                            const float rx = glm::dot(rel, ImportedFace->Right);
                            const float ry = glm::dot(rel, ImportedFace->Up);
                            const float rz = glm::dot(rel, ImportedFace->Forward);
                            const float jawMask = glm::smoothstep(-2.f, -9.f, ry) * headMask;
                            const float cheekMask = std::max(0.f, 1.f - std::abs(ry + 3.2f) / 4.2f) *
                                                    glm::smoothstep(1.2f, 5.2f, std::abs(rx)) * headMask;
                            const float mouthMask = std::max(0.f, 1.f - std::abs(ry + 6.4f) / 2.8f) *
                                                    (1.f - glm::smoothstep(2.5f, 5.5f, std::abs(rx))) *
                                                    glm::smoothstep(0.f, 4.f, rz) * headMask;
                            const float browMask = std::max(0.f, 1.f - std::abs(ry - 2.2f) / 2.5f) *
                                                   (1.f - glm::smoothstep(4.f, 7.5f, std::abs(rx))) *
                                                   glm::smoothstep(0.f, 3.5f, rz) * headMask;
                            p += ImportedFace->Right * (rx * unit * (.10f * ff.Regions[0] * jawMask +
                                                                     .06f * ff.Regions[1] * cheekMask +
                                                                     .16f * expr.SmileWidth * mouthMask));
                            p += ImportedFace->Up * (unit * (-1.6f * expr.JawOpen * jawMask +
                                                             .9f * expr.CornerLift * mouthMask * std::abs(rx) * .25f +
                                                             .7f * ff.CheekLift * cheekMask +
                                                             .65f * (ff.Regions[2] + ff.Regions[4]) * browMask));
                            p += ImportedFace->Forward * (unit * (.9f * ff.Regions[1] * cheekMask +
                                                                  .6f * ff.CheekLift * cheekMask));
                            if (hasHeadXform)
                            {
                                const glm::vec3 pivot = ImportedFace->Eyes - ImportedFace->Up * (unit * 10.f);
                                const glm::vec3 turned = pivot + headTurn * ((p - pivot) * headScaleMul);
                                p = glm::mix(p, turned, glm::smoothstep(16.f, 10.f, glm::length(rel)));
                            }
                        }
                        const float neckMask = std::max(0.f, 1.f - std::abs(glm::dot(rel, ImportedFace->Up) + 15.f) / 6.f) *
                                               (1.f - glm::smoothstep(5.f, 10.f, std::abs(glm::dot(rel, ImportedFace->Right))));
                        if (neckMask > 1e-4f)
                        {
                            p += ImportedFace->Up * (unit * 2.2f * ff.NeckLength * neckMask);
                            p += ImportedFace->Right * (glm::dot(rel, ImportedFace->Right) * unit * .20f * ff.NeckWidth * neckMask);
                        }
                    }
                }
                if (!Starter && modelH > .7f && p.y < m_Min.y + .12f * modelH)
                {
                    const float side = p.x >= m_Center.x ? 1.f : -1.f;
                    const float fz = glm::clamp((p.z - (m_Center.z - .05f * modelH)) / (.16f * modelH), 0.f, 1.f);
                    const float footCenterX = m_Center.x + side * .06f * modelH;
                    p.x = footCenterX + (p.x - footCenterX) * (1.f + .26f * (footFeat.ForefootWidth - .5f) * fz);
                    const float instep = std::max(0.f, 1.f - std::abs(fz - .42f) / .35f);
                    if (p.y > m_Min.y + .04f * modelH)
                        p.y += .015f * modelH * (footFeat.InstepHeight - .45f) * instep;
                    else
                        p.y += .010f * modelH * (footFeat.ArchHeight - .35f) * instep;
                    if (fz > .62f)
                    {
                        const float toeT = (fz - .62f) / .38f;
                        const float localX = std::abs(p.x - footCenterX) / std::max(.01f, .055f * modelH);
                        const int idx = std::clamp(int(localX * 4.5f), 0, 4);
                        if (idx > 0)
                            p.z += footFeat.ToeOffsetsMm[idx] * .001f * (modelH / 1.70f) * toeT;
                        p.x += side * float(idx - 1.5f) * .004f * footFeat.ToeSpread * toeT;
                        p.y -= .010f * modelH * footFeat.ToeCurl * toeT;
                    }
                    if (std::abs(footFeat.AnklePitch) > 1e-3f)
                    {
                        const glm::vec3 pivot(footCenterX, m_Min.y + .08f * modelH, m_Center.z);
                        const glm::mat3 pitchRot(glm::angleAxis(glm::radians(footFeat.AnklePitch), glm::vec3(1, 0, 0)));
                        p = pivot + pitchRot * (p - pivot);
                    }
                }
                if (!Starter)
                {
                    if (!garmentTests.Pins.empty())
                        p = garmentTests.Apply(p, -1);
                    if (SimulateCloth && p.y >= m_Min.y + .34f * modelH && p.y <= m_Min.y + .78f * modelH)
                    {
                        const float wave = std::sin(ClothPhase + p.y * 9.f + p.x * 6.f) * .007f * ClothWind;
                        const float hemWeight = 1.f - glm::smoothstep(.34f, .78f, (p.y - m_Min.y) / modelH);
                        p.x += wave * (.35f + .65f * hemWeight);
                        p.z += std::cos(ClothPhase * .8f + p.x * 11.f) * .006f * ClothWind * hemWeight;
                    }
                }
                if (isStarterFoot && (inspectFeet || !Clothing))
                    p = detail.BareFoot(p);
                if (Starter && foot)
                {
                    const float side = p.x >= 0.f ? 1.f : -1.f;
                    const float centerX = side * .11f;
                    if (isStarterFoot)
                    {
                        const float u = glm::clamp((p.z - .02f) / .18f, 0.f, 1.f);
                        p.x = centerX + (p.x - centerX) * (1.f + .26f * (footFeat.ForefootWidth - .5f) * u);
                        const float instep = std::max(0.f, 1.f - std::abs(u - .42f) / .35f);
                        if (p.y > .06f)
                            p.y += .024f * (footFeat.InstepHeight - .45f) * instep;
                        else
                            p.y += .016f * (footFeat.ArchHeight - .35f) * instep;
                    }
                    else if (starterToeIdx >= 0)
                    {
                        if (starterToeIdx > 0)
                            p.z += footFeat.ToeOffsetsMm[starterToeIdx] * .001f;
                        const float fan = float(starterToeIdx - 1.5f) * .0065f * footFeat.ToeSpread;
                        p.x += side * fan;
                        p.y -= .018f * footFeat.ToeCurl * (starterToeIdx == 0 ? .85f : 1.f);
                        p.z -= .012f * footFeat.ToeCurl;
                    }
                    if (std::abs(footFeat.AnklePitch) > 1e-3f)
                    {
                        const glm::vec3 pivot(centerX, .12f, 0.f);
                        const glm::mat3 pitchRot(glm::angleAxis(glm::radians(footFeat.AnklePitch), glm::vec3(1, 0, 0)));
                        p = pivot + pitchRot * (p - pivot);
                    }
                }
                if (Face && i == 0)
                    Head[v] = p;
                if (Face)
                    p = .01f * (i == 0 || i >= 4 ? Face->Apply(p) : p);
                if (isStarterIris)
                    p += glm::vec3(.011f * Gaze.x, -.006f * Gaze.y, -.002f * glm::dot(Gaze, Gaze));
                if (Starter)
                {
                    if (isStarterFace)
                    {
                        const float sideX = std::abs(p.x);
                        const float jaw = glm::clamp((1.53f - p.y) / .14f, 0.f, 1.f);
                        const float cheek = std::max(0.f, 1.f - std::abs(p.y - 1.54f) / .06f) * glm::smoothstep(.02f, .09f, sideX);
                        p.x *= 1.f + .09f * ff.Regions[0] * (0.4f + 0.6f * jaw) + .05f * ff.Regions[1] * cheek;
                        p.z += .012f * ff.Regions[1] * cheek + .010f * ff.CheekLift * cheek;
                        p.y -= .016f * expr.JawOpen * jaw * jaw * glm::smoothstep(-.02f, .06f, p.z);
                        p.y += .008f * ff.CheekLift * cheek;
                    }
                    else if (isStarterMouth)
                    {
                        const float u = std::clamp(p.x / .04f, -1.f, 1.f);
                        const float upper = p.y >= 1.49f ? 1.f : -1.f;
                        p.x *= 1.f + .22f * expr.SmileWidth + .14f * ff.Regions[5];
                        p.y += (.014f * expr.CornerLift + .008f * ff.Asymmetry * (u >= 0.f ? 1.f : -1.f)) * u * u;
                        p.y += upper * (.012f * expr.JawOpen + .004f * ff.GumExposure * std::max(0.f, upper));
                        p.y -= upper * .003f * ff.LipThinning;
                        p.z += .002f * expr.JawOpen * (1.f - u * u);
                    }
                    else if (isStarterNeck)
                    {
                        const float t = glm::clamp((p.y - 1.33f) / .14f, 0.f, 1.f);
                        p.y += .028f * ff.NeckLength * t;
                        p.x *= 1.f + .22f * ff.NeckWidth;
                        p.z *= 1.f + .22f * ff.NeckWidth;
                    }
                    else if (isStarterBrow)
                    {
                        p.y += .010f * ff.Regions[2] + .006f * ff.Regions[4];
                    }
                    else if (isStarterEye)
                    {
                        const float eyeS = 1.f + .16f * ff.Regions[3];
                        const float ey = 1.577f, ex = p.x >= 0.f ? .063f : -.063f;
                        p.x = ex + (p.x - ex) * eyeS;
                        p.y = ey + (p.y - ey) * eyeS;
                    }
                    if (isHeadName)
                    {
                        p.y += .028f * ff.NeckLength;
                        if (hasHeadXform)
                            p = headPivot + headTurn * ((p - headPivot) * headScaleMul);
                    }
                }
                if (garment >= 0)
                {
                    p = pattern.Fit(garment, p);
                    if (SimulateCloth)
                        p = Cloth[garment].Sample(p, ClothPhase);
                    if (!garmentTests.Pins.empty())
                        p = garmentTests.Apply(p, garment);
                }
                points[v] = p;
                auto normal = glm::make_vec3(vertices[v].Normal);
                if (animated)
                {
                    const auto original = glm::make_vec3(mesh.Vertices[v].Normal);
                    const float length = glm::length(normal);
                    normal = length > 1e-8f ? normal / length : original;
                    if (glm::dot(normal, original) < 0.f)
                        normal = -normal;
                }
                p = SculptPoint(p, strokes);
                if (skinPalette)
                {
                    const auto& palette = *skinPalette;
                    glm::vec4 posed(0);
                    glm::vec3 posedNormal(0);
                    auto add = [&](const auto& joints, const auto& factors) {
                        for (size_t j = v * 4; j < v * 4 + 4; ++j)
                            if (factors[j] > 0 && joints[j] < palette.size())
                            {
                                posed += factors[j] * (palette[joints[j]] * glm::vec4(p, 1));
                                posedNormal += factors[j] * (glm::mat3(palette[joints[j]]) * normal);
                            }
                    };
                    add(mesh.Joints0, mesh.Weights0);
                    if (mesh.HasSkinning1())
                        add(mesh.Joints1, mesh.Weights1);
                    if (posed.w > .00001f)
                    {
                        p = glm::vec3(posed) / posed.w;
                        normal = posedNormal;
                    }
                }
                if (SimulateCloth && garment >= 0)
                {
                    const float gap = std::max(.002f, pattern.Spacing);
                    p = previous ? layers.Sweep(garment, (*previous)[v], p, gap) : layers.Resolve(garment, p, gap);
                    p = folds[garment].Resolve(glm::make_vec3(vertices[v].Position), p, .003f);
                    contacts[v] = p;
                }
                normal = turn * normal;
                if (Starter && (page == "Hands" || page == "Feet"))
                    normal = {normal.x, normal.z, normal.y};
                const float vnLen = glm::length(normal);
                viewNormals[v] = vnLen > 1e-6f ? normal / vnLen : glm::vec3(0.f, 0.f, 1.f);
                const float diffuse = glm::dot(normal, glm::vec3(-.34f, .55f, .76f));
                lighting[v] = std::sqrt(.32f + .68f * std::clamp(diffuse, 0.f, 1.f));
                if (output && contacts.empty())
                    output->Vertex(p, glm::make_vec2(vertices[v].TexCoords));
                if (computeDyeWeights)
                {
                    if (!skinJointDye.empty())
                    {
                        float rawW = 0.f;
                        auto acc = [&](const auto& joints, const auto& factors) {
                            for (size_t j = v * 4; j < v * 4 + 4; ++j)
                                if (factors[j] > 0.f && joints[j] < skinJointDye.size())
                                    rawW += factors[j] * skinJointDye[joints[j]];
                        };
                        acc(mesh.Joints0, mesh.Weights0);
                        if (mesh.HasSkinning1())
                            acc(mesh.Joints1, mesh.Weights1);
                        dyeWeights[v] = glm::smoothstep(0.15f, 0.70f, std::clamp(rawW, 0.f, 1.f));
                    }
                    else
                    {
                        const float ny = (p.y - m_Min.y) / modelH;
                        const float horiz = glm::length(glm::vec2(p.x - m_Center.x, p.z - m_Center.z));
                        const float radialKeep = 1.f - glm::smoothstep(.16f * modelH, .23f * modelH, horiz);
                        if (activeGarmentSlot == 0 || activeGarmentSlot == 1)
                            dyeWeights[v] = glm::smoothstep(.50f, .57f, ny) * (1.f - glm::smoothstep(.76f, .83f, ny));
                        else if (activeGarmentSlot == 2)
                            dyeWeights[v] = glm::smoothstep(.45f, .50f, ny) * (1.f - glm::smoothstep(.55f, .60f, ny)) * radialKeep;
                        else
                            dyeWeights[v] = glm::smoothstep(.11f, .18f, ny) * (1.f - glm::smoothstep(.50f, .57f, ny)) * radialKeep;
                    }
                }
                projected[v] = project(p);
            };
            if (parallelVerts && jobs)
            {
                JobSystem::ParallelFor(jobs, vertices.size(), [&](size_t begin, size_t end) {
                    for (size_t v = begin; v < end; ++v)
                        processVertex(v);
                }, 512);
            }
            else
            {
                for (size_t v = 0; v < vertices.size(); ++v)
                    processVertex(v);
            }
            if (detail.Nail && ((page == "Hands" && !detail.Toe) || (page == "Feet" && detail.Toe)))
            {
                glm::vec3 low(1e20f), high(-1e20f);
                for (auto p : points)
                {
                    low = glm::min(low,p);
                    high = glm::max(high,p);
                }
                for (const auto& [a,b] : nails)
                    if (glm::all(glm::lessThan(glm::max(low,a),glm::min(high,b))))
                        ++NailContacts;
                nails.emplace_back(low,high);
            }
            if (!contacts.empty())
            {
                if (previous)
                    for (size_t j = 2; j < mesh.Indices.size(); j+=3)
                        for (size_t k = 0; k < 3; ++k)
                        {
                            const auto a = mesh.Indices[j-2+k], b = mesh.Indices[j-2+(k+1)%3];
                            if (std::max(a,b) < contacts.size())
                                layers.SweepEdge(garment,(*previous)[a],(*previous)[b],contacts[a],contacts[b],
                                                 std::max(.002f,pattern.Spacing));
                        }
                for (size_t v = 0; v < contacts.size(); ++v)
                {
                    projected[v] = project(contacts[v]);
                    if (output)
                        output->Vertex(contacts[v],glm::make_vec2(vertices[v].TexCoords));
                }
            }
            if (!contacts.empty())
                for (size_t j = 2; j < mesh.Indices.size(); j += 3)
                {
                    const auto a = mesh.Indices[j-2], b = mesh.Indices[j-1], c = mesh.Indices[j];
                    if (std::max({a,b,c}) < contacts.size())
                    {
                        if (previous)
                            layers.AddMoving(garment,contacts[a],contacts[b],contacts[c],
                                             (*previous)[a],(*previous)[b],(*previous)[c]);
                        else
                            layers.Add(garment,contacts[a],contacts[b],contacts[c]);
                    }
                }
            if (!contacts.empty())
                nextCloth[i] = std::move(contacts);
            if (output)
            {
                for (size_t k = 2; k < mesh.Indices.size(); k += 3)
                    output->Triangle(mesh.Indices[k-2], mesh.Indices[k-1], mesh.Indices[k]);
                output->End();
                continue;
            }
            if (Markers && !projected.empty())
            {
                const auto tip = std::max_element(projected.begin(), projected.end(),
                    [](const auto& a, const auto& b) { return a.z < b.z; });
                Landmarks.emplace_back(*tip, name == "Nose" ? "Nose tip" : name);
            }
            const uint32_t surfIdx = static_cast<uint32_t>(m_MeshSurfaces.size());
            MeshSurface meshSurf;
            meshSurf.Image = surface.Image;
            meshSurf.NormalMap = surface.NormalMap;
            meshSurf.MetallicRoughnessMap = surface.MetallicRoughnessMap;
            meshSurf.OcclusionMap = surface.OcclusionMap;
            meshSurf.EmissiveMap = surface.EmissiveMap;
            meshSurf.NormalScale = surface.NormalScale;
            meshSurf.OcclusionStrength = surface.OcclusionStrength;
            meshSurf.MetallicFactor = surface.MetallicFactor;
            meshSurf.RoughnessFactor = surface.RoughnessFactor;
            meshSurf.EmissiveFactor = surface.EmissiveFactor;
            meshSurf.Cutoff = surface.Cutoff;
            meshSurf.MeshId = m_Current;
            meshSurf.MeshIndex = i;
            meshSurf.PbrShading = pbrShading;
            meshSurf.DyeColor = (!Starter && hasActiveGarmentTint && !Clay && !Rig && activeGarmentSlot >= 0)
                                    ? activeGarmentColor
                                    : glm::vec3(0.f);
            meshSurf.DyeStrength = (page == "Clothing" && garment == Fabric.Selected)
                                       ? 0.f
                                       : ((!Starter && hasActiveGarmentTint && !Clay && !Rig && activeGarmentSlot >= 0)
                                              ? 0.74f
                                              : 0.f);
            m_MeshSurfaces.push_back(meshSurf);
            const bool inspectGarment = (page == "Clothing" && garment == Fabric.Selected);
            for (size_t j = 2; j < mesh.Indices.size(); j += 3)
            {
                const auto a = mesh.Indices[j - 2], b = mesh.Indices[j - 1], c = mesh.Indices[j];
                if (std::max({a, b, c}) >= points.size())
                    continue;
                const glm::vec3 pa = projected[a], pb = projected[b], pc = projected[c];
                const float nz = (pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x);
                if (!std::isfinite(nz) || std::abs(nz) < .001f)
                    continue;
                const int x0 = static_cast<int>(std::clamp(std::min({pa.x, pb.x, pc.x}), 0.f, float(Width)));
                const int x1 = static_cast<int>(std::clamp(std::max({pa.x, pb.x, pc.x}), -1.f, float(Width - 1)));
                const int y0 = static_cast<int>(std::clamp(std::min({pa.y, pb.y, pc.y}), 0.f, float(Height)));
                const int y1 = static_cast<int>(std::clamp(std::max({pa.y, pb.y, pc.y}), -1.f, float(Height - 1)));
                if (x0 > x1 || y0 > y1)
                    continue;

                DrawTri tri;
                tri.A = pa; tri.B = pb; tri.C = pc;
                tri.P = points[a]; tri.Q = points[b]; tri.R = points[c];
                tri.Light = {lighting[a], lighting[b], lighting[c]};
                tri.LinearTint = linearFactor;
                tri.SurfaceIdx = surfIdx;
                tri.Det = nz;
                tri.X0 = x0; tri.X1 = x1; tri.Y0 = y0; tri.Y1 = y1;
                if (surface.Image || pbrShading)
                {
                    tri.UV[0] = glm::make_vec2(vertices[a].TexCoords);
                    tri.UV[1] = glm::make_vec2(vertices[b].TexCoords);
                    tri.UV[2] = glm::make_vec2(vertices[c].TexCoords);
                }
                if (pbrShading)
                {
                    tri.Normal[0] = viewNormals[a];
                    tri.Normal[1] = viewNormals[b];
                    tri.Normal[2] = viewNormals[c];
                    if (surface.NormalMap)
                    {
                        const glm::vec3 e1 = turn * (tri.Q - tri.P);
                        const glm::vec3 e2 = turn * (tri.R - tri.P);
                        const glm::vec2 d1 = tri.UV[1] - tri.UV[0];
                        const glm::vec2 d2 = tri.UV[2] - tri.UV[0];
                        const float det = d1.x * d2.y - d2.x * d1.y;
                        if (std::abs(det) > 1e-10f)
                        {
                            const float inv = 1.f / det;
                            tri.Tangent = (e1 * d2.y - e2 * d1.y) * inv;
                            tri.Bitangent = (e2 * d1.x - e1 * d2.x) * inv;
                            tri.HasTangentFrame = true;
                        }
                    }
                }
                if (Face && (i == 2 || i == 3))
                {
                    tri.EyeRest[0] = glm::make_vec3(mesh.Vertices[a].Position);
                    tri.EyeRest[1] = glm::make_vec3(mesh.Vertices[b].Position);
                    tri.EyeRest[2] = glm::make_vec3(mesh.Vertices[c].Position);
                }
                if (animated && i == 1)
                    tri.Tongue = {Playback.Pose[i][a].Tongue, Playback.Pose[i][b].Tongue,
                                  Playback.Pose[i][c].Tongue};
                auto shade = tint;
                if (inspectGarment)
                {
                    auto rest = [&](size_t k) { return glm::make_vec3(mesh.Vertices[k].Position); };
                    shade = Fabric.Inspect({rest(a), rest(b), rest(c)}, {tri.P, tri.Q, tri.R}, tint);
                }
                else if (meshSurf.DyeStrength > 0.f)
                {
                    tri.DyeMask = {dyeWeights[a], dyeWeights[b], dyeWeights[c]};
                }
                tri.Color = 255.f * glm::sqrt(glm::clamp(shade, 0.f, 1.f));
                m_DrawTris.push_back(tri);
            }
        }
        if (!output)
        {
            constexpr int kBandHeight = 16;
            const size_t bandCount = static_cast<size_t>((Height + kBandHeight - 1) / kBandHeight);
            if (m_BandTris.size() < bandCount)
                m_BandTris.resize(bandCount);
            for (size_t b = 0; b < bandCount; ++b)
                m_BandTris[b].clear();
            for (uint32_t ti = 0; ti < static_cast<uint32_t>(m_DrawTris.size()); ++ti)
            {
                const auto& tri = m_DrawTris[ti];
                const size_t b0 = static_cast<size_t>(tri.Y0 / kBandHeight);
                const size_t b1 = std::min(bandCount - 1, static_cast<size_t>(tri.Y1 / kBandHeight));
                for (size_t b = b0; b <= b1; ++b)
                    m_BandTris[b].push_back(ti);
            }
            if (jobs && bandCount > 1 && m_DrawTris.size() >= 64)
            {
                JobSystem::ParallelFor(jobs, bandCount, [&](size_t band) {
                    const int by0 = static_cast<int>(band) * kBandHeight;
                    const int by1 = std::min(Height - 1, by0 + kBandHeight - 1);
                    for (uint32_t ti : m_BandTris[band])
                    {
                        const auto& tri = m_DrawTris[ti];
                        RasterizeTri(tri, m_MeshSurfaces[tri.SurfaceIdx], by0, by1);
                    }
                });
            }
            else
            {
                for (size_t band = 0; band < bandCount; ++band)
                {
                    const int by0 = static_cast<int>(band) * kBandHeight;
                    const int by1 = std::min(Height - 1, by0 + kBandHeight - 1);
                    for (uint32_t ti : m_BandTris[band])
                    {
                        const auto& tri = m_DrawTris[ti];
                        RasterizeTri(tri, m_MeshSurfaces[tri.SurfaceIdx], by0, by1);
                    }
                }
            }
            PreviousCloth = std::move(nextCloth);
            ClothToBind.clear();
            if (!PreviousCloth.empty() && !rig.Palettes.empty())
                for (const auto& joint : rig.Palettes.front())
                    ClothToBind.push_back(glm::inverse(joint));
        }
        if (output)
            return m_Pixels;
        // Procedural 3D teeth arch and eyelash fans for Starter rigs.
        if (Starter && !Rig && !output)
        {
            const bool showOral = ff.ShowTeeth && (expr.JawOpen > 0.01f || page == "Mouth");
            const glm::mat4 headXform =
                (!rig.Palettes.empty() && rig.Palettes.front().size() > 4)
                    ? rig.Palettes.front()[4]
                    : glm::mat4(1.f);
            auto xformHeadPoint = [&](glm::vec3 p) {
                p.y += .028f * ff.NeckLength;
                if (hasHeadXform)
                    p = headPivot + headTurn * ((p - headPivot) * headScaleMul);
                return glm::vec3(headXform * glm::vec4(p, 1.f));
            };
            auto emitQuad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                                glm::vec3 baseCol, float rough, float clayShade = .62f) {
                const glm::vec3 wa = xformHeadPoint(a), wb = xformHeadPoint(b);
                const glm::vec3 wc = xformHeadPoint(c), wd = xformHeadPoint(d);
                const glm::vec3 n = glm::normalize(glm::cross(wb - wa, wc - wa) + glm::vec3(0.f, 0.f, 1e-6f));
                const float diff = glm::dot(turn * n, glm::vec3(-.34f, .55f, .76f));
                const float shadeL = std::sqrt(.34f + .66f * std::clamp(std::abs(diff), 0.f, 1.f));
                const glm::vec3 tint = (Clay ? glm::vec3(clayShade) : baseCol * (1.08f - .16f * rough)) * Exposure;
                Surface blank;
                const glm::vec3 pa = project(wa), pb = project(wb), pc = project(wc), pd = project(wd);
                Triangle(pa, pb, pc, tint, wa, wb, wc, {shadeL, shadeL, shadeL}, blank, false, tint);
                Triangle(pa, pc, pd, tint, wa, wc, wd, {shadeL, shadeL, shadeL}, blank, false, tint);
            };
            if (showOral && page != "Feet" && page != "Hands")
            {
                const float jawDrop = .018f * expr.JawOpen + (page == "Mouth" ? .008f : 0.f);
                const float mouthY = 1.49f;
                const float mouthZ = .158f + .004f * expr.JawOpen;
                const float archW = .028f + .008f * ff.UpperArchWidth + .004f * ff.MolarWidth;
                const float gap = .0038f * ff.CentralGap;
                const float wear = 1.f - .42f * ff.WornDown;
                const glm::vec3 gumCol(.72f, .34f, .34f);
                const glm::vec3 cavityCol(.13f, .05f, .06f);
                const glm::vec3 toothCol(ff.TeethColor[0], ff.TeethColor[1], ff.TeethColor[2]);

                // Dark inner oral cavity backing
                emitQuad({-archW * 1.05f, mouthY + .018f, mouthZ - .011f},
                         { archW * 1.05f, mouthY + .018f, mouthZ - .011f},
                         { archW * 1.05f, mouthY - .018f - jawDrop, mouthZ - .011f},
                         {-archW * 1.05f, mouthY - .018f - jawDrop, mouthZ - .011f},
                         cavityCol, .95f, .16f);

                // Upper & lower gum bands
                const float gumH = .0055f + .0045f * ff.GumExposure;
                constexpr int kArchSegs = 10;
                for (int s = 0; s < kArchSegs; ++s)
                {
                    const float u0 = -1.f + 2.f * s / kArchSegs;
                    const float u1 = -1.f + 2.f * (s + 1) / kArchSegs;
                    const float x0 = u0 * archW, x1 = u1 * archW;
                    const float z0 = mouthZ - .007f * u0 * u0;
                    const float z1 = mouthZ - .007f * u1 * u1;
                    // Upper gum
                    emitQuad({x0, mouthY + .008f + gumH, z0}, {x1, mouthY + .008f + gumH, z1},
                             {x1, mouthY + .006f, z1}, {x0, mouthY + .006f, z0}, gumCol, .48f, .44f);
                    // Lower gum
                    emitQuad({x0, mouthY - .005f - jawDrop, z0}, {x1, mouthY - .005f - jawDrop, z1},
                             {x1, mouthY - .007f - jawDrop - gumH, z1},
                             {x0, mouthY - .007f - jawDrop - gumH, z0}, gumCol, .48f, .44f);
                }

                // 10 upper teeth + 10 lower teeth around curved arch
                constexpr int kHalf = 5;
                for (int side : {-1, 1})
                {
                    for (int ti = 0; ti < kHalf; ++ti)
                    {
                        const float slot = (archW - gap * .5f) / kHalf;
                        const float tx0 = side * (gap * .5f + ti * slot + slot * .07f);
                        const float tx1 = side * (gap * .5f + (ti + 1) * slot - slot * .07f);
                        const float xl = std::min(tx0, tx1), xr = std::max(tx0, tx1);
                        const float un0 = xl / archW, un1 = xr / archW;
                        const float tz0 = mouthZ + .002f - .007f * un0 * un0;
                        const float tz1 = mouthZ + .002f - .007f * un1 * un1;
                        const bool canine = (ti == 2);
                        const float uH = (.0065f + .0045f * ff.UpperIncisorHeight) * wear *
                                         (canine ? (1.f + .16f * ff.CanineProminence) : 1.f);
                        const float lH = (.0052f + .0038f * ff.LowerArchHeight) * wear *
                                         (canine ? (1.f + .12f * ff.CanineProminence) : 1.f);
                        const float uTop = mouthY + .007f + .002f * ff.GumExposure;
                        emitQuad({xl, uTop, tz0}, {xr, uTop, tz1},
                                 {xr, uTop - uH, tz1}, {xl, uTop - uH, tz0}, toothCol, ff.TeethRoughness, .86f);
                        const float lBot = mouthY - .006f - jawDrop + .002f * ff.LowerTeeth;
                        emitQuad({xl, lBot + lH, tz0}, {xr, lBot + lH, tz1},
                                 {xr, lBot, tz1}, {xl, lBot, tz0}, toothCol, ff.TeethRoughness, .86f);
                    }
                }
            }
            if (ff.ShowEyelashes && page != "Feet" && page != "Hands")
            {
                const int lashCount = std::max(4, static_cast<int>(5 + 11 * ff.LashDensity));
                const float lashLen = .004f + .012f * ff.LashLength;
                const float curlUp = .002f + .009f * ff.LashCurl;
                const float halfW = .0006f + .0012f * ff.LashThickness;
                const float eyeS = 1.f + .16f * ff.Regions[3];
                const glm::vec3 lashCol(ff.LashColor[0], ff.LashColor[1], ff.LashColor[2]);
                for (float side : {-1.f, 1.f})
                {
                    const glm::vec3 eyeC(side * .063f, 1.577f, .148f);
                    for (int li = 0; li < lashCount; ++li)
                    {
                        const float t = lashCount > 1 ? float(li) / (lashCount - 1) : .5f;
                        const float a = (t - .5f) * 1.9f;
                        const glm::vec3 root = eyeC + glm::vec3(side * .026f * std::sin(a * .75f),
                                                                .020f * std::cos(a * .55f),
                                                                .011f * std::cos(a * .5f)) * eyeS;
                        const glm::vec3 tip = root + glm::vec3(side * lashLen * .38f * t,
                                                               curlUp,
                                                               lashLen * .9f);
                        emitQuad(root + glm::vec3(-halfW, 0, 0), root + glm::vec3(halfW, 0, 0),
                                 tip + glm::vec3(halfW * .25f, 0, 0), tip + glm::vec3(-halfW * .25f, 0, 0),
                                 lashCol, .65f);
                        if (ff.LowerLashes > .05f && (li % 2 == 0))
                        {
                            const glm::vec3 lRoot = eyeC + glm::vec3(side * .024f * std::sin(a * .7f),
                                                                     -.019f * std::cos(a * .55f),
                                                                     .010f * std::cos(a * .5f)) * eyeS;
                            const glm::vec3 lTip = lRoot + glm::vec3(side * lashLen * .2f * t,
                                                                     -.005f * ff.LowerLashes,
                                                                     lashLen * .55f * ff.LowerLashes);
                            emitQuad(lRoot + glm::vec3(-halfW * .7f, 0, 0), lRoot + glm::vec3(halfW * .7f, 0, 0),
                                     lTip + glm::vec3(halfW * .2f, 0, 0), lTip + glm::vec3(-halfW * .2f, 0, 0),
                                     lashCol, .7f);
                        }
                    }
                }
            }
        }
        if (Face && Hair)
        {
            // Bind to the rig first, then apply the same continuous shape field
            // as the skin, including loose locks outside the contact radius.
            const auto projectHair = [&](glm::vec3 p) { return project(.01f * Face->Apply(p)); };
            Scalp.Draw(Head, projectHair, Width, Height, m_Depth, m_Pixels, Clay, Exposure, page == "Hair");
            Brows.Draw(Head, projectHair, Width, Height, m_Depth, m_Pixels, Clay, Exposure);
        }
        else if (!Face && Hair && !Head.empty() && (!Scalp.Empty() || !Brows.Empty()))
        {
            const auto projectHair = [&](glm::vec3 p) {
                glm::vec3 meters = .01f * p;
                if (ImportedFace)
                    meters = ImportedFace->Apply(meters);
                return project(meters);
            };
            if (!Scalp.Empty())
                Scalp.Draw(Head, projectHair, Width, Height, m_Depth, m_Pixels, Clay, Exposure, page == "Hair");
            if (!Brows.Empty())
                Brows.Draw(Head, projectHair, Width, Height, m_Depth, m_Pixels, Clay, Exposure);
        }
        InkPixels = 0;
        if (Illustrated)
            for (int y = 1; y < Height - 1; ++y)
                for (int x = 1; x < Width - 1; ++x)
                {
                    const int k = y * Width + x;
                    if (m_Depth[k] <= -1e20f)
                        continue;
                    for (int step : {1, -1, Width, -Width})
                        if (m_Depth[k] - m_Depth[k + step] > 4.f ||
                            m_Parts[k] != m_Parts[k + step])
                        {
                            for (int c = 0; c < 3; ++c)
                                m_Pixels[k * 4 + c] = 12 + m_Pixels[k * 4 + c] / 5;
                            ++InkPixels;
                            break;
                        }
                }
        const auto& drawing = Drawing();
        const auto& photo = drawing.Photo;
        if (Reference && photo.Valid)
        {
            const float scale = drawing.Scale * std::min(float(Width) / photo.Width, float(Height) / photo.Height);
            for (int y = 0; y < Height; ++y)
                for (int x = 0; x < (Split ? Width / 2 : Width); ++x)
                {
                    const int u = static_cast<int>((x - Width * (.5f + drawing.Offset.x)) / scale + photo.Width * .5f);
                    const int v = static_cast<int>((y - Height * (.5f + drawing.Offset.y)) / scale + photo.Height * .5f);
                    if (u < 0 || v < 0 || u >= int(photo.Width) || v >= int(photo.Height))
                        continue;
                    const size_t k = (y * Width + x) * 4;
                    const float alpha = (Split ? 1.f : drawing.Alpha) * photo.Pixels[(v * photo.Width + u) * 4 + 3] / 255.f;
                    for (int c = 0; c < 3; ++c)
                    {
                        const auto pixel = photo.Pixels[(v * photo.Width + u) * 4 + c];
                        m_Pixels[k + c] = uint8_t(glm::mix(float(m_Pixels[k+c]), float(pixel), alpha));
                    }
                }
        }
        auto dot = [&](glm::vec2 pos, int radius) {
            if (!(pos.x >= 0 && pos.y >= 0 && pos.x < Width && pos.y < Height))
                return;
            for (int dy = -radius; dy <= radius; ++dy)
                for (int dx = -radius; dx <= radius; ++dx)
                {
                    const int x = int(pos.x) + dx, y = int(pos.y) + dy;
                    const int d = dx * dx + dy * dy;
                    if (x < 0 || y < 0 || x >= Width || y >= Height || d > radius * radius)
                        continue;
                    const int k = (y * Width + x) * 4;
                    const bool border = d > (radius - 1) * (radius - 1);
                    m_Pixels[k] = border ? 255 : 36;
                    m_Pixels[k + 1] = border ? 255 : 130;
                    m_Pixels[k + 2] = 255;
                    m_Pixels[k + 3] = 255;
                }
        };
        if (Reference && photo.Valid && !output)
        {
            const glm::vec2 size(Width,Height), image(photo.Width,photo.Height);
            const float scale = drawing.Scale*std::min(size.x/image.x,size.y/image.y);
            for (auto pin : drawing.Pins)
                if (pin[0] != 0 || pin[1] != 0)
                {
                    const auto pos = size*(.5f+drawing.Offset)+scale*image*(glm::vec2(pin[0],pin[1])-.5f);
                    if (!Split || pos.x < Width*.5f)
                        dot(pos,5);
                }
        }
        if (Guide && Starter && page == "Hands")
            for (const auto& mesh : model["meshes"])
            {
                const auto name = mesh["name"].get<std::string>();
                if (!name.starts_with(RightHand ? "Right finger " : "Left finger ") ||
                    !mesh.contains("extras") || !mesh["extras"].contains("wristToTip"))
                    continue;
                const auto& tip = mesh["extras"]["wristToTip"];
                const float side = RightHand ? 1.f : -1.f;
                const float offset = tip[1].get<float>();
                const glm::vec3 wrist(side * .72f, 1.27f, 0);
                const glm::vec3 base(side * .789f, 1.27f, offset);
                const glm::vec3 end(side * (.72f + tip[0].get<float>()), 1.27f,
                                    offset * (1.f + .42f * mesh["weights"][0].get<float>()));
                bones.emplace_back(project(wrist), project(base));
                const DigitDetail digit(model,name);
                const auto joint = glm::mix(base,end,.45f);
                bones.emplace_back(project(base),project(digit.Apply(joint)));
                bones.emplace_back(project(digit.Apply(joint)),project(digit.Apply(end)));
            }
        for (auto [start, end] : bones)
        {
            const float length = std::clamp(glm::distance(start, end), 1.f, 2048.f);
            for (int i = 0; i < length; ++i)
                dot(glm::mix(start, end, i / length), 1);
            dot(end, 4);
        }
        for (const auto& joint : Joints)
            if (joint.Node == SelectedJoint)
                for (int j = 0; j < 72; ++j)
                {
                    const float t = j * 6.283185f / 72;
                    dot(joint.Center + 17.f * glm::vec2(std::cos(t), std::sin(t)), 1);
                }
        for (const auto& landmark : Landmarks)
            dot(landmark.first, 4);
        // Garment Pull / Pin visual overlays during Clothing authoring
        if (!output && page == "Clothing" && !garmentTests.Pins.empty())
        {
            auto coloredDot = [&](glm::vec2 pos, int radius, uint8_t cr, uint8_t cg, uint8_t cb) {
                if (!(pos.x >= 0 && pos.y >= 0 && pos.x < Width && pos.y < Height))
                    return;
                for (int dy = -radius; dy <= radius; ++dy)
                    for (int dx = -radius; dx <= radius; ++dx)
                    {
                        const int x = int(pos.x) + dx, y = int(pos.y) + dy;
                        const int d = dx * dx + dy * dy;
                        if (x < 0 || y < 0 || x >= Width || y >= Height || d > radius * radius)
                            continue;
                        const int k = (y * Width + x) * 4;
                        const bool border = d > (radius - 1) * (radius - 1);
                        m_Pixels[k] = border ? 255 : cr;
                        m_Pixels[k + 1] = border ? 255 : cg;
                        m_Pixels[k + 2] = border ? 255 : cb;
                        m_Pixels[k + 3] = 255;
                    }
            };
            for (const auto& pin : garmentTests.Pins)
            {
                const glm::vec3 pRest = project(pin.RestPos);
                const glm::vec3 pTarg = project(pin.TargetPos);
                if (!pin.Pinned)
                {
                    const float len = std::clamp(glm::distance(glm::vec2(pRest), glm::vec2(pTarg)), 1.f, 512.f);
                    for (int s = 0; s <= int(len); ++s)
                    {
                        const glm::vec2 q = glm::mix(glm::vec2(pRest), glm::vec2(pTarg), s / len);
                        coloredDot(q, 1, 90, 195, 255);
                    }
                    coloredDot(pRest, 3, 180, 210, 255);
                    coloredDot(pTarg, 5, 64, 175, 255);
                }
                else
                {
                    coloredDot(pRest, 5, 255, 110, 64);
                }
            }
        }
        // World-scaled cm height ruler along the right viewport edge
        if (ShowHeightRuler && !output && Width >= 120 && Height >= 100 &&
            page != "Hands" && page != "Mouth" && page != "Face" && page != "Eyes" && page != "Hair")
        {
            static constexpr uint8_t kGlyphs[10][9] = {
                {0b011110, 0b100001, 0b100001, 0b100001, 0b100001, 0b100001, 0b100001, 0b100001, 0b011110}, // 0
                {0b001100, 0b010100, 0b000100, 0b000100, 0b000100, 0b000100, 0b000100, 0b000100, 0b011110}, // 1
                {0b011110, 0b100001, 0b000001, 0b000010, 0b000100, 0b001000, 0b010000, 0b100000, 0b111111}, // 2
                {0b011110, 0b100001, 0b000001, 0b000001, 0b001110, 0b000001, 0b000001, 0b100001, 0b011110}, // 3
                {0b000010, 0b000110, 0b001010, 0b010010, 0b100010, 0b111111, 0b000010, 0b000010, 0b000010}, // 4
                {0b111111, 0b100000, 0b100000, 0b111110, 0b000001, 0b000001, 0b000001, 0b100001, 0b011110}, // 5
                {0b001110, 0b010000, 0b100000, 0b111110, 0b100001, 0b100001, 0b100001, 0b100001, 0b011110}, // 6
                {0b111111, 0b000001, 0b000010, 0b000100, 0b000100, 0b001000, 0b001000, 0b001000, 0b001000}, // 7
                {0b011110, 0b100001, 0b100001, 0b100001, 0b011110, 0b100001, 0b100001, 0b100001, 0b011110}, // 8
                {0b011110, 0b100001, 0b100001, 0b100001, 0b011111, 0b000001, 0b000001, 0b000010, 0b011100}, // 9
            };
            auto blendPx = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b, float a) {
                if (x < 0 || y < 0 || x >= Width || y >= Height)
                    return;
                const int k = (y * Width + x) * 4;
                m_Pixels[k] = uint8_t(m_Pixels[k] * (1.f - a) + r * a);
                m_Pixels[k + 1] = uint8_t(m_Pixels[k + 1] * (1.f - a) + g * a);
                m_Pixels[k + 2] = uint8_t(m_Pixels[k + 2] * (1.f - a) + b * a);
                m_Pixels[k + 3] = 255;
            };
            auto drawNumber = [&](int x, int cy, int value) {
                const std::string s = std::to_string(value);
                const int oy = cy - 4;
                // Pass 1: subtle 1px dark drop shadow (+1,+1)
                int ox = x;
                for (char ch : s)
                {
                    if (ch < '0' || ch > '9')
                        continue;
                    const auto& g = kGlyphs[ch - '0'];
                    for (int row = 0; row < 9; ++row)
                        for (int col = 0; col < 6; ++col)
                            if (g[row] & (1 << (5 - col)))
                                blendPx(ox + col + 1, oy + row + 1, 14, 16, 20, 0.68f);
                    ox += 8;
                }
                // Pass 2: crisp 6x9 sans-serif foreground digits
                ox = x;
                for (char ch : s)
                {
                    if (ch < '0' || ch > '9')
                        continue;
                    const auto& g = kGlyphs[ch - '0'];
                    for (int row = 0; row < 9; ++row)
                        for (int col = 0; col < 6; ++col)
                            if (g[row] & (1 << (5 - col)))
                                blendPx(ox + col, oy + row, 230, 236, 244, 0.90f);
                    ox += 8;
                }
            };
            const float baseY = Starter ? 0.f : m_Min.y;
            const float refH = Starter ? 1.70f : modelH;
            const float cmPerUnit = (refH < .8f || refH > 2.4f) ? (168.f / refH) : 100.f;
            const int stepCm = (page == "Feet") ? 2 : 5;
            const int labelCm = (page == "Feet") ? 10 : 20;
            const int maxCm = (page == "Feet") ? 40 : 190;
            // Subtle vertical spine line along the right edge
            const int spineX = Width - 7;
            for (int y = 12; y < Height - 12; ++y)
                blendPx(spineX, y, 210, 218, 228, 0.30f);
            for (int cm = 0; cm <= maxCm; cm += stepCm)
            {
                const float worldY = baseY + float(cm) / cmPerUnit;
                const int sy = int(std::lround(project(glm::vec3(center.x, worldY, center.z)).y));
                if (sy < 12 || sy >= Height - 12)
                    continue;
                const bool major = (cm % labelCm == 0);
                const bool medium = (cm % (labelCm / 2) == 0);
                const int tickLen = major ? 14 : medium ? 9 : 5;
                const float alpha = major ? 0.82f : medium ? 0.50f : 0.28f;
                for (int x = spineX - tickLen; x <= spineX; ++x)
                    blendPx(x, sy, 230, 236, 244, alpha);
                if (major && sy >= 16 && sy < Height - 16)
                {
                    const int textW = int(std::to_string(cm).size()) * 8 - 2;
                    drawNumber(spineX - 18 - textW, sy, cm);
                }
            }
        }
        return m_Pixels;
    }
};
}
