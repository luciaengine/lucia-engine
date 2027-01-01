#include "CreatorImagePlacement.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Assets/TextureAsset.h"
#include "Core/Engine.h"
#include "CreatorAssetSlots.h"
#include "ECS/Entity.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "FileSystem/FileIdentity.h"
#include "Types/PathUtils.h"

namespace GameEngine::CreatorSession
{
namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Stored = References::StoredAsset;

bool Resolve(const Stored& file, AssetType type, GUID& id)
{
    std::error_code ec;
    if (fs::canonical(file.Path, ec) != file.Path || ec || FileSystem::ReadFileFacts(file.Path) != file.Facts)
        return false;
    if (id.IsNull() && Editor::EditorSceneCommands::Get().RegisterImportedAssets({file.Path}) != 0)
        return false;
    const auto registered = RegisteredAssetId(file.Path, type);
    if (registered.IsNull() || (!id.IsNull() && id != registered))
        return false;
    id = registered;
    return true;
}
} // namespace

bool CreatorImagePlacement::Begin(Request request, const fs::path& project, std::shared_ptr<const std::string> bytes,
                                  const fs::path& source, JobSystem::JobChannel& jobs)
{
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (Busy() || !world || world->GetLifecycleResetGeneration() != request.View.Generation || !bytes ||
        request.View.Scene.empty() || project.empty() || Editor::GetCurrentEditorProjectPaths().projectRoot != project)
        return false;
    m_World = Editor::HistoryWorldRef(world);
    m_Project = project;
    m_Request = std::move(request);
    m_Deadline = Clock::now() + std::chrono::seconds(30);
    m_Writing = jobs.Submit([project, source, name = m_Request.Name, bytes = std::move(bytes)] {
        if (References::SaveBytes(project, *bytes).empty())
            return std::optional<Stored>{};
        return References::StoreImage(project, name, *bytes, source);
    });
    return m_Writing.IsValid();
}

bool CreatorImagePlacement::Poll(CreatorAssetSlots& slots, JobSystem::JobChannel& jobs, std::string& message)
{
    const auto fail = [&message](const char* reason) {
        message = reason;
        return true;
    };
    auto* world = m_World.Resolve();
    if (!world || world != EngineCore::GetInstance().GetPrimaryWorld() ||
        world->GetLifecycleResetGeneration() != m_Request.View.Generation ||
        Editor::GetCurrentEditorProjectPaths().projectRoot != m_Project)
        return fail("The scene changed. Choose a spot again.");
    if (Clock::now() >= m_Deadline)
        return fail("The image took too long to import. Check Assets and try again.");
    auto& assets = EngineCore::GetInstance().GetAssetManager();
    if (m_Writing.IsValid())
    {
        if (!m_Writing.IsDone())
            return false;
        auto& next = m_Texture ? m_Material : m_Texture;
        if (!m_Writing.TryGetResult(next) || !next)
            return fail("Cannot save this image in Assets. Check the folder and try again.");
        m_Writing = {};
        if (!Resolve(*m_Texture, AssetType::Texture, m_TextureId))
            return fail("The image changed or could not be imported.");
        if (!m_Request.View.Orthographic && !m_Material)
        {
            std::string path;
            if (!AssetRegistry::TryComputeCanonicalRelativePath(assets.GetAssetRoot(), m_Texture->Path, path))
                return fail("The selected image is outside the project.");
            m_Writing = jobs.Submit([project = m_Project, id = m_TextureId, path, alpha = m_Request.Transparent] {
                return References::StoreImageMaterial(project, id, path, alpha);
            });
            if (!m_Writing.IsValid())
                return fail("Cannot start saving the material.");
            return false;
        }
        if (m_Material && !Resolve(*m_Material, AssetType::Material, m_MaterialId))
            return fail("The image material could not be registered.");
    }
    const auto texture = assets.GetAssetOrRequestLoad(m_TextureId);
    if (texture.State == AssetRequestState::Loading)
        return false;
    const auto* image = dynamic_cast<const TextureAsset*>(texture.Instance.get());
    if (!image || image->GetGUID() != m_TextureId)
        return fail("The texture could not be loaded.");
    if (m_Material)
    {
        const auto material = assets.GetAssetOrRequestLoad(m_MaterialId);
        if (material.State == AssetRequestState::Loading)
            return false;
        const auto* asset = dynamic_cast<const MaterialAsset*>(material.Instance.get());
        if (!asset || asset->GetGUID() != m_MaterialId || !Resolve(*m_Material, AssetType::Material, m_MaterialId))
            return fail("The material changed before placement.");
        const auto& textures = asset->GetDocument().textures;
        for (const auto* slot : {"albedoMap", "emissiveMap"})
        {
            const auto binding = textures.find(slot);
            if (binding == textures.end() || binding->second != m_TextureId.ToString())
                return fail("The material no longer uses this image.");
        }
    }
    const auto frame = m_Request.View.FitImage(m_Request.Point, m_Request.Width, image->GetWidth(), image->GetHeight());
    if (!frame || !Resolve(*m_Texture, AssetType::Texture, m_TextureId))
        return fail("The image changed. Choose it again.");

    Editor::GameImage object;
    object.Name = PathToUtf8(PathFromUtf8(m_Request.Name).stem());
    object.Identity = GUID::Generate();
    object.Frame = *frame;
    object.TextureWidth = image->GetWidth();
    object.Texture = m_TextureId;
    object.Material = m_MaterialId;
    if (!slots.PlaceImage(*world, object, m_Request, *m_Texture, message))
        return true;
    message.clear();
    return true;
}
} // namespace GameEngine::CreatorSession
