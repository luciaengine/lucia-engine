#include "JscCompat.h"

#ifdef GE_THREEJS_USE_JSC

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

struct JscPendingJob
{
    JSContext* ctx = nullptr;
    JSJobFunc* fn = nullptr;
    std::vector<JSValue> args;
};

struct JSRuntime
{
    JSContextGroupRef group = nullptr;
    void* opaque = nullptr;
    size_t maxStackSize = 0;
    std::deque<JscPendingJob> pendingJobs;
};

struct JSContext
{
    JSRuntime* rt = nullptr;
    JSGlobalContextRef jsc = nullptr;
    void* opaque = nullptr;
    JSValueRef pendingException = nullptr;
    JSValueRef promiseHelper = nullptr;
    JSObjectRef functionPrototype = nullptr;
};

namespace
{

constexpr uint8_t kTagObject = 0;
constexpr uint8_t kTagUndefined = 1;
constexpr uint8_t kTagNull = 2;
constexpr uint8_t kTagException = 3;
constexpr uint8_t kTagFalse = 4;
constexpr uint8_t kTagTrue = 5;
constexpr uint8_t kTagNumber = 6;
constexpr uint8_t kTagOther = 7;

struct JscCallable
{
    JSContext* ctx = nullptr;
    JSCFunction* fn = nullptr;
    JSCFunctionMagic* magicFn = nullptr;
    int magic = 0;
};

struct JscBufferReleaseInfo
{
    JSReallocArrayBufferDataFunc* fn = nullptr;
    void* opaque = nullptr;
};

void JscSetPendingException(JSContext* ctx, JSValueRef exc)
{
    if (!ctx)
        return;
    if (ctx->pendingException)
    {
        JSValueUnprotect(ctx->jsc, ctx->pendingException);
        ctx->pendingException = nullptr;
    }
    if (exc)
    {
        JSValueProtect(ctx->jsc, exc);
        ctx->pendingException = exc;
    }
}

uint8_t ClassifyJscValue(JSContextRef jsc, JSValueRef ref)
{
    if (!ref)
        return kTagUndefined;
    const JSType t = JSValueGetType(jsc, ref);
    switch (t)
    {
    case kJSTypeUndefined:
        return kTagUndefined;
    case kJSTypeNull:
        return kTagNull;
    case kJSTypeBoolean:
        return JSValueToBoolean(jsc, ref) ? kTagTrue : kTagFalse;
    case kJSTypeNumber:
        return kTagNumber;
    case kJSTypeObject:
        return kTagObject;
    case kJSTypeString:
    case kJSTypeSymbol:
    case kJSTypeBigInt:
    default:
        return kTagOther;
    }
}

JSValue JscWrapOwned(JSContext* ctx, JSValueRef ref)
{
    if (!ctx || !ref)
        return JS_UNDEFINED;
    const uint8_t tag = ClassifyJscValue(ctx->jsc, ref);
    if (tag == kTagUndefined)
        return JS_UNDEFINED;
    if (tag == kTagNull)
        return JS_NULL;
    if (tag == kTagFalse)
        return JSValue{nullptr, kTagFalse};
    if (tag == kTagTrue)
        return JSValue{nullptr, kTagTrue};
    JSValueProtect(ctx->jsc, ref);
    return JSValue{ref, tag};
}

JSValue JscWrapBorrowed(JSContext* ctx, JSValueRef ref)
{
    if (!ctx || !ref)
        return JS_UNDEFINED;
    const uint8_t tag = ClassifyJscValue(ctx->jsc, ref);
    if (tag == kTagUndefined)
        return JS_UNDEFINED;
    if (tag == kTagNull)
        return JS_NULL;
    if (tag == kTagFalse)
        return JSValue{nullptr, kTagFalse};
    if (tag == kTagTrue)
        return JSValue{nullptr, kTagTrue};
    return JSValue{ref, tag};
}

JSValueRef JscToRef(JSContext* ctx, JSValueConst v)
{
    if (!ctx)
        return nullptr;
    switch (v.tag)
    {
    case kTagUndefined:
        return JSValueMakeUndefined(ctx->jsc);
    case kTagNull:
        return JSValueMakeNull(ctx->jsc);
    case kTagException:
        return JSValueMakeUndefined(ctx->jsc);
    case kTagFalse:
        return JSValueMakeBoolean(ctx->jsc, false);
    case kTagTrue:
        return JSValueMakeBoolean(ctx->jsc, true);
    default:
        return v.ref ? v.ref : JSValueMakeUndefined(ctx->jsc);
    }
}

char* JsStringToMallocUtf8(JSStringRef str, size_t* outLen = nullptr)
{
    if (!str)
    {
        if (outLen)
            *outLen = 0;
        char* empty = static_cast<char*>(std::malloc(1));
        if (empty)
            empty[0] = '\0';
        return empty;
    }
    const size_t maxBytes = JSStringGetMaximumUTF8CStringSize(str);
    char* buf = static_cast<char*>(std::malloc(std::max<size_t>(maxBytes, 1u)));
    if (!buf)
        return nullptr;
    const size_t writtenWithNull = JSStringGetUTF8CString(str, buf, maxBytes);
    const size_t len = (writtenWithNull > 0u) ? (writtenWithNull - 1u) : std::strlen(buf);
    if (outLen)
        *outLen = len;
    return buf;
}

void JscCallableFinalize(JSObjectRef object)
{
    auto* c = static_cast<JscCallable*>(JSObjectGetPrivate(object));
    delete c;
}

JSValueRef JscCallableCall(JSContextRef /*jsc*/, JSObjectRef function, JSObjectRef thisObject, size_t argumentCount,
                           const JSValueRef arguments[], JSValueRef* exception)
{
    auto* c = static_cast<JscCallable*>(JSObjectGetPrivate(function));
    if (!c || !c->ctx)
        return JSValueMakeUndefined(nullptr);
    JSContext* ctx = c->ctx;

    std::vector<JSValue> argv(argumentCount);
    for (size_t i = 0; i < argumentCount; ++i)
        argv[i] = JscWrapBorrowed(ctx, arguments[i]);
    const JSValue thisVal = JscWrapBorrowed(ctx, thisObject);

    JSValue ret = JS_UNDEFINED;
    if (c->magicFn)
        ret = c->magicFn(ctx, thisVal, static_cast<int>(argumentCount), argv.empty() ? nullptr : argv.data(), c->magic);
    else if (c->fn)
        ret = c->fn(ctx, thisVal, static_cast<int>(argumentCount), argv.empty() ? nullptr : argv.data());

    if (ret.tag == kTagException)
    {
        if (exception)
        {
            if (ctx->pendingException)
            {
                *exception = ctx->pendingException;
                JSValueUnprotect(ctx->jsc, ctx->pendingException);
                ctx->pendingException = nullptr;
            }
            else
            {
                *exception = JSObjectMakeError(ctx->jsc, 0, nullptr, nullptr);
            }
        }
        return JSValueMakeUndefined(ctx->jsc);
    }

    JSValueRef outRef = JscToRef(ctx, ret);
    JS_FreeValue(ctx, ret);
    return outRef;
}

JSClassRef GetCallableClass()
{
    static JSClassRef sClass = []() {
        JSClassDefinition def = kJSClassDefinitionEmpty;
        def.attributes = kJSClassAttributeNoAutomaticPrototype;
        def.className = "LuciaNativeFunction";
        def.finalize = JscCallableFinalize;
        def.callAsFunction = JscCallableCall;
        return JSClassCreate(&def);
    }();
    return sClass;
}

void JscArrayBufferNoopDealloc(void* /*bytes*/, void* deallocCtx)
{
    delete static_cast<JscBufferReleaseInfo*>(deallocCtx);
}

void JscArrayBufferFreeDealloc(void* bytes, void* /*deallocCtx*/)
{
    std::free(bytes);
}

JSValue JscMakeError(JSContext* ctx, const char* prefix, const char* fmt, va_list ap)
{
    if (!ctx)
        return JS_EXCEPTION;
    char msgBuf[2048];
    std::vsnprintf(msgBuf, sizeof(msgBuf), fmt ? fmt : "", ap);
    std::string full;
    if (prefix && *prefix)
    {
        full = prefix;
        full += ": ";
    }
    full += msgBuf;

    JSStringRef s = JSStringCreateWithUTF8CString(full.c_str());
    JSValueRef arg = JSValueMakeString(ctx->jsc, s);
    JSStringRelease(s);
    JSValueRef exc = nullptr;
    JSObjectRef errObj = JSObjectMakeError(ctx->jsc, 1, &arg, &exc);
    JscSetPendingException(ctx, errObj ? errObj : exc);
    return JS_EXCEPTION;
}

JSTypedArrayType MapToJscTypedArrayType(JSTypedArrayEnum t)
{
    switch (t)
    {
    case JS_TYPED_ARRAY_UINT8C:
        return kJSTypedArrayTypeUint8ClampedArray;
    case JS_TYPED_ARRAY_INT8:
        return kJSTypedArrayTypeInt8Array;
    case JS_TYPED_ARRAY_UINT8:
        return kJSTypedArrayTypeUint8Array;
    case JS_TYPED_ARRAY_INT16:
        return kJSTypedArrayTypeInt16Array;
    case JS_TYPED_ARRAY_UINT16:
        return kJSTypedArrayTypeUint16Array;
    case JS_TYPED_ARRAY_INT32:
        return kJSTypedArrayTypeInt32Array;
    case JS_TYPED_ARRAY_UINT32:
        return kJSTypedArrayTypeUint32Array;
    case JS_TYPED_ARRAY_BIG_INT64:
        return kJSTypedArrayTypeBigInt64Array;
    case JS_TYPED_ARRAY_BIG_UINT64:
        return kJSTypedArrayTypeBigUint64Array;
    case JS_TYPED_ARRAY_FLOAT32:
        return kJSTypedArrayTypeFloat32Array;
    case JS_TYPED_ARRAY_FLOAT64:
        return kJSTypedArrayTypeFloat64Array;
    default:
        return kJSTypedArrayTypeUint8Array;
    }
}

int MapFromJscTypedArrayType(JSTypedArrayType t, size_t& outElemSize)
{
    switch (t)
    {
    case kJSTypedArrayTypeUint8ClampedArray:
        outElemSize = 1;
        return JS_TYPED_ARRAY_UINT8C;
    case kJSTypedArrayTypeInt8Array:
        outElemSize = 1;
        return JS_TYPED_ARRAY_INT8;
    case kJSTypedArrayTypeUint8Array:
        outElemSize = 1;
        return JS_TYPED_ARRAY_UINT8;
    case kJSTypedArrayTypeInt16Array:
        outElemSize = 2;
        return JS_TYPED_ARRAY_INT16;
    case kJSTypedArrayTypeUint16Array:
        outElemSize = 2;
        return JS_TYPED_ARRAY_UINT16;
    case kJSTypedArrayTypeInt32Array:
        outElemSize = 4;
        return JS_TYPED_ARRAY_INT32;
    case kJSTypedArrayTypeUint32Array:
        outElemSize = 4;
        return JS_TYPED_ARRAY_UINT32;
    case kJSTypedArrayTypeBigInt64Array:
        outElemSize = 8;
        return JS_TYPED_ARRAY_BIG_INT64;
    case kJSTypedArrayTypeBigUint64Array:
        outElemSize = 8;
        return JS_TYPED_ARRAY_BIG_UINT64;
    case kJSTypedArrayTypeFloat32Array:
        outElemSize = 4;
        return JS_TYPED_ARRAY_FLOAT32;
    case kJSTypedArrayTypeFloat64Array:
        outElemSize = 8;
        return JS_TYPED_ARRAY_FLOAT64;
    default:
        outElemSize = 0;
        return -1;
    }
}

} // namespace

