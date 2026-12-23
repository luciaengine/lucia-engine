#include "SceneRenderPreview.h"
#include "PreviewInputs.h"
#include "PreviewGltfAsset.h"
#include "ScenePreviewRasterizer.h"

#include "AssetCore/PathNormalization.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "FileSystem/SharedFileRead.h"
#include "Image/Decode.h"
#include "Image/ImageHeader.h"
#include "Types/FlatMap.h"
#include "Types/PathUtils.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>

namespace GameEngine::Tools
{
namespace
{
using json = nlohmann::json;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::WorldPosition;
using Engine::Renderer::PrimitiveGenerator;
namespace fs = std::filesystem;

struct RenderView
{
    WorldPosition Eye;
    ScenePreviewCamera Camera;
    std::optional<ScenePreviewAnimation> Animation;
};

std::uint32_t ReadDimension(const json& camera, std::string_view key, std::uint32_t fallback)
{
    const auto value = camera.find(key);
    if (value == camera.end())
        return fallback;
    if (!value->is_number_integer() || *value < 16 || *value > 2048)
        throw std::invalid_argument(std::string(key) + " must be an integer from 16 through 2048");
    return value->get<std::uint32_t>();
}

RenderView ReadCamera(const fs::path& path)
{
    std::ifstream input(path);
    if (!input)
        throw std::runtime_error("Could not open render camera file");
    json request;
    input >> request;
    RenderView result;
    result.Eye = ReadPreviewWorldPoint(request.at("eye"), "eye");
    const auto target = ReadPreviewWorldPoint(request.at("target"), "target") - result.Eye;
    const auto length = target.LengthSquared();
    if (!std::isfinite(length) || length <= 0.0f)
        throw std::invalid_argument("Use distinct camera eye and target within the finite preview range");

    if (const auto animation = request.find("animation"); animation != request.end())
    {
        const auto clip = animation->find("clip");
        if (clip == animation->end() || !clip->is_number_integer() || *clip < 0 ||
            *clip > std::numeric_limits<uint32>::max())
            throw std::invalid_argument("animation.clip must be a nonnegative embedded clip index");
        const auto seconds = animation->find("seconds");
        if (seconds == animation->end() || !seconds->is_number() ||
            !std::isfinite(seconds->get<float>()) || seconds->get<double>() < 0.0)
            throw std::invalid_argument("animation.seconds must be a finite nonnegative number");
        result.Animation = ScenePreviewAnimation{clip->get<uint32>(), seconds->get<float>()};
    }
    auto& camera = result.Camera;
    camera.Width = ReadDimension(request, "width", camera.Width);
    camera.Height = ReadDimension(request, "height", camera.Height);
    constexpr std::size_t kMaxPixels = 2'097'152;
    if (static_cast<std::size_t>(camera.Width) * camera.Height > kMaxPixels)
        throw std::invalid_argument("Render resolution exceeds 2097152 pixels");
    camera.Near = request.value("near", camera.Near);
    camera.Far = request.value("far", camera.Far);
    const float fov = request.value("verticalFovDegrees", 60.0f);
    if (!(fov > 0.0f && fov < 179.0f && camera.Near >= 0.0001f &&
          camera.Far > camera.Near && camera.Far <= 1.0e9f))
        throw std::invalid_argument("Use a vertical field of view in (0, 179), near at least 0.0001, and near < far <= 1e9");
    camera.Forward = target.NormalizeOrZero();
    const auto reference = std::abs(camera.Forward.y) > 0.999f ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
    camera.Right = Vector3::Cross(reference, camera.Forward).NormalizeOrZero();
    camera.Up = Vector3::Cross(camera.Forward, camera.Right);
    camera.HalfTanY = std::tan(glm::radians(fov) * 0.5f);
    camera.HalfTanX = camera.HalfTanY * static_cast<float>(camera.Width) / static_cast<float>(camera.Height);
    if (!(camera.HalfTanX > 0.0f && camera.HalfTanY > 0.0f && camera.Forward.LengthSquared() > 0.0f))
        throw std::invalid_argument("Camera direction or field of view is too small");
    return result;
}

Components::Transform ReadLocalPose(const json& entity)
{
    const auto& properties = entity.at("properties");
    const auto transform = properties.value("transform", json::object());
    const auto position = ReadPreviewWorldPoint(transform.value("position", json::array({0, 0, 0})), "Transform.position");
    if (const auto basis = transform.find("basis"); basis != transform.end())
    {
        if (transform.contains("rotation") || transform.contains("scale"))
            throw std::invalid_argument("Transform.basis cannot be combined with rotation or scale");
        Components::Transform local;
        local.Position = position;
        const auto values = ReadPreviewTuple<9>(*basis, "Transform.basis");
        for (std::size_t i = 0; i < values.size(); ++i)
            local.Basis.Data()[i] = static_cast<float>(values[i]);
        return local;
    }
    const auto [sx, sy, sz] = ReadPreviewTuple<3>(transform.value("scale", json::array({1, 1, 1})), "Transform.scale");
    const auto [rx, ry, rz, rw] = ReadPreviewTuple<4>(transform.value("rotation", json::array({0, 0, 0, 1})), "Transform.rotation");
    const Quaternion rotation{static_cast<float>(rw), static_cast<float>(rx), static_cast<float>(ry), static_cast<float>(rz)};
    const float length = glm::dot(rotation.GetGLM(), rotation.GetGLM());
    if (!std::isfinite(length) || length <= 0.0f)
        throw std::invalid_argument("Transform.rotation needs a nonzero finite quaternion");
    return Components::Transform::FromTRS(position, rotation,
        {static_cast<float>(sx), static_cast<float>(sy), static_cast<float>(sz)});
}

struct ScenePreviewPose
{
    Components::WorldTransform World;
    enum class State { Unseen, InProgress, Ready, Invalid } Status = State::Unseen;
};

bool IsFinitePose(const Components::WorldTransform& pose)
{
    return std::isfinite(pose.Position.X) && std::isfinite(pose.Position.Y) && std::isfinite(pose.Position.Z) &&
        std::all_of(pose.Basis.Data(), pose.Basis.Data() + 9, [](float value) { return std::isfinite(value); });
}

std::vector<ScenePreviewPose> ResolveWorldPoses(const json& entities)
{
    FlatMap<std::string, std::size_t> indices;
    indices.Reserve(entities.size());
    for (std::size_t index = 0; index < entities.size(); ++index)
        indices.InsertOrAssign(entities[index].at("id").get<std::string>(), index);

    std::vector<ScenePreviewPose> poses(entities.size());
    std::vector<std::size_t> pending;
    for (std::size_t index = 0; index < poses.size(); ++index)
    {
        if (poses[index].Status != ScenePreviewPose::State::Unseen)
            continue;
        pending.clear();
        std::size_t cursor = index;
        bool validChain = true;
        Components::WorldTransform parent;
        while (poses[cursor].Status == ScenePreviewPose::State::Unseen)
        {
            pending.push_back(cursor);
            poses[cursor].Status = ScenePreviewPose::State::InProgress;
            const auto& parentId = entities[cursor].at("parent");
            if (parentId.is_null())
                break;
            const auto found = indices.Find(parentId.get<std::string>());
            if (found == nullptr)
            {
                validChain = false;
                break;
            }
            cursor = *found;
            if (poses[cursor].Status == ScenePreviewPose::State::Ready)
                parent = poses[cursor].World;
            else if (poses[cursor].Status != ScenePreviewPose::State::Unseen)
                validChain = false;
        }
        for (auto item = pending.rbegin(); item != pending.rend(); ++item)
        {
            auto& pose = poses[*item];
            if (validChain)
            {
                try
                {
                    Components::ComposeWorldPose(parent, ReadLocalPose(entities[*item]), pose.World);
                    validChain = IsFinitePose(pose.World);
                    parent = pose.World;
                }
                catch (const std::invalid_argument&)
                {
                    validChain = false;
                }
                catch (const json::exception&)
                {
                    validChain = false;
                }
            }
            pose.Status = validChain ? ScenePreviewPose::State::Ready : ScenePreviewPose::State::Invalid;
        }
    }
    return poses;
}

fs::path AssetRoot(const fs::path& source, const fs::path& explicitRoot)
{
    if (!explicitRoot.empty())
    {
        const auto root = fs::canonical(explicitRoot);
        if (!fs::is_directory(root))
            throw std::invalid_argument("--asset-root must name an existing directory");
        return root;
    }

    for (auto candidate = source.parent_path(); candidate != candidate.root_path(); candidate = candidate.parent_path())
        if (ToLowerAscii(PathToUtf8(candidate.filename())) == "assets")
            return candidate;
    return source.parent_path();
}

struct AssetReference
{
    std::string Path;
    GUID Guid;
};

AssetReference ReadAssetReference(const json& value)
{
    if (value.is_string())
        return {value.get<std::string>(), {}};
    if (!value.is_object())
        return {};
    return {value.value("path", value.value("file", std::string{})), GUID(value.value("guid", std::string{}))};
}

struct MeshSource
{
    const Mesh* Geometry = nullptr;
    const ImportedMaterialData* Material = nullptr;
    std::string Asset;
    std::string Reason;
    std::uint32_t Submesh = 0;
    const ModelAsset* Model = nullptr;
    const PreviewGltfMaterial* Sampling = nullptr;
    PreviewGltfAsset* Gltf = nullptr;
};

class PreviewAssets
{
public:
    PreviewAssets(const fs::path& source, const fs::path& root)
        : m_Root(root), m_SceneDirectory(source.parent_path())
    {
        AssetSourceDesc mount;
        mount.Alias = "project";
        mount.Root = root;
        mount.RequiresScan = false;
        mount.IsReadOnly = true;
        mount.IsImmutable = true;
        mount.AcceptsMetadataWrites = false;
        mount.InfersTextureImportSettings = false;
        mount.CooksDerivedArtifactsOnMiss = false;
        mount.RegisterFileWatcher = false;
        auto& registry = m_Manager.GetRegistry();
        if (!registry.Initialize() || !registry.RegisterSource(mount))
            throw std::runtime_error("Could not scope preview asset loading to the asset root");
    }

