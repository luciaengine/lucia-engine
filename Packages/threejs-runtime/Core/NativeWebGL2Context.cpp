#include "NativeWebGL2Context.h"

#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#if defined(__APPLE__)
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <OpenGL/gl3ext.h>
#include "NativeGlLoader.h"
#define GE_THREEJS_HAS_NATIVE_GL 1
#elif defined(GE_THREEJS_HAS_GLFW_GL)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#define GE_THREEJS_DEFINE_GL_MACROS
#include "NativeGlLoader.h"
#if defined(__linux__)
#include <dlfcn.h>
#endif
#define GE_THREEJS_HAS_NATIVE_GL 1
#else
#define GE_THREEJS_HAS_NATIVE_GL 0
#endif

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

// WebGL-specific constants not in desktop gl3.h
constexpr uint32_t kGlUnpackFlipYWebgl = 0x9240u;
constexpr uint32_t kGlUnpackPremultiplyAlphaWebgl = 0x9241u;
constexpr uint32_t kGlContextLostWebgl = 0x9242u;
constexpr uint32_t kGlUnpackColorspaceConversionWebgl = 0x9243u;
constexpr uint32_t kGlBrowserDefaultWebgl = 0x9244u;
constexpr uint32_t kGlUnmaskedVendorWebgl = 0x9245u;
constexpr uint32_t kGlUnmaskedRendererWebgl = 0x9246u;
constexpr uint32_t kGlMaxVertexUniformVectors = 0x8DFBu;
constexpr uint32_t kGlMaxVaryingVectors = 0x8DFCu;
constexpr uint32_t kGlMaxFragmentUniformVectors = 0x8DFDu;
constexpr uint32_t kGlImplementationColorReadType = 0x8B9Au;
constexpr uint32_t kGlImplementationColorReadFormat = 0x8B9Bu;
constexpr uint32_t kGlRedBits = 0x0D52u;
constexpr uint32_t kGlGreenBits = 0x0D53u;
constexpr uint32_t kGlBlueBits = 0x0D54u;
constexpr uint32_t kGlAlphaBits = 0x0D55u;
constexpr uint32_t kGlDepthBits = 0x0D56u;
constexpr uint32_t kGlStencilBits = 0x0D57u;
constexpr uint32_t kGlTextureMaxAnisotropyExt = 0x84FEu;
constexpr uint32_t kGlMaxTextureMaxAnisotropyExt = 0x84FFu;

#ifndef GL_HALF_FLOAT_OES
constexpr uint32_t kGlHalfFloatOes = 0x8D61u;
#else
constexpr uint32_t kGlHalfFloatOes = GL_HALF_FLOAT_OES;
#endif

std::mutex g_WebGL2RegistryMutex;
std::unordered_map<JSContext*, NativeWebGL2Context*> g_WebGL2Registry;

void RegisterWebGL2Context(JSContext* ctx, NativeWebGL2Context* inst)
{
    if (!ctx)
        return;
    std::lock_guard<std::mutex> lock(g_WebGL2RegistryMutex);
    g_WebGL2Registry[ctx] = inst;
}

void UnregisterWebGL2Context(JSContext* ctx, NativeWebGL2Context* inst)
{
    if (!ctx)
        return;
    std::lock_guard<std::mutex> lock(g_WebGL2RegistryMutex);
    const auto it = g_WebGL2Registry.find(ctx);
    if (it != g_WebGL2Registry.end() && it->second == inst)
        g_WebGL2Registry.erase(it);
}

bool IsIdentChar(char c)
{
    const unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || uc == '_';
}

std::string ReplaceWholeWord(std::string_view src, std::string_view from, std::string_view to)
{
    if (from.empty() || src.find(from) == std::string_view::npos)
        return std::string(src);
    std::string out;
    out.reserve(src.size() + 32u);
    size_t i = 0;
    while (i < src.size())
    {
        if (i + from.size() <= src.size() && src.substr(i, from.size()) == from)
        {
            const bool leftOk = (i == 0) || !IsIdentChar(src[i - 1u]);
            const bool rightOk = (i + from.size() == src.size()) || !IsIdentChar(src[i + from.size()]);
            if (leftOk && rightOk)
            {
                out.append(to);
                i += from.size();
                continue;
            }
        }
        out.push_back(src[i]);
        ++i;
    }
    return out;
}

std::string TrimLeft(std::string_view sv)
{
    size_t i = 0;
    while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i])))
        ++i;
    return std::string(sv.substr(i));
}

JSValue MakeGlHandle(JSContext* ctx, uint32_t id)
{
    if (id == 0u)
        return JS_NULL;
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "__glId", JS_NewUint32(ctx, id));
    return obj;
}

uint32_t ExtractGlId(JSContext* ctx, JSValueConst val)
{
    if (JS_IsNull(val) || JS_IsUndefined(val))
        return 0u;
    if (JS_IsNumber(val))
    {
        uint32_t id = 0u;
        JS_ToUint32(ctx, &id, val);
        return id;
    }
    if (JS_IsObject(val))
    {
        JSValue prop = JS_GetPropertyStr(ctx, val, "__glId");
        uint32_t id = 0u;
        if (JS_IsNumber(prop))
            JS_ToUint32(ctx, &id, prop);
        JS_FreeValue(ctx, prop);
        return id;
    }
    return 0u;
}

JSValue MakeUniformLocHandle(JSContext* ctx, uint32_t progId, int32_t loc)
{
    if (loc < 0)
        return JS_NULL;
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "__glLoc", JS_NewInt32(ctx, loc));
    JS_SetPropertyStr(ctx, obj, "__glProg", JS_NewUint32(ctx, progId));
    return obj;
}

int32_t ExtractUniformLoc(JSContext* ctx, JSValueConst val)
{
    if (JS_IsNull(val) || JS_IsUndefined(val))
        return -1;
    if (JS_IsNumber(val))
    {
        int32_t loc = -1;
        JS_ToInt32(ctx, &loc, val);
        return loc;
    }
    if (JS_IsObject(val))
    {
        JSValue prop = JS_GetPropertyStr(ctx, val, "__glLoc");
        int32_t loc = -1;
        if (JS_IsNumber(prop))
            JS_ToInt32(ctx, &loc, prop);
        JS_FreeValue(ctx, prop);
        return loc;
    }
    return -1;
}

bool ExtractArrayDataView(JSContext* ctx, JSValueConst val, size_t elemOffsetArg, size_t elemLengthArg, bool hasElemLength,
                          std::vector<uint8_t>& outCopy, const uint8_t*& outPtr, size_t& outByteLen)
{
    outPtr = nullptr;
    outByteLen = 0;
    if (JS_IsNull(val) || JS_IsUndefined(val))
        return true;

    // Raw ArrayBuffer
    size_t abSize = 0;
    if (uint8_t* rawAb = JS_GetArrayBuffer(ctx, &abSize, val))
    {
        const size_t start = std::min(elemOffsetArg, abSize);
        const size_t avail = abSize - start;
        const size_t len = hasElemLength ? std::min(elemLengthArg, avail) : avail;
        outCopy.assign(rawAb + start, rawAb + start + len);
        outPtr = outCopy.data();
        outByteLen = outCopy.size();
        return true;
    }

    // TypedArray / DataView
    size_t byteOffset = 0, byteLen = 0, bytesPerElem = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &byteOffset, &byteLen, &bytesPerElem);
    if (JS_IsException(ab))
    {
        JSValue exc = JS_GetException(ctx);
        JS_FreeValue(ctx, exc);
        return false;
    }
    size_t backingSize = 0;
    uint8_t* raw = JS_GetArrayBuffer(ctx, &backingSize, ab);
    bool ok = false;
    if (raw && byteOffset + byteLen <= backingSize)
    {
        const size_t elemSz = std::max<size_t>(1u, bytesPerElem);
        const size_t sliceStart = std::min(elemOffsetArg * elemSz, byteLen);
        const size_t sliceAvail = byteLen - sliceStart;
        const size_t wantBytes = hasElemLength ? std::min(elemLengthArg * elemSz, sliceAvail) : sliceAvail;
        outCopy.assign(raw + byteOffset + sliceStart, raw + byteOffset + sliceStart + wantBytes);
        outPtr = outCopy.data();
        outByteLen = outCopy.size();
        ok = true;
    }
    JS_FreeValue(ctx, ab);
    return ok;
}

template <typename T>
bool ExtractNumericValues(JSContext* ctx, JSValueConst val, size_t elemOffsetArg, size_t elemLengthArg,
                          bool hasElemLength, std::vector<T>& out)
{
    out.clear();
    std::vector<uint8_t> tmp;
    const uint8_t* ptr = nullptr;
    size_t bytes = 0;
    if (ExtractArrayDataView(ctx, val, elemOffsetArg, elemLengthArg, hasElemLength, tmp, ptr, bytes) && ptr &&
        bytes >= sizeof(T))
    {
        const size_t count = bytes / sizeof(T);
        out.resize(count);
        std::memcpy(out.data(), ptr, count * sizeof(T));
        return true;
    }
    if (JS_IsArrayCtx(ctx, val))
    {
        JSValue lv = JS_GetPropertyStr(ctx, val, "length");
        uint32_t n = 0;
        JS_ToUint32(ctx, &n, lv);
        JS_FreeValue(ctx, lv);
        const size_t s = std::min<size_t>(elemOffsetArg, n);
        const size_t cnt = hasElemLength ? std::min(elemLengthArg, n - s) : (n - s);
        out.resize(cnt);
        for (size_t i = 0; i < cnt; ++i)
        {
            JSValue el = JS_GetPropertyUint32(ctx, val, static_cast<uint32_t>(s + i));
            if constexpr (std::is_same_v<T, float>)
            {
                double d = 0.0;
                JS_ToFloat64(ctx, &d, el);
                out[i] = static_cast<float>(d);
            }
            else if constexpr (std::is_same_v<T, uint32_t>)
            {
                uint32_t u = 0;
                JS_ToUint32(ctx, &u, el);
                out[i] = u;
            }
            else
            {
                int32_t iv = 0;
                JS_ToInt32(ctx, &iv, el);
                out[i] = iv;
            }
            JS_FreeValue(ctx, el);
        }
        return !out.empty();
    }
    return false;
}

#if GE_THREEJS_HAS_NATIVE_GL
void MapSizedInternalFormatToBaseAndType(GLenum internalFmt, GLenum& outFormat, GLenum& outType)
{
    switch (internalFmt)
    {
    case GL_R8: outFormat = GL_RED; outType = GL_UNSIGNED_BYTE; return;
    case GL_R8_SNORM: outFormat = GL_RED; outType = GL_BYTE; return;
    case GL_R16F: outFormat = GL_RED; outType = GL_HALF_FLOAT; return;
    case GL_R32F: outFormat = GL_RED; outType = GL_FLOAT; return;
    case GL_R8UI: outFormat = GL_RED_INTEGER; outType = GL_UNSIGNED_BYTE; return;
    case GL_R8I: outFormat = GL_RED_INTEGER; outType = GL_BYTE; return;
    case GL_R16UI: outFormat = GL_RED_INTEGER; outType = GL_UNSIGNED_SHORT; return;
    case GL_R16I: outFormat = GL_RED_INTEGER; outType = GL_SHORT; return;
    case GL_R32UI: outFormat = GL_RED_INTEGER; outType = GL_UNSIGNED_INT; return;
    case GL_R32I: outFormat = GL_RED_INTEGER; outType = GL_INT; return;
    case GL_RG8: outFormat = GL_RG; outType = GL_UNSIGNED_BYTE; return;
    case GL_RG8_SNORM: outFormat = GL_RG; outType = GL_BYTE; return;
    case GL_RG16F: outFormat = GL_RG; outType = GL_HALF_FLOAT; return;
    case GL_RG32F: outFormat = GL_RG; outType = GL_FLOAT; return;
    case GL_RG8UI: outFormat = GL_RG_INTEGER; outType = GL_UNSIGNED_BYTE; return;
    case GL_RG8I: outFormat = GL_RG_INTEGER; outType = GL_BYTE; return;
    case GL_RG16UI: outFormat = GL_RG_INTEGER; outType = GL_UNSIGNED_SHORT; return;
    case GL_RG16I: outFormat = GL_RG_INTEGER; outType = GL_SHORT; return;
    case GL_RG32UI: outFormat = GL_RG_INTEGER; outType = GL_UNSIGNED_INT; return;
    case GL_RG32I: outFormat = GL_RG_INTEGER; outType = GL_INT; return;
    case GL_RGB8:
    case GL_SRGB8:
        outFormat = GL_RGB; outType = GL_UNSIGNED_BYTE; return;
    case GL_RGB565: outFormat = GL_RGB; outType = GL_UNSIGNED_SHORT_5_6_5; return;
    case GL_R11F_G11F_B10F: outFormat = GL_RGB; outType = GL_UNSIGNED_INT_10F_11F_11F_REV; return;
    case GL_RGB9_E5: outFormat = GL_RGB; outType = GL_UNSIGNED_INT_5_9_9_9_REV; return;
    case GL_RGB16F: outFormat = GL_RGB; outType = GL_HALF_FLOAT; return;
    case GL_RGB32F: outFormat = GL_RGB; outType = GL_FLOAT; return;
    case GL_RGBA8:
    case GL_SRGB8_ALPHA8:
        outFormat = GL_RGBA; outType = GL_UNSIGNED_BYTE; return;
    case GL_RGBA8_SNORM: outFormat = GL_RGBA; outType = GL_BYTE; return;
    case GL_RGB5_A1: outFormat = GL_RGBA; outType = GL_UNSIGNED_SHORT_5_5_5_1; return;
    case GL_RGBA4: outFormat = GL_RGBA; outType = GL_UNSIGNED_SHORT_4_4_4_4; return;
    case GL_RGB10_A2: outFormat = GL_RGBA; outType = GL_UNSIGNED_INT_2_10_10_10_REV; return;
    case GL_RGBA16F: outFormat = GL_RGBA; outType = GL_HALF_FLOAT; return;
    case GL_RGBA32F: outFormat = GL_RGBA; outType = GL_FLOAT; return;
    case GL_RGBA8UI: outFormat = GL_RGBA_INTEGER; outType = GL_UNSIGNED_BYTE; return;
    case GL_RGBA8I: outFormat = GL_RGBA_INTEGER; outType = GL_BYTE; return;
    case GL_RGBA16UI: outFormat = GL_RGBA_INTEGER; outType = GL_UNSIGNED_SHORT; return;
    case GL_RGBA16I: outFormat = GL_RGBA_INTEGER; outType = GL_SHORT; return;
    case GL_RGBA32UI: outFormat = GL_RGBA_INTEGER; outType = GL_UNSIGNED_INT; return;
    case GL_RGBA32I: outFormat = GL_RGBA_INTEGER; outType = GL_INT; return;
    case GL_DEPTH_COMPONENT16: outFormat = GL_DEPTH_COMPONENT; outType = GL_UNSIGNED_SHORT; return;
    case GL_DEPTH_COMPONENT24:
    case GL_DEPTH_COMPONENT32F:
        outFormat = GL_DEPTH_COMPONENT;
        outType = (internalFmt == GL_DEPTH_COMPONENT32F) ? GL_FLOAT : GL_UNSIGNED_INT;
        return;
    case GL_DEPTH24_STENCIL8:
    case GL_DEPTH32F_STENCIL8:
        outFormat = GL_DEPTH_STENCIL;
        outType = (internalFmt == GL_DEPTH32F_STENCIL8) ? GL_FLOAT_32_UNSIGNED_INT_24_8_REV : GL_UNSIGNED_INT_24_8;
        return;
    default:
        outFormat = GL_RGBA;
        outType = GL_UNSIGNED_BYTE;
        return;
    }
}

GLenum NormalizeGlType(GLenum type)
{
    if (type == kGlHalfFloatOes)
        return GL_HALF_FLOAT;
    return type;
}

GLenum NormalizeRenderbufferFormat(uint32_t fmt)
{
    switch (fmt)
    {
    case GL_DEPTH_STENCIL: return GL_DEPTH24_STENCIL8;
    case GL_DEPTH_COMPONENT: return GL_DEPTH_COMPONENT24;
    case GL_RGBA: return GL_RGBA8;
    case GL_RGB: return GL_RGB8;
    default: return static_cast<GLenum>(fmt);
    }
}

size_t ComputePixelByteStride(GLenum format, GLenum type)
{
    size_t channels = 0u;
    switch (format)
    {
    case GL_RED:
    case GL_RED_INTEGER:
    case GL_DEPTH_COMPONENT:
    case GL_ALPHA:
        channels = 1u;
        break;
    case GL_RG:
    case GL_RG_INTEGER:
        channels = 2u;
        break;
    case GL_RGB:
    case GL_RGB_INTEGER:
        channels = 3u;
        break;
    case GL_RGBA:
    case GL_RGBA_INTEGER:
        channels = 4u;
        break;
    default:
        return 0u;
    }

    switch (NormalizeGlType(type))
    {
    case GL_BYTE:
    case GL_UNSIGNED_BYTE:
        return channels * 1u;
    case GL_SHORT:
    case GL_UNSIGNED_SHORT:
    case GL_HALF_FLOAT:
        return channels * 2u;
    case GL_INT:
    case GL_UNSIGNED_INT:
    case GL_FLOAT:
        return channels * 4u;
    default:
        return 0u;
    }
}

void ApplyUnpackPixelTransforms(std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, GLenum format,
                                GLenum type, bool flipY, bool premulAlpha, uint32_t depth = 1u)
{
    if (pixels.empty() || width == 0u || height == 0u || depth == 0u)
        return;
    const size_t pixelBytes = ComputePixelByteStride(format, type);
    if (pixelBytes == 0u)
        return;
    const size_t rowBytes = static_cast<size_t>(width) * pixelBytes;
    const size_t sliceBytes = rowBytes * static_cast<size_t>(height);
    const size_t totalBytes = sliceBytes * static_cast<size_t>(depth);
    if (pixels.size() < totalBytes)
        return;
    if (premulAlpha && format == GL_RGBA && type == GL_UNSIGNED_BYTE)
    {
        for (size_t i = 0; i + 3u < totalBytes; i += 4u)
        {
            const uint32_t a = pixels[i + 3u];
            if (a < 255u)
            {
                pixels[i + 0u] = static_cast<uint8_t>((pixels[i + 0u] * a + 127u) / 255u);
                pixels[i + 1u] = static_cast<uint8_t>((pixels[i + 1u] * a + 127u) / 255u);
                pixels[i + 2u] = static_cast<uint8_t>((pixels[i + 2u] * a + 127u) / 255u);
            }
        }
    }
    if (flipY && height > 1u)
    {
        std::vector<uint8_t> tmp(rowBytes);
        for (uint32_t z = 0; z < depth; ++z)
        {
            uint8_t* sliceBase = pixels.data() + static_cast<size_t>(z) * sliceBytes;
            for (uint32_t y = 0; y < height / 2u; ++y)
            {
                uint8_t* top = sliceBase + static_cast<size_t>(y) * rowBytes;
                uint8_t* bot = sliceBase + static_cast<size_t>(height - 1u - y) * rowBytes;
                std::memcpy(tmp.data(), top, rowBytes);
                std::memcpy(top, bot, rowBytes);
                std::memcpy(bot, tmp.data(), rowBytes);
            }
        }
    }
}
#endif

#if defined(__linux__) && defined(GE_THREEJS_HAS_GLFW_GL)
namespace Egl
{
using Boolean = unsigned int;
using Int = int32_t;
using Enum = unsigned int;
using Attrib = intptr_t;
using Display = void*;
using Config = void*;
using Context = void*;
using Surface = void*;

constexpr Enum kPlatformSurfacelessMesa = 0x31DDu;
constexpr Enum kOpenGlApi = 0x30A2u;
constexpr Int kSurfaceType = 0x3033;
constexpr Int kPbufferBit = 0x0001;
constexpr Int kRenderableType = 0x3040;
constexpr Int kOpenGlBit = 0x0008;
constexpr Int kContextMajorVersion = 0x3098;
constexpr Int kContextMinorVersion = 0x30FB;
constexpr Int kContextOpenGlProfileMask = 0x30FD;
constexpr Int kContextOpenGlCoreProfileBit = 0x0001;
constexpr Int kWidth = 0x3057;
constexpr Int kHeight = 0x3058;
constexpr Int kExtensions = 0x3055;
constexpr Int kNone = 0x3038;

struct Api
{
    void* Library = nullptr;
    bool Loaded = false;
    GlLoader::GlProcAddressFn (*GetProcAddress)(const char*) = nullptr;
    Display (*GetPlatformDisplay)(Enum, void*, const Attrib*) = nullptr;
    Display (*GetPlatformDisplayExt)(Enum, void*, const Int*) = nullptr;
    Display (*GetDisplay)(void*) = nullptr;
    Boolean (*Initialize)(Display, Int*, Int*) = nullptr;
    Boolean (*BindApi)(Enum) = nullptr;
    Boolean (*ChooseConfig)(Display, const Int*, Config*, Int, Int*) = nullptr;
    Context (*CreateContext)(Display, Config, Context, const Int*) = nullptr;
    Surface (*CreatePbufferSurface)(Display, Config, const Int*) = nullptr;
    Boolean (*MakeCurrent)(Display, Surface, Surface, Context) = nullptr;
    Context (*GetCurrentContext)() = nullptr;
    Boolean (*DestroySurface)(Display, Surface) = nullptr;
    Boolean (*DestroyContext)(Display, Context) = nullptr;
    Boolean (*Terminate)(Display) = nullptr;
    const char* (*QueryString)(Display, Int) = nullptr;
    Int (*GetError)() = nullptr;

