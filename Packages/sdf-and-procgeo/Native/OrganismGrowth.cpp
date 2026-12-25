#include "OrganismGrowth.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

constexpr std::uint32_t kNoJoint = 0xFFFFFFFFu;

void ComputeRightHandedBasis(const Mathematics::Vector3& dir,
                             Mathematics::Vector3& outRight,
                             Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref = (std::abs(dir.y) < 0.92f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = SafeNormalize(Mathematics::Vector3::Cross(ref, dir), Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = SafeNormalize(Mathematics::Vector3::Cross(dir, outRight), Mathematics::Vector3(0.0f, 0.0f, 1.0f));
}

void AppendTaperedTube(TriangleMeshData& mesh,
                       const Mathematics::Vector3& start,
                       const Mathematics::Vector3& end,
                       float radiusStart,
                       float radiusEnd,
                       std::uint32_t sides,
                       std::uint32_t materialId)
{
    const Mathematics::Vector3 delta = end - start;
    const float len = delta.Length();
    if (len < 1.0e-5f || sides < 3u)
        return;

    const Mathematics::Vector3 dir = delta * (1.0f / len);
    Mathematics::Vector3 right;
    Mathematics::Vector3 up;
    ComputeRightHandedBasis(dir, right, up);

    const std::uint32_t stride = sides + 1u;
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());

    for (std::uint32_t ring = 0; ring < 2u; ++ring)
    {
        const Mathematics::Vector3 center = (ring == 0u) ? start : end;
        const float r = std::max((ring == 0u) ? radiusStart : radiusEnd, 0.005f);
        const float vCoord = (ring == 0u) ? 0.0f : len;
        for (std::uint32_t s = 0; s <= sides; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(sides);
            const float theta = u * kTwoPi;
            const Mathematics::Vector3 radial = right * std::cos(theta) + up * std::sin(theta);
            mesh.Vertices.push_back(center + radial * r);
            mesh.Normals.push_back(SafeNormalize(radial, Mathematics::Vector3(0.0f, 1.0f, 0.0f)));
            mesh.UVs.emplace_back(u, vCoord);
        }
    }

    for (std::uint32_t s = 0; s < sides; ++s)
    {
        const std::uint32_t a0 = base + s;
        const std::uint32_t a1 = base + s + 1u;
        const std::uint32_t b0 = base + stride + s;
        const std::uint32_t b1 = base + stride + s + 1u;
        // (a1 - a0) x (b0 - a0) = (+d/dtheta) x (+dir) = outward radial.
        mesh.Indices.insert(mesh.Indices.end(), {a0, a1, b1, a0, b1, b0});
        mesh.MaterialIds.push_back(materialId);
        mesh.MaterialIds.push_back(materialId);
    }
}

void AppendEllipsoid(TriangleMeshData& mesh,
                     const Mathematics::Vector3& center,
                     const Mathematics::Vector3& radii,
                     std::uint32_t slices,
                     std::uint32_t stacks,
                     std::uint32_t materialId)
{
    if (slices < 4u || stacks < 3u)
        return;

    const float rx = std::max(radii.x, 0.005f);
    const float ry = std::max(radii.y, 0.005f);
    const float rz = std::max(radii.z, 0.005f);
    const std::uint32_t stride = slices + 1u;
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());

    for (std::uint32_t i = 0; i <= stacks; ++i)
    {
        const float v = static_cast<float>(i) / static_cast<float>(stacks);
        const float phi = v * kPi;
        const float sinP = std::sin(phi);
        const float cosP = std::cos(phi);
        for (std::uint32_t j = 0; j <= slices; ++j)
        {
            const float u = static_cast<float>(j) / static_cast<float>(slices);
            const float theta = u * kTwoPi;
            const float cosT = std::cos(theta);
            const float sinT = std::sin(theta);

            const Mathematics::Vector3 unit(sinP * cosT, cosP, sinP * sinT);
            mesh.Vertices.emplace_back(
                center.x + unit.x * rx,
                center.y + unit.y * ry,
                center.z + unit.z * rz);
            const Mathematics::Vector3 n(unit.x / rx, unit.y / ry, unit.z / rz);
            mesh.Normals.push_back(SafeNormalize(n, Mathematics::Vector3(0.0f, 1.0f, 0.0f)));
            mesh.UVs.emplace_back(u, v);
        }
    }

    for (std::uint32_t i = 0; i < stacks; ++i)
    {
        for (std::uint32_t j = 0; j < slices; ++j)
        {
            const std::uint32_t v00 = base + i * stride + j;
            const std::uint32_t v01 = v00 + 1u;
            const std::uint32_t v10 = v00 + stride;
            const std::uint32_t v11 = v10 + 1u;
            // (dp/dtheta) x (dp/dphi) points strictly outward.
            if (i > 0u)
            {
                mesh.Indices.insert(mesh.Indices.end(), {v00, v01, v11});
                mesh.MaterialIds.push_back(materialId);
            }
            if (i + 1u < stacks)
            {
                mesh.Indices.insert(mesh.Indices.end(), {v00, v11, v10});
                mesh.MaterialIds.push_back(materialId);
            }
        }
    }
}

