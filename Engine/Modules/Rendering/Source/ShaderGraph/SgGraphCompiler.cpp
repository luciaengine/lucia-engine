#include "Rendering/ShaderGraph/SgGraphCompiler.h"
#include "Rendering/ShaderGraph/SgGraphFileIO.h"

#include "Rendering/ShaderGraph/SgPropertyBinding.h"
#include "Rendering/ShaderGraph/SgPseudoNodes.h"
#include "Rendering/Materials/UserKeyword.h"
#include "SgSurfaceFields.h"
#include "Rendering/ShaderGraph/SgMaterialFunction.h"
#include "Rendering/Materials/MaterialParameterCollection.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <array>
#include <optional>
#include <sstream>


namespace GameEngine::ShaderGraph
{
namespace
{

// The sink node whose wired Position Offset Compile turns into ModifyVertex, and the define it adds for it.
constexpr const char* kVertexSinkType = "VertexOutput";
constexpr const char* kVertexOffsetPort = "PositionOffset";
constexpr const char* kVertexModifierDefine = "HAS_VERTEX_MODIFIER";

std::string PortKey(const std::string& nodeId, const std::string& portId)
{
    return nodeId + "." + portId;
}

const SgGraphNode* FindNode(const SgGraphDocument& doc, const std::string& id)
{
    for (const auto& n : doc.Nodes)
    {
        if (n.Id == id)
            return &n;
    }
    return nullptr;
}

const SgGraphEdge* FindEdgeTo(const SgGraphDocument& doc, const std::string& nodeId, const std::string& portId)
{
    for (const auto& e : doc.Edges)
    {
        if (e.TargetNodeId == nodeId && e.TargetPortId == portId)
            return &e;
    }
    return nullptr;
}

// The VertexOutput node whose Position Offset has an edge, or null. A node with nothing wired moves no vertex.
const SgGraphNode* FindWiredVertexSink(const SgGraphDocument& doc)
{
    for (const auto& node : doc.Nodes)
    {
        if (ResolveNodeTypeAlias(node.TypeId) == kVertexSinkType && FindEdgeTo(doc, node.Id, kVertexOffsetPort))
            return &node;
    }
    return nullptr;
}

const SgGraphEdge* FindEdgeFrom(const SgGraphDocument& doc, const std::string& nodeId, const std::string& portId)
{
    for (const auto& e : doc.Edges)
    {
        if (e.SourceNodeId == nodeId && e.SourcePortId == portId)
            return &e;
    }
    return nullptr;
}

/* Zero must match the port's width: a bare 0.0 spliced into a vector port is a
   GLSL type error the graph author never sees until SPIR-V compilation. */
std::string ZeroExpressionForType(const std::string& glslType)
{
    if (glslType == "vec2" || glslType == "vec3" || glslType == "vec4")
        return glslType + "(0.0)";
    return "0.0";
}

const SgGraphProperty* FindProperty(const SgGraphDocument& doc, const std::string& name)
{
    for (const auto& p : doc.Properties)
    {
        if (p.Name == name)
            return &p;
    }
    return nullptr;
}

bool IsPropertyName(const SgGraphDocument& doc, const std::string& name)
{
    return FindProperty(doc, name) != nullptr;
}

bool IsTextureName(const SgGraphDocument& doc, const std::string& name)
{
    for (const auto& t : doc.Textures)
    {
        if (t.Name == name)
            return true;
    }
    return false;
}

const SgNodeOverload* PickOverload(const SgNodeDefinition& def, const std::vector<std::string>& argTypes)
{
    const SgNodeOverload* best = nullptr;
    size_t bestScore = 0;
    for (const auto& overload : def.Overloads)
    {
        if (overload.Inputs.size() != argTypes.size())
            continue;
        size_t score = 0;
        bool ok = true;
        for (size_t i = 0; i < argTypes.size(); ++i)
        {
            if (!ArePortTypesCompatible(argTypes[i], overload.Inputs[i].GraphType))
            {
                ok = false;
                break;
            }
            if (argTypes[i] == overload.Inputs[i].GraphType)
                ++score;
        }
        if (ok && score >= bestScore)
        {
            bestScore = score;
            best = &overload;
        }
    }
    if (best)
        return best;
    return def.Overloads.empty() ? nullptr : &def.Overloads.front();
}

std::string SanitizeTemp(const std::string& nodeId)
{
    std::string out = "_";
    for (char c : nodeId)
        out.push_back((c == '-' || c == '.') ? '_' : c);
    return out;
}

// The material lane that a parameter slot names, spelled by its alias in Includes/material_param_lanes.glsl.
std::string ParameterLaneExpression(int slot)
{
    switch (slot)
    {
    case 0:
        return "Mat.uBaseColor";
    case 2:
        return "Mat.uParams2";
    case 3:
        return "Mat.uParams3";
    default:
        return "Mat.uParams0";
    }
}

std::string ParameterSlotExpression(const SgGraphNode& node, std::string_view typeId)
{
    int slot = 0;
    if (auto slotIt = node.PortDefaults.find("slot"); slotIt != node.PortDefaults.end())
    {
        try
        {
            slot = std::stoi(slotIt->second);
        }
        catch (...)
        {
            slot = 0;
        }
    }

    const std::string slotExpr = ParameterLaneExpression(slot);

    auto swizzleIt = node.PortDefaults.find("swizzle");
    const std::string swizzle =
        (swizzleIt != node.PortDefaults.end() && !swizzleIt->second.empty()) ? swizzleIt->second : "";

    if (typeId == "FloatParameter")
    {
        const char* comp = "x";
        if (auto compIt = node.PortDefaults.find("component"); compIt != node.PortDefaults.end() &&
            !compIt->second.empty())
        {
            comp = compIt->second.c_str();
        }
        return slotExpr + "." + comp;
    }
    if (typeId == "Vec2Parameter")
        return slotExpr + "." + (swizzle.empty() ? "xy" : swizzle);
    if (typeId == "Vec3Parameter" || typeId == "ColorParameter")
        return slotExpr + "." + (swizzle.empty() ? "xyz" : swizzle);
    if (typeId == "Vec4Parameter")
        return slotExpr + "." + (swizzle.empty() ? "xyzw" : swizzle);
    return slotExpr;
}

struct CompileContext
{
    const SgGraphDocument& doc;
    const SgNodeLibraryIndex& library;
    SgCompileResult& result;
    std::string* nodeBody = nullptr;
    FlatMap<std::string, std::string> portExprs;
    FlatSet<std::string> visited;
    std::vector<std::string> variantDefines;
    const CompileContext* caller = nullptr;
    std::string prefix;
    FlatSet<std::string> tangentNormals;
    unsigned nextFunctionCall = 0;
    bool wiringNormalTs = false;
    // The property that an edge reads from each lane component (slot * 4 + component), shared by both stages.
    FlatMap<uint32_t, std::string>* PropertyLaneOwners = nullptr;
};

/* The vertex stage reads attributes and UBOs; the interpolated surface inputs
   (`sIn`) only exist in the fragment stage. A port with no vertex expression
   returns nullopt and the caller reports it. */
std::optional<std::string> GetEngineInputExpr(const std::string& port, bool vertexStage)
{
    if (vertexStage)
    {
        if (port == "Position")
            return "position";
        if (port == "Normal")
            return "aNormal";
        if (port == "UV0")
            return "aUV0";
        if (port == "UV1")
            return "aUV1";
        if (port == "VertexColor")
            return "aColor";
        if (port == "Tangent")
            return "aTangent";
        // The vertex stage deforms at its endpoint's clock (instance_io.glsl), never the
        // per-view global, so the same ModifyVertex can run at a second endpoint.
        if (port == "Time")
            return "inst.deformationTimeSeconds";
        // The world eye, the frame of the fragment's WorldPosition: the relative eye plus the render
        // origin, added in fp32 as the adapter builds vPosWS (camera_relative.glsl).
        if (port == "CameraPosition")
            return "(GE_CameraEyeRel() + GE_RenderOriginWorld())";
        // From the vertex, before the graph's offset, to the eye, in the render origin's frame
        // (camera_relative.glsl): exact at any distance.
        if (port == "ViewVector")
            return "(GE_CameraEyeRel() - GE_RelFromSectorLocal((inst.modelMatrix * vec4(position, 1.0)).xyz, "
                   "inst.sector))";
        return std::nullopt;
    }
    if (port == "UV0")
        return "sIn.uv0";
    if (port == "UV1")
        return "sIn.uv1";
    if (port == "WorldPosition")
        return "sIn.positionWS";
    if (port == "WorldNormal")
        return "sIn.normalWS";
    if (port == "WorldTangent")
        return "sIn.tangentWS.xyz";
    if (port == "ViewDirection")
        return "sIn.viewDirWS";
    if (port == "ViewVector")
        return "sIn.viewVectorWS";
    if (port == "VertexColor")
        return "sIn.vertexColor";
    if (port == "ScreenUV")
        return "sIn.screenUV";
    if (port == "LinearDepth")
        return "sIn.linearDepth";
    if (port == "Time")
        return "Light.uTimeParams.x";
    // The world eye of the camera that the adapter shades for, in every lighting arm: the forward
    // adapter declares the camera block only outside the Forward+ lit arm.
    if (port == "CameraPosition")
        return "(sIn.positionWS + sIn.viewVectorWS)";
    if (port == "Position")
        return "position";
    return "0.0";
}

const SgNodeDefinition* FindDefinition(const SgNodeLibraryIndex& library, const std::string& typeId)
{
    const std::string resolved = ResolveNodeTypeAlias(typeId);
    if (const auto* pseudo = FindPseudoNode(library, resolved))
        return pseudo;
    const auto it = library.NodesByType.find(resolved);
    return it != library.NodesByType.end() ? &it->second : nullptr;
}

std::string ResolveSourceExpr(CompileContext& ctx, const SgGraphEdge& edge, const std::string& targetGlslType,
                              bool vertexStage);

std::string ResolveNodeOutput(CompileContext& ctx, const std::string& nodeId, const std::string& portId,
                              const std::string& targetGlslType, bool vertexStage);

// Records `propertyName` as the reader of each lane component that `selector` names. Returns the other
// property that already reads one of them, or null.
const std::string* ClaimPropertyLane(CompileContext& ctx, const SgPublicPropertyBinding& binding,
                                     const std::string& selector, const std::string& propertyName)
{
    if (!ctx.PropertyLaneOwners)
        return nullptr;
    constexpr std::string_view kComponents = "xyzw";
    for (const char component : selector)
    {
        const uint32_t key = static_cast<uint32_t>(binding.ParameterSlot) * 4u +
                             static_cast<uint32_t>(kComponents.find(component));
        std::string& owner = ctx.PropertyLaneOwners->GetOrInsert(key);
        if (owner.empty())
            owner = propertyName;
        else if (owner != propertyName)
            return &owner;
    }
    return nullptr;
}

/* An edge from a property reads the lane of the property's binding, the lane that a Parameter node of the
   property reads. The read has the width of the binding's component or swizzle; a float broadcasts onto a vector
   port, and every other width mismatch is a graph error. */
std::string ResolvePropertyRead(CompileContext& ctx, const SgGraphEdge& edge, const SgGraphProperty& property,
                                const std::string& targetGlslType)
{
    const std::string propertyType = GraphTypeToGlslType(property.Type);
    const std::optional<SgPublicPropertyBinding> binding = ResolvePublicPropertyBinding(property.Name, propertyType);
    const bool scalar = binding && !binding->FloatComponent.empty();
    std::string selector;
    if (binding)
        selector = scalar ? binding->FloatComponent : binding->VectorSwizzle;
    if (selector.empty())
    {
        ctx.result.Errors.push_back({"ShaderGraph: property '" + property.Name + "' (" + propertyType +
                                         ") has no material lane to read. Name a color uBaseColor or uRimColor, "
                                         "name a float uMetallic or uRoughness, or make the property a float or a vec2.",
                                     edge.TargetNodeId});
        return ZeroExpressionForType(targetGlslType);
    }

    const std::string read = ParameterLaneExpression(binding->ParameterSlot) + "." + selector;
    if (const std::string* sharer = ClaimPropertyLane(ctx, *binding, selector, property.Name))
    {
        ctx.result.Errors.push_back({"ShaderGraph: properties '" + *sharer + "' and '" + property.Name +
                                         "' both read material lane " + read +
                                         ", so one would show the value of the other. Edges can read one float "
                                         "property other than uMetallic and uRoughness, and no vec2 property beside "
                                         "it. Give the other value as a pin default or a constant node.",
                                     edge.TargetNodeId});
        return ZeroExpressionForType(targetGlslType);
    }
    const std::string readType = scalar ? "float" : "vec" + std::to_string(selector.size());
    if (readType == targetGlslType)
        return read;
    if (!ArePortTypesCompatible(GlslTypeToGraphType(readType), GlslTypeToGraphType(targetGlslType)))
    {
        ctx.result.Errors.push_back({"ShaderGraph: property '" + property.Name + "' reads a " + readType +
                                         ", which port '" + edge.TargetPortId + "' (" + targetGlslType +
                                         ") cannot take. Convert it with a node between them.",
                                     edge.TargetNodeId});
        return ZeroExpressionForType(targetGlslType);
    }
    return BroadcastScalarToVector(read, targetGlslType);
}

std::string ResolveSourceExpr(CompileContext& ctx, const SgGraphEdge& edge, const std::string& targetGlslType,
                              bool vertexStage)
{
    const auto* source = FindNode(ctx.doc, edge.SourceNodeId);
    const bool surface = source && edge.SourcePortId == "Surface" &&
        (source->TypeId == "MakeSurface" || source->TypeId == "BlendSurfaces" || source->TypeId == "LayerSurfaces");
    if (surface != (targetGlslType == "SurfaceOutput"))
    {
        ctx.result.Errors.push_back({"A surface port requires a whole surface.", edge.TargetNodeId});
        return "0.0";
    }
    if (const auto* node = FindNode(ctx.doc, edge.SourceNodeId))
    {
        const auto* target = FindNode(ctx.doc, edge.TargetNodeId);
        if (ctx.caller || ctx.library.Functions.Contains(node->TypeId) || ctx.library.Collections.Contains(node->TypeId) ||
            (target && ctx.library.Functions.Contains(target->TypeId)))
        {
            if (const auto* definition = FindDefinition(ctx.library, node->TypeId);
                definition && definition->Overloads.size() == 1)
            {
                for (const auto& port : definition->Overloads.front().Outputs)
                {
                    if (port.Name == edge.SourcePortId &&
                        !ArePortTypesCompatible(port.GraphType, GlslTypeToGraphType(targetGlslType)))
                    {
                        ctx.result.Errors.push_back({"Cannot connect " + port.GraphType + " to " +
                            GlslTypeToGraphType(targetGlslType) + " at '" + edge.TargetPortId + "'.", edge.TargetNodeId});
                        return ZeroExpressionForType(targetGlslType);
                    }
                }
            }
        }
    }
    if (const SgGraphProperty* property = FindProperty(ctx.doc, edge.SourceNodeId))
        return ResolvePropertyRead(ctx, edge, *property, targetGlslType);
    if (IsTextureName(ctx.doc, edge.SourceNodeId))
        return edge.SourceNodeId;
    return ResolveNodeOutput(ctx, edge.SourceNodeId, edge.SourcePortId, targetGlslType, vertexStage);
}

void CompileNodeInstance(CompileContext& ctx, const SgGraphNode& node, bool vertexStage);

std::string ResolveNodeOutput(CompileContext& ctx, const std::string& nodeId, const std::string& portId,
                              const std::string& targetGlslType, bool vertexStage)
{
    const auto key = PortKey(nodeId, portId);
    const std::string* cached = ctx.portExprs.Find(key);
    if (!cached)
    {
        const SgGraphNode* graphNode = FindNode(ctx.doc, nodeId);
        if (!graphNode)
        {
            ctx.result.Errors.push_back({"ShaderGraph: unresolved node '" + nodeId + "'.", nodeId});
            return "0.0";
        }

        CompileNodeInstance(ctx, *graphNode, vertexStage);
        cached = ctx.portExprs.Find(key);
        if (!cached)
        {
            ctx.result.Errors.push_back(
                {"ShaderGraph: missing output port '" + portId + "' on node '" + nodeId + "'.", nodeId});
            return "0.0";
        }
    }

    // Width adaptation runs on every resolution, cached or not: the topo pre-pass
    // in Compile warms the cache for every live node, and a fan-out port resolves
    // against a different target width per consumer.
    std::string expr = *cached;
    const std::string targetGraph = GlslTypeToGraphType(targetGlslType);

    if (targetGlslType == "vec3" && expr.rfind("vec4(", 0) == 0)
        expr += ".rgb";
    else if (targetGraph == "float3" && expr.find("vec4") == 0)
        expr += ".rgb";
    if (targetGlslType == "float" && (expr.find("vec2") == 0 || expr.find("vec3") == 0 || expr.find("vec4") == 0))
    {
        ctx.result.Errors.push_back(
            {"ShaderGraph: vector->float requires explicit node at " + nodeId + "." + portId, nodeId});
    }
    if (targetGlslType != "float" && expr.find("vec") != 0 && targetGlslType.find("vec") == 0)
        expr = BroadcastScalarToVector(expr, targetGlslType);

    return expr;
}

std::string DefaultTextureNameForNode(std::string_view typeId)
{
    if (typeId == "SampleTextureArray")
        return "textureArrayMap";
    if (typeId == "SampleCubemap")
        return "cubemap";
    if (typeId == "SampleTexture2D" || typeId == "SampleTexture")
        return "albedoMap";
    if (typeId == "TriplanarTexture")
        return "albedoMap";
    return {};
}

std::optional<std::string> FindNodePortDefault(const SgGraphNode& node, const SgPortMeta& port)
{
    auto defIt = node.PortDefaults.find(port.Name);
    if (defIt != node.PortDefaults.end() && !defIt->second.empty())
        return defIt->second;

    if (port.Name == "tex" || port.GraphType == "texture2d" || port.GraphType == "texture2d_array" ||
        port.GraphType == "texture_cube")
    {
        auto textureIt = node.PortDefaults.find("texture");
        if (textureIt != node.PortDefaults.end() && !textureIt->second.empty())
            return textureIt->second;
    }
    return std::nullopt;
}

std::string DefaultSurfacePortExpression(const SgPortMeta& port)
{
    if (port.GlslType == "float" && port.Name == "linearDepth")
        return "sIn.linearDepth";
    if (port.GlslType == "vec3")
    {
        if (port.Name == "normal")
            return "normalize(sIn.normalWS)";
        if (port.Name == "view")
            return "normalize(sIn.viewDirWS)";
        if (port.Name == "position" || port.Name == "worldPosition")
            return "sIn.positionWS";
    }
    if (port.GlslType == "vec2" && (port.Name == "uv" || port.Name == "UV0"))
        return "sIn.uv0";
    return {};
}

std::string GetInputForPort(CompileContext& ctx, const SgGraphNode& node, const SgPortMeta& port, bool vertexStage)
{
    if (const SgGraphEdge* edge = FindEdgeTo(ctx.doc, node.Id, port.Name))
        return ResolveSourceExpr(ctx, *edge, port.GlslType, vertexStage);

    if (const std::optional<std::string> portDefault = FindNodePortDefault(node, port))
        return *portDefault;

    if (port.Name == "tex")
    {
        if (const std::string defaultTexture = DefaultTextureNameForNode(node.TypeId); !defaultTexture.empty())
            return defaultTexture;
    }

    if (!vertexStage)
    {
        if (node.TypeId == "ObjectWeathering" && port.Name == "instance")
            return "sIn.objectWeathering";
        const bool fieldFrame = node.TypeId == "MeshFieldCoordinates";
        const bool fieldQuery = node.TypeId == "MeshDistanceField" || node.TypeId == "MeshDistanceFieldOcclusion" ||
                                node.TypeId == "MeshDistanceFieldThickness";
        if (fieldFrame || fieldQuery)
        {
            if (port.Name == "field")
                return "metallicRoughnessMap";
            if (port.Name == "extent")
                return "1.0";
            if (port.Name == "radius")
                return "0.25";
            if (port.Name == "coordinate")
                return "vec3(-1.0)";
            if (port.Name == "meshPosition" || port.Name == "meshNormal" || port.Name == "normal")
            {
                if (std::find(ctx.variantDefines.begin(), ctx.variantDefines.end(), "GE_MESH_FIELD_INPUTS") ==
                    ctx.variantDefines.end())
                    ctx.variantDefines.push_back("GE_MESH_FIELD_INPUTS");
                return port.Name == "meshPosition" ? "sIn.meshFieldPosition" : "sIn.meshFieldNormal";
            }
        }
        if (const std::string surfaceDefault = DefaultSurfacePortExpression(port); !surfaceDefault.empty())
            return surfaceDefault;
    }

    if (!port.DefaultExpression.empty())
        return port.DefaultExpression;

    return ZeroExpressionForType(port.GlslType);
}

bool NormalInputUsesTangentSpace(const CompileContext& ctx, const SgGraphEdge& edge)
{
    if (ctx.tangentNormals.Contains(PortKey(edge.SourceNodeId, edge.SourcePortId)))
        return true;
    const auto& doc = ctx.doc;
    if (IsPropertyName(doc, edge.SourceNodeId) || IsTextureName(doc, edge.SourceNodeId))
        return true;

    const SgGraphNode* src = FindNode(doc, edge.SourceNodeId);
    if (!src)
        return false;

    if (src->TypeId == "NormalVector")
        return false;

    const std::string typeId = ResolveNodeTypeAlias(src->TypeId);
    if (typeId == "EngineInput")
        return edge.SourcePortId != "WorldNormal";

    constexpr std::array<std::string_view, 6> kTangentSpaceNormalNodes = {
        "SampleNormal",
        "NormalBlend",
        "NormalStrength",
        "NormalUnpack",
        "NormalFromHeight",
        "BlendNormals",
    };
    if (std::find(kTangentSpaceNormalNodes.begin(), kTangentSpaceNormalNodes.end(), typeId) !=
        kTangentSpaceNormalNodes.end())
        return true;

    if (typeId == "VirtualMaterialSample" && edge.SourcePortId == "Normal")
        return true;

    return false;
}

void RequireVariant(CompileContext& ctx, const char* define)
{
    if (*define && std::find(ctx.variantDefines.begin(), ctx.variantDefines.end(), define) == ctx.variantDefines.end())
        ctx.variantDefines.emplace_back(define);
}

std::string SurfaceInputExpression(CompileContext& ctx, const SgGraphNode& node, const char* port)
{
    const auto* edge = FindEdgeTo(ctx.doc, node.Id, port);
    if (!edge)
        return {};
    return ResolveSourceExpr(ctx, *edge, "SurfaceOutput", false);
}

void EmitSurfaceFields(CompileContext& ctx, const SgGraphNode& node, const std::string& target)
{
    auto& body = *ctx.nodeBody;
    const auto input = SurfaceInputExpression(ctx, node, "Surface");
    body += "    SurfaceOutput " + target + " = " + (input.empty() ? "DefaultSurfaceOutput()" : input) + ";\n";
    for (const auto& field : kSurfaceFields)
    {
        const auto* edge = FindEdgeTo(ctx.doc, node.Id, field.Port);
        const auto literal = node.PortDefaults.find(field.Port);
        if (!edge && literal == node.PortDefaults.end())
            continue;
        std::string expr = edge ? ResolveSourceExpr(ctx, *edge, field.GlslType, false) : literal->second;
        RequireVariant(ctx, field.Variant);
        const std::string_view member(field.Member);
        if (member == "normalWS" || member == "coatNormalWS")
        {
            if (!edge || NormalInputUsesTangentSpace(ctx, *edge))
            {
                RequireVariant(ctx, "HAS_TANGENT");
                body += "#ifdef HAS_TANGENT\n";
                body += "    " + target + "." + field.Member + " = normalize(sIn.TBN * " + expr + ");\n";
                body += "#else\n    " + target + "." + field.Member + " = normalize(sIn.normalWS);\n#endif\n";
                if (member == "coatNormalWS")
                    RequireVariant(ctx, "GE_CLEARCOAT_ENABLED");
                continue;
            }
            expr = "normalize(" + expr + ")";
            if (member == "coatNormalWS")
                RequireVariant(ctx, "GE_CLEARCOAT_ENABLED");
        }
        if (member == "anisotropy" || member == "anisotropyRotation")
        {
            RequireVariant(ctx, "HAS_TANGENT");
            body += "    " + target + ".tangentWS = sIn.TBN[0];\n";
            body += "    " + target + ".bitangentWS = sIn.TBN[1];\n";
        }
        body += "    " + target + "." + field.Member + " = " + expr + ";\n";
    }
    const bool hasNormal =
        FindEdgeTo(ctx.doc, node.Id, "Normal") != nullptr || node.PortDefaults.count("Normal") != 0;
    if (input.empty() && hasNormal && !FindEdgeTo(ctx.doc, node.Id, "CoatNormal") &&
        !node.PortDefaults.count("CoatNormal"))
        body += "    " + target + ".coatNormalWS = " + target + ".normalWS;\n";
}

void CompileSurfaceOperation(CompileContext& ctx, const SgGraphNode& node, const SgNodeOverload& operation)
{
    const std::string target = ctx.prefix + SanitizeTemp(node.Id) + "_surface";
    auto& body = *ctx.nodeBody;
    if (node.TypeId == "MakeSurface")
        EmitSurfaceFields(ctx, node, target);
    else
    {
        const auto& ports = operation.Inputs;
        std::string a = SurfaceInputExpression(ctx, node, ports[0].Name.c_str());
        std::string b = SurfaceInputExpression(ctx, node, ports[1].Name.c_str());
        if (a.empty() || b.empty())
        {
            ctx.result.Errors.push_back({"Connect both surface inputs to " + node.TypeId + ".", node.Id});
            return;
        }
        std::string weight = GetInputForPort(ctx, node, ports[2], false);
        if (node.TypeId == "LayerSurfaces" &&
            (FindEdgeTo(ctx.doc, node.Id, "Height") || node.PortDefaults.count("Height")))
        {
            const auto height = GetInputForPort(ctx, node, ports[3], false);
            const auto contrast = GetInputForPort(ctx, node, ports[4], false);
            // Preserve full coverage at either endpoint, for every height.
            weight = "(" + weight + ") + (" + height + " - 0.5) * " + contrast +
                     " * (" + weight + ") * (1.0 - (" + weight + "))";
        }
        const auto factor = target + "_weight";
        body += "    float " + factor + " = clamp(" + weight + ", 0.0, 1.0);\n";
        body += "    SurfaceOutput " + target + " = " + a + ";\n";
        for (const auto& field : kSurfaceFields)
        {
            const std::string member = field.Member;
            const bool diffuseTransmission = std::string_view(field.Variant) == "GE_DIFFUSE_TRANSMISSION_ENABLED";
            if (diffuseTransmission)
                body += "#ifdef GE_DIFFUSE_TRANSMISSION_ENABLED\n";
            body += "    " + target + "." + member + " = mix(" + a + "." + member + ", " + b + "." +
                    member + ", " + factor + ");\n";
            if (diffuseTransmission)
                body += "#endif\n";
        }
        body += "    " + target + ".normalWS = normalize(" + target + ".normalWS);\n";
        body += "    " + target + ".coatNormalWS = normalize(" + target + ".coatNormalWS);\n";
        body += "#ifdef GE_ANISOTROPY_ENABLED\n    " + target + ".tangentWS = sIn.TBN[0];\n    " +
                target + ".bitangentWS = sIn.TBN[1];\n#endif\n";
    }
    ctx.portExprs.InsertOrAssign(PortKey(node.Id, "Surface"), target);
}

void CompileTriplanarTextureNode(CompileContext& ctx, const SgGraphNode& node, bool vertexStage)
{
    (void)vertexStage;
    const std::string prefix = ctx.prefix + SanitizeTemp(node.Id);

    SgPortMeta texPort;
    texPort.Name = "tex";
    texPort.GlslType = "sampler2D";
    texPort.GraphType = "texture2d";
    const std::string tex = GetInputForPort(ctx, node, texPort, false);

    auto editorInput = [&](const char* portName, const char* glslType, const char* fallback) -> std::string {
        SgPortMeta port;
        port.Name = portName;
        port.GlslType = glslType;
        port.GraphType = GlslTypeToGraphType(glslType);
        port.DefaultExpression = fallback;
        return GetInputForPort(ctx, node, port, false);
    };

    const std::string position = editorInput("position", "vec3", "sIn.positionWS");
    const std::string normal = editorInput("normal", "vec3", "normalize(sIn.normalWS)");
    const std::string sharpness = editorInput("sharpness", "float", "4.0");
    const std::string tiling = editorInput("scale", "float", "1.0");

    const std::string weightsVar = prefix + "_weights";
    const std::string rgbVar = prefix + "_rgb";
    std::ostringstream decl;
    decl << "vec3 " << weightsVar << " = SG_TriplanarWeights(" << normal << ", " << sharpness << ");\n";
    decl << "vec3 " << rgbVar << ";\n";
    decl << "SG_TriplanarSample(" << tex << ", " << position << ", " << weightsVar << ", " << tiling << ", "
         << rgbVar << ");\n";
    if (ctx.nodeBody)
        *ctx.nodeBody += decl.str();

    ctx.portExprs.InsertOrAssign(PortKey(node.Id, "rgb"), rgbVar);
    ctx.portExprs.InsertOrAssign(PortKey(node.Id, "color"), "vec4(" + rgbVar + ", 1.0)");
}

void CompileFunctionCall(CompileContext& ctx, const SgGraphNode& call, const SgMaterialFunction& function,
                         bool vertexStage)
{
    for (const CompileContext* parent = &ctx; parent; parent = parent->caller)
    {
        if (&parent->doc == &function.Graph)
        {
            ctx.result.Errors.push_back({"Recursive material function call to '" + call.TypeId + "'.", call.Id});
            return;
        }
    }

    auto& dependencies = ctx.result.AssetDependencies;
    if (std::find(dependencies.begin(), dependencies.end(), function.Path) == dependencies.end())
        dependencies.push_back(function.Path);

    // Allocate a fresh namespace for every invocation, including nested calls.
    CompileContext body{function.Graph, ctx.library, ctx.result, ctx.nodeBody, {}, {}, {}, &ctx,
                        ctx.prefix + "_fn" + std::to_string(ctx.nextFunctionCall++), {}, {}, false,
                        ctx.PropertyLaneOwners};
    FlatSet<std::string> names;
    FlatSet<std::string> inputs;
    bool hasOutput = false;
    for (const auto& node : function.Graph.Nodes)
    {
        SgPortMeta port;
        bool input;
        if (!GetFunctionPort(node, port, input))
            continue;
        if (port.Name.empty() || !names.Insert(port.Name))
        {
            ctx.result.Errors.push_back({"Material function '" + call.TypeId + "' needs unique pin names.", call.Id});
            return;
        }
        hasOutput |= !input;
        if (input)
        {
            inputs.Insert(port.Name);
            if (const auto* edge = FindEdgeTo(ctx.doc, call.Id, port.Name); edge && NormalInputUsesTangentSpace(ctx, *edge))
                body.tangentNormals.Insert(PortKey(node.Id, "value"));
            body.portExprs.InsertOrAssign(PortKey(node.Id, "value"), GetInputForPort(ctx, call, port, vertexStage));
        }
    }
    if (!hasOutput)
        ctx.result.Errors.push_back({"Add an output to material function " + call.TypeId + ".", call.Id});
    for (const auto& edge : ctx.doc.Edges)
    {
        if (edge.TargetNodeId != call.Id)
            continue;
        if (!inputs.Contains(edge.TargetPortId))
            ctx.result.Errors.push_back({"Unknown material function input '" + edge.TargetPortId + "'.", call.Id});
    }
    for (const auto& node : function.Graph.Nodes)
    {
        SgPortMeta port;
        bool input;
        if (!GetFunctionPort(node, port, input) || input)
            continue;
        const auto* edge = FindEdgeTo(function.Graph, node.Id, "value");
        if (!edge)
        {
            ctx.result.Errors.push_back({"Connect the material function output '" + port.Name + "'.", call.Id});
            continue;
        }
        const auto expression = ResolveSourceExpr(body, *edge, port.GlslType, vertexStage);
        if (NormalInputUsesTangentSpace(body, *edge))
            ctx.tangentNormals.Insert(PortKey(call.Id, port.Name));
        const auto resultName = body.prefix + "_return" + std::to_string(&node - function.Graph.Nodes.data());
        *ctx.nodeBody += port.GlslType + " " + resultName + " = " + expression + ";\n";
        ctx.portExprs.InsertOrAssign(PortKey(call.Id, port.Name), resultName);
    }
    ctx.variantDefines.insert(ctx.variantDefines.end(), body.variantDefines.begin(), body.variantDefines.end());
}

void CompileNodeInstance(CompileContext& ctx, const SgGraphNode& node, bool vertexStage)
{
    if (!ctx.visited.Insert(node.Id))
    {
        ctx.result.Errors.push_back({"ShaderGraph: cyclic dependency at node '" + node.Id + "'.", node.Id});
        return;
    }

    if (const auto* collection = ctx.library.Collections.Find(node.TypeId))
    {
        const auto& asset = *collection;
        auto& dependencies = ctx.result.AssetDependencies;
        if (std::find(dependencies.begin(), dependencies.end(), asset.Path) == dependencies.end())
            dependencies.push_back(asset.Path);
        ctx.result.Errors.insert(ctx.result.Errors.end(), asset.Errors.begin(), asset.Errors.end());
        for (const auto& port : ctx.library.NodesByType.at(node.TypeId).Overloads.front().Outputs)
        {
            const bool vector = port.GlslType == "vec4";
            const auto key = Rendering::MaterialCollectionParameterId(node.TypeId, port.Name, vector);
            const auto low = static_cast<std::uint32_t>(key);
            const auto high = static_cast<std::uint32_t>(key >> 32);
            ctx.portExprs.InsertOrAssign(
                PortKey(node.Id, port.Name),
                "GE_MaterialCollectionValue(uvec2(" + std::to_string(low) + "u, " + std::to_string(high) + "u), " +
                    port.DefaultExpression + (vector ? ")" : ").x"));
        }
        return;
    }

    if (const auto* function = ctx.library.Functions.Find(node.TypeId))
    {
        CompileFunctionCall(ctx, node, *function, vertexStage);
        return;
    }

    if (node.TypeId == "TriplanarTexture")
    {
        if (const auto* helper = FindDefinition(ctx.library, node.TypeId); helper && !helper->SourceFile.empty())
            ctx.result.Includes.push_back(helper->SourceFile);
        CompileTriplanarTextureNode(ctx, node, vertexStage);
        return;
    }

    const std::string typeId = ResolveNodeTypeAlias(node.TypeId);

    if (typeId == "StaticSwitch")
    {
        const auto name = node.PortDefaults.find("keyword");
        const auto keyword = name == node.PortDefaults.end() ? std::nullopt
                                                            : Rendering::SanitizeUserKeyword(name->second);
        if (!keyword)
        {
            ctx.result.Errors.push_back({"A static switch needs a valid keyword name.", node.Id});
            return;
        }
        const auto value = SanitizeTemp(node.Id) + "_switch";
        *ctx.nodeBody += "#ifdef GE_USER_" + *keyword + "\nconst float " + value +
                         " = 1.0;\n#else\nconst float " + value + " = 0.0;\n#endif\n";
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "value"), value);
        return;
    }