    template <typename Fn>
    bool ResolveRequired(Fn& fn, const char* name, std::string& outError)
    {
        void* symbol = dlsym(Library, name);
        if (!symbol)
        {
            outError = std::string("EGL symbol missing: ") + name;
            return false;
        }
        fn = reinterpret_cast<Fn>(symbol);
        return true;
    }

    template <typename Fn>
    void ResolveOptional(Fn& fn, const char* name)
    {
        if (void* symbol = dlsym(Library, name))
            fn = reinterpret_cast<Fn>(symbol);
    }

    bool Load(std::string& outError)
    {
        Library = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!Library)
            Library = dlopen("libEGL.so", RTLD_LAZY | RTLD_LOCAL);
        if (!Library)
        {
            const char* detail = dlerror();
            outError = std::string("libEGL unavailable: ") + (detail ? detail : "unknown error");
            return false;
        }
        ResolveOptional(GetPlatformDisplay, "eglGetPlatformDisplay");
        ResolveOptional(GetPlatformDisplayExt, "eglGetPlatformDisplayEXT");
        Loaded = ResolveRequired(GetProcAddress, "eglGetProcAddress", outError) &&
                 ResolveRequired(GetDisplay, "eglGetDisplay", outError) &&
                 ResolveRequired(Initialize, "eglInitialize", outError) &&
                 ResolveRequired(BindApi, "eglBindAPI", outError) &&
                 ResolveRequired(ChooseConfig, "eglChooseConfig", outError) &&
                 ResolveRequired(CreateContext, "eglCreateContext", outError) &&
                 ResolveRequired(CreatePbufferSurface, "eglCreatePbufferSurface", outError) &&
                 ResolveRequired(MakeCurrent, "eglMakeCurrent", outError) &&
                 ResolveRequired(GetCurrentContext, "eglGetCurrentContext", outError) &&
                 ResolveRequired(DestroySurface, "eglDestroySurface", outError) &&
                 ResolveRequired(DestroyContext, "eglDestroyContext", outError) &&
                 ResolveRequired(Terminate, "eglTerminate", outError) &&
                 ResolveRequired(QueryString, "eglQueryString", outError) &&
                 ResolveRequired(GetError, "eglGetError", outError);
        return Loaded;
    }
};

struct SharedState
{
    std::mutex Mutex;
    Api Api;
    Display DisplayHandle = nullptr;
    bool Initialized = false;
    uint32_t References = 0;

    bool Acquire(Display& outDisplay, std::string& outError)
    {
        std::lock_guard<std::mutex> lock(Mutex);
        if (!Initialized)
        {
            if (!Api.Loaded && !Api.Load(outError))
                return false;
            Display candidate = nullptr;
            if (Api.GetPlatformDisplay)
                candidate = Api.GetPlatformDisplay(kPlatformSurfacelessMesa, nullptr, nullptr);
            else if (Api.GetPlatformDisplayExt)
                candidate = Api.GetPlatformDisplayExt(kPlatformSurfacelessMesa, nullptr, nullptr);
            auto initialize = [this](Display display) -> bool {
                if (!display)
                    return false;
                Int major = 0;
                Int minor = 0;
                if (!Api.Initialize(display, &major, &minor))
                    return false;
                DisplayHandle = display;
                return true;
            };
            if (!initialize(candidate) && !initialize(Api.GetDisplay(nullptr)))
            {
                std::ostringstream code;
                code << "0x" << std::hex << static_cast<uint32_t>(Api.GetError());
                outError = "eglInitialize failed with error " + code.str();
                return false;
            }
            Initialized = true;
        }
        ++References;
        outDisplay = DisplayHandle;
        return true;
    }

    void Release(Display display)
    {
        std::lock_guard<std::mutex> lock(Mutex);
        if (References == 0u)
            return;
        --References;
        if (References == 0u && Initialized && DisplayHandle == display)
        {
            Api.MakeCurrent(display, nullptr, nullptr, nullptr);
            Api.Terminate(display);
            DisplayHandle = nullptr;
            Initialized = false;
        }
    }
};

SharedState& Shared()
{
    static SharedState state;
    return state;
}

std::string FormatError(Api& api)
{
    std::ostringstream code;
    code << "0x" << std::hex << static_cast<uint32_t>(api.GetError());
    return code.str();
}

bool CreateContext(Display& outDisplay, Surface& outSurface, Context& outContext, std::string& outError)
{
    Display display = nullptr;
    if (!Shared().Acquire(display, outError))
        return false;
    Api& api = Shared().Api;
    auto fail = [&api, &outError, display](const char* message) {
        outError = std::string(message) + " (EGL error " + FormatError(api) + ")";
        Shared().Release(display);
        return false;
    };
    if (!api.BindApi(kOpenGlApi))
        return fail("eglBindAPI(OpenGL) failed");
    const Int configAttribs[] = {kSurfaceType, kPbufferBit, kRenderableType, kOpenGlBit, kNone};
    Config config = nullptr;
    Int configCount = 0;
    if (!api.ChooseConfig(display, configAttribs, &config, 1, &configCount) || configCount < 1 || !config)
        return fail("No EGL OpenGL config with pbuffer support");
    const Int contextAttribs[] = {kContextMajorVersion, 4, kContextMinorVersion, 1,
                                  kContextOpenGlProfileMask, kContextOpenGlCoreProfileBit, kNone};
    Context context = api.CreateContext(display, config, nullptr, contextAttribs);
    if (!context)
        return fail("eglCreateContext failed for OpenGL 4.1 Core");
    Surface surface = nullptr;
    bool bound = false;
    const char* extensions = api.QueryString(display, kExtensions);
    if (extensions && std::strstr(extensions, "EGL_KHR_surfaceless_context"))
        bound = api.MakeCurrent(display, nullptr, nullptr, context) != 0u;
    if (!bound)
    {
        const Int surfaceAttribs[] = {kWidth, 1, kHeight, 1, kNone};
        surface = api.CreatePbufferSurface(display, config, surfaceAttribs);
        if (surface)
            bound = api.MakeCurrent(display, surface, surface, context) != 0u;
    }
    if (!bound)
    {
        outError = "eglMakeCurrent failed for OpenGL 4.1 Core (EGL error " + FormatError(api) + ")";
        if (surface)
            api.DestroySurface(display, surface);
        api.DestroyContext(display, context);
        Shared().Release(display);
        return false;
    }
    outDisplay = display;
    outSurface = surface;
    outContext = context;
    return true;
}

void DestroyContext(Display display, Surface surface, Context context)
{
    if (!display || !context)
        return;
    Api& api = Shared().Api;
    if (api.GetCurrentContext() == context)
        api.MakeCurrent(display, nullptr, nullptr, nullptr);
    if (surface)
        api.DestroySurface(display, surface);
    api.DestroyContext(display, context);
    Shared().Release(display);
}

GlLoader::GlProcAddressFn ResolveGlProc(const char* name)
{
    Api& api = Shared().Api;
    if (api.GetProcAddress)
    {
        if (GlLoader::GlProcAddressFn proc = api.GetProcAddress(name))
            return proc;
    }
    static void* glLibrary = []() -> void* {
        void* handle = dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!handle)
            handle = dlopen("libOpenGL.so.0", RTLD_LAZY | RTLD_LOCAL);
        return handle;
    }();
    return glLibrary ? reinterpret_cast<GlLoader::GlProcAddressFn>(dlsym(glLibrary, name)) : nullptr;
}
} // namespace Egl
#endif

} // namespace

struct NativeWebGL2Context::GlState
{
#if defined(__APPLE__)
    CGLContextObj CglContext = nullptr;
    bool HasContext() const { return CglContext != nullptr; }
#elif defined(GE_THREEJS_HAS_GLFW_GL)
    GLFWwindow* GlfwWindow = nullptr;
#if defined(__linux__)
    Egl::Display EglDisplay = nullptr;
    Egl::Surface EglSurface = nullptr;
    Egl::Context EglContext = nullptr;
#endif
    bool HasContext() const
    {
#if defined(__linux__)
        if (EglContext)
            return true;
#endif
        return GlfwWindow != nullptr;
    }
#else
    bool HasContext() const { return false; }
#endif
#if GE_THREEJS_HAS_NATIVE_GL
    GLuint DefaultFbo = 0;
    GLuint DefaultColorRbo = 0;
    GLuint DefaultDepthStencilRbo = 0;
    GLuint FallbackVao = 0;
    bool DefaultFboAllocated = false;
#endif
    std::unordered_map<uint32_t, bool> ShaderIsVertex;
};

NativeWebGL2Context::~NativeWebGL2Context()
{
    Shutdown();
}

std::string NativeWebGL2Context::TranslateWebGLShaderToGl410(std::string_view source, bool isVertex)
{
    const bool isEs300 = (source.find("#version 300 es") != std::string_view::npos);
    std::istringstream iss{std::string(source)};
    std::string line;
    std::string body;
    body.reserve(source.size() + 256u);

    while (std::getline(iss, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string trimmed = TrimLeft(line);
        if (trimmed.rfind("#version", 0) == 0)
            continue;
        if (trimmed.rfind("#extension", 0) == 0)
        {
            if (trimmed.find("GL_OES_") != std::string::npos || trimmed.find("GL_EXT_") != std::string::npos ||
                trimmed.find("GL_ANGLE_") != std::string::npos || trimmed.find("GL_OVR_") != std::string::npos ||
                trimmed.find("GL_WEBGL_") != std::string::npos || trimmed.find("GL_CHROMIUM_") != std::string::npos)
            {
                continue;
            }
        }
        if (trimmed.rfind("precision ", 0) == 0 && trimmed.find(';') != std::string::npos)
            continue;

        body += line;
        body.push_back('\n');
    }

    std::string extraDecls;
    if (!isEs300)
    {
        if (isVertex)
        {
            body = ReplaceWholeWord(body, "attribute", "in");
            body = ReplaceWholeWord(body, "varying", "out");
        }
        else
        {
            body = ReplaceWholeWord(body, "varying", "in");
            if (body.find("gl_FragColor") != std::string::npos)
            {
                extraDecls += "layout(location = 0) out vec4 _lucia_fragColor;\n";
                body = ReplaceWholeWord(body, "gl_FragColor", "_lucia_fragColor");
            }
            if (body.find("gl_FragData") != std::string::npos)
            {
                extraDecls += "layout(location = 0) out vec4 _lucia_fragData[4];\n";
                body = ReplaceWholeWord(body, "gl_FragData", "_lucia_fragData");
            }
        }
    }

    std::string packHelpers;
    if ((body.find("packHalf2x16") != std::string::npos || body.find("unpackHalf2x16") != std::string::npos))
    {
        packHelpers = R"GLSL(
uint _lucia_floatToHalfBits(float val) {
    uint f = floatBitsToUint(val);
    uint sign = (f >> 16u) & 0x8000u;
    uint rest = f & 0x7FFFFFFFu;
    if (rest > 0x477FE000u) return sign | 0x7C00u;
    if (rest < 0x38800000u) return sign;
    return sign | (((rest - 0x38000000u) >> 13u) & 0x7FFFu);
}
float _lucia_halfBitsToFloat(uint h) {
    uint sign = (h & 0x8000u) << 16u;
    uint exp = (h >> 10u) & 0x1Fu;
    uint mant = h & 0x3FFu;
    if (exp == 0u) return uintBitsToFloat(sign);
    if (exp == 31u) return uintBitsToFloat(sign | 0x7F800000u | (mant << 13u));
    return uintBitsToFloat(sign | ((exp + 112u) << 23u) | (mant << 13u));
}
uint packHalf2x16(vec2 v) {
    return _lucia_floatToHalfBits(v.x) | (_lucia_floatToHalfBits(v.y) << 16u);
}
vec2 unpackHalf2x16(uint u) {
    return vec2(_lucia_halfBitsToFloat(u & 0xFFFFu), _lucia_halfBitsToFloat((u >> 16u) & 0xFFFFu));
}
)GLSL";
    }

    std::string result;
    result.reserve(body.size() + 512u);
    result += "#version 410 core\n";
    result += "#define highp\n#define mediump\n#define lowp\n";
    result += "#ifndef texture2D\n";
    result += "#define texture2D texture\n";
    result += "#define texture2DProj textureProj\n";
    result += "#define texture2DLodEXT textureLod\n";
    result += "#define texture2DProjLodEXT textureProjLod\n";
    result += "#define texture2DGradEXT textureGrad\n";
    result += "#define textureCube texture\n";
    result += "#define textureCubeLodEXT textureLod\n";
    result += "#define textureCubeGradEXT textureGrad\n";
    result += "#endif\n";
    result += packHelpers;
    result += extraDecls;
    result += body;
    return result;
}

bool NativeWebGL2Context::EnsureGlContext(uint32_t width, uint32_t height, std::string& outError)
{
    if (!m_Gl)
        m_Gl = new GlState();

#if GE_THREEJS_HAS_NATIVE_GL
    if (m_Gl->HasContext())
    {
        ResizeDefaultFboIfNeeded(width, height);
        return true;
    }

#if defined(__APPLE__)
    CGLPixelFormatAttribute attrs[] = {
        kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
        kCGLPFAAccelerated,
        kCGLPFAColorSize, static_cast<CGLPixelFormatAttribute>(24),
        kCGLPFAAlphaSize, static_cast<CGLPixelFormatAttribute>(8),
        kCGLPFADepthSize, static_cast<CGLPixelFormatAttribute>(24),
        kCGLPFAStencilSize, static_cast<CGLPixelFormatAttribute>(8),
        static_cast<CGLPixelFormatAttribute>(0),
    };
    CGLPixelFormatObj pix = nullptr;
    GLint npix = 0;
    CGLError err = CGLChoosePixelFormat(attrs, &pix, &npix);
    if (err != kCGLNoError || !pix)
    {
        CGLPixelFormatAttribute fallbackAttrs[] = {
            kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
            kCGLPFAColorSize, static_cast<CGLPixelFormatAttribute>(24),
            kCGLPFAAlphaSize, static_cast<CGLPixelFormatAttribute>(8),
            kCGLPFADepthSize, static_cast<CGLPixelFormatAttribute>(24),
            static_cast<CGLPixelFormatAttribute>(0),
        };
        err = CGLChoosePixelFormat(fallbackAttrs, &pix, &npix);
        if (err != kCGLNoError || !pix)
        {
            outError = "CGLChoosePixelFormat failed for OpenGL 4.1 Core";
            return false;
        }
    }

    err = CGLCreateContext(pix, nullptr, &m_Gl->CglContext);
    CGLDestroyPixelFormat(pix);
    if (err != kCGLNoError || !m_Gl->CglContext)
    {
        outError = "CGLCreateContext failed for OpenGL 4.1 Core";
        return false;
    }
#elif defined(GE_THREEJS_HAS_GLFW_GL)
    static std::mutex s_GlLoadMutex;
    static bool s_GlProcsLoaded = false;
#if defined(__linux__)
    std::string eglError;
    Egl::Display eglDisplay = nullptr;
    Egl::Surface eglSurface = nullptr;
    Egl::Context eglContext = nullptr;
    if (Egl::CreateContext(eglDisplay, eglSurface, eglContext, eglError))
    {
        bool loaded = true;
        const char* missing = nullptr;
        {
            std::lock_guard<std::mutex> lock(s_GlLoadMutex);
            if (!s_GlProcsLoaded)
            {
                loaded = GlLoader::LoadNativeGlProcs(Egl::ResolveGlProc, GlLoader::ActiveProcs(), &missing);
                s_GlProcsLoaded = loaded;
            }
        }
        if (!loaded)
        {
            const std::string missingName = missing ? missing : "<unknown>";
            Egl::DestroyContext(eglDisplay, eglSurface, eglContext);
            outError = "OpenGL 4.1 Core symbol missing: " + missingName;
            return false;
        }
        m_Gl->EglDisplay = eglDisplay;
        m_Gl->EglSurface = eglSurface;
        m_Gl->EglContext = eglContext;
    }
    else
#endif
    {
        if (!glfwInit())
        {
            outError = "GLFW initialization failed for offscreen OpenGL 4.1 Core context";
#if defined(__linux__)
            if (!eglError.empty())
                outError += "; EGL fallback: " + eglError;
#endif
            return false;
        }
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        m_Gl->GlfwWindow = glfwCreateWindow(1, 1, "", nullptr, nullptr);
        glfwDefaultWindowHints();
        if (!m_Gl->GlfwWindow)
        {
            outError = "GLFW failed to create offscreen OpenGL 4.1 Core context";
#if defined(__linux__)
            if (!eglError.empty())
                outError += "; EGL fallback: " + eglError;
#endif
            return false;
        }
        glfwMakeContextCurrent(m_Gl->GlfwWindow);
        {
            std::lock_guard<std::mutex> lock(s_GlLoadMutex);
            if (!s_GlProcsLoaded)
            {
                const char* missing = nullptr;
                if (!GlLoader::LoadNativeGlProcs(glfwGetProcAddress, GlLoader::ActiveProcs(), &missing))
                {
                    glfwMakeContextCurrent(nullptr);
                    glfwDestroyWindow(m_Gl->GlfwWindow);
                    m_Gl->GlfwWindow = nullptr;
                    outError = std::string("OpenGL 4.1 Core symbol missing: ") + (missing ? missing : "<unknown>");
                    return false;
                }
                s_GlProcsLoaded = true;
            }
        }
    }
#endif

    MakeCurrent();
    glGenFramebuffers(1, &m_Gl->DefaultFbo);
    glGenRenderbuffers(1, &m_Gl->DefaultColorRbo);
    glGenRenderbuffers(1, &m_Gl->DefaultDepthStencilRbo);
    glGenVertexArrays(1, &m_Gl->FallbackVao);
    glBindVertexArray(m_Gl->FallbackVao);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glEnable(GL_PROGRAM_POINT_SIZE);

    if (!ResizeDefaultFboIfNeeded(width, height))
    {
        outError = "Failed to initialize offscreen WebGL2 default framebuffer";
        return false;
    }
    return true;
#else
    (void)width;
    (void)height;
    outError = "NativeWebGL2Context requires OpenGL 4.1 Core (macOS CGL or Windows/Linux GLFW)";
    return false;
#endif
}

bool NativeWebGL2Context::ResizeDefaultFboIfNeeded(uint32_t width, uint32_t height)
{
    const uint32_t w = std::max(1u, width);
    const uint32_t h = std::max(1u, height);
#if GE_THREEJS_HAS_NATIVE_GL
    if (!m_Gl || !m_Gl->HasContext())
        return false;
    MakeCurrent();
    if (m_Gl->DefaultFboAllocated && m_Width == w && m_Height == h && m_Gl->DefaultFbo != 0u)
        return true;

    m_Width = w;
    m_Height = h;

    GLint prevDrawFbo = 0;
    GLint prevReadFbo = 0;
    GLint prevRbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &prevRbo);

    glBindFramebuffer(GL_FRAMEBUFFER, m_Gl->DefaultFbo);
    glBindRenderbuffer(GL_RENDERBUFFER, m_Gl->DefaultColorRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_Gl->DefaultColorRbo);

    glBindRenderbuffer(GL_RENDERBUFFER, m_Gl->DefaultDepthStencilRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                              m_Gl->DefaultDepthStencilRbo);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    m_Gl->DefaultFboAllocated = (status == GL_FRAMEBUFFER_COMPLETE);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(prevRbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
                      m_BoundDrawFbo == 0u ? m_Gl->DefaultFbo : static_cast<GLuint>(prevDrawFbo));
    glBindFramebuffer(GL_READ_FRAMEBUFFER,
                      m_BoundReadFbo == 0u ? m_Gl->DefaultFbo : static_cast<GLuint>(prevReadFbo));
    return m_Gl->DefaultFboAllocated;
#else
    (void)w;
    (void)h;
    return false;
