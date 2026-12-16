#pragma once

#ifdef GE_THREEJS_USE_JSC

#include <JavaScriptCore/JavaScriptCore.h>

#include <cstddef>
#include <cstdint>

struct JSRuntime;
struct JSContext;

using JSAtom = JSStringRef;

struct JSValue
{
    JSValueRef ref = nullptr;
    uint8_t tag = 0; // 0 = Object, 1 = Undefined, 2 = Null, 3 = Exception, 4 = False, 5 = True, 6 = Number, 7 = Other
};

using JSValueConst = JSValue;

struct JSPropertyEnum
{
    bool is_enumerable = true;
    JSAtom atom = nullptr;
};

using JSCFunction = JSValue(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
using JSCFunctionMagic = JSValue(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv, int magic);
using JSJobFunc = JSValue(JSContext* ctx, int argc, JSValueConst* argv);
using JSReallocArrayBufferDataFunc = void*(void* opaque, void* ptr, size_t size);

enum JSTypedArrayEnum
{
    JS_TYPED_ARRAY_UINT8C = 0,
    JS_TYPED_ARRAY_INT8,
    JS_TYPED_ARRAY_UINT8,
    JS_TYPED_ARRAY_INT16,
    JS_TYPED_ARRAY_UINT16,
    JS_TYPED_ARRAY_INT32,
    JS_TYPED_ARRAY_UINT32,
    JS_TYPED_ARRAY_BIG_INT64,
    JS_TYPED_ARRAY_BIG_UINT64,
    JS_TYPED_ARRAY_FLOAT16,
    JS_TYPED_ARRAY_FLOAT32,
    JS_TYPED_ARRAY_FLOAT64,
};

inline constexpr JSAtom JS_ATOM_NULL = nullptr;
inline constexpr JSValue JS_UNDEFINED{nullptr, 1};
inline constexpr JSValue JS_NULL{nullptr, 2};
inline constexpr JSValue JS_EXCEPTION{nullptr, 3};
inline constexpr JSValue JS_FALSE{nullptr, 4};

inline constexpr int JS_PROP_C_W_E = 0x07;
inline constexpr int JS_GPN_STRING_MASK = 1 << 0;
inline constexpr int JS_GPN_ENUM_ONLY = 1 << 4;
inline constexpr int JS_EVAL_TYPE_GLOBAL = 0;
inline constexpr int JS_EVAL_TYPE_MODULE = 1;
inline constexpr int JS_CFUNC_generic_magic = 1;

JSRuntime* JS_NewRuntime();
void JS_FreeRuntime(JSRuntime* rt);
void JS_SetMaxStackSize(JSRuntime* rt, size_t stackSize);
void JS_SetRuntimeOpaque(JSRuntime* rt, void* opaque);
void* JS_GetRuntimeOpaque(JSRuntime* rt);

JSContext* JS_NewContext(JSRuntime* rt);
void JS_FreeContext(JSContext* ctx);
JSRuntime* JS_GetRuntime(JSContext* ctx);
void JS_SetContextOpaque(JSContext* ctx, void* opaque);
void* JS_GetContextOpaque(JSContext* ctx);

JSGlobalContextRef JscGetNativeContext(JSContext* ctx);

bool JS_IsUndefined(JSValueConst v);
bool JS_IsNull(JSValueConst v);
bool JS_IsException(JSValueConst v);
bool JS_IsBool(JSContext* ctx, JSValueConst v);
bool JS_IsNumber(JSContext* ctx, JSValueConst v);
bool JS_IsObject(JSValueConst v);
bool JS_IsFunction(JSContext* ctx, JSValueConst v);
bool JS_IsArrayCtx(JSContext* ctx, JSValueConst v);
bool JS_IsStringCtx(JSContext* ctx, JSValueConst v);

// Overload helper for callers without ctx where QuickJS uses 1-arg JS_IsBool/JS_IsNumber/JS_IsObject:
// Keep exact 1-arg QuickJS signatures where existing code omits ctx by packing kind bits in tag or checking via active ctx.
bool JS_IsBool(JSValueConst v);
bool JS_IsNumber(JSValueConst v);

JSValue JS_DupValue(JSContext* ctx, JSValueConst v);
void JS_FreeValue(JSContext* ctx, JSValue v);

JSValue JS_NewObject(JSContext* ctx);
JSValue JS_NewArray(JSContext* ctx);
JSValue JS_NewBool(JSContext* ctx, bool v);
JSValue JS_NewInt32(JSContext* ctx, int32_t v);
JSValue JS_NewUint32(JSContext* ctx, uint32_t v);
JSValue JS_NewInt64(JSContext* ctx, int64_t v);
JSValue JS_NewFloat64(JSContext* ctx, double v);
JSValue JS_NewBigUint64(JSContext* ctx, uint64_t v);
JSValue JS_NewString(JSContext* ctx, const char* str);
JSValue JS_NewStringLen(JSContext* ctx, const char* str, size_t len);
JSValue JS_NewUint8ArrayCopy(JSContext* ctx, const uint8_t* buf, size_t len);
JSValue JS_NewArrayBuffer(JSContext* ctx, uint8_t* buf, size_t len, size_t maxLen,
                          JSReallocArrayBufferDataFunc* reallocFunc, void* opaque, bool isShared);
JSValue JS_NewArrayBufferCopy(JSContext* ctx, const uint8_t* buf, size_t len);
void JS_DetachArrayBuffer(JSContext* ctx, JSValueConst obj);
JSValue JS_NewTypedArray(JSContext* ctx, int argc, JSValueConst* argv, JSTypedArrayEnum arrayType);
JSValue JS_NewCFunction(JSContext* ctx, JSCFunction* func, const char* name, int length);
JSValue JS_NewCFunctionMagic(JSContext* ctx, JSCFunctionMagic* func, const char* name, int length,
                             int cproto, int magic);
JSValue JS_NewPromiseCapability(JSContext* ctx, JSValue* resolvingFuncs);

int JS_ToBool(JSContext* ctx, JSValueConst val);
int JS_ToInt32(JSContext* ctx, int32_t* pres, JSValueConst val);
int JS_ToUint32(JSContext* ctx, uint32_t* pres, JSValueConst val);
int JS_ToInt64(JSContext* ctx, int64_t* pres, JSValueConst val);
int JS_ToFloat64(JSContext* ctx, double* pres, JSValueConst val);
int JS_ToBigUint64(JSContext* ctx, uint64_t* pres, JSValueConst val);
const char* JS_ToCStringLen(JSContext* ctx, size_t* plen, JSValueConst val);
const char* JS_ToCString(JSContext* ctx, JSValueConst val);
void JS_FreeCString(JSContext* ctx, const char* ptr);

int JS_GetTypedArrayTypeCtx(JSContext* ctx, JSValueConst obj);
uint8_t* JS_GetUint8Array(JSContext* ctx, size_t* psize, JSValueConst val);
JSValue JS_GetTypedArrayBuffer(JSContext* ctx, JSValueConst val, size_t* pbyteOffset, size_t* pbyteLen,
                               size_t* pelemSize);
uint8_t* JS_GetArrayBuffer(JSContext* ctx, size_t* psize, JSValueConst val);

JSAtom JS_NewAtom(JSContext* ctx, const char* str);
void JS_FreeAtom(JSContext* ctx, JSAtom atom);
const char* JS_AtomToCString(JSContext* ctx, JSAtom atom);

JSValue JS_GetGlobalObject(JSContext* ctx);
JSValue JS_GetProperty(JSContext* ctx, JSValueConst thisObj, JSAtom prop);
JSValue JS_GetPropertyStr(JSContext* ctx, JSValueConst thisObj, const char* prop);
JSValue JS_GetPropertyUint32(JSContext* ctx, JSValueConst thisObj, uint32_t idx);
int JS_SetPropertyStr(JSContext* ctx, JSValueConst thisObj, const char* prop, JSValue val);
int JS_SetPropertyUint32(JSContext* ctx, JSValueConst thisObj, uint32_t idx, JSValue val);
int JS_DefinePropertyValueStr(JSContext* ctx, JSValueConst thisObj, const char* prop, JSValue val, int flags);
int JS_GetOwnPropertyNames(JSContext* ctx, JSPropertyEnum** ptab, uint32_t* plen, JSValueConst obj, int flags);
void JS_FreePropertyEnum(JSContext* ctx, JSPropertyEnum* tab, uint32_t len);

JSValue JS_Call(JSContext* ctx, JSValueConst funcObj, JSValueConst thisObj, int argc, JSValueConst* argv);
JSValue JS_Eval(JSContext* ctx, const char* input, size_t inputLen, const char* filename, int evalFlags);

JSValue JS_ThrowInternalError(JSContext* ctx, const char* fmt, ...);
JSValue JS_ThrowReferenceError(JSContext* ctx, const char* fmt, ...);
JSValue JS_ThrowTypeError(JSContext* ctx, const char* fmt, ...);
JSValue JS_GetException(JSContext* ctx);

int JS_EnqueueJob(JSContext* ctx, JSJobFunc* jobFunc, int argc, JSValueConst* argv);
int JS_ExecutePendingJob(JSRuntime* rt, JSContext** pctx);

#endif // GE_THREEJS_USE_JSC
