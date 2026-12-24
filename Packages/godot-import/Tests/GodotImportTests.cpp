#include "GodotCoordinateConvert.h"
#include "GodotMaterialConverter.h"
#include "GodotProjectParser.h"
#include "GodotSceneConverter.h"
#include "GodotSceneParser.h"
#include "GodotValueParser.h"

#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/PostProcessEffects/HeightFogEffect.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "Scene/SceneAssetResolver.h"
#include "Scene/SceneIO.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace
{

using namespace GameEngine;
using namespace GameEngine::GodotImport;

class TempDirectory
{
public:
    explicit TempDirectory(const char* prefix)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Path = std::filesystem::temp_directory_path() / (std::string(prefix) + "-" + std::to_string(stamp));
        std::filesystem::create_directories(m_Path);
    }

    ~TempDirectory()
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Path, ec);
    }

    const std::filesystem::path& Path() const { return m_Path; }

private:
    std::filesystem::path m_Path;
};

void WriteTextFile(const std::filesystem::path& path, std::string_view text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open()) << "Failed to write " << path;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void WriteSolidPng(const std::filesystem::path& path, uint32_t w, uint32_t h,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u)
{
    std::filesystem::create_directories(path.parent_path());
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i)
    {
        rgba[i * 4u + 0u] = r;
        rgba[i * 4u + 1u] = g;
        rgba[i * 4u + 2u] = b;
        rgba[i * 4u + 3u] = a;
    }
    ASSERT_TRUE(Image::WritePngFile(path, rgba, w, h));
}

std::vector<uint8_t> ReadBinaryFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open())
        return {};
    const std::streamsize size = in.tellg();
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    return bytes;
}

class TestAssetResolver final : public Scene::ISceneAssetResolver
{
public:
    explicit TestAssetResolver(std::filesystem::path root) : m_Root(std::move(root)) {}

    std::filesystem::path GetAssetRoot() const override { return m_Root; }

    std::filesystem::path ResolveAssetPath(const std::filesystem::path& authoredPath) const override
    {
        if (authoredPath.is_absolute())
            return authoredPath;
        return (m_Root / authoredPath).lexically_normal();
    }

    GUID ResolveGuid(const GUID& guid) const override { return guid; }

    GUID GetOrCreateAssetGuid(const std::filesystem::path& absolutePath) override
    {
        const std::string key = PathToUtf8(absolutePath.lexically_normal());
        if (const GUID* existing = m_PathToGuid.Find(key))
            return *existing;
        const GUID guid = GUID::Derive(GUID::Null(), key);
        const AssetType type = GuessType(absolutePath);
        m_PathToGuid.InsertOrAssign(key, guid);
        m_GuidToEntry.InsertOrAssign(guid.ToString(), Entry{absolutePath.lexically_normal(), type});
        return guid;
    }

    bool TryGetPathAndType(const GUID& guid, std::filesystem::path& outPath, AssetType& outType) const override
    {
        if (const Entry* e = m_GuidToEntry.Find(guid.ToString()))
        {
            outPath = e->Path;
            outType = e->Type;
            return true;
        }
        return false;
    }

    bool TryGetGuidAndType(const std::filesystem::path& absolutePath, GUID& outGuid, AssetType& outType) const override
    {
        const std::string key = PathToUtf8(absolutePath.lexically_normal());
        if (const GUID* g = m_PathToGuid.Find(key))
        {
            outGuid = *g;
            outType = GuessType(absolutePath);
            return true;
        }
        return false;
    }

    std::vector<std::filesystem::path> GetSourceRoots() const override { return {m_Root}; }

private:
    struct Entry
    {
        std::filesystem::path Path;
        AssetType Type = AssetType::Unknown;
    };

    static AssetType GuessType(const std::filesystem::path& p)
    {
        const std::string ext = ToLowerAscii(p.extension().string());
        if (ext == ".material") return AssetType::Material;
        if (ext == ".obj" || ext == ".glb" || ext == ".gltf") return AssetType::Model;
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg") return AssetType::Texture;
        if (ext == ".scene") return AssetType::Scene;
        return AssetType::Unknown;
    }

    std::filesystem::path m_Root;
    FlatMap<std::string, GUID> m_PathToGuid;
    FlatMap<std::string, Entry> m_GuidToEntry;
};

} // namespace