#endif
}

void NativeWebGL2Context::MakeCurrent() const
{
#if defined(__APPLE__)
    if (m_Gl && m_Gl->CglContext && CGLGetCurrentContext() != m_Gl->CglContext)
        CGLSetCurrentContext(m_Gl->CglContext);
#elif defined(GE_THREEJS_HAS_GLFW_GL)
#if defined(__linux__)
    if (m_Gl && m_Gl->EglContext)
    {
        Egl::Api& api = Egl::Shared().Api;
        if (api.GetCurrentContext() != m_Gl->EglContext)
            api.MakeCurrent(m_Gl->EglDisplay, m_Gl->EglSurface, m_Gl->EglSurface, m_Gl->EglContext);
        return;
    }
#endif
    if (m_Gl && m_Gl->GlfwWindow && glfwGetCurrentContext() != m_Gl->GlfwWindow)
        glfwMakeContextCurrent(m_Gl->GlfwWindow);
#endif
}

void NativeWebGL2Context::SyncCanvasDimensionsFromJs()
{
    if (!m_Context || !JS_IsObject(m_CanvasObj))
        return;
    JSValue wv = JS_GetPropertyStr(m_Context, m_CanvasObj, "width");
    JSValue hv = JS_GetPropertyStr(m_Context, m_CanvasObj, "height");
    uint32_t w = m_Width, h = m_Height;
    if (JS_IsNumber(wv))
        JS_ToUint32(m_Context, &w, wv);
    if (JS_IsNumber(hv))
        JS_ToUint32(m_Context, &h, hv);
    JS_FreeValue(m_Context, wv);
    JS_FreeValue(m_Context, hv);
    if (w > 0u && h > 0u && (w != m_Width || h != m_Height))
        ResizeDefaultFboIfNeeded(w, h);
}

void NativeWebGL2Context::MarkDirtyIfDefaultDrawFbo()
{
    if (m_BoundDrawFbo == 0u)
        m_FrameDirty = true;
}

NativeWebGL2Context* NativeWebGL2Context::FromJsContext(JSContext* ctx)
{
    if (!ctx)
        return nullptr;
    std::lock_guard<std::mutex> lock(g_WebGL2RegistryMutex);
    const auto it = g_WebGL2Registry.find(ctx);
    return (it != g_WebGL2Registry.end()) ? it->second : nullptr;
}

bool NativeWebGL2Context::ConsumeDirtyFrame(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight)
{
    if (!m_HasContextCreated || !m_FrameDirty || !m_Gl)
        return false;
#if GE_THREEJS_HAS_NATIVE_GL
    if (!m_Gl->HasContext() || !m_Gl->DefaultFbo)
        return false;
    MakeCurrent();
    SyncCanvasDimensionsFromJs();
    outWidth = m_Width;
    outHeight = m_Height;
    outRgba.resize(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4u);

    GLint prevRead = 0;
    GLint prevPackAlign = 4;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
    glGetIntegerv(GL_PACK_ALIGNMENT, &prevPackAlign);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_Gl->DefaultFbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glFinish();
    glReadPixels(0, 0, static_cast<GLsizei>(outWidth), static_cast<GLsizei>(outHeight), GL_RGBA, GL_UNSIGNED_BYTE,
                 outRgba.data());
    glPixelStorei(GL_PACK_ALIGNMENT, prevPackAlign);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevRead));
    m_FrameDirty = false;
    return true;
#else
    return false;
#endif
}

bool NativeWebGL2Context::Install(QuickJsRuntime& runtime, std::string& outError)
{
    Shutdown();
    m_Runtime = &runtime;
    m_Context = runtime.Context();
    RegisterWebGL2Context(m_Context, this);

    JSValue global = JS_GetGlobalObject(m_Context);
    JS_SetPropertyStr(m_Context, global, "__luciaCreateWebGL2Context",
                      JS_NewCFunction(m_Context, JsCreateWebGL2Context, "__luciaCreateWebGL2Context", 2));
    JS_FreeValue(m_Context, global);

    const char* ctorSetup = R"JS(
(function(g) {
    class WebGL2RenderingContext {}
    class WebGLRenderingContext {}
    g.WebGL2RenderingContext = WebGL2RenderingContext;
    g.WebGLRenderingContext = WebGLRenderingContext;
})(globalThis);
)JS";
    return runtime.EvaluateScript(ctorSetup, "<webgl2-ctors>", outError);
}

void NativeWebGL2Context::Shutdown()
{
    if (m_Context)
    {
        UnregisterWebGL2Context(m_Context, this);
        if (!JS_IsUndefined(m_CanvasObj))
        {
            JS_FreeValue(m_Context, m_CanvasObj);
            m_CanvasObj = JS_UNDEFINED;
        }
        if (!JS_IsUndefined(m_JsCtxObj))
        {
            JS_FreeValue(m_Context, m_JsCtxObj);
            m_JsCtxObj = JS_UNDEFINED;
        }
    }
#if GE_THREEJS_HAS_NATIVE_GL
    if (m_Gl)
    {
        if (m_Gl->HasContext())
        {
            MakeCurrent();
            if (m_Gl->FallbackVao)
                glDeleteVertexArrays(1, &m_Gl->FallbackVao);
            if (m_Gl->DefaultDepthStencilRbo)
                glDeleteRenderbuffers(1, &m_Gl->DefaultDepthStencilRbo);
            if (m_Gl->DefaultColorRbo)
                glDeleteRenderbuffers(1, &m_Gl->DefaultColorRbo);
            if (m_Gl->DefaultFbo)
                glDeleteFramebuffers(1, &m_Gl->DefaultFbo);
#if defined(__APPLE__)
            CGLSetCurrentContext(nullptr);
            CGLDestroyContext(m_Gl->CglContext);
#elif defined(GE_THREEJS_HAS_GLFW_GL)
#if defined(__linux__)
            if (m_Gl->EglContext)
            {
                Egl::DestroyContext(m_Gl->EglDisplay, m_Gl->EglSurface, m_Gl->EglContext);
                m_Gl->EglDisplay = nullptr;
                m_Gl->EglSurface = nullptr;
                m_Gl->EglContext = nullptr;
            }
            else
#endif
            {
                glfwMakeContextCurrent(nullptr);
                glfwDestroyWindow(m_Gl->GlfwWindow);
            }
#endif
        }
        delete m_Gl;
        m_Gl = nullptr;
    }
#else
    delete m_Gl;
    m_Gl = nullptr;
#endif
    m_HasContextCreated = false;
    m_FrameDirty = false;
    m_UnpackFlipY = false;
    m_UnpackPremultiplyAlpha = false;
    m_UnpackAlignment = 4;
    m_BoundDrawFbo = 0;
    m_BoundReadFbo = 0;
    m_CurrentProgram = 0;
    m_ActiveTextureUnit = 0;
    m_Context = nullptr;
    m_Runtime = nullptr;
}

#if GE_THREEJS_HAS_NATIVE_GL
#define GL2_SELF()                                                                                                     \
    NativeWebGL2Context* self = NativeWebGL2Context::FromJsContext(ctx);                                               \
    if (!self || !self->m_Gl || !self->m_Gl->HasContext())                                                             \
        return JS_UNDEFINED;                                                                                           \
    self->MakeCurrent()
#endif