    if (typeId == "FloatParameter" || typeId == "Vec2Parameter" || typeId == "Vec3Parameter" ||
        typeId == "Vec4Parameter" || typeId == "ColorParameter")
    {
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "value"), ParameterSlotExpression(node, typeId));
        return;
    }

    if (typeId == "Billboard" && vertexStage)
    {
        SgPortMeta positionPort;
        positionPort.Name = "position";
        positionPort.GlslType = "vec3";
        positionPort.DefaultExpression = "position";
        const std::string pos = GetInputForPort(ctx, node, positionPort, vertexStage);
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "out"), "SG_Billboard(" + pos + ", inst)");
        return;
    }

    const SgNodeDefinition* def = FindDefinition(ctx.library, typeId);
    if (!def)
    {
        if (auto missing = ReferencedGraphAsset(node.TypeId); !missing.empty())
            ctx.result.AssetDependencies.push_back(std::move(missing));
        ctx.result.Errors.push_back({"ShaderGraph: unknown node type '" + node.TypeId + "'.", node.Id});
        return;
    }

    if (typeId == "MakeSurface" || typeId == "BlendSurfaces" || typeId == "LayerSurfaces")
    {
        if (vertexStage)
            ctx.result.Errors.push_back({"Surface nodes require the fragment stage.", node.Id});
        else
            CompileSurfaceOperation(ctx, node, def->Overloads.front());
        return;
    }
    if (typeId == "VirtualMaterialSample")
    {
        if (vertexStage)
        {
            ctx.result.Errors.push_back({"VirtualMaterialSample requires the fragment stage.", node.Id});
            return;
        }
        const std::string p = ctx.prefix + SanitizeTemp(node.Id);
        std::string uvExpr = GetInputForPort(ctx, node, def->Overloads.front().Inputs[0], false);
        if (uvExpr.empty())
            uvExpr = "sIn.uv0";
        if (ctx.nodeBody)
        {
            std::ostringstream code;
            code << "vec4 " << p << "_color = vec4(1.0);\n"
                 << "vec3 " << p << "_normal = vec3(0.0, 0.0, 1.0);\n"
                 << "float " << p << "_roughness = 1.0;\n"
                 << "float " << p << "_metallic = 0.0;\n"
                 << "float " << p << "_ao = 1.0;\n"
                 << "float " << p << "_resolved = 0.0;\n"
                 << "#ifdef GE_VIRTUAL_MATERIAL_TEXTURES\n"
                 << "vec2 " << p << "_uv = " << uvExpr << ";\n"
                 << "vec2 " << p << "_dx = GE_DFDX(" << p << "_uv);\n"
                 << "vec2 " << p << "_dy = GE_DFDY(" << p << "_uv);\n"
                 << "if (Mat.VirtualMaterialBundleId != 0u)\n{\n"
                 << "    bool " << p << "_ok = false;\n"
                 << "    GE_VirtualMaterialSample " << p << "_s = GE_VirtualMaterialSampleByBundleId(\n"
                 << "        Mat.VirtualMaterialBundleId, " << p << "_uv, " << p << "_dx, " << p << "_dy,\n"
                 << "        GE_MATERIAL_MIP_BIAS + GE_VirtualMaterialGetDirectoryMipBias(), " << p << "_ok);\n"
                 << "    if (" << p << "_ok)\n    {\n"
                 << "        " << p << "_color = " << p << "_s.Color;\n"
                 << "        " << p << "_normal = GE_DecodeTangentNormal(" << p << "_s.Normal);\n"
                 << "        " << p << "_roughness = " << p << "_s.Orm.g;\n"
                 << "        " << p << "_metallic = " << p << "_s.Orm.b;\n"
                 << "        " << p << "_ao = " << p << "_s.Orm.r;\n"
                 << "        " << p << "_resolved = 1.0;\n"
                 << "    }\n}\n"
                 << "#endif\n";
            *ctx.nodeBody += code.str();
        }
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "Color"), p + "_color");
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "Normal"), p + "_normal");
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "Roughness"), p + "_roughness");
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "Metallic"), p + "_metallic");
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "AO"), p + "_ao");
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "Resolved"), p + "_resolved");
        ctx.tangentNormals.Insert(PortKey(node.Id, "Normal"));
        return;
    }
    if (!def->SourceFile.empty() && std::find(ctx.result.Includes.begin(), ctx.result.Includes.end(),
                                             def->SourceFile) == ctx.result.Includes.end())
        ctx.result.Includes.push_back(def->SourceFile);

    if (typeId == "EngineInput")
    {
        for (const auto& port : def->Overloads[0].Outputs)
        {
            if (const auto expr = GetEngineInputExpr(port.Name, vertexStage))
            {
                ctx.portExprs.InsertOrAssign(PortKey(node.Id, port.Name), *expr);
                continue;
            }
            /* Only report a port the vertex path actually reads: EngineInput
               declares every output, and most graphs wire one or two. */
            if (!FindEdgeFrom(ctx.doc, node.Id, port.Name))
                continue;
            ctx.result.Errors.push_back({"ShaderGraph: engine input '" + port.Name +
                                             "' is not available in the vertex stage (node '" +
                                             node.Id + "' feeds Vertex Pos).",
                                         node.Id});
            ctx.portExprs.InsertOrAssign(PortKey(node.Id, port.Name), ZeroExpressionForType(port.GlslType));
        }
        return;
    }

    if (typeId == "SurfaceOutput" || typeId == "VertexOutput" || typeId == "Group" || typeId == "Comment")
        return;

    if (def->Overloads.empty())
        return;

    std::vector<std::string> argTypes;
    std::vector<std::string> argExprs;
    const SgNodeOverload* overload = nullptr;

    for (const auto& candidate : def->Overloads)
    {
        std::vector<std::string> trialTypes;
        std::vector<std::string> trialExprs;
        trialTypes.reserve(candidate.Inputs.size());
        trialExprs.reserve(candidate.Inputs.size());
        for (const auto& input : candidate.Inputs)
        {
            trialTypes.push_back(input.GraphType);
            trialExprs.push_back(GetInputForPort(ctx, node, input, vertexStage));
        }
        if (PickOverload(*def, trialTypes) == &candidate)
        {
            overload = &candidate;
            argTypes = std::move(trialTypes);
            argExprs = std::move(trialExprs);
            break;
        }
    }

    if (!overload)
    {
        ctx.result.Errors.push_back({"ShaderGraph: no matching overload for node '" + node.TypeId + "'.", node.Id});
        return;
    }

    const std::string prefix = ctx.prefix + SanitizeTemp(node.Id);
    std::ostringstream decl;

    if (overload->Outputs.size() == 1 && overload->Outputs[0].Name == "result" &&
        overload->Outputs[0].GlslType != "void")
    {
        const std::string temp = prefix + "_result";
        decl << overload->Outputs[0].GlslType << " " << temp << " = " << overload->FunctionName << "(";
        for (size_t i = 0; i < argExprs.size(); ++i)
        {
            if (i > 0)
                decl << ", ";
            decl << argExprs[i];
        }
        decl << ");\n";
        if (ctx.nodeBody)
            *ctx.nodeBody += decl.str();
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "result"), temp);
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, overload->Outputs[0].Name), temp);
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "value"), temp);
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, "out"), temp);
        if (overload->Outputs[0].GlslType == "vec4")
            ctx.portExprs.InsertOrAssign(PortKey(node.Id, "color"), temp);
        return;
    }

    for (const auto& output : overload->Outputs)
    {
        if (output.GlslType == "void")
            continue;
        decl << output.GlslType << " " << prefix << "_" << output.Name << ";\n";
    }
    decl << overload->FunctionName << "(";
    for (size_t i = 0; i < argExprs.size(); ++i)
    {
        if (i > 0)
            decl << ", ";
        decl << argExprs[i];
    }
    for (const auto& output : overload->Outputs)
    {
        if (!output.Name.empty() && output.Name != "result")
        {
            decl << ", " << prefix << "_" << output.Name;
        }
    }
    decl << ");\n";
    if (ctx.nodeBody)
        *ctx.nodeBody += decl.str();

    for (const auto& output : overload->Outputs)
    {
        if (output.Name.empty())
            continue;
        ctx.portExprs.InsertOrAssign(PortKey(node.Id, output.Name), prefix + "_" + output.Name);
    }
}

