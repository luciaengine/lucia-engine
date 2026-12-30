#include "Memory/MimallocBootstrap.h"

#if defined(GE_ENABLE_MIMALLOC) && GE_ENABLE_MIMALLOC
#include <mimalloc.h>

namespace
{
// Dynamic reference so mimalloc stays linked in executables even under aggressive dead-stripping.
const int g_MimallocBootstrapVersion = mi_version();
} // namespace

namespace GameEngine::Memory
{

int GetActiveMimallocVersion() noexcept
{
    return g_MimallocBootstrapVersion;
}

bool IsMimallocRedirected() noexcept
{
    return mi_is_redirected();
}

} // namespace GameEngine::Memory
#else
namespace GameEngine::Memory
{

int GetActiveMimallocVersion() noexcept
{
    return 0;
}

bool IsMimallocRedirected() noexcept
{
    return false;
}

} // namespace GameEngine::Memory
#endif
