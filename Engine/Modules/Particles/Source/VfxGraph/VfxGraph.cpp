#include "Particles/VfxGraph/VfxGraph.h"

#include "Serialization/JsonMath.h"
#include "Serialization/JsonRead.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <queue>
#include <utility>

#include <nlohmann/json.hpp>

namespace GameEngine::Particles
{
namespace
{

using Json = nlohmann::json;

struct SocketTypeEntry
{
    VfxSocketType Type;
    std::string_view Name;
};

constexpr std::array<SocketTypeEntry, 6> kSocketTypes = {{
    {VfxSocketType::Float, "float"},
    {VfxSocketType::Vec2, "vec2"},
    {VfxSocketType::Vec3, "vec3"},
    {VfxSocketType::Vec4, "vec4"},
    {VfxSocketType::Color, "color"},
    {VfxSocketType::Flow, "flow"},
}};

struct NodeTypeEntry
{
    VfxNodeType Type;
    std::string_view Name;
    std::string_view DisplayName;
    std::string_view Category;
    bool IsOutput;
};

constexpr std::array<NodeTypeEntry, 31> kNodeTypes = {{
    {VfxNodeType::SpawnRate, "SpawnRate", "Spawn Rate", "Spawn", false},
    {VfxNodeType::SpawnBurst, "SpawnBurst", "Spawn Burst", "Spawn", false},
    {VfxNodeType::SpawnPeriodic, "SpawnPeriodic", "Spawn Periodic", "Spawn", false},
    {VfxNodeType::SpawnOnDistance, "SpawnOnDistance", "Spawn On Distance", "Spawn", false},
    {VfxNodeType::InitPositionSphere, "InitPositionSphere", "Init Position Sphere", "Initialize", false},
    {VfxNodeType::InitPositionBox, "InitPositionBox", "Init Position Box", "Initialize", false},
    {VfxNodeType::InitPositionCone, "InitPositionCone", "Init Position Cone", "Initialize", false},
    {VfxNodeType::InitPositionRing, "InitPositionRing", "Init Position Ring", "Initialize", false},
    {VfxNodeType::InitVelocity, "InitVelocity", "Init Velocity", "Initialize", false},
    {VfxNodeType::InitVelocityCone, "InitVelocityCone", "Init Velocity Cone", "Initialize", false},
    {VfxNodeType::InitLifetime, "InitLifetime", "Init Lifetime", "Initialize", false},
    {VfxNodeType::InitSize, "InitSize", "Init Size", "Initialize", false},
    {VfxNodeType::InitColor, "InitColor", "Init Color", "Initialize", false},
    {VfxNodeType::InitRotation, "InitRotation", "Init Rotation", "Initialize", false},
    {VfxNodeType::ForceGravity, "ForceGravity", "Force Gravity", "Force", false},
    {VfxNodeType::ForceCurlNoise, "ForceCurlNoise", "Force Curl Noise", "Force", false},
    {VfxNodeType::ForceDrag, "ForceDrag", "Force Drag", "Force", false},
    {VfxNodeType::ForceVortex, "ForceVortex", "Force Vortex", "Force", false},
    {VfxNodeType::ForcePointAttractor, "ForcePointAttractor", "Force Point Attractor", "Force", false},
    {VfxNodeType::ForceWind, "ForceWind", "Force Wind", "Force", false},
    {VfxNodeType::ForceTurbulence, "ForceTurbulence", "Force Turbulence", "Force", false},
    {VfxNodeType::ColorOverLife, "ColorOverLife", "Color Over Life", "Over Life", false},
    {VfxNodeType::SizeOverLife, "SizeOverLife", "Size Over Life", "Over Life", false},
    {VfxNodeType::AlphaOverLife, "AlphaOverLife", "Alpha Over Life", "Over Life", false},
    {VfxNodeType::VelocityOverLife, "VelocityOverLife", "Velocity Over Life", "Over Life", false},
    {VfxNodeType::RotationOverLife, "RotationOverLife", "Rotation Over Life", "Over Life", false},
    {VfxNodeType::SubUvAnimation, "SubUvAnimation", "Sub-UV Animation", "Over Life", false},
    {VfxNodeType::CollisionPlane, "CollisionPlane", "Collision Plane", "Collision", false},
    {VfxNodeType::BillboardOutput, "BillboardOutput", "Billboard Output", "Output", true},
    {VfxNodeType::RibbonOutput, "RibbonOutput", "Ribbon Output", "Output", true},
    {VfxNodeType::MeshOutput, "MeshOutput", "Mesh Output", "Output", true},
}};

const NodeTypeEntry* FindNodeTypeEntry(VfxNodeType type) noexcept
{
    for (const NodeTypeEntry& entry : kNodeTypes)
    {
        if (entry.Type == type)
            return &entry;
    }
    return nullptr;
}

bool IsFiniteValue(const VfxValue& value) noexcept
{
    if (const auto* scalar = std::get_if<float>(&value))
        return std::isfinite(*scalar);
    if (const auto* vec2 = std::get_if<Mathematics::Vector2>(&value))
        return std::isfinite(vec2->x) && std::isfinite(vec2->y);
    if (const auto* vec3 = std::get_if<Mathematics::Vector3>(&value))
        return std::isfinite(vec3->x) && std::isfinite(vec3->y) && std::isfinite(vec3->z);
    if (const auto* vec4 = std::get_if<Mathematics::Vector4>(&value))
        return std::isfinite(vec4->x) && std::isfinite(vec4->y) && std::isfinite(vec4->z) && std::isfinite(vec4->w);
    if (const auto* color = std::get_if<ColorLinear>(&value))
        return std::isfinite(color->r) && std::isfinite(color->g) && std::isfinite(color->b) && std::isfinite(color->a);
    return false;
}

void AddInput(VfxNode& node, const char* name, VfxSocketType type, VfxValue defaultValue = 0.0f)
{
    node.Inputs.push_back(VfxSocketDesc{
        .Name = name,
        .Type = type,
        .Direction = VfxSocketDirection::Input,
        .DefaultValue = std::move(defaultValue),
    });
}

void AddOutput(VfxNode& node, const char* name, VfxSocketType type)
{
    node.Outputs.push_back(VfxSocketDesc{
        .Name = name,
        .Type = type,
        .Direction = VfxSocketDirection::Output,
        .DefaultValue = 0.0f,
    });
}

void AddParam(VfxNode& node, const char* name, VfxValue value)
{
    node.Parameters.InsertOrAssign(std::string(name), std::move(value));
}

void WriteDiagnostic(std::vector<VfxDiagnostic>& outDiagnostics,
                     VfxDiagnostic::Severity severity,
                     uint32_t nodeId,
                     std::string_view code,
                     std::string message)
{
    outDiagnostics.push_back(VfxDiagnostic{
        .Level = severity,
        .NodeId = nodeId,
        .Code = std::string(code),
        .Message = std::move(message),
    });
}

Json ValueToJson(const VfxValue& value)
{
    Json out = Json::object();
    if (const auto* scalar = std::get_if<float>(&value))
    {
        out["type"] = "float";
        out["value"] = *scalar;
    }
    else if (const auto* vec2 = std::get_if<Mathematics::Vector2>(&value))
    {
        out["type"] = "vec2";
        out["value"] = Serialization::ToJson(*vec2);
    }
    else if (const auto* vec3 = std::get_if<Mathematics::Vector3>(&value))
    {
        out["type"] = "vec3";
        out["value"] = Serialization::ToJson(*vec3);
    }
    else if (const auto* vec4 = std::get_if<Mathematics::Vector4>(&value))
    {
        out["type"] = "vec4";
        out["value"] = Serialization::ToJson(*vec4);
    }
    else if (const auto* color = std::get_if<ColorLinear>(&value))
    {
        out["type"] = "color";
        out["value"] = Json::array({color->r, color->g, color->b, color->a});
    }
    return out;
}

bool TryReadFloatArray(const Json& array, size_t expectedCount, std::vector<float>& outValues, std::string& outError,
                       std::string_view fieldName)
{
    if (!array.is_array() || array.size() != expectedCount)
    {
        outError = std::format("'{}' must be an array of {} numbers.", fieldName, expectedCount);
        return false;
    }
    outValues.clear();
    outValues.reserve(expectedCount);
    for (size_t index = 0u; index < expectedCount; ++index)
    {
        if (!array[index].is_number())
        {
            outError = std::format("'{}[{}]' must be a number.", fieldName, index);
            return false;
        }
        const float component = array[index].get<float>();
        if (!std::isfinite(component))
        {
            outError = std::format("'{}[{}]' must be finite.", fieldName, index);
            return false;
        }
        outValues.push_back(component);
    }
    return true;
}

bool TryReadValue(const Json& jsonValue, std::string_view fieldName, VfxValue& outValue, std::string& outError)
{
    if (!jsonValue.is_object())
    {
        outError = std::format("'{}' must be a typed value object.", fieldName);
        return false;
    }
    const auto typeIt = jsonValue.find("type");
    const auto valueIt = jsonValue.find("value");
    if (typeIt == jsonValue.end() || !typeIt->is_string() || valueIt == jsonValue.end())
    {
        outError = std::format("'{}' must define string 'type' and 'value'.", fieldName);
        return false;
    }
    const std::string& typeName = typeIt->get_ref<const std::string&>();
    if (typeName == "float")
    {
        if (!valueIt->is_number())
        {
            outError = std::format("'{}' float value must be a number.", fieldName);
            return false;
        }
        const float scalar = valueIt->get<float>();
        if (!std::isfinite(scalar))
        {
            outError = std::format("'{}' float value must be finite.", fieldName);
            return false;
        }
        outValue = scalar;
        return true;
    }

    std::vector<float> components;
    if (typeName == "vec2")
    {
        if (!TryReadFloatArray(*valueIt, 2u, components, outError, fieldName))
            return false;
        outValue = Mathematics::Vector2(components[0], components[1]);
        return true;
    }
    if (typeName == "vec3")
    {
        if (!TryReadFloatArray(*valueIt, 3u, components, outError, fieldName))
            return false;
        outValue = Mathematics::Vector3(components[0], components[1], components[2]);
        return true;
    }
    if (typeName == "vec4")
    {
        if (!TryReadFloatArray(*valueIt, 4u, components, outError, fieldName))
            return false;
        outValue = Mathematics::Vector4(components[0], components[1], components[2], components[3]);
        return true;
    }
    if (typeName == "color")
    {
        if (!TryReadFloatArray(*valueIt, 4u, components, outError, fieldName))
            return false;
        outValue = ColorLinear(components[0], components[1], components[2], components[3]);
        return true;
    }

    outError = std::format("'{}' has unknown value type '{}'.", fieldName, typeName);
    return false;
}

bool TryReadPositiveUInt32(const Json& object, std::string_view key, uint32_t& outValue, std::string& outError)
{
    const auto field = object.find(key);
    if (field == object.end() || !field->is_number_integer())
    {
        outError = std::format("Field '{}' must be an integer.", key);
        return false;
    }
    if (!field->is_number_unsigned() && field->get<int64_t>() < 0)
    {
        outError = std::format("Field '{}' must be non-negative.", key);
        return false;
    }
    const uint64_t raw = field->get<uint64_t>();
    if (raw == 0u || raw > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
    {
        outError = std::format("Field '{}' is out of range for a positive 32-bit integer.", key);
        return false;
    }
    outValue = static_cast<uint32_t>(raw);
    return true;
}

bool HasCycleKahn(const std::vector<VfxNode>& nodes, const std::vector<VfxLink>& links)
{
    FlatMap<uint32_t, size_t> inDegree;
    FlatMap<uint32_t, std::vector<uint32_t>> adjacency;
    for (const VfxNode& node : nodes)
    {
        inDegree.InsertOrAssign(node.Id, 0u);
        adjacency.InsertOrAssign(node.Id, {});
    }

    for (const VfxLink& link : links)
    {
        size_t* targetDegree = inDegree.Find(link.TargetNodeId);
        std::vector<uint32_t>* sourceEdges = adjacency.Find(link.SourceNodeId);
        if (targetDegree == nullptr || sourceEdges == nullptr)
            continue;
        sourceEdges->push_back(link.TargetNodeId);
        ++(*targetDegree);
    }

    std::queue<uint32_t> ready;
    for (const auto& [nodeId, degree] : inDegree)
    {
        if (degree == 0u)
            ready.push(nodeId);
    }

    size_t visitedCount = 0u;
    while (!ready.empty())
    {
        const uint32_t current = ready.front();
        ready.pop();
        ++visitedCount;
        if (const std::vector<uint32_t>* outgoing = adjacency.Find(current))
        {
            for (const uint32_t neighbor : *outgoing)
            {
                if (size_t* neighborDegree = inDegree.Find(neighbor))
                {
                    if (*neighborDegree > 0u && --(*neighborDegree) == 0u)
                        ready.push(neighbor);
                }
            }
        }
    }
    return visitedCount != nodes.size();
}

} // namespace

std::string_view VfxSocketTypeToString(VfxSocketType type) noexcept
{
    for (const SocketTypeEntry& entry : kSocketTypes)
    {
        if (entry.Type == type)
            return entry.Name;
    }
    return "float";
}

bool TryParseVfxSocketType(std::string_view text, VfxSocketType& outType) noexcept
{
    for (const SocketTypeEntry& entry : kSocketTypes)
    {
        if (EqualsIgnoreCase(text, entry.Name))
        {
            outType = entry.Type;
            return true;
        }
    }
    return false;
}

bool AreVfxSocketTypesCompatible(VfxSocketType source, VfxSocketType target) noexcept
{
    return source == target;
}

std::string_view VfxNodeTypeToString(VfxNodeType type) noexcept
{
    if (const NodeTypeEntry* entry = FindNodeTypeEntry(type))
        return entry->Name;
    return "SpawnRate";
}

bool TryParseVfxNodeType(std::string_view text, VfxNodeType& outType) noexcept
{
    for (const NodeTypeEntry& entry : kNodeTypes)
    {
        if (entry.Name == text)
        {
            outType = entry.Type;
            return true;
        }
    }
    return false;
}

std::string_view VfxNodeDisplayName(VfxNodeType type) noexcept
{
    if (const NodeTypeEntry* entry = FindNodeTypeEntry(type))
        return entry->DisplayName;
    return "Unknown";
}

std::string_view VfxNodeCategory(VfxNodeType type) noexcept
{
    if (const NodeTypeEntry* entry = FindNodeTypeEntry(type))
        return entry->Category;
    return "Utility";
}

bool IsVfxOutputNode(VfxNodeType type) noexcept
{
    if (const NodeTypeEntry* entry = FindNodeTypeEntry(type))
        return entry->IsOutput;
    return false;
}

VfxNode MakeVfxNodeTemplate(VfxNodeType type)
{
    VfxNode node{};
    node.Type = type;
    node.Label = std::string(VfxNodeDisplayName(type));

    switch (type)
    {
    case VfxNodeType::SpawnRate:
        AddInput(node, "rate", VfxSocketType::Float, 100.0f);
        AddOutput(node, "spawn", VfxSocketType::Flow);
        AddParam(node, "rate", 100.0f);
        break;

    case VfxNodeType::SpawnBurst:
        AddInput(node, "count", VfxSocketType::Float, 32.0f);
        AddInput(node, "delay", VfxSocketType::Float, 0.0f);
        AddOutput(node, "spawn", VfxSocketType::Flow);
        AddParam(node, "count", 32.0f);
        AddParam(node, "delay", 0.0f);
        break;

    case VfxNodeType::InitPositionSphere:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "center", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "radius", VfxSocketType::Float, 1.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "position", VfxSocketType::Vec3);
        AddParam(node, "center", Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddParam(node, "radius", 1.0f);
        AddParam(node, "surfaceOnly", 0.0f);
        break;

    case VfxNodeType::InitPositionBox:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "center", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "extents", VfxSocketType::Vec3, Mathematics::Vector3(1.0f, 1.0f, 1.0f));
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "position", VfxSocketType::Vec3);
        AddParam(node, "center", Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddParam(node, "extents", Mathematics::Vector3(1.0f, 1.0f, 1.0f));
        break;

    case VfxNodeType::InitVelocity:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "direction", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddInput(node, "speed", VfxSocketType::Float, 4.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "velocity", VfxSocketType::Vec3);
        AddParam(node, "direction", Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddParam(node, "speed", 4.0f);
        AddParam(node, "spread", 0.25f);
        break;

    case VfxNodeType::InitLifetime:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "minLife", VfxSocketType::Float, 1.0f);
        AddInput(node, "maxLife", VfxSocketType::Float, 2.5f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "lifetime", VfxSocketType::Float);
        AddParam(node, "minLife", 1.0f);
        AddParam(node, "maxLife", 2.5f);
        break;

    case VfxNodeType::ForceGravity:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "acceleration", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, -9.81f, 0.0f));
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "force", VfxSocketType::Vec3);
        AddParam(node, "acceleration", Mathematics::Vector3(0.0f, -9.81f, 0.0f));
        break;

    case VfxNodeType::ForceCurlNoise:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "strength", VfxSocketType::Float, 2.0f);
        AddInput(node, "frequency", VfxSocketType::Float, 0.75f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "force", VfxSocketType::Vec3);
        AddParam(node, "strength", 2.0f);
        AddParam(node, "frequency", 0.75f);
        AddParam(node, "scrollSpeed", 0.5f);
        break;

    case VfxNodeType::ForceDrag:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "coefficient", VfxSocketType::Float, 0.4f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "damping", VfxSocketType::Float);
        AddParam(node, "coefficient", 0.4f);
        break;

    case VfxNodeType::ColorOverLife:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "startColor", VfxSocketType::Color, ColorLinear(1.0f, 0.6f, 0.2f, 1.0f));
        AddInput(node, "endColor", VfxSocketType::Color, ColorLinear(0.8f, 0.1f, 0.05f, 0.0f));
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "color", VfxSocketType::Color);
        AddParam(node, "startColor", ColorLinear(1.0f, 0.6f, 0.2f, 1.0f));
        AddParam(node, "endColor", ColorLinear(0.8f, 0.1f, 0.05f, 0.0f));
        break;

    case VfxNodeType::SizeOverLife:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "startSize", VfxSocketType::Float, 0.35f);
        AddInput(node, "endSize", VfxSocketType::Float, 0.05f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "size", VfxSocketType::Float);
        AddParam(node, "startSize", 0.35f);
        AddParam(node, "endSize", 0.05f);
        break;

    case VfxNodeType::BillboardOutput:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "position", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "velocity", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "color", VfxSocketType::Color, ColorLinear(1.0f, 1.0f, 1.0f, 1.0f));
        AddInput(node, "size", VfxSocketType::Float, 0.25f);
        AddParam(node, "softFadeDistance", 0.25f);
        break;

    case VfxNodeType::RibbonOutput:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "position", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "color", VfxSocketType::Color, ColorLinear(1.0f, 1.0f, 1.0f, 1.0f));
        AddInput(node, "width", VfxSocketType::Float, 0.2f);
        AddParam(node, "uvScale", 1.0f);
        AddParam(node, "tailWidthFactor", 0.1f);
        break;

    case VfxNodeType::MeshOutput:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "position", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "velocity", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "color", VfxSocketType::Color, ColorLinear(1.0f, 1.0f, 1.0f, 1.0f));
        AddInput(node, "scale", VfxSocketType::Float, 1.0f);
        AddParam(node, "meshSlot", 0.0f);
        break;

    case VfxNodeType::SpawnPeriodic:
        AddInput(node, "count", VfxSocketType::Float, 16.0f);
        AddInput(node, "period", VfxSocketType::Float, 0.5f);
        AddOutput(node, "spawn", VfxSocketType::Flow);
        AddParam(node, "count", 16.0f);
        AddParam(node, "period", 0.5f);
        break;

    case VfxNodeType::SpawnOnDistance:
        AddInput(node, "distance", VfxSocketType::Float, 0.25f);
        AddInput(node, "minSpeed", VfxSocketType::Float, 0.1f);
        AddOutput(node, "spawn", VfxSocketType::Flow);
        AddParam(node, "distance", 0.25f);
        AddParam(node, "minSpeed", 0.1f);
        break;

    case VfxNodeType::InitPositionCone:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "origin", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "radius", VfxSocketType::Float, 0.5f);
        AddInput(node, "height", VfxSocketType::Float, 1.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "position", VfxSocketType::Vec3);
        AddParam(node, "origin", Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddParam(node, "radius", 0.5f);
        AddParam(node, "height", 1.0f);
        break;

    case VfxNodeType::InitPositionRing:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "center", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "radius", VfxSocketType::Float, 1.0f);
        AddInput(node, "thickness", VfxSocketType::Float, 0.1f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "position", VfxSocketType::Vec3);
        AddParam(node, "center", Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddParam(node, "radius", 1.0f);
        AddParam(node, "thickness", 0.1f);
        break;

    case VfxNodeType::InitVelocityCone:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "axis", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddInput(node, "angle", VfxSocketType::Float, 0.45f);
        AddInput(node, "speed", VfxSocketType::Float, 4.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "velocity", VfxSocketType::Vec3);
        AddParam(node, "axis", Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddParam(node, "angle", 0.45f);
        AddParam(node, "speed", 4.0f);
        break;

    case VfxNodeType::InitSize:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "minSize", VfxSocketType::Float, 0.15f);
        AddInput(node, "maxSize", VfxSocketType::Float, 0.35f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "size", VfxSocketType::Float);
        AddParam(node, "minSize", 0.15f);
        AddParam(node, "maxSize", 0.35f);
        break;

    case VfxNodeType::InitColor:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "color", VfxSocketType::Color, ColorLinear(1.0f, 0.85f, 0.4f, 1.0f));
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "color", VfxSocketType::Color);
        AddParam(node, "color", ColorLinear(1.0f, 0.85f, 0.4f, 1.0f));
        break;

    case VfxNodeType::InitRotation:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "minAngle", VfxSocketType::Float, 0.0f);
        AddInput(node, "maxAngle", VfxSocketType::Float, 6.2831853f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "rotation", VfxSocketType::Float);
        AddParam(node, "minAngle", 0.0f);
        AddParam(node, "maxAngle", 6.2831853f);
        break;

    case VfxNodeType::ForceVortex:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "axis", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddInput(node, "center", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "strength", VfxSocketType::Float, 3.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "force", VfxSocketType::Vec3);
        AddParam(node, "axis", Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddParam(node, "center", Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddParam(node, "strength", 3.0f);
        break;

    case VfxNodeType::ForcePointAttractor:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "target", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddInput(node, "strength", VfxSocketType::Float, 6.0f);
        AddInput(node, "radius", VfxSocketType::Float, 4.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "force", VfxSocketType::Vec3);
        AddParam(node, "target", Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddParam(node, "strength", 6.0f);
        AddParam(node, "radius", 4.0f);
        break;

    case VfxNodeType::ForceWind:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "direction", VfxSocketType::Vec3, Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        AddInput(node, "strength", VfxSocketType::Float, 2.0f);
        AddInput(node, "gustFrequency", VfxSocketType::Float, 1.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "force", VfxSocketType::Vec3);
        AddParam(node, "direction", Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        AddParam(node, "strength", 2.0f);
        AddParam(node, "gustFrequency", 1.0f);
        break;

    case VfxNodeType::ForceTurbulence:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "strength", VfxSocketType::Float, 1.5f);
        AddInput(node, "frequency", VfxSocketType::Float, 1.25f);
        AddInput(node, "octaves", VfxSocketType::Float, 2.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "force", VfxSocketType::Vec3);
        AddParam(node, "strength", 1.5f);
        AddParam(node, "frequency", 1.25f);
        AddParam(node, "octaves", 2.0f);
        break;

    case VfxNodeType::AlphaOverLife:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "startAlpha", VfxSocketType::Float, 1.0f);
        AddInput(node, "endAlpha", VfxSocketType::Float, 0.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "alpha", VfxSocketType::Float);
        AddParam(node, "startAlpha", 1.0f);
        AddParam(node, "endAlpha", 0.0f);
        break;

    case VfxNodeType::VelocityOverLife:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "startScale", VfxSocketType::Float, 1.0f);
        AddInput(node, "endScale", VfxSocketType::Float, 0.25f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "scale", VfxSocketType::Float);
        AddParam(node, "startScale", 1.0f);
        AddParam(node, "endScale", 0.25f);
        break;

    case VfxNodeType::RotationOverLife:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "angularSpeed", VfxSocketType::Float, 1.5f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "rotation", VfxSocketType::Float);
        AddParam(node, "angularSpeed", 1.5f);
        break;

    case VfxNodeType::SubUvAnimation:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "columns", VfxSocketType::Float, 4.0f);
        AddInput(node, "rows", VfxSocketType::Float, 4.0f);
        AddInput(node, "speed", VfxSocketType::Float, 1.0f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddOutput(node, "frame", VfxSocketType::Float);
        AddParam(node, "columns", 4.0f);
        AddParam(node, "rows", 4.0f);
        AddParam(node, "speed", 1.0f);
        break;

    case VfxNodeType::CollisionPlane:
        AddInput(node, "in", VfxSocketType::Flow);
        AddInput(node, "point", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddInput(node, "normal", VfxSocketType::Vec3, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddInput(node, "bounce", VfxSocketType::Float, 0.4f);
        AddInput(node, "friction", VfxSocketType::Float, 0.2f);
        AddOutput(node, "out", VfxSocketType::Flow);
        AddParam(node, "point", Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        AddParam(node, "normal", Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        AddParam(node, "bounce", 0.4f);
        AddParam(node, "friction", 0.2f);
        break;
    }

    return node;
}

void VfxGraph::SetMaxParticles(uint32_t maxParticles)
{
    m_MaxParticles = std::clamp(maxParticles, 1u, kVfxGraphMaxAllowedParticles);
}

uint32_t VfxGraph::AddNode(VfxNodeType type, const Mathematics::Vector2& position, std::string label)
{
    VfxNode node = MakeVfxNodeTemplate(type);
    node.Id = m_NextNodeId++;
    node.Position = position;
    if (!label.empty())
        node.Label = std::move(label);
    const uint32_t assignedId = node.Id;
    m_Nodes.push_back(std::move(node));
    return assignedId;
}

bool VfxGraph::AddNodeWithId(VfxNode node, std::string* outError)
{
    if (node.Id == 0u)
    {
        if (outError != nullptr)
            *outError = "Node id must be greater than zero.";
        return false;
    }
    if (FindNode(node.Id) != nullptr)
    {
        if (outError != nullptr)
            *outError = std::format("Duplicate node id {}.", node.Id);
        return false;
    }
    if (node.Id >= m_NextNodeId)
        m_NextNodeId = node.Id + 1u;
    m_Nodes.push_back(std::move(node));
    return true;
}

bool VfxGraph::RemoveNode(uint32_t nodeId)
{
    const auto erasedNodes = std::erase_if(m_Nodes, [nodeId](const VfxNode& node) {
        return node.Id == nodeId;
    });
    if (erasedNodes == 0u)
        return false;
    std::erase_if(m_Links, [nodeId](const VfxLink& link) {
        return link.SourceNodeId == nodeId || link.TargetNodeId == nodeId;
    });
    return true;
}

VfxNode* VfxGraph::FindNode(uint32_t nodeId)
{
    for (VfxNode& node : m_Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

const VfxNode* VfxGraph::FindNode(uint32_t nodeId) const
{
    for (const VfxNode& node : m_Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

bool VfxGraph::SetNodeParameter(uint32_t nodeId, std::string_view name, VfxValue value, std::string* outError)
{
    VfxNode* node = FindNode(nodeId);
    if (node == nullptr)
    {
        if (outError != nullptr)
            *outError = std::format("Node {} does not exist.", nodeId);
        return false;
    }
    if (name.empty())
    {
        if (outError != nullptr)
            *outError = "Parameter name cannot be empty.";
        return false;
    }
    if (!IsFiniteValue(value))
    {
        if (outError != nullptr)
            *outError = std::format("Parameter '{}' must contain finite numbers.", name);
        return false;
    }
    node->Parameters.InsertOrAssign(std::string(name), std::move(value));
    return true;
}

const VfxSocketDesc* VfxGraph::FindSocket(const VfxNode& node,
                                          std::string_view socketName,
                                          VfxSocketDirection direction) const
{
    const std::vector<VfxSocketDesc>& list =
        direction == VfxSocketDirection::Input ? node.Inputs : node.Outputs;
    for (const VfxSocketDesc& socket : list)
    {
        if (socket.Name == socketName)
            return &socket;
    }
    return nullptr;
}

bool VfxGraph::WouldCreateCycle(uint32_t sourceNodeId, uint32_t targetNodeId) const
{
    if (sourceNodeId == targetNodeId)
        return true;

    std::queue<uint32_t> pending;
    FlatSet<uint32_t> visited;
    pending.push(targetNodeId);
    visited.Insert(targetNodeId);

    while (!pending.empty())
    {
        const uint32_t current = pending.front();
        pending.pop();
        for (const VfxLink& link : m_Links)
        {
            if (link.SourceNodeId != current)
                continue;
            if (link.TargetNodeId == sourceNodeId)
                return true;
            if (visited.Insert(link.TargetNodeId))
                pending.push(link.TargetNodeId);
        }
    }
    return false;
}

bool VfxGraph::AddLink(uint32_t sourceNodeId,
                       std::string_view sourceSocket,
                       uint32_t targetNodeId,
                       std::string_view targetSocket,
                       uint32_t* outLinkId,
                       std::string* outError)
{
    const VfxNode* sourceNode = FindNode(sourceNodeId);
    if (sourceNode == nullptr)
    {
        if (outError != nullptr)
            *outError = std::format("Source node {} does not exist.", sourceNodeId);
        return false;
    }
    const VfxNode* targetNode = FindNode(targetNodeId);
    if (targetNode == nullptr)
    {
        if (outError != nullptr)
            *outError = std::format("Target node {} does not exist.", targetNodeId);
        return false;
    }

    const VfxSocketDesc* srcDesc = FindSocket(*sourceNode, sourceSocket, VfxSocketDirection::Output);
    if (srcDesc == nullptr)
    {
        if (outError != nullptr)
            *outError = std::format("Source node {} has no output socket '{}'.", sourceNodeId, sourceSocket);
        return false;
    }
    const VfxSocketDesc* dstDesc = FindSocket(*targetNode, targetSocket, VfxSocketDirection::Input);
    if (dstDesc == nullptr)
    {
        if (outError != nullptr)
            *outError = std::format("Target node {} has no input socket '{}'.", targetNodeId, targetSocket);
        return false;
    }
    if (!AreVfxSocketTypesCompatible(srcDesc->Type, dstDesc->Type))
    {
        if (outError != nullptr)
        {
            *outError = std::format("Socket type mismatch: '{}' ({}) cannot connect to '{}' ({}).",
                                    sourceSocket,
                                    VfxSocketTypeToString(srcDesc->Type),
                                    targetSocket,
                                    VfxSocketTypeToString(dstDesc->Type));
        }
        return false;
    }
    for (const VfxLink& existing : m_Links)
    {
        if (existing.TargetNodeId == targetNodeId && existing.TargetSocket == targetSocket)
        {
            if (outError != nullptr)
            {
                *outError = std::format("Input socket '{}.{}' is already connected.",
                                        targetNodeId, targetSocket);
            }
            return false;
        }
    }
    if (WouldCreateCycle(sourceNodeId, targetNodeId))
    {
        if (outError != nullptr)
        {
            *outError = std::format("Link {} -> {} would introduce a cycle.", sourceNodeId, targetNodeId);
        }
        return false;
    }

    const uint32_t linkId = m_NextLinkId++;
    m_Links.push_back(VfxLink{
        .Id = linkId,
        .SourceNodeId = sourceNodeId,
        .SourceSocket = std::string(sourceSocket),
        .TargetNodeId = targetNodeId,
        .TargetSocket = std::string(targetSocket),
    });
    if (outLinkId != nullptr)
        *outLinkId = linkId;
    return true;
}

bool VfxGraph::RemoveLink(uint32_t linkId)
{
    return std::erase_if(m_Links, [linkId](const VfxLink& link) {
               return link.Id == linkId;
           }) > 0u;
}

bool VfxGraph::Validate(std::vector<VfxDiagnostic>& outDiagnostics) const
{
    outDiagnostics.clear();
    if (m_Version != kVfxGraphSchemaVersion)
    {
        WriteDiagnostic(outDiagnostics,
                        VfxDiagnostic::Severity::Error,
                        0u,
                        "VFX_SCHEMA_VERSION",
                        std::format("Unsupported VFX graph schema version {} (expected {}).",
                                    m_Version, kVfxGraphSchemaVersion));
    }
    if (m_MaxParticles == 0u || m_MaxParticles > kVfxGraphMaxAllowedParticles)
    {
        WriteDiagnostic(outDiagnostics,
                        VfxDiagnostic::Severity::Error,
                        0u,
                        "VFX_MAX_PARTICLES",
                        std::format("Max particles {} is outside [1, {}].",
                                    m_MaxParticles, kVfxGraphMaxAllowedParticles));
    }

    FlatSet<uint32_t> seenNodeIds;
    for (const VfxNode& node : m_Nodes)
    {
        if (node.Id == 0u || !seenNodeIds.Insert(node.Id))
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            node.Id,
                            "VFX_NODE_ID",
                            std::format("Invalid or duplicate node id {}.", node.Id));
        }
        if (!std::isfinite(node.Position.x) || !std::isfinite(node.Position.y))
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            node.Id,
                            "VFX_NODE_POSITION",
                            std::format("Node {} has a non-finite position.", node.Id));
        }
        for (const auto& [paramName, paramValue] : node.Parameters)
        {
            if (!IsFiniteValue(paramValue))
            {
                WriteDiagnostic(outDiagnostics,
                                VfxDiagnostic::Severity::Error,
                                node.Id,
                                "VFX_PARAM_NONFINITE",
                                std::format("Node {} parameter '{}' contains a non-finite value.",
                                            node.Id, paramName));
            }
        }
    }

    FlatSet<uint32_t> seenLinkIds;
    FlatSet<std::string> drivenInputs;
    for (const VfxLink& link : m_Links)
    {
        if (link.Id == 0u || !seenLinkIds.Insert(link.Id))
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            link.SourceNodeId,
                            "VFX_LINK_ID",
                            std::format("Invalid or duplicate link id {}.", link.Id));
        }
        const VfxNode* sourceNode = FindNode(link.SourceNodeId);
        const VfxNode* targetNode = FindNode(link.TargetNodeId);
        if (sourceNode == nullptr || targetNode == nullptr)
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            sourceNode == nullptr ? link.TargetNodeId : link.SourceNodeId,
                            "VFX_LINK_MISSING_NODE",
                            std::format("Link {} references a missing node ({} -> {}).",
                                        link.Id, link.SourceNodeId, link.TargetNodeId));
            continue;
        }
        if (link.SourceNodeId == link.TargetNodeId)
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            link.SourceNodeId,
                            "VFX_CYCLE",
                            std::format("Self-link on node {} forms a cycle.", link.SourceNodeId));
        }
        const VfxSocketDesc* srcSocket = FindSocket(*sourceNode, link.SourceSocket, VfxSocketDirection::Output);
        const VfxSocketDesc* dstSocket = FindSocket(*targetNode, link.TargetSocket, VfxSocketDirection::Input);
        if (srcSocket == nullptr || dstSocket == nullptr)
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            targetNode->Id,
                            "VFX_LINK_MISSING_SOCKET",
                            std::format("Link {} references a missing socket ({}.{} -> {}.{}).",
                                        link.Id,
                                        link.SourceNodeId, link.SourceSocket,
                                        link.TargetNodeId, link.TargetSocket));
            continue;
        }
        if (!AreVfxSocketTypesCompatible(srcSocket->Type, dstSocket->Type))
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            targetNode->Id,
                            "VFX_SOCKET_TYPE_MISMATCH",
                            std::format("Link {} connects '{}' ({}) to '{}' ({}).",
                                        link.Id,
                                        link.SourceSocket, VfxSocketTypeToString(srcSocket->Type),
                                        link.TargetSocket, VfxSocketTypeToString(dstSocket->Type)));
        }
        const std::string inputKey = std::format("{}:{}", link.TargetNodeId, link.TargetSocket);
        if (!drivenInputs.Insert(inputKey))
        {
            WriteDiagnostic(outDiagnostics,
                            VfxDiagnostic::Severity::Error,
                            targetNode->Id,
                            "VFX_DUPLICATE_INPUT_LINK",
                            std::format("Input socket '{}.{}' has multiple incoming links.",
                                        link.TargetNodeId, link.TargetSocket));
        }
    }

    if (HasCycleKahn(m_Nodes, m_Links))
    {
        WriteDiagnostic(outDiagnostics,
                        VfxDiagnostic::Severity::Error,
                        0u,
                        "VFX_CYCLE",
                        "VFX graph contains a directed cycle.");
    }

    for (const VfxDiagnostic& diagnostic : outDiagnostics)
    {
        if (diagnostic.Level == VfxDiagnostic::Severity::Error)
            return false;
    }
    return true;
}

