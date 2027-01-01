// The AOT project a ship-optimized build publishes compiles the project scripts
// and runtime package modules with the language settings of the live compile and
// the generated hot-reload csprojs, so code that compiles in the editor also
// compiles in the export. A runtime package module that ships a prebuilt
// assembly and no sources is linked in by reference instead.

#include "Engine/Build/NativeAotProject.h"
#include "Engine/Build/NativeAotPublish.h"
#include "IdeWorkspaceFiles.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace GameEngine;

TEST(NativeAotProject, GameplayScriptsCanSaveProgressAndReadTilesWithoutEditorReferences)
{
    NativeAotProjectDesc desc;
    desc.ReferenceDlls = NativeAotSdkReferences("SDK/managed");
    for (bool mobile : {false, true})
    {
        desc.Mobile = mobile;
        const std::string xml = GenerateNativeAotCsprojXml(desc);
        for (const char* api : {"Platform.ABI", "TileMap.ABI", "ECS.ABI", "Scripting.ABI", "Scripting.Bindings",
                               "Scripting.Runtime"})
            EXPECT_NE(xml.find(std::string("SDK/managed/GameEngine.") + api + ".dll</HintPath>"), std::string::npos);
        EXPECT_EQ(xml.find("GameEngine.Editor."), std::string::npos);
    }
}

TEST(NativeAotProject, CarriesTheLiveCompileLanguageSettings)
{
    NativeAotProjectDesc desc;
    desc.ScriptSources = "X:/game/Assets";
    const std::string xml = GenerateNativeAotCsprojXml(desc);
    EXPECT_NE(xml.find("<AllowUnsafeBlocks>true</AllowUnsafeBlocks>"), std::string::npos) << xml;
    EXPECT_NE(xml.find("<ImplicitUsings>enable</ImplicitUsings>"), std::string::npos) << xml;
    EXPECT_NE(xml.find("<Nullable>enable</Nullable>"), std::string::npos) << xml;
}

// A module with no sources has no glob to add: its declared assembly is
// referenced and rooted, so ILC keeps its types and module initializers.
TEST(NativeAotProject, PrebuiltModuleWithoutSourcesIsReferencedAndRooted)
{
    PackageCodeModule module;
    module.AssemblyName = "ClosedPack";
    module.Lang = PackageModuleRecord::ModuleLang::CSharp;
    module.Kind = PackageModuleRecord::ModuleKind::Runtime;
    module.PrebuiltDir = "X:/packages/closed-pack/Binaries";

    NativeAotProjectDesc desc;
    desc.ScriptSources = "X:/game/Assets";
    desc.PackageModules = {module};
    const std::string xml = GenerateNativeAotCsprojXml(desc);
    EXPECT_EQ(xml.find("<Compile Include=\"**"), std::string::npos) << xml;
    EXPECT_NE(xml.find("<Reference Include=\"ClosedPack\">\n"
                       "      <HintPath>X:/packages/closed-pack/Binaries/ClosedPack.dll</HintPath>"),
              std::string::npos)
        << xml;
    EXPECT_NE(xml.find("<TrimmerRootAssembly Include=\"ClosedPack\" />"), std::string::npos) << xml;
}

TEST(NativeAotProject, MobilePublishSelectsLibraryTypesAndSuppliesPlayerLinkInputs)
{
    NativeAotProjectDesc desc;
    desc.ScriptSources = "X:/game/Assets";
    const std::string desktop = GenerateNativeAotCsprojXml(desc);

    desc.Mobile = true;
    const std::string mobile = GenerateNativeAotCsprojXml(desc);
    EXPECT_EQ(desktop.find("<NativeLib"), std::string::npos);
    EXPECT_NE(mobile.find(R"xml(<NativeLib Condition="'$(RuntimeIdentifier)' == 'ios-arm64'">Static</NativeLib>)xml"),
              std::string::npos);
    EXPECT_NE(mobile.find(R"xml(<NativeLib Condition="'$(RuntimeIdentifier)' == 'android-arm64'">Shared</NativeLib>)xml"),
              std::string::npos);
    EXPECT_NE(mobile.find("<PublishAotUsingRuntimePack>true</PublishAotUsingRuntimePack>"), std::string::npos);
    EXPECT_NE(mobile.find("<DirectPInvoke Include=\"GameEngine.Native\" />"), std::string::npos);
    EXPECT_NE(mobile.find("Lines=\"@(NativeLibrary)\""), std::string::npos);
    EXPECT_NE(mobile.find("UnmanagedEntryPointsAssembly Include=\"GameEngine.Scripting.Runtime\""), std::string::npos);
}

// On Windows the publish starts dotnet itself with the captured MSVC environment's edits: no cmd reads the batch in
// the console's code page, so a value outside ASCII reaches ILC's link step as the batch holds it.
TEST(NativeAotProject, ThePublishGetsTheCompilerEnvironmentOfTheBatchAsItsLaunchEnvironment)
{
    namespace fs = std::filesystem;
    const fs::path batch = fs::temp_directory_path() / "ge_native_aot_publish_env.bat";
    std::ofstream(batch, std::ios::binary) << "@echo off\nset \"GE_TEST_AOT_LIB=C:\\Users\\J\xC3\xBCrgen\\lib\"\n";
    std::vector<Platform::EnvironmentEdit> edits = NativeScripting::ReadEnvBatchEdits(batch);
    fs::remove(batch);
    ASSERT_EQ(edits.size(), 1u);

    const ProcessLaunch publish = NativeAotPublishLaunch("dotnet", "X:/game/AOT/G.csproj", "X:/game/AOT/publish",
                                                         std::move(edits));
    EXPECT_EQ(publish.Executable, "dotnet");
    ASSERT_EQ(publish.Environment.size(), 1u);
    EXPECT_EQ(publish.Environment[0].Name, "GE_TEST_AOT_LIB");
    EXPECT_EQ(publish.Environment[0].Value, std::optional<std::string>("C:\\Users\\J\xC3\xBCrgen\\lib"));
    ASSERT_FALSE(publish.Arguments.empty());
    EXPECT_EQ(publish.Arguments.front(), "publish");
    EXPECT_EQ(publish.Arguments.back(), "/p:IlcUseEnvironmentalTools=true");
}

// A captured environment that this process already has gives no edit, and ILC still links with its tools; without a
// capture (macOS, Linux) the publish keeps this process's environment and ILC finds its linker itself.
TEST(NativeAotProject, OnlyACapturedCompilerEnvironmentMakesIlcLinkWithTheEnvironmentsTools)
{
    const ProcessLaunch captured = NativeAotPublishLaunch("dotnet", "G.csproj", "publish", std::vector<Platform::EnvironmentEdit>{});
    EXPECT_TRUE(captured.Environment.empty());
    EXPECT_EQ(std::count(captured.Arguments.begin(), captured.Arguments.end(), "/p:IlcUseEnvironmentalTools=true"), 1);

    const ProcessLaunch none = NativeAotPublishLaunch("dotnet", "G.csproj", "publish", std::nullopt);
    EXPECT_TRUE(none.Environment.empty());
    EXPECT_EQ(std::count(none.Arguments.begin(), none.Arguments.end(), "/p:IlcUseEnvironmentalTools=true"), 0);
    EXPECT_EQ(none.Arguments, (std::vector<std::string>{"publish", "G.csproj", "-r", std::string(kNativeAotRuntimeIdentifier),
                                                        "-c", "Release", "/p:NativeLib=Shared",
                                                        "/p:UseNativeLibPrefix=false", "-o", "publish"}));
}