std::uint32_t AddGrammarNode(GrammarParseTree& tree,
                             GrammarSymbol symbol,
                             std::uint32_t parentIndex,
                             std::uint32_t depth,
                             std::uint32_t ruleId,
                             float ruleWeight,
                             float paramScale,
                             int sideIndex)
{
    GrammarNode node;
    node.Symbol = symbol;
    node.ParentIndex = parentIndex;
    node.Depth = depth;
    node.RuleId = ruleId;
    node.RuleWeight = ruleWeight;
    node.ParamScale = paramScale;
    node.SideIndex = sideIndex;
    const std::uint32_t idx = static_cast<std::uint32_t>(tree.Nodes.size());
    tree.Nodes.push_back(node);
    tree.MaxObservedDepth = std::max(tree.MaxObservedDepth, depth);
    return idx;
}

std::uint32_t WeightedRulePick(DeterministicRng& rng, const float* weights, std::uint32_t count, float& outWeight)
{
    float total = 0.0f;
    for (std::uint32_t i = 0; i < count; ++i)
        total += std::max(weights[i], 0.0f);
    if (total <= 1.0e-6f)
    {
        outWeight = 1.0f;
        return 0u;
    }
    const float roll = rng.NextFloat01() * total;
    float accum = 0.0f;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        accum += std::max(weights[i], 0.0f);
        if (roll <= accum)
        {
            outWeight = weights[i] / total;
            return i;
        }
    }
    outWeight = weights[count - 1u] / total;
    return count - 1u;
}

} // namespace

const char* OrganismArchetypeLabel(OrganismArchetype archetype)
{
    switch (archetype)
    {
    case OrganismArchetype::Auto: return "Auto (Seed)";
    case OrganismArchetype::Biped: return "Biped";
    case OrganismArchetype::Quadruped: return "Quadruped";
    case OrganismArchetype::Hexapod: return "Hexapod";
    case OrganismArchetype::Radial: return "Radial";
    }
    return "Auto (Seed)";
}

const char* GrammarSymbolLabel(GrammarSymbol symbol)
{
    switch (symbol)
    {
    case GrammarSymbol::Root: return "Root";
    case GrammarSymbol::Body: return "Body";
    case GrammarSymbol::Spine: return "Spine";
    case GrammarSymbol::Thorax: return "Thorax";
    case GrammarSymbol::Pelvis: return "Pelvis";
    case GrammarSymbol::LimbChain: return "LimbChain";
    case GrammarSymbol::LimbSegment: return "LimbSegment";
    case GrammarSymbol::Foot: return "Foot";
    case GrammarSymbol::Head: return "Head";
    case GrammarSymbol::Crest: return "Crest";
    case GrammarSymbol::Tail: return "Tail";
    }
    return "Root";
}

void OrganismGrowthSettings::Sanitize()
{
    MaxGrammarDepth = std::clamp(MaxGrammarDepth, 2u, 6u);
    TubeSides = std::clamp(TubeSides, 6u, 16u);
    GlobalScale = ClampFloat(GlobalScale, 0.25f, 4.0f);
    LimbFlexBias = ClampFloat(LimbFlexBias, 0.0f, 1.0f);
}

