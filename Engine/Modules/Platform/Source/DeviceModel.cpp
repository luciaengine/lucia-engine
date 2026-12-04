#include "Platform/DeviceScriptApi.h"

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include <fstream>
#include <string>
#endif

namespace GameEngine::Platform::Script
{

DeviceModel GetModel()
{
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    static const DeviceModel model = []() {
        std::string vendor;
        std::ifstream vendorFile("/sys/class/dmi/id/sys_vendor");
        if (!std::getline(vendorFile, vendor) || vendor != "Valve")
            return DeviceModel::Unknown;

        std::string product;
        std::ifstream productFile("/sys/class/dmi/id/product_name");
        if (!std::getline(productFile, product))
            return DeviceModel::Unknown;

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
