#pragma once

#ifdef GE_THREEJS_USE_JSC
#include "JscCompat.h"
#else
#include <quickjs.h>

inline int JS_GetTypedArrayTypeCtx(JSContext* /*ctx*/, JSValueConst obj)
{
    return JS_GetTypedArrayType(obj);
}

inline bool JS_IsArrayCtx(JSContext* /*ctx*/, JSValueConst obj)
{
    return JS_IsArray(obj) != 0;
}
#endif