TEST(GodotImport, ProjectParser_ParsesProjectGodotAndResolvesResAndUidPaths)
{
    TempDirectory tmp("godot-proj");
    WriteTextFile(tmp.Path() / "project.godot",
                  "; Engine configuration file.\n"
                  "config_version=5\n\n"
                  "[application]\n"
                  "config/name=\"Showcase Project\"\n"
                  "run/main_scene=\"res://scenes/main.tscn\"\n\n"
                  "[rendering]\n"
                  "environment/defaults/default_clear_color=Color(0.2, 0.3, 0.4, 1)\n");
    WriteTextFile(tmp.Path() / "scenes/main.tscn",
                  "[gd_scene format=3 uid=\"uid://main_scene_01\"]\n"
                  "[node name=\"Root\" type=\"Node3D\"]\n");
    WriteTextFile(tmp.Path() / "textures/brick.png.import",
                  "[remap]\n"
                  "uid=\"uid://brick_tex_99\"\n");
    WriteTextFile(tmp.Path() / "textures/brick.png", "placeholder");
    WriteTextFile(tmp.Path() / ".godot/hidden.tscn",
                  "[gd_scene format=3]\n[node name=\"Hidden\" type=\"Node3D\"]\n");

    GodotProjectInfo info;
    std::string err;
    ASSERT_TRUE(ParseGodotProject(tmp.Path() / "scenes/main.tscn", info, &err)) << err;
    EXPECT_EQ(info.Name, "Showcase Project");
    EXPECT_EQ(info.MainSceneResPath, "res://scenes/main.tscn");
    ASSERT_EQ(info.SceneFiles.size(), 1u);
    EXPECT_EQ(info.SceneFiles[0].filename(), "main.tscn");

    const auto resolvedMain = ResolveGodotResourcePath(info, "res://scenes/main.tscn");
    EXPECT_EQ(resolvedMain, (tmp.Path() / "scenes/main.tscn").lexically_normal());

    const auto resolvedUid = ResolveGodotResourcePath(info, "uid://brick_tex_99");
    EXPECT_EQ(resolvedUid, (tmp.Path() / "textures/brick.png").lexically_normal());

    const auto traversal = ResolveGodotResourcePath(info, "res://../../etc/passwd");
    EXPECT_TRUE(traversal.empty());
}

TEST(GodotImport, ValueParser_ParsesAllGodotVariantTypes)
{
    GodotValue val;
    ASSERT_TRUE(ParseGodotValue("Transform3D(0, 0, 1, 0, 1, 0, -1, 0, 0, 3.5, -2, 7.25)", val));
    const GodotTransform3DData* xf = val.TryTransform3D();
    ASSERT_NE(xf, nullptr);
    EXPECT_FLOAT_EQ(xf->Basis.Rows[2], 1.0f);
    EXPECT_FLOAT_EQ(xf->Basis.Rows[6], -1.0f);
    EXPECT_FLOAT_EQ(xf->Origin.x, 3.5f);
    EXPECT_FLOAT_EQ(xf->Origin.y, -2.0f);
    EXPECT_FLOAT_EQ(xf->Origin.z, 7.25f);

    ASSERT_TRUE(ParseGodotValue("Color(0.25, 0.5, 0.75, 0.8)", val));
    ASSERT_NE(val.TryColor(), nullptr);
    EXPECT_FLOAT_EQ(val.TryColor()->g, 0.5f);
    EXPECT_FLOAT_EQ(val.TryColor()->a, 0.8f);

    ASSERT_TRUE(ParseGodotValue("Quaternion(0.1, 0.2, 0.3, 0.9)", val));
    ASSERT_NE(val.TryQuat(), nullptr);
    EXPECT_FLOAT_EQ(val.TryQuat()->GetGLM().w, 0.9f);
    EXPECT_FLOAT_EQ(val.TryQuat()->GetGLM().x, 0.1f);

    ASSERT_TRUE(ParseGodotValue("ExtResource(\"1_abc\")", val));
    ASSERT_NE(val.TryExtRef(), nullptr);
    EXPECT_EQ(val.TryExtRef()->Id, "1_abc");

    ASSERT_TRUE(ParseGodotValue("ExtResource( 42 )", val));
    ASSERT_NE(val.TryExtRef(), nullptr);
    EXPECT_EQ(val.TryExtRef()->Id, "42");

    ASSERT_TRUE(ParseGodotValue("SubResource(\"StandardMaterial3D_xyz\")", val));
    ASSERT_NE(val.TrySubRef(), nullptr);
    EXPECT_EQ(val.TrySubRef()->Id, "StandardMaterial3D_xyz");

    ASSERT_TRUE(ParseGodotValue("{\"key\": [1, 2.5, \"hi\\nworld\", true]}", val));
    ASSERT_NE(val.TryDict(), nullptr);
    ASSERT_EQ(val.TryDict()->size(), 1u);
    const auto* arr = (*val.TryDict())[0].second.TryArray();
    ASSERT_NE(arr, nullptr);
    ASSERT_EQ(arr->size(), 4u);
    EXPECT_EQ((*arr)[0].AsInt(), 1);
    EXPECT_DOUBLE_EQ((*arr)[1].AsDouble(), 2.5);
    ASSERT_NE((*arr)[2].TryString(), nullptr);
    EXPECT_EQ(*(*arr)[2].TryString(), "hi\nworld");
    EXPECT_TRUE((*arr)[3].AsBool());

    ASSERT_TRUE(ParseGodotValue("SomeFutureType(1, \"skip\", (2, 3))", val));
    EXPECT_EQ(val.Type, GodotValue::Kind::Null);
}

