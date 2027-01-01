#pragma once

#include "AssetCore/GUID.h"
#include "FileSystem/FileFacts.h"
#include "PromptFiles/PromptFile.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{
struct GameDirection;
}

namespace GameEngine::CreatorSession
{
struct Activity;
}

namespace GameEngine::CreatorSession::References
{
/// Original attachments are local immutable copies. These operations run on workers.
inline constexpr size_t kMaxAttachment = 256 * 1024 * 1024;
std::string SaveGuest(const std::filesystem::path& project, const Editor::GameDirection& guest);
std::string SaveBytes(const std::filesystem::path& project, std::string_view bytes);
bool ReadBytes(const std::filesystem::path& project, std::string_view digest, std::string& bytes,
               size_t limit = kMaxAttachment);

struct StoredAsset
{
    std::filesystem::path Path;
    std::string Digest;
    FileSystem::FileFacts Facts;
};

/// Publish a selected image in Assets only when the user places it in the game.
std::optional<StoredAsset> StoreImage(const std::filesystem::path& project, const std::string& name,
                                      std::string_view bytes, const std::filesystem::path& source = {});

std::optional<StoredAsset> StoreImageMaterial(const std::filesystem::path& project, const GUID& texture,
                                              const std::string& assetPath, bool transparent);

/// Both operations do file IO and belong on a worker. Index and content are
/// immutable. A changed or missing part refuses the entire draft.
std::string Save(const std::filesystem::path& project, std::span<const PromptFile> files);
std::vector<PromptFile> Read(const std::filesystem::path& project, std::string_view digest);

/// A worker reads an immutable attachment by digest. It never follows the path
/// of a dropped file or holds a pointer into the changing activity list.
struct Source
{
    enum class Kind { None, Pending, Manifest, Picture };
    Kind Type = Kind::None;
    std::string Digest, Name;
    std::vector<uint32_t> FrameTimesMs;

    bool operator==(const Source&) const = default;
    bool CanRead() const { return Type == Kind::Manifest || Type == Kind::Picture; }
};
Source ForActivity(const Activity* activity);
std::vector<PromptFile> Read(const std::filesystem::path& project, const Source& source);
} // namespace GameEngine::CreatorSession::References