std::string VfxGraph::ToJson() const
{
    std::vector<const VfxNode*> sortedNodes;
    sortedNodes.reserve(m_Nodes.size());
    for (const VfxNode& node : m_Nodes)
        sortedNodes.push_back(&node);
    std::sort(sortedNodes.begin(), sortedNodes.end(),
              [](const VfxNode* left, const VfxNode* right) { return left->Id < right->Id; });

    std::vector<const VfxLink*> sortedLinks;
    sortedLinks.reserve(m_Links.size());
    for (const VfxLink& link : m_Links)
        sortedLinks.push_back(&link);
    std::sort(sortedLinks.begin(), sortedLinks.end(),
              [](const VfxLink* left, const VfxLink* right) { return left->Id < right->Id; });

    // nlohmann::json stores object keys in sorted std::map order, ensuring deterministic output.
    Json root = Json::object();
    root["version"] = m_Version;
    root["name"] = m_Name;
    root["maxParticles"] = m_MaxParticles;

    Json nodesJson = Json::array();
    for (const VfxNode* node : sortedNodes)
    {
        Json nodeJson = Json::object();
        nodeJson["id"] = node->Id;
        nodeJson["label"] = node->Label;
        nodeJson["type"] = std::string(VfxNodeTypeToString(node->Type));
        nodeJson["position"] = Serialization::ToJson(node->Position);

        Json paramsJson = Json::object();
        for (const auto& [paramName, paramValue] : node->Parameters)
            paramsJson[paramName] = ValueToJson(paramValue);
        nodeJson["parameters"] = std::move(paramsJson);
        nodesJson.push_back(std::move(nodeJson));
    }
    root["nodes"] = std::move(nodesJson);

    Json linksJson = Json::array();
    for (const VfxLink* link : sortedLinks)
    {
        Json linkJson = Json::object();
        linkJson["id"] = link->Id;
        linkJson["sourceNodeId"] = link->SourceNodeId;
        linkJson["sourceSocket"] = link->SourceSocket;
        linkJson["targetNodeId"] = link->TargetNodeId;
        linkJson["targetSocket"] = link->TargetSocket;
        linksJson.push_back(std::move(linkJson));
    }
    root["links"] = std::move(linksJson);

    return root.dump(2);
}