JSRuntime* JS_NewRuntime()
{
    auto* rt = new JSRuntime();
    rt->group = JSContextGroupCreate();
    return rt;
}

void JS_FreeRuntime(JSRuntime* rt)
{
    if (!rt)
        return;
    rt->pendingJobs.clear();
    if (rt->group)
        JSContextGroupRelease(rt->group);
    delete rt;
}

void JS_SetMaxStackSize(JSRuntime* rt, size_t stackSize)
{
    if (rt)
        rt->maxStackSize = stackSize;
}

void JS_SetRuntimeOpaque(JSRuntime* rt, void* opaque)
{
    if (rt)
        rt->opaque = opaque;
}

void* JS_GetRuntimeOpaque(JSRuntime* rt)
{
    return rt ? rt->opaque : nullptr;
}

JSContext* JS_NewContext(JSRuntime* rt)
{
    if (!rt)
        return nullptr;
    auto* ctx = new JSContext();
    ctx->rt = rt;
    ctx->jsc = JSGlobalContextCreateInGroup(rt->group, nullptr);

    JSStringRef protoExpr = JSStringCreateWithUTF8CString("Function.prototype");
    JSValueRef fp = JSEvaluateScript(ctx->jsc, protoExpr, nullptr, nullptr, 0, nullptr);
    JSStringRelease(protoExpr);
    if (fp && JSValueIsObject(ctx->jsc, fp))
    {
        ctx->functionPrototype = JSValueToObject(ctx->jsc, fp, nullptr);
        if (ctx->functionPrototype)
            JSValueProtect(ctx->jsc, ctx->functionPrototype);
    }

    JSStringRef promExpr =
        JSStringCreateWithUTF8CString("(function(){var a,b,p=new Promise(function(r,j){a=r;b=j;});return[p,a,b];})");
    JSValueRef ph = JSEvaluateScript(ctx->jsc, promExpr, nullptr, nullptr, 0, nullptr);
    JSStringRelease(promExpr);
    if (ph && JSValueIsObject(ctx->jsc, ph))
    {
        ctx->promiseHelper = ph;
        JSValueProtect(ctx->jsc, ctx->promiseHelper);
    }

    return ctx;
}

