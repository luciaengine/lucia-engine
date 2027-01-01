#pragma once

#include "CreatorReferences.h"
#include "GameView/GameImage.h"
#include "JobSystem/JobChannel.h"

#include <chrono>

namespace GameEngine::CreatorSession
{
class CreatorAssetSlots;

/// A placement borrows one world. File writes run on the reference workers and
/// imports are polled on the main thread. Only the last step mutates the scene.
class CreatorImagePlacement
{
public:
    struct Request
    {
        Editor::GamePicture View;
        Mathematics::WorldPosition Point;
        std::string Author, Name, Parent;
        float Width = 0;
        bool Transparent = false;
    };

    bool Begin(Request request, const std::filesystem::path& project, std::shared_ptr<const std::string> bytes,
               const std::filesystem::path& source, JobSystem::JobChannel& jobs);
    bool Poll(CreatorAssetSlots& slots, JobSystem::JobChannel& jobs, std::string& message);
    bool Busy() const { return m_Writing.IsValid() || m_Texture.has_value(); }

private:
    Request m_Request;
    Editor::HistoryWorldRef m_World;
    std::filesystem::path m_Project;
    JobSystem::TaskHandle m_Writing;
    std::optional<References::StoredAsset> m_Texture, m_Material;
    GUID m_TextureId, m_MaterialId;
    std::chrono::steady_clock::time_point m_Deadline;
};
} // namespace GameEngine::CreatorSession
