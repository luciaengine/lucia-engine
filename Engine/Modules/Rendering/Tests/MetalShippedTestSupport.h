#pragma once

// Helpers of the tests of the code a Mac export compiles offline: shipped stage libraries and shipped
// pipelines.

#include "Rendering/Core/Device.h"
#include "Rendering/ShaderCache/MetalLibraryBake.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace GameEngine::Rendering::Tests
{

// An empty folder for one test under the temporary folder.
inline std::filesystem::path MetalTestDirectory(const char* suite, const char* name)
{
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / suite / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

// Resets the files the device reads, so one test's archive or record never reaches another.
struct ScopedPrecompiledShaderFiles
{
    explicit ScopedPrecompiledShaderFiles(PrecompiledShaderFiles files) { SetPrecompiledShaderFiles(std::move(files)); }
    ~ScopedPrecompiledShaderFiles() { SetPrecompiledShaderFiles({}); }
};

// Compiles one job with the Metal Toolchain and @p flags, as an export does. False when the toolchain is
// not installed or the compile fails.
inline bool CompileWithToolchain(const MetalLibraryCompileJob& job, std::span<const std::string> flags)
{
    std::string flagList;
    for (const std::string& flag : flags)
        flagList += flag + " ";
    const std::filesystem::path air = std::filesystem::path(job.Library).replace_extension(".air");
    const std::string command = "xcrun -sdk macosx metal -c " + flagList + "\"" + job.Source.string() + "\" -o \"" +
                                air.string() + "\" 2>/dev/null && xcrun -sdk macosx metallib \"" + air.string() +
                                "\" -o \"" + job.Library.string() + "\" 2>/dev/null";
    return std::system(command.c_str()) == 0;
}

inline std::unique_ptr<IDevice> CreateMetalDevice()
{
    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Metal;
    desc.enableSwapchain = false;
    auto device = DeviceFactory::CreateDevice(desc);
    if (device && device->Initialize(desc) && device->GetAPI() == GraphicsAPI::Metal)
        return device;
    return nullptr;
}

} // namespace GameEngine::Rendering::Tests