TEST(GodotImport, SceneParser_ParsesTscnAndTresWithSubResourcesAndNodes)
{
    constexpr std::string_view kTscn = R"(
[gd_scene load_steps=3 format=3 uid="uid://demo123"]

[ext_resource type="Material" path="res://mat.tres" id="1_mat"]

[sub_resource type="BoxMesh" id="BoxMesh_1"]
size = Vector3(2, 3, 4)

[node name="Root" type="Node3D"]

[node name="Cube" type="MeshInstance3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2, 3)
mesh = SubResource("BoxMesh_1")
surface_material_override/0 = ExtResource("1_mat")
)";

    GodotSceneDocument doc;
    std::string err;
    ASSERT_TRUE(ParseGodotSceneText(kTscn, "test.tscn", doc, &err)) << err;
    EXPECT_EQ(doc.Uid, "uid://demo123");
    ASSERT_EQ(doc.ExtResources.size(), 1u);
    EXPECT_EQ(doc.ExtResources[0].Id, "1_mat");
    ASSERT_EQ(doc.SubResources.size(), 1u);
    EXPECT_EQ(doc.SubResources[0].Type, "BoxMesh");
    ASSERT_EQ(doc.Nodes.size(), 2u);
    EXPECT_FALSE(doc.Nodes[0].HasParent);
    EXPECT_TRUE(doc.Nodes[1].HasParent);
    EXPECT_EQ(doc.Nodes[1].Parent, ".");
    ASSERT_NE(doc.Nodes[1].Properties.Find("surface_material_override/0"), nullptr);
    EXPECT_EQ(doc.Nodes[1].Properties.Find("surface_material_override/0")->TryExtRef()->Id, "1_mat");
}