void JS_FreeContext(JSContext* ctx)
{
    if (!ctx)
        return;
    for (auto it = ctx->rt->pendingJobs.begin(); it != ctx->rt->pendingJobs.end();)
    {
        if (it->ctx == ctx)
        {
            for (const JSValue& a : it->args)
                JS_FreeValue(ctx, a);
            it = ctx->rt->pendingJobs.erase(it);
        }
        else
        {
            ++it;
        }
    }
    if (ctx->pendingException)
        JSValueUnprotect(ctx->jsc, ctx->pendingException);
    if (ctx->functionPrototype)
        JSValueUnprotect(ctx->jsc, ctx->functionPrototype);
    if (ctx->promiseHelper)
        JSValueUnprotect(ctx->jsc, ctx->promiseHelper);
    if (ctx->jsc)
        JSGlobalContextRelease(ctx->jsc);
    delete ctx;
}

JSRuntime* JS_GetRuntime(JSContext* ctx)
{
    return ctx ? ctx->rt : nullptr;
}

void JS_SetContextOpaque(JSContext* ctx, void* opaque)
{
    if (ctx)
        ctx->opaque = opaque;
}

void* JS_GetContextOpaque(JSContext* ctx)
{
    return ctx ? ctx->opaque : nullptr;
}

JSGlobalContextRef JscGetNativeContext(JSContext* ctx)
{
    return ctx ? ctx->jsc : nullptr;
}

bool JS_IsUndefined(JSValueConst v)
{
    return v.tag == kTagUndefined;
}

bool JS_IsNull(JSValueConst v)
{
    return v.tag == kTagNull;
}

bool JS_IsException(JSValueConst v)
{
    return v.tag == kTagException;
}

bool JS_IsBool(JSValueConst v)
{
    return v.tag == kTagFalse || v.tag == kTagTrue;
}

bool JS_IsNumber(JSValueConst v)
{
    return v.tag == kTagNumber;
}

bool JS_IsObject(JSValueConst v)
{
    return v.tag == kTagObject && v.ref != nullptr;
}

bool JS_IsFunction(JSContext* ctx, JSValueConst v)
{
    if (!ctx || v.tag != kTagObject || !v.ref)
        return false;
    JSObjectRef obj = JSValueToObject(ctx->jsc, v.ref, nullptr);
    return obj && JSObjectIsFunction(ctx->jsc, obj);
}

bool JS_IsArrayCtx(JSContext* ctx, JSValueConst v)
{
    if (!ctx || v.tag != kTagObject || !v.ref)
        return false;
    return JSValueIsArray(ctx->jsc, v.ref);
}

bool JS_IsStringCtx(JSContext* ctx, JSValueConst v)
{
    if (!ctx || v.tag != kTagOther || !v.ref)
        return false;
    return JSValueIsString(ctx->jsc, v.ref);
}

JSValue JS_DupValue(JSContext* ctx, JSValueConst v)
{
    if (ctx && v.ref)
        JSValueProtect(ctx->jsc, v.ref);
    return v;
}