OrganismGenome ResolveOrganismGenome(const OrganismGrowthSettings& rawSettings)
{
    OrganismGrowthSettings settings = rawSettings;
    settings.Sanitize();

    DeterministicRng rng(static_cast<std::uint64_t>(settings.Seed) * 6364136223846793005ULL + 1442695040888963407ULL);

    OrganismGenome genome;
    genome.Seed = settings.Seed;
    genome.SpeciesCode = rng.NextUint32() & 0xFFFFFu;
    genome.MaxGrammarDepth = settings.MaxGrammarDepth;
    genome.TubeSides = settings.TubeSides;
    genome.GlobalScale = settings.GlobalScale;

    OrganismArchetype resolved = settings.Archetype;
    if (resolved == OrganismArchetype::Auto)
    {
        const int pick = rng.NextInt(1, 4);
        resolved = static_cast<OrganismArchetype>(pick);
    }
    genome.ResolvedArchetype = resolved;

    switch (resolved)
    {
    case OrganismArchetype::Biped:
        genome.SymmetryOrder = 2u;
        genome.SpineSegments = static_cast<std::uint32_t>(rng.NextInt(2, 3));
        genome.LimbPairs = 1u;
        genome.LimbSegmentCount = 2u;
        genome.SpineLength = rng.NextRange(0.75f, 1.15f);
        genome.TorsoRadius = rng.NextRange(0.24f, 0.34f);
        genome.LimbLength = rng.NextRange(0.85f, 1.25f);
        genome.LimbRadius = rng.NextRange(0.08f, 0.12f);
        genome.FootSpread = rng.NextRange(0.28f, 0.42f);
        genome.TailLength = rng.NextRange(0.25f, 0.65f);
        break;
    case OrganismArchetype::Quadruped:
        genome.SymmetryOrder = 2u;
        genome.SpineSegments = static_cast<std::uint32_t>(rng.NextInt(3, 5));
        genome.LimbPairs = 2u;
        genome.LimbSegmentCount = 2u;
        genome.SpineLength = rng.NextRange(1.1f, 1.7f);
        genome.TorsoRadius = rng.NextRange(0.24f, 0.36f);
        genome.LimbLength = rng.NextRange(0.72f, 1.08f);
        genome.LimbRadius = rng.NextRange(0.07f, 0.11f);
        genome.FootSpread = rng.NextRange(0.35f, 0.52f);
        genome.TailLength = rng.NextRange(0.55f, 1.15f);
        break;
    case OrganismArchetype::Hexapod:
        genome.SymmetryOrder = 2u;
        genome.SpineSegments = static_cast<std::uint32_t>(rng.NextInt(3, 4));
        genome.LimbPairs = 3u;
        genome.LimbSegmentCount = 2u;
        genome.SpineLength = rng.NextRange(1.25f, 1.85f);
        genome.TorsoRadius = rng.NextRange(0.20f, 0.30f);
        genome.LimbLength = rng.NextRange(0.75f, 1.05f);
        genome.LimbRadius = rng.NextRange(0.055f, 0.085f);
        genome.FootSpread = rng.NextRange(0.55f, 0.78f);
        genome.TailLength = rng.NextRange(0.35f, 0.7f);
        break;
    case OrganismArchetype::Radial:
    default:
        genome.SymmetryOrder = static_cast<std::uint32_t>(rng.NextInt(3, 5));
        genome.SpineSegments = 2u;
        genome.LimbPairs = genome.SymmetryOrder;
        genome.LimbSegmentCount = 2u;
        genome.SpineLength = rng.NextRange(0.55f, 0.85f);
        genome.TorsoRadius = rng.NextRange(0.28f, 0.42f);
        genome.LimbLength = rng.NextRange(0.65f, 1.0f);
        genome.LimbRadius = rng.NextRange(0.065f, 0.10f);
        genome.FootSpread = rng.NextRange(0.55f, 0.85f);
        genome.TailLength = 0.0f;
        break;
    }

    genome.JointFlexDeg = 14.0f + settings.LimbFlexBias * 32.0f + rng.NextRange(-4.0f, 6.0f);
    genome.HeadScale = rng.NextRange(0.75f, 1.28f);
    genome.CrestBias = rng.NextFloat01();
    return genome;
}

