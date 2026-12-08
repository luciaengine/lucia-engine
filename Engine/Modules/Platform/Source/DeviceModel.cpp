#include "Platform/DeviceScriptApi.h"

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include <fstream>
#include <string>
#endif

namespace GameEngine::Platform::Script
{

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
namespace
{
std::string ReadDmiValue(const char* path)
{
    std::ifstream file(path);
    std::string value;
    if (!std::getline(file, value))
        return {};
    return value;
}
}
#endif

DeviceModel GetModel()
{
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    static const DeviceModel model = []() {
        if (ReadDmiValue("/sys/class/dmi/id/sys_vendor") != "Valve")
            return DeviceModel::Unknown;

        const auto product = ReadDmiValue("/sys/class/dmi/id/product_name");

        if (product == "Jupiter" || product == "Galileo")
            return DeviceModel::SteamDeck;
        if (product == "Fremont")
            return DeviceModel::SteamMachine;
        return DeviceModel::Unknown;
    }();
    return model;
#else
    return DeviceModel::Unknown;
#endif
}

} // namespace GameEngine::Platform::Script
