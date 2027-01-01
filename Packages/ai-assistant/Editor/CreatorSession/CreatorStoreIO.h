#pragma once

#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <string_view>
#include <nlohmann/json.hpp>

namespace GameEngine::CreatorSession::StoreIO
{
/// Project-local state lives below .lucia/creator-session. Never follow a
/// redirected folder or replace a file we could not read.
inline bool SafeFile(const std::filesystem::path& path, int levels = 3)
{
    namespace fs = std::filesystem;
    auto file = path;
    for (int level = 0; level < levels && !file.empty(); ++level)
    {
        std::error_code error;
        const auto status = fs::symlink_status(file, error);
        if (status.type() != fs::file_type::not_found &&
            (error || !(level ? fs::is_directory(status) : fs::is_regular_file(status))))
            return false;
        file = file.parent_path();
    }
    return true;
}

inline bool Save(const std::filesystem::path& path, const nlohmann::json& data, std::string& error)
{
    std::error_code ec;
    if (SafeFile(path))
    {
        if (!path.parent_path().empty())
            std::filesystem::create_directories(path.parent_path(), ec);
        if (!ec && FileSystem::ReplaceFileContents(path, data.dump(2) + "\n"))
        {
            error.clear();
            return true;
        }
    }
    error = "Could not save " + PathToUtf8(path.filename()) + ". Check the project folder and permissions.";
    return false;
}

template<class Store>
bool Load(Store& store, const std::filesystem::path& path,
          std::initializer_list<std::string_view> arrays, std::string& error)
{
    ByteBuffer bytes;
    if (SafeFile(path) && ReadFileBytesShared(path, bytes) && bytes.Size())
    {
        const auto data = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
        if (data.is_object() && std::ranges::all_of(arrays, [&](auto key) {
                const auto found = data.find(key);
                return found != data.end() && found->is_array();
            }))
        {
            try
            {
                return store.LoadFromJson(data, error);
            }
            catch (const nlohmann::json::exception&)
            {
                // A valid JSON value can still have the wrong schema.
            }
        }
    }
    error = "Could not read " + PathToUtf8(path.filename()) + ". The original file has been preserved.";
    return false;
}
} // namespace GameEngine::CreatorSession::StoreIO
