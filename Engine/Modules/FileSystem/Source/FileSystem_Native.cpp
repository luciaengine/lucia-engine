#include "FileSystem/FileSystem.h"
#include "Types/PathUtils.h"

namespace GameEngine::FileSystem
{

std::filesystem::path ProjectLibraryRoot()
{
    return {};
}

bool IsCaseSensitive()
{
#if defined(GE_PLATFORM_IOS)
    return true;
#else
    return kDefaultVolumeLetterCase == PathLetterCase::Kept;
#endif
}

} // namespace GameEngine::FileSystem