void JS_FreeValue(JSContext* ctx, JSValue v)
{
    if (ctx && v.ref)
        JSValueUnprotect(ctx->jsc, v.ref);
}

JSValue JS_NewObject(JSContext* ctx)
{
    if (!ctx)
        return JS_UNDEFINED;
    return JscWrapOwned(ctx, JSObjectMake(ctx->jsc, nullptr, nullptr));
}

JSValue JS_NewArray(JSContext* ctx)
{
    if (!ctx)
        return JS_UNDEFINED;
    JSValueRef exc = nullptr;
    JSObjectRef arr = JSObjectMakeArray(ctx->jsc, 0, nullptr, &exc);
    if (exc || !arr)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, arr);
}

JSValue JS_NewBool(JSContext* /*ctx*/, bool v)
{
    return JSValue{nullptr, v ? kTagTrue : kTagFalse};
}

JSValue JS_NewInt32(JSContext* ctx, int32_t v)
{
    return ctx ? JscWrapOwned(ctx, JSValueMakeNumber(ctx->jsc, static_cast<double>(v))) : JS_UNDEFINED;
}

JSValue JS_NewUint32(JSContext* ctx, uint32_t v)
{
    return ctx ? JscWrapOwned(ctx, JSValueMakeNumber(ctx->jsc, static_cast<double>(v))) : JS_UNDEFINED;
}

JSValue JS_NewInt64(JSContext* ctx, int64_t v)
{
    return ctx ? JscWrapOwned(ctx, JSValueMakeNumber(ctx->jsc, static_cast<double>(v))) : JS_UNDEFINED;
}

JSValue JS_NewFloat64(JSContext* ctx, double v)
{
    return ctx ? JscWrapOwned(ctx, JSValueMakeNumber(ctx->jsc, v)) : JS_UNDEFINED;
}

JSValue JS_NewBigUint64(JSContext* ctx, uint64_t v)
{
    if (!ctx)
        return JS_UNDEFINED;
    JSValueRef exc = nullptr;
    JSValueRef ref = JSBigIntCreateWithUInt64(ctx->jsc, v, &exc);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, ref);
}

JSValue JS_NewString(JSContext* ctx, const char* str)
{
    if (!ctx)
        return JS_UNDEFINED;
    JSStringRef s = JSStringCreateWithUTF8CString(str ? str : "");
    JSValueRef ref = JSValueMakeString(ctx->jsc, s);
    JSStringRelease(s);
    return JscWrapOwned(ctx, ref);
}

JSValue JS_NewStringLen(JSContext* ctx, const char* str, size_t len)
{
    if (!ctx)
        return JS_UNDEFINED;
    const std::string tmp(str ? str : "", len);
    return JS_NewString(ctx, tmp.c_str());
}

JSValue JS_NewUint8ArrayCopy(JSContext* ctx, const uint8_t* buf, size_t len)
{
    if (!ctx)
        return JS_UNDEFINED;
    JSValueRef exc = nullptr;
    JSObjectRef arr = JSObjectMakeTypedArray(ctx->jsc, kJSTypedArrayTypeUint8Array, len, &exc);
    if (exc || !arr)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    if (buf && len > 0u)
    {
        void* dst = JSObjectGetTypedArrayBytesPtr(ctx->jsc, arr, &exc);
        if (dst && !exc)
            std::memcpy(dst, buf, len);
    }
    return JscWrapOwned(ctx, arr);
}

JSValue JS_NewArrayBuffer(JSContext* ctx, uint8_t* buf, size_t len, size_t /*maxLen*/,
                          JSReallocArrayBufferDataFunc* /*reallocFunc*/, void* /*opaque*/, bool /*isShared*/)
{
    if (!ctx)
        return JS_UNDEFINED;
    JSValueRef exc = nullptr;
    JSObjectRef ab = JSObjectMakeArrayBufferWithBytesNoCopy(ctx->jsc, buf, len, JscArrayBufferNoopDealloc, nullptr, &exc);
    if (exc || !ab)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, ab);
}

JSValue JS_NewArrayBufferCopy(JSContext* ctx, const uint8_t* buf, size_t len)
{
    if (!ctx)
        return JS_UNDEFINED;
    void* copy = std::malloc(std::max<size_t>(1u, len));
    if (!copy)
        return JS_EXCEPTION;
    if (buf && len > 0u)
        std::memcpy(copy, buf, len);
    JSValueRef exc = nullptr;
    JSObjectRef ab =
        JSObjectMakeArrayBufferWithBytesNoCopy(ctx->jsc, copy, len, JscArrayBufferFreeDealloc, nullptr, &exc);
    if (exc || !ab)
    {
        std::free(copy);
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, ab);
}

void JS_DetachArrayBuffer(JSContext* ctx, JSValueConst obj)
{
    if (!ctx || !JS_IsObject(obj))
        return;
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue abCtor = JS_GetPropertyStr(ctx, g, "ArrayBuffer");
    JSValue proto = JS_GetPropertyStr(ctx, abCtor, "prototype");
    JSValue transfer = JS_GetPropertyStr(ctx, proto, "transfer");
    if (JS_IsFunction(ctx, transfer))
    {
        JSValue zero = JS_NewInt32(ctx, 0);
        JSValue res = JS_Call(ctx, transfer, obj, 1, &zero);
        JS_FreeValue(ctx, zero);
        JS_FreeValue(ctx, res);
    }
    JS_FreeValue(ctx, transfer);
    JS_FreeValue(ctx, proto);
    JS_FreeValue(ctx, abCtor);
    JS_FreeValue(ctx, g);
    if (ctx->pendingException)
        JscSetPendingException(ctx, nullptr);
}

