#pragma once

// The failure side of the WebLibrary C ABI (Apps/WebLibrary/ts/src/abi.ts): the return codes,
// the message ge_last_error hands back, the strings a call returns, and the one call-order rule
// the module enforces itself: no export runs while another is suspended.

#include "Engine/PageResources/PageErrors.h"

#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace GameEngine::WebLibrary
{

using PageResources::kFailed;
using PageResources::kInvalidAsset;
using PageResources::kOk;
using PageResources::RequireRenderer;
using PageResources::ReturnString;
using PageResources::SetLastError;

/// One export's run, from entry to return. JavaScript is single-threaded, so another export can
/// only arrive while this one is suspended under ASYNCIFY (ge_create and ge_shutdown wait on the
/// browser; any call that reaches a GPU wait can), and an unwind does not destroy this object:
/// the mark stays set for the whole suspension. A call made in that window is refused, with
/// the last error naming both calls, because it would run on top of the suspended stack.
/// ge_last_error takes no scope: it is callable at any time.
class AbiCallScope
{
public:
    explicit AbiCallScope(std::string_view call);
    ~AbiCallScope();
    AbiCallScope(const AbiCallScope&) = delete;
    AbiCallScope& operator=(const AbiCallScope&) = delete;

    /// True when another export was in progress: the caller returns its failure value at once.
    bool Refused() const { return m_Refused; }

private:
    bool m_Refused = false;
};

} // namespace GameEngine::WebLibrary
