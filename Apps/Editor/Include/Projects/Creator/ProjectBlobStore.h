#pragma once

#include "AssetCore/GUID.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/Sha256.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace GameEngine::Editor::ProjectBlobs
{
namespace fs = std::filesystem;

/// Shared immutable storage for project revisions and submitted references.
/// Callers validate the store directory and choose the extension.
inline std::string Digest(std::string_view bytes)
{
    std::string hex;
    AppendHexBytes(hex, Hashing::Sha256(bytes));
    return hex;
}

inline bool IsDigest(std::string_view id)
{
    return id.size() == 64 && id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

inline bool ReadVerified(const fs::path& path, size_t limit, std::string& bytes)
{
    const auto id = PathToUtf8(path.stem());
    if (!IsDigest(id) || !fs::is_regular_file(fs::symlink_status(path)))
        return false;
    SharedFileReader reader(path);
    const auto size = reader.Size();
    if (size < 0 || static_cast<uint64_t>(size) > limit)
        return false;
    bytes.resize(static_cast<size_t>(size));
    return reader.Read(bytes.data(), bytes.size()) == size && Digest(bytes) == id;
}

inline bool Publish(const fs::path& path, std::string_view bytes, uint64_t& newBytes)
{
    if (fs::symlink_status(path).type() != fs::file_type::not_found)
    {
        std::string stored;
        return ReadVerified(path, bytes.size(), stored) && stored == bytes;
    }
    const auto temp = path.parent_path() / (GUID::Generate().ToCompactString() + ".partial");
    std::ofstream out(temp, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    std::error_code ec;
    if (out)
        fs::rename(temp, path, ec);
    if (!out || ec)
    {
        fs::remove(temp, ec);
        return false;
    }
    newBytes += bytes.size();
    return true;
}
} // namespace GameEngine::Editor::ProjectBlobs