void CollectUpstream(const SgGraphDocument& doc, const std::string& nodeId, FlatSet<std::string>& live)
{
    if (!live.Insert(nodeId))
        return;
    for (const auto& edge : doc.Edges)
    {
        if (edge.TargetNodeId != nodeId)
            continue;
        if (IsPropertyName(doc, edge.SourceNodeId) || IsTextureName(doc, edge.SourceNodeId))
            continue;
        CollectUpstream(doc, edge.SourceNodeId, live);
    }
}

// The live nodes in dependency order. Of the nodes that are ready, the one whose id sorts first as text
// comes first ("n10" before "n9"), so the emitted text depends on the graph only.
std::vector<std::string> TopoSort(const SgGraphDocument& doc, const FlatSet<std::string>& live)
{
    FlatMap<std::string, int> indegree;
    FlatMap<std::string, std::vector<std::string>> adj;
    for (const auto& id : live)
        indegree.InsertOrAssign(id, 0);

    for (const auto& edge : doc.Edges)
    {
        if (!live.Contains(edge.TargetNodeId) || !live.Contains(edge.SourceNodeId))
            continue;
        if (IsPropertyName(doc, edge.SourceNodeId) || IsTextureName(doc, edge.SourceNodeId))
            continue;
        adj.GetOrInsert(edge.SourceNodeId).push_back(edge.TargetNodeId);
        ++indegree.GetOrInsert(edge.TargetNodeId);
    }

    FlatSet<std::string> ready;
    for (const auto& [id, deg] : indegree)
    {
        if (deg == 0)
            ready.Insert(id);
    }

    std::vector<std::string> order;
    while (!ready.Empty())
    {
        const std::string nodeId = *ready.begin();
        ready.Erase(nodeId);
        order.push_back(nodeId);
        const std::vector<std::string>* targets = adj.Find(nodeId);
        if (!targets)
            continue;
        for (const auto& next : *targets)
        {
            if (--indegree.GetOrInsert(next) == 0)
                ready.Insert(next);
        }
    }
    return order;
}