JSValue NativeWebGL2Context::JsCreateWebGL2Context(JSContext* ctx, JSValueConst /*thisVal*/, int argc,
                                                   JSValueConst* argv)
{
    NativeWebGL2Context* self = FromJsContext(ctx);
    if (!self)
        return JS_NULL;

    if (self->m_HasContextCreated && !JS_IsUndefined(self->m_JsCtxObj))
        return JS_DupValue(ctx, self->m_JsCtxObj);

    uint32_t w = self->m_Width;
    uint32_t h = self->m_Height;
    if (argc >= 1 && JS_IsObject(argv[0]))
    {
        if (!JS_IsUndefined(self->m_CanvasObj))
            JS_FreeValue(ctx, self->m_CanvasObj);
        self->m_CanvasObj = JS_DupValue(ctx, argv[0]);
        JSValue wv = JS_GetPropertyStr(ctx, argv[0], "width");
        JSValue hv = JS_GetPropertyStr(ctx, argv[0], "height");
        if (JS_IsNumber(wv))
            JS_ToUint32(ctx, &w, wv);
        if (JS_IsNumber(hv))
            JS_ToUint32(ctx, &h, hv);
        JS_FreeValue(ctx, wv);
        JS_FreeValue(ctx, hv);
    }

    std::string err;
    if (!self->EnsureGlContext(w, h, err))
    {
        Logger::Log::Error("[NativeWebGL2] {}", err);
        return JS_NULL;
    }

    JSValue glObj = JS_NewObject(ctx);
    if (!JS_IsUndefined(self->m_CanvasObj))
        JS_SetPropertyStr(ctx, glObj, "canvas", JS_DupValue(ctx, self->m_CanvasObj));
    else
        JS_SetPropertyStr(ctx, glObj, "canvas", JS_NewObject(ctx));

    auto addFn = [ctx, glObj](const char* name, JSCFunction* fn, int nArgs) {
        JS_SetPropertyStr(ctx, glObj, name, JS_NewCFunction(ctx, fn, name, nArgs));
    };

#if GE_THREEJS_HAS_NATIVE_GL
    // Context & capability queries
    addFn("getContextAttributes", [](JSContext* c, JSValueConst, int, JSValueConst*) -> JSValue {
        JSValue o = JS_NewObject(c);
        JS_SetPropertyStr(c, o, "alpha", JS_NewBool(c, true));
        JS_SetPropertyStr(c, o, "antialias", JS_NewBool(c, true));
        JS_SetPropertyStr(c, o, "depth", JS_NewBool(c, true));
        JS_SetPropertyStr(c, o, "stencil", JS_NewBool(c, true));
        JS_SetPropertyStr(c, o, "premultipliedAlpha", JS_NewBool(c, true));
        JS_SetPropertyStr(c, o, "preserveDrawingBuffer", JS_NewBool(c, false));
        JS_SetPropertyStr(c, o, "powerPreference", JS_NewString(c, "high-performance"));
        return o;
    }, 0);
    addFn("isContextLost", [](JSContext*, JSValueConst, int, JSValueConst*) -> JSValue { return JS_FALSE; }, 0);
    addFn("getError", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        return JS_NewUint32(ctx, static_cast<uint32_t>(glGetError()));
    }, 0);
    addFn("getSupportedExtensions", [](JSContext* c, JSValueConst, int, JSValueConst*) -> JSValue {
        const char* exts[] = {"EXT_color_buffer_float", "EXT_color_buffer_half_float", "OES_texture_float_linear",
                              "OES_texture_half_float_linear", "EXT_texture_filter_anisotropic",
                              "WEBKIT_EXT_texture_filter_anisotropic", "WEBGL_lose_context", "WEBGL_debug_renderer_info"};
        JSValue arr = JS_NewArray(c);
        for (uint32_t i = 0; i < static_cast<uint32_t>(std::size(exts)); ++i)
            JS_SetPropertyUint32(c, arr, i, JS_NewString(c, exts[i]));
        return arr;
    }, 0);
    addFn("getExtension", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        if (argc < 1)
            return JS_NULL;
        const char* n = JS_ToCString(ctx, argv[0]);
        if (!n)
            return JS_NULL;
        const std::string name(n);
        JS_FreeCString(ctx, n);
        if (name == "EXT_color_buffer_float" || name == "EXT_color_buffer_half_float" ||
            name == "OES_texture_float_linear" || name == "OES_texture_half_float_linear")
            return JS_NewObject(ctx);
        if (name == "EXT_texture_filter_anisotropic" || name == "WEBKIT_EXT_texture_filter_anisotropic" ||
            name == "MOZ_EXT_texture_filter_anisotropic")
        {
            JSValue o = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, o, "TEXTURE_MAX_ANISOTROPY_EXT", JS_NewUint32(ctx, kGlTextureMaxAnisotropyExt));
            JS_SetPropertyStr(ctx, o, "MAX_TEXTURE_MAX_ANISOTROPY_EXT", JS_NewUint32(ctx, kGlMaxTextureMaxAnisotropyExt));
            return o;
        }
        if (name == "WEBGL_debug_renderer_info")
        {
            JSValue o = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, o, "UNMASKED_VENDOR_WEBGL", JS_NewUint32(ctx, kGlUnmaskedVendorWebgl));
            JS_SetPropertyStr(ctx, o, "UNMASKED_RENDERER_WEBGL", JS_NewUint32(ctx, kGlUnmaskedRendererWebgl));
            return o;
        }
        if (name == "WEBGL_lose_context")
        {
            JSValue o = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, o, "loseContext", JS_NewCFunction(ctx, [](JSContext*, JSValueConst, int, JSValueConst*) -> JSValue { return JS_UNDEFINED; }, "loseContext", 0));
            JS_SetPropertyStr(ctx, o, "restoreContext", JS_NewCFunction(ctx, [](JSContext*, JSValueConst, int, JSValueConst*) -> JSValue { return JS_UNDEFINED; }, "restoreContext", 0));
            return o;
        }
        return JS_NULL;
    }, 1);
    addFn("getShaderPrecisionFormat", [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        uint32_t precType = 0x8DF2; // HIGH_FLOAT
        if (argc >= 2)
            JS_ToUint32(c, &precType, argv[1]);
        const bool isInt = (precType >= 0x8DF3 && precType <= 0x8DF5);
        JSValue o = JS_NewObject(c);
        JS_SetPropertyStr(c, o, "rangeMin", JS_NewInt32(c, isInt ? 31 : 127));
        JS_SetPropertyStr(c, o, "rangeMax", JS_NewInt32(c, isInt ? 30 : 127));
        JS_SetPropertyStr(c, o, "precision", JS_NewInt32(c, isInt ? 0 : 23));
        return o;
    }, 2);
    addFn("getParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 1)
            return JS_NULL;
        uint32_t pname = 0;
        JS_ToUint32(ctx, &pname, argv[0]);
        switch (pname)
        {
        case GL_VERSION: return JS_NewString(ctx, "WebGL 2.0 (Lucia Native OpenGL 4.1 Core)");
        case GL_SHADING_LANGUAGE_VERSION: return JS_NewString(ctx, "WebGL GLSL ES 3.00 (OpenGL 4.1 Core)");
        case GL_VENDOR:
        case kGlUnmaskedVendorWebgl:
        {
            const char* s = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
            return JS_NewString(ctx, s ? s : "LuciaEngine");
        }
        case GL_RENDERER:
        case kGlUnmaskedRendererWebgl:
        {
            const char* s = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            return JS_NewString(ctx, s ? s : "Apple Metal/OpenGL");
        }
        case kGlMaxVertexUniformVectors:
        {
            GLint v = 1024;
            glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &v);
            return JS_NewInt32(ctx, std::max(128, v / 4));
        }
        case kGlMaxFragmentUniformVectors:
        {
            GLint v = 1024;
            glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &v);
            return JS_NewInt32(ctx, std::max(128, v / 4));
        }
        case kGlMaxVaryingVectors:
        {
            GLint v = 64;
            glGetIntegerv(GL_MAX_VARYING_COMPONENTS, &v);
            return JS_NewInt32(ctx, std::max(15, v / 4));
        }
        case kGlImplementationColorReadFormat: return JS_NewUint32(ctx, GL_RGBA);
        case kGlImplementationColorReadType: return JS_NewUint32(ctx, GL_UNSIGNED_BYTE);
        case kGlRedBits: return JS_NewInt32(ctx, 8);
        case kGlGreenBits: return JS_NewInt32(ctx, 8);
        case kGlBlueBits: return JS_NewInt32(ctx, 8);
        case kGlAlphaBits: return JS_NewInt32(ctx, 8);
        case kGlDepthBits: return JS_NewInt32(ctx, 24);
        case kGlStencilBits: return JS_NewInt32(ctx, 8);
        case kGlUnpackFlipYWebgl: return JS_NewBool(ctx, self->m_UnpackFlipY);
        case kGlUnpackPremultiplyAlphaWebgl: return JS_NewBool(ctx, self->m_UnpackPremultiplyAlpha);
        case kGlUnpackColorspaceConversionWebgl: return JS_NewUint32(ctx, kGlBrowserDefaultWebgl);
        case kGlMaxTextureMaxAnisotropyExt:
        {
            GLfloat f = 16.0f;
            glGetFloatv(kGlMaxTextureMaxAnisotropyExt, &f);
            return JS_NewFloat64(ctx, static_cast<double>(std::max(1.0f, f)));
        }
        case GL_VIEWPORT:
        case GL_SCISSOR_BOX:
        {
            GLint v[4] = {0, 0, 0, 0};
            glGetIntegerv(pname, v);
            JSValue ab = JS_NewArrayBufferCopy(ctx, reinterpret_cast<const uint8_t*>(v), sizeof(v));
            JSValue ta = JS_NewTypedArray(ctx, 1, &ab, JS_TYPED_ARRAY_INT32);
            JS_FreeValue(ctx, ab);
            return ta;
        }
        case GL_BLEND_COLOR:
        case GL_COLOR_CLEAR_VALUE:
        {
            GLfloat v[4] = {0, 0, 0, 0};
            glGetFloatv(pname, v);
            JSValue ab = JS_NewArrayBufferCopy(ctx, reinterpret_cast<const uint8_t*>(v), sizeof(v));
            JSValue ta = JS_NewTypedArray(ctx, 1, &ab, JS_TYPED_ARRAY_FLOAT32);
            JS_FreeValue(ctx, ab);
            return ta;
        }
        case GL_COLOR_WRITEMASK:
        {
            GLboolean b[4] = {1, 1, 1, 1};
            glGetBooleanv(GL_COLOR_WRITEMASK, b);
            JSValue arr = JS_NewArray(ctx);
            for (uint32_t i = 0; i < 4u; ++i)
                JS_SetPropertyUint32(ctx, arr, i, JS_NewBool(ctx, b[i] != 0));
            return arr;
        }
        case GL_FRAMEBUFFER_BINDING:
            return MakeGlHandle(ctx, self->m_BoundDrawFbo);
        case GL_READ_FRAMEBUFFER_BINDING:
            return MakeGlHandle(ctx, self->m_BoundReadFbo);
        case GL_CURRENT_PROGRAM:
            return MakeGlHandle(ctx, self->m_CurrentProgram);
        case GL_ARRAY_BUFFER_BINDING:
        case GL_ELEMENT_ARRAY_BUFFER_BINDING:
        case GL_UNIFORM_BUFFER_BINDING:
        case GL_VERTEX_ARRAY_BINDING:
        case GL_RENDERBUFFER_BINDING:
        case GL_TEXTURE_BINDING_2D:
        case GL_TEXTURE_BINDING_CUBE_MAP:
        case GL_TEXTURE_BINDING_2D_ARRAY:
        case GL_TEXTURE_BINDING_3D:
        {
            GLint id = 0;
            glGetIntegerv(pname, &id);
            if (pname == GL_VERTEX_ARRAY_BINDING && static_cast<GLuint>(id) == self->m_Gl->FallbackVao)
                id = 0;
            return MakeGlHandle(ctx, static_cast<uint32_t>(std::max(0, id)));
        }
        case GL_MAX_TEXTURE_SIZE:
        case GL_MAX_CUBE_MAP_TEXTURE_SIZE:
        case GL_MAX_3D_TEXTURE_SIZE:
        case GL_MAX_ARRAY_TEXTURE_LAYERS:
        case GL_MAX_TEXTURE_IMAGE_UNITS:
        case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS:
        case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS:
        case GL_MAX_VERTEX_ATTRIBS:
        case GL_MAX_SAMPLES:
        case GL_MAX_COLOR_ATTACHMENTS:
        case GL_MAX_DRAW_BUFFERS:
        case GL_MAX_UNIFORM_BUFFER_BINDINGS:
        case GL_MAX_UNIFORM_BLOCK_SIZE:
        case GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT:
        case GL_MAX_VERTEX_UNIFORM_BLOCKS:
        case GL_MAX_FRAGMENT_UNIFORM_BLOCKS:
        case GL_MAX_COMBINED_UNIFORM_BLOCKS:
        case GL_ACTIVE_TEXTURE:
        case GL_UNPACK_ALIGNMENT:
        case GL_PACK_ALIGNMENT:
        case GL_SAMPLES:
        case GL_SAMPLE_BUFFERS:
        default:
        {
            while (glGetError() != GL_NO_ERROR) {}
            GLint val = 0;
            glGetIntegerv(pname, &val);
            if (glGetError() != GL_NO_ERROR)
                return JS_NULL;
            return JS_NewInt32(ctx, val);
        }
        }
    }, 1);
    addFn("getIndexedParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2)
            return JS_NULL;
        uint32_t target = 0, index = 0;
        JS_ToUint32(ctx, &target, argv[0]);
        JS_ToUint32(ctx, &index, argv[1]);
        GLint val = 0;
        glGetIntegeri_v(target, index, &val);
        return (target == GL_UNIFORM_BUFFER_BINDING || target == GL_TRANSFORM_FEEDBACK_BUFFER_BINDING)
                   ? MakeGlHandle(ctx, static_cast<uint32_t>(std::max(0, val)))
                   : JS_NewInt32(ctx, val);
    }, 2);

    // State & viewport/clear
    addFn("viewport", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        int32_t x = 0, y = 0, w = 0, h = 0;
        if (argc >= 4) { JS_ToInt32(ctx, &x, argv[0]); JS_ToInt32(ctx, &y, argv[1]); JS_ToInt32(ctx, &w, argv[2]); JS_ToInt32(ctx, &h, argv[3]); }
        if (self->m_BoundDrawFbo == 0u)
            self->SyncCanvasDimensionsFromJs();
        glViewport(x, y, w, h);
        return JS_UNDEFINED;
    }, 4);
    addFn("scissor", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        int32_t x = 0, y = 0, w = 0, h = 0;
        if (argc >= 4) { JS_ToInt32(ctx, &x, argv[0]); JS_ToInt32(ctx, &y, argv[1]); JS_ToInt32(ctx, &w, argv[2]); JS_ToInt32(ctx, &h, argv[3]); }
        glScissor(x, y, w, h);
        return JS_UNDEFINED;
    }, 4);
    addFn("clear", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t mask = 0;
        if (argc >= 1) JS_ToUint32(ctx, &mask, argv[0]);
        if (self->m_BoundDrawFbo == 0u) self->SyncCanvasDimensionsFromJs();
        glClear(mask);
        self->MarkDirtyIfDefaultDrawFbo();
        return JS_UNDEFINED;
    }, 1);
    addFn("clearColor", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double r = 0, g = 0, b = 0, a = 0;
        if (argc >= 4) { JS_ToFloat64(ctx, &r, argv[0]); JS_ToFloat64(ctx, &g, argv[1]); JS_ToFloat64(ctx, &b, argv[2]); JS_ToFloat64(ctx, &a, argv[3]); }
        glClearColor(static_cast<float>(r), static_cast<float>(g), static_cast<float>(b), static_cast<float>(a));
        return JS_UNDEFINED;
    }, 4);
    addFn("clearDepth", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double d = 1.0;
        if (argc >= 1) JS_ToFloat64(ctx, &d, argv[0]);
        glClearDepth(d);
        return JS_UNDEFINED;
    }, 1);
    addFn("clearStencil", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        int32_t s = 0;
        if (argc >= 1) JS_ToInt32(ctx, &s, argv[0]);
        glClearStencil(s);
        return JS_UNDEFINED;
    }, 1);
    addFn("colorMask", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4)
            glColorMask(JS_ToBool(ctx, argv[0]) > 0, JS_ToBool(ctx, argv[1]) > 0, JS_ToBool(ctx, argv[2]) > 0, JS_ToBool(ctx, argv[3]) > 0);
        return JS_UNDEFINED;
    }, 4);
    addFn("depthMask", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) glDepthMask(JS_ToBool(ctx, argv[0]) > 0);
        return JS_UNDEFINED;
    }, 1);
    addFn("stencilMask", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t m = 0xFFFFFFFFu;
        if (argc >= 1) JS_ToUint32(ctx, &m, argv[0]);
        glStencilMask(m);
        return JS_UNDEFINED;
    }, 1);
    addFn("stencilMaskSeparate", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t face = GL_FRONT_AND_BACK, m = 0xFFFFFFFFu;
        if (argc >= 2) { JS_ToUint32(ctx, &face, argv[0]); JS_ToUint32(ctx, &m, argv[1]); }
        glStencilMaskSeparate(face, m);
        return JS_UNDEFINED;
    }, 2);
    addFn("enable", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t cap = 0;
        if (argc >= 1) JS_ToUint32(ctx, &cap, argv[0]);
        glEnable(cap);
        return JS_UNDEFINED;
    }, 1);
    addFn("disable", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t cap = 0;
        if (argc >= 1) JS_ToUint32(ctx, &cap, argv[0]);
        glDisable(cap);
        return JS_UNDEFINED;
    }, 1);
    addFn("isEnabled", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t cap = 0;
        if (argc >= 1) JS_ToUint32(ctx, &cap, argv[0]);
        return JS_NewBool(ctx, glIsEnabled(cap) != GL_FALSE);
    }, 1);
    addFn("depthFunc", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t func = GL_LESS;
        if (argc >= 1) JS_ToUint32(ctx, &func, argv[0]);
        glDepthFunc(func);
        return JS_UNDEFINED;
    }, 1);
    addFn("depthRange", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double n = 0.0, f = 1.0;
        if (argc >= 2) { JS_ToFloat64(ctx, &n, argv[0]); JS_ToFloat64(ctx, &f, argv[1]); }
        glDepthRange(n, f);
        return JS_UNDEFINED;
    }, 2);
    addFn("blendFunc", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t s = GL_ONE, d = GL_ZERO;
        if (argc >= 2) { JS_ToUint32(ctx, &s, argv[0]); JS_ToUint32(ctx, &d, argv[1]); }
        glBlendFunc(s, d);
        return JS_UNDEFINED;
    }, 2);
    addFn("blendFuncSeparate", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t sr = GL_ONE, dr = GL_ZERO, sa = GL_ONE, da = GL_ZERO;
        if (argc >= 4) { JS_ToUint32(ctx, &sr, argv[0]); JS_ToUint32(ctx, &dr, argv[1]); JS_ToUint32(ctx, &sa, argv[2]); JS_ToUint32(ctx, &da, argv[3]); }
        glBlendFuncSeparate(sr, dr, sa, da);
        return JS_UNDEFINED;
    }, 4);
    addFn("blendEquation", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t m = GL_FUNC_ADD;
        if (argc >= 1) JS_ToUint32(ctx, &m, argv[0]);
        glBlendEquation(m);
        return JS_UNDEFINED;
    }, 1);
    addFn("blendEquationSeparate", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t mr = GL_FUNC_ADD, ma = GL_FUNC_ADD;
        if (argc >= 2) { JS_ToUint32(ctx, &mr, argv[0]); JS_ToUint32(ctx, &ma, argv[1]); }
        glBlendEquationSeparate(mr, ma);
        return JS_UNDEFINED;
    }, 2);
    addFn("blendColor", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double r = 0, g = 0, b = 0, a = 0;
        if (argc >= 4) { JS_ToFloat64(ctx, &r, argv[0]); JS_ToFloat64(ctx, &g, argv[1]); JS_ToFloat64(ctx, &b, argv[2]); JS_ToFloat64(ctx, &a, argv[3]); }
        glBlendColor(static_cast<float>(r), static_cast<float>(g), static_cast<float>(b), static_cast<float>(a));
        return JS_UNDEFINED;
    }, 4);
    addFn("cullFace", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t mode = GL_BACK;
        if (argc >= 1) JS_ToUint32(ctx, &mode, argv[0]);
        glCullFace(mode);
        return JS_UNDEFINED;
    }, 1);
    addFn("frontFace", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t mode = GL_CCW;
        if (argc >= 1) JS_ToUint32(ctx, &mode, argv[0]);
        glFrontFace(mode);
        return JS_UNDEFINED;
    }, 1);
    addFn("polygonOffset", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double f = 0, u = 0;
        if (argc >= 2) { JS_ToFloat64(ctx, &f, argv[0]); JS_ToFloat64(ctx, &u, argv[1]); }
        glPolygonOffset(static_cast<float>(f), static_cast<float>(u));
        return JS_UNDEFINED;
    }, 2);
    addFn("stencilFunc", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t func = GL_ALWAYS, mask = 0xFFFFFFFFu; int32_t ref = 0;
        if (argc >= 3) { JS_ToUint32(ctx, &func, argv[0]); JS_ToInt32(ctx, &ref, argv[1]); JS_ToUint32(ctx, &mask, argv[2]); }
        glStencilFunc(func, ref, mask);
        return JS_UNDEFINED;
    }, 3);
    addFn("stencilFuncSeparate", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t face = GL_FRONT_AND_BACK, func = GL_ALWAYS, mask = 0xFFFFFFFFu; int32_t ref = 0;
        if (argc >= 4) { JS_ToUint32(ctx, &face, argv[0]); JS_ToUint32(ctx, &func, argv[1]); JS_ToInt32(ctx, &ref, argv[2]); JS_ToUint32(ctx, &mask, argv[3]); }
        glStencilFuncSeparate(face, func, ref, mask);
        return JS_UNDEFINED;
    }, 4);
    addFn("stencilOp", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t f = GL_KEEP, zf = GL_KEEP, zp = GL_KEEP;
        if (argc >= 3) { JS_ToUint32(ctx, &f, argv[0]); JS_ToUint32(ctx, &zf, argv[1]); JS_ToUint32(ctx, &zp, argv[2]); }
        glStencilOp(f, zf, zp);
        return JS_UNDEFINED;
    }, 3);
    addFn("stencilOpSeparate", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t face = GL_FRONT_AND_BACK, f = GL_KEEP, zf = GL_KEEP, zp = GL_KEEP;
        if (argc >= 4) { JS_ToUint32(ctx, &face, argv[0]); JS_ToUint32(ctx, &f, argv[1]); JS_ToUint32(ctx, &zf, argv[2]); JS_ToUint32(ctx, &zp, argv[3]); }
        glStencilOpSeparate(face, f, zf, zp);
        return JS_UNDEFINED;
    }, 4);
    addFn("lineWidth", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double w = 1.0;
        if (argc >= 1) JS_ToFloat64(ctx, &w, argv[0]);
        glLineWidth(static_cast<float>(std::max(0.1, w)));
        return JS_UNDEFINED;
    }, 1);
    addFn("sampleCoverage", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        double v = 1.0; bool inv = false;
        if (argc >= 2) { JS_ToFloat64(ctx, &v, argv[0]); inv = JS_ToBool(ctx, argv[1]) > 0; }
        glSampleCoverage(static_cast<float>(v), inv ? GL_TRUE : GL_FALSE);
        return JS_UNDEFINED;
    }, 2);
    addFn("pixelStorei", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_UNDEFINED;
        uint32_t pname = 0; int32_t param = 0;
        JS_ToUint32(ctx, &pname, argv[0]);
        JS_ToInt32(ctx, &param, argv[1]);
        if (pname == kGlUnpackFlipYWebgl) self->m_UnpackFlipY = (param != 0);
        else if (pname == kGlUnpackPremultiplyAlphaWebgl) self->m_UnpackPremultiplyAlpha = (param != 0);
        else if (pname == kGlUnpackColorspaceConversionWebgl) {}
        else if (pname == GL_UNPACK_ALIGNMENT) { self->m_UnpackAlignment = static_cast<uint32_t>(std::max(1, param)); glPixelStorei(GL_UNPACK_ALIGNMENT, std::max(1, param)); }
        else glPixelStorei(pname, param);
        return JS_UNDEFINED;
    }, 2);
    addFn("hint", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t t = 0, m = 0;
        if (argc >= 2) { JS_ToUint32(ctx, &t, argv[0]); JS_ToUint32(ctx, &m, argv[1]); glHint(t, m); }
        return JS_UNDEFINED;
    }, 2);
    addFn("flush", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue { GL2_SELF(); glFlush(); return JS_UNDEFINED; }, 0);
    addFn("finish", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue { GL2_SELF(); glFinish(); return JS_UNDEFINED; }, 0);

    // Buffers & VAOs
    addFn("createBuffer", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        GLuint id = 0;
        glGenBuffers(1, &id);
        return MakeGlHandle(ctx, id);
    }, 0);
    addFn("deleteBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteBuffers(1, &id); }
        return JS_UNDEFINED;
    }, 1);
    addFn("isBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        return JS_NewBool(ctx, argc >= 1 && glIsBuffer(ExtractGlId(ctx, argv[0])) != GL_FALSE);
    }, 1);
    addFn("bindBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) { uint32_t target = 0; JS_ToUint32(ctx, &target, argv[0]); glBindBuffer(target, ExtractGlId(ctx, argv[1])); }
        return JS_UNDEFINED;
    }, 2);
    addFn("bindBufferBase", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) { uint32_t target = 0, idx = 0; JS_ToUint32(ctx, &target, argv[0]); JS_ToUint32(ctx, &idx, argv[1]); glBindBufferBase(target, idx, ExtractGlId(ctx, argv[2])); }
        return JS_UNDEFINED;
    }, 3);
    addFn("bindBufferRange", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t target = 0, idx = 0; int64_t offset = 0, size = 0;
            JS_ToUint32(ctx, &target, argv[0]); JS_ToUint32(ctx, &idx, argv[1]);
            JS_ToInt64(ctx, &offset, argv[3]); JS_ToInt64(ctx, &size, argv[4]);
            glBindBufferRange(target, idx, ExtractGlId(ctx, argv[2]), offset, size);
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("bufferData", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 3) return JS_UNDEFINED;
        uint32_t target = 0, usage = GL_STATIC_DRAW;
        JS_ToUint32(ctx, &target, argv[0]);
        JS_ToUint32(ctx, &usage, argv[2]);
        if (JS_IsNumber(argv[1]))
        {
            int64_t sz = 0;
            JS_ToInt64(ctx, &sz, argv[1]);
            glBufferData(target, std::max<int64_t>(0, sz), nullptr, usage);
        }
        else
        {
            size_t srcOffset = 0, srcLen = 0; bool hasLen = false;
            if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); srcOffset = static_cast<size_t>(std::max<int64_t>(0, o)); }
            if (argc >= 5 && !JS_IsUndefined(argv[4])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[4]); srcLen = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
            std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
            if (ExtractArrayDataView(ctx, argv[1], srcOffset, srcLen, hasLen, tmp, ptr, bytes))
                glBufferData(target, static_cast<GLsizeiptr>(bytes), ptr, usage);
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("bufferSubData", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 3) return JS_UNDEFINED;
        uint32_t target = 0; int64_t dstByteOffset = 0;
        JS_ToUint32(ctx, &target, argv[0]);
        JS_ToInt64(ctx, &dstByteOffset, argv[1]);
        size_t srcOffset = 0, srcLen = 0; bool hasLen = false;
        if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); srcOffset = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 5 && !JS_IsUndefined(argv[4])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[4]); srcLen = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[2], srcOffset, srcLen, hasLen, tmp, ptr, bytes) && ptr && bytes > 0u)
            glBufferSubData(target, dstByteOffset, static_cast<GLsizeiptr>(bytes), ptr);
        return JS_UNDEFINED;
    }, 3);
    addFn("copyBufferSubData", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t rt = 0, wt = 0; int64_t ro = 0, wo = 0, sz = 0;
            JS_ToUint32(ctx, &rt, argv[0]); JS_ToUint32(ctx, &wt, argv[1]);
            JS_ToInt64(ctx, &ro, argv[2]); JS_ToInt64(ctx, &wo, argv[3]); JS_ToInt64(ctx, &sz, argv[4]);
            glCopyBufferSubData(rt, wt, ro, wo, sz);
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("getBufferSubData", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 3) return JS_UNDEFINED;
        uint32_t target = 0; int64_t srcByteOffset = 0, dstElemOffset = 0, lenElems = 0;
        JS_ToUint32(ctx, &target, argv[0]);
        JS_ToInt64(ctx, &srcByteOffset, argv[1]);
        if (argc >= 4) JS_ToInt64(ctx, &dstElemOffset, argv[3]);
        if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToInt64(ctx, &lenElems, argv[4]);
        size_t bo = 0, bl = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, argv[2], &bo, &bl, &bpe);
        if (!JS_IsException(ab)) {
            size_t backingSz = 0;
            uint8_t* raw = JS_GetArrayBuffer(ctx, &backingSz, ab);
            if (raw && bo + bl <= backingSz) {
                const size_t elemSz = std::max<size_t>(1u, bpe);
                const size_t dstOff = std::min(static_cast<size_t>(std::max<int64_t>(0, dstElemOffset)) * elemSz, bl);
                const size_t avail = bl - dstOff;
                const size_t copyBytes = (argc >= 5 && lenElems > 0) ? std::min(static_cast<size_t>(lenElems) * elemSz, avail) : avail;
                glGetBufferSubData(target, srcByteOffset, static_cast<GLsizeiptr>(copyBytes), raw + bo + dstOff);
            }
            JS_FreeValue(ctx, ab);
        } else {
            JSValue exc = JS_GetException(ctx);
            JS_FreeValue(ctx, exc);
        }
        return JS_UNDEFINED;
    }, 3);

    addFn("createVertexArray", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        GLuint id = 0;
        glGenVertexArrays(1, &id);
        return MakeGlHandle(ctx, id);
    }, 0);
    addFn("deleteVertexArray", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteVertexArrays(1, &id); }
        return JS_UNDEFINED;
    }, 1);
    addFn("isVertexArray", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        return JS_NewBool(ctx, argc >= 1 && glIsVertexArray(ExtractGlId(ctx, argv[0])) != GL_FALSE);
    }, 1);
    addFn("bindVertexArray", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLuint id = argc >= 1 ? ExtractGlId(ctx, argv[0]) : 0u;
        glBindVertexArray(id == 0u ? self->m_Gl->FallbackVao : id);
        return JS_UNDEFINED;
    }, 1);
    addFn("enableVertexAttribArray", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t idx = 0; if (argc >= 1) { JS_ToUint32(ctx, &idx, argv[0]); glEnableVertexAttribArray(idx); }
        return JS_UNDEFINED;
    }, 1);
    addFn("disableVertexAttribArray", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t idx = 0; if (argc >= 1) { JS_ToUint32(ctx, &idx, argv[0]); glDisableVertexAttribArray(idx); }
        return JS_UNDEFINED;
    }, 1);
    addFn("vertexAttribPointer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 6) {
            uint32_t idx = 0, type = GL_FLOAT; int32_t size = 4, stride = 0; int64_t offset = 0;
            JS_ToUint32(ctx, &idx, argv[0]); JS_ToInt32(ctx, &size, argv[1]); JS_ToUint32(ctx, &type, argv[2]);
            const bool norm = JS_ToBool(ctx, argv[3]) > 0; JS_ToInt32(ctx, &stride, argv[4]); JS_ToInt64(ctx, &offset, argv[5]);
            glVertexAttribPointer(idx, size, NormalizeGlType(type), norm ? GL_TRUE : GL_FALSE, stride, reinterpret_cast<const void*>(static_cast<uintptr_t>(std::max<int64_t>(0, offset))));
        }
        return JS_UNDEFINED;
    }, 6);
    addFn("vertexAttribIPointer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t idx = 0, type = GL_INT; int32_t size = 4, stride = 0; int64_t offset = 0;
            JS_ToUint32(ctx, &idx, argv[0]); JS_ToInt32(ctx, &size, argv[1]); JS_ToUint32(ctx, &type, argv[2]);
            JS_ToInt32(ctx, &stride, argv[3]); JS_ToInt64(ctx, &offset, argv[4]);
            glVertexAttribIPointer(idx, size, type, stride, reinterpret_cast<const void*>(static_cast<uintptr_t>(std::max<int64_t>(0, offset))));
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("vertexAttribDivisor", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) { uint32_t idx = 0, div = 0; JS_ToUint32(ctx, &idx, argv[0]); JS_ToUint32(ctx, &div, argv[1]); glVertexAttribDivisor(idx, div); }
        return JS_UNDEFINED;
    }, 2);
    addFn("vertexAttrib1f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) { uint32_t idx = 0; double x = 0; JS_ToUint32(ctx, &idx, argv[0]); JS_ToFloat64(ctx, &x, argv[1]); glVertexAttrib1f(idx, static_cast<float>(x)); }
        return JS_UNDEFINED;
    }, 2);
    addFn("vertexAttrib2f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) { uint32_t idx = 0; double x = 0, y = 0; JS_ToUint32(ctx, &idx, argv[0]); JS_ToFloat64(ctx, &x, argv[1]); JS_ToFloat64(ctx, &y, argv[2]); glVertexAttrib2f(idx, static_cast<float>(x), static_cast<float>(y)); }
        return JS_UNDEFINED;
    }, 3);
    addFn("vertexAttrib3f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4) { uint32_t idx = 0; double x = 0, y = 0, z = 0; JS_ToUint32(ctx, &idx, argv[0]); JS_ToFloat64(ctx, &x, argv[1]); JS_ToFloat64(ctx, &y, argv[2]); JS_ToFloat64(ctx, &z, argv[3]); glVertexAttrib3f(idx, static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)); }
        return JS_UNDEFINED;
    }, 4);
    addFn("vertexAttrib4f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t idx = 0; double x = 0, y = 0, z = 0, w = 1;
            JS_ToUint32(ctx, &idx, argv[0]); JS_ToFloat64(ctx, &x, argv[1]); JS_ToFloat64(ctx, &y, argv[2]); JS_ToFloat64(ctx, &z, argv[3]); JS_ToFloat64(ctx, &w, argv[4]);
            glVertexAttrib4f(idx, static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w));
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("vertexAttrib4fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) {
            uint32_t idx = 0; JS_ToUint32(ctx, &idx, argv[0]);
            std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
            if (ExtractArrayDataView(ctx, argv[1], 0, 0, false, tmp, ptr, bytes) && ptr && bytes >= 16u)
                glVertexAttrib4fv(idx, reinterpret_cast<const float*>(ptr));
        }
        return JS_UNDEFINED;
    }, 2);

    // Shaders & Programs
    addFn("createShader", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t type = GL_VERTEX_SHADER;
        if (argc >= 1) JS_ToUint32(ctx, &type, argv[0]);
        const GLuint id = glCreateShader(type);
        self->m_Gl->ShaderIsVertex[id] = (type == GL_VERTEX_SHADER);
        return MakeGlHandle(ctx, id);
    }, 1);
    addFn("deleteShader", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) { glDeleteShader(id); self->m_Gl->ShaderIsVertex.erase(id); } }
        return JS_UNDEFINED;
    }, 1);
    addFn("shaderSource", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_UNDEFINED;
        const GLuint id = ExtractGlId(ctx, argv[0]);
        const char* src = JS_ToCString(ctx, argv[1]);
        if (src && id) {
            const bool isVert = self->m_Gl->ShaderIsVertex[id];
            const std::string translated = NativeWebGL2Context::TranslateWebGLShaderToGl410(src, isVert);
            const GLchar* ptr = translated.c_str();
            const GLint len = static_cast<GLint>(translated.size());
            glShaderSource(id, 1, &ptr, &len);
        }
        if (src) JS_FreeCString(ctx, src);
        return JS_UNDEFINED;
    }, 2);
    addFn("compileShader", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) {
            const GLuint id = ExtractGlId(ctx, argv[0]);
            if (id) {
                glCompileShader(id);
                GLint ok = 0;
                glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
                if (!ok) {
                    GLint logLen = 0;
                    glGetShaderiv(id, GL_INFO_LOG_LENGTH, &logLen);
                    std::string info(static_cast<size_t>(std::max(1, logLen)), '\0');
                    glGetShaderInfoLog(id, logLen, nullptr, info.data());
                    Logger::Log::Warning("[NativeWebGL2] Shader {} compile failed: {}", id, info.c_str());
                }
            }
        }
        return JS_UNDEFINED;
    }, 1);
    addFn("getShaderParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NULL;
        const GLuint id = ExtractGlId(ctx, argv[0]); uint32_t p = 0; JS_ToUint32(ctx, &p, argv[1]);
        GLint val = 0; glGetShaderiv(id, p, &val);
        if (p == GL_COMPILE_STATUS || p == GL_DELETE_STATUS) return JS_NewBool(ctx, val != 0);
        return JS_NewInt32(ctx, val);
    }, 2);
    addFn("getShaderInfoLog", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 1) return JS_NewString(ctx, "");
        const GLuint id = ExtractGlId(ctx, argv[0]);
        GLint len = 0; glGetShaderiv(id, GL_INFO_LOG_LENGTH, &len);
        if (len <= 1) return JS_NewString(ctx, "");
        std::string buf(static_cast<size_t>(len), '\0');
        GLsizei written = 0;
        glGetShaderInfoLog(id, len, &written, buf.data());
        return JS_NewStringLen(ctx, buf.data(), static_cast<size_t>(std::max<GLsizei>(0, written)));
    }, 1);
    addFn("createProgram", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        return MakeGlHandle(ctx, glCreateProgram());
    }, 0);
    addFn("deleteProgram", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteProgram(id); }
        return JS_UNDEFINED;
    }, 1);
    addFn("attachShader", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) glAttachShader(ExtractGlId(ctx, argv[0]), ExtractGlId(ctx, argv[1]));
        return JS_UNDEFINED;
    }, 2);
    addFn("detachShader", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) glDetachShader(ExtractGlId(ctx, argv[0]), ExtractGlId(ctx, argv[1]));
        return JS_UNDEFINED;
    }, 2);
    addFn("linkProgram", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) {
            const GLuint id = ExtractGlId(ctx, argv[0]);
            if (id) {
                glLinkProgram(id);
                GLint ok = 0;
                glGetProgramiv(id, GL_LINK_STATUS, &ok);
                if (!ok) {
                    GLint logLen = 0; glGetProgramiv(id, GL_INFO_LOG_LENGTH, &logLen);
                    std::string info(static_cast<size_t>(std::max(1, logLen)), '\0');
                    glGetProgramInfoLog(id, logLen, nullptr, info.data());
                    Logger::Log::Warning("[NativeWebGL2] Program {} link failed: {}", id, info.c_str());
                }
            }
        }
        return JS_UNDEFINED;
    }, 1);
    addFn("validateProgram", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) glValidateProgram(ExtractGlId(ctx, argv[0]));
        return JS_UNDEFINED;
    }, 1);
    addFn("useProgram", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLuint id = argc >= 1 ? ExtractGlId(ctx, argv[0]) : 0u;
        self->m_CurrentProgram = id;
        glUseProgram(id);
        return JS_UNDEFINED;
    }, 1);
    addFn("getProgramParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NULL;
        const GLuint id = ExtractGlId(ctx, argv[0]); uint32_t p = 0; JS_ToUint32(ctx, &p, argv[1]);
        GLint val = 0; glGetProgramiv(id, p, &val);
        if (p == GL_LINK_STATUS || p == GL_VALIDATE_STATUS || p == GL_DELETE_STATUS) return JS_NewBool(ctx, val != 0);
        return JS_NewInt32(ctx, val);
    }, 2);
    addFn("getProgramInfoLog", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 1) return JS_NewString(ctx, "");
        const GLuint id = ExtractGlId(ctx, argv[0]);
        GLint len = 0; glGetProgramiv(id, GL_INFO_LOG_LENGTH, &len);
        if (len <= 1) return JS_NewString(ctx, "");
        std::string buf(static_cast<size_t>(len), '\0');
        GLsizei written = 0;
        glGetProgramInfoLog(id, len, &written, buf.data());
        return JS_NewStringLen(ctx, buf.data(), static_cast<size_t>(std::max<GLsizei>(0, written)));
    }, 1);
    addFn("getActiveAttrib", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NULL;
        const GLuint id = ExtractGlId(ctx, argv[0]); uint32_t index = 0; JS_ToUint32(ctx, &index, argv[1]);
        while (glGetError() != GL_NO_ERROR) {}
        char nameBuf[512]{}; GLsizei len = 0; GLint size = 0; GLenum type = 0;
        glGetActiveAttrib(id, index, sizeof(nameBuf), &len, &size, &type, nameBuf);
        if (glGetError() != GL_NO_ERROR || len <= 0) return JS_NULL;
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "name", JS_NewStringLen(ctx, nameBuf, static_cast<size_t>(len)));
        JS_SetPropertyStr(ctx, o, "size", JS_NewInt32(ctx, size));
        JS_SetPropertyStr(ctx, o, "type", JS_NewUint32(ctx, type));
        return o;
    }, 2);
    addFn("getActiveUniform", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NULL;
        const GLuint id = ExtractGlId(ctx, argv[0]); uint32_t index = 0; JS_ToUint32(ctx, &index, argv[1]);
        while (glGetError() != GL_NO_ERROR) {}
        char nameBuf[512]{}; GLsizei len = 0; GLint size = 0; GLenum type = 0;
        glGetActiveUniform(id, index, sizeof(nameBuf), &len, &size, &type, nameBuf);
        if (glGetError() != GL_NO_ERROR || len <= 0) return JS_NULL;
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "name", JS_NewStringLen(ctx, nameBuf, static_cast<size_t>(len)));
        JS_SetPropertyStr(ctx, o, "size", JS_NewInt32(ctx, size));
        JS_SetPropertyStr(ctx, o, "type", JS_NewUint32(ctx, type));
        return o;
    }, 2);
    addFn("getAttribLocation", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NewInt32(ctx, -1);
        const char* n = JS_ToCString(ctx, argv[1]);
        const GLint loc = n ? glGetAttribLocation(ExtractGlId(ctx, argv[0]), n) : -1;
        if (n) JS_FreeCString(ctx, n);
        return JS_NewInt32(ctx, loc);
    }, 2);
    addFn("bindAttribLocation", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) {
            uint32_t idx = 0; JS_ToUint32(ctx, &idx, argv[1]);
            const char* n = JS_ToCString(ctx, argv[2]);
            if (n) { glBindAttribLocation(ExtractGlId(ctx, argv[0]), idx, n); JS_FreeCString(ctx, n); }
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("getUniformLocation", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NULL;
        const GLuint prog = ExtractGlId(ctx, argv[0]);
        const char* n = JS_ToCString(ctx, argv[1]);
        const GLint loc = n ? glGetUniformLocation(prog, n) : -1;
        if (n) JS_FreeCString(ctx, n);
        return MakeUniformLocHandle(ctx, prog, loc);
    }, 2);

    // Uniform setters
    addFn("uniform1f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { double a = 0; JS_ToFloat64(ctx, &a, argv[1]); glUniform1f(loc, static_cast<float>(a)); }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform2f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 3 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { double a = 0, b = 0; JS_ToFloat64(ctx, &a, argv[1]); JS_ToFloat64(ctx, &b, argv[2]); glUniform2f(loc, static_cast<float>(a), static_cast<float>(b)); }
        return JS_UNDEFINED;
    }, 3);
    addFn("uniform3f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 4 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { double a = 0, b = 0, c = 0; JS_ToFloat64(ctx, &a, argv[1]); JS_ToFloat64(ctx, &b, argv[2]); JS_ToFloat64(ctx, &c, argv[3]); glUniform3f(loc, static_cast<float>(a), static_cast<float>(b), static_cast<float>(c)); }
        return JS_UNDEFINED;
    }, 4);
    addFn("uniform4f", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 5 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { double a = 0, b = 0, c = 0, d = 0; JS_ToFloat64(ctx, &a, argv[1]); JS_ToFloat64(ctx, &b, argv[2]); JS_ToFloat64(ctx, &c, argv[3]); JS_ToFloat64(ctx, &d, argv[4]); glUniform4f(loc, static_cast<float>(a), static_cast<float>(b), static_cast<float>(c), static_cast<float>(d)); }
        return JS_UNDEFINED;
    }, 5);
    addFn("uniform1i", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { int32_t a = 0; JS_ToInt32(ctx, &a, argv[1]); glUniform1i(loc, a); }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform2i", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 3 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { int32_t a = 0, b = 0; JS_ToInt32(ctx, &a, argv[1]); JS_ToInt32(ctx, &b, argv[2]); glUniform2i(loc, a, b); }
        return JS_UNDEFINED;
    }, 3);
    addFn("uniform3i", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 4 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { int32_t a = 0, b = 0, c = 0; JS_ToInt32(ctx, &a, argv[1]); JS_ToInt32(ctx, &b, argv[2]); JS_ToInt32(ctx, &c, argv[3]); glUniform3i(loc, a, b, c); }
        return JS_UNDEFINED;
    }, 4);
    addFn("uniform4i", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 5 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { int32_t a = 0, b = 0, c = 0, d = 0; JS_ToInt32(ctx, &a, argv[1]); JS_ToInt32(ctx, &b, argv[2]); JS_ToInt32(ctx, &c, argv[3]); JS_ToInt32(ctx, &d, argv[4]); glUniform4i(loc, a, b, c, d); }
        return JS_UNDEFINED;
    }, 5);
    addFn("uniform1ui", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { uint32_t a = 0; JS_ToUint32(ctx, &a, argv[1]); glUniform1ui(loc, a); }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform2ui", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 3 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { uint32_t a = 0, b = 0; JS_ToUint32(ctx, &a, argv[1]); JS_ToUint32(ctx, &b, argv[2]); glUniform2ui(loc, a, b); }
        return JS_UNDEFINED;
    }, 3);
    addFn("uniform3ui", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 4 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { uint32_t a = 0, b = 0, c = 0; JS_ToUint32(ctx, &a, argv[1]); JS_ToUint32(ctx, &b, argv[2]); JS_ToUint32(ctx, &c, argv[3]); glUniform3ui(loc, a, b, c); }
        return JS_UNDEFINED;
    }, 4);
    addFn("uniform4ui", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 5 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc >= 0) { uint32_t a = 0, b = 0, c = 0, d = 0; JS_ToUint32(ctx, &a, argv[1]); JS_ToUint32(ctx, &b, argv[2]); JS_ToUint32(ctx, &c, argv[3]); JS_ToUint32(ctx, &d, argv[4]); glUniform4ui(loc, a, b, c, d); }
        return JS_UNDEFINED;
    }, 5);

    // Bind vector/matrix uniforms cleanly (supports both TypedArrays and JS Arrays)
    addFn("uniform1fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[1], off, len, hasLen, tmp, ptr, bytes) && ptr && bytes >= 4u)
            glUniform1fv(loc, static_cast<GLsizei>(bytes / 4u), reinterpret_cast<const float*>(ptr));
        else if (JS_IsArrayCtx(ctx, argv[1])) {
            JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
            uint32_t n = 0; JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            const size_t s = std::min<size_t>(off, n); const size_t cnt = hasLen ? std::min(len, n - s) : (n - s);
            std::vector<float> v(cnt);
            for (size_t i = 0; i < cnt; ++i) { JSValue el = JS_GetPropertyUint32(ctx, argv[1], static_cast<uint32_t>(s + i)); double d = 0; JS_ToFloat64(ctx, &d, el); JS_FreeValue(ctx, el); v[i] = static_cast<float>(d); }
            if (!v.empty()) glUniform1fv(loc, static_cast<GLsizei>(v.size()), v.data());
        }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform2fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[1], off, len, hasLen, tmp, ptr, bytes) && ptr && bytes >= 8u)
            glUniform2fv(loc, static_cast<GLsizei>(bytes / 8u), reinterpret_cast<const float*>(ptr));
        else if (JS_IsArrayCtx(ctx, argv[1])) {
            JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
            uint32_t n = 0; JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            const size_t s = std::min<size_t>(off, n); const size_t cnt = hasLen ? std::min(len, n - s) : (n - s);
            std::vector<float> v(cnt);
            for (size_t i = 0; i < cnt; ++i) { JSValue el = JS_GetPropertyUint32(ctx, argv[1], static_cast<uint32_t>(s + i)); double d = 0; JS_ToFloat64(ctx, &d, el); JS_FreeValue(ctx, el); v[i] = static_cast<float>(d); }
            if (v.size() >= 2u) glUniform2fv(loc, static_cast<GLsizei>(v.size() / 2u), v.data());
        }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform3fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[1], off, len, hasLen, tmp, ptr, bytes) && ptr && bytes >= 12u)
            glUniform3fv(loc, static_cast<GLsizei>(bytes / 12u), reinterpret_cast<const float*>(ptr));
        else if (JS_IsArrayCtx(ctx, argv[1])) {
            JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
            uint32_t n = 0; JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            const size_t s = std::min<size_t>(off, n); const size_t cnt = hasLen ? std::min(len, n - s) : (n - s);
            std::vector<float> v(cnt);
            for (size_t i = 0; i < cnt; ++i) { JSValue el = JS_GetPropertyUint32(ctx, argv[1], static_cast<uint32_t>(s + i)); double d = 0; JS_ToFloat64(ctx, &d, el); JS_FreeValue(ctx, el); v[i] = static_cast<float>(d); }
            if (v.size() >= 3u) glUniform3fv(loc, static_cast<GLsizei>(v.size() / 3u), v.data());
        }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform4fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[1], off, len, hasLen, tmp, ptr, bytes) && ptr && bytes >= 16u)
            glUniform4fv(loc, static_cast<GLsizei>(bytes / 16u), reinterpret_cast<const float*>(ptr));
        else if (JS_IsArrayCtx(ctx, argv[1])) {
            JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
            uint32_t n = 0; JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            const size_t s = std::min<size_t>(off, n); const size_t cnt = hasLen ? std::min(len, n - s) : (n - s);
            std::vector<float> v(cnt);
            for (size_t i = 0; i < cnt; ++i) { JSValue el = JS_GetPropertyUint32(ctx, argv[1], static_cast<uint32_t>(s + i)); double d = 0; JS_ToFloat64(ctx, &d, el); JS_FreeValue(ctx, el); v[i] = static_cast<float>(d); }
            if (v.size() >= 4u) glUniform4fv(loc, static_cast<GLsizei>(v.size() / 4u), v.data());
        }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform1iv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[1], off, len, hasLen, tmp, ptr, bytes) && ptr && bytes >= 4u)
            glUniform1iv(loc, static_cast<GLsizei>(bytes / 4u), reinterpret_cast<const int32_t*>(ptr));
        else if (JS_IsArrayCtx(ctx, argv[1])) {
            JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
            uint32_t n = 0; JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            const size_t s = std::min<size_t>(off, n); const size_t cnt = hasLen ? std::min(len, n - s) : (n - s);
            std::vector<int32_t> v(cnt);
            for (size_t i = 0; i < cnt; ++i) { JSValue el = JS_GetPropertyUint32(ctx, argv[1], static_cast<uint32_t>(s + i)); int32_t val = 0; JS_ToInt32(ctx, &val, el); JS_FreeValue(ctx, el); v[i] = val; }
            if (!v.empty()) glUniform1iv(loc, static_cast<GLsizei>(v.size()), v.data());
        }
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform1uiv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && !vals.empty())
            glUniform1uiv(loc, static_cast<GLsizei>(vals.size()), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform2uiv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && vals.size() >= 2u)
            glUniform2uiv(loc, static_cast<GLsizei>(vals.size() / 2u), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform3uiv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && vals.size() >= 3u)
            glUniform3uiv(loc, static_cast<GLsizei>(vals.size() / 3u), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform4uiv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<uint32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && vals.size() >= 4u)
            glUniform4uiv(loc, static_cast<GLsizei>(vals.size() / 4u), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform2iv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<int32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && vals.size() >= 2u)
            glUniform2iv(loc, static_cast<GLsizei>(vals.size() / 2u), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform3iv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<int32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && vals.size() >= 3u)
            glUniform3iv(loc, static_cast<GLsizei>(vals.size() / 3u), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniform4iv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 2 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 3) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[2]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 4 && !JS_IsUndefined(argv[3])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[3]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<int32_t> vals;
        if (ExtractNumericValues(ctx, argv[1], off, len, hasLen, vals) && vals.size() >= 4u)
            glUniform4iv(loc, static_cast<GLsizei>(vals.size() / 4u), vals.data());
        return JS_UNDEFINED;
    }, 2);
    addFn("uniformMatrix2fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 3 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        const bool tr = JS_ToBool(ctx, argv[1]) > 0;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 5 && !JS_IsUndefined(argv[4])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[4]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<float> vals;
        if (ExtractNumericValues(ctx, argv[2], off, len, hasLen, vals) && vals.size() >= 4u)
            glUniformMatrix2fv(loc, static_cast<GLsizei>(vals.size() / 4u), tr ? GL_TRUE : GL_FALSE, vals.data());
        return JS_UNDEFINED;
    }, 3);
    addFn("uniformMatrix3fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 3 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        const bool tr = JS_ToBool(ctx, argv[1]) > 0;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 5 && !JS_IsUndefined(argv[4])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[4]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<float> vals;
        if (ExtractNumericValues(ctx, argv[2], off, len, hasLen, vals) && vals.size() >= 9u)
            glUniformMatrix3fv(loc, static_cast<GLsizei>(vals.size() / 9u), tr ? GL_TRUE : GL_FALSE, vals.data());
        return JS_UNDEFINED;
    }, 3);
    addFn("uniformMatrix4fv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        const GLint loc = argc >= 3 ? ExtractUniformLoc(ctx, argv[0]) : -1;
        if (loc < 0) return JS_UNDEFINED;
        const bool tr = JS_ToBool(ctx, argv[1]) > 0;
        size_t off = 0, len = 0; bool hasLen = false;
        if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
        if (argc >= 5 && !JS_IsUndefined(argv[4])) { int64_t l = 0; JS_ToInt64(ctx, &l, argv[4]); len = static_cast<size_t>(std::max<int64_t>(0, l)); hasLen = true; }
        std::vector<float> vals;
        if (ExtractNumericValues(ctx, argv[2], off, len, hasLen, vals) && vals.size() >= 16u)
            glUniformMatrix4fv(loc, static_cast<GLsizei>(vals.size() / 16u), tr ? GL_TRUE : GL_FALSE, vals.data());
        return JS_UNDEFINED;
    }, 3);

    // Uniform blocks
    addFn("getUniformBlockIndex", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NewUint32(ctx, GL_INVALID_INDEX);
        const char* n = JS_ToCString(ctx, argv[1]);
        const GLuint idx = n ? glGetUniformBlockIndex(ExtractGlId(ctx, argv[0]), n) : GL_INVALID_INDEX;
        if (n) JS_FreeCString(ctx, n);
        return JS_NewUint32(ctx, idx);
    }, 2);
    addFn("uniformBlockBinding", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) {
            uint32_t bi = 0, bp = 0; JS_ToUint32(ctx, &bi, argv[1]); JS_ToUint32(ctx, &bp, argv[2]);
            glUniformBlockBinding(ExtractGlId(ctx, argv[0]), bi, bp);
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("getActiveUniformBlockParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 3) return JS_NULL;
        const GLuint prog = ExtractGlId(ctx, argv[0]); uint32_t bi = 0, pname = 0;
        JS_ToUint32(ctx, &bi, argv[1]); JS_ToUint32(ctx, &pname, argv[2]);
        if (pname == GL_UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES) {
            GLint count = 0; glGetActiveUniformBlockiv(prog, bi, GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS, &count);
            std::vector<GLint> ids(static_cast<size_t>(std::max(0, count)), 0);
            if (count > 0) glGetActiveUniformBlockiv(prog, bi, pname, ids.data());
            JSValue ab = JS_NewArrayBufferCopy(ctx, reinterpret_cast<const uint8_t*>(ids.data()), ids.size() * sizeof(GLint));
            JSValue ta = JS_NewTypedArray(ctx, 1, &ab, JS_TYPED_ARRAY_UINT32);
            JS_FreeValue(ctx, ab);
            return ta;
        }
        GLint val = 0;
        glGetActiveUniformBlockiv(prog, bi, pname, &val);
        return JS_NewInt32(ctx, val);
    }, 3);
    addFn("getUniformIndices", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2 || !JS_IsArrayCtx(ctx, argv[1])) return JS_NULL;
        const GLuint prog = ExtractGlId(ctx, argv[0]);
        JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
        uint32_t count = 0; JS_ToUint32(ctx, &count, lv); JS_FreeValue(ctx, lv);
        std::vector<std::string> names(count);
        std::vector<const GLchar*> ptrs(count);
        for (uint32_t i = 0; i < count; ++i) {
            JSValue el = JS_GetPropertyUint32(ctx, argv[1], i);
            if (const char* s = JS_ToCString(ctx, el)) { names[i] = s; JS_FreeCString(ctx, s); }
            JS_FreeValue(ctx, el);
            ptrs[i] = names[i].c_str();
        }
        std::vector<GLuint> indices(count, GL_INVALID_INDEX);
        if (count > 0) glGetUniformIndices(prog, static_cast<GLsizei>(count), ptrs.data(), indices.data());
        JSValue arr = JS_NewArray(ctx);
        for (uint32_t i = 0; i < count; ++i)
            JS_SetPropertyUint32(ctx, arr, i, JS_NewUint32(ctx, indices[i]));
        return arr;
    }, 2);
    addFn("getActiveUniforms", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 3 || !JS_IsArrayCtx(ctx, argv[1])) return JS_NULL;
        const GLuint prog = ExtractGlId(ctx, argv[0]); uint32_t pname = 0; JS_ToUint32(ctx, &pname, argv[2]);
        JSValue lv = JS_GetPropertyStr(ctx, argv[1], "length");
        uint32_t count = 0; JS_ToUint32(ctx, &count, lv); JS_FreeValue(ctx, lv);
        std::vector<GLuint> indices(count, 0u);
        for (uint32_t i = 0; i < count; ++i) {
            JSValue el = JS_GetPropertyUint32(ctx, argv[1], i);
            JS_ToUint32(ctx, &indices[i], el); JS_FreeValue(ctx, el);
        }
        std::vector<GLint> params(count, 0);
        if (count > 0) glGetActiveUniformsiv(prog, static_cast<GLsizei>(count), indices.data(), pname, params.data());
        JSValue arr = JS_NewArray(ctx);
        for (uint32_t i = 0; i < count; ++i)
            JS_SetPropertyUint32(ctx, arr, i, JS_NewInt32(ctx, params[i]));
        return arr;
    }, 3);

    // Textures
    addFn("createTexture", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        GLuint id = 0; glGenTextures(1, &id);
        return MakeGlHandle(ctx, id);
    }, 0);
    addFn("deleteTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteTextures(1, &id); }
        return JS_UNDEFINED;
    }, 1);
    addFn("isTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        return JS_NewBool(ctx, argc >= 1 && glIsTexture(ExtractGlId(ctx, argv[0])) != GL_FALSE);
    }, 1);
    addFn("activeTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { uint32_t u = GL_TEXTURE0; JS_ToUint32(ctx, &u, argv[0]); self->m_ActiveTextureUnit = u; glActiveTexture(u); }
        return JS_UNDEFINED;
    }, 1);
    addFn("bindTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) { uint32_t target = GL_TEXTURE_2D; JS_ToUint32(ctx, &target, argv[0]); glBindTexture(target, ExtractGlId(ctx, argv[1])); }
        return JS_UNDEFINED;
    }, 2);
    addFn("texParameteri", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) { uint32_t t = GL_TEXTURE_2D, p = 0; int32_t v = 0; JS_ToUint32(ctx, &t, argv[0]); JS_ToUint32(ctx, &p, argv[1]); JS_ToInt32(ctx, &v, argv[2]); glTexParameteri(t, p, v); }
        return JS_UNDEFINED;
    }, 3);
    addFn("texParameterf", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) { uint32_t t = GL_TEXTURE_2D, p = 0; double v = 0; JS_ToUint32(ctx, &t, argv[0]); JS_ToUint32(ctx, &p, argv[1]); JS_ToFloat64(ctx, &v, argv[2]); glTexParameterf(t, p, static_cast<float>(v)); }
        return JS_UNDEFINED;
    }, 3);
    addFn("generateMipmap", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { uint32_t t = GL_TEXTURE_2D; JS_ToUint32(ctx, &t, argv[0]); glGenerateMipmap(t); }
        return JS_UNDEFINED;
    }, 1);

    addFn("texStorage2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 5) return JS_UNDEFINED;
        uint32_t target = GL_TEXTURE_2D, internalFmt = GL_RGBA8; int32_t levels = 1, w = 1, h = 1;
        JS_ToUint32(ctx, &target, argv[0]); JS_ToInt32(ctx, &levels, argv[1]); JS_ToUint32(ctx, &internalFmt, argv[2]);
        JS_ToInt32(ctx, &w, argv[3]); JS_ToInt32(ctx, &h, argv[4]);
        GLenum baseFmt = GL_RGBA, pxType = GL_UNSIGNED_BYTE;
        MapSizedInternalFormatToBaseAndType(internalFmt, baseFmt, pxType);
        levels = std::max(1, levels);
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);
        for (int32_t lvl = 0; lvl < levels; ++lvl) {
            const int32_t mw = std::max(1, w >> lvl);
            const int32_t mh = std::max(1, h >> lvl);
            if (target == GL_TEXTURE_CUBE_MAP) {
                for (int face = 0; face < 6; ++face)
                    glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, lvl, static_cast<GLint>(internalFmt), mw, mh, 0, baseFmt, pxType, nullptr);
            } else {
                glTexImage2D(target, lvl, static_cast<GLint>(internalFmt), mw, mh, 0, baseFmt, pxType, nullptr);
            }
        }
        return JS_UNDEFINED;
    }, 5);

    addFn("texStorage3D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 6) return JS_UNDEFINED;
        uint32_t target = GL_TEXTURE_2D_ARRAY, internalFmt = GL_RGBA8; int32_t levels = 1, w = 1, h = 1, d = 1;
        JS_ToUint32(ctx, &target, argv[0]); JS_ToInt32(ctx, &levels, argv[1]); JS_ToUint32(ctx, &internalFmt, argv[2]);
        JS_ToInt32(ctx, &w, argv[3]); JS_ToInt32(ctx, &h, argv[4]); JS_ToInt32(ctx, &d, argv[5]);
        GLenum baseFmt = GL_RGBA, pxType = GL_UNSIGNED_BYTE;
        MapSizedInternalFormatToBaseAndType(internalFmt, baseFmt, pxType);
        levels = std::max(1, levels);
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);
        for (int32_t lvl = 0; lvl < levels; ++lvl) {
            const int32_t mw = std::max(1, w >> lvl);
            const int32_t mh = std::max(1, h >> lvl);
            const int32_t md = (target == GL_TEXTURE_3D) ? std::max(1, d >> lvl) : d;
            glTexImage3D(target, lvl, static_cast<GLint>(internalFmt), mw, mh, md, 0, baseFmt, pxType, nullptr);
        }
        return JS_UNDEFINED;
    }, 6);

    addFn("texImage2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 6) return JS_UNDEFINED;
        uint32_t target = GL_TEXTURE_2D, internalFmt = GL_RGBA, format = GL_RGBA, type = GL_UNSIGNED_BYTE;
        int32_t level = 0, w = 0, h = 0, border = 0;
        JS_ToUint32(ctx, &target, argv[0]); JS_ToInt32(ctx, &level, argv[1]); JS_ToUint32(ctx, &internalFmt, argv[2]);
        if (argc <= 7) {
            // (target, level, internalformat, format, type, source)
            JS_ToUint32(ctx, &format, argv[3]); JS_ToUint32(ctx, &type, argv[4]);
            if (JS_IsObject(argv[5])) {
                JSValue wv = JS_GetPropertyStr(ctx, argv[5], "width");
                JSValue hv = JS_GetPropertyStr(ctx, argv[5], "height");
                JS_ToInt32(ctx, &w, wv); JS_ToInt32(ctx, &h, hv);
                JS_FreeValue(ctx, wv); JS_FreeValue(ctx, hv);
                JSValue pxVal = JS_GetPropertyStr(ctx, argv[5], "__luciaRgba");
                if (JS_IsUndefined(pxVal) || JS_IsNull(pxVal)) {
                    JS_FreeValue(ctx, pxVal);
                    pxVal = JS_GetPropertyStr(ctx, argv[5], "data");
                }
                std::vector<uint8_t> pixels; const uint8_t* ptr = nullptr; size_t bytes = 0;
                ExtractArrayDataView(ctx, pxVal, 0, 0, false, pixels, ptr, bytes);
                JS_FreeValue(ctx, pxVal);
                if (!pixels.empty() && w > 0 && h > 0)
                    ApplyUnpackPixelTransforms(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), format, type, self->m_UnpackFlipY, self->m_UnpackPremultiplyAlpha);
                glTexImage2D(target, level, static_cast<GLint>(internalFmt), w, h, 0, format, NormalizeGlType(type), pixels.empty() ? nullptr : pixels.data());
            }
            return JS_UNDEFINED;
        }
        // (target, level, internalformat, width, height, border, format, type, pixels[, srcOffset])
        JS_ToInt32(ctx, &w, argv[3]); JS_ToInt32(ctx, &h, argv[4]); JS_ToInt32(ctx, &border, argv[5]);
        JS_ToUint32(ctx, &format, argv[6]); JS_ToUint32(ctx, &type, argv[7]);
        size_t srcOffset = 0;
        if (argc >= 10) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[9]); srcOffset = static_cast<size_t>(std::max<int64_t>(0, o)); }
        std::vector<uint8_t> pixels; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (argc >= 9 && !JS_IsNull(argv[8]) && !JS_IsUndefined(argv[8])) {
            ExtractArrayDataView(ctx, argv[8], srcOffset, 0, false, pixels, ptr, bytes);
            if (!pixels.empty() && w > 0 && h > 0)
                ApplyUnpackPixelTransforms(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), format, type, self->m_UnpackFlipY, self->m_UnpackPremultiplyAlpha);
        }
        glTexImage2D(target, level, static_cast<GLint>(internalFmt), w, h, border, format, NormalizeGlType(type), ptr ? pixels.data() : nullptr);
        return JS_UNDEFINED;
    }, 6);

    addFn("texSubImage2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 7) return JS_UNDEFINED;
        uint32_t target = GL_TEXTURE_2D, format = GL_RGBA, type = GL_UNSIGNED_BYTE;
        int32_t level = 0, xoff = 0, yoff = 0, w = 0, h = 0;
        JS_ToUint32(ctx, &target, argv[0]); JS_ToInt32(ctx, &level, argv[1]);
        JS_ToInt32(ctx, &xoff, argv[2]); JS_ToInt32(ctx, &yoff, argv[3]);
        if (argc <= 8) {
            // (target, level, xoffset, yoffset, format, type, source)
            JS_ToUint32(ctx, &format, argv[4]); JS_ToUint32(ctx, &type, argv[5]);
            if (JS_IsObject(argv[6])) {
                JSValue wv = JS_GetPropertyStr(ctx, argv[6], "width");
                JSValue hv = JS_GetPropertyStr(ctx, argv[6], "height");
                JS_ToInt32(ctx, &w, wv); JS_ToInt32(ctx, &h, hv);
                JS_FreeValue(ctx, wv); JS_FreeValue(ctx, hv);
                JSValue pxVal = JS_GetPropertyStr(ctx, argv[6], "__luciaRgba");
                if (JS_IsUndefined(pxVal) || JS_IsNull(pxVal)) {
                    JS_FreeValue(ctx, pxVal);
                    pxVal = JS_GetPropertyStr(ctx, argv[6], "data");
                }
                std::vector<uint8_t> pixels; const uint8_t* ptr = nullptr; size_t bytes = 0;
                ExtractArrayDataView(ctx, pxVal, 0, 0, false, pixels, ptr, bytes);
                JS_FreeValue(ctx, pxVal);
                if (!pixels.empty() && w > 0 && h > 0)
                    ApplyUnpackPixelTransforms(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), format, type, self->m_UnpackFlipY, self->m_UnpackPremultiplyAlpha);
                if (!pixels.empty() && w > 0 && h > 0)
                    glTexSubImage2D(target, level, xoff, yoff, w, h, format, NormalizeGlType(type), pixels.data());
            }
            return JS_UNDEFINED;
        }
        JS_ToInt32(ctx, &w, argv[4]); JS_ToInt32(ctx, &h, argv[5]);
        JS_ToUint32(ctx, &format, argv[6]); JS_ToUint32(ctx, &type, argv[7]);
        size_t srcOffset = 0;
        if (argc >= 10) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[9]); srcOffset = static_cast<size_t>(std::max<int64_t>(0, o)); }
        std::vector<uint8_t> pixels; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (argc >= 9 && ExtractArrayDataView(ctx, argv[8], srcOffset, 0, false, pixels, ptr, bytes) && ptr) {
            if (w > 0 && h > 0)
                ApplyUnpackPixelTransforms(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), format, type, self->m_UnpackFlipY, self->m_UnpackPremultiplyAlpha);
            glTexSubImage2D(target, level, xoff, yoff, w, h, format, NormalizeGlType(type), pixels.data());
        }
        return JS_UNDEFINED;
    }, 7);

    addFn("texImage3D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 10) return JS_UNDEFINED;
        uint32_t target = GL_TEXTURE_3D, internalFmt = GL_RGBA, format = GL_RGBA, type = GL_UNSIGNED_BYTE;
        int32_t level = 0, w = 0, h = 0, d = 0, border = 0;
        JS_ToUint32(ctx, &target, argv[0]); JS_ToInt32(ctx, &level, argv[1]); JS_ToUint32(ctx, &internalFmt, argv[2]);
        JS_ToInt32(ctx, &w, argv[3]); JS_ToInt32(ctx, &h, argv[4]); JS_ToInt32(ctx, &d, argv[5]);
        JS_ToInt32(ctx, &border, argv[6]); JS_ToUint32(ctx, &format, argv[7]); JS_ToUint32(ctx, &type, argv[8]);
        size_t srcOffset = 0;
        if (argc >= 11) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[10]); srcOffset = static_cast<size_t>(std::max<int64_t>(0, o)); }
        std::vector<uint8_t> pixels; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (!JS_IsNull(argv[9]) && !JS_IsUndefined(argv[9])) {
            ExtractArrayDataView(ctx, argv[9], srcOffset, 0, false, pixels, ptr, bytes);
            if (!pixels.empty() && w > 0 && h > 0 && d > 0)
                ApplyUnpackPixelTransforms(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), format, type, self->m_UnpackFlipY, self->m_UnpackPremultiplyAlpha, static_cast<uint32_t>(d));
        }
        glTexImage3D(target, level, static_cast<GLint>(internalFmt), w, h, d, border, format, NormalizeGlType(type), ptr ? pixels.data() : nullptr);
        return JS_UNDEFINED;
    }, 10);

    addFn("texSubImage3D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 11) return JS_UNDEFINED;
        uint32_t target = GL_TEXTURE_2D_ARRAY, format = GL_RGBA, type = GL_UNSIGNED_BYTE;
        int32_t level = 0, xoff = 0, yoff = 0, zoff = 0, w = 0, h = 0, d = 0;
        JS_ToUint32(ctx, &target, argv[0]); JS_ToInt32(ctx, &level, argv[1]);
        JS_ToInt32(ctx, &xoff, argv[2]); JS_ToInt32(ctx, &yoff, argv[3]); JS_ToInt32(ctx, &zoff, argv[4]);
        JS_ToInt32(ctx, &w, argv[5]); JS_ToInt32(ctx, &h, argv[6]); JS_ToInt32(ctx, &d, argv[7]);
        JS_ToUint32(ctx, &format, argv[8]); JS_ToUint32(ctx, &type, argv[9]);
        size_t srcOffset = 0;
        if (argc >= 12) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[11]); srcOffset = static_cast<size_t>(std::max<int64_t>(0, o)); }
        std::vector<uint8_t> pixels; const uint8_t* ptr = nullptr; size_t bytes = 0;
        if (ExtractArrayDataView(ctx, argv[10], srcOffset, 0, false, pixels, ptr, bytes) && ptr) {
            if (w > 0 && h > 0 && d > 0)
                ApplyUnpackPixelTransforms(pixels, static_cast<uint32_t>(w), static_cast<uint32_t>(h), format, type, self->m_UnpackFlipY, self->m_UnpackPremultiplyAlpha, static_cast<uint32_t>(d));
            glTexSubImage3D(target, level, xoff, yoff, zoff, w, h, d, format, NormalizeGlType(type), pixels.data());
        }
        return JS_UNDEFINED;
    }, 11);

    addFn("compressedTexImage2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 7) {
            uint32_t t = GL_TEXTURE_2D, internalFmt = 0; int32_t lvl = 0, w = 0, h = 0, border = 0;
            JS_ToUint32(ctx, &t, argv[0]); JS_ToInt32(ctx, &lvl, argv[1]); JS_ToUint32(ctx, &internalFmt, argv[2]);
            JS_ToInt32(ctx, &w, argv[3]); JS_ToInt32(ctx, &h, argv[4]); JS_ToInt32(ctx, &border, argv[5]);
            std::vector<uint8_t> tmp; const uint8_t* ptr = nullptr; size_t bytes = 0;
            if (ExtractArrayDataView(ctx, argv[6], 0, 0, false, tmp, ptr, bytes) && ptr)
                glCompressedTexImage2D(t, lvl, internalFmt, w, h, border, static_cast<GLsizei>(bytes), ptr);
        }
        return JS_UNDEFINED;
    }, 7);
    addFn("copyTexImage2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 8) {
            uint32_t t = GL_TEXTURE_2D, internalFmt = GL_RGBA; int32_t lvl = 0, x = 0, y = 0, w = 0, h = 0, b = 0;
            JS_ToUint32(ctx, &t, argv[0]); JS_ToInt32(ctx, &lvl, argv[1]); JS_ToUint32(ctx, &internalFmt, argv[2]);
            JS_ToInt32(ctx, &x, argv[3]); JS_ToInt32(ctx, &y, argv[4]); JS_ToInt32(ctx, &w, argv[5]); JS_ToInt32(ctx, &h, argv[6]); JS_ToInt32(ctx, &b, argv[7]);
            glCopyTexImage2D(t, lvl, internalFmt, x, y, w, h, b);
        }
        return JS_UNDEFINED;
    }, 8);
    addFn("copyTexSubImage2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 8) {
            uint32_t t = GL_TEXTURE_2D; int32_t lvl = 0, xo = 0, yo = 0, x = 0, y = 0, w = 0, h = 0;
            JS_ToUint32(ctx, &t, argv[0]); JS_ToInt32(ctx, &lvl, argv[1]); JS_ToInt32(ctx, &xo, argv[2]); JS_ToInt32(ctx, &yo, argv[3]);
            JS_ToInt32(ctx, &x, argv[4]); JS_ToInt32(ctx, &y, argv[5]); JS_ToInt32(ctx, &w, argv[6]); JS_ToInt32(ctx, &h, argv[7]);
            glCopyTexSubImage2D(t, lvl, xo, yo, x, y, w, h);
        }
        return JS_UNDEFINED;
    }, 8);

    // Framebuffers & Renderbuffers
    addFn("createFramebuffer", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        GLuint id = 0; glGenFramebuffers(1, &id);
        return MakeGlHandle(ctx, id);
    }, 0);
    addFn("deleteFramebuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteFramebuffers(1, &id); }
        return JS_UNDEFINED;
    }, 1);
    addFn("isFramebuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        return JS_NewBool(ctx, argc >= 1 && glIsFramebuffer(ExtractGlId(ctx, argv[0])) != GL_FALSE);
    }, 1);
    addFn("bindFramebuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) {
            uint32_t target = GL_FRAMEBUFFER; JS_ToUint32(ctx, &target, argv[0]);
            const GLuint userId = ExtractGlId(ctx, argv[1]);
            const GLuint realId = (userId == 0u) ? self->m_Gl->DefaultFbo : userId;
            if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) self->m_BoundDrawFbo = userId;
            if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER) self->m_BoundReadFbo = userId;
            glBindFramebuffer(target, realId);
        }
        return JS_UNDEFINED;
    }, 2);
    addFn("checkFramebufferStatus", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        uint32_t target = GL_FRAMEBUFFER; if (argc >= 1) JS_ToUint32(ctx, &target, argv[0]);
        return JS_NewUint32(ctx, glCheckFramebufferStatus(target));
    }, 1);
    addFn("framebufferTexture2D", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t target = GL_FRAMEBUFFER, att = GL_COLOR_ATTACHMENT0, texTarget = GL_TEXTURE_2D; int32_t lvl = 0;
            JS_ToUint32(ctx, &target, argv[0]); JS_ToUint32(ctx, &att, argv[1]); JS_ToUint32(ctx, &texTarget, argv[2]);
            const GLuint tex = ExtractGlId(ctx, argv[3]); JS_ToInt32(ctx, &lvl, argv[4]);
            glFramebufferTexture2D(target, att, texTarget, tex, lvl);
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("framebufferTextureLayer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t target = GL_FRAMEBUFFER, att = GL_COLOR_ATTACHMENT0; int32_t lvl = 0, layer = 0;
            JS_ToUint32(ctx, &target, argv[0]); JS_ToUint32(ctx, &att, argv[1]);
            const GLuint tex = ExtractGlId(ctx, argv[2]); JS_ToInt32(ctx, &lvl, argv[3]); JS_ToInt32(ctx, &layer, argv[4]);
            glFramebufferTextureLayer(target, att, tex, lvl, layer);
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("framebufferRenderbuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4) {
            uint32_t target = GL_FRAMEBUFFER, att = GL_COLOR_ATTACHMENT0, rbt = GL_RENDERBUFFER;
            JS_ToUint32(ctx, &target, argv[0]); JS_ToUint32(ctx, &att, argv[1]); JS_ToUint32(ctx, &rbt, argv[2]);
            glFramebufferRenderbuffer(target, att, rbt, ExtractGlId(ctx, argv[3]));
        }
        return JS_UNDEFINED;
    }, 4);
    addFn("blitFramebuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 10) {
            int32_t sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0, dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;
            uint32_t mask = GL_COLOR_BUFFER_BIT, filter = GL_NEAREST;
            JS_ToInt32(ctx, &sx0, argv[0]); JS_ToInt32(ctx, &sy0, argv[1]); JS_ToInt32(ctx, &sx1, argv[2]); JS_ToInt32(ctx, &sy1, argv[3]);
            JS_ToInt32(ctx, &dx0, argv[4]); JS_ToInt32(ctx, &dy0, argv[5]); JS_ToInt32(ctx, &dx1, argv[6]); JS_ToInt32(ctx, &dy1, argv[7]);
            JS_ToUint32(ctx, &mask, argv[8]); JS_ToUint32(ctx, &filter, argv[9]);
            glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 10);
    addFn("drawBuffers", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1 && JS_IsArrayCtx(ctx, argv[0])) {
            JSValue lv = JS_GetPropertyStr(ctx, argv[0], "length");
            uint32_t n = 0; JS_ToUint32(ctx, &n, lv); JS_FreeValue(ctx, lv);
            std::vector<GLenum> bufs(n, GL_NONE);
            for (uint32_t i = 0; i < n; ++i) {
                JSValue el = JS_GetPropertyUint32(ctx, argv[0], i);
                uint32_t b = GL_NONE; JS_ToUint32(ctx, &b, el); JS_FreeValue(ctx, el);
                bufs[i] = (b == GL_BACK && self->m_BoundDrawFbo == 0u) ? GL_COLOR_ATTACHMENT0 : b;
            }
            if (!bufs.empty()) glDrawBuffers(static_cast<GLsizei>(bufs.size()), bufs.data());
        }
        return JS_UNDEFINED;
    }, 1);
    addFn("readBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) {
            uint32_t src = GL_COLOR_ATTACHMENT0; JS_ToUint32(ctx, &src, argv[0]);
            if (src == GL_BACK && self->m_BoundReadFbo == 0u) src = GL_COLOR_ATTACHMENT0;
            glReadBuffer(src);
        }
        return JS_UNDEFINED;
    }, 1);
    addFn("invalidateFramebuffer", [](JSContext*, JSValueConst, int, JSValueConst*) -> JSValue { return JS_UNDEFINED; }, 2);
    addFn("clearBufferfv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) {
            uint32_t buf = GL_COLOR; int32_t db = 0; JS_ToUint32(ctx, &buf, argv[0]); JS_ToInt32(ctx, &db, argv[1]);
            size_t off = 0;
            if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
            std::vector<float> vals;
            if (ExtractNumericValues(ctx, argv[2], off, 0, false, vals) && !vals.empty())
                glClearBufferfv(buf, db, vals.data());
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("clearBufferuiv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) {
            uint32_t buf = GL_COLOR; int32_t db = 0; JS_ToUint32(ctx, &buf, argv[0]); JS_ToInt32(ctx, &db, argv[1]);
            size_t off = 0;
            if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
            std::vector<uint32_t> vals;
            if (ExtractNumericValues(ctx, argv[2], off, 0, false, vals) && !vals.empty())
                glClearBufferuiv(buf, db, vals.data());
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("clearBufferiv", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) {
            uint32_t buf = GL_COLOR; int32_t db = 0; JS_ToUint32(ctx, &buf, argv[0]); JS_ToInt32(ctx, &db, argv[1]);
            size_t off = 0;
            if (argc >= 4) { int64_t o = 0; JS_ToInt64(ctx, &o, argv[3]); off = static_cast<size_t>(std::max<int64_t>(0, o)); }
            std::vector<int32_t> vals;
            if (ExtractNumericValues(ctx, argv[2], off, 0, false, vals) && !vals.empty())
                glClearBufferiv(buf, db, vals.data());
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("clearBufferfi", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4) {
            uint32_t buf = GL_DEPTH_STENCIL; int32_t db = 0, st = 0; double d = 1.0;
            JS_ToUint32(ctx, &buf, argv[0]); JS_ToInt32(ctx, &db, argv[1]); JS_ToFloat64(ctx, &d, argv[2]); JS_ToInt32(ctx, &st, argv[3]);
            glClearBufferfi(buf, db, static_cast<float>(d), st);
        }
        return JS_UNDEFINED;
    }, 4);

    addFn("createRenderbuffer", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        GL2_SELF();
        GLuint id = 0; glGenRenderbuffers(1, &id);
        return MakeGlHandle(ctx, id);
    }, 0);
    addFn("deleteRenderbuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 1) { const GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteRenderbuffers(1, &id); }
        return JS_UNDEFINED;
    }, 1);
    addFn("isRenderbuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        return JS_NewBool(ctx, argc >= 1 && glIsRenderbuffer(ExtractGlId(ctx, argv[0])) != GL_FALSE);
    }, 1);
    addFn("bindRenderbuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 2) { uint32_t t = GL_RENDERBUFFER; JS_ToUint32(ctx, &t, argv[0]); glBindRenderbuffer(t, ExtractGlId(ctx, argv[1])); }
        return JS_UNDEFINED;
    }, 2);
    addFn("renderbufferStorage", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4) {
            uint32_t t = GL_RENDERBUFFER, fmt = GL_RGBA8; int32_t w = 1, h = 1;
            JS_ToUint32(ctx, &t, argv[0]); JS_ToUint32(ctx, &fmt, argv[1]); JS_ToInt32(ctx, &w, argv[2]); JS_ToInt32(ctx, &h, argv[3]);
            glRenderbufferStorage(t, NormalizeRenderbufferFormat(fmt), w, h);
        }
        return JS_UNDEFINED;
    }, 4);
    addFn("renderbufferStorageMultisample", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t t = GL_RENDERBUFFER, fmt = GL_RGBA8; int32_t samples = 4, w = 1, h = 1;
            JS_ToUint32(ctx, &t, argv[0]); JS_ToInt32(ctx, &samples, argv[1]); JS_ToUint32(ctx, &fmt, argv[2]);
            JS_ToInt32(ctx, &w, argv[3]); JS_ToInt32(ctx, &h, argv[4]);
            GLint maxSamples = 4;
            glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
            const GLsizei clampedSamples = static_cast<GLsizei>(std::clamp<int32_t>(samples, 0, std::max<GLint>(1, maxSamples)));
            glRenderbufferStorageMultisample(t, clampedSamples, NormalizeRenderbufferFormat(fmt), w, h);
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("readPixels", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 7) return JS_UNDEFINED;
        int32_t x = 0, y = 0, w = 0, h = 0; uint32_t fmt = GL_RGBA, type = GL_UNSIGNED_BYTE;
        JS_ToInt32(ctx, &x, argv[0]); JS_ToInt32(ctx, &y, argv[1]); JS_ToInt32(ctx, &w, argv[2]); JS_ToInt32(ctx, &h, argv[3]);
        JS_ToUint32(ctx, &fmt, argv[4]); JS_ToUint32(ctx, &type, argv[5]);
        if (JS_IsNumber(argv[6])) {
            int64_t pboOffset = 0;
            JS_ToInt64(ctx, &pboOffset, argv[6]);
            glReadPixels(x, y, w, h, fmt, NormalizeGlType(type), reinterpret_cast<void*>(static_cast<uintptr_t>(std::max<int64_t>(0, pboOffset))));
            return JS_UNDEFINED;
        }
        size_t dstElemOffset = 0;
        if (argc >= 8) {
            int64_t o = 0;
            JS_ToInt64(ctx, &o, argv[7]);
            dstElemOffset = static_cast<size_t>(std::max<int64_t>(0, o));
        }
        size_t bo = 0, bl = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, argv[6], &bo, &bl, &bpe);
        if (!JS_IsException(ab)) {
            size_t backingSz = 0;
            uint8_t* raw = JS_GetArrayBuffer(ctx, &backingSz, ab);
            const size_t elemSz = std::max<size_t>(1u, bpe);
            const size_t dstByteOffset = dstElemOffset * elemSz;
            if (w <= 0 || h <= 0) {
                JS_FreeValue(ctx, ab);
                return JS_UNDEFINED;
            }
            size_t comps = 0;
            switch (fmt) {
            case GL_RED:
            case GL_RED_INTEGER:
            case GL_ALPHA:
            case 0x1909u: // GL_LUMINANCE
            case GL_DEPTH_COMPONENT:
                comps = 1u;
                break;
            case GL_RG:
            case GL_RG_INTEGER:
            case 0x190Au: // GL_LUMINANCE_ALPHA
            case GL_DEPTH_STENCIL:
                comps = 2u;
                break;
            case GL_RGB:
            case GL_RGB_INTEGER:
                comps = 3u;
                break;
            case GL_RGBA:
            case GL_RGBA_INTEGER:
                comps = 4u;
                break;
            default:
                comps = 0u;
                break;
            }
            size_t bpp = 0;
            const uint32_t normType = NormalizeGlType(type);
            switch (normType) {
            case GL_BYTE:
            case GL_UNSIGNED_BYTE:
                bpp = comps * 1u;
                break;
            case GL_SHORT:
            case GL_UNSIGNED_SHORT:
            case GL_HALF_FLOAT:
                bpp = comps * 2u;
                break;
            case GL_INT:
            case GL_UNSIGNED_INT:
            case GL_FLOAT:
                bpp = comps * 4u;
                break;
            case GL_UNSIGNED_SHORT_5_6_5:
            case GL_UNSIGNED_SHORT_4_4_4_4:
            case GL_UNSIGNED_SHORT_5_5_5_1:
                bpp = 2u;
                break;
            case GL_UNSIGNED_INT_2_10_10_10_REV:
            case GL_UNSIGNED_INT_10F_11F_11F_REV:
            case GL_UNSIGNED_INT_5_9_9_9_REV:
            case GL_UNSIGNED_INT_24_8:
                bpp = 4u;
                break;
            case GL_FLOAT_32_UNSIGNED_INT_24_8_REV:
                bpp = 8u;
                break;
            default:
                bpp = 0u;
                break;
            }
            GLint packAlign = 4;
            GLint packRowLen = 0;
            glGetIntegerv(GL_PACK_ALIGNMENT, &packAlign);
            glGetIntegerv(GL_PACK_ROW_LENGTH, &packRowLen);
            const size_t align = static_cast<size_t>(packAlign > 0 ? packAlign : 1);
            const size_t rowWidthPx = (packRowLen > 0) ? static_cast<size_t>(packRowLen) : static_cast<size_t>(w);
            const size_t wU = static_cast<size_t>(w);
            const size_t hU = static_cast<size_t>(h);
            bool fits = false;
            size_t requiredBytes = 0;
            if (bpp > 0u && rowWidthPx <= std::numeric_limits<size_t>::max() / bpp &&
                wU <= std::numeric_limits<size_t>::max() / bpp) {
                const size_t rowBytes = wU * bpp;
                const size_t strideUnaligned = rowWidthPx * bpp;
                const size_t rem = strideUnaligned % align;
                const size_t pad = (rem == 0u) ? 0u : (align - rem);
                if (strideUnaligned <= std::numeric_limits<size_t>::max() - pad) {
                    const size_t alignedStride = strideUnaligned + pad;
                    if (hU - 1u <= (std::numeric_limits<size_t>::max() - rowBytes) / std::max<size_t>(1u, alignedStride)) {
                        requiredBytes = (hU - 1u) * alignedStride + rowBytes;
                        fits = (bo <= backingSz && bl <= backingSz - bo &&
                                dstByteOffset <= bl && requiredBytes <= bl - dstByteOffset);
                    }
                }
            }
            if (raw && fits)
                glReadPixels(x, y, w, h, fmt, normType, raw + bo + dstByteOffset);
            JS_FreeValue(ctx, ab);
        } else {
            JSValue exc = JS_GetException(ctx);
            JS_FreeValue(ctx, exc);
        }
        return JS_UNDEFINED;
    }, 7);

    // Draw calls
    addFn("drawArrays", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 3) {
            uint32_t mode = GL_TRIANGLES; int32_t first = 0, count = 0;
            JS_ToUint32(ctx, &mode, argv[0]); JS_ToInt32(ctx, &first, argv[1]); JS_ToInt32(ctx, &count, argv[2]);
            if (self->m_BoundDrawFbo == 0u) self->SyncCanvasDimensionsFromJs();
            glDrawArrays(mode, first, count);
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 3);
    addFn("drawElements", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4) {
            uint32_t mode = GL_TRIANGLES, type = GL_UNSIGNED_SHORT; int32_t count = 0; int64_t offset = 0;
            JS_ToUint32(ctx, &mode, argv[0]); JS_ToInt32(ctx, &count, argv[1]); JS_ToUint32(ctx, &type, argv[2]); JS_ToInt64(ctx, &offset, argv[3]);
            if (self->m_BoundDrawFbo == 0u) self->SyncCanvasDimensionsFromJs();
            glDrawElements(mode, count, type, reinterpret_cast<const void*>(static_cast<uintptr_t>(std::max<int64_t>(0, offset))));
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 4);
    addFn("drawArraysInstanced", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 4) {
            uint32_t mode = GL_TRIANGLES; int32_t first = 0, count = 0, primCount = 1;
            JS_ToUint32(ctx, &mode, argv[0]); JS_ToInt32(ctx, &first, argv[1]); JS_ToInt32(ctx, &count, argv[2]); JS_ToInt32(ctx, &primCount, argv[3]);
            if (self->m_BoundDrawFbo == 0u) self->SyncCanvasDimensionsFromJs();
            glDrawArraysInstanced(mode, first, count, primCount);
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 4);
    addFn("drawElementsInstanced", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 5) {
            uint32_t mode = GL_TRIANGLES, type = GL_UNSIGNED_SHORT; int32_t count = 0, primCount = 1; int64_t offset = 0;
            JS_ToUint32(ctx, &mode, argv[0]); JS_ToInt32(ctx, &count, argv[1]); JS_ToUint32(ctx, &type, argv[2]);
            JS_ToInt64(ctx, &offset, argv[3]); JS_ToInt32(ctx, &primCount, argv[4]);
            if (self->m_BoundDrawFbo == 0u) self->SyncCanvasDimensionsFromJs();
            glDrawElementsInstanced(mode, count, type, reinterpret_cast<const void*>(static_cast<uintptr_t>(std::max<int64_t>(0, offset))), primCount);
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 5);
    addFn("drawRangeElements", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc >= 6) {
            uint32_t mode = GL_TRIANGLES, s = 0, e = 0, type = GL_UNSIGNED_SHORT; int32_t count = 0; int64_t offset = 0;
            JS_ToUint32(ctx, &mode, argv[0]); JS_ToUint32(ctx, &s, argv[1]); JS_ToUint32(ctx, &e, argv[2]);
            JS_ToInt32(ctx, &count, argv[3]); JS_ToUint32(ctx, &type, argv[4]); JS_ToInt64(ctx, &offset, argv[5]);
            if (self->m_BoundDrawFbo == 0u) self->SyncCanvasDimensionsFromJs();
            glDrawRangeElements(mode, s, e, count, type, reinterpret_cast<const void*>(static_cast<uintptr_t>(std::max<int64_t>(0, offset))));
            self->MarkDirtyIfDefaultDrawFbo();
        }
        return JS_UNDEFINED;
    }, 6);

    // Samplers & Queries & Sync
    addFn("createSampler", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue { GL2_SELF(); GLuint id = 0; glGenSamplers(1, &id); return MakeGlHandle(ctx, id); }, 0);
    addFn("deleteSampler", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 1) { GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteSamplers(1, &id); } return JS_UNDEFINED; }, 1);
    addFn("bindSampler", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 2) { uint32_t u = 0; JS_ToUint32(ctx, &u, argv[0]); glBindSampler(u, ExtractGlId(ctx, argv[1])); } return JS_UNDEFINED; }, 2);
    addFn("samplerParameteri", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 3) { uint32_t p = 0; int32_t v = 0; JS_ToUint32(ctx, &p, argv[1]); JS_ToInt32(ctx, &v, argv[2]); glSamplerParameteri(ExtractGlId(ctx, argv[0]), p, v); } return JS_UNDEFINED; }, 3);
    addFn("samplerParameterf", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 3) { uint32_t p = 0; double v = 0.0; JS_ToUint32(ctx, &p, argv[1]); JS_ToFloat64(ctx, &v, argv[2]); glSamplerParameterf(ExtractGlId(ctx, argv[0]), p, static_cast<GLfloat>(v)); } return JS_UNDEFINED; }, 3);
    addFn("getInternalformatParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 3) return JS_NULL;
        uint32_t pname = 0;
        JS_ToUint32(ctx, &pname, argv[2]);
        if (pname == GL_SAMPLES) {
            GLint maxSamples = 4;
            glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
            std::vector<int32_t> counts;
            for (int32_t s = std::max<int32_t>(1, maxSamples); s >= 1; s /= 2)
                counts.push_back(s);
            JSValue arr = JS_NewArray(ctx);
            for (uint32_t i = 0; i < static_cast<uint32_t>(counts.size()); ++i)
                JS_SetPropertyUint32(ctx, arr, i, JS_NewInt32(ctx, counts[i]));
            return arr;
        }
        return JS_NULL;
    }, 3);
    addFn("createQuery", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue { GL2_SELF(); GLuint id = 0; glGenQueries(1, &id); return MakeGlHandle(ctx, id); }, 0);
    addFn("deleteQuery", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 1) { GLuint id = ExtractGlId(ctx, argv[0]); if (id) glDeleteQueries(1, &id); } return JS_UNDEFINED; }, 1);
    addFn("beginQuery", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 2) { uint32_t t = 0; JS_ToUint32(ctx, &t, argv[0]); glBeginQuery(t, ExtractGlId(ctx, argv[1])); } return JS_UNDEFINED; }, 2);
    addFn("endQuery", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue { GL2_SELF(); if (argc >= 1) { uint32_t t = 0; JS_ToUint32(ctx, &t, argv[0]); glEndQuery(t); } return JS_UNDEFINED; }, 1);
    addFn("getQueryParameter", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        GL2_SELF();
        if (argc < 2) return JS_NewUint32(ctx, 0);
        uint32_t p = GL_QUERY_RESULT_AVAILABLE; JS_ToUint32(ctx, &p, argv[1]);
        GLuint v = 0; glGetQueryObjectuiv(ExtractGlId(ctx, argv[0]), p, &v);
        if (p == GL_QUERY_RESULT_AVAILABLE) return JS_NewBool(ctx, v != 0);
        return JS_NewUint32(ctx, v);
    }, 2);
    addFn("fenceSync", [](JSContext* c, JSValueConst, int, JSValueConst*) -> JSValue { return JS_NewObject(c); }, 2);
    addFn("deleteSync", [](JSContext*, JSValueConst, int, JSValueConst*) -> JSValue { return JS_UNDEFINED; }, 1);
    addFn("clientWaitSync", [](JSContext* c, JSValueConst, int, JSValueConst*) -> JSValue { return JS_NewUint32(c, GL_ALREADY_SIGNALED); }, 3);
    addFn("waitSync", [](JSContext*, JSValueConst, int, JSValueConst*) -> JSValue { return JS_UNDEFINED; }, 3);
