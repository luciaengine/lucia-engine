#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace GameEngine::GodotImport
{

struct GodotBasisData
{
    // Row-major 3x3 floats as serialized by Godot Transform3D / Basis constructors.
    std::array<float, 9> Rows{1.0f, 0.0f, 0.0f,
                              0.0f, 1.0f, 0.0f,
                              0.0f, 0.0f, 1.0f};
};

struct GodotTransform3DData
{
    GodotBasisData Basis;
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
};

struct GodotExtResourceRef
{
    std::string Id;
};

struct GodotSubResourceRef
{
    std::string Id;
};

struct GodotValue
{
    enum class Kind : uint8_t
    {
        Null = 0,
        Bool,
        Int64,
        Float64,
        String,
        Vector2,
        Vector3,
        Vector4,
        Color,
        Quaternion,
        Basis,
        Transform3D,
        ExtResourceRef,
        SubResourceRef,
        Array,
        Dict,
    };

    using ArrayStorage = std::vector<GodotValue>;
    using DictStorage = std::vector<std::pair<std::string, GodotValue>>;

    Kind Type = Kind::Null;
    std::variant<
        std::monostate,
        bool,
        int64_t,
        double,
        std::string,
        Mathematics::Vector2,
        Mathematics::Vector3,
        Mathematics::Vector4,
        ColorSRGB,
        Mathematics::Quaternion,
        GodotBasisData,
        GodotTransform3DData,
        GodotExtResourceRef,
        GodotSubResourceRef,
        ArrayStorage,
        DictStorage> Data;

    static GodotValue MakeNull() { return GodotValue{}; }
    static GodotValue MakeBool(bool v) { GodotValue out; out.Type = Kind::Bool; out.Data = v; return out; }
    static GodotValue MakeInt(int64_t v) { GodotValue out; out.Type = Kind::Int64; out.Data = v; return out; }
    static GodotValue MakeFloat(double v) { GodotValue out; out.Type = Kind::Float64; out.Data = v; return out; }
    static GodotValue MakeString(std::string v) { GodotValue out; out.Type = Kind::String; out.Data = std::move(v); return out; }
    static GodotValue MakeVec2(const Mathematics::Vector2& v) { GodotValue out; out.Type = Kind::Vector2; out.Data = v; return out; }
    static GodotValue MakeVec3(const Mathematics::Vector3& v) { GodotValue out; out.Type = Kind::Vector3; out.Data = v; return out; }
    static GodotValue MakeVec4(const Mathematics::Vector4& v) { GodotValue out; out.Type = Kind::Vector4; out.Data = v; return out; }
    static GodotValue MakeColor(const ColorSRGB& c) { GodotValue out; out.Type = Kind::Color; out.Data = c; return out; }
    static GodotValue MakeQuat(const Mathematics::Quaternion& q) { GodotValue out; out.Type = Kind::Quaternion; out.Data = q; return out; }
    static GodotValue MakeBasis(const GodotBasisData& b) { GodotValue out; out.Type = Kind::Basis; out.Data = b; return out; }
    static GodotValue MakeTransform3D(const GodotTransform3DData& t) { GodotValue out; out.Type = Kind::Transform3D; out.Data = t; return out; }
    static GodotValue MakeExtRef(std::string id) { GodotValue out; out.Type = Kind::ExtResourceRef; out.Data = GodotExtResourceRef{std::move(id)}; return out; }
    static GodotValue MakeSubRef(std::string id) { GodotValue out; out.Type = Kind::SubResourceRef; out.Data = GodotSubResourceRef{std::move(id)}; return out; }
    static GodotValue MakeArray(ArrayStorage arr) { GodotValue out; out.Type = Kind::Array; out.Data = std::move(arr); return out; }
    static GodotValue MakeDict(DictStorage dict) { GodotValue out; out.Type = Kind::Dict; out.Data = std::move(dict); return out; }

    bool AsBool(bool fallback = false) const
    {
        if (Type == Kind::Bool) return std::get<bool>(Data);
        if (Type == Kind::Int64) return std::get<int64_t>(Data) != 0;
        return fallback;
    }

    int64_t AsInt(int64_t fallback = 0) const
    {
        if (Type == Kind::Int64) return std::get<int64_t>(Data);
        if (Type == Kind::Float64) return static_cast<int64_t>(std::get<double>(Data));
        return fallback;
    }

    double AsDouble(double fallback = 0.0) const
    {
        if (Type == Kind::Float64) return std::get<double>(Data);
        if (Type == Kind::Int64) return static_cast<double>(std::get<int64_t>(Data));
        return fallback;
    }

    float AsFloat(float fallback = 0.0f) const
    {
        return static_cast<float>(AsDouble(static_cast<double>(fallback)));
    }

    const std::string* TryString() const { return Type == Kind::String ? &std::get<std::string>(Data) : nullptr; }
    const Mathematics::Vector2* TryVec2() const { return Type == Kind::Vector2 ? &std::get<Mathematics::Vector2>(Data) : nullptr; }
    const Mathematics::Vector3* TryVec3() const { return Type == Kind::Vector3 ? &std::get<Mathematics::Vector3>(Data) : nullptr; }
    const Mathematics::Vector4* TryVec4() const { return Type == Kind::Vector4 ? &std::get<Mathematics::Vector4>(Data) : nullptr; }
    const ColorSRGB* TryColor() const { return Type == Kind::Color ? &std::get<ColorSRGB>(Data) : nullptr; }
    const Mathematics::Quaternion* TryQuat() const { return Type == Kind::Quaternion ? &std::get<Mathematics::Quaternion>(Data) : nullptr; }
    const GodotBasisData* TryBasis() const { return Type == Kind::Basis ? &std::get<GodotBasisData>(Data) : nullptr; }
    const GodotTransform3DData* TryTransform3D() const { return Type == Kind::Transform3D ? &std::get<GodotTransform3DData>(Data) : nullptr; }
    const GodotExtResourceRef* TryExtRef() const { return Type == Kind::ExtResourceRef ? &std::get<GodotExtResourceRef>(Data) : nullptr; }
    const GodotSubResourceRef* TrySubRef() const { return Type == Kind::SubResourceRef ? &std::get<GodotSubResourceRef>(Data) : nullptr; }
    const ArrayStorage* TryArray() const { return Type == Kind::Array ? &std::get<ArrayStorage>(Data) : nullptr; }
    const DictStorage* TryDict() const { return Type == Kind::Dict ? &std::get<DictStorage>(Data) : nullptr; }
};

using GodotPropertyMap = FlatMap<std::string, GodotValue>;

struct GodotExtResource
{
    std::string Id;
    std::string Type;
    std::string Uid;
    std::string Path;
};

struct GodotSubResource
{
    std::string Id;
    std::string Type;
    GodotPropertyMap Properties;
};

struct GodotNode
{
    std::string Name;
    std::string Type;
    std::string Parent;
    bool HasParent = false;
    std::string InstanceExtId;
    int32_t Index = -1;
    GodotPropertyMap Properties;
};

struct GodotSceneDocument
{
    std::filesystem::path SourcePath;
    std::string Uid;
    int32_t Format = 3;
    std::vector<GodotExtResource> ExtResources;
    std::vector<GodotSubResource> SubResources;
    std::vector<GodotNode> Nodes;
};

struct GodotResourceDocument
{
    std::filesystem::path SourcePath;
    std::string Type;
    std::string Uid;
    int32_t Format = 3;
    std::vector<GodotExtResource> ExtResources;
    std::vector<GodotSubResource> SubResources;
    GodotPropertyMap Properties;
};

struct GodotProjectInfo
{
    std::filesystem::path ProjectRoot;
    std::string Name;
    std::string MainSceneResPath;
    ColorLinear DefaultClearColor{0.3f, 0.3f, 0.3f, 1.0f};
    std::vector<std::filesystem::path> SceneFiles;
    FlatMap<std::string, std::string> UidToResPath;
};

struct GodotImportOptions
{
    // Target project's Assets/ root directory where assets are staged/written.
    std::filesystem::path StageAssetsRoot;
    // Relative subdirectory under Assets/ (e.g. "GodotImport/MyProject").
    std::string RelativeDestination = "GodotImport";
    // When false, omits physics body and collider components.
    bool ImportColliders = true;
};

struct GodotSceneImportResult
{
    std::filesystem::path SourceScenePath;
    std::filesystem::path OutputScenePath;
    std::string RelativeScenePath;
    size_t EntityCount = 0;
    size_t SubScenesExpanded = 0;
    size_t MeshEntities = 0;
    size_t LightEntities = 0;
    size_t CameraEntities = 0;
    size_t ColliderEntities = 0;
    size_t AnimatorEntities = 0;
    size_t AudioEntities = 0;
    size_t ParticleEntities = 0;
};

struct GodotImportReport
{
    std::vector<GodotSceneImportResult> Scenes;
    std::vector<std::filesystem::path> EmittedFiles;
    size_t MaterialsEmitted = 0;
    size_t TexturesEmitted = 0;
    size_t ModelsEmitted = 0;
    size_t AnimationsEmitted = 0;
    size_t AudioFilesEmitted = 0;
    size_t ParticleStacksEmitted = 0;
    std::vector<std::string> Warnings;
    std::vector<std::string> Errors;
};

} // namespace GameEngine::GodotImport