GrammarParseTree BuildOrganismGrammarTree(const OrganismGenome& genome)
{
    GrammarParseTree tree;
    DeterministicRng rng(static_cast<std::uint64_t>(genome.Seed) ^ 0xA5A5A5A5ULL);

    const std::uint32_t maxDepth = std::max(genome.MaxGrammarDepth, 2u);
    const std::uint32_t rootIdx = AddGrammarNode(tree, GrammarSymbol::Root, kNoJoint, 0u, 0u, 1.0f, 1.0f, 0);
    const std::uint32_t bodyIdx = AddGrammarNode(tree, GrammarSymbol::Body, rootIdx, 1u, 1u, 1.0f, 1.0f, 0);

    if (maxDepth <= 1u)
        return tree;

    const std::uint32_t pelvisIdx = AddGrammarNode(tree, GrammarSymbol::Pelvis, bodyIdx, 2u, 2u, 1.0f, 0.95f, 0);
    const std::uint32_t thoraxIdx = AddGrammarNode(tree, GrammarSymbol::Thorax, bodyIdx, 2u, 3u, 1.0f, 1.05f, 0);

    if (maxDepth >= 3u)
    {
        // Spine expansion weighted between rigid, arched, and elongated profiles.
        const float spineWeights[3] = {0.35f, 0.40f, 0.25f};
        float pickedWeight = 1.0f;
        const std::uint32_t spineRule = WeightedRulePick(rng, spineWeights, 3u, pickedWeight);
        const float spineScale = (spineRule == 2u) ? 1.15f : ((spineRule == 1u) ? 1.02f : 0.92f);
        AddGrammarNode(tree, GrammarSymbol::Spine, bodyIdx, 3u, 10u + spineRule, pickedWeight, spineScale, 0);

        // Head + optional weighted crest.
        const float headWeights[2] = {0.65f, 0.35f};
        const std::uint32_t headRule = WeightedRulePick(rng, headWeights, 2u, pickedWeight);
        const std::uint32_t headIdx = AddGrammarNode(
            tree, GrammarSymbol::Head, thoraxIdx, 3u, 20u + headRule, pickedWeight, genome.HeadScale, 0);
        if (maxDepth >= 4u && genome.CrestBias > 0.35f)
            AddGrammarNode(tree, GrammarSymbol::Crest, headIdx, 4u, 25u, genome.CrestBias, 0.55f + genome.CrestBias * 0.4f, 0);

        // Tail when present on non-radial archetypes.
        if (genome.TailLength > 0.1f)
            AddGrammarNode(tree, GrammarSymbol::Tail, pelvisIdx, 3u, 30u, 0.8f, genome.TailLength, 0);

        // Limb chains anchored to pelvis / thorax.
        if (genome.ResolvedArchetype == OrganismArchetype::Radial)
        {
            for (std::uint32_t spoke = 0; spoke < genome.SymmetryOrder; ++spoke)
            {
                const std::uint32_t limbIdx = AddGrammarNode(
                    tree, GrammarSymbol::LimbChain, pelvisIdx, 3u, 40u, 1.0f, 1.0f, static_cast<int>(spoke));
                if (maxDepth >= 4u)
                {
                    const std::uint32_t segIdx = AddGrammarNode(
                        tree, GrammarSymbol::LimbSegment, limbIdx, 4u, 41u, 1.0f, 0.55f, static_cast<int>(spoke));
                    if (maxDepth >= 5u)
                        AddGrammarNode(tree, GrammarSymbol::Foot, segIdx, 5u, 42u, 1.0f, 1.0f, static_cast<int>(spoke));
                }
            }
        }
        else
        {
            for (std::uint32_t pair = 0; pair < genome.LimbPairs; ++pair)
            {
                const std::uint32_t anchor = (pair == 0u) ? pelvisIdx : thoraxIdx;
                for (int side : {-1, 1})
                {
                    const float segWeight = 0.85f + 0.15f * static_cast<float>(pair == 0u);
                    const std::uint32_t limbIdx = AddGrammarNode(
                        tree, GrammarSymbol::LimbChain, anchor, 3u, 50u + pair, segWeight, 1.0f, side);
                    if (maxDepth >= 4u)
                    {
                        const std::uint32_t segIdx = AddGrammarNode(
                            tree, GrammarSymbol::LimbSegment, limbIdx, 4u, 55u, 1.0f, 0.52f, side);
                        if (maxDepth >= 5u)
                            AddGrammarNode(tree, GrammarSymbol::Foot, segIdx, 5u, 56u, 1.0f, 1.0f, side);
                    }
                }
            }
        }
    }

    return tree;
}