#endif // GE_THREEJS_HAS_NATIVE_GL

    // Store JS ctx object, attach dynamic drawingBufferWidth/Height + WebGL2 prototype + ~350 GL constants
    if (!JS_IsUndefined(self->m_JsCtxObj))
        JS_FreeValue(ctx, self->m_JsCtxObj);
    self->m_JsCtxObj = glObj;
    self->m_HasContextCreated = true;

    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "__luciaTempGlCtx", JS_DupValue(ctx, glObj));
    JS_FreeValue(ctx, global);

    const char* constantsScript = R"JS(
(function(g) {
    const gl = g.__luciaTempGlCtx;
    delete g.__luciaTempGlCtx;
    if (!gl) return;
    Object.setPrototypeOf(gl, g.WebGL2RenderingContext.prototype);
    Object.defineProperty(gl, 'drawingBufferWidth', { get: () => (gl.canvas && gl.canvas.width) || 1, configurable: true });
    Object.defineProperty(gl, 'drawingBufferHeight', { get: () => (gl.canvas && gl.canvas.height) || 1, configurable: true });
    const C = {
        DEPTH_BUFFER_BIT: 0x00000100, STENCIL_BUFFER_BIT: 0x00000400, COLOR_BUFFER_BIT: 0x00004000,
        POINTS: 0x0000, LINES: 0x0001, LINE_LOOP: 0x0002, LINE_STRIP: 0x0003, TRIANGLES: 0x0004, TRIANGLE_STRIP: 0x0005, TRIANGLE_FAN: 0x0006,
        ZERO: 0, ONE: 1, SRC_COLOR: 0x0300, ONE_MINUS_SRC_COLOR: 0x0301, SRC_ALPHA: 0x0302, ONE_MINUS_SRC_ALPHA: 0x0303,
        DST_ALPHA: 0x0304, ONE_MINUS_DST_ALPHA: 0x0305, DST_COLOR: 0x0306, ONE_MINUS_DST_COLOR: 0x0307, SRC_ALPHA_SATURATE: 0x0308,
        FUNC_ADD: 0x8006, BLEND_EQUATION: 0x8009, BLEND_EQUATION_RGB: 0x8009, BLEND_EQUATION_ALPHA: 0x883D,
        FUNC_SUBTRACT: 0x800A, FUNC_REVERSE_SUBTRACT: 0x800B, MIN: 0x8007, MAX: 0x8008,
        BLEND_DST_RGB: 0x80C8, BLEND_SRC_RGB: 0x80C9, BLEND_DST_ALPHA: 0x80CA, BLEND_SRC_ALPHA: 0x80CB,
        CONSTANT_COLOR: 0x8001, ONE_MINUS_CONSTANT_COLOR: 0x8002, CONSTANT_ALPHA: 0x8003, ONE_MINUS_CONSTANT_ALPHA: 0x8004, BLEND_COLOR: 0x8005,
        ARRAY_BUFFER: 0x8892, ELEMENT_ARRAY_BUFFER: 0x8893, COPY_READ_BUFFER: 0x8F36, COPY_WRITE_BUFFER: 0x8F37, UNIFORM_BUFFER: 0x8A11, TRANSFORM_FEEDBACK_BUFFER: 0x8C8E, PIXEL_PACK_BUFFER: 0x88EB, PIXEL_UNPACK_BUFFER: 0x88EC,
        STREAM_DRAW: 0x88E0, STATIC_DRAW: 0x88E4, DYNAMIC_DRAW: 0x88E8, STREAM_READ: 0x88E1, STREAM_COPY: 0x88E2, STATIC_READ: 0x88E5, STATIC_COPY: 0x88E6, DYNAMIC_READ: 0x88E9, DYNAMIC_COPY: 0x88EA,
        FRONT: 0x0404, BACK: 0x0405, FRONT_AND_BACK: 0x0408,
        CULL_FACE: 0x0B44, BLEND: 0x0BE2, DITHER: 0x0BD0, STENCIL_TEST: 0x0B90, DEPTH_TEST: 0x0B71, SCISSOR_TEST: 0x0C11, POLYGON_OFFSET_FILL: 0x8037, SAMPLE_ALPHA_TO_COVERAGE: 0x809E, SAMPLE_COVERAGE: 0x80A0, RASTERIZER_DISCARD: 0x8C89,
        NO_ERROR: 0, INVALID_ENUM: 0x0500, INVALID_VALUE: 0x0501, INVALID_OPERATION: 0x0502, OUT_OF_MEMORY: 0x0505, INVALID_FRAMEBUFFER_OPERATION: 0x0506,
        CW: 0x0900, CCW: 0x0901,
        LINE_WIDTH: 0x0B21, CULL_FACE_MODE: 0x0B45, FRONT_FACE: 0x0B46, DEPTH_RANGE: 0x0B70, DEPTH_WRITEMASK: 0x0B72, DEPTH_CLEAR_VALUE: 0x0B73, DEPTH_FUNC: 0x0B74,
        VIEWPORT: 0x0BA2, SCISSOR_BOX: 0x0C10, COLOR_CLEAR_VALUE: 0x0C22, COLOR_WRITEMASK: 0x0C23,
        UNPACK_ALIGNMENT: 0x0CF5, PACK_ALIGNMENT: 0x0D05, UNPACK_ROW_LENGTH: 0x0CF2, UNPACK_SKIP_ROWS: 0x0CF3, UNPACK_SKIP_PIXELS: 0x0CF4, UNPACK_SKIP_IMAGES: 0x806D, UNPACK_IMAGE_HEIGHT: 0x806E,
        MAX_TEXTURE_SIZE: 0x0D33, MAX_VIEWPORT_DIMS: 0x0D3A, SUBPIXEL_BITS: 0x0D50,
        RED_BITS: 0x0D52, GREEN_BITS: 0x0D53, BLUE_BITS: 0x0D54, ALPHA_BITS: 0x0D55, DEPTH_BITS: 0x0D56, STENCIL_BITS: 0x0D57,
        DONT_CARE: 0x1100, FASTEST: 0x1101, NICEST: 0x1102,
        BYTE: 0x1400, UNSIGNED_BYTE: 0x1401, SHORT: 0x1402, UNSIGNED_SHORT: 0x1403, INT: 0x1404, UNSIGNED_INT: 0x1405, FLOAT: 0x1406, HALF_FLOAT: 0x140B,
        UNSIGNED_SHORT_4_4_4_4: 0x8033, UNSIGNED_SHORT_5_5_5_1: 0x8034, UNSIGNED_SHORT_5_6_5: 0x8363, UNSIGNED_INT_2_10_10_10_REV: 0x8368, UNSIGNED_INT_10F_11F_11F_REV: 0x8C3B, UNSIGNED_INT_5_9_9_9_REV: 0x8C3E, UNSIGNED_INT_24_8: 0x84FA, FLOAT_32_UNSIGNED_INT_24_8_REV: 0x8DAD,
        DEPTH_COMPONENT: 0x1902, ALPHA: 0x1906, RGB: 0x1907, RGBA: 0x1908, LUMINANCE: 0x1909, LUMINANCE_ALPHA: 0x190A, DEPTH_STENCIL: 0x84F9,
        RED: 0x1903, RED_INTEGER: 0x8D94, RG: 0x8227, RG_INTEGER: 0x8228, RGB_INTEGER: 0x8D98, RGBA_INTEGER: 0x8D99,
        R8: 0x8229, R8_SNORM: 0x8F94, R16F: 0x822D, R32F: 0x822E, R8UI: 0x8232, R8I: 0x8231, R16UI: 0x8234, R16I: 0x8233, R32UI: 0x8236, R32I: 0x8235,
        RG8: 0x822B, RG8_SNORM: 0x8F95, RG16F: 0x822F, RG32F: 0x8230, RG8UI: 0x8238, RG8I: 0x8237, RG16UI: 0x823A, RG16I: 0x8239, RG32UI: 0x823C, RG32I: 0x823B,
        RGB8: 0x8051, SRGB8: 0x8C41, RGB565: 0x8D62, RGB8_SNORM: 0x8F96, R11F_G11F_B10F: 0x8C3A, RGB9_E5: 0x8C3D, RGB16F: 0x881B, RGB32F: 0x8815, RGB8UI: 0x8D7D, RGB8I: 0x8D8F, RGB16UI: 0x8D77, RGB16I: 0x8D89, RGB32UI: 0x8D71, RGB32I: 0x8D83,
        RGBA8: 0x8058, SRGB8_ALPHA8: 0x8C43, RGBA8_SNORM: 0x8F97, RGB5_A1: 0x8057, RGBA4: 0x8056, RGB10_A2: 0x8059, RGBA16F: 0x881A, RGBA32F: 0x8814, RGBA8UI: 0x8D7C, RGBA8I: 0x8D8E, RGBA16UI: 0x8D76, RGBA16I: 0x8D88, RGBA32UI: 0x8D70, RGBA32I: 0x8D82,
        DEPTH_COMPONENT16: 0x81A5, DEPTH_COMPONENT24: 0x81A6, DEPTH_COMPONENT32F: 0x8CAC, DEPTH24_STENCIL8: 0x88F0, DEPTH32F_STENCIL8: 0x8CAD,
        NEVER: 0x0200, LESS: 0x0201, EQUAL: 0x0202, LEQUAL: 0x0203, GREATER: 0x0204, NOTEQUAL: 0x0205, GEQUAL: 0x0206, ALWAYS: 0x0207,
        KEEP: 0x1E00, REPLACE: 0x1E01, INCR: 0x1E02, DECR: 0x1E03, INVERT: 0x150A, INCR_WRAP: 0x8507, DECR_WRAP: 0x8508,
        VENDOR: 0x1F00, RENDERER: 0x1F01, VERSION: 0x1F02, SHADING_LANGUAGE_VERSION: 0x8B8C,
        NEAREST: 0x2600, LINEAR: 0x2601, NEAREST_MIPMAP_NEAREST: 0x2700, LINEAR_MIPMAP_NEAREST: 0x2701, NEAREST_MIPMAP_LINEAR: 0x2702, LINEAR_MIPMAP_LINEAR: 0x2703,
        TEXTURE_MAG_FILTER: 0x2800, TEXTURE_MIN_FILTER: 0x2801, TEXTURE_WRAP_S: 0x2802, TEXTURE_WRAP_T: 0x2803, TEXTURE_WRAP_R: 0x8072, TEXTURE_COMPARE_MODE: 0x884C, TEXTURE_COMPARE_FUNC: 0x884D, COMPARE_REF_TO_TEXTURE: 0x884E, TEXTURE_BASE_LEVEL: 0x813C, TEXTURE_MAX_LEVEL: 0x813D, TEXTURE_MIN_LOD: 0x813A, TEXTURE_MAX_LOD: 0x813B,
        TEXTURE_2D: 0x0DE1, TEXTURE_3D: 0x806F, TEXTURE_2D_ARRAY: 0x8C1A, TEXTURE_CUBE_MAP: 0x8513, TEXTURE_BINDING_2D: 0x8069, TEXTURE_BINDING_3D: 0x806A, TEXTURE_BINDING_2D_ARRAY: 0x8C1D, TEXTURE_BINDING_CUBE_MAP: 0x8514,
        TEXTURE_CUBE_MAP_POSITIVE_X: 0x8515, TEXTURE_CUBE_MAP_NEGATIVE_X: 0x8516, TEXTURE_CUBE_MAP_POSITIVE_Y: 0x8517, TEXTURE_CUBE_MAP_NEGATIVE_Y: 0x8518, TEXTURE_CUBE_MAP_POSITIVE_Z: 0x8519, TEXTURE_CUBE_MAP_NEGATIVE_Z: 0x851A,
        MAX_CUBE_MAP_TEXTURE_SIZE: 0x851C, MAX_3D_TEXTURE_SIZE: 0x8073, MAX_ARRAY_TEXTURE_LAYERS: 0x88FF, ACTIVE_TEXTURE: 0x84E0,
        REPEAT: 0x2901, CLAMP_TO_EDGE: 0x812F, MIRRORED_REPEAT: 0x8370,
        FRAGMENT_SHADER: 0x8B30, VERTEX_SHADER: 0x8B31, COMPILE_STATUS: 0x8B81, LINK_STATUS: 0x8B82, VALIDATE_STATUS: 0x8B83, DELETE_STATUS: 0x8B80, ACTIVE_UNIFORMS: 0x8B86, ACTIVE_ATTRIBUTES: 0x8B89, ACTIVE_UNIFORM_BLOCKS: 0x8A36,
        MAX_VERTEX_ATTRIBS: 0x8869, MAX_VERTEX_UNIFORM_VECTORS: 0x8DFB, MAX_VARYING_VECTORS: 0x8DFC, MAX_COMBINED_TEXTURE_IMAGE_UNITS: 0x8B4D, MAX_VERTEX_TEXTURE_IMAGE_UNITS: 0x8B4C, MAX_TEXTURE_IMAGE_UNITS: 0x8872, MAX_FRAGMENT_UNIFORM_VECTORS: 0x8DFD,
        MAX_VERTEX_UNIFORM_COMPONENTS: 0x8B4A, MAX_FRAGMENT_UNIFORM_COMPONENTS: 0x8B49, MAX_VERTEX_UNIFORM_BLOCKS: 0x8A2B, MAX_FRAGMENT_UNIFORM_BLOCKS: 0x8A2D, MAX_COMBINED_UNIFORM_BLOCKS: 0x8A2E, MAX_UNIFORM_BUFFER_BINDINGS: 0x8A2F, MAX_UNIFORM_BLOCK_SIZE: 0x8A30, UNIFORM_BUFFER_OFFSET_ALIGNMENT: 0x8A34,
        CURRENT_PROGRAM: 0x8B8D, ARRAY_BUFFER_BINDING: 0x8894, ELEMENT_ARRAY_BUFFER_BINDING: 0x8895, UNIFORM_BUFFER_BINDING: 0x8A28, VERTEX_ARRAY_BINDING: 0x85B5,
        LOW_FLOAT: 0x8DF0, MEDIUM_FLOAT: 0x8DF1, HIGH_FLOAT: 0x8DF2, LOW_INT: 0x8DF3, MEDIUM_INT: 0x8DF4, HIGH_INT: 0x8DF5,
        FLOAT_VEC2: 0x8B50, FLOAT_VEC3: 0x8B51, FLOAT_VEC4: 0x8B52, INT_VEC2: 0x8B53, INT_VEC3: 0x8B54, INT_VEC4: 0x8B55, BOOL: 0x8B56, BOOL_VEC2: 0x8B57, BOOL_VEC3: 0x8B58, BOOL_VEC4: 0x8B59, FLOAT_MAT2: 0x8B5A, FLOAT_MAT3: 0x8B5B, FLOAT_MAT4: 0x8B5C, SAMPLER_2D: 0x8B5E, SAMPLER_CUBE: 0x8B60, SAMPLER_3D: 0x8B5F, SAMPLER_2D_ARRAY: 0x8DC1, SAMPLER_2D_SHADOW: 0x8B62, SAMPLER_CUBE_SHADOW: 0x8DC5, UNSIGNED_INT_SAMPLER_2D: 0x8DD2, INT_SAMPLER_2D: 0x8DCA,
        UNIFORM_BLOCK_DATA_SIZE: 0x8A40, UNIFORM_BLOCK_ACTIVE_UNIFORMS: 0x8A42, UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES: 0x8A43, UNIFORM_TYPE: 0x8A37, UNIFORM_SIZE: 0x8A38, UNIFORM_OFFSET: 0x8A3B, UNIFORM_ARRAY_STRIDE: 0x8A3C, UNIFORM_MATRIX_STRIDE: 0x8A3D, UNIFORM_IS_ROW_MAJOR: 0x8A3E, INVALID_INDEX: 0xFFFFFFFF,
        FRAMEBUFFER: 0x8D40, READ_FRAMEBUFFER: 0x8CA8, DRAW_FRAMEBUFFER: 0x8CA9, RENDERBUFFER: 0x8D41, RGBA4_RBO: 0x8056,
        COLOR_ATTACHMENT0: 0x8CE0, COLOR_ATTACHMENT1: 0x8CE1, COLOR_ATTACHMENT2: 0x8CE2, COLOR_ATTACHMENT3: 0x8CE3, COLOR_ATTACHMENT4: 0x8CE4, COLOR_ATTACHMENT5: 0x8CE5, COLOR_ATTACHMENT6: 0x8CE6, COLOR_ATTACHMENT7: 0x8CE7,
        DEPTH_ATTACHMENT: 0x8D00, STENCIL_ATTACHMENT: 0x8D20, DEPTH_STENCIL_ATTACHMENT: 0x821A,
        NONE: 0, FRAMEBUFFER_COMPLETE: 0x8CD5, FRAMEBUFFER_BINDING: 0x8CA6, DRAW_FRAMEBUFFER_BINDING: 0x8CA6, READ_FRAMEBUFFER_BINDING: 0x8CAA, RENDERBUFFER_BINDING: 0x8CA7,
        MAX_COLOR_ATTACHMENTS: 0x8CDF, MAX_DRAW_BUFFERS: 0x8824, MAX_SAMPLES: 0x8D57, SAMPLES: 0x80A9, SAMPLE_BUFFERS: 0x80A8,
        COLOR: 0x1800, DEPTH: 0x1801, STENCIL: 0x1802,
        UNPACK_FLIP_Y_WEBGL: 0x9240, UNPACK_PREMULTIPLY_ALPHA_WEBGL: 0x9241, CONTEXT_LOST_WEBGL: 0x9242, UNPACK_COLORSPACE_CONVERSION_WEBGL: 0x9243, BROWSER_DEFAULT_WEBGL: 0x9244,
        IMPLEMENTATION_COLOR_READ_TYPE: 0x8B9A, IMPLEMENTATION_COLOR_READ_FORMAT: 0x8B9B,
        CURRENT_QUERY: 0x8865, QUERY_RESULT: 0x8866, QUERY_RESULT_AVAILABLE: 0x8867, TIME_ELAPSED: 0x88BF,
        ALREADY_SIGNALED: 0x911A, CONDITION_SATISFIED: 0x911C, SYNC_GPU_COMMANDS_COMPLETE: 0x9117,
    };
    for (let i = 0; i < 32; ++i) C['TEXTURE' + i] = 0x84C0 + i;
    Object.assign(gl, C);
})(globalThis);
)JS";
    std::string scriptErr;
    if (!self->m_Runtime->EvaluateScript(constantsScript, "<webgl2-constants>", scriptErr))
        Logger::Log::Warning("[NativeWebGL2] Constant setup warning: {}", scriptErr);

    return JS_DupValue(ctx, glObj);
}

} // namespace GameEngine::ThreeJsRuntime