// Writes the surface field that an edge into the sink port feeds. A port with no edge keeps the
// DefaultSurfaceOutput value: the interpolated normal for Normal.
void EmitSinkInput(CompileContext& ctx, const SgGraphNode& sink, std::ostringstream& surfaceFn, const char* port,
                   const char* field, const char* glslType)
{
    const SgGraphEdge* edge = FindEdgeTo(ctx.doc, sink.Id, port);
    if (!edge)
        return;

    std::string expr = ResolveSourceExpr(ctx, *edge, glslType, false);
    if (std::string_view(port) == "Normal")
    {
        if (NormalInputUsesTangentSpace(ctx, *edge))
        {
            ctx.wiringNormalTs = true;
            ctx.variantDefines.push_back("HAS_TANGENT");
            expr = "normalize(sIn.TBN * " + expr + ")";
        }
        else
        {
            expr = "normalize(" + expr + ")";
        }
    }
    surfaceFn << "    o." << field << " = " << expr << ";\n";
}

} // namespace

SgCompileResult SgGraphCompiler::ValidateFunction(const SgMaterialFunction& function, const SgNodeLibraryIndex& library)
{
    SgCompileResult result;
    SgGraphDocument parent;
    std::string body;
    CompileContext context{parent, library, result, &body, {}, {}, {}, nullptr, {}, {}, {}, false, nullptr};
    SgGraphNode call;
    call.TypeId = function.Path.stem().string();
    call.Id = "preview";
    CompileFunctionCall(context, call, function, false);
    result.Success = result.Errors.empty();
    return result;
}