TEST(GodotImport, CoordinateConvert_RightToLeftTransformAndHierarchyComposition)
{
    // +90 deg yaw around +Y in Godot sends local -Z forward to -X.
    GodotTransform3DData a;
    a.Basis.Rows = {0.0f, 0.0f, 1.0f,
                    0.0f, 1.0f, 0.0f,
                    -1.0f, 0.0f, 0.0f};
    a.Origin = {2.0f, 3.0f, 5.0f};

    GodotTransform3DData b;
    b.Basis.Rows = {1.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, -1.0f,
                    0.0f, 1.0f, 0.0f};
    b.Origin = {1.0f, -1.0f, 4.0f};

    const ConvertedTransform la = ConvertGodotTransform(a);
    EXPECT_FLOAT_EQ(la.Position.x, 2.0f);
    EXPECT_FLOAT_EQ(la.Position.y, 3.0f);
    EXPECT_FLOAT_EQ(la.Position.z, -5.0f);

    // Camera/light local +Z in Lucia must point to (-1, 0, 0), matching Godot's -Z.
    const Mathematics::Vector3 luciaForward = la.Basis.Transform({0.0f, 0.0f, 1.0f});
    EXPECT_NEAR(luciaForward.x, -1.0f, 1.0e-5f);
    EXPECT_NEAR(luciaForward.y, 0.0f, 1.0e-5f);
    EXPECT_NEAR(luciaForward.z, 0.0f, 1.0e-5f);

    // Composition invariant: Convert(A * B) == Convert(A) * Convert(B).
    const GodotTransform3DData ab = MultiplyGodotTransform(a, b);
    const ConvertedTransform lab = ConvertGodotTransform(ab);
    const ConvertedTransform lb = ConvertGodotTransform(b);
    const Mathematics::Matrix3x3 composedBasis = la.Basis * lb.Basis;
    const Mathematics::Vector3 composedOrigin = la.Position + la.Basis.Transform(lb.Position);

    EXPECT_NEAR(lab.Position.x, composedOrigin.x, 1.0e-4f);
    EXPECT_NEAR(lab.Position.y, composedOrigin.y, 1.0e-4f);
    EXPECT_NEAR(lab.Position.z, composedOrigin.z, 1.0e-4f);
    for (int i = 0; i < 9; ++i)
        EXPECT_NEAR(lab.Basis.Data()[i], composedBasis.Data()[i], 1.0e-4f);

    // Negative scale decomposes cleanly with signed scale and proper rotation.
    GodotTransform3DData mirrored;
    mirrored.Basis.Rows = {-2.0f, 0.0f, 0.0f,
                           0.0f, 3.0f, 0.0f,
                           0.0f, 0.0f, 4.0f};
    const ConvertedTransform lm = ConvertGodotTransform(mirrored);
    EXPECT_TRUE(lm.IsDecomposable());
    Mathematics::Quaternion rot;
    Mathematics::Vector3 scale;
    lm.Decompose(rot, scale);
    EXPECT_NEAR(scale.x, -2.0f, 1.0e-5f);
    EXPECT_NEAR(scale.y, 3.0f, 1.0e-5f);
    EXPECT_NEAR(scale.z, 4.0f, 1.0e-5f);

    // glTF alignment: ApplyGltfAlignment(I) * diag(-1, 1, 1) == diag(1, 1, -1).
    const Mathematics::Matrix3x3 gltfMirror = Mathematics::Matrix3x3::FromRows(
        {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f});
    const Mathematics::Matrix3x3 combined = ApplyGltfAlignment(Mathematics::Matrix3x3::Identity()) * gltfMirror;
    const Mathematics::Vector3 mapped = combined.Transform({1.0f, 2.0f, 3.0f});
    EXPECT_NEAR(mapped.x, 1.0f, 1.0e-5f);
    EXPECT_NEAR(mapped.y, 2.0f, 1.0e-5f);
    EXPECT_NEAR(mapped.z, -3.0f, 1.0e-5f);
}

TEST(GodotImport, CoordinateConvert_ObjFlipAndWindingReversal)
{
    TempDirectory tmp("godot-obj");
    const auto src = tmp.Path() / "tri.obj";
    const auto dst = tmp.Path() / "tri_lh.obj";
    WriteTextFile(src,
                  "v 0 0 1\n"
                  "v 1 0 1\n"
                  "v 0 1 1\n"
                  "vn 0 0 1\n"
                  "f 1//1 2//1 3//1\n");
    ASSERT_TRUE(ConvertObjFileRightToLeft(src, dst));

    std::ifstream in(dst);
    std::string line;
    std::vector<Mathematics::Vector3> verts;
    Mathematics::Vector3 normal{};
    std::vector<int> face;
    while (std::getline(in, line))
    {
        std::istringstream ss(line);
        std::string tok;
        ss >> tok;
        if (tok == "v")
        {
            Mathematics::Vector3 v;
            ss >> v.x >> v.y >> v.z;
            verts.push_back(v);
        }
        else if (tok == "vn")
        {
            ss >> normal.x >> normal.y >> normal.z;
        }
        else if (tok == "f")
        {
            std::string fTok;
            while (ss >> fTok)
                face.push_back(std::stoi(fTok.substr(0, fTok.find('/'))) - 1);
        }
    }
    ASSERT_EQ(verts.size(), 3u);
    ASSERT_EQ(face.size(), 3u);
    EXPECT_FLOAT_EQ(verts[0].z, -1.0f);
    EXPECT_FLOAT_EQ(normal.z, -1.0f);
    const Mathematics::Vector3 e1 = verts[face[1]] - verts[face[0]];
    const Mathematics::Vector3 e2 = verts[face[2]] - verts[face[0]];
    EXPECT_GT(Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(e1, e2), normal), 0.0f);
}