    MeshSource GetMesh(const json& renderer);
    const MaterialAsset* GetMaterial(const AssetReference& reference);
    const Image::Image8* GetAlbedo(std::string_view reference, const ModelAsset* model, const fs::path& directory);

private:
    fs::path FindPath(const AssetReference& reference, const fs::path& directory = {}) const;
    void DecodeAlbedo(Image::Image8& image, std::span<const uint8> bytes, std::string_view name);

    fs::path m_Root;
    fs::path m_SceneDirectory;
    AssetManager m_Manager;
    FlatMap<fs::path, std::unique_ptr<PreviewGltfAsset>> m_Models;
    FlatMap<fs::path, std::unique_ptr<MaterialAsset>> m_Materials;
    FlatMap<std::string, Image::Image8> m_Textures;
    std::size_t m_DecodedPixels = 0;
};

fs::path PreviewAssets::FindPath(const AssetReference& reference, const fs::path& directory) const
{
    std::string pathText = AssetPaths::CanonicalizeStorePath(reference.Path);
    if (pathText.starts_with("project:"))
    {
        pathText.erase(0, std::string_view("project:").size());
        while (!pathText.empty() && pathText.front() == '/')
            pathText.erase(0, 1);
    }
    if (pathText.empty())
        return {};
    const auto name = PathFromUtf8(pathText);
    if (name.has_root_path())
        return {};
    for (const auto& candidateRoot : {m_Root, directory, m_SceneDirectory})
    {
        if (candidateRoot.empty())
            continue;
        const auto candidate = PreviewPathWithinRoot(candidateRoot / name, m_Root);
        if (!candidate.empty())
            return candidate;
    }
    return {};
}

MeshSource PreviewAssets::GetMesh(const json& renderer)
{
    if (const auto primitive = renderer.find("meshprimitive"); primitive != renderer.end())
    {
        const auto name = primitive->get<std::string>();
        const auto* mesh = PrimitiveGenerator::CachedMeshByGuid(PrimitiveGenerator::GuidFromName(name));
        return {mesh, nullptr, name, mesh ? "" : "unknownPrimitive"};
    }

    const auto reference = ReadAssetReference(renderer.value("meshasset", json{}));
    const auto path = FindPath(reference);
    if (path.empty())
        return {nullptr, nullptr, reference.Path, reference.Path.empty() ? "modelNeedsAssetPath" : "modelPathUnavailable"};
    auto& asset = m_Models.GetOrInsert(path);
    if (!asset)
    {
        asset = std::make_unique<PreviewGltfAsset>(reference.Guid.IsNull()
            ? GUID::Derive(GUID{}, PathToUtf8(path)) : reference.Guid, path);
        asset->Load(m_Manager, m_Root);
    }
    if (!asset->Error.empty())
        return {nullptr, nullptr, reference.Path, asset->Error};

    const auto& model = asset->Model;
    const auto meshId = renderer.value("meshid", std::int64_t{0});
    if (meshId < 0 || static_cast<std::uint64_t>(meshId) >= model.GetMeshCount())
        return {nullptr, nullptr, reference.Path, "meshIndexUnavailable"};
    Components::MeshRenderer selector;
    selector.meshId = static_cast<std::uint32_t>(meshId);
    if (const auto meshName = renderer.find("meshname"); meshName != renderer.end())
        selector.MeshNameId = Components::HashMeshName(meshName->get<std::string>());
    const auto index = Engine::Renderer::ResolveSubmeshIndex(model.GetGUID(), model, selector);
    const auto& mesh = model.GetMesh(index);
    const auto& materials = model.GetMaterials();
    return {&mesh, mesh.MaterialIndex < materials.size() ? &materials[mesh.MaterialIndex] : nullptr,
            reference.Path, {}, index, &model,
            mesh.MaterialIndex < asset->Materials.size() ? &asset->Materials[mesh.MaterialIndex] : nullptr, asset.get()};
}

const MaterialAsset* PreviewAssets::GetMaterial(const AssetReference& reference)
{
    const auto path = FindPath(reference);
    if (path.empty() || ToLowerAscii(PathToUtf8(path.extension())) != ".material")
        return nullptr;
    auto& material = m_Materials.GetOrInsert(path);
    if (!material)
    {
        material = std::make_unique<MaterialAsset>(reference.Guid.IsNull()
            ? GUID::Derive(GUID{}, PathToUtf8(path)) : reference.Guid, path);
        ByteBuffer bytes;
        constexpr uint64 kMaxMaterialBytes = 2ull * 1024 * 1024;
        if (ReadFileBytesShared(path, bytes, kMaxMaterialBytes))
        {
            const auto view = json::parse(bytes.begin(), bytes.end(), nullptr, false);
            // The asset's inheritance reader can resolve more files. Preview only accepts a self-contained document.
            if (view.is_object() && !view.contains("parent"))
                material->LoadFromData(bytes);
        }
    }
    return material->IsLoaded() ? material.get() : nullptr;
}

void PreviewAssets::DecodeAlbedo(Image::Image8& image, std::span<const uint8> bytes, std::string_view name)
{
    constexpr std::size_t kMaxImagePixels = 16'777'216;
    constexpr std::size_t kMaxTexturePixels = 67'108'864;
    const auto header = Image::ReadImageHeader(bytes);
    const auto pixels = static_cast<std::uint64_t>(header.Width) * header.Height;
    if (!header.Valid || pixels > kMaxImagePixels || pixels > kMaxTexturePixels - m_DecodedPixels)
        return;

    image = Image::Decode8(bytes, name, Image::DecodeChannels::Rgba);
    if (image.Valid)
        m_DecodedPixels += static_cast<std::size_t>(pixels);
}

const Image::Image8* PreviewAssets::GetAlbedo(std::string_view reference, const ModelAsset* model,
                                             const fs::path& directory)
{
    if (reference.empty())
        return nullptr;
    if (model && IsEmbeddedTextureRef(reference))
    {
        const auto index = ParseUnsigned(reference.substr(kEmbeddedTexturePrefixLen));
        if (!index || *index >= model->GetEmbeddedImages().size())
            return nullptr;

        const auto key = PathToUtf8(model->GetPath()) + "|" + std::string(reference);
        if (const auto* cached = m_Textures.Find(key))
            return cached->Valid ? cached : nullptr;
        auto& image = m_Textures.GetOrInsert(key);
        DecodeAlbedo(image, model->GetEmbeddedImages()[*index].Data, key);
        return image.Valid ? &image : nullptr;
    }

    const auto path = FindPath({std::string(reference), {}}, directory);
    if (path.empty())
        return nullptr;
    const auto key = PathToUtf8(path);
    if (const auto* cached = m_Textures.Find(key))
        return cached->Valid ? cached : nullptr;
    auto& image = m_Textures.GetOrInsert(key);
    ByteBuffer bytes;
    constexpr uint64 kMaxTextureFileBytes = 64ull * 1024 * 1024;
    if (ReadFileBytesShared(path, bytes, kMaxTextureFileBytes))
        DecodeAlbedo(image, bytes, key);
    return image.Valid ? &image : nullptr;
}

float ColorChannel(float input)
{
    return std::isfinite(input) ? std::clamp(input, 0.0f, 1.0f) : 0.0f;
}

void ApplyAuthoredMaterial(const MaterialDocument& document, ScenePreviewMaterial& result)
{
    result.BaseColor = {1.0f, 1.0f, 1.0f, 1.0f};
    if (const auto it = document.properties.find("baseColor"); it != document.properties.end())
        if (const auto* color = std::get_if<std::vector<float>>(&it->second); color && color->size() >= 3)
            result.BaseColor = {ColorChannel((*color)[0]), ColorChannel((*color)[1]), ColorChannel((*color)[2]),
                color->size() >= 4 ? ColorChannel((*color)[3]) : 1.0f};

    result.Emission = {};
    if (const auto it = document.properties.find("emissive"); it != document.properties.end())
    {
        const auto luminance = document.properties.find("emissionLuminance");
        const auto* nits = luminance == document.properties.end() ? nullptr : std::get_if<float>(&luminance->second);
        const float strength = nits && std::isfinite(*nits) ? std::max(*nits / Components::kReferenceWhiteNits, 0.0f) : 0.0f;
        if (const auto* color = std::get_if<std::vector<float>>(&it->second); color && color->size() >= 3)
            result.Emission = {ColorChannel((*color)[0]) * strength, ColorChannel((*color)[1]) * strength,
                               ColorChannel((*color)[2]) * strength};
    }
    result.AlphaCutoff = 0;
    if (document.alphaMode == MaterialAlphaMode::Mask)
    {
        const auto alpha = document.properties.find("alphaCutoff");
        const auto* cutoff = alpha == document.properties.end() ? nullptr : std::get_if<float>(&alpha->second);
        result.AlphaCutoff = cutoff ? ColorChannel(*cutoff) : 0.5f;
    }
    result.UseVertexColor = !document.ignoreVertexColor;
    result.Unlit = document.lightingModel == "Unlit";
}

int ReadPreviewTexCoord(float value)
{
    if (!std::isfinite(value) || value < 0.0f || std::trunc(value) != value ||
        value >= static_cast<float>(std::numeric_limits<int>::max()))
        return -1;
    return static_cast<int>(value);
}

bool HasPreviewUvSet(const Mesh& mesh, int set)
{
    if (set == 0)
        return true;
    if (set == 1)
        return mesh.TexCoords1.size() == mesh.Vertices.size() * 2;
    return set > 1 && static_cast<std::size_t>(set - 2) < mesh.ExtraTexCoords.size() &&
        mesh.ExtraTexCoords[static_cast<std::size_t>(set - 2)].size() == mesh.Vertices.size() * 2;
}

ScenePreviewMaterial ResolveMaterial(const json& renderer, const MeshSource& source,
                                    PreviewAssets& assets, json& diagnostics)
{
    ScenePreviewMaterial result;
    std::string_view albedoReference;
    const ModelAsset* albedoModel = nullptr;
    fs::path albedoDirectory;
    bool hasAlbedo = false;
    diagnostics["material"] = "default";
    if (const auto* imported = source.Material)
    {
        result.BaseColor = {
            ColorChannel(imported->DiffuseColor[0]), ColorChannel(imported->DiffuseColor[1]),
            ColorChannel(imported->DiffuseColor[2]), ColorChannel(imported->DiffuseColor[3])};
        result.Emission = {
            ColorChannel(imported->EmissiveColor[0]), ColorChannel(imported->EmissiveColor[1]),
            ColorChannel(imported->EmissiveColor[2])};
        result.AlphaCutoff = imported->AlphaMode == AlphaMode::Mask ? ColorChannel(imported->AlphaCutoff) : 0.0f;
        result.UseVertexColor = !imported->IgnoresVertexColor;
        result.Sampling.Transform = imported->DiffuseTextureTransform;
        if (source.Sampling)
        {
            result.Sampling = source.Sampling->Texture;
            result.Unlit = source.Sampling->Unlit;
        }
        albedoReference = imported->DiffuseTexture;
        hasAlbedo = !albedoReference.empty() || (source.Sampling && source.Sampling->HasAlbedo);
        albedoModel = source.Model;
        diagnostics["material"] = "embedded";
        diagnostics["materialName"] = imported->Name;
        diagnostics["alphaBlendIgnored"] = imported->AlphaMode == AlphaMode::Blend;
    }

    const auto reference = ReadAssetReference(renderer.value("material", json{}));
    if (!reference.Path.empty() || !reference.Guid.IsNull())
    {
        if (const auto* asset = assets.GetMaterial(reference))
        {
            const auto& document = asset->GetDocument();
            ApplyAuthoredMaterial(document, result);
            diagnostics["material"] = "asset";
            diagnostics["materialName"] = document.materialName;
            diagnostics["alphaBlendIgnored"] = document.alphaMode == MaterialAlphaMode::Blend;
            if (!document.surfaceGraph.empty() || !document.vertexModifier.empty() ||
                (document.lightingModel != "StandardPBR" && document.lightingModel != "Unlit") ||
                (!document.surfaceShader.empty() && document.surfaceShader != "Surfaces/standard_pbr.glsl" &&
                 document.surfaceShader != "Surfaces/standard_pbr_extended.glsl" &&
                 document.surfaceShader != "Surfaces/standard_pbr_gltf.glsl"))
                diagnostics["materialWarning"] = "customMaterialSimplifiedToPreviewInputs";
            albedoReference = {};
            albedoModel = nullptr;
            albedoDirectory = asset->GetPath().parent_path();
            result.Sampling = {};
            const auto colorPath = document.texturePaths.find("albedoMap");
            const auto colorMap = document.textures.find("albedoMap");
            if (colorPath != document.texturePaths.end())
                albedoReference = colorPath->second;
            else if (colorMap != document.textures.end())
                albedoReference = colorMap->second;
            hasAlbedo = !albedoReference.empty();
            if (const auto transform = document.textureTransforms.find("albedoMap"); transform != document.textureTransforms.end())
            {
                result.Sampling.Transform = transform->second;
                result.Sampling.TexCoord = ReadPreviewTexCoord(transform->second[3]);
            }
        }
        else
            diagnostics["materialWarning"] = reference.Path.empty() ? "materialNeedsAssetPath" : "materialPathOrLoadUnavailable";
    }

    if (hasAlbedo)
    {
        const auto& transform = result.Sampling.Transform;
        if (HasPreviewUvSet(*source.Geometry, result.Sampling.TexCoord) &&
            std::ranges::all_of(transform, [](float value) { return std::isfinite(value); }))
            result.Albedo = assets.GetAlbedo(albedoReference, albedoModel, albedoDirectory);
        diagnostics["albedoTexture"] = result.Albedo ? "sampled" : "fallbackToBaseColor";
        diagnostics["albedoUvSet"] = result.Sampling.TexCoord;
    }
    return result;
}

} // namespace

SceneRenderPreview MakeSceneRenderPreview(const fs::path& cameraPath, const fs::path& scenePath,
                                         const fs::path& assetRoot, const json& entities)
{
    const auto view = ReadCamera(cameraPath);
    ScenePreviewRasterizer rasterizer(view.Camera);
    const auto root = AssetRoot(scenePath, assetRoot);
    PreviewAssets assets(scenePath, root);
    const auto poses = ResolveWorldPoses(entities);
    json records = json::array();
    json skipped = json::array();
    std::size_t submitted = 0;
    for (std::size_t index = 0; index < entities.size(); ++index)
    {
        const auto& entity = entities[index];
        const auto& id = entity.at("id");
        const auto& properties = entity.at("properties");
        const auto renderer = properties.find("meshrenderer");
        if (renderer == properties.end())
        {
            skipped.push_back({{"entityId", id}, {"reason", "noMeshRenderer"}});
            continue;
        }
        const auto& pose = poses[index];
        if (pose.Status != ScenePreviewPose::State::Ready || !IsFinitePreviewVector(pose.World.Position - view.Eye))
        {
            skipped.push_back({{"entityId", id}, {"reason", "invalidTransformOrHierarchy"}});
            continue;
        }
        try
        {
            if (!renderer->value("enabled", true) || ToLowerAscii(renderer->value("shadowcasting", "")) == "shadowsonly")
            {
                skipped.push_back({{"entityId", id}, {"reason", "meshHidden"}});
                continue;
            }

            const auto source = assets.GetMesh(*renderer);
            if (!source.Geometry || source.Geometry->PrimitiveTopology != MeshPrimitiveTopology::Triangles)
            {
                skipped.push_back({{"entityId", id}, {"reason", source.Geometry ? "triangleTopologyRequired" : source.Reason},
                                   {"asset", source.Asset}});
                continue;
            }

            json record{{"entityId", id}, {"asset", source.Asset}, {"submesh", source.Submesh},
                        {"skinnedBindPose", source.Geometry->Skinned}};
            auto basis = pose.World.Basis;
            auto relativePosition = pose.World.Position - view.Eye;
            std::span<const float> palette;
            std::span<const float> morphWeights;
            Components::MorphTargetWeights weights;
            if (source.Gltf && view.Animation)
            {
                const auto& mesh = *source.Geometry;
                source.Gltf->SampleAnimation(*view.Animation);
                bool sampled = false;
                if (mesh.Skinned)
                {
                    if (!mesh.IsSkinned())
                        record["animationWarning"] = "meshSkinInfluencesUnavailable";
                    else
                    {
                        palette = source.Gltf->SkinPalette;
                        if (palette.empty() && source.Gltf->AnimationWarning.empty())
                            record["animationWarning"] = "animationPaletteUnavailable";
                        if (!palette.empty())
                        {
                            record["skinnedBindPose"] = false;
                            sampled = true;
                        }
                    }
                }
                else if (const auto motion = source.Gltf->RigidMotion(mesh))
                {
                    relativePosition = relativePosition + basis.Transform(motion->TransformPoint({}));
                    basis = Mathematics::Matrix3x3(basis.GetGLM() * glm::mat3(motion->GetGLM()));
                    record["rigidAnimation"] = true;
                    sampled = true;
                }
                if (source.Gltf->SampleMorph(mesh, weights))
                {
                    morphWeights = {weights.weights, weights.weightCount};
                    record["morphAnimation"] = true;
                    sampled = true;
                }
                if (!source.Gltf->AnimationWarning.empty() && !record.contains("animationWarning"))
                    record["animationWarning"] = source.Gltf->AnimationWarning;
                if (sampled)
                    record["animation"] = {{"clip", view.Animation->Clip}, {"seconds", source.Gltf->SampledSeconds}};
            }
            const auto material = ResolveMaterial(*renderer, source, assets, record);
            const auto stats = rasterizer.Draw(*source.Geometry, basis, relativePosition,
                                               material, records.size(), palette, morphWeights);
            submitted += stats.SourceTriangles;
            record["sourceTriangles"] = stats.SourceTriangles;
            record["trianglesInFrustum"] = stats.ClippedTriangles;
            record["trianglesWritingDepth"] = stats.DrawnTriangles;
            record["invalidTriangles"] = stats.InvalidTriangles;
            records.push_back(std::move(record));
        }
        catch (const json::exception&)
        {
            skipped.push_back({{"entityId", id}, {"reason", "invalidMeshOrMaterialProperties"}});
        }
    }
    const auto pixels = rasterizer.VisiblePixels(records.size());
    for (std::size_t index = 0; index < records.size(); ++index)
        records[index]["visiblePixels"] = pixels[index];

    const json report{{"format", 1}, {"width", view.Camera.Width}, {"height", view.Camera.Height},
        {"image", "render.png"}, {"ppmImage", "render.ppm"}, {"assetRoot", PathToUtf8(root)}, {"sourceTriangles", submitted},
        {"entities", std::move(records)}, {"skipped", std::move(skipped)},
        {"limitations", {
            "Uses authored base color, RGBA albedo, alpha masks, emission factors, and vertex color with fixed preview lighting.",
            "Uses two-sided triangles and LOD0. Animation samples embedded glTF skin, rigid node, and morph weight tracks. Alpha blending, additional texture channels, and scene lighting are omitted.",
            "Mesh and material references need a file path under the asset root. Package aliases and GUID-only references are omitted."
        }}};
    auto images = rasterizer.EncodeImages();
    return {report.dump(2) + '\n', std::move(images.Ppm), std::move(images.Png)};
}

} // namespace GameEngine::Tools