JSValue JS_NewTypedArray(JSContext* ctx, int argc, JSValueConst* argv, JSTypedArrayEnum arrayType)
{
    if (!ctx)
        return JS_UNDEFINED;
    const JSTypedArrayType jscType = MapToJscTypedArrayType(arrayType);
    JSValueRef exc = nullptr;
    JSObjectRef arr = nullptr;

    if (argc >= 1 && argv && JS_IsObject(argv[0]))
    {
        JSObjectRef abObj = JSValueToObject(ctx->jsc, argv[0].ref, &exc);
        if (abObj && !exc)
        {
            if (argc >= 2 && !JS_IsUndefined(argv[1]))
            {
                int64_t offset = 0;
                JS_ToInt64(ctx, &offset, argv[1]);
                size_t byteLen = 0;
                if (argc >= 3 && !JS_IsUndefined(argv[2]))
                {
                    int64_t cnt = 0;
                    JS_ToInt64(ctx, &cnt, argv[2]);
                    byteLen = static_cast<size_t>(std::max<int64_t>(0, cnt));
                }
                else
                {
                    const size_t total = JSObjectGetArrayBufferByteLength(ctx->jsc, abObj, &exc);
                    const size_t offU = static_cast<size_t>(std::max<int64_t>(0, offset));
                    size_t elemSz = 1u;
                    switch (arrayType)
                    {
                    case JS_TYPED_ARRAY_INT16:
                    case JS_TYPED_ARRAY_UINT16:
                    case JS_TYPED_ARRAY_FLOAT16:
                        elemSz = 2u;
                        break;
                    case JS_TYPED_ARRAY_INT32:
                    case JS_TYPED_ARRAY_UINT32:
                    case JS_TYPED_ARRAY_FLOAT32:
                        elemSz = 4u;
                        break;
                    case JS_TYPED_ARRAY_BIG_INT64:
                    case JS_TYPED_ARRAY_BIG_UINT64:
                    case JS_TYPED_ARRAY_FLOAT64:
                        elemSz = 8u;
                        break;
                    default:
                        elemSz = 1u;
                        break;
                    }
                    byteLen = (total > offU) ? ((total - offU) / elemSz) : 0u;
                }
                arr = JSObjectMakeTypedArrayWithArrayBufferAndOffset(
                    ctx->jsc, jscType, abObj, static_cast<size_t>(std::max<int64_t>(0, offset)), byteLen, &exc);
            }
            else
            {
                arr = JSObjectMakeTypedArrayWithArrayBuffer(ctx->jsc, jscType, abObj, &exc);
            }
        }
    }
    else if (argc >= 1 && argv && JS_IsNumber(argv[0]))
    {
        int64_t len = 0;
        JS_ToInt64(ctx, &len, argv[0]);
        arr = JSObjectMakeTypedArray(ctx->jsc, jscType, static_cast<size_t>(std::max<int64_t>(0, len)), &exc);
    }
    else
    {
        arr = JSObjectMakeTypedArray(ctx->jsc, jscType, 0u, &exc);
    }

    if (exc || !arr)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, arr);
}

JSValue JS_NewCFunction(JSContext* ctx, JSCFunction* func, const char* /*name*/, int /*length*/)
{
    if (!ctx)
        return JS_UNDEFINED;
    auto* data = new JscCallable{ctx, func, nullptr, 0};
    JSObjectRef fnObj = JSObjectMake(ctx->jsc, GetCallableClass(), data);
    if (ctx->functionPrototype)
        JSObjectSetPrototype(ctx->jsc, fnObj, ctx->functionPrototype);
    return JscWrapOwned(ctx, fnObj);
}

JSValue JS_NewCFunctionMagic(JSContext* ctx, JSCFunctionMagic* func, const char* /*name*/, int /*length*/,
                             int /*cproto*/, int magic)
{
    if (!ctx)
        return JS_UNDEFINED;
    auto* data = new JscCallable{ctx, nullptr, func, magic};
    JSObjectRef fnObj = JSObjectMake(ctx->jsc, GetCallableClass(), data);
    if (ctx->functionPrototype)
        JSObjectSetPrototype(ctx->jsc, fnObj, ctx->functionPrototype);
    return JscWrapOwned(ctx, fnObj);
}

