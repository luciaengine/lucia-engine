#include "AssetBakers.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

std::vector<std::string> TokenizeLayerName(const std::string& name)
{
    std::vector<std::string> tokens;
    std::string current;

    auto flush = [&]() {
        if (!current.empty())
        {
            tokens.push_back(current);
            current.clear();
        }
    };

    for (std::size_t i = 0; i < name.size(); ++i)
    {
        const unsigned char raw = static_cast<unsigned char>(name[i]);
        if (!std::isalnum(raw))
        {
            flush();
            continue;
        }
        // Split camelCase boundary (e.g. "leftArm" -> "left", "arm").
        if (i > 0 && std::isupper(raw))
        {
            const unsigned char prev = static_cast<unsigned char>(name[i - 1]);
            if (std::islower(prev) || std::isdigit(prev))
                flush();
        }
        current.push_back(static_cast<char>(std::tolower(raw)));
    }
    flush();
    return tokens;
}

bool MatchesAny(const std::string& token, std::span<const std::string_view> candidates)
{
    for (std::string_view c : candidates)
    {
        if (token == c)
            return true;
    }
    return false;
}

void ClassifyLayerName(const std::string& name,
                       SemanticPartKind& outPart,
                       BodySide& outSide,
                       float& outConfidence)
{
    static constexpr std::array<std::string_view, 3> kLeftTokens = {"left", "l", "lt"};
    static constexpr std::array<std::string_view, 3> kRightTokens = {"right", "r", "rt"};

    static constexpr std::array<std::string_view, 7> kHeadTokens = {
        "head", "skull", "face", "hair", "hat", "helmet", "neck"
    };
    static constexpr std::array<std::string_view, 8> kTorsoTokens = {
        "torso", "chest", "body", "spine", "pelvis", "hip", "waist", "abdomen"
    };
    static constexpr std::array<std::string_view, 5> kHandTokens = {
        "hand", "wrist", "fist", "palm", "glove"
    };
    static constexpr std::array<std::string_view, 4> kLowerArmTokens = {
        "forearm", "elbow", "lowerarm", "bracer"
    };
    static constexpr std::array<std::string_view, 5> kUpperArmTokens = {
        "arm", "upperarm", "shoulder", "sleeve", "bicep"
    };
    static constexpr std::array<std::string_view, 6> kFootTokens = {
        "foot", "feet", "boot", "shoe", "ankle", "toe"
    };
    static constexpr std::array<std::string_view, 4> kLowerLegTokens = {
        "shin", "knee", "calf", "lowerleg"
    };
    static constexpr std::array<std::string_view, 5> kUpperLegTokens = {
        "leg", "thigh", "upperleg", "pant", "pants"
    };
    static constexpr std::array<std::string_view, 4> kWingTokens = {
        "wing", "wings", "pinion", "feather"
    };
    static constexpr std::array<std::string_view, 3> kTailTokens = {
        "tail", "plume", "fin"
    };
    static constexpr std::array<std::string_view, 7> kAccessoryTokens = {
        "cape", "cloak", "scarf", "sword", "shield", "bag", "prop"
    };

    const std::vector<std::string> tokens = TokenizeLayerName(name);
    outPart = SemanticPartKind::Unknown;
    outSide = BodySide::Center;
    outConfidence = 0.0f;

    int bestPriority = -1;
    auto consider = [&](SemanticPartKind kind, int priority, float confidence) {
        if (priority > bestPriority)
        {
            bestPriority = priority;
            outPart = kind;
            outConfidence = confidence;
        }
    };

    for (std::size_t i = 0; i < tokens.size(); ++i)
    {
        const std::string& tok = tokens[i];
        if (outSide == BodySide::Center)
        {
            if (MatchesAny(tok, kLeftTokens))
                outSide = BodySide::Left;
            else if (MatchesAny(tok, kRightTokens))
                outSide = BodySide::Right;
        }

        // Check compound pairs like "upper" + "arm" or "lower" + "leg".
        const bool prevUpper = (i > 0 && tokens[i - 1] == "upper");
        const bool prevLower = (i > 0 && tokens[i - 1] == "lower");

        if (MatchesAny(tok, kHandTokens))
            consider(SemanticPartKind::Hand, 100, 0.95f);
        else if (MatchesAny(tok, kLowerArmTokens) || (prevLower && tok == "arm"))
            consider(SemanticPartKind::LowerArm, 95, 0.92f);
        else if (MatchesAny(tok, kUpperArmTokens) || (prevUpper && tok == "arm"))
            consider(SemanticPartKind::UpperArm, 85, prevUpper ? 0.95f : 0.85f);
        else if (MatchesAny(tok, kFootTokens))
            consider(SemanticPartKind::Foot, 100, 0.95f);
        else if (MatchesAny(tok, kLowerLegTokens) || (prevLower && tok == "leg"))
            consider(SemanticPartKind::LowerLeg, 95, 0.92f);
        else if (MatchesAny(tok, kUpperLegTokens) || (prevUpper && tok == "leg"))
            consider(SemanticPartKind::UpperLeg, 85, prevUpper ? 0.95f : 0.85f);
        else if (MatchesAny(tok, kHeadTokens))
            consider(SemanticPartKind::Head, 90, 0.95f);
        else if (MatchesAny(tok, kTorsoTokens))
            consider(SemanticPartKind::Torso, 80, 0.95f);
        else if (MatchesAny(tok, kWingTokens))
            consider(SemanticPartKind::Wing, 88, 0.92f);
        else if (MatchesAny(tok, kTailTokens))
            consider(SemanticPartKind::Tail, 88, 0.92f);
        else if (MatchesAny(tok, kAccessoryTokens))
            consider(SemanticPartKind::Accessory, 70, 0.80f);
    }
}

