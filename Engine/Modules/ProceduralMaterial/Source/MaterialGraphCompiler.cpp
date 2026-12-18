// Procedural material graph compiler adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "ProceduralMaterial/MaterialGraphCompiler.h"

#include "Types/FlatMap.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <deque>

namespace GameEngine::ProceduralMaterial
{
namespace
{

GraphParamSpec NumParam(std::string name, float32 def, float32 minV, float32 maxV)
{
    GraphParamSpec p;
    p.Name = std::move(name);
    p.Kind = GraphParamKind::Number;
    p.DefaultValue.Kind = GraphParamKind::Number;
    p.DefaultValue.NumberValue = def;
    p.MinValue = minV;
    p.MaxValue = maxV;
    return p;
}

GraphParamSpec IntParam(std::string name, int32 def, int32 minV, int32 maxV)
{
    GraphParamSpec p;
    p.Name = std::move(name);
    p.Kind = GraphParamKind::Int;
    p.DefaultValue.Kind = GraphParamKind::Int;
    p.DefaultValue.IntValue = def;
    p.MinValue = static_cast<float32>(minV);
    p.MaxValue = static_cast<float32>(maxV);
    return p;
}

GraphParamSpec ChoiceParam(std::string name, std::string def, std::vector<std::string> choices)
{
    GraphParamSpec p;
    p.Name = std::move(name);
    p.Kind = GraphParamKind::Choice;
    p.DefaultValue.Kind = GraphParamKind::Choice;
    p.DefaultValue.ChoiceValue = std::move(def);
    p.Choices = std::move(choices);
    return p;
}

GraphParamSpec ColorParam(std::string name, ColorLinear def)
{
    GraphParamSpec p;
    p.Name = std::move(name);
    p.Kind = GraphParamKind::Color;
    p.DefaultValue.Kind = GraphParamKind::Color;
    p.DefaultValue.ColorValue = def;
    return p;
}

GraphParamSpec TextParam(std::string name, std::string defaultValue)
{
    GraphParamSpec param;
    param.Name = std::move(name);
    param.Kind = GraphParamKind::Text;
    param.DefaultValue.Kind = GraphParamKind::Text;
    param.DefaultValue.TextValue = std::move(defaultValue);
    return param;
}

ColorLinear ReadJsonColor(const nlohmann::json& j)
{
    return ColorLinear(
        j[0].get<float32>(),
        j[1].get<float32>(),
        j[2].get<float32>(),
        j.size() > 3u ? j[3].get<float32>() : 1.0f);
}

GraphParamSpec StopsParam(std::string name)
{
    GraphParamSpec p;
    p.Name = std::move(name);
    p.Kind = GraphParamKind::Stops;
    p.DefaultValue.Kind = GraphParamKind::Stops;
    p.DefaultValue.StopsValue = {
        GradientStop{0.0f, {0.0f, 0.0f, 0.0f, 1.0f}},
        GradientStop{1.0f, {1.0f, 1.0f, 1.0f, 1.0f}},
    };
    return p;
}

std::vector<GraphNodeSpec> BuildNodeLibrary()
{
    std::vector<GraphNodeSpec> lib;

    // Generators
    lib.push_back(GraphNodeSpec{"expression", {}, {{"out", GraphPortType::Value, false},
                                                   {"du", GraphPortType::Value, false},
                                                   {"dv", GraphPortType::Value, false}},
                                {TextParam("formula", "u * v")}});
    lib.push_back(GraphNodeSpec{"uniform", {}, {{"out", GraphPortType::Color, false}},
                                {ColorParam("color", {1.0f, 1.0f, 1.0f, 1.0f})}});
    lib.push_back(GraphNodeSpec{"perlin", {}, {{"out", GraphPortType::Value, false}},
                                {IntParam("cells", 4, 1, 256)}});
    lib.push_back(GraphNodeSpec{"fbm", {}, {{"out", GraphPortType::Value, false}},
                                {IntParam("cells", 4, 1, 256), IntParam("octaves", 4, 1, 10),
                                 NumParam("gain", 0.5f, 0.05f, 0.95f)}});
    lib.push_back(GraphNodeSpec{"voronoi", {}, {{"out", GraphPortType::Value, false}},
                                {IntParam("cells", 6, 1, 256),
                                 ChoiceParam("mode", "f1", {"f1", "edges", "random"})}});
    lib.push_back(GraphNodeSpec{"white", {}, {{"out", GraphPortType::Value, false}}, {}});
    lib.push_back(GraphNodeSpec{"gradient", {}, {{"out", GraphPortType::Value, false}},
                                {NumParam("angle", 0.0f, -360.0f, 360.0f),
                                 IntParam("repeats", 1, 1, 64),
                                 ChoiceParam("wave", "triangle", {"triangle", "sine"})}});
    lib.push_back(GraphNodeSpec{"radial", {}, {{"out", GraphPortType::Value, false}},
                                {NumParam("x", 0.5f, 0.0f, 1.0f), NumParam("y", 0.5f, 0.0f, 1.0f),
                                 NumParam("radius", 0.5f, 0.01f, 2.0f)}});
    lib.push_back(GraphNodeSpec{"bricks", {},
                                {{"value", GraphPortType::Value, false},
                                 {"mask", GraphPortType::Value, false}},
                                {IntParam("columns", 4, 1, 64), IntParam("rows", 8, 1, 64),
                                 NumParam("mortar", 0.05f, 0.0f, 0.45f),
                                 NumParam("offset", 0.5f, 0.0f, 1.0f),
                                 NumParam("variation", 0.25f, 0.0f, 1.0f),
                                 NumParam("mortarValue", 0.1f, 0.0f, 1.0f)}});
    lib.push_back(GraphNodeSpec{"checker", {}, {{"out", GraphPortType::Value, false}},
                                {IntParam("columns", 4, 1, 128), IntParam("rows", 4, 1, 128),
                                 NumParam("softness", 0.0f, 0.0f, 0.5f)}});
    lib.push_back(GraphNodeSpec{"circle", {}, {{"out", GraphPortType::Value, false}},
                                {NumParam("x", 0.5f, 0.0f, 1.0f), NumParam("y", 0.5f, 0.0f, 1.0f),
                                 NumParam("radius", 0.35f, 0.01f, 1.0f),
                                 NumParam("softness", 0.02f, 0.0f, 0.5f)}});
    lib.push_back(GraphNodeSpec{"polygon", {}, {{"out", GraphPortType::Value, false}},
                                {NumParam("x", 0.5f, 0.0f, 1.0f), NumParam("y", 0.5f, 0.0f, 1.0f),
                                 NumParam("radius", 0.35f, 0.01f, 1.0f), IntParam("sides", 6, 3, 16),
                                 NumParam("rotation", 0.0f, -360.0f, 360.0f),
                                 NumParam("softness", 0.02f, 0.0f, 0.5f)}});

    // 7 Filters
    lib.push_back(GraphNodeSpec{"levels", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("inLow", 0.0f, 0.0f, 1.0f),
                                 NumParam("inHigh", 1.0f, 0.0f, 1.0f),
                                 NumParam("gamma", 1.0f, 0.05f, 8.0f),
                                 NumParam("outLow", 0.0f, 0.0f, 1.0f),
                                 NumParam("outHigh", 1.0f, 0.0f, 1.0f)}});
    lib.push_back(GraphNodeSpec{"invert", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Color, false}}, {}});
    lib.push_back(GraphNodeSpec{"blur", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("radius", 4.0f, 0.0f, 128.0f)}});
    lib.push_back(GraphNodeSpec{"warp",
                                {{"in", GraphPortType::Color, true}, {"map", GraphPortType::Color, false}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("strength", 0.05f, -1.0f, 1.0f)}});
    lib.push_back(GraphNodeSpec{"transform", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("offsetX", 0.0f, -10.0f, 10.0f),
                                 NumParam("offsetY", 0.0f, -10.0f, 10.0f),
                                 NumParam("scaleX", 1.0f, 0.05f, 32.0f),
                                 NumParam("scaleY", 1.0f, 0.05f, 32.0f),
                                 NumParam("rotate", 0.0f, -360.0f, 360.0f)}});
    lib.push_back(GraphNodeSpec{"normal_from_height", {{"height", GraphPortType::Value, true}},
                                {{"normal", GraphPortType::Color, false}},
                                {NumParam("strength", 2.0f, 0.0f, 32.0f)}});
    lib.push_back(GraphNodeSpec{"ambient_occlusion", {{"height", GraphPortType::Value, true}},
                                {{"out", GraphPortType::Value, false}},
                                {NumParam("radius", 8.0f, 1.0f, 64.0f),
                                 NumParam("strength", 1.0f, 0.0f, 4.0f)}});

    // 5 Color
    lib.push_back(GraphNodeSpec{"ramp", {{"in", GraphPortType::Value, true}},
                                {{"out", GraphPortType::Color, false}}, {StopsParam("stops")}});
    lib.push_back(GraphNodeSpec{"hsv", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("hue", 0.0f, -1.0f, 1.0f),
                                 NumParam("saturation", 1.0f, 0.0f, 4.0f),
                                 NumParam("brightness", 1.0f, 0.0f, 4.0f)}});
    lib.push_back(GraphNodeSpec{"grayscale", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Value, false}}, {}});
    lib.push_back(GraphNodeSpec{"split", {{"in", GraphPortType::Color, true}},
                                {{"r", GraphPortType::Value, false},
                                 {"g", GraphPortType::Value, false},
                                 {"b", GraphPortType::Value, false},
                                 {"a", GraphPortType::Value, false}},
                                {}});
    lib.push_back(GraphNodeSpec{"combine",
                                {{"r", GraphPortType::Value, false},
                                 {"g", GraphPortType::Value, false},
                                 {"b", GraphPortType::Value, false},
                                 {"a", GraphPortType::Value, false}},
                                {{"out", GraphPortType::Color, false}}, {}});

    // 4 Math & Blend
    lib.push_back(GraphNodeSpec{"blend",
                                {{"a", GraphPortType::Color, true},
                                 {"b", GraphPortType::Color, true},
                                 {"mask", GraphPortType::Value, false}},
                                {{"out", GraphPortType::Color, false}},
                                {ChoiceParam("mode", "normal",
                                             {"normal", "multiply", "add", "subtract", "overlay",
                                              "screen", "min", "max"}),
                                 NumParam("opacity", 1.0f, 0.0f, 1.0f)}});
    lib.push_back(GraphNodeSpec{"math",
                                {{"a", GraphPortType::Color, true},
                                 {"b", GraphPortType::Color, false}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("b", 1.0f, -1000.0f, 1000.0f),
                                 ChoiceParam("op", "multiply",
                                             {"add", "subtract", "multiply", "divide", "min", "max",
                                              "power", "modulo", "abs", "sine"})}});
    lib.push_back(GraphNodeSpec{"clamp", {{"in", GraphPortType::Color, true}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("min", 0.0f, -100.0f, 100.0f),
                                 NumParam("max", 1.0f, -100.0f, 100.0f)}});
    lib.push_back(GraphNodeSpec{"mix",
                                {{"a", GraphPortType::Color, true},
                                 {"b", GraphPortType::Color, true},
                                 {"t", GraphPortType::Value, false}},
                                {{"out", GraphPortType::Color, false}},
                                {NumParam("factor", 0.5f, 0.0f, 1.0f)}});

    // 1 Output
    lib.push_back(GraphNodeSpec{"output",
                                {{"baseColor", GraphPortType::Color, false},
                                 {"normal", GraphPortType::Color, false},
                                 {"metallic", GraphPortType::Value, false},
                                 {"roughness", GraphPortType::Value, false},
                                 {"occlusion", GraphPortType::Value, false},
                                 {"height", GraphPortType::Value, false},
                                 {"emissive", GraphPortType::Color, false}},
                                {},
                                {}});
    return lib;
}