bool VfxGraph::FromJson(std::string_view jsonText, VfxGraph& outGraph, std::string* outError)
{
    auto fail = [outError](std::string message) -> bool {
        if (outError != nullptr)
            *outError = std::move(message);
        return false;
    };

    Json root;
    std::string parseError;
    if (!Serialization::ParseJson(jsonText, root, parseError))
        return fail(std::move(parseError));
    if (!root.is_object())
        return fail("VFX graph JSON root must be an object.");

    const std::string repeatedKey = Serialization::FirstRepeatedKey(jsonText);
    if (!repeatedKey.empty())
        return fail(std::format("VFX graph JSON contains duplicate key '{}'.", repeatedKey));

    Serialization::JsonFieldReader reader;
    uint32_t version = 0u;
    std::string name = "Untitled VFX Graph";
    uint32_t maxParticles = kVfxGraphDefaultMaxParticles;
    reader.Read(root, "version", version);
    reader.Read(root, "name", name);
    reader.Read(root, "maxParticles", maxParticles);
    if (reader.Refused())
        return fail(reader.Refusal());
    if (version != kVfxGraphSchemaVersion)
        return fail(std::format("Unsupported VFX graph schema version {} (expected {}).",
                                version, kVfxGraphSchemaVersion));
    if (maxParticles == 0u || maxParticles > kVfxGraphMaxAllowedParticles)
        return fail(std::format("Field 'maxParticles' ({}) is outside [1, {}].",
                                maxParticles, kVfxGraphMaxAllowedParticles));

    VfxGraph candidate;
    candidate.m_Version = version;
    candidate.m_Name = std::move(name);
    candidate.m_MaxParticles = maxParticles;

    const auto nodesIt = root.find("nodes");
    if (nodesIt == root.end() || !nodesIt->is_array())
        return fail("Field 'nodes' must be an array.");

    for (size_t nodeIndex = 0u; nodeIndex < nodesIt->size(); ++nodeIndex)
    {
        const Json& nodeJson = (*nodesIt)[nodeIndex];
        if (!nodeJson.is_object())
            return fail(std::format("nodes[{}] must be an object.", nodeIndex));

        uint32_t nodeId = 0u;
        std::string nodeError;
        if (!TryReadPositiveUInt32(nodeJson, "id", nodeId, nodeError))
            return fail(std::format("nodes[{}]: {}", nodeIndex, nodeError));

        const auto typeIt = nodeJson.find("type");
        if (typeIt == nodeJson.end() || !typeIt->is_string())
            return fail(std::format("nodes[{}]: field 'type' must be a string.", nodeIndex));

        VfxNodeType nodeType = VfxNodeType::SpawnRate;
        if (!TryParseVfxNodeType(typeIt->get_ref<const std::string&>(), nodeType))
        {
            return fail(std::format("nodes[{}]: unknown node type '{}'.",
                                    nodeIndex, typeIt->get_ref<const std::string&>()));
        }

        VfxNode node = MakeVfxNodeTemplate(nodeType);
        node.Id = nodeId;

        const auto labelIt = nodeJson.find("label");
        if (labelIt != nodeJson.end())
        {
            if (!labelIt->is_string())
                return fail(std::format("nodes[{}]: field 'label' must be a string.", nodeIndex));
            node.Label = labelIt->get<std::string>();
        }

        const auto posIt = nodeJson.find("position");
        if (posIt != nodeJson.end())
        {
            std::vector<float> coords;
            if (!TryReadFloatArray(*posIt, 2u, coords, nodeError, "position"))
                return fail(std::format("nodes[{}]: {}", nodeIndex, nodeError));
            node.Position = Mathematics::Vector2(coords[0], coords[1]);
        }

        const auto paramsIt = nodeJson.find("parameters");
        if (paramsIt != nodeJson.end())
        {
            if (!paramsIt->is_object())
                return fail(std::format("nodes[{}]: field 'parameters' must be an object.", nodeIndex));
            for (auto paramIt = paramsIt->begin(); paramIt != paramsIt->end(); ++paramIt)
            {
                VfxValue parsedValue;
                if (!TryReadValue(paramIt.value(), paramIt.key(), parsedValue, nodeError))
                    return fail(std::format("nodes[{}].parameters: {}", nodeIndex, nodeError));
                node.Parameters.InsertOrAssign(paramIt.key(), std::move(parsedValue));
            }
        }

        if (!candidate.AddNodeWithId(std::move(node), &nodeError))
            return fail(std::format("nodes[{}]: {}", nodeIndex, nodeError));
    }

    const auto linksIt = root.find("links");
    if (linksIt == root.end() || !linksIt->is_array())
        return fail("Field 'links' must be an array.");

    for (size_t linkIndex = 0u; linkIndex < linksIt->size(); ++linkIndex)
    {
        const Json& linkJson = (*linksIt)[linkIndex];
        if (!linkJson.is_object())
            return fail(std::format("links[{}] must be an object.", linkIndex));

        uint32_t linkId = 0u;
        uint32_t sourceNodeId = 0u;
        uint32_t targetNodeId = 0u;
        std::string linkError;
        if (!TryReadPositiveUInt32(linkJson, "id", linkId, linkError) ||
            !TryReadPositiveUInt32(linkJson, "sourceNodeId", sourceNodeId, linkError) ||
            !TryReadPositiveUInt32(linkJson, "targetNodeId", targetNodeId, linkError))
        {
            return fail(std::format("links[{}]: {}", linkIndex, linkError));
        }

        const auto srcSockIt = linkJson.find("sourceSocket");
        const auto dstSockIt = linkJson.find("targetSocket");
        if (srcSockIt == linkJson.end() || !srcSockIt->is_string() ||
            dstSockIt == linkJson.end() || !dstSockIt->is_string())
        {
            return fail(std::format("links[{}]: 'sourceSocket' and 'targetSocket' must be strings.", linkIndex));
        }

        if (candidate.FindNode(sourceNodeId) == nullptr || candidate.FindNode(targetNodeId) == nullptr)
            return fail(std::format("links[{}]: references a missing node.", linkIndex));

        if (linkId >= candidate.m_NextLinkId)
            candidate.m_NextLinkId = linkId + 1u;
        candidate.m_Links.push_back(VfxLink{
            .Id = linkId,
            .SourceNodeId = sourceNodeId,
            .SourceSocket = srcSockIt->get<std::string>(),
            .TargetNodeId = targetNodeId,
            .TargetSocket = dstSockIt->get<std::string>(),
        });
    }

    std::vector<VfxDiagnostic> diagnostics;
    if (!candidate.Validate(diagnostics))
    {
        const std::string firstError =
            diagnostics.empty() ? std::string("Invalid VFX graph.") : diagnostics.front().Message;
        return fail(firstError);
    }

    outGraph = std::move(candidate);
    return true;
}

