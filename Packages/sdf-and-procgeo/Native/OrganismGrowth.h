#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SdfAndProcgeoTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{

enum class OrganismArchetype : std::uint8_t
{
    Auto = 0,
    Biped = 1,
    Quadruped = 2,
    Hexapod = 3,
    Radial = 4
};

const char* OrganismArchetypeLabel(OrganismArchetype archetype);

enum class GrammarSymbol : std::uint8_t
{
    Root = 0,
    Body = 1,
    Spine = 2,
    Thorax = 3,
    Pelvis = 4,
    LimbChain = 5,
    LimbSegment = 6,
    Foot = 7,
    Head = 8,
    Crest = 9,
    Tail = 10
};

const char* GrammarSymbolLabel(GrammarSymbol symbol);

struct OrganismGrowthSettings
{
    std::uint32_t Seed = 2025u;
    OrganismArchetype Archetype = OrganismArchetype::Auto;
    std::uint32_t MaxGrammarDepth = 4;
    std::uint32_t TubeSides = 8;
    float GlobalScale = 1.0f;
    float LimbFlexBias = 0.5f;

    void Sanitize();
    bool operator==(const OrganismGrowthSettings& other) const = default;
};

struct OrganismGenome
{
    std::uint32_t Seed = 2025u;
    std::uint32_t SpeciesCode = 0;
    OrganismArchetype ResolvedArchetype = OrganismArchetype::Quadruped;
    std::uint32_t SymmetryOrder = 2;
    std::uint32_t SpineSegments = 3;
    std::uint32_t LimbPairs = 2;
    std::uint32_t LimbSegmentCount = 2;
    std::uint32_t MaxGrammarDepth = 4;
    std::uint32_t TubeSides = 8;
    float SpineLength = 1.2f;
    float TorsoRadius = 0.28f;
    float LimbLength = 0.85f;
    float LimbRadius = 0.085f;
    float JointFlexDeg = 26.0f;
    float FootSpread = 0.45f;
    float HeadScale = 1.0f;
    float TailLength = 0.8f;
    float CrestBias = 0.5f;
    float GlobalScale = 1.0f;
};

struct GrammarNode
{
    GrammarSymbol Symbol = GrammarSymbol::Root;
    std::uint32_t ParentIndex = 0xFFFFFFFFu;
    std::uint32_t Depth = 0;
    std::uint32_t RuleId = 0;
    float RuleWeight = 1.0f;
    float ParamScale = 1.0f;
    int SideIndex = 0;
};

struct GrammarParseTree
{
    std::vector<GrammarNode> Nodes;
    std::uint32_t MaxObservedDepth = 0;
};

struct SkeletonJoint
{
    std::uint32_t ParentIndex = 0xFFFFFFFFu;
    GrammarSymbol Symbol = GrammarSymbol::Root;
    Mathematics::Vector3 Position = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Vector3 LocalOffset = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    float Radius = 0.1f;
};

struct OrganismDiagnostics
{
    Bounds3D Bounds;
    std::uint32_t GrammarNodeCount = 0;
    std::uint32_t MaxObservedGrammarDepth = 0;
    std::uint32_t JointCount = 0;
    std::uint32_t LimbCount = 0;
    std::uint32_t GroundContactVertices = 0;
    float MinGroundGap = 0.0f;
};

struct OrganismResult
{
    OrganismGenome Genome;
    GrammarParseTree ParseTree;
    std::vector<SkeletonJoint> Skeleton;
    TriangleMeshData Mesh;
    OrganismDiagnostics Diagnostics;
};

OrganismGenome ResolveOrganismGenome(const OrganismGrowthSettings& settings);
GrammarParseTree BuildOrganismGrammarTree(const OrganismGenome& genome);
std::vector<SkeletonJoint> BuildGroundedSkeleton(const OrganismGenome& genome,
                                                 const GrammarParseTree& tree);
TriangleMeshData SkinOrganismMesh(const OrganismGenome& genome,
                                  const std::vector<SkeletonJoint>& skeleton);
OrganismResult GenerateOrganism(const OrganismGrowthSettings& settings);

} // namespace GameEngine::SdfAndProcgeo
