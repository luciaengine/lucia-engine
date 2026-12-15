#include "AbiErrors.h"

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace GameEngine::WebLibrary
{

namespace
{

// The export in progress (the one a suspension holds), or empty.
std::string_view g_CallInProgress;

} // namespace

AbiCallScope::AbiCallScope(std::string_view call)
{
    if (!g_CallInProgress.empty())
    {
        m_Refused = true;
        SetLastError("{} was called while {} is suspended: no engine call may run until {} returns; await it "
                     "first.",
                     call, g_CallInProgress, g_CallInProgress);
        return;
    }
    g_CallInProgress = call;
}

AbiCallScope::~AbiCallScope()
{
    if (!m_Refused)
        g_CallInProgress = {};
}

} // namespace GameEngine::WebLibrary

extern "C"
{

/// The message of the last failed call. Callable at any time, during ge_create's suspension too.
#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
#endif
const char* ge_last_error()
{
    return GameEngine::PageResources::GetLastError().c_str();
}

} // extern "C"