JSValue JS_NewPromiseCapability(JSContext* ctx, JSValue* resolvingFuncs)
{
    if (!ctx || !ctx->promiseHelper)
        return JS_EXCEPTION;
    JSValueRef exc = nullptr;
    JSObjectRef helperFn = JSValueToObject(ctx->jsc, ctx->promiseHelper, &exc);
    if (!helperFn || exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    JSValueRef tupleRef = JSObjectCallAsFunction(ctx->jsc, helperFn, nullptr, 0, nullptr, &exc);
    if (!tupleRef || exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    JSObjectRef tupleObj = JSValueToObject(ctx->jsc, tupleRef, &exc);
    if (!tupleObj || exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    JSValue p = JscWrapOwned(ctx, JSObjectGetPropertyAtIndex(ctx->jsc, tupleObj, 0, nullptr));
    if (resolvingFuncs)
    {
        resolvingFuncs[0] = JscWrapOwned(ctx, JSObjectGetPropertyAtIndex(ctx->jsc, tupleObj, 1, nullptr));
        resolvingFuncs[1] = JscWrapOwned(ctx, JSObjectGetPropertyAtIndex(ctx->jsc, tupleObj, 2, nullptr));
    }
    return p;
}

int JS_ToBool(JSContext* ctx, JSValueConst val)
{
    if (val.tag == kTagUndefined || val.tag == kTagNull || val.tag == kTagFalse || val.tag == kTagException)
        return 0;
    if (val.tag == kTagTrue)
        return 1;
    if (!ctx || !val.ref)
        return 0;
    return JSValueToBoolean(ctx->jsc, val.ref) ? 1 : 0;
}

int JS_ToInt32(JSContext* ctx, int32_t* pres, JSValueConst val)
{
    double d = 0.0;
    if (JS_ToFloat64(ctx, &d, val) < 0)
        return -1;
    if (pres)
    {
        if (!std::isfinite(d))
            *pres = 0;
        else
            *pres = static_cast<int32_t>(static_cast<int64_t>(d));
    }
    return 0;
}

int JS_ToUint32(JSContext* ctx, uint32_t* pres, JSValueConst val)
{
    double d = 0.0;
    if (JS_ToFloat64(ctx, &d, val) < 0)
        return -1;
    if (pres)
    {
        if (!std::isfinite(d))
            *pres = 0u;
        else
            *pres = static_cast<uint32_t>(static_cast<int64_t>(d));
    }
    return 0;
}

int JS_ToInt64(JSContext* ctx, int64_t* pres, JSValueConst val)
{
    double d = 0.0;
    if (JS_ToFloat64(ctx, &d, val) < 0)
        return -1;
    if (pres)
        *pres = std::isfinite(d) ? static_cast<int64_t>(d) : 0;
    return 0;
}

int JS_ToFloat64(JSContext* ctx, double* pres, JSValueConst val)
{
    if (val.tag == kTagFalse)
    {
        if (pres)
            *pres = 0.0;
        return 0;
    }
    if (val.tag == kTagTrue)
    {
        if (pres)
            *pres = 1.0;
        return 0;
    }
    if (val.tag == kTagNull)
    {
        if (pres)
            *pres = 0.0;
        return 0;
    }
    if (val.tag == kTagUndefined || val.tag == kTagException)
    {
        if (pres)
            *pres = NAN;
        return 0;
    }
    if (!ctx || !val.ref)
        return -1;
    JSValueRef exc = nullptr;
    const double d = JSValueToNumber(ctx->jsc, val.ref, &exc);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return -1;
    }
    if (pres)
        *pres = d;
    return 0;
}

int JS_ToBigUint64(JSContext* ctx, uint64_t* pres, JSValueConst val)
{
    if (!ctx)
        return -1;
    JSValueRef ref = JscToRef(ctx, val);
    JSValueRef exc = nullptr;
    const uint64_t u = JSValueToUInt64(ctx->jsc, ref, &exc);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return -1;
    }
    if (pres)
        *pres = u;
    return 0;
}

const char* JS_ToCStringLen(JSContext* ctx, size_t* plen, JSValueConst val)
{
    if (!ctx)
        return nullptr;
    JSValueRef ref = JscToRef(ctx, val);
    JSValueRef exc = nullptr;
    JSStringRef jstr = JSValueToStringCopy(ctx->jsc, ref, &exc);
    if (exc || !jstr)
    {
        JscSetPendingException(ctx, exc);
        return nullptr;
    }
    char* out = JsStringToMallocUtf8(jstr, plen);
    JSStringRelease(jstr);
    return out;
}

const char* JS_ToCString(JSContext* ctx, JSValueConst val)
{
    return JS_ToCStringLen(ctx, nullptr, val);
}

void JS_FreeCString(JSContext* /*ctx*/, const char* ptr)
{
    std::free(const_cast<char*>(ptr));
}

int JS_GetTypedArrayTypeCtx(JSContext* ctx, JSValueConst obj)
{
    if (!ctx || obj.tag != kTagObject || !obj.ref)
        return -1;
    JSValueRef exc = nullptr;
    const JSTypedArrayType t = JSValueGetTypedArrayType(ctx->jsc, obj.ref, &exc);
    if (exc)
        return -1;
    size_t unused = 0;
    return MapFromJscTypedArrayType(t, unused);
}

uint8_t* JS_GetUint8Array(JSContext* ctx, size_t* psize, JSValueConst val)
{
    if (!ctx || val.tag != kTagObject || !val.ref)
        return nullptr;
    JSValueRef exc = nullptr;
    const JSTypedArrayType t = JSValueGetTypedArrayType(ctx->jsc, val.ref, &exc);
    if (exc || t != kJSTypedArrayTypeUint8Array)
        return nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, val.ref, &exc);
    if (exc || !obj)
        return nullptr;
    const size_t byteOffset = JSObjectGetTypedArrayByteOffset(ctx->jsc, obj, &exc);
    const size_t byteLen = JSObjectGetTypedArrayByteLength(ctx->jsc, obj, &exc);
    void* ptr = JSObjectGetTypedArrayBytesPtr(ctx->jsc, obj, &exc);
    if (exc || !ptr)
        return nullptr;
    if (psize)
        *psize = byteLen;
    return static_cast<uint8_t*>(ptr) + byteOffset;
}

JSValue JS_GetTypedArrayBuffer(JSContext* ctx, JSValueConst val, size_t* pbyteOffset, size_t* pbyteLen,
                               size_t* pelemSize)
{
    if (!ctx || val.tag != kTagObject || !val.ref)
        return JS_ThrowTypeError(ctx, "Value is not a TypedArray");
    JSValueRef exc = nullptr;
    const JSTypedArrayType t = JSValueGetTypedArrayType(ctx->jsc, val.ref, &exc);
    size_t elemSz = 0;
    if (exc || MapFromJscTypedArrayType(t, elemSz) < 0)
        return JS_ThrowTypeError(ctx, "Value is not a TypedArray");

    JSObjectRef obj = JSValueToObject(ctx->jsc, val.ref, &exc);
    if (exc || !obj)
        return JS_ThrowTypeError(ctx, "Value is not a TypedArray");

    const size_t byteOffset = JSObjectGetTypedArrayByteOffset(ctx->jsc, obj, &exc);
    const size_t byteLen = JSObjectGetTypedArrayByteLength(ctx->jsc, obj, &exc);
    JSObjectRef ab = JSObjectGetTypedArrayBuffer(ctx->jsc, obj, &exc);
    if (exc || !ab)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    if (pbyteOffset)
        *pbyteOffset = byteOffset;
    if (pbyteLen)
        *pbyteLen = byteLen;
    if (pelemSize)
        *pelemSize = elemSz;
    return JscWrapOwned(ctx, ab);
}