VfxGraph MakeDefaultVfxGraph()
{
    VfxGraph graph;
    graph.SetName("Default GPU Particle Graph");
    graph.SetMaxParticles(kVfxGraphDefaultMaxParticles);

    const uint32_t spawnId = graph.AddNode(VfxNodeType::SpawnRate, {0.0f, 0.0f});
    const uint32_t initPosId = graph.AddNode(VfxNodeType::InitPositionSphere, {260.0f, 0.0f});
    const uint32_t initVelId = graph.AddNode(VfxNodeType::InitVelocity, {520.0f, 0.0f});
    const uint32_t initLifeId = graph.AddNode(VfxNodeType::InitLifetime, {780.0f, 0.0f});
    const uint32_t gravityId = graph.AddNode(VfxNodeType::ForceGravity, {1040.0f, -80.0f});
    const uint32_t curlId = graph.AddNode(VfxNodeType::ForceCurlNoise, {1300.0f, -80.0f});
    const uint32_t dragId = graph.AddNode(VfxNodeType::ForceDrag, {1560.0f, -80.0f});
    const uint32_t colorId = graph.AddNode(VfxNodeType::ColorOverLife, {1300.0f, 120.0f});
    const uint32_t sizeId = graph.AddNode(VfxNodeType::SizeOverLife, {1560.0f, 120.0f});
    const uint32_t outputId = graph.AddNode(VfxNodeType::BillboardOutput, {1840.0f, 0.0f});

    graph.AddLink(spawnId, "spawn", initPosId, "in");
    graph.AddLink(initPosId, "out", initVelId, "in");
    graph.AddLink(initVelId, "out", initLifeId, "in");
    graph.AddLink(initLifeId, "out", gravityId, "in");
    graph.AddLink(gravityId, "out", curlId, "in");
    graph.AddLink(curlId, "out", dragId, "in");
    graph.AddLink(dragId, "out", colorId, "in");
    graph.AddLink(colorId, "out", sizeId, "in");
    graph.AddLink(sizeId, "out", outputId, "in");

    graph.AddLink(initPosId, "position", outputId, "position");
    graph.AddLink(initVelId, "velocity", outputId, "velocity");
    graph.AddLink(colorId, "color", outputId, "color");
    graph.AddLink(sizeId, "size", outputId, "size");

    return graph;
}

} // namespace GameEngine::Particles
