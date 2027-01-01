#include "Core/StandardPaths.h"
#include "Core/ApplicationPaths.h"

#include "Core/Application.h" // PathUtils

namespace GameEngine
{
static std::filesystem::path& PlaytestDirectory()
{
    static std::filesystem::path directory;
    return directory;
}

void StandardPaths::SetPlaytestDirectory(const std::filesystem::path& directory)
{
    PlaytestDirectory() = directory;
}

static std::string SanitizeName(std::string_view appName)
{
    return ApplicationPaths::SanitizeForFolderName(appName);
}

std::filesystem::path StandardPaths::UserDataRoot(std::string_view appName)
{
    const std::string safe = SanitizeName(appName);
    if (!PlaytestDirectory().empty())
        return PlaytestDirectory() / "Data" / safe;
    return (ApplicationPaths::GetUserDataDirectory() / safe).lexically_normal();
}

std::filesystem::path StandardPaths::UserCacheRoot(std::string_view appName)
{
    const std::string safe = SanitizeName(appName);
    if (!PlaytestDirectory().empty())
        return PlaytestDirectory() / "Cache" / safe;
    return (ApplicationPaths::GetUserCacheDirectory() / safe).lexically_normal();
}

std::filesystem::path StandardPaths::UserLogsRoot(std::string_view appName)
{
    return (UserDataRoot(appName) / "Logs").lexically_normal();
}

std::filesystem::path StandardPaths::GameSavesRoot(std::string_view appName)
{
    const std::string safe = SanitizeName(appName);

    if (!PlaytestDirectory().empty())
        return PlaytestDirectory() / "Saves" / safe;

#if defined(_WIN32)
    // Conventional Windows location for games.
    return (ApplicationPaths::GetUserDocumentsDirectory() / "My Games" / safe).lexically_normal();
#elif defined(__APPLE__)
    return (UserDataRoot(appName) / "Saves").lexically_normal();
#else
    return (UserDataRoot(appName) / "saves").lexically_normal();
#endif
}

} // namespace GameEngine