uint8_t* JS_GetArrayBuffer(JSContext* ctx, size_t* psize, JSValueConst val)
{
    if (!ctx || val.tag != kTagObject || !val.ref)
        return nullptr;
    JSValueRef exc = nullptr;
    if (JSValueGetTypedArrayType(ctx->jsc, val.ref, &exc) != kJSTypedArrayTypeArrayBuffer || exc)
        return nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, val.ref, &exc);
    if (exc || !obj)
        return nullptr;
    const size_t byteLen = JSObjectGetArrayBufferByteLength(ctx->jsc, obj, &exc);
    void* ptr = JSObjectGetArrayBufferBytesPtr(ctx->jsc, obj, &exc);
    if (exc || !ptr)
        return nullptr;
    if (psize)
        *psize = byteLen;
    return static_cast<uint8_t*>(ptr);
}

JSAtom JS_NewAtom(JSContext* /*ctx*/, const char* str)
{
    return JSStringCreateWithUTF8CString(str ? str : "");
}

void JS_FreeAtom(JSContext* /*ctx*/, JSAtom atom)
{
    if (atom)
        JSStringRelease(atom);
}

const char* JS_AtomToCString(JSContext* /*ctx*/, JSAtom atom)
{
    return JsStringToMallocUtf8(atom, nullptr);
}

JSValue JS_GetGlobalObject(JSContext* ctx)
{
    if (!ctx)
        return JS_UNDEFINED;
    return JscWrapOwned(ctx, JSContextGetGlobalObject(ctx->jsc));
}

JSValue JS_GetProperty(JSContext* ctx, JSValueConst thisObj, JSAtom prop)
{
    if (!ctx || thisObj.tag != kTagObject || !thisObj.ref || !prop)
        return JS_UNDEFINED;
    JSValueRef exc = nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, thisObj.ref, &exc);
    if (!obj || exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    JSValueRef res = JSObjectGetProperty(ctx->jsc, obj, prop, &exc);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, res);
}

JSValue JS_GetPropertyStr(JSContext* ctx, JSValueConst thisObj, const char* prop)
{
    if (!ctx || !prop)
        return JS_UNDEFINED;
    JSStringRef s = JSStringCreateWithUTF8CString(prop);
    const JSValue out = JS_GetProperty(ctx, thisObj, s);
    JSStringRelease(s);
    return out;
}

JSValue JS_GetPropertyUint32(JSContext* ctx, JSValueConst thisObj, uint32_t idx)
{
    if (!ctx || thisObj.tag != kTagObject || !thisObj.ref)
        return JS_UNDEFINED;
    JSValueRef exc = nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, thisObj.ref, &exc);
    if (!obj || exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    JSValueRef res = JSObjectGetPropertyAtIndex(ctx->jsc, obj, idx, &exc);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, res);
}

int JS_SetPropertyStr(JSContext* ctx, JSValueConst thisObj, const char* prop, JSValue val)
{
    if (!ctx || thisObj.tag != kTagObject || !thisObj.ref || !prop)
    {
        JS_FreeValue(ctx, val);
        return -1;
    }
    JSValueRef exc = nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, thisObj.ref, &exc);
    if (!obj || exc)
    {
        JscSetPendingException(ctx, exc);
        JS_FreeValue(ctx, val);
        return -1;
    }
    JSStringRef s = JSStringCreateWithUTF8CString(prop);
    JSObjectSetProperty(ctx->jsc, obj, s, JscToRef(ctx, val), kJSPropertyAttributeNone, &exc);
    JSStringRelease(s);
    JS_FreeValue(ctx, val);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return -1;
    }
    return 1;
}

int JS_SetPropertyUint32(JSContext* ctx, JSValueConst thisObj, uint32_t idx, JSValue val)
{
    if (!ctx || thisObj.tag != kTagObject || !thisObj.ref)
    {
        JS_FreeValue(ctx, val);
        return -1;
    }
    JSValueRef exc = nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, thisObj.ref, &exc);
    if (!obj || exc)
    {
        JscSetPendingException(ctx, exc);
        JS_FreeValue(ctx, val);
        return -1;
    }
    JSObjectSetPropertyAtIndex(ctx->jsc, obj, idx, JscToRef(ctx, val), &exc);
    JS_FreeValue(ctx, val);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return -1;
    }
    return 1;
}

int JS_DefinePropertyValueStr(JSContext* ctx, JSValueConst thisObj, const char* prop, JSValue val, int /*flags*/)
{
    return JS_SetPropertyStr(ctx, thisObj, prop, val);
}