TEST(GodotImport, MaterialConverter_StandardAndOrmMaterialsWithTexturePacking)
{
    TempDirectory tmp("godot-mat");
    const auto projRoot = tmp.Path() / "godot";
    const auto outAssets = tmp.Path() / "out_assets";
    WriteTextFile(projRoot / "project.godot", "[application]\nconfig/name=\"MatTest\"\n");
    WriteSolidPng(projRoot / "albedo.png", 4, 4, 200, 100, 50);
    WriteSolidPng(projRoot / "normal.png", 4, 4, 128, 128, 255);
    WriteSolidPng(projRoot / "rough.png", 4, 4, 180, 0, 0);
    WriteSolidPng(projRoot / "metal.png", 2, 2, 0, 220, 0);
    WriteSolidPng(projRoot / "orm.png", 4, 4, 240, 140, 60);

    GodotProjectInfo project;
    ASSERT_TRUE(ParseGodotProject(projRoot / "project.godot", project));

    GodotImportReport report;
    GodotMaterialEmitContext ctx;
    ctx.Project = &project;
    ctx.StageAssetsRoot = outAssets;
    ctx.RelativeDestination = "GodotImport/MatTest";
    ctx.Report = &report;

    std::vector<GodotExtResource> ext{
        {"1", "Texture2D", "", "res://albedo.png"},
        {"2", "Texture2D", "", "res://normal.png"},
        {"3", "Texture2D", "", "res://rough.png"},
        {"4", "Texture2D", "", "res://metal.png"},
        {"5", "Texture2D", "", "res://orm.png"},
    };
    GodotPropertyMap stdProps;
    stdProps.InsertOrAssign("albedo_color", GodotValue::MakeColor({1.0f, 0.8f, 0.6f, 1.0f}));
    stdProps.InsertOrAssign("albedo_texture", GodotValue::MakeExtRef("1"));
    stdProps.InsertOrAssign("normal_enabled", GodotValue::MakeBool(true));
    stdProps.InsertOrAssign("normal_texture", GodotValue::MakeExtRef("2"));
    stdProps.InsertOrAssign("roughness_texture", GodotValue::MakeExtRef("3"));
    stdProps.InsertOrAssign("roughness_texture_channel", GodotValue::MakeInt(0));
    stdProps.InsertOrAssign("metallic_texture", GodotValue::MakeExtRef("4"));
    stdProps.InsertOrAssign("metallic_texture_channel", GodotValue::MakeInt(1));
    stdProps.InsertOrAssign("emission_enabled", GodotValue::MakeBool(true));
    stdProps.InsertOrAssign("emission", GodotValue::MakeColor({0.2f, 0.6f, 1.0f, 1.0f}));
    stdProps.InsertOrAssign("emission_energy_multiplier", GodotValue::MakeFloat(2.0));
    stdProps.InsertOrAssign("transparency", GodotValue::MakeInt(2));
    stdProps.InsertOrAssign("alpha_scissor_threshold", GodotValue::MakeFloat(0.35));
    stdProps.InsertOrAssign("cull_mode", GodotValue::MakeInt(2));
    stdProps.InsertOrAssign("uv1_scale", GodotValue::MakeVec3({2.0f, 3.0f, 1.0f}));

    const std::string stdRel = EmitGodotMaterial("StandardMaterial3D", stdProps, ext, {}, "TestStd", ctx);
    ASSERT_FALSE(stdRel.empty());
    const auto stdBytes = ReadBinaryFile(outAssets / PathFromUtf8(stdRel));
    MaterialAsset parsedStd(GUID::Derive(GUID::Null(), stdRel), outAssets / PathFromUtf8(stdRel));
    ASSERT_TRUE(parsedStd.LoadFromData(std::span<const uint8>(stdBytes.data(), stdBytes.size())));
    const auto& doc = parsedStd.GetDocument();
    EXPECT_EQ(doc.alphaMode, MaterialAlphaMode::Mask);
    EXPECT_TRUE(doc.doubleSided);
    EXPECT_TRUE(doc.textures.contains("albedoMap"));
    EXPECT_TRUE(doc.texturePaths.contains("albedoMap"));
    EXPECT_TRUE(doc.textures.contains("normalMap"));
    ASSERT_TRUE(doc.textures.contains("metallicRoughnessMap"));

    // Verify packed G=roughness (180), B=metallic (220).
    const auto mrBytes = ReadBinaryFile(outAssets / PathFromUtf8(doc.texturePaths.at("metallicRoughnessMap")));
    const Image::Image8 mrImg = Image::Decode8(mrBytes, "mr", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(mrImg.Valid);
    EXPECT_NEAR(static_cast<int>(mrImg.Pixels[1]), 180, 1);
    EXPECT_NEAR(static_cast<int>(mrImg.Pixels[2]), 220, 1);

    // ORMMaterial3D binds orm_texture to both metallicRoughnessMap and aoMap.
    GodotPropertyMap ormProps;
    ormProps.InsertOrAssign("orm_texture", GodotValue::MakeExtRef("5"));
    const std::string ormRel = EmitGodotMaterial("ORMMaterial3D", ormProps, ext, {}, "TestOrm", ctx);
    ASSERT_FALSE(ormRel.empty());
    const auto ormBytes = ReadBinaryFile(outAssets / PathFromUtf8(ormRel));
    MaterialAsset parsedOrm(GUID::Derive(GUID::Null(), ormRel), outAssets / PathFromUtf8(ormRel));
    ASSERT_TRUE(parsedOrm.LoadFromData(std::span<const uint8>(ormBytes.data(), ormBytes.size())));
    EXPECT_TRUE(parsedOrm.GetDocument().textures.contains("metallicRoughnessMap"));
    EXPECT_TRUE(parsedOrm.GetDocument().textures.contains("aoMap"));
}

TEST(GodotImport, SceneConverter_NestedSubSceneInstancingOverridesAndCycleDetection)
{
    TempDirectory tmp("godot-nested");
    const auto projRoot = tmp.Path() / "godot";
    const auto outAssets = tmp.Path() / "out_assets";
    WriteTextFile(projRoot / "project.godot", "[application]\nconfig/name=\"Nested\"\n");

    WriteTextFile(projRoot / "sub/leaf.tscn", R"(
[gd_scene format=3]
[sub_resource type="SphereMesh" id="SphereMesh_1"]
radius = 0.5
height = 1.0
[node name="Leaf" type="MeshInstance3D"]
mesh = SubResource("SphereMesh_1")
)");

    WriteTextFile(projRoot / "sub/pillar.tscn", R"(
[gd_scene format=3]
[ext_resource type="PackedScene" path="res://sub/leaf.tscn" id="1_leaf"]
[sub_resource type="BoxMesh" id="BoxMesh_p"]
size = Vector3(1, 2, 1)
[node name="Pillar" type="Node3D"]
[node name="Column" type="MeshInstance3D" parent="."]
mesh = SubResource("BoxMesh_p")
[node name="TopLeaf" parent="." instance=ExtResource("1_leaf")]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 2, 0)
)");

    WriteTextFile(projRoot / "main.tscn", R"(
[gd_scene format=3]
[ext_resource type="PackedScene" path="res://sub/pillar.tscn" id="1_pillar"]
[sub_resource type="StandardMaterial3D" id="Mat_override"]
albedo_color = Color(1, 0, 0, 1)
[node name="Main" type="Node3D"]
[node name="MyPillar" parent="." instance=ExtResource("1_pillar")]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 4, 0, 6)
[node name="Column" parent="MyPillar"]
material_override = SubResource("Mat_override")
)");

    // Self-referential cycle scene to ensure cycle guard triggers cleanly.
    WriteTextFile(projRoot / "cycle.tscn", R"(
[gd_scene format=3]
[ext_resource type="PackedScene" path="res://cycle.tscn" id="1_self"]
[node name="Root" type="Node3D"]
[node name="Loop" parent="." instance=ExtResource("1_self")]
)");

    GodotProjectInfo project;
    ASSERT_TRUE(ParseGodotProject(projRoot / "project.godot", project));

    GodotImportOptions opts;
    opts.StageAssetsRoot = outAssets;
    opts.RelativeDestination = "GodotImport/Nested";

    GodotImportReport report;
    ASSERT_TRUE(ConvertGodotScenes(project, {projRoot / "main.tscn"}, opts, report));
    ASSERT_EQ(report.Scenes.size(), 1u);
    EXPECT_EQ(report.Scenes[0].SubScenesExpanded, 2u);
    EXPECT_EQ(report.MaterialsEmitted, 1u);

    GodotImportReport cycleReport;
    ASSERT_TRUE(ConvertGodotScenes(project, {projRoot / "cycle.tscn"}, opts, cycleReport));
    EXPECT_FALSE(cycleReport.Warnings.empty());
}