const GraphParamSpec* FindParamSpec(const GraphNodeSpec& spec, std::string_view name)
{
    for (const GraphParamSpec& p : spec.Params)
    {
        if (p.Name == name)
            return &p;
    }
    return nullptr;
}

const GraphPortSpec* FindPortSpec(std::span<const GraphPortSpec> ports, std::string_view name)
{
    for (const GraphPortSpec& p : ports)
    {
        if (p.Name == name)
            return &p;
    }
    return nullptr;
}

bool ValidateParamValue(const GraphParamSpec& spec, const GraphParamValue& value,
                        std::string& outError)
{
    if (value.Kind != spec.Kind)
    {
        outError = "Parameter '" + spec.Name + "' has wrong type";
        return false;
    }
    if (spec.Kind == GraphParamKind::Number)
    {
        if (!std::isfinite(value.NumberValue) || value.NumberValue < spec.MinValue ||
            value.NumberValue > spec.MaxValue)
        {
            outError = "Parameter '" + spec.Name + "' is out of range";
            return false;
        }
    }
    else if (spec.Kind == GraphParamKind::Int)
    {
        if (static_cast<float32>(value.IntValue) < spec.MinValue ||
            static_cast<float32>(value.IntValue) > spec.MaxValue)
        {
            outError = "Parameter '" + spec.Name + "' integer is out of range";
            return false;
        }
    }
    else if (spec.Kind == GraphParamKind::Choice)
    {
        if (std::find(spec.Choices.begin(), spec.Choices.end(), value.ChoiceValue) ==
            spec.Choices.end())
        {
            outError = "Parameter '" + spec.Name + "' has unknown choice '" + value.ChoiceValue + "'";
            return false;
        }
    }
    return true;
}

} // namespace

