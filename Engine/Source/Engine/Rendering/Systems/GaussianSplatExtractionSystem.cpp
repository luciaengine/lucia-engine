#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"

#include "Assets/AssetManager.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

std::string LowerExt(const std::filesystem::path& p)
{
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8>& outBytes)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        return false;
    const std::streamsize size = in.tellg();
    if (size <= 0)
        return false;
    outBytes.resize(static_cast<size_t>(size));
    in.seekg(0, std::ios::beg);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(outBytes.data()), size));
}

} // namespace

GaussianSplatExtractionSystem::GaussianSplatExtractionSystem(RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

std::shared_ptr<const GaussianSplatting::SplatCloud> GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
    const std::string& assetPath, std::string* outError)
{
    if (assetPath.empty())
        return nullptr;

    std::filesystem::path path(assetPath);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && path.is_relative())
    {
        if (const AssetManager* am = EngineCore::GetInstance().TryGetAssetManager())
            path = am->ResolveAssetPath(assetPath);
    }

    std::vector<uint8> bytes;
    if (!ReadFileBytes(path, bytes))
    {
        if (outError)
            *outError = "Failed to read splat asset: " + path.string();
        return nullptr;
    }

    const std::string ext = LowerExt(path);
    GaussianSplatting::SplatCloud cloud =
        (ext == ".sog") ? GaussianSplatting::LoadSplatCloudFromSog(bytes, outError)
                        : GaussianSplatting::LoadSplatCloudFromPly(bytes, outError);
    if (cloud.Empty())
        return nullptr;

    return std::make_shared<GaussianSplatting::SplatCloud>(std::move(cloud));
}

std::shared_ptr<const GaussianSplatting::SplatCloud> GaussianSplatExtractionSystem::GetOrLoadCached(
    const std::string& assetPath)
{
    if (assetPath.empty())
        return nullptr;
    if (const auto it = m_CloudCache.find(assetPath); it != m_CloudCache.end())
        return it->second;

    std::string err;
    auto loaded = LoadSplatCloudFromAssetPath(assetPath, &err);
    if (!loaded && !err.empty())
        LOG_WARNING("GaussianSplatExtraction: {}", err);
    m_CloudCache.emplace(assetPath, loaded);
    return loaded;
}

void GaussianSplatExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    if (!m_RenderServices)
        return;

    const uint64 worldId = world.GetWorldId();
    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::GaussianSplatRenderer>>()
        .Each([&](ECS::EntityHandle /*e*/,
                  const Components::WorldTransform& wt,
                  const Components::GaussianSplatRenderer& comp)
              {
                  if (!comp.Visible || comp.AssetPath[0] == '\0')
                      return;
                  const std::string path(comp.AssetPath);
                  auto cloud = GetOrLoadCached(path);
                  if (!cloud || cloud->Empty())
                      return;

                  const Mathematics::Vector3 posF{static_cast<float32>(wt.Position.X),
                                                  static_cast<float32>(wt.Position.Y),
                                                  static_cast<float32>(wt.Position.Z)};
                  GaussianSplatSubmission sub{};
                  sub.Cloud = std::move(cloud);
                  sub.WorldMatrix = Mathematics::Matrix4x4::FromBasis(wt.Basis, posF);
                  sub.OpacityScale = std::max(comp.OpacityScale, 0.0f);
                  m_RenderServices->SubmitGaussianSplats(worldId, std::move(sub));
              });
}

} // namespace GameEngine::Engine::Renderer
