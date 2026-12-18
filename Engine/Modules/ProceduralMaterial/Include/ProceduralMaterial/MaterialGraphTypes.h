// Procedural material graph types adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Mathematics/ScalarExpression.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProceduralMaterial
{

enum class GraphPortType : uint8
{
    Value = 0,
    Color = 1,
};

enum class GraphParamKind : uint8
{
    Number = 0,
    Int,
    Bool,
    Choice,
    Color,
    Stops,
    Text,
};

struct GradientStop
{
    float32 Position = 0.0f;
    ColorLinear Color{0.0f, 0.0f, 0.0f, 1.0f};
};

struct GraphParamValue
{
    GraphParamKind Kind = GraphParamKind::Number;
    float32 NumberValue = 0.0f;
    int32 IntValue = 0;
    bool BoolValue = false;
    std::string ChoiceValue;
    std::string TextValue;
    ColorLinear ColorValue{0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<GradientStop> StopsValue;
};

struct GraphPortSpec
{
    std::string Name;
    GraphPortType Type = GraphPortType::Value;
    bool Required = false;
};

struct GraphParamSpec
{
    std::string Name;
    GraphParamKind Kind = GraphParamKind::Number;
    GraphParamValue DefaultValue;
    float32 MinValue = -1.0e6f;
    float32 MaxValue = 1.0e6f;
    std::vector<std::string> Choices;
};

struct GraphNodeSpec
{
    std::string Type;
    std::vector<GraphPortSpec> Inputs;
    std::vector<GraphPortSpec> Outputs;
    std::vector<GraphParamSpec> Params;
};

struct GraphNodeDesc
{
    uint32 Id = 0;
    std::string Type;
    float32 PosX = 0.0f;
    float32 PosY = 0.0f;
    FlatMap<std::string, GraphParamValue> Params;
};

struct GraphLink
{
    uint32 FromNode = 0;
    std::string FromPort;
    uint32 ToNode = 0;
    std::string ToPort;
};

struct MaterialBakeSettings
{
    ColorLinear BaseColor{1.0f, 1.0f, 1.0f, 1.0f};
    float32 Metallic = 0.0f;
    float32 Roughness = 0.5f;
    Mathematics::Vector3 Emissive{0.0f, 0.0f, 0.0f};
    float32 EmissiveStrength = 1.0f;
    float32 NormalScale = 1.0f;
    float32 OcclusionStrength = 1.0f;
    float32 Alpha = 1.0f;
    float32 AlphaCutoff = 0.5f;
    bool DoubleSided = false;
    Mathematics::Vector2 WorldSizeMeters{1.0f, 1.0f};
    float32 Parallax = 0.0f;
};

struct MaterialGraphDocument
{
    uint32 FormatVersion = 1u;
    std::string Name = "procedural";
    uint32 Size = 1024u;
    uint32 Seed = 1u;
    MaterialBakeSettings Material;
    std::vector<GraphNodeDesc> Nodes;
    std::vector<GraphLink> Links;
};

struct CompiledGraphNode
{
    uint32 Id = 0;
    std::string Type;
    FlatMap<std::string, GraphParamValue> Params;
    std::optional<Mathematics::ScalarExpression> Expression;
    // Resolved incoming links: inputPortName -> (sourceCompiledIndex, outputPortName)
    FlatMap<std::string, std::pair<uint32, std::string>> InputBindings;
};

struct CompiledMaterialGraph
{
    std::string Name;
    uint32 Size = 1024u;
    uint32 Seed = 1u;
    MaterialBakeSettings Material;
    std::vector<CompiledGraphNode> Nodes; // Topologically sorted
    int32 OutputNodeIndex = -1;
};

struct MaterialImageBuffer
{
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 Channels = 1; // 1 = Value, 4 = Linear RGBA
    std::vector<float32> Data;

    bool Empty() const { return Width == 0u || Height == 0u || Data.empty(); }

    static MaterialImageBuffer CreateValue(uint32 width, uint32 height, float32 fill = 0.0f);
    static MaterialImageBuffer CreateColor(uint32 width, uint32 height,
                                           ColorLinear fill = {0.0f, 0.0f, 0.0f, 1.0f});

    float32 SampleWrappedValue(float32 u, float32 v) const;
    ColorLinear SampleWrappedColor(float32 u, float32 v) const;
    float32 ValueAt(uint32 x, uint32 y) const;
    ColorLinear ColorAt(uint32 x, uint32 y) const;
};

} // namespace GameEngine::ProceduralMaterial
