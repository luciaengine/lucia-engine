#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace GameEngine::Particles
{

inline constexpr uint32_t kVfxGraphSchemaVersion = 1u;
inline constexpr uint32_t kVfxGraphDefaultMaxParticles = 4096u;
inline constexpr uint32_t kVfxGraphMaxAllowedParticles = 1048576u;

/// Data or execution type carried by a VFX graph socket.
enum class VfxSocketType : uint8_t
{
    Float,
    Vec2,
    Vec3,
    Vec4,
    Color,
    Flow
};

/// Direction of a socket relative to its owning node.
enum class VfxSocketDirection : uint8_t
{
    Input,
    Output
};

/// Supported node types in a GPU VFX particle graph.
enum class VfxNodeType : uint8_t
{
    SpawnRate,
    SpawnBurst,
    InitPositionSphere,
    InitPositionBox,
    InitVelocity,
    InitLifetime,
    ForceGravity,
    ForceCurlNoise,
    ForceDrag,
    ColorOverLife,
    SizeOverLife,
    BillboardOutput,
    RibbonOutput,
    MeshOutput,
    SpawnPeriodic,
    SpawnOnDistance,
    InitPositionCone,
    InitPositionRing,
    InitVelocityCone,
    InitSize,
    InitColor,
    InitRotation,
    ForceVortex,
    ForcePointAttractor,
    ForceWind,
    ForceTurbulence,
    AlphaOverLife,
    VelocityOverLife,
    RotationOverLife,
    SubUvAnimation,
    CollisionPlane
};

/// Typed literal value stored on node parameters and unconnected input defaults.
using VfxValue = std::variant<float, Mathematics::Vector2, Mathematics::Vector3, Mathematics::Vector4, ColorLinear>;

/// Definition of a single input or output socket on a VFX node.
struct VfxSocketDesc
{
    std::string Name;
    VfxSocketType Type = VfxSocketType::Float;
    VfxSocketDirection Direction = VfxSocketDirection::Input;
    VfxValue DefaultValue = 0.0f;

    bool operator==(const VfxSocketDesc& other) const = default;
};

/// Authored node in a GPU VFX particle graph.
struct VfxNode
{
    uint32_t Id = 0u;
    VfxNodeType Type = VfxNodeType::SpawnRate;
    std::string Label;
    Mathematics::Vector2 Position{};
    std::vector<VfxSocketDesc> Inputs;
    std::vector<VfxSocketDesc> Outputs;
    FlatMap<std::string, VfxValue> Parameters;
};

/// Directed connection from one node's output socket to another node's input socket.
struct VfxLink
{
    uint32_t Id = 0u;
    uint32_t SourceNodeId = 0u;
    std::string SourceSocket;
    uint32_t TargetNodeId = 0u;
    std::string TargetSocket;

    bool operator==(const VfxLink& other) const = default;
};

/// Structured diagnostic emitted by graph validation or compilation.
struct VfxDiagnostic
{
    enum class Severity : uint8_t
    {
        Info,
        Warning,
        Error
    };

    Severity Level = Severity::Error;
    uint32_t NodeId = 0u;
    std::string Code;
    std::string Message;
};

/// Returns the canonical serialized name of `type`.
std::string_view VfxSocketTypeToString(VfxSocketType type) noexcept;
/// Parses a canonical socket type name into `outType`. Returns false if unrecognized.
bool TryParseVfxSocketType(std::string_view text, VfxSocketType& outType) noexcept;
/// Returns true when a source socket of `source` can connect to an input socket of `target`.
bool AreVfxSocketTypesCompatible(VfxSocketType source, VfxSocketType target) noexcept;

/// Returns the canonical serialized name of `type`.
std::string_view VfxNodeTypeToString(VfxNodeType type) noexcept;
/// Parses a canonical node type name into `outType`. Returns false if unrecognized.
bool TryParseVfxNodeType(std::string_view text, VfxNodeType& outType) noexcept;
/// Returns the user-facing display label for `type`.
std::string_view VfxNodeDisplayName(VfxNodeType type) noexcept;
/// Returns the palette category for `type`.
std::string_view VfxNodeCategory(VfxNodeType type) noexcept;
/// Returns true for terminal output nodes (billboard, ribbon, or mesh).
bool IsVfxOutputNode(VfxNodeType type) noexcept;

/// Creates a node template populated with default sockets and parameters for `type`.
VfxNode MakeVfxNodeTemplate(VfxNodeType type);

/// Directed acyclic node graph describing GPU particle spawning, initialization, forces,
/// lifetime curves, and output modes.
/// Thread affinity: single-threaded authoring value type.
class VfxGraph
{
  public:
    VfxGraph() = default;

    uint32_t Version() const noexcept { return m_Version; }
    const std::string& Name() const noexcept { return m_Name; }
    void SetName(std::string name) { m_Name = std::move(name); }

    uint32_t MaxParticles() const noexcept { return m_MaxParticles; }
    void SetMaxParticles(uint32_t maxParticles);

    /// Appends a new node with default sockets and parameters for `type` and returns its id.
    uint32_t AddNode(VfxNodeType type,
                     const Mathematics::Vector2& position = {},
                     std::string label = {});

    /// Appends a node with an explicit id (used when loading or mirroring external models).
    /// Returns false if `node.Id` is 0 or already in use.
    bool AddNodeWithId(VfxNode node, std::string* outError = nullptr);

    /// Removes the node with `nodeId` and every link attached to it.
    bool RemoveNode(uint32_t nodeId);

    VfxNode* FindNode(uint32_t nodeId);
    const VfxNode* FindNode(uint32_t nodeId) const;
    const std::vector<VfxNode>& Nodes() const noexcept { return m_Nodes; }

    /// Updates a parameter on `nodeId`, rejecting non-finite numbers and unknown nodes.
    bool SetNodeParameter(uint32_t nodeId, std::string_view name, VfxValue value, std::string* outError = nullptr);

    /// Validates socket existence, directions, types, uniqueness, and acyclicity before adding a link.
    bool AddLink(uint32_t sourceNodeId,
                 std::string_view sourceSocket,
                 uint32_t targetNodeId,
                 std::string_view targetSocket,
                 uint32_t* outLinkId = nullptr,
                 std::string* outError = nullptr);

    bool RemoveLink(uint32_t linkId);
    const std::vector<VfxLink>& Links() const noexcept { return m_Links; }

    /// Returns true if connecting `sourceNodeId` -> `targetNodeId` would introduce a cycle.
    bool WouldCreateCycle(uint32_t sourceNodeId, uint32_t targetNodeId) const;

    /// Validates schema version, ids, sockets, parameter finiteness, and acyclicity.
    /// Returns true when no Error diagnostics are emitted.
    bool Validate(std::vector<VfxDiagnostic>& outDiagnostics) const;

    /// Serializes the graph to canonical, deterministic JSON (nodes and links sorted by id).
    std::string ToJson() const;

    /// Deserializes and validates JSON without throwing. Mutates `outGraph` only on success.
    static bool FromJson(std::string_view jsonText, VfxGraph& outGraph, std::string* outError = nullptr);

  private:
    const VfxSocketDesc* FindSocket(const VfxNode& node,
                                    std::string_view socketName,
                                    VfxSocketDirection direction) const;

    uint32_t m_Version = kVfxGraphSchemaVersion;
    std::string m_Name = "Untitled VFX Graph";
    uint32_t m_MaxParticles = kVfxGraphDefaultMaxParticles;
    uint32_t m_NextNodeId = 1u;
    uint32_t m_NextLinkId = 1u;
    std::vector<VfxNode> m_Nodes;
    std::vector<VfxLink> m_Links;
};

/// Builds a starter effect graph wired from spawn through forces and curves to billboard output.
VfxGraph MakeDefaultVfxGraph();

} // namespace GameEngine::Particles
