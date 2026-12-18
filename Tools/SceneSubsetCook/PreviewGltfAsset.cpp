#include "PreviewGltfAsset.h"
#include "PreviewInputs.h"

#include "Animation/Skeleton/ClipChannelBones.h"
#include "Assets/AssetDecodeInputFiles.h"
#include "Assets/AssetLoadStep.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "ECSModules/Rendering/ClipStore.h"
#include "Engine/Rendering/AnimationSampling.h"
#include "FileSystem/SharedFileRead.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::Tools
{
namespace
{
using json = nlohmann::json;

constexpr uint64 kModelReadBudget = 256ull * 1024 * 1024;

std::uint32_t ReadWord(std::span<const uint8> bytes, std::size_t offset)
{
    return static_cast<std::uint32_t>(bytes[offset]) |
        static_cast<std::uint32_t>(bytes[offset + 1]) << 8u |
        static_cast<std::uint32_t>(bytes[offset + 2]) << 16u |
        static_cast<std::uint32_t>(bytes[offset + 3]) << 24u;
}

json ReadGltfDescription(std::span<const uint8> bytes, ModelFormat format)
{
    if (format == ModelFormat::GLB)
    {
        constexpr std::size_t kFirstChunk = 20;
        constexpr std::uint32_t kBinaryGltfMagic = 0x46546c67;
        constexpr std::uint32_t kJsonChunk = 0x4e4f534a;
        if (bytes.size() < kFirstChunk || ReadWord(bytes, 0) != kBinaryGltfMagic ||
            ReadWord(bytes, 4) != 2 || ReadWord(bytes, 16) != kJsonChunk)
            return {};
        const auto size = ReadWord(bytes, 12);
        if (size > bytes.size() - kFirstChunk)
            return {};
        bytes = bytes.subspan(kFirstChunk, size);
    }
    return json::parse(bytes.begin(), bytes.end(), nullptr, false);
}

ScenePreviewWrap ReadWrap(int wrap)
{
    switch (wrap)
    {
    case 33071: return ScenePreviewWrap::Clamp;
    case 33648: return ScenePreviewWrap::Mirror;
    default:    return ScenePreviewWrap::Repeat;
    }
}

PreviewGltfMaterial ReadGltfMaterial(const json& description, const json& material)
{
    PreviewGltfMaterial result;
    result.Unlit = material.value("extensions", json::object()).contains("KHR_materials_unlit");
    const auto pbr = material.value("pbrMetallicRoughness", json::object());
    const auto texture = pbr.find("baseColorTexture");
    if (texture == pbr.end())
        return result;

    result.HasAlbedo = true;
    auto& sampling = result.Texture;
    sampling.TexCoord = texture->value("texCoord", 0);
    const auto extensions = texture->value("extensions", json::object());
    if (const auto transform = extensions.find("KHR_texture_transform"); transform != extensions.end())
    {
        const auto [u, v] = ReadPreviewTuple<2>(transform->value("offset", json::array({0, 0})), "texture offset");
        const auto [sx, sy] = ReadPreviewTuple<2>(transform->value("scale", json::array({1, 1})), "texture scale");
        const float angle = transform->value("rotation", 0.0f);
        const float cosine = std::cos(angle);
        const float sine = std::sin(angle);
        sampling.Transform = {cosine * static_cast<float>(sx), -sine * static_cast<float>(sy), static_cast<float>(u), 0,
                              sine * static_cast<float>(sx), cosine * static_cast<float>(sy), static_cast<float>(v), 0};
        sampling.TexCoord = transform->value("texCoord", sampling.TexCoord);
    }

    const auto textures = description.find("textures");
    const auto samplers = description.find("samplers");
    const auto index = texture->value("index", std::size_t{0});
    if (textures != description.end() && samplers != description.end() && index < textures->size())
    {
        const auto sampler = (*textures)[index].value("sampler", samplers->size());
        if (sampler < samplers->size())
        {
            sampling.WrapU = ReadWrap((*samplers)[sampler].value("wrapS", 10497));
            sampling.WrapV = ReadWrap((*samplers)[sampler].value("wrapT", 10497));
        }
    }
    return result;
}

FileSystem::FileReadResult CaptureDependency(const AssetLoadFile& file, const std::filesystem::path& root,
                                             uint64& remaining)
{
    const auto safePath = PreviewPathWithinRoot(file.Path, root);
    FileSystem::FileReadResult result;
    // Do not retry a refused file with a broader range.
    result.Status = FileSystem::FileReadStatus::Absent;
    if (safePath.empty())
        return result;

    SharedFileReader stream(safePath);
    const auto size = stream.Size();
    if (size < 0 || static_cast<uint64>(size) < file.Read.Offset)
        return result;

    const auto available = static_cast<uint64>(size) - file.Read.Offset;
    const auto bytes = file.Read.Bytes == FileSystem::FileRead::kToEnd ? available : file.Read.Bytes;
    if (bytes > available)
    {
        result.Status = FileSystem::FileReadStatus::Failed;
        return result;
    }
    if (bytes > remaining || !stream.SeekTo(file.Read.Offset))
        return result;

    result.Bytes = ByteBuffer(static_cast<std::size_t>(bytes));
    uint64 received = 0;
    while (received < bytes)
    {
        const auto read = stream.Read(result.Bytes.Data() + static_cast<std::size_t>(received), bytes - received);
        if (read <= 0)
        {
            result.Bytes = {};
            return result;
        }
        received += static_cast<uint64>(read);
    }
    remaining -= bytes;
    result.Status = FileSystem::FileReadStatus::Complete;
    return result;
}

} // namespace

std::filesystem::path PreviewPathWithinRoot(const std::filesystem::path& path, const std::filesystem::path& root)
{
    std::error_code error;
    const auto candidate = std::filesystem::canonical(path, error);
    if (error || !std::filesystem::is_regular_file(candidate, error) || error)
        return {};
    const auto relative = candidate.lexically_relative(root);
    if (!relative.empty() && *relative.begin() != "..")
        return candidate;
    return {};
}

void PreviewGltfAsset::Load(AssetManager& manager, const std::filesystem::path& root)
{
    const auto format = ModelAsset::FormatFromPath(Model.GetPath());
    if (format != ModelFormat::GLTF && format != ModelFormat::GLB)
    {
        Error = "modelFormatNeedsGltfOrGlb";
        return;
    }

    AssetLoadState state;
    state.AssetBytes.emplace();
    if (!ReadFileBytesShared(Model.GetPath(), *state.AssetBytes, kModelReadBudget))
    {
        Error = "modelUnreadableOrExceedsPreviewBudget";
        return;
    }

    const auto description = ReadGltfDescription(*state.AssetBytes, format);
    if (!description.is_object())
    {
        Error = "invalidGltfDescription";
        return;
    }
    if (const auto materials = description.find("materials"); materials != description.end() && materials->is_array())
    {
        Materials.reserve(materials->size());
        for (const auto& material : *materials)
        {
            try
            {
                Materials.push_back(ReadGltfMaterial(description, material));
            }
            catch (const json::exception&)
            {
                Materials.push_back({});
                Materials.back().Texture.TexCoord = -1;
                Materials.back().HasAlbedo = true;
            }
            catch (const std::invalid_argument&)
            {
                Materials.push_back({});
                Materials.back().Texture.TexCoord = -1;
                Materials.back().HasAlbedo = true;
            }
        }
    }

    const AssetManager::ScopedThreadAssetManager scope(&manager);
    AssetMetadata metadata{};
    metadata.Path = Model.GetPath();
    auto remaining = kModelReadBudget - state.AssetBytes->Size();
    auto step = ModelAsset::NextLoadStep(metadata, state, manager.GetRegistry());
    for (std::size_t batch = 0; step.NamesReads() && batch < kMaxBatchesPerLoad; ++batch)
    {
        if (step.ReadAsset)
            break;
        state.Files.clear();
        for (const auto& file : step.Files)
            state.Files.push_back(CaptureDependency(file, root, remaining));
        step = ModelAsset::NextLoadStep(metadata, state, manager.GetRegistry());
    }
    if (step.NamesReads() || state.Plan.has_value())
    {
        Error = "modelDependenciesCannotBeReadWithinAssetRoot";
        return;
    }

    AssetDecodeInputFiles captured{std::move(state.DecodeFiles), {}};
    const ScopedAssetDecodeInputFiles decode(&captured);
    if (!Model.LoadFromData(*state.AssetBytes))
        Error = "modelLoadFailed: " + Model.GetLoadFailure();
}

void PreviewGltfAsset::SampleAnimation(const ScenePreviewAnimation& animation)
{
    if (m_AnimationSampled)
        return;
    m_AnimationSampled = true;

    const auto& clips = Model.GetEmbeddedClipGuids();
    auto& store = Engine::Renderer::ClipStore::Instance();
    const auto clip = animation.Clip < clips.size() ? store.Get(store.GetIndexIfPresent(clips[animation.Clip])) : nullptr;
    if (clip && !clip->IsEmpty())
        m_ClipData = clip->GetRuntimeData();
    if (!m_ClipData)
    {
        AnimationWarning = "embeddedAnimationUnavailable";
        return;
    }

    SampledSeconds = std::min(animation.Seconds, clip->GetDuration());
    const auto* skeleton = Engine::Renderer::SkeletonStore::Instance().Get(Model.GetSkeletonId());
    if (!skeleton)
    {
        AnimationWarning = "animationSkeletonUnavailable";
        return;
    }

    const auto binding = Animation::BindClipChannels(*skeleton, m_ClipData.get());
    m_AnimatedNodes.resize(skeleton->BoneCount);
    for (const uint32 node : binding.Bones)
        if (node < m_AnimatedNodes.size())
            m_AnimatedNodes[node] = true;
    for (const uint32 node : skeleton->TopologicalOrder)
    {
        const auto parent = skeleton->Parent[node];
        if (parent >= 0 && m_AnimatedNodes[static_cast<std::size_t>(parent)])
            m_AnimatedNodes[node] = true;
    }

    const bool rigid = std::ranges::any_of(m_AnimatedNodes, [](bool animated) { return animated; });
    const bool skinned = skeleton->SkinJointCount != 0;
    if (rigid || skinned)
    {
        Engine::Renderer::PoseSampleWorkspace workspace;
        Engine::Renderer::SampleAnimationPose(*skeleton, m_ClipData.get(), binding.Bones, SampledSeconds,
                                              rigid ? &m_NodeWorldMatrices : nullptr,
                                              skinned ? &SkinPalette : nullptr, workspace);
    }
}

bool PreviewGltfAsset::SampleMorph(const Mesh& mesh, Components::MorphTargetWeights& weights) const
{
    if (!m_ClipData || !mesh.HasMorphTargets())
        return false;
    weights.weightCount = static_cast<uint32>(std::min<std::size_t>(mesh.MorphTargets.size(), weights.kMaxWeights));
    std::copy_n(mesh.MorphTargetDefaultWeights.begin(),
                std::min<std::size_t>(weights.weightCount, mesh.MorphTargetDefaultWeights.size()), weights.weights);
    const bool changed = Engine::Renderer::SampleMorphWeights(*m_ClipData, SampledSeconds, mesh, weights);
    return changed || std::ranges::any_of(std::span(weights.weights, weights.weightCount),
                                         [](float weight) { return std::abs(weight) > 1e-6f; });
}

std::optional<Mathematics::Matrix4x4> PreviewGltfAsset::RigidMotion(const Mesh& mesh) const
{
    if (mesh.Skinned || mesh.SourceNodeIndex < 0)
        return std::nullopt;
    const auto node = static_cast<std::size_t>(mesh.SourceNodeIndex);
    constexpr std::size_t kMatrixSize = 16;
    if (node >= m_AnimatedNodes.size() || !m_AnimatedNodes[node] ||
        node >= m_NodeWorldMatrices.size() / kMatrixSize)
        return std::nullopt;

    const auto rest = Mathematics::Matrix4x4::FromColumnMajor(mesh.SourceNodeTransform);
    const auto sampled = Mathematics::Matrix4x4::FromColumnMajor(m_NodeWorldMatrices.data() + node * kMatrixSize);
    const float determinant = glm::determinant(rest.GetGLM());
    if (!std::isfinite(determinant) || determinant == 0.0f)
        return std::nullopt;
    // The scene entity supplies the mesh's rest placement.
    return Mathematics::Matrix4x4(glm::inverse(rest.GetGLM())) * sampled;
}

} // namespace GameEngine::Tools