int JS_GetOwnPropertyNames(JSContext* ctx, JSPropertyEnum** ptab, uint32_t* plen, JSValueConst objVal, int /*flags*/)
{
    if (ptab)
        *ptab = nullptr;
    if (plen)
        *plen = 0;
    if (!ctx || objVal.tag != kTagObject || !objVal.ref || !ptab || !plen)
        return -1;

    JSValueRef exc = nullptr;
    JSObjectRef obj = JSValueToObject(ctx->jsc, objVal.ref, &exc);
    if (!obj || exc)
    {
        JscSetPendingException(ctx, exc);
        return -1;
    }
    JSPropertyNameArrayRef arr = JSObjectCopyPropertyNames(ctx->jsc, obj);
    const size_t count = arr ? JSPropertyNameArrayGetCount(arr) : 0u;
    if (count > 0u)
    {
        auto* tab = new JSPropertyEnum[count];
        for (size_t i = 0; i < count; ++i)
        {
            JSStringRef name = JSPropertyNameArrayGetNameAtIndex(arr, i);
            tab[i].is_enumerable = true;
            tab[i].atom = name ? JSStringRetain(name) : nullptr;
        }
        *ptab = tab;
        *plen = static_cast<uint32_t>(count);
    }
    if (arr)
        JSPropertyNameArrayRelease(arr);
    return 0;
}

void JS_FreePropertyEnum(JSContext* ctx, JSPropertyEnum* tab, uint32_t len)
{
    if (!tab)
        return;
    for (uint32_t i = 0; i < len; ++i)
        JS_FreeAtom(ctx, tab[i].atom);
    delete[] tab;
}

JSValue JS_Call(JSContext* ctx, JSValueConst funcObj, JSValueConst thisObj, int argc, JSValueConst* argv)
{
    if (!ctx || funcObj.tag != kTagObject || !funcObj.ref)
        return JS_EXCEPTION;
    JSValueRef exc = nullptr;
    JSObjectRef fn = JSValueToObject(ctx->jsc, funcObj.ref, &exc);
    if (!fn || exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    JSObjectRef thisRef =
        (thisObj.tag == kTagObject && thisObj.ref) ? JSValueToObject(ctx->jsc, thisObj.ref, nullptr) : nullptr;
    std::vector<JSValueRef> argRefs(static_cast<size_t>(std::max(0, argc)));
    for (int i = 0; i < argc; ++i)
        argRefs[static_cast<size_t>(i)] = JscToRef(ctx, argv[i]);

    JSValueRef res = JSObjectCallAsFunction(ctx->jsc, fn, thisRef, static_cast<size_t>(std::max(0, argc)),
                                            argRefs.empty() ? nullptr : argRefs.data(), &exc);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, res);
}

JSValue JS_Eval(JSContext* ctx, const char* input, size_t inputLen, const char* filename, int /*evalFlags*/)
{
    if (!ctx || !input)
        return JS_EXCEPTION;
    const std::string codeStr(input, inputLen);
    JSStringRef scriptStr = JSStringCreateWithUTF8CString(codeStr.c_str());
    JSStringRef fileStr = JSStringCreateWithUTF8CString(filename ? filename : "<eval>");
    JSValueRef exc = nullptr;
    JSValueRef res = JSEvaluateScript(ctx->jsc, scriptStr, nullptr, fileStr, 1, &exc);
    JSStringRelease(scriptStr);
    JSStringRelease(fileStr);
    if (exc)
    {
        JscSetPendingException(ctx, exc);
        return JS_EXCEPTION;
    }
    return JscWrapOwned(ctx, res);
}

JSValue JS_ThrowInternalError(JSContext* ctx, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    JSValue v = JscMakeError(ctx, "InternalError", fmt, ap);
    va_end(ap);
    return v;
}

JSValue JS_ThrowReferenceError(JSContext* ctx, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    JSValue v = JscMakeError(ctx, "ReferenceError", fmt, ap);
    va_end(ap);
    return v;
}

JSValue JS_ThrowTypeError(JSContext* ctx, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    JSValue v = JscMakeError(ctx, "TypeError", fmt, ap);
    va_end(ap);
    return v;
}

JSValue JS_GetException(JSContext* ctx)
{
    if (!ctx || !ctx->pendingException)
        return JS_UNDEFINED;
    JSValueRef ref = ctx->pendingException;
    ctx->pendingException = nullptr;
    const uint8_t tag = ClassifyJscValue(ctx->jsc, ref);
    if (tag == kTagUndefined)
    {
        JSValueUnprotect(ctx->jsc, ref);
        return JS_UNDEFINED;
    }
    if (tag == kTagNull)
    {
        JSValueUnprotect(ctx->jsc, ref);
        return JS_NULL;
    }
    if (tag == kTagFalse || tag == kTagTrue)
    {
        JSValueUnprotect(ctx->jsc, ref);
        return JSValue{nullptr, tag};
    }
    return JSValue{ref, tag}; // Transfers existing JSValueProtect ownership cleanly
}

int JS_EnqueueJob(JSContext* ctx, JSJobFunc* jobFunc, int argc, JSValueConst* argv)
{
    if (!ctx || !ctx->rt || !jobFunc)
        return -1;
    JscPendingJob job;
    job.ctx = ctx;
    job.fn = jobFunc;
    job.args.reserve(static_cast<size_t>(std::max(0, argc)));
    for (int i = 0; i < argc; ++i)
        job.args.push_back(JS_DupValue(ctx, argv[i]));
    ctx->rt->pendingJobs.push_back(std::move(job));
    return 0;
}

int JS_ExecutePendingJob(JSRuntime* rt, JSContext** pctx)
{
    if (!rt || rt->pendingJobs.empty())
    {
        if (pctx)
            *pctx = nullptr;
        return 0;
    }
    JscPendingJob job = std::move(rt->pendingJobs.front());
    rt->pendingJobs.pop_front();
    if (pctx)
        *pctx = job.ctx;

    JSValue res = job.fn(job.ctx, static_cast<int>(job.args.size()), job.args.empty() ? nullptr : job.args.data());
    for (const JSValue& arg : job.args)
        JS_FreeValue(job.ctx, arg);
    if (JS_IsException(res))
        return -1;
    JS_FreeValue(job.ctx, res);
    return 1;
}

#endif // GE_THREEJS_USE_JSC