int DrawOrderBucket(SemanticPartKind part, BodySide side)
{
    switch (part)
    {
    case SemanticPartKind::Wing:
        return 10;
    case SemanticPartKind::Tail:
        return 15;
    case SemanticPartKind::UpperLeg:
        return side == BodySide::Left ? 20 : 40;
    case SemanticPartKind::LowerLeg:
        return side == BodySide::Left ? 22 : 42;
    case SemanticPartKind::Foot:
        return side == BodySide::Left ? 24 : 44;
    case SemanticPartKind::UpperArm:
        return side == BodySide::Left ? 26 : 60;
    case SemanticPartKind::LowerArm:
        return side == BodySide::Left ? 28 : 62;
    case SemanticPartKind::Hand:
        return side == BodySide::Left ? 30 : 64;
    case SemanticPartKind::Torso:
        return 35;
    case SemanticPartKind::Head:
        return 50;
    case SemanticPartKind::Accessory:
        return 70;
    case SemanticPartKind::Root:
    case SemanticPartKind::Unknown:
        return 80;
    }
    return 80;
}

int BoneSortPriority(SemanticPartKind part)
{
    switch (part)
    {
    case SemanticPartKind::Root:      return 0;
    case SemanticPartKind::Torso:     return 1;
    case SemanticPartKind::Head:      return 2;
    case SemanticPartKind::UpperArm:  return 3;
    case SemanticPartKind::LowerArm:  return 4;
    case SemanticPartKind::Hand:      return 5;
    case SemanticPartKind::UpperLeg:  return 6;
    case SemanticPartKind::LowerLeg:  return 7;
    case SemanticPartKind::Foot:      return 8;
    case SemanticPartKind::Wing:      return 9;
    case SemanticPartKind::Tail:      return 10;
    case SemanticPartKind::Accessory: return 11;
    case SemanticPartKind::Unknown:   return 12;
    }
    return 12;
}

std::uint32_t PackPartSideKey(SemanticPartKind part, BodySide side)
{
    return (static_cast<std::uint32_t>(part) << 8u) | static_cast<std::uint32_t>(side);
}