std::span<const GraphNodeSpec> GetMaterialNodeLibrary()
{
    static const std::vector<GraphNodeSpec> kLibrary = BuildNodeLibrary();
    return kLibrary;
}

const GraphNodeSpec* FindMaterialNodeSpec(std::string_view type)
{
    for (const GraphNodeSpec& spec : GetMaterialNodeLibrary())
    {
        if (spec.Type == type)
            return &spec;
    }
    return nullptr;
}

bool ParseMaterialGraphJson(std::string_view jsonText, MaterialGraphDocument& outDoc,
                            std::string& outError)
{
    nlohmann::json root = nlohmann::json::parse(jsonText, nullptr, false);
    if (root.is_discarded() || !root.is_object())
    {
        outError = "Invalid JSON object";
        return false;
    }

    MaterialGraphDocument doc;
    doc.FormatVersion = root.value("format", 1u);
    if (doc.FormatVersion != 1u)
    {
        outError = "Unsupported matgraph format version";
        return false;
    }
    doc.Name = root.value("name", std::string("procedural"));
    doc.Size = root.value("size", 1024u);
    doc.Seed = root.value("seed", 1u);

    if (root.contains("material") && root["material"].is_object())
    {
        const auto& m = root["material"];
        if (m.contains("baseColor") && m["baseColor"].is_array() && m["baseColor"].size() >= 3u)
            doc.Material.BaseColor = ReadJsonColor(m["baseColor"]);
        doc.Material.Metallic = m.value("metallic", 0.0f);
        doc.Material.Roughness = m.value("roughness", 0.5f);
        if (m.contains("emissive") && m["emissive"].is_array() && m["emissive"].size() >= 3u)
        {
            doc.Material.Emissive = Mathematics::Vector3(
                m["emissive"][0].get<float32>(),
                m["emissive"][1].get<float32>(),
                m["emissive"][2].get<float32>());
        }
        doc.Material.EmissiveStrength = m.value("emissiveStrength", 1.0f);
        doc.Material.NormalScale = m.value("normalScale", 1.0f);
        doc.Material.OcclusionStrength = m.value("occlusionStrength", 1.0f);
        doc.Material.Alpha = m.value("alpha", 1.0f);
        doc.Material.AlphaCutoff = m.value("alphaCutoff", 0.5f);
        doc.Material.DoubleSided = m.value("doubleSided", false);
        if (m.contains("size") && m["size"].is_array() && m["size"].size() >= 2u)
        {
            doc.Material.WorldSizeMeters = Mathematics::Vector2(
                m["size"][0].get<float32>(),
                m["size"][1].get<float32>());
        }
        doc.Material.Parallax = m.value("parallax", 0.0f);
    }

    if (!root.contains("nodes") || !root["nodes"].is_array())
    {
        outError = "Graph is missing 'nodes' array";
        return false;
    }

    for (const auto& jnode : root["nodes"])
    {
        if (!jnode.is_object() || !jnode.contains("id") || !jnode.contains("type"))
        {
            outError = "Node missing 'id' or 'type'";
            return false;
        }
        GraphNodeDesc node;
        node.Id = jnode["id"].get<uint32>();
        node.Type = jnode["type"].get<std::string>();
        if (jnode.contains("at") && jnode["at"].is_array() && jnode["at"].size() >= 2u)
        {
            node.PosX = jnode["at"][0].get<float32>();
            node.PosY = jnode["at"][1].get<float32>();
        }
        const GraphNodeSpec* spec = FindMaterialNodeSpec(node.Type);
        if (spec == nullptr)
        {
            outError = "Unknown node type '" + node.Type + "'";
            return false;
        }

        if (jnode.contains("params") && jnode["params"].is_object())
        {
            for (const auto& [pname, pval] : jnode["params"].items())
            {
                const GraphParamSpec* pspec = FindParamSpec(*spec, pname);
                if (pspec == nullptr)
                {
                    outError = "Unknown parameter '" + pname + "' on node '" + node.Type + "'";
                    return false;
                }
                GraphParamValue parsed;
                parsed.Kind = pspec->Kind;
                switch (pspec->Kind)
                {
                case GraphParamKind::Number:
                    if (!pval.is_number())
                    {
                        outError = "Expected number for '" + pname + "'";
                        return false;
                    }
                    parsed.NumberValue = pval.get<float32>();
                    break;
                case GraphParamKind::Int:
                    if (!pval.is_number_integer())
                    {
                        outError = "Expected integer for '" + pname + "'";
                        return false;
                    }
                    parsed.IntValue = pval.get<int32>();
                    break;
                case GraphParamKind::Bool:
                    if (!pval.is_boolean())
                    {
                        outError = "Expected boolean for '" + pname + "'";
                        return false;
                    }
                    parsed.BoolValue = pval.get<bool>();
                    break;
                case GraphParamKind::Choice:
                    if (!pval.is_string())
                    {
                        outError = "Expected string choice for '" + pname + "'";
                        return false;
                    }
                    parsed.ChoiceValue = pval.get<std::string>();
                    break;
                case GraphParamKind::Text:
                    if (!pval.is_string())
                    {
                        outError = "Expected text for '" + pname + "'";
                        return false;
                    }
                    parsed.TextValue = pval.get<std::string>();
                    break;
                case GraphParamKind::Color:
                    if (!pval.is_array() || pval.size() < 3u)
                    {
                        outError = "Expected RGBA array for '" + pname + "'";
                        return false;
                    }
                    parsed.ColorValue = ReadJsonColor(pval);
                    break;
                case GraphParamKind::Stops:
                    if (!pval.is_array() || pval.empty())
                    {
                        outError = "Expected non-empty stops array for '" + pname + "'";
                        return false;
                    }
                    for (const auto& s : pval)
                    {
                        GradientStop stop;
                        stop.Position = s.value("pos", s.value("position", 0.0f));
                        if (s.contains("color") && s["color"].is_array() && s["color"].size() >= 3u)
                            stop.Color = ReadJsonColor(s["color"]);
                        parsed.StopsValue.push_back(stop);
                    }
                    break;
                }
                node.Params.InsertOrAssign(pname, std::move(parsed));
            }
        }
        doc.Nodes.push_back(std::move(node));
    }

    if (root.contains("links"))
    {
        if (!root["links"].is_array())
        {
            outError = "'links' must be an array";
            return false;
        }
        for (const auto& jlink : root["links"])
        {
            if (!jlink.is_object() || !jlink.contains("from") || !jlink.contains("to"))
            {
                outError = "Link missing 'from' or 'to'";
                return false;
            }
            GraphLink link;
            link.FromNode = jlink["from"].get<uint32>();
            link.FromPort = jlink.value("out", std::string("out"));
            link.ToNode = jlink["to"].get<uint32>();
            link.ToPort = jlink.value("in", std::string("in"));
            doc.Links.push_back(std::move(link));
        }
    }

    outDoc = std::move(doc);
    return true;
}