std::vector<SkeletonJoint> BuildGroundedSkeleton(const OrganismGenome& genome,
                                                 const GrammarParseTree& tree)
{
    std::vector<SkeletonJoint> joints;
    const float s = genome.GlobalScale;
    const float flexRad = genome.JointFlexDeg * kDegToRad;

    auto pushJoint = [&](std::uint32_t parent,
                         GrammarSymbol symbol,
                         const Mathematics::Vector3& pos,
                         float radius) -> std::uint32_t {
        SkeletonJoint j;
        j.ParentIndex = parent;
        j.Symbol = symbol;
        j.Position = pos;
        j.LocalOffset = (parent == kNoJoint) ? pos : (pos - joints[parent].Position);
        j.Rotation = Mathematics::Quaternion::Identity();
        j.Radius = std::max(radius, 0.015f * s);
        const std::uint32_t idx = static_cast<std::uint32_t>(joints.size());
        joints.push_back(j);
        return idx;
    };

    const bool upright = (genome.ResolvedArchetype == OrganismArchetype::Biped);
    const float spineLen = genome.SpineLength * s;
    const float torsoR = genome.TorsoRadius * s;
    const float limbLen = genome.LimbLength * s;
    const float limbR = genome.LimbRadius * s;
    const float spread = genome.FootSpread * s;

    // Initial elevated pelvis anchor before grounding pass.
    const Mathematics::Vector3 pelvisPos(0.0f, limbLen * 1.1f, upright ? 0.0f : (-spineLen * 0.45f));
    const std::uint32_t rootIdx = pushJoint(kNoJoint, GrammarSymbol::Pelvis, pelvisPos, torsoR * 0.92f);

    // Build spine chain up/forward to thorax.
    std::uint32_t prevSpine = rootIdx;
    const std::uint32_t spineSteps = std::max(genome.SpineSegments, 1u);
    std::uint32_t thoraxIdx = rootIdx;
    for (std::uint32_t i = 1; i <= spineSteps; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(spineSteps);
        Mathematics::Vector3 pos;
        if (upright)
            pos = pelvisPos + Mathematics::Vector3(0.0f, t * spineLen, t * 0.06f * spineLen);
        else if (genome.ResolvedArchetype == OrganismArchetype::Radial)
            pos = pelvisPos + Mathematics::Vector3(0.0f, t * spineLen * 0.65f, 0.0f);
        else
            pos = pelvisPos + Mathematics::Vector3(0.0f, std::sin(t * kPi) * torsoR * 0.35f, t * spineLen);

        const GrammarSymbol sym = (i == spineSteps) ? GrammarSymbol::Thorax : GrammarSymbol::Spine;
        const float r = torsoR * (0.86f + 0.2f * std::sin(t * kPi));
        prevSpine = pushJoint(prevSpine, sym, pos, r);
        if (i == spineSteps)
            thoraxIdx = prevSpine;
    }

    // Head + optional crest from grammar tree.
    bool hasCrest = false;
    bool hasTail = false;
    for (const GrammarNode& node : tree.Nodes)
    {
        if (node.Symbol == GrammarSymbol::Crest)
            hasCrest = true;
        if (node.Symbol == GrammarSymbol::Tail)
            hasTail = true;
    }

    const Mathematics::Vector3 thoraxPos = joints[thoraxIdx].Position;
    const float headRadius = torsoR * 0.62f * genome.HeadScale;
    const Mathematics::Vector3 headOffset = upright
        ? Mathematics::Vector3(0.0f, headRadius * 1.45f, headRadius * 0.25f)
        : (genome.ResolvedArchetype == OrganismArchetype::Radial
            ? Mathematics::Vector3(0.0f, headRadius * 1.25f, 0.0f)
            : Mathematics::Vector3(0.0f, headRadius * 0.72f, headRadius * 1.35f));
    const std::uint32_t headIdx = pushJoint(thoraxIdx, GrammarSymbol::Head, thoraxPos + headOffset, headRadius);

    if (hasCrest)
    {
        const Mathematics::Vector3 crestOffset = upright
            ? Mathematics::Vector3(0.0f, headRadius * 1.1f, -headRadius * 0.35f)
            : Mathematics::Vector3(0.0f, headRadius * 1.05f, -headRadius * 0.35f);
        pushJoint(headIdx, GrammarSymbol::Crest, joints[headIdx].Position + crestOffset, headRadius * 0.35f);
    }

    if (hasTail && genome.TailLength > 0.1f)
    {
        const float tailLen = genome.TailLength * s;
        const std::uint32_t tailMid = pushJoint(
            rootIdx,
            GrammarSymbol::Tail,
            pelvisPos + Mathematics::Vector3(0.0f, tailLen * 0.12f, -tailLen * 0.52f),
            torsoR * 0.42f);
        pushJoint(
            tailMid,
            GrammarSymbol::Tail,
            pelvisPos + Mathematics::Vector3(0.0f, tailLen * 0.28f, -tailLen),
            torsoR * 0.18f);
    }

    // Articulated limbs anchored along spine/pelvis.
    if (genome.ResolvedArchetype == OrganismArchetype::Radial)
    {
        for (std::uint32_t spoke = 0; spoke < genome.SymmetryOrder; ++spoke)
        {
            const float angle = (static_cast<float>(spoke) / static_cast<float>(genome.SymmetryOrder)) * kTwoPi;
            const Mathematics::Vector3 radial(std::cos(angle), 0.0f, std::sin(angle));
            const Mathematics::Vector3 hip = pelvisPos + radial * (torsoR * 0.75f);
            const Mathematics::Vector3 knee = hip + radial * (spread * 0.72f) +
                                              Mathematics::Vector3(0.0f, -limbLen * 0.35f + std::sin(flexRad) * 0.12f * s, 0.0f);
            const Mathematics::Vector3 foot = hip + radial * (spread * 1.12f) +
                                              Mathematics::Vector3(0.0f, -limbLen, 0.0f);
            const std::uint32_t hipIdx = pushJoint(rootIdx, GrammarSymbol::LimbChain, hip, limbR * 1.15f);
            const std::uint32_t kneeIdx = pushJoint(hipIdx, GrammarSymbol::LimbSegment, knee, limbR * 0.85f);
            pushJoint(kneeIdx, GrammarSymbol::Foot, foot, limbR * 0.95f);
        }
    }
    else
    {
        const std::uint32_t pairs = std::max(genome.LimbPairs, 1u);
        for (std::uint32_t p = 0; p < pairs; ++p)
        {
            const float anchorT = (pairs == 1u) ? 0.0f : (static_cast<float>(p) / static_cast<float>(pairs - 1u));
            const Mathematics::Vector3 anchorPos = LerpVec3(pelvisPos, thoraxPos, anchorT);
            const std::uint32_t anchorJoint = (p == 0u) ? rootIdx : thoraxIdx;
            const float foreSign = (p == 0u) ? -1.0f : 1.0f;

            for (int side : {-1, 1})
            {
                const float sideF = static_cast<float>(side);
                const Mathematics::Vector3 hip = anchorPos + Mathematics::Vector3(sideF * torsoR * 0.85f, -torsoR * 0.25f, 0.0f);
                const Mathematics::Vector3 knee = hip + Mathematics::Vector3(
                    sideF * spread * 0.38f,
                    -limbLen * 0.50f,
                    foreSign * std::sin(flexRad) * limbLen * 0.32f);
                const Mathematics::Vector3 foot = hip + Mathematics::Vector3(
                    sideF * spread * 0.55f,
                    -limbLen,
                    foreSign * 0.04f * limbLen);

                const std::uint32_t hipIdx = pushJoint(anchorJoint, GrammarSymbol::LimbChain, hip, limbR * 1.15f);
                const std::uint32_t kneeIdx = pushJoint(hipIdx, GrammarSymbol::LimbSegment, knee, limbR * 0.88f);
                pushJoint(kneeIdx, GrammarSymbol::Foot, foot, limbR * 0.96f);
            }
        }
    }

    // Grounding pass: shift entire skeleton vertically so the lowest contact sphere rests at y = 0.
    float minBottomY = std::numeric_limits<float>::max();
    for (const SkeletonJoint& j : joints)
        minBottomY = std::min(minBottomY, j.Position.y - j.Radius);

    if (std::isfinite(minBottomY))
    {
        for (SkeletonJoint& j : joints)
            j.Position.y -= minBottomY;
    }

    return joints;
}