Mathematics::Vector2 ClosestPointOnBoxToPoint(const LayerAnalysis& box, const Mathematics::Vector2& target)
{
    return Mathematics::Vector2(
        std::clamp(target.x, box.BoundsMinX, box.BoundsMaxX),
        std::clamp(target.y, box.BoundsMinY, box.BoundsMaxY));
}

Mathematics::Vector2 FarthestCornerFromPoint(const LayerAnalysis& box, const Mathematics::Vector2& origin)
{
    const std::array<Mathematics::Vector2, 4> corners = {{
        {box.BoundsMinX, box.BoundsMinY},
        {box.BoundsMaxX, box.BoundsMinY},
        {box.BoundsMinX, box.BoundsMaxY},
        {box.BoundsMaxX, box.BoundsMaxY}
    }};
    Mathematics::Vector2 best = corners[0];
    float bestDistSq = -1.0f;
    for (const auto& c : corners)
    {
        const float dx = c.x - origin.x;
        const float dy = c.y - origin.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 > bestDistSq)
        {
            bestDistSq = d2;
            best = c;
        }
    }
    return best;
}

} // namespace

bool ArtLayer::IsValid() const
{
    return Width > 0 && Height > 0 &&
           Rgba.size() == static_cast<std::size_t>(Width) * Height * 4u;
}

void AutoRigParams::Sanitize()
{
    AlphaThreshold = std::clamp<std::uint8_t>(AlphaThreshold, 1u, 254u);
}

std::string_view SemanticPartLabel(SemanticPartKind part)
{
    switch (part)
    {
    case SemanticPartKind::Unknown:   return "Unknown";
    case SemanticPartKind::Root:      return "Root";
    case SemanticPartKind::Torso:     return "Torso";
    case SemanticPartKind::Head:      return "Head";
    case SemanticPartKind::UpperArm:  return "UpperArm";
    case SemanticPartKind::LowerArm:  return "LowerArm";
    case SemanticPartKind::Hand:      return "Hand";
    case SemanticPartKind::UpperLeg:  return "UpperLeg";
    case SemanticPartKind::LowerLeg:  return "LowerLeg";
    case SemanticPartKind::Foot:      return "Foot";
    case SemanticPartKind::Wing:      return "Wing";
    case SemanticPartKind::Tail:      return "Tail";
    case SemanticPartKind::Accessory: return "Accessory";
    }
    return "Unknown";
}

std::string_view BodySideLabel(BodySide side)
{
    switch (side)
    {
    case BodySide::Center: return "Center";
    case BodySide::Left:   return "Left";
    case BodySide::Right:  return "Right";
    }
    return "Center";
}

