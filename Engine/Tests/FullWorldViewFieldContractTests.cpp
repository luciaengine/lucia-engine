// The ViewParams block holds no full-world field: it gives the view, its inverse, the eye and the previous
// view-projection relative to the render origin only. 300 km out a full-world fp32 value steps by 31.25 mm.
// Reads the repository source (GE_RENDERER_REPO_ROOT), because a shader-only edit does not restage a copy.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

namespace
{

// The removed fields of the view parameters.
const std::regex kFullWorldViewField(R"(\bge_(view|cameraPosWS|viewProj|prevViewProj|invView)\b)");

// The folders that hold shader source, and the C++ folders that write shader text.
constexpr const char* kShaderRoots[] = {"Engine", "Apps", "Packages", "Tests"};
constexpr const char* kShaderTextWriters[] = {"Engine/Modules/Rendering/Source/ShaderGraph",
                                              "Engine/Modules/Rendering/Source/Materials/Shader"};

std::filesystem::path RepositoryRoot()
{
#ifndef GE_RENDERER_REPO_ROOT
    return {};
#else
    return std::filesystem::path(GE_RENDERER_REPO_ROOT);
#endif
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

bool HasExtension(const std::filesystem::path& path, std::initializer_list<std::string_view> extensions)
{
    const std::string extension = path.extension().string();
    for (std::string_view candidate : extensions)
        if (extension == candidate)
            return true;
    return false;
}

bool IsShaderSource(const std::filesystem::path& path)
{
    return HasExtension(path, {".glsl", ".vert", ".frag", ".comp", ".mesh", ".task", ".slang"});
}

bool IsCppSource(const std::filesystem::path& path)
{
    return HasExtension(path, {".cpp", ".h"});
}

// Every file under the repository folder `root` that `accept` takes.
std::vector<std::filesystem::path> FilesUnder(const char* root, bool (*accept)(const std::filesystem::path&))
{
    std::vector<std::filesystem::path> files;
    const std::filesystem::path folder = RepositoryRoot() / root;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
        if (entry.is_regular_file() && accept(entry.path()))
            files.push_back(entry.path());
    return files;
}

} // namespace

TEST(FullWorldViewFieldContract, NoShaderSourceNamesARemovedViewField)
{
    size_t scanned = 0;
    for (const char* root : kShaderRoots)
    {
        for (const std::filesystem::path& file : FilesUnder(root, IsShaderSource))
        {
            ++scanned;
            EXPECT_FALSE(std::regex_search(ReadFile(file), kFullWorldViewField))
                << file.string() << " names a removed view field";
        }
    }
    EXPECT_GT(scanned, 100u) << "the shader roots were not found under " << RepositoryRoot().string();
}

TEST(FullWorldViewFieldContract, NoGeneratedShaderTextNamesARemovedViewField)
{
    size_t scanned = 0;
    for (const char* root : kShaderTextWriters)
    {
        for (const std::filesystem::path& file : FilesUnder(root, IsCppSource))
        {
            ++scanned;
            EXPECT_FALSE(std::regex_search(ReadFile(file), kFullWorldViewField))
                << file.string() << " names a removed view field";
        }
    }
    EXPECT_GT(scanned, 0u) << "the shader text writers were not found under " << RepositoryRoot().string();
}