bool CompileMaterialGraph(const MaterialGraphDocument& doc, CompiledMaterialGraph& outCompiled,
                          std::string& outError)
{
    if (doc.Size < 8u || doc.Size > 4096u)
    {
        outError = "Material graph size must be within [8, 4096]";
        return false;
    }

    FlatMap<uint32, uint32> idToDocIdx;
    for (uint32 i = 0; i < static_cast<uint32>(doc.Nodes.size()); ++i)
    {
        if (idToDocIdx.Contains(doc.Nodes[i].Id))
        {
            outError = "Duplicate node id " + std::to_string(doc.Nodes[i].Id);
            return false;
        }
        idToDocIdx.InsertOrAssign(doc.Nodes[i].Id, i);
    }

    const size_t n = doc.Nodes.size();
    std::vector<std::vector<uint32>> adj(n);
    std::vector<uint32> inDegree(n, 0u);
    std::vector<FlatMap<std::string, std::pair<uint32, std::string>>> incomingByDocIdx(n);

    // Validate nodes & fill default params.
    std::vector<FlatMap<std::string, GraphParamValue>> resolvedParams(n);
    for (size_t i = 0; i < n; ++i)
    {
        const GraphNodeDesc& node = doc.Nodes[i];
        const GraphNodeSpec* spec = FindMaterialNodeSpec(node.Type);
        if (spec == nullptr)
        {
            outError = "Unknown node type '" + node.Type + "'";
            return false;
        }
        for (const GraphParamSpec& pspec : spec->Params)
            resolvedParams[i].InsertOrAssign(pspec.Name, pspec.DefaultValue);

        for (const auto& [pname, pval] : node.Params)
        {
            const GraphParamSpec* pspec = FindParamSpec(*spec, pname);
            if (pspec == nullptr)
            {
                outError = "Unknown parameter '" + pname + "' on node '" + node.Type + "'";
                return false;
            }
            if (!ValidateParamValue(*pspec, pval, outError))
                return false;
            resolvedParams[i].InsertOrAssign(pname, pval);
        }
    }

    // Validate links & build DAG.
    for (const GraphLink& link : doc.Links)
    {
        const uint32* fromIdxPtr = idToDocIdx.Find(link.FromNode);
        const uint32* toIdxPtr = idToDocIdx.Find(link.ToNode);
        if (fromIdxPtr == nullptr || toIdxPtr == nullptr)
        {
            outError = "Link references unknown node id";
            return false;
        }
        const uint32 fromIdx = *fromIdxPtr;
        const uint32 toIdx = *toIdxPtr;
        const GraphNodeSpec* fromSpec = FindMaterialNodeSpec(doc.Nodes[fromIdx].Type);
        const GraphNodeSpec* toSpec = FindMaterialNodeSpec(doc.Nodes[toIdx].Type);
        if (FindPortSpec(fromSpec->Outputs, link.FromPort) == nullptr)
        {
            outError = "Unknown output port '" + link.FromPort + "' on '" + fromSpec->Type + "'";
            return false;
        }
        if (FindPortSpec(toSpec->Inputs, link.ToPort) == nullptr)
        {
            outError = "Unknown input port '" + link.ToPort + "' on '" + toSpec->Type + "'";
            return false;
        }
        if (incomingByDocIdx[toIdx].Contains(link.ToPort))
        {
            outError = "Multiple links connected to input '" + link.ToPort + "'";
            return false;
        }

        incomingByDocIdx[toIdx].InsertOrAssign(link.ToPort, std::make_pair(fromIdx, link.FromPort));
        adj[fromIdx].push_back(toIdx);
        ++inDegree[toIdx];
    }

    // Check required inputs.
    for (size_t i = 0; i < n; ++i)
    {
        const GraphNodeSpec* spec = FindMaterialNodeSpec(doc.Nodes[i].Type);
        for (const GraphPortSpec& input : spec->Inputs)
        {
            if (input.Required && !incomingByDocIdx[i].Contains(input.Name))
            {
                outError = "Missing required input '" + input.Name + "' on node '" + spec->Type + "'";
                return false;
            }
        }
    }

    // Kahn topological sort.
    std::deque<uint32> ready;
    for (uint32 i = 0; i < n; ++i)
    {
        if (inDegree[i] == 0u)
            ready.push_back(i);
    }

    std::vector<uint32> topoOrder;
    topoOrder.reserve(n);
    while (!ready.empty())
    {
        const uint32 cur = ready.front();
        ready.pop_front();
        topoOrder.push_back(cur);
        for (uint32 next : adj[cur])
        {
            if (--inDegree[next] == 0u)
                ready.push_back(next);
        }
    }

    if (topoOrder.size() != n)
    {
        outError = "Cycle detected in material graph";
        return false;
    }

    std::vector<uint32> docToCompiled(n, 0u);
    for (uint32 c = 0; c < static_cast<uint32>(topoOrder.size()); ++c)
        docToCompiled[topoOrder[c]] = c;

    CompiledMaterialGraph compiled;
    compiled.Name = doc.Name;
    compiled.Size = doc.Size;
    compiled.Seed = doc.Seed;
    compiled.Material = doc.Material;
    compiled.Nodes.reserve(n);

    for (uint32 c = 0; c < static_cast<uint32>(topoOrder.size()); ++c)
    {
        const uint32 d = topoOrder[c];
        CompiledGraphNode cnode;
        cnode.Id = doc.Nodes[d].Id;
        cnode.Type = doc.Nodes[d].Type;
        cnode.Params = std::move(resolvedParams[d]);
        if (cnode.Type == "expression")
        {
            cnode.Expression = Mathematics::ScalarExpression::Parse(cnode.Params.Find("formula")->TextValue, outError);
            if (!cnode.Expression)
            {
                outError = "Expression node " + std::to_string(cnode.Id) + ": " + outError;
                return false;
            }
        }
        for (const auto& [inPort, srcPair] : incomingByDocIdx[d])
        {
            cnode.InputBindings.InsertOrAssign(
                inPort, std::make_pair(docToCompiled[srcPair.first], srcPair.second));
        }
        if (cnode.Type == "output")
            compiled.OutputNodeIndex = static_cast<int32>(c);
        compiled.Nodes.push_back(std::move(cnode));
    }

    if (compiled.OutputNodeIndex < 0)
    {
        outError = "Material graph must contain an 'output' node";
        return false;
    }

    outCompiled = std::move(compiled);
    return true;
}

bool CompileMaterialGraphJson(std::string_view jsonText, CompiledMaterialGraph& outCompiled,
                              std::string& outError)
{
    MaterialGraphDocument doc;
    if (!ParseMaterialGraphJson(jsonText, doc, outError))
        return false;
    return CompileMaterialGraph(doc, outCompiled, outError);
}

} // namespace GameEngine::ProceduralMaterial
