#include "Engine/GameUI/PlaytestFiles.h"

#include "Engine/GameUI/GameplayPlaytest.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/FormatNumber.h"
#include "Types/Sha256.h"

#include <cstdio>

namespace GameEngine::PlaytestFiles
{
std::string Digest(std::string_view bytes)
{
    std::string digest;
    AppendHexBytes(digest, Hashing::Sha256(bytes));
    return digest;
}

std::string Load(const std::filesystem::path& path, bool headless, nlohmann::json& plan, std::string& digest)
{
    ByteBuffer bytes;
    if (!ReadFileBytesShared(path, bytes, 256 * 1024) || !bytes.Size())
        return "Provide a readable playtest of at most 256 KiB.";

    auto request = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    const auto reason = GameplayPlaytest::Validate(request, headless);
    if (!reason.empty())
        return reason;

    digest = Digest(std::string_view(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    plan = std::move(request);
    return {};
}

bool WriteNew(const std::filesystem::path& path, std::string_view bytes)
{
#ifdef _WIN32
    std::FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wbx") != 0)
        return false;
#else
    std::FILE* file = std::fopen(path.c_str(), "wbx");
    if (!file)
        return false;
#endif
    const auto count = std::fwrite(bytes.data(), 1, bytes.size(), file);
    return std::fclose(file) == 0 && count == bytes.size();
}
} // namespace GameEngine::PlaytestFiles
