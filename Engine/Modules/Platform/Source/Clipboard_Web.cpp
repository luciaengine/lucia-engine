// Browser Paste supplies external text through the user's paste event. Editor
// commands can always read and write the tab's own clipboard synchronously.

#include "Platform/Clipboard.h"

#include <emscripten/em_js.h>

#include <cstdlib>
#include <string>

EM_JS(char*, GeWebClipboardRead, (), {
    const text = globalThis.geEditorPastedText ?? globalThis.geEditorClipboardText;
    return typeof text === "string" ? stringToNewUTF8(text) : 0;
});

EM_JS(void, GeWebClipboardWrite, (const char* utf8), {
    const text = UTF8ToString(utf8);
    globalThis.geEditorClipboardText = text;

    // A copy from a user gesture can also publish to the system clipboard
    // through the browser's copy event. The tab copy survives a declined command.
    if (typeof document === "undefined")
        return;
    const write = event => {
        if (event.clipboardData) {
            event.clipboardData.setData("text/plain", text);
            event.preventDefault();
        }
    };
    document.addEventListener("copy", write, true);
    try {
        document.execCommand("copy");
    } catch (error) {
        // The browser may reject a system copy outside its user gesture.
    } finally {
        document.removeEventListener("copy", write, true);
    }
});

namespace GameEngine
{
namespace Platform
{

std::string GetClipboardText()
{
    char* text = GeWebClipboardRead();
    if (text == nullptr)
        return {};
    std::string result(text);
    std::free(text);
    return result;
}

void SetClipboardText(const char* utf8)
{
    if (utf8 != nullptr)
        GeWebClipboardWrite(utf8);
}

} // namespace Platform
} // namespace GameEngine