TriangleMeshData SkinOrganismMesh(const OrganismGenome& genome,
                                  const std::vector<SkeletonJoint>& skeleton)
{
    TriangleMeshData mesh;
    if (skeleton.empty())
        return mesh;

    const std::uint32_t sides = std::clamp(genome.TubeSides, 6u, 16u);
    const std::uint32_t stacks = std::max(sides / 2u + 2u, 4u);

    for (std::size_t i = 0; i < skeleton.size(); ++i)
    {
        const SkeletonJoint& joint = skeleton[i];
        std::uint32_t matId = 0u;
        if (joint.Symbol == GrammarSymbol::Head || joint.Symbol == GrammarSymbol::Crest)
            matId = 1u;
        else if (joint.Symbol == GrammarSymbol::Foot)
            matId = 2u;

        // Skin bone tube from parent to this joint.
        if (joint.ParentIndex != kNoJoint && joint.ParentIndex < skeleton.size())
        {
            const SkeletonJoint& parent = skeleton[joint.ParentIndex];
            AppendTaperedTube(mesh, parent.Position, joint.Position,
                              parent.Radius * 0.85f, joint.Radius * 0.85f, sides, matId);
        }

        // Skin joint capsule/ellipsoid hull.
        Mathematics::Vector3 radii(joint.Radius, joint.Radius, joint.Radius);
        if (joint.Symbol == GrammarSymbol::Head)
            radii = Mathematics::Vector3(joint.Radius * 0.92f, joint.Radius * 0.85f, joint.Radius * 1.18f);
        else if (joint.Symbol == GrammarSymbol::Thorax || joint.Symbol == GrammarSymbol::Pelvis)
            radii = Mathematics::Vector3(joint.Radius * 1.05f, joint.Radius * 0.95f, joint.Radius * 1.12f);
        else if (joint.Symbol == GrammarSymbol::Foot)
            radii = Mathematics::Vector3(joint.Radius * 1.25f, joint.Radius * 0.65f, joint.Radius * 1.35f);

        AppendEllipsoid(mesh, joint.Position, radii, sides, stacks, matId);
    }

    // Enforce exact ground-plane contact at y = 0.
    const Bounds3D rawBounds = mesh.ComputeBounds();
    if (rawBounds.Valid)
        mesh.ShiftY(-rawBounds.Min.y);

    return mesh;
}