TEST(GodotImport, EndToEnd_FullGodotProjectImportsAndLoadsInLuciaWorld)
{
    TempDirectory tmp("godot-e2e");
    const auto projRoot = tmp.Path() / "godot";
    const auto outAssets = tmp.Path() / "out_assets";

    WriteTextFile(projRoot / "project.godot",
                  "[application]\n"
                  "config/name=\"FullDemo\"\n"
                  "run/main_scene=\"res://main.tscn\"\n");
    WriteSolidPng(projRoot / "textures/stone.png", 4, 4, 180, 175, 165);
    WriteTextFile(projRoot / "materials/stone.tres", R"(
[gd_resource type="StandardMaterial3D" format=3]
[ext_resource type="Texture2D" path="res://textures/stone.png" id="1_tex"]
[resource]
albedo_color = Color(0.9, 0.85, 0.8, 1)
albedo_texture = ExtResource("1_tex")
roughness = 0.7
)");
    WriteTextFile(projRoot / "meshes/pyramid.obj", R"(
v -0.5 0 -0.5
v 0.5 0 -0.5
v 0.5 0 0.5
v 0 1 0
vn 0 1 0
f 1//1 2//1 4//1
f 2//1 3//1 4//1
)");
    WriteTextFile(projRoot / "props/pedestal.tscn", R"(
[gd_scene format=3]
[ext_resource type="Material" path="res://materials/stone.tres" id="1_stone"]
[sub_resource type="CylinderMesh" id="Cyl_1"]
top_radius = 0.4
bottom_radius = 0.6
height = 1.2
[node name="Pedestal" type="Node3D"]
[node name="Base" type="MeshInstance3D" parent="."]
mesh = SubResource("Cyl_1")
material_override = ExtResource("1_stone")
[node name="Body" type="StaticBody3D" parent="."]
[node name="Col" type="CollisionShape3D" parent="Body"]
shape = SubResource("BoxShape_1")
[sub_resource type="BoxShape3D" id="BoxShape_1"]
size = Vector3(1.2, 1.2, 1.2)
)");
    WriteTextFile(projRoot / "main.tscn", R"(
[gd_scene format=3]
[ext_resource type="PackedScene" path="res://props/pedestal.tscn" id="1_ped"]
[ext_resource type="ArrayMesh" path="res://meshes/pyramid.obj" id="2_pyr"]
[sub_resource type="PlaneMesh" id="Plane_g"]
size = Vector2(20, 20)
[sub_resource type="BoxMesh" id="Box_1"]
size = Vector3(1, 1, 1)
[sub_resource type="SphereMesh" id="Sph_1"]
radius = 0.5
height = 1.0
[sub_resource type="CapsuleMesh" id="Cap_1"]
radius = 0.4
height = 2.0
[sub_resource type="SphereShape3D" id="SphShape_1"]
radius = 0.5
[sub_resource type="CapsuleShape3D" id="CapShape_1"]
radius = 0.4
height = 2.0
[sub_resource type="ProceduralSkyMaterial" id="SkyMat_1"]
sky_top_color = Color(0.2, 0.4, 0.8, 1)
sky_horizon_color = Color(0.7, 0.75, 0.85, 1)
ground_bottom_color = Color(0.15, 0.14, 0.12, 1)
[sub_resource type="Sky" id="Sky_1"]
sky_material = SubResource("SkyMat_1")
[sub_resource type="Environment" id="Env_1"]
background_mode = 2
sky = SubResource("Sky_1")
fog_enabled = true
fog_density = 0.015
fog_light_color = Color(0.65, 0.72, 0.82, 1)
tonemap_exposure = 1.2

[node name="Main" type="Node3D"]
[node name="Ground" type="MeshInstance3D" parent="."]
mesh = SubResource("Plane_g")
[node name="Box" type="MeshInstance3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, -2, 0.5, 2)
mesh = SubResource("Box_1")
[node name="Sphere" type="MeshInstance3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 2, 0.5, 2)
mesh = SubResource("Sph_1")
[node name="Capsule" type="MeshInstance3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 4)
mesh = SubResource("Cap_1")
[node name="Pyramid" type="MeshInstance3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1.5, -2)
mesh = ExtResource("2_pyr")
[node name="PedestalA" parent="." instance=ExtResource("1_ped")]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, -3, 0, -2)
[node name="Sun" type="DirectionalLight3D" parent="."]
transform = Transform3D(0.866, -0.25, 0.433, 0, 0.866, 0.5, -0.5, -0.433, 0.75, 0, 10, 0)
light_energy = 1.1
shadow_enabled = true
[node name="Lamp" type="OmniLight3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 2, 3, -1)
omni_range = 8.0
[node name="Spot" type="SpotLight3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 0.707, 0.707, 0, -0.707, 0.707, 0, 5, 3)
spot_range = 12.0
spot_angle = 35.0
[node name="Cam" type="Camera3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 0.94, 0.342, 0, -0.342, 0.94, 0, 3, 8)
fov = 60.0
[node name="Env" type="WorldEnvironment" parent="."]
environment = SubResource("Env_1")
[node name="SphBody" type="StaticBody3D" parent="."]
[node name="SphCol" type="CollisionShape3D" parent="SphBody"]
shape = SubResource("SphShape_1")
[node name="CapCol" type="CollisionShape3D" parent="SphBody"]
shape = SubResource("CapShape_1")
)");

    GodotProjectInfo project;
    ASSERT_TRUE(ParseGodotProject(projRoot / "project.godot", project));

    GodotImportOptions opts;
    opts.StageAssetsRoot = outAssets;
    opts.RelativeDestination = "GodotImport/FullDemo";

    GodotImportReport report;
    ASSERT_TRUE(ConvertGodotScenes(project, {projRoot / "main.tscn"}, opts, report));
    ASSERT_EQ(report.Scenes.size(), 1u);
    EXPECT_EQ(report.Scenes[0].SubScenesExpanded, 1u);
    EXPECT_EQ(report.Scenes[0].LightEntities, 3u);
    EXPECT_EQ(report.Scenes[0].CameraEntities, 1u);
    EXPECT_EQ(report.Scenes[0].ColliderEntities, 3u);
    EXPECT_GE(report.ModelsEmitted, 3u); // pyramid.obj + cylinder + capsule

    // Load the emitted .scene into a real Lucia ECS::World.
    Scene::EnsureBuiltInSchemasRegistered();
    TestAssetResolver resolver(outAssets);
    for (const auto& emitted : report.EmittedFiles)
        resolver.GetOrCreateAssetGuid(emitted);

    ECS::World world;
    Scene::SceneReadOptions readOpts;
    readOpts.AssetRootOverride = outAssets;
    readOpts.AssetResolver = &resolver;

    const auto loaded = Scene::ReadSceneInto(world, report.Scenes[0].OutputScenePath, readOpts);
    ASSERT_TRUE(loaded) << (loaded.Error ? loaded.Error->message : std::string("unknown error"));
    EXPECT_EQ(loaded.Degradation.DroppedCount(), 0u);

    size_t meshes = 0, lights = 0, cameras = 0, skies = 0, fogs = 0;
    size_t staticBodies = 0, boxCols = 0, sphereCols = 0, capsuleCols = 0;
    world.Query<ECS::Read<Components::MeshRenderer>>().Each([&](const Components::MeshRenderer&) { ++meshes; });
    world.Query<ECS::Read<Components::Light>>().Each([&](const Components::Light&) { ++lights; });
    world.Query<ECS::Read<Components::Camera>>().Each([&](const Components::Camera&) { ++cameras; });
    world.Query<ECS::Read<Components::SkyEnvironment>>().Each([&](const Components::SkyEnvironment&) { ++skies; });
    world.Query<ECS::Read<Components::HeightFogEffect>>().Each([&](const Components::HeightFogEffect&) { ++fogs; });
    world.Query<ECS::Read<Components::PhysicsBody>>().Each([&](const Components::PhysicsBody& b) {
        if (b.motionType == Physics::MotionType::Static) ++staticBodies;
    });
    world.Query<ECS::Read<Components::BoxColliderShape>>().Each([&](const Components::BoxColliderShape&) { ++boxCols; });
    world.Query<ECS::Read<Components::SphereColliderShape>>().Each([&](const Components::SphereColliderShape&) { ++sphereCols; });
    world.Query<ECS::Read<Components::CapsuleColliderShape>>().Each([&](const Components::CapsuleColliderShape&) { ++capsuleCols; });

    EXPECT_EQ(meshes, 6u);
    EXPECT_EQ(lights, 3u);
    EXPECT_EQ(cameras, 1u);
    EXPECT_EQ(skies, 1u);
    EXPECT_EQ(fogs, 1u);
    EXPECT_EQ(staticBodies, 2u);
    EXPECT_EQ(boxCols, 1u);
    EXPECT_EQ(sphereCols, 1u);
    EXPECT_EQ(capsuleCols, 1u);
}