RigPlan BuildLayeredArtRigPlan(std::span<const ArtLayer> layers, const AutoRigParams& rawParams)
{
    AutoRigParams params = rawParams;
    params.Sanitize();

    RigPlan plan;
    plan.TotalLayerCount = static_cast<std::uint32_t>(layers.size());
    if (layers.empty())
        return plan;

    // Step 1: Analyze each layer's semantic tokens and opaque alpha bounds (read-only).
    plan.Analyses.reserve(layers.size());
    double globalSumX = 0.0;
    double globalSumY = 0.0;
    double globalWeight = 0.0;
    bool hasTorso = false;
    Mathematics::Vector2 torsoCentroid(0.0f, 0.0f);

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(layers.size()); ++i)
    {
        const ArtLayer& layer = layers[i];
        LayerAnalysis analysis;
        analysis.LayerIndex = i;
        ClassifyLayerName(layer.Name, analysis.Part, analysis.Side, analysis.Confidence);

        if (analysis.Part != SemanticPartKind::Unknown)
            ++plan.MatchedLayerCount;

        if (layer.IsValid())
        {
            std::uint32_t minX = layer.Width;
            std::uint32_t minY = layer.Height;
            std::uint32_t maxX = 0u;
            std::uint32_t maxY = 0u;
            double sumX = 0.0;
            double sumY = 0.0;
            double sumA = 0.0;
            std::uint32_t opaqueCount = 0u;

            for (std::uint32_t y = 0; y < layer.Height; ++y)
            {
                for (std::uint32_t x = 0; x < layer.Width; ++x)
                {
                    const std::size_t idx = (static_cast<std::size_t>(y) * layer.Width + x) * 4u;
                    const std::uint8_t alpha = layer.Rgba[idx + 3u];
                    if (alpha < params.AlphaThreshold)
                        continue;

                    minX = std::min(minX, x);
                    minY = std::min(minY, y);
                    maxX = std::max(maxX, x);
                    maxY = std::max(maxY, y);

                    const double w = static_cast<double>(alpha) / 255.0;
                    sumX += (static_cast<double>(x) + 0.5) * w;
                    sumY += (static_cast<double>(y) + 0.5) * w;
                    sumA += w;
                    ++opaqueCount;
                }
            }

            if (opaqueCount > 0u && sumA > 0.0)
            {
                analysis.HasOpaquePixels = true;
                analysis.OpaquePixelCount = opaqueCount;
                analysis.BoundsMinX = layer.CanvasOffsetX + static_cast<float>(minX);
                analysis.BoundsMinY = layer.CanvasOffsetY + static_cast<float>(minY);
                analysis.BoundsMaxX = layer.CanvasOffsetX + static_cast<float>(maxX + 1u);
                analysis.BoundsMaxY = layer.CanvasOffsetY + static_cast<float>(maxY + 1u);
                analysis.Centroid = Mathematics::Vector2(
                    layer.CanvasOffsetX + static_cast<float>(sumX / sumA),
                    layer.CanvasOffsetY + static_cast<float>(sumY / sumA));

                globalSumX += static_cast<double>(analysis.Centroid.x) * sumA;
                globalSumY += static_cast<double>(analysis.Centroid.y) * sumA;
                globalWeight += sumA;

                if (analysis.Part == SemanticPartKind::Torso && !hasTorso)
                {
                    hasTorso = true;
                    torsoCentroid = analysis.Centroid;
                }
            }
        }

        if (!analysis.HasOpaquePixels)
        {
            analysis.BoundsMinX = layer.CanvasOffsetX;
            analysis.BoundsMinY = layer.CanvasOffsetY;
            analysis.BoundsMaxX = layer.CanvasOffsetX + static_cast<float>(layer.Width);
            analysis.BoundsMaxY = layer.CanvasOffsetY + static_cast<float>(layer.Height);
            analysis.Centroid = Mathematics::Vector2(
                0.5f * (analysis.BoundsMinX + analysis.BoundsMaxX),
                0.5f * (analysis.BoundsMinY + analysis.BoundsMaxY));
        }

        plan.Analyses.push_back(analysis);
    }

    const Mathematics::Vector2 anchor = hasTorso
        ? torsoCentroid
        : (globalWeight > 0.0
               ? Mathematics::Vector2(static_cast<float>(globalSumX / globalWeight),
                                      static_cast<float>(globalSumY / globalWeight))
               : Mathematics::Vector2(0.0f, 0.0f));

    // Step 2: Build deterministic sorted order of layer indices for bone creation.
    std::vector<std::uint32_t> boneOrder;
    boneOrder.reserve(layers.size());
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(layers.size()); ++i)
    {
        if (!params.IncludeUnknownLayers && plan.Analyses[i].Part == SemanticPartKind::Unknown)
            continue;
        boneOrder.push_back(i);
    }
    std::sort(boneOrder.begin(), boneOrder.end(), [&](std::uint32_t a, std::uint32_t b) {
        const LayerAnalysis& la = plan.Analyses[a];
        const LayerAnalysis& lb = plan.Analyses[b];
        const int pa = BoneSortPriority(la.Part);
        const int pb = BoneSortPriority(lb.Part);
        if (pa != pb)
            return pa < pb;
        if (la.Side != lb.Side)
            return static_cast<std::uint8_t>(la.Side) < static_cast<std::uint8_t>(lb.Side);
        if (layers[a].Name != layers[b].Name)
            return layers[a].Name < layers[b].Name;
        return a < b;
    });

    // Step 3: Emit Root bone and per-layer bones with anatomically informed pivot/tip vectors.
    RigBone root;
    root.Id = 0;
    root.Name = "root";
    root.ParentId = -1;
    root.Part = SemanticPartKind::Root;
    root.Side = BodySide::Center;
    root.Pivot = anchor;
    root.Tip = anchor + Mathematics::Vector2(0.0f, params.CanvasYUp ? 16.0f : -16.0f);
    root.Length = 16.0f;
    root.RestAngleRadians = std::atan2(root.Tip.y - root.Pivot.y, root.Tip.x - root.Pivot.x);
    plan.Bones.push_back(root);

    FlatMap<std::uint32_t, std::int32_t> partBoneLookup;
    FlatMap<std::uint32_t, std::int32_t> layerToBone;
    std::int32_t torsoBoneId = 0;

    for (std::uint32_t layerIdx : boneOrder)
    {
        const LayerAnalysis& a = plan.Analyses[layerIdx];
        const float cx = 0.5f * (a.BoundsMinX + a.BoundsMaxX);
        const float topY = params.CanvasYUp ? a.BoundsMaxY : a.BoundsMinY;
        const float bottomY = params.CanvasYUp ? a.BoundsMinY : a.BoundsMaxY;

        // Infer parent bone ID from anatomical hierarchy.
        std::int32_t parentId = torsoBoneId;
        const auto findBone = [&](SemanticPartKind p, BodySide s) -> std::int32_t {
            if (const std::int32_t* found = partBoneLookup.Find(PackPartSideKey(p, s)))
                return *found;
            return -1;
        };

        switch (a.Part)
        {
        case SemanticPartKind::Torso:
            parentId = 0;
            break;
        case SemanticPartKind::LowerArm:
        {
            const std::int32_t upper = findBone(SemanticPartKind::UpperArm, a.Side);
            parentId = (upper >= 0) ? upper : torsoBoneId;
            break;
        }
        case SemanticPartKind::Hand:
        {
            std::int32_t parent = findBone(SemanticPartKind::LowerArm, a.Side);
            if (parent < 0)
                parent = findBone(SemanticPartKind::UpperArm, a.Side);
            parentId = (parent >= 0) ? parent : torsoBoneId;
            break;
        }
        case SemanticPartKind::LowerLeg:
        {
            const std::int32_t upper = findBone(SemanticPartKind::UpperLeg, a.Side);
            parentId = (upper >= 0) ? upper : torsoBoneId;
            break;
        }
        case SemanticPartKind::Foot:
        {
            std::int32_t parent = findBone(SemanticPartKind::LowerLeg, a.Side);
            if (parent < 0)
                parent = findBone(SemanticPartKind::UpperLeg, a.Side);
            parentId = (parent >= 0) ? parent : torsoBoneId;
            break;
        }
        default:
            parentId = torsoBoneId;
            break;
        }

        const Mathematics::Vector2 parentPivot = plan.Bones[static_cast<std::size_t>(parentId)].Pivot;
        Mathematics::Vector2 pivot = a.Centroid;
        Mathematics::Vector2 tip = a.Centroid;

        switch (a.Part)
        {
        case SemanticPartKind::Torso:
            pivot = Mathematics::Vector2(cx, bottomY);
            tip = Mathematics::Vector2(cx, topY);
            break;
        case SemanticPartKind::Head:
            pivot = Mathematics::Vector2(cx, bottomY);
            tip = Mathematics::Vector2(cx, topY);
            break;
        case SemanticPartKind::UpperLeg:
        case SemanticPartKind::LowerLeg:
            pivot = Mathematics::Vector2(cx, topY);
            tip = Mathematics::Vector2(cx, bottomY);
            break;
        case SemanticPartKind::Foot:
            pivot = Mathematics::Vector2(cx, topY);
            tip = Mathematics::Vector2(
                a.Side == BodySide::Left ? a.BoundsMinX : a.BoundsMaxX,
                0.5f * (topY + bottomY));
            break;
        case SemanticPartKind::UpperArm:
        case SemanticPartKind::LowerArm:
        case SemanticPartKind::Hand:
        case SemanticPartKind::Wing:
        case SemanticPartKind::Tail:
            pivot = ClosestPointOnBoxToPoint(a, parentPivot);
            tip = FarthestCornerFromPoint(a, pivot);
            break;
        default:
            pivot = a.Centroid;
            tip = a.Centroid + Mathematics::Vector2(0.0f, params.CanvasYUp ? 8.0f : -8.0f);
            break;
        }

        const Mathematics::Vector2 delta = tip - pivot;
        const float length = delta.Length();

        RigBone bone;
        bone.Id = static_cast<std::int32_t>(plan.Bones.size());
        bone.Name = layers[layerIdx].Name.empty()
            ? (std::string(SemanticPartLabel(a.Part)) + "_" + std::to_string(layerIdx))
            : layers[layerIdx].Name;
        bone.ParentId = parentId;
        bone.Part = a.Part;
        bone.Side = a.Side;
        bone.Pivot = pivot;
        bone.Tip = tip;
        bone.Length = length;
        bone.RestAngleRadians = (length > 1.0e-4f) ? std::atan2(delta.y, delta.x) : 0.0f;

        if (a.Part == SemanticPartKind::Torso && torsoBoneId == 0)
            torsoBoneId = bone.Id;

        const std::uint32_t partKey = PackPartSideKey(a.Part, a.Side);
        if (!partBoneLookup.Contains(partKey))
            partBoneLookup.InsertOrAssign(partKey, bone.Id);
        const std::uint32_t lKey = layerIdx;
        layerToBone.InsertOrAssign(lKey, bone.Id);
        plan.Bones.push_back(std::move(bone));
    }

    // Step 4: Deterministic back-to-front draw order and pure data layer bindings.
    plan.DrawOrder.reserve(layers.size());
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(layers.size()); ++i)
        plan.DrawOrder.push_back(i);

    std::sort(plan.DrawOrder.begin(), plan.DrawOrder.end(), [&](std::uint32_t a, std::uint32_t b) {
        const LayerAnalysis& la = plan.Analyses[a];
        const LayerAnalysis& lb = plan.Analyses[b];
        const int ba = DrawOrderBucket(la.Part, la.Side);
        const int bb = DrawOrderBucket(lb.Part, lb.Side);
        if (ba != bb)
            return ba < bb;
        if (layers[a].OriginalOrder != layers[b].OriginalOrder)
            return layers[a].OriginalOrder < layers[b].OriginalOrder;
        if (layers[a].Name != layers[b].Name)
            return layers[a].Name < layers[b].Name;
        return a < b;
    });

    plan.LayerBindings.reserve(plan.DrawOrder.size());
    for (std::uint32_t orderIdx = 0; orderIdx < static_cast<std::uint32_t>(plan.DrawOrder.size()); ++orderIdx)
    {
        const std::uint32_t layerIdx = plan.DrawOrder[orderIdx];
        const std::int32_t* foundBone = layerToBone.Find(layerIdx);
        const std::int32_t boneId = foundBone ? *foundBone : 0;

        LayerBinding binding;
        binding.LayerIndex = layerIdx;
        binding.LayerName = layers[layerIdx].Name;
        binding.BoneId = boneId;
        binding.LocalOffset = plan.Analyses[layerIdx].Centroid -
                              plan.Bones[static_cast<std::size_t>(boneId)].Pivot;
        binding.DrawOrderIndex = orderIdx;
        plan.LayerBindings.push_back(std::move(binding));
    }

    return plan;
}

} // namespace GameEngine::AssetBakers