OrganismResult GenerateOrganism(const OrganismGrowthSettings& settings)
{
    OrganismResult result;
    result.Genome = ResolveOrganismGenome(settings);
    result.ParseTree = BuildOrganismGrammarTree(result.Genome);
    result.Skeleton = BuildGroundedSkeleton(result.Genome, result.ParseTree);
    result.Mesh = SkinOrganismMesh(result.Genome, result.Skeleton);

    result.Diagnostics.Bounds = result.Mesh.ComputeBounds();
    result.Diagnostics.GrammarNodeCount = static_cast<std::uint32_t>(result.ParseTree.Nodes.size());
    result.Diagnostics.MaxObservedGrammarDepth = result.ParseTree.MaxObservedDepth;
    result.Diagnostics.JointCount = static_cast<std::uint32_t>(result.Skeleton.size());

    std::uint32_t limbCount = 0;
    for (const GrammarNode& n : result.ParseTree.Nodes)
    {
        if (n.Symbol == GrammarSymbol::LimbChain)
            ++limbCount;
    }
    result.Diagnostics.LimbCount = limbCount;

    const float contactEps = 0.025f * result.Genome.GlobalScale;
    std::uint32_t contactVerts = 0;
    for (const Mathematics::Vector3& v : result.Mesh.Vertices)
    {
        if (v.y <= contactEps)
            ++contactVerts;
    }
    result.Diagnostics.GroundContactVertices = contactVerts;
    result.Diagnostics.MinGroundGap = result.Diagnostics.Bounds.Valid ? std::abs(result.Diagnostics.Bounds.Min.y) : 0.0f;
    return result;
}

} // namespace GameEngine::SdfAndProcgeo
