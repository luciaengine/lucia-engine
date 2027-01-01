#include "AbiMainThread.h"
#include "WebScriptModules.gen.h"
#include "Scripting/ScriptingABI.h"

#include <emscripten/emscripten.h>

#include <cstdint>
#include <limits>
#include <string_view>

// The web editor links the generated tables statically. Resolve only the exports the
// managed table loader uses. Each table still validates its own hash and byte size.
extern "C" GE_API uintptr_t GE_CDECL GE_WebScriptExport(const char* exportName)
{
    if (!exportName)
        return 0;
    const std::string_view name(exportName);
    if (name == "GE_GetLastScriptError")
        return reinterpret_cast<uintptr_t>(&GE_GetLastScriptError);
#define GE_FIND_SCRIPT_MODULE(Module) \
    if (name == "GE_" #Module "_GetInterface") \
        return reinterpret_cast<uintptr_t>(&GE_##Module##_GetInterface);
    GE_WEB_SCRIPT_MODULES(GE_FIND_SCRIPT_MODULE)
#undef GE_FIND_SCRIPT_MODULE
    return 0;
}

namespace GameEngine::ScriptingAbi
{
// The frame loop offers one positive ticket. The worker claims it once by negating it.
// Ending the JS dispatch also expires any outstanding ticket if the call failed on entry.
extern "C" EMSCRIPTEN_KEEPALIVE int GeBeginBrowserScriptDispatch()
{
    if (!EngineCore::GetInstance().IsMainThread() || WebDispatch::Offered.load() != 0)
        return 0;
    static int sequence = 0;
    sequence = sequence == std::numeric_limits<int>::max() ? 1 : sequence + 1;
    WebDispatch::Offered.store(sequence);
    return sequence;
}

extern "C" EMSCRIPTEN_KEEPALIVE void GeEndBrowserScriptDispatch(int ticket)
{
    if (!EngineCore::GetInstance().IsMainThread() || ticket <= 0)
        return;
    if (const auto current = WebDispatch::Offered.load(); current == ticket || current == -ticket)
        WebDispatch::Offered.store(0);
}

extern "C" GE_API int GE_CDECL GE_WebEnterScriptDispatch(int ticket)
{
    if (ticket <= 0 || OnWebScriptWorker())
        return 0;
    int expected = ticket;
    if (!WebDispatch::Offered.compare_exchange_strong(expected, -ticket))
        return 0;
    WebDispatch::Claimed = ticket;
    return 1;
}

extern "C" GE_API void GE_CDECL GE_WebLeaveScriptDispatch()
{
    WebDispatch::Claimed = 0;
}
} // namespace GameEngine::ScriptingAbi
