#include <emscripten/emscripten.h>

extern "C" int GeStartWebPlayer();
extern "C" int GeTickWebPlayer();

namespace
{
void Frame(void*)
{
    if (!GeTickWebPlayer())
        emscripten_cancel_main_loop();
}
}

int main()
{
    const int result = GeStartWebPlayer();
    if (result == 0)
        emscripten_set_main_loop_arg(&Frame, nullptr, 0, 0);
    return result;
}