SgCompileResult SgGraphCompiler::Compile(const SgGraphDocument& doc, const SgNodeLibraryIndex& library)
{
    SgCompileResult result;
    result.Properties = doc.Properties;
    result.Textures = doc.Textures;
    result.VariantDefines = doc.VariantDefines;

    const SgGraphNode* surfaceSink = nullptr;
    for (const auto& node : doc.Nodes)
    {
        if (ResolveNodeTypeAlias(node.TypeId) == "SurfaceOutput")
            surfaceSink = &node;
    }
    const SgGraphNode* vertexSink = FindWiredVertexSink(doc);

    if (!surfaceSink)
    {
        result.Errors.push_back({"ShaderGraph: missing SurfaceOutput node.", std::string{}});
        result.Success = false;
        return result;
    }

    FlatSet<std::string> surfaceLive;
    CollectUpstream(doc, surfaceSink->Id, surfaceLive);

    FlatSet<std::string> vertexLive;
    if (vertexSink)
        CollectUpstream(doc, vertexSink->Id, vertexLive);

    FlatMap<uint32_t, std::string> propertyLaneOwners;
    std::string surfaceNodeBody;
    CompileContext surfaceCtx{doc, library, result, &surfaceNodeBody, {}, {}, {}, nullptr, {}, {}, {}, false,
                              &propertyLaneOwners};
    const auto surfaceOrder = TopoSort(doc, surfaceLive);
    for (const auto& nodeId : surfaceOrder)
    {
        if (const SgGraphNode* n = FindNode(doc, nodeId))
            CompileNodeInstance(surfaceCtx, *n, false);
    }

    std::ostringstream surfaceFn;
    surfaceFn << "#ifndef GE_STAGE_VERTEX\nSurfaceOutput EvaluateSurface(SurfaceInput sIn)\n{\n";
    EmitSurfaceFields(surfaceCtx, *surfaceSink, "o");
    surfaceFn << surfaceNodeBody;
    surfaceFn << "    return o;\n}\n#endif // !GE_STAGE_VERTEX\n";
    result.Body = surfaceFn.str();

    if (vertexSink)
    {
        std::string vertexNodeBody;
        CompileContext vertexCtx{doc, library, result, &vertexNodeBody, {}, {}, {}, nullptr, {}, {}, {}, false,
                                 &propertyLaneOwners};
        vertexCtx.visited.Clear();
        const auto vertexOrder = TopoSort(doc, vertexLive);
        for (const auto& nodeId : vertexOrder)
        {
            if (const SgGraphNode* n = FindNode(doc, nodeId))
                CompileNodeInstance(vertexCtx, *n, true);
        }

        /* One generated file serves both stages: the composer binds it as the
           vertex modifier too, and the vertex adapter has no SurfaceInput. */
        std::ostringstream vertexFn;
        vertexFn << "\n#ifdef GE_STAGE_VERTEX\nvec3 ModifyVertex(vec3 position, InstanceData inst)\n{\n";
        vertexFn << vertexNodeBody;
        const SgGraphEdge* offsetEdge = FindEdgeTo(doc, vertexSink->Id, kVertexOffsetPort);
        vertexFn << "    return position + " << ResolveSourceExpr(vertexCtx, *offsetEdge, "vec3", true) << ";\n";
        vertexFn << "}\n#endif // GE_STAGE_VERTEX\n";
        result.Body += vertexFn.str();
        result.VariantDefines.push_back(kVertexModifierDefine);
    }

    result.VariantDefines.insert(result.VariantDefines.end(), surfaceCtx.variantDefines.begin(),
                                 surfaceCtx.variantDefines.end());
    result.Success = result.Errors.empty();
    return result;
}

bool SgGraphCompiler::EmitsVertexModifier(const SgGraphDocument& doc)
{
    return FindWiredVertexSink(doc) != nullptr ||
           std::find(doc.VariantDefines.begin(), doc.VariantDefines.end(), kVertexModifierDefine) != doc.VariantDefines.end();
}

} // namespace GameEngine::ShaderGraph
