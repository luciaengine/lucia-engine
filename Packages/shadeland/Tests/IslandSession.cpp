#include "IslandSession.h"
#include "IslandFish.h"

#include "Island.inl"

namespace GameEngine::Shadeland
{
namespace
{
template <class T>
std::span<T> Buffer(JSContext* context, JSValueConst value)
{
    size_t size = 0;
    auto* data = JS_GetArrayBuffer(context, &size, value);
    return {reinterpret_cast<T*>(data), data ? size / sizeof(T) : 0};
}

JSValue Swim(JSContext* context, JSValueConst, int count, JSValueConst* args)
{
    if (count != 14)
        return JS_ThrowTypeError(context, "Expected school, time, offset and instance buffers");
    double values[7]{};
    for (int i = 0; i < 7; ++i)
        if (JS_ToFloat64(context, &values[i], args[i]) < 0 || !std::isfinite(values[i]))
            return JS_ThrowTypeError(context, "Invalid school parameters");
    uint32_t first = 0;
    if (JS_ToUint32(context, &first, args[7]) < 0)
        return JS_EXCEPTION;
    School school{Buffer<float>(context, args[8]), Buffer<float>(context, args[9]), Buffer<double>(context, args[10]),
                  values[1], values[2], values[3], values[4], values[5], values[6] != 0};
    const auto places = Buffer<float>(context, args[11]);
    const auto motion = Buffer<float>(context, args[12]);
    const auto faces = Buffer<float>(context, args[13]);
    const size_t end = first + school.Habits.size() / School::Fields;
    if (school.Path.size() != School::Samples * 2 || school.Bend.size() != School::Samples ||
        school.Habits.empty() || school.Habits.size() % School::Fields || school.Length < 0.0001 ||
        end > places.size() / 4 || end > motion.size() / 4 || end > faces.size() / 2)
        return JS_ThrowTypeError(context, "Invalid fish buffer");
    school.Swim(values[0], places.subspan(4 * first), motion.subspan(4 * first), faces.subspan(2 * first));
    return JS_UNDEFINED;
}

JSValue Separate(JSContext* context, JSValueConst, int count, JSValueConst* args)
{
    uint32_t fish = 0;
    if (count != 2 || JS_ToUint32(context, &fish, args[0]) < 0)
        return JS_ThrowTypeError(context, "Expected fish count and positions");
    const auto places = Buffer<float>(context, args[1]);
    if (fish > places.size() / 4)
        return JS_ThrowTypeError(context, "Invalid fish count");
    School::Separate(places.first(fish * 4));
    return JS_UNDEFINED;
}
}

bool IslandSession::Initialize(std::string& error)
{
    if (!m_Runtime.Initialize({}, error) || !m_Graphics.Install(m_Runtime, error))
        return false;
    auto* context = m_Runtime.Context();
    auto global = JS_GetGlobalObject(context);
    JS_SetPropertyStr(context, global, "swimSchool", JS_NewCFunction(context, Swim, "swimSchool", 14));
    JS_SetPropertyStr(context, global, "separateFish", JS_NewCFunction(context, Separate, "separateFish", 2));
    JS_FreeValue(context, global);
    return Run({reinterpret_cast<const char*>(kIslandScript), sizeof(kIslandScript) - 1}, error);
}

bool IslandSession::Run(std::string_view script, std::string& error)
{
    return m_Runtime.EvaluateScript(script, "shadeland.js", error);
}

std::string IslandSession::LastEdit() const
{
    auto* context = m_Runtime.Context();
    auto global = JS_GetGlobalObject(context);
    auto value = JS_GetPropertyStr(context, global, "edit");
    const char* text = JS_ToCString(context, value);
    std::string result = text ? text : "";
    if (text)
        JS_FreeCString(context, text);
    JS_FreeValue(context, value);
    JS_FreeValue(context, global);
    return result;
}

bool IslandSession::ReadFrame(std::vector<uint8_t>& color, std::vector<uint8_t>& depth,
                              uint32_t& width, uint32_t& height)
{
    auto* context = m_Runtime.Context();
    auto global = JS_GetGlobalObject(context);
    const auto dimension = [&](const char* name, uint32_t& result) {
        auto value = JS_GetPropertyStr(context, global, name);
        const bool ok = JS_ToUint32(context, &result, value) == 0 && result > 0;
        JS_FreeValue(context, value);
        return ok;
    };
    if (!dimension("frameWidth", width) || !dimension("frameHeight", height))
    {
        JS_FreeValue(context, global);
        return false;
    }
    auto view = JS_GetPropertyStr(context, global, "frameBytes");
    auto buffer = JS_GetPropertyStr(context, view, "buffer");
    size_t bytes = 0;
    const auto* data = JS_GetArrayBuffer(context, &bytes, buffer);
    const bool valid = data && bytes == size_t(width) * height * 8;
    if (valid)
    {
        color.assign(data, data + bytes / 2);
        depth.assign(data + bytes / 2, data + bytes);
    }
    JS_FreeValue(context, buffer);
    JS_FreeValue(context, view);
    JS_FreeValue(context, global);
    return valid;
}

std::span<const uint8_t> IslandSession::VertexShader() { return kVertex; }
std::span<const uint8_t> IslandSession::FragmentShader() { return kFragment; }
}
