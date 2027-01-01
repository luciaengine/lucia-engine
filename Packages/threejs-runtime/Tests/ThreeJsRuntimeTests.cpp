#include "Core/BrowserShims.h"
#include "Core/GlslTranspiler.h"
#include "Core/NativeAbiBridge.h"
#include "Core/NativeGlLoader.h"
#include "Core/NativePathTracer.h"
#include "Core/NativeWebGpuBridge.h"
#include "Core/QuickJsRuntime.h"
#include "Core/ThreeJsInputForwarder.h"
#include "Core/ThreeJsRuntimeSystem.h"
#include "Core/ThreeJsSceneComponent.h"
#include "Core/ThreeJsSceneSchema.h"
#include "Core/ThreeJsSession.h"
#include "Core/WebAudioEngine.h"
#ifdef GE_THREEJS_HAS_EDITOR_SDK
#include "Core/Engine.h"
#include "Editor/DragDropPayloads.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/AssetOpenerRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Editor/ThreeJsDemoModal.h"
#include "Editor/ThreeJsEditorPlugin.h"
#include "InspectorRegistry.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/Interaction/DropTarget.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#endif

#include "Assets/AssetManager.h"
#include "Assets/Packages/PackageCodeDiscovery.h"
#include "Assets/ParserRegistry.h"
#include "Assets/Parsers/SceneAssetParser.h"
#include "Assets/Parsers/WebScriptAssetParser.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/TemplateGroundPlaceholder.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Build/AssetCollector.h"
#include "Engine/PageResources/PageReflection.h"
#include "Engine/PageResources/PageResourceContext.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WorldDrawBuilder.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGWindowFrame.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Scene/SceneIO.h"
#include "SharedHeadlessDevice.h"

#include <nlohmann/json.hpp>

#include <stb_image_write.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{

using namespace GameEngine;
using namespace GameEngine::ThreeJsRuntime;
using GameEngine::PageResources::PageComponent;
using GameEngine::PageResources::PageResourceContext;

uint64_t FindComponentTypeId(std::string_view name)
{
    for (const PageComponent& comp : PageResources::ListPageComponents())
    {
        if (comp.Name == name)
            return comp.TypeId;
    }
    return 0;
}

std::unordered_map<uint64_t, Components::Transform> SnapshotMeshTransforms(ECS::World& world)
{
    std::unordered_map<uint64_t, Components::Transform> out;
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::Transform>>().Each(
        [&](ECS::EntityHandle entity, const Components::MeshRenderer&, const Components::Transform& transform) {
            const uint64_t key =
                (static_cast<uint64_t>(entity.Version) << 32) | static_cast<uint64_t>(entity.Index);
            out.emplace(key, transform);
        });
    return out;
}

TEST(ThreeJsRuntimeTests, BrowserShimsAndQuickJsCore)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path threeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_runtime_test_esm";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path helperJs = tempDir / "helper.mjs";
    const std::filesystem::path entryJs = tempDir / "entry.mjs";
    {
        FILE* f = std::fopen(helperJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kHelper =
            "function sum(a, b) { return a + b }\n"
            "export function addNumbers(a, b) { return sum(a, b); }\n";
        std::fwrite(kHelper, 1, std::strlen(kHelper), f);
        std::fclose(f);
    }
    {
        FILE* f = std::fopen(entryJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kEntry =
            "import { addNumbers } from './helper.mjs';\n"
            "globalThis.__relativeImportOk = addNumbers(2, 3) === 5;\n";
        std::fwrite(kEntry, 1, std::strlen(kEntry), f);
        std::fclose(f);
    }

    QuickJsRuntime runtime;
    ModuleLoaderConfig loaderConfig;
    loaderConfig.ThreeRoot = threeRoot;
    loaderConfig.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    loaderConfig.ProjectRoot = tempDir;

    std::string error;
    ASSERT_TRUE(runtime.Initialize(loaderConfig, error)) << error;

    BrowserShims shims;
    VirtualViewportConfig viewport{1024, 576, 2.0};
    ASSERT_TRUE(shims.Install(runtime, viewport, tempDir, error)) << error;

    constexpr const char* kCoreShimScript = R"JS(
        const enc = new TextEncoder();
        const dec = new TextDecoder();
        const roundTrip = dec.decode(enc.encode("LuciaThreeJS"));

        let microtaskRan = false;
        queueMicrotask(() => { microtaskRan = true; });

        let cancelledRan = false;
        const cancelId = requestAnimationFrame(() => { cancelledRan = true; });
        cancelAnimationFrame(cancelId);

        let rafTimestamp = -1;
        requestAnimationFrame((ts) => { rafTimestamp = ts; });

        const u = new URL("textures/albedo.png", "https://example.invalid/assets/scene.json");
        const blob = new Blob([new Uint8Array([1, 2, 3, 4])], { type: "application/octet-stream" });
        const blobUrl = URL.createObjectURL(blob);
        URL.revokeObjectURL(blobUrl);

        const canvas = document.createElement("canvas");
        const t0 = performance.now();
        console.log("shim-check", roundTrip);

        globalThis.__shimCheck = {
            roundTrip,
            resolvedHref: u.href,
            blobUrlOk: typeof blobUrl === "string" && blobUrl.startsWith("blob:"),
            canvasOk: canvas.clientWidth === 1024 && canvas.clientHeight === 576 && canvas.getRootNode() === document,
            perfOk: typeof t0 === "number" && t0 >= 0,
            get microtaskRan() { return microtaskRan; },
            get cancelledRan() { return cancelledRan; },
            get rafTimestamp() { return rafTimestamp; },
        };
    )JS";

    ASSERT_TRUE(runtime.EvaluateScript(kCoreShimScript, "<shim-test>", error)) << error;
    ASSERT_TRUE(shims.StepFrame(runtime, error)) << error;

    ASSERT_TRUE(runtime.EvaluateModuleFile(entryJs, error)) << error;

    if (std::filesystem::is_regular_file(threeRoot / "build/three.module.js", ec))
    {
        const std::filesystem::path threeEntryJs = tempDir / "three_entry.mjs";
        {
            FILE* f = std::fopen(threeEntryJs.string().c_str(), "wb");
            ASSERT_NE(f, nullptr);
            constexpr const char* kThreeEntry =
                "import * as THREE from 'three';\n"
                "globalThis.__threeImportOk = typeof THREE.WebGLRenderer === 'function';\n";
            std::fwrite(kThreeEntry, 1, std::strlen(kThreeEntry), f);
            std::fclose(f);
        }
        ASSERT_TRUE(runtime.EvaluateModuleFile(threeEntryJs, error)) << error;
    }

    constexpr const char* kVerifyExpr = R"JS(
        JSON.stringify({
            roundTrip: globalThis.__shimCheck.roundTrip,
            resolvedHref: globalThis.__shimCheck.resolvedHref,
            blobUrlOk: globalThis.__shimCheck.blobUrlOk,
            canvasOk: globalThis.__shimCheck.canvasOk,
            perfOk: globalThis.__shimCheck.perfOk,
            microtaskRan: globalThis.__shimCheck.microtaskRan,
            cancelledRan: globalThis.__shimCheck.cancelledRan,
            rafPositive: globalThis.__shimCheck.rafTimestamp > 0,
            relativeImportOk: globalThis.__relativeImportOk === true,
            threeImportOk: globalThis.__threeImportOk === undefined ? null : globalThis.__threeImportOk,
        });
    )JS";
    JSValue resultVal =
        JS_Eval(runtime.Context(), kVerifyExpr, std::strlen(kVerifyExpr), "<verify>", JS_EVAL_TYPE_GLOBAL);
    ASSERT_FALSE(JS_IsException(resultVal)) << runtime.ConsumeException();
    const char* jsonStr = JS_ToCString(runtime.Context(), resultVal);
    ASSERT_NE(jsonStr, nullptr);
    const nlohmann::json parsed = nlohmann::json::parse(jsonStr);
    JS_FreeCString(runtime.Context(), jsonStr);
    JS_FreeValue(runtime.Context(), resultVal);

    EXPECT_EQ(parsed.value("roundTrip", ""), "LuciaThreeJS");
    EXPECT_EQ(parsed.value("resolvedHref", ""), "https://example.invalid/assets/textures/albedo.png");
    EXPECT_TRUE(parsed.value("blobUrlOk", false));
    EXPECT_TRUE(parsed.value("canvasOk", false));
    EXPECT_TRUE(parsed.value("perfOk", false));
    EXPECT_TRUE(parsed.value("microtaskRan", false));
    EXPECT_FALSE(parsed.value("cancelledRan", true));
    EXPECT_TRUE(parsed.value("rafPositive", false));
    EXPECT_TRUE(parsed.value("relativeImportOk", false));
    if (!parsed["threeImportOk"].is_null())
        EXPECT_TRUE(parsed["threeImportOk"].get<bool>());
    EXPECT_FALSE(shims.RecordedLogs().empty());

    shims.Shutdown();
    runtime.Shutdown();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, PageResourceContextLifecycleAndCleanup)
{
    ECS::World world;
    PageResourceContext ctx(0);
    ctx.Attach(&world, nullptr, nullptr);

    const uint64_t entityId = ctx.CreateEntity();
    ASSERT_NE(entityId, 0ull);
    EXPECT_EQ(ctx.OwnedEntityCount(), 1u);
    EXPECT_EQ(world.GetEntityCount(), 1u);

    const double pos[3] = {1.5, 2.5, -3.5};
    const float basis[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_TRUE(ctx.SetTransforms(&entityId, 1, pos, basis));

    const uint64_t lightTypeId = FindComponentTypeId("Light");
    ASSERT_NE(lightTypeId, 0ull);
    ASSERT_TRUE(ctx.AddComponent(entityId, lightTypeId));
    EXPECT_EQ(ctx.HasComponent(entityId, lightTypeId), 1);

    // Light field 2 is Intensity (Float, 4 bytes) — verify SetField/GetField round-trip.
    const float writeIntensity = 4.25f;
    ASSERT_TRUE(ctx.SetField(entityId, lightTypeId, 2u, reinterpret_cast<const uint8_t*>(&writeIntensity),
                             sizeof(writeIntensity)));
    float readIntensity = 0.0f;
    ASSERT_TRUE(ctx.GetField(entityId, lightTypeId, 2u, reinterpret_cast<uint8_t*>(&readIntensity),
                             sizeof(readIntensity)));
    EXPECT_FLOAT_EQ(readIntensity, writeIntensity);

    ctx.Shutdown();
    EXPECT_EQ(ctx.OwnedEntityCount(), 0u);
    EXPECT_EQ(world.GetEntityCount(), 0u);
}

TEST(ThreeJsRuntimeTests, NativeAbiBridgeHeapAndEntityRoundTrip)
{
    QuickJsRuntime runtime;
    ModuleLoaderConfig loaderConfig;
    std::string error;
    ASSERT_TRUE(runtime.Initialize(loaderConfig, error)) << error;

    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {800, 600, 1.0}, std::filesystem::temp_directory_path(), error)) << error;

    ECS::World world;
    PageResourceContext pageContext(0);
    pageContext.Attach(&world, nullptr, nullptr);

    NativeAbiBridge bridge;
    ASSERT_TRUE(bridge.Install(runtime, shims, pageContext, std::filesystem::temp_directory_path(), error)) << error;

    constexpr const char* kAbiRoundTripScript = R"JS(
        (async () => {
            const abi = await globalThis.__luciaNativeHost.loadCore();
            const labelBytes = new TextEncoder().encode("#abi-canvas");
            const labelPtr = abi._malloc(labelBytes.length + 1);
            abi.HEAPU8.set(labelBytes, labelPtr);
            abi.HEAPU8[labelPtr + labelBytes.length] = 0;

            const createRc = await abi.ge_create(labelPtr, 0);
            abi._free(labelPtr);

            const reflPtr = abi.ge_reflection_json();
            let reflEnd = reflPtr;
            while (abi.HEAPU8[reflEnd] !== 0) ++reflEnd;
            const reflJson = JSON.parse(new TextDecoder().decode(abi.HEAPU8.slice(reflPtr, reflEnd)));
            const lightComp = reflJson.components.find((c) => c.name === "Light");
            const intensityFieldId = lightComp.fields.findIndex((f) => f.name === "Intensity");
            const lightTypeId = BigInt(lightComp.typeId);

            const entity = abi.ge_entity_create();

            const entPtr = abi._malloc(8);
            const posPtr = abi._malloc(24);
            const basisPtr = abi._malloc(36);
            const dv = new DataView(abi.HEAPU8.buffer, abi.HEAPU8.byteOffset);
            dv.setBigUint64(entPtr, entity, true);
            dv.setFloat64(posPtr + 0, 3.0, true);
            dv.setFloat64(posPtr + 8, 4.0, true);
            dv.setFloat64(posPtr + 16, -5.0, true);
            dv.setFloat32(basisPtr + 0, 1.0, true);
            dv.setFloat32(basisPtr + 16, 1.0, true);
            dv.setFloat32(basisPtr + 32, 1.0, true);
            const trRc = abi.ge_transforms_set(entPtr, 1, posPtr, basisPtr);
            abi._free(entPtr);
            abi._free(posPtr);
            abi._free(basisPtr);

            const addRc = abi.ge_component_add(entity, lightTypeId);
            const valPtr = abi._malloc(4);
            dv.setFloat32(valPtr, 7.5, true);
            const setRc = abi.ge_field_set(entity, lightTypeId, intensityFieldId, valPtr, 4);
            dv.setFloat32(valPtr, 0.0, true);
            const getRc = abi.ge_field_get(entity, lightTypeId, intensityFieldId, valPtr, 4);
            const readBack = dv.getFloat32(valPtr, true);
            abi._free(valPtr);

            globalThis.__abiRoundTrip = {
                createRc,
                trRc,
                addRc,
                setRc,
                getRc,
                readBack,
                hasComp: abi.ge_component_has(entity, lightTypeId),
            };
        })();
    )JS";

    ASSERT_TRUE(runtime.EvaluateScript(kAbiRoundTripScript, "<abi-roundtrip>", error)) << error;
    ASSERT_TRUE(runtime.DrainMicrotasks(error)) << error;

    constexpr const char* kReadResultExpr = "JSON.stringify(globalThis.__abiRoundTrip);";
    JSValue resVal = JS_Eval(runtime.Context(), kReadResultExpr, std::strlen(kReadResultExpr), "<abi-verify>",
                             JS_EVAL_TYPE_GLOBAL);
    ASSERT_FALSE(JS_IsException(resVal)) << runtime.ConsumeException();
    const char* jsonStr = JS_ToCString(runtime.Context(), resVal);
    ASSERT_NE(jsonStr, nullptr);
    const nlohmann::json res = nlohmann::json::parse(jsonStr);
    JS_FreeCString(runtime.Context(), jsonStr);
    JS_FreeValue(runtime.Context(), resVal);

    EXPECT_EQ(res.value("createRc", -1), 0);
    EXPECT_EQ(res.value("trRc", -1), 0);
    EXPECT_EQ(res.value("addRc", -1), 0);
    EXPECT_EQ(res.value("setRc", -1), 0);
    EXPECT_EQ(res.value("getRc", -1), 0);
    EXPECT_EQ(res.value("hasComp", -1), 1);
    EXPECT_FLOAT_EQ(res.value("readBack", 0.0f), 7.5f);

    EXPECT_EQ(pageContext.OwnedEntityCount(), 1u);
    EXPECT_EQ(world.GetEntityCount(), 1u);

    size_t lightCount = 0;
    world.Query<ECS::Read<Components::Light>, ECS::Read<Components::Transform>>().Each(
        [&](ECS::EntityHandle, const Components::Light& light, const Components::Transform& tr) {
            ++lightCount;
            EXPECT_FLOAT_EQ(light.Intensity, 7.5f);
            EXPECT_DOUBLE_EQ(tr.Position.X, 3.0);
            EXPECT_DOUBLE_EQ(tr.Position.Y, 4.0);
            EXPECT_DOUBLE_EQ(tr.Position.Z, -5.0);
        });
    EXPECT_EQ(lightCount, 1u);

    bridge.Shutdown();
    shims.Shutdown();
    runtime.Shutdown();
    pageContext.Shutdown();
    EXPECT_EQ(pageContext.OwnedEntityCount(), 0u);
    EXPECT_EQ(world.GetEntityCount(), 0u);
}

struct DemoExpectation
{
    size_t MinEntities = 1;
    size_t MinMeshes = 1;
    size_t MinMaterials = 1;
    size_t MinTextures = 0;
    size_t MinChangedMeshes = 1;
};

void RunThreeJsExampleAndVerify(const char* relativeEntry, const DemoExpectation& expected)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path threeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    const std::filesystem::path webLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";

    std::error_code ec;
    if (!std::filesystem::is_regular_file(threeRoot / "build/three.module.js", ec))
        GTEST_SKIP() << "three.js npm package not installed at " << threeRoot.string();
    if (!std::filesystem::is_regular_file(webLibraryRoot / "index.js", ec))
        GTEST_SKIP() << "@lucia/web dist output not built at " << webLibraryRoot.string();

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    ThreeJsSessionConfig config;
    config.EntryScript = sourceRoot / relativeEntry;
    config.ThreeRoot = threeRoot;
    config.WebLibraryRoot = webLibraryRoot;
    config.Viewport = {1280, 720, 1.0};

    ECS::World world;
    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, &renderServices, nullptr, error)) << error;

    const ThreeJsSessionStatus startStatus = session.GetStatus();
    EXPECT_TRUE(startStatus.Running);
    EXPECT_GE(startStatus.EntityCount, expected.MinEntities);
    EXPECT_GE(startStatus.MeshCount, expected.MinMeshes);
    EXPECT_GE(startStatus.MaterialCount, expected.MinMaterials);
    EXPECT_GE(startStatus.TextureCount, expected.MinTextures);

    const auto transformsBefore = SnapshotMeshTransforms(world);
    ASSERT_GE(transformsBefore.size(), expected.MinMeshes);

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_TRUE(session.Tick(0.05f, error)) << error;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_TRUE(session.Tick(0.05f, error)) << error;

    const auto transformsAfter = SnapshotMeshTransforms(world);
    size_t changedCount = 0;
    for (const auto& [id, afterTransform] : transformsAfter)
    {
        const auto it = transformsBefore.find(id);
        if (it != transformsBefore.end() &&
            std::memcmp(&it->second, &afterTransform, sizeof(Components::Transform)) != 0)
        {
            ++changedCount;
        }
    }
    EXPECT_GE(changedCount, expected.MinChangedMeshes);

    session.Stop();
    EXPECT_FALSE(session.IsRunning());
    EXPECT_EQ(session.PageContext().OwnedEntityCount(), 0u);
    EXPECT_EQ(session.PageContext().MeshCount(), 0u);
    EXPECT_EQ(session.PageContext().MaterialCount(), 0u);
    EXPECT_EQ(session.PageContext().TextureCount(), 0u);
    EXPECT_EQ(world.GetEntityCount(), 0u);

    renderServices.Shutdown();
}

TEST(ThreeJsRuntimeTests, UnmodifiedThreeJsMainRunsAndAnimatesNatively)
{
    RunThreeJsExampleAndVerify("Apps/WebLibrary/examples/three/main.js",
                               DemoExpectation{.MinEntities = 8,
                                               .MinMeshes = 5,
                                               .MinMaterials = 6,
                                               .MinTextures = 0,
                                               .MinChangedMeshes = 2});
}

TEST(ThreeJsRuntimeTests, SessionDisablesTemplateGroundPlaceholderAndRestoresOnStop)
{
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "threejs_template_ground_zfight_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path entryPath = tempDir / "main.js";
    {
        std::ofstream script(entryPath);
        script << R"JS(
(async () => {
    const abi = await globalThis.__luciaNativeHost.loadCore();
    const labelBytes = new TextEncoder().encode("#ground-test");
    const labelPtr = abi._malloc(labelBytes.length + 1);
    abi.HEAPU8.set(labelBytes, labelPtr);
    abi.HEAPU8[labelPtr + labelBytes.length] = 0;
    await abi.ge_create(labelPtr, 0);
    abi._free(labelPtr);
    abi.ge_entity_create();
})();
)JS";
    }

    ECS::World world;
    const ECS::EntityHandle enabledGround = world.CreateEntity();
    world.AddComponentImmediate(enabledGround, Components::TemplateGroundPlaceholder{});
    const ECS::EntityHandle alreadyOffGround = world.CreateEntity();
    world.AddComponentImmediate(alreadyOffGround, Components::TemplateGroundPlaceholder{});
    ECS::Entity(&world, alreadyOffGround).SetEnabled(false);

    ASSERT_TRUE(ECS::Entity(&world, enabledGround).IsEnabled());
    ASSERT_FALSE(ECS::Entity(&world, alreadyOffGround).IsEnabled());

    ThreeJsSessionConfig config;
    config.EntryScript = entryPath;
    config.ProjectRoot = tempDir;
    config.Viewport = {1280, 720, 1.0};

    ThreeJsSession session;
    std::string error;
    const bool started = session.Start(config, world, nullptr, nullptr, error);
    ASSERT_TRUE(started) << error;
    EXPECT_EQ(session.PageContext().OwnedEntityCount(), 1u);
    EXPECT_FALSE(ECS::Entity(&world, enabledGround).IsEnabled())
        << "Template ground placeholder should be disabled while Three.js scene populates the world";
    EXPECT_FALSE(ECS::Entity(&world, alreadyOffGround).IsEnabled());

    session.Stop();
    EXPECT_TRUE(ECS::Entity(&world, enabledGround).IsEnabled())
        << "Template ground placeholder should be restored when the Three.js session stops";
    EXPECT_FALSE(ECS::Entity(&world, alreadyOffGround).IsEnabled())
        << "Pre-disabled template ground placeholder should remain disabled after stop";

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, OpenWaterOceanDemoRunsAndAnimatesNatively)
{
    RunThreeJsExampleAndVerify("Apps/WebLibrary/examples/open-water/main.js",
                               DemoExpectation{.MinEntities = 6,
                                               .MinMeshes = 5,
                                               .MinMaterials = 5,
                                               .MinTextures = 1,
                                               .MinChangedMeshes = 1});
}

std::string ReadTextFile(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open())
        return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void CompileTranspiledPairToSpirV(const std::string& debugName, const TranspiledProgram& prog,
                                 const std::filesystem::path& cacheRoot)
{
    ASSERT_TRUE(prog.Success) << debugName << ": transpile failed: " << prog.Error;
    ASSERT_FALSE(prog.VertexGlsl450.empty()) << debugName;
    ASSERT_FALSE(prog.FragmentGlsl450.empty()) << debugName;

    Rendering::ShaderProgramCompileRequest req{};
    req.debugName = debugName;
    req.cacheRoot = cacheRoot;

    Rendering::ShaderStageCompileSpec vs{};
    vs.stage = "vs";
    vs.sourcePath = debugName + ".vert";
    vs.inlineSource = prog.VertexGlsl450;
    Rendering::ShaderStageCompileSpec fs{};
    fs.stage = "fs";
    fs.sourcePath = debugName + ".frag";
    fs.inlineSource = prog.FragmentGlsl450;
    req.stages = {vs, fs};

    Rendering::ShaderProgramCompileResult result{};
    std::string error;
    const bool ok =
        Rendering::ShaderCompileService::CompileProgramToCache(req, Rendering::ShaderSourceKind::SpirV, result, &error);
    ASSERT_TRUE(ok) << debugName << " compile failed: " << error << "\n--- VS ---\n"
                    << prog.VertexGlsl450 << "\n--- FS ---\n"
                    << prog.FragmentGlsl450;
    EXPECT_TRUE(result.stageBytes.count("vs") != 0 && !result.stageBytes.at("vs").empty()) << debugName;
    EXPECT_TRUE(result.stageBytes.count("fs") != 0 && !result.stageBytes.at("fs").empty()) << debugName;
    EXPECT_FALSE(result.meta.Sets.empty()) << debugName;
}

TEST(ThreeJsRuntimeTests, WebAudioEngineSynthesizesOscillatorNoiseFilterPanAndCompressor)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_webaudio_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    QuickJsRuntime runtime;
    ModuleLoaderConfig loaderConfig;
    loaderConfig.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    loaderConfig.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    loaderConfig.ProjectRoot = tempDir;

    std::string error;
    ASSERT_TRUE(runtime.Initialize(loaderConfig, error)) << error;

    BrowserShims shims;
    VirtualViewportConfig viewport{1280, 720, 1.0, /*EnableHardwareAudio=*/false};
    ASSERT_TRUE(shims.Install(runtime, viewport, tempDir, error)) << error;

    constexpr const char* kAudioScript = R"JS(
        const ctx = new AudioContext({ latencyHint: 'interactive' });
        const comp = ctx.createDynamicsCompressor();
        comp.threshold.value = -12;
        comp.ratio.value = 4;
        const master = ctx.createGain();
        master.gain.setValueAtTime(0.01, 0);
        master.gain.linearRampToValueAtTime(0.75, 0.02);
        master.connect(comp).connect(ctx.destination);

        // Panned oscillator to the right channel
        const panner = ctx.createStereoPanner();
        panner.pan.value = 0.85;
        panner.connect(master);

        const osc = ctx.createOscillator();
        osc.type = 'sawtooth';
        osc.frequency.setValueAtTime(220, 0);
        osc.frequency.exponentialRampToValueAtTime(440, 0.05);
        osc.connect(panner);
        osc.start(0);

        // Filtered looping noise buffer mixed gently on center
        const buf = ctx.createBuffer(2, ctx.sampleRate / 10, ctx.sampleRate);
        const ch0 = buf.getChannelData(0);
        const ch1 = buf.getChannelData(1);
        for (let i = 0; i < ch0.length; ++i) {
            const v = ((i * 37) % 101) / 100 - 0.5;
            ch0[i] = v * 0.1;
            ch1[i] = v * 0.1;
        }
        const src = ctx.createBufferSource();
        src.buffer = buf;
        src.loop = true;
        const filter = ctx.createBiquadFilter();
        filter.type = 'bandpass';
        filter.frequency.value = 800;
        filter.Q.value = 1.5;
        src.connect(filter).connect(master);
        src.start(0);

        globalThis.__audioStateBefore = ctx.state;
        globalThis.__audioNodes = [master, comp, panner, osc, src, filter];
    )JS";

    ASSERT_TRUE(runtime.EvaluateScript(kAudioScript, "<webaudio-test>", error)) << error;
    ASSERT_TRUE(runtime.DrainMicrotasks(error)) << error;

    EXPECT_TRUE(shims.AudioEngine().IsRunning());
    EXPECT_GE(shims.AudioEngine().ActiveNodeCount(), 7u);
    EXPECT_EQ(shims.AudioEngine().ActiveSourceCount(), 2u);

    constexpr uint32_t kTotalFrames = 4800; // 100 ms @ 48 kHz
    std::vector<float> pcm(kTotalFrames * 2u, 0.0f);
    shims.AudioEngine().RenderFrames(pcm.data(), kTotalFrames);

    double sumSqL = 0.0;
    double sumSqR = 0.0;
    for (uint32_t i = kTotalFrames / 2u; i < kTotalFrames; ++i)
    {
        const float l = pcm[i * 2u + 0u];
        const float r = pcm[i * 2u + 1u];
        ASSERT_TRUE(std::isfinite(l) && std::isfinite(r));
        ASSERT_LE(std::abs(l), 1.0f);
        ASSERT_LE(std::abs(r), 1.0f);
        sumSqL += static_cast<double>(l) * l;
        sumSqR += static_cast<double>(r) * r;
    }
    const double nFrames = static_cast<double>(kTotalFrames / 2u);
    const double rmsL = std::sqrt(sumSqL / nFrames);
    const double rmsR = std::sqrt(sumSqR / nFrames);
    EXPECT_GT(rmsR, 0.05);
    EXPECT_GT(rmsR, rmsL * 1.5); // pan = +0.85 biases energy cleanly to the right channel

    ASSERT_TRUE(runtime.EvaluateScript("globalThis.__audioCtxSuspendOk = true;", "<webaudio-suspend>", error));
    EXPECT_TRUE(shims.AudioEngine().Suspend());
    EXPECT_FALSE(shims.AudioEngine().IsRunning());
    shims.AudioEngine().RenderFrames(pcm.data(), 256);
    for (uint32_t i = 0; i < 512; ++i)
        EXPECT_FLOAT_EQ(pcm[i], 0.0f);

    shims.Shutdown();
    runtime.Shutdown();
}

TEST(ThreeJsRuntimeTests, GlslTranspilerCompilesAllStormPassageShadersToSpirV)
{
    if (!Rendering::ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "ShaderCompileService compiler unavailable";

    const std::filesystem::path cacheRoot =
        std::filesystem::temp_directory_path() / "lucia_threejs_glsl_transpile_cache";
    std::error_code ec;
    std::filesystem::remove_all(cacheRoot, ec);
    std::filesystem::create_directories(cacheRoot, ec);

    // 1. Always verify built-in MeshDepthMaterial and core PBR/custom GLSL construct parity.
    CompileTranspiledPairToSpirV("ThreeJs.MeshDepthMaterial", GlslTranspiler::BuildMeshDepthProgram(), cacheRoot);

    const std::string fullscreenVs = R"GLSL(
        varying vec2 vUv;
        void main() {
            vUv = position.xy * .5 + .5;
            gl_Position = vec4(position.xy, 0., 1.);
        }
    )GLSL";

    // 2. Locate storm-passage clone (if present) and compile ALL 14 actual storm-passage shaders.
    std::filesystem::path stormRoot;
    if (const char* envDir = std::getenv("GE_STORM_PASSAGE_DIR"); envDir && *envDir)
        stormRoot = envDir;
    if (stormRoot.empty())
    {
        const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
        const std::filesystem::path candidate = sourceRoot.parent_path().parent_path() / "storm-passage";
        if (std::filesystem::is_directory(candidate / "src", ec))
            stormRoot = candidate;
    }
    if (stormRoot.empty() || !std::filesystem::is_directory(stormRoot / "src", ec))
    {
        // Still verify synthetic instanced + multi-attribute + sampler2D transpile if storm-passage is absent.
        const std::string instancedVs = R"GLSL(
            attribute float part;
            uniform float uTime;
            varying vec2 vUv;
            void main() {
                vec4 world = instanceMatrix * vec4(position, 1.0);
                vUv = uv + vec2(uTime * part, 0.0);
                gl_Position = projectionMatrix * viewMatrix * world;
            }
        )GLSL";
        const std::string instancedFs = R"GLSL(
            uniform sampler2D uMap;
            varying vec2 vUv;
            void main() {
                gl_FragColor = texture2D(uMap, vUv);
            }
        )GLSL";
        CompileTranspiledPairToSpirV("StormFallback.Instanced", GlslTranspiler::Transpile(instancedVs, instancedFs),
                                     cacheRoot);
        return;
    }

    const std::filesystem::path src = stormRoot / "src";
    const std::string common = ReadTextFile(src / "render/common.glsl");
    const std::string wake = R"GLSL(
        vec3 wakeField(sampler2D field, vec2 uv) {
            vec2 d = abs(uv - .5);
            return texture2D(field,uv).rgb * (1.-smoothstep(.402,.497,max(d.x,d.y)));
        }
    )GLSL";
    const std::string refraction = ReadTextFile(src / "depth/refraction.glsl");

    // 2.1 Sky dome
    CompileTranspiledPairToSpirV(
        "Storm.Sky",
        GlslTranspiler::Transpile(
            "varying vec3 vRay;\nvoid main(){ vRay = position; gl_Position = projectionMatrix * vec4(mat3(viewMatrix) * position, 1.); }",
            common + ReadTextFile(src / "atmosphere/sky.glsl")),
        cacheRoot);

    // 2.2 Boat hull/cabin/radar/wipers
    CompileTranspiledPairToSpirV(
        "Storm.BoatFinish",
        GlslTranspiler::Transpile(
            R"GLSL(
                uniform mat3 toHull;
                uniform vec3 uHull;
                attribute vec3 albedo, surface;
                varying vec3 vTint, vFinish, vNormal, vWorld, vLocal, vAxis;
                void main() {
                    vTint=albedo; vFinish=surface;
                    vNormal=mat3(modelMatrix)*normal;
                    vWorld=(modelMatrix*vec4(position,1.)).xyz;
                    vLocal=toHull*(vWorld-uHull);
                    vAxis=toHull*vNormal;
                    gl_Position=projectionMatrix*viewMatrix*vec4(vWorld,1.);
                }
            )GLSL",
            common + ReadTextFile(src / "boat/shadow.glsl") + ReadTextFile(src / "boat/finish.glsl")),
        cacheRoot);

    // 2.3 Ocean derivative pre-pass
    CompileTranspiledPairToSpirV(
        "Storm.OceanDerivative",
        GlslTranspiler::Transpile(fullscreenVs, R"GLSL(
            varying vec2 vUv;
            uniform sampler2D field;
            uniform float spacing;
            void main() {
                vec2 d = vec2(1.0/128.0,0.);
                vec4 p = texture2D(field, vUv);
                vec3 dx = texture2D(field,vUv+d.xy).grb - texture2D(field,vUv-d.xy).grb;
                vec3 dz = texture2D(field,vUv+d.yx).grb - texture2D(field,vUv-d.yx).grb;
                dx *= .5/spacing; dz *= .5/spacing; dx.x += 1.; dz.z += 1.;
                vec3 norm = cross(dz,dx);
                float jac = norm.y;
                vec2 slope = norm.xz / max(.24, jac);
                gl_FragColor = vec4(clamp(slope * .31 + .5, 0., 1.), clamp(.94-jac*.63,0.,1.),p.a);
            }
        )GLSL"),
        cacheRoot);

    // 2.4 & 2.5 Ocean surface (linear & encoded defines)
    const std::string oceanVs = common + wake + ReadTextFile(src / "ocean/surface.vert.glsl");
    const std::string oceanFs = common + wake + ReadTextFile(src / "ocean/surface.frag.glsl");
    GlslTranspileOptions oceanLinearOpts;
    oceanLinearOpts.Defines = {{"SPAN0", "256.0"}, {"SPAN1", "48.0"}, {"SPAN2", "11.0"}};
    CompileTranspiledPairToSpirV("Storm.OceanSurface.Linear", GlslTranspiler::Transpile(oceanVs, oceanFs, oceanLinearOpts),
                                 cacheRoot);
    GlslTranspileOptions oceanEncodedOpts;
    oceanEncodedOpts.Defines = {{"SPAN0", "256.0"},
                                {"SPAN1", "48.0"},
                                {"SPAN2", "11.0"},
                                {"ENCODED", "1"},
                                {"SCALES", "vec3(1.0,0.4,0.1)"}};
    CompileTranspiledPairToSpirV("Storm.OceanSurface.Encoded",
                                 GlslTranspiler::Transpile(oceanVs, oceanFs, oceanEncodedOpts), cacheRoot);

    // 2.6 Rain streaks
    CompileTranspiledPairToSpirV(
        "Storm.Rain",
        GlslTranspiler::Transpile(
            common + R"GLSL(
                attribute vec4 seed;
                varying vec2 line;
                varying vec4 tint;
                void main(){
                    vec3 extent=vec3(54.,31.,54.);
                    vec3 fall=vec3(-9.-seed.w*2.1,-19.-seed.w*6.,6.2+seed.w*2.);
                    vec3 delta = seed.xyz*extent + fall*uTime - cameraPosition;
                    delta.x += sin(uTime*1.03+seed.z*5.)*.59;
                    vec3 center=mod(delta,extent)-extent*.5;
                    vec3 world=cameraPosition+center;
                    vec3 pos=mat3(viewMatrix)*center;
                    vec3 vel=mat3(viewMatrix)*fall;
                    float d=-pos.z;
                    float duration=.006 + seed.w*seed.w*.008;
                    vec2 hat = normalize(vec2(vel.y,-vel.x)+.0001);
                    vec3 p = pos + vel * (position.y*duration*.5);
                    float pixel = max(.01,d)/(uSize.y*projectionMatrix[1][1]);
                    float radius = max(.0021,pixel*(.9+seed.w*.66));
                    p.xy+=hat*position.x*radius;
                    line=position.xy;
                    float alpha=smoothstep(.98,3.34,d)*(1.-smoothstep(16.,26.,length(center)));
                    float lit = exp(-.64*min(length(world-uDeckL),length(world-uDeckR)));
                    tint = vec4(vec3(.34,.456,.64)*(.62+uFlash*1.24)+vec3(2.7,1.2,.3)*lit,
                        alpha*(.041+.112*seed.w*seed.w)*(.62+uStorm*.49));
                    tint.rgb+=searchlight(world)*searchColor*5.32;
                    gl_Position = projectionMatrix*vec4(p,1.);
                }
            )GLSL",
            R"GLSL(
                varying vec2 line;
                varying vec4 tint;
                void main(){
                    float alpha=(1.-abs(line.x))*(1.-line.y*line.y);
                    gl_FragColor=vec4(tint.rgb,tint.a*alpha);
                }
            )GLSL"),
        cacheRoot);

    // 2.7 Lightning bolts
    CompileTranspiledPairToSpirV(
        "Storm.Lightning",
        GlslTranspiler::Transpile(
            R"GLSL(
                attribute float side, intensity;
                varying float vSide,vPower;
                void main(){
                    vSide=side; vPower=intensity;
                    gl_Position=projectionMatrix * modelViewMatrix *vec4(position,1.);
                }
            )GLSL",
            R"GLSL(
                uniform float uCurrent;
                varying float vSide,vPower;
                void main(){
                    float glow=.11*exp(-4.*vSide*vSide)+2.43*exp(-50.*vSide*vSide);
                    gl_FragColor=vec4(vec3(.735,.815,1.) * glow * uCurrent * vPower,1.);
                }
            )GLSL"),
        cacheRoot);

    // 2.8 & 2.9 Spindrift & Spray plume (Points)
    const std::string sprayVs = common + ReadTextFile(src / "atmosphere/spindrift.vert.glsl");
    const std::string sprayFs = ReadTextFile(src / "atmosphere/spindrift.frag.glsl");
    GlslTranspileOptions sprayOpts;
    sprayOpts.IsPoints = true;
    CompileTranspiledPairToSpirV("Storm.Spindrift", GlslTranspiler::Transpile(sprayVs, sprayFs, sprayOpts), cacheRoot);
    sprayOpts.Defines = {{"PLUME", "1"}};
    CompileTranspiledPairToSpirV("Storm.SprayPlume", GlslTranspiler::Transpile(sprayVs, sprayFs, sprayOpts), cacheRoot);

    // 2.10 Underwater Whale
    CompileTranspiledPairToSpirV(
        "Storm.Whale",
        GlslTranspiler::Transpile(refraction + ReadTextFile(src / "depth/whale.vert.glsl"),
                                  ReadTextFile(src / "depth/whale.frag.glsl")),
        cacheRoot);

    // 2.11 Underwater Instanced Jellyfish
    CompileTranspiledPairToSpirV(
        "Storm.Jellyfish",
        GlslTranspiler::Transpile(refraction + ReadTextFile(src / "depth/jellyfish.vert.glsl"),
                                  ReadTextFile(src / "depth/jellyfish.frag.glsl")),
        cacheRoot);

    // 2.12 Underwater Abyss Ruins
    CompileTranspiledPairToSpirV(
        "Storm.Abyss",
        GlslTranspiler::Transpile(refraction + ReadTextFile(src / "depth/abyss.vert.glsl"),
                                  ReadTextFile(src / "depth/abyss.frag.glsl")),
        cacheRoot);

    // 2.13 Bloom Blur post-pass
    CompileTranspiledPairToSpirV(
        "Storm.BloomBlur",
        GlslTranspiler::Transpile(fullscreenVs, R"GLSL(
            varying vec2 vUv;
            uniform sampler2D source;
            uniform vec2 size;
            uniform float cut;
            void main() {
                vec2 d = .84/size;
                vec3 c = texture2D(source,vUv+d).rgb + texture2D(source,vUv-d).rgb +
                         texture2D(source,vUv+vec2(d.x,-d.y)).rgb + texture2D(source,vUv+vec2(-d.x,d.y)).rgb;
                c = min(c*.25,vec3(12.));
                float power = max(max(c.r,c.g),c.b);
                c *= mix(1.,smoothstep(.32,1.48,power),cut);
                gl_FragColor = vec4(c,1.);
            }
        )GLSL"),
        cacheRoot);

    // 2.14 Film post composite pass
    CompileTranspiledPairToSpirV(
        "Storm.FilmPost",
        GlslTranspiler::Transpile(fullscreenVs, "varying vec2 vUv;\n" + ReadTextFile(src / "render/film.glsl")),
        cacheRoot);

    std::filesystem::remove_all(cacheRoot, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGLRendererMultiPassRenderTargetAndReadback)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless IDevice unavailable";
    if (!Rendering::ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "ShaderCompileService compiler unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_webgl_multipass_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "multipass.mjs";
    {
        FILE* f = std::fopen(entryJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128, false);

const rt = new THREE.WebGLRenderTarget(128, 128, {
    type: THREE.HalfFloatType,
    depthBuffer: false,
});

const camera = new THREE.Camera();
const geom = new THREE.BufferGeometry();
geom.setAttribute('position', new THREE.Float32BufferAttribute([-1, -1, 0, 3, -1, 0, -1, 3, 0], 3));

const pass1Scene = new THREE.Scene();
const mat1 = new THREE.ShaderMaterial({
    depthTest: false,
    depthWrite: false,
    vertexShader: `
        varying vec2 vUv;
        void main() {
            vUv = position.xy * 0.5 + 0.5;
            gl_Position = vec4(position.xy, 0.0, 1.0);
        }
    `,
    fragmentShader: `
        varying vec2 vUv;
        void main() {
            gl_FragColor = vec4(0.8, 0.2 + 0.4 * vUv.x, 0.1, 1.0);
        }
    `,
});
pass1Scene.add(new THREE.Mesh(geom, mat1));

const pass2Scene = new THREE.Scene();
const mat2 = new THREE.ShaderMaterial({
    depthTest: false,
    depthWrite: false,
    uniforms: {
        uSrc: { value: rt.texture },
        uTint: { value: new THREE.Vector3(0.5, 1.0, 2.0) },
    },
    vertexShader: `
        varying vec2 vUv;
        void main() {
            vUv = position.xy * 0.5 + 0.5;
            gl_Position = vec4(position.xy, 0.0, 1.0);
        }
    `,
    fragmentShader: `
        varying vec2 vUv;
        uniform sampler2D uSrc;
        uniform vec3 uTint;
        void main() {
            vec3 c = texture2D(uSrc, vUv).rgb * uTint;
            gl_FragColor = vec4(c, 1.0);
        }
    `,
});
pass2Scene.add(new THREE.Mesh(geom, mat2));

renderer.setRenderTarget(rt);
renderer.render(pass1Scene, camera);
renderer.setRenderTarget(null);
renderer.render(pass2Scene, camera);
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport.Width = 128;
    config.Viewport.Height = 128;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().LastError.empty()) << session.GetStatus().LastError;

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    EXPECT_EQ(outW, 128u);
    EXPECT_EQ(outH, 128u);
    ASSERT_EQ(rgba.size(), static_cast<size_t>(128 * 128 * 4));

    // Pixel at left vs right should differ in green due to gradient, with ~0.4 R, 0.2..0.6 G, 0.2 B
    const size_t leftIdx = (64u * 128u + 16u) * 4u;
    const size_t rightIdx = (64u * 128u + 112u) * 4u;
    EXPECT_GT(rgba[leftIdx + 0], 60u);
    EXPECT_GT(rgba[rightIdx + 1], rgba[leftIdx + 1] + 40u);
    EXPECT_GT(rgba[leftIdx + 2], 30u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, StormPassageRunsRendersAndSynthesizesAudioHeadlessly)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless IDevice unavailable";
    if (!Rendering::ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "ShaderCompileService compiler unavailable";

    const char* envEntry = std::getenv("GE_STORM_PASSAGE_NATIVE_ENTRY");
    if (!envEntry || !*envEntry)
        GTEST_SKIP() << "Set GE_STORM_PASSAGE_NATIVE_ENTRY to run storm-passage integration test";
    const std::filesystem::path stormEntry(envEntry);
    if (!std::filesystem::exists(stormEntry))
        GTEST_SKIP() << "Bundled storm-passage native entry not present: " << stormEntry.string();

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path cacheDir =
        std::filesystem::temp_directory_path() / "lucia_storm_passage_shader_cache";
    std::error_code ec;
    std::filesystem::create_directories(cacheDir, ec);

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = stormEntry;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = stormEntry.parent_path();
    config.DeviceOverride = device;
    config.ShaderCacheRoot = cacheDir;
    config.Viewport.Width = 640;
    config.Viewport.Height = 360;
    config.Viewport.DevicePixelRatio = 1.0;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    // Step initial frames so async TextureLoader image decodes and launch() rAF complete
    for (int i = 0; i < 4; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(18));
        ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    }

    // Unlock StormAudio via a user gesture (KeyW keydown in controls.ts calls sound.unlock())
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        R"JS(
            window.dispatchEvent({
                type: 'keydown',
                code: 'KeyW',
                ctrlKey: false,
                metaKey: false,
                altKey: false,
                repeat: false,
                target: document.body,
                preventDefault() {}
            });
            globalThis.__stormFailureText = document.getElementById('failure').textContent || '';
        )JS",
        "<storm-gesture>", error))
        << error;

    // Advance several active simulation frames and step the headless audio clock alongside each tick
    // so sound.update() ramps master gain up and ocean/boat render cleanly.
    std::vector<float> stepPcm(800u * 2u, 0.0f);
    for (int i = 0; i < 15; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(18));
        ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
        session.Shims().AudioEngine().RenderFrames(stepPcm.data(), 800u);
    }

    const ThreeJsSessionStatus status = session.GetStatus();
    EXPECT_TRUE(status.LastError.empty()) << status.LastError;

    // Verify no JS failure fallback was shown
    std::string failureText;
    JSValue global = JS_GetGlobalObject(session.JsRuntime().Context());
    JSValue failVal = JS_GetPropertyStr(session.JsRuntime().Context(), global, "__stormFailureText");
    if (const char* s = JS_ToCString(session.JsRuntime().Context(), failVal))
    {
        failureText = s;
        JS_FreeCString(session.JsRuntime().Context(), s);
    }
    JS_FreeValue(session.JsRuntime().Context(), failVal);
    JS_FreeValue(session.JsRuntime().Context(), global);
    EXPECT_TRUE(failureText.empty()) << "Storm passage reported launch failure: " << failureText;

    // Verify StormAudio procedurally synthesizes stereo audio
    EXPECT_TRUE(session.Shims().AudioEngine().IsRunning());
    constexpr uint32_t kAudioFrames = 4096;
    std::vector<float> pcm(static_cast<size_t>(kAudioFrames) * 2u, 0.0f);
    session.Shims().AudioEngine().RenderFrames(pcm.data(), kAudioFrames);
    double sumSqL = 0.0;
    double sumSqR = 0.0;
    for (uint32_t i = 0; i < kAudioFrames; ++i)
    {
        const float l = pcm[i * 2u + 0u];
        const float r = pcm[i * 2u + 1u];
        sumSqL += static_cast<double>(l) * l;
        sumSqR += static_cast<double>(r) * r;
    }
    const double rmsL = std::sqrt(sumSqL / static_cast<double>(kAudioFrames));
    const double rmsR = std::sqrt(sumSqR / static_cast<double>(kAudioFrames));
    EXPECT_GT(rmsL, 0.001) << "Expected synthesized storm audio on left channel";
    EXPECT_GT(rmsR, 0.001) << "Expected synthesized storm audio on right channel";

    // Read back rendered GPU frame and verify varied non-black pixels
    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    EXPECT_EQ(outW, 640u);
    EXPECT_EQ(outH, 360u);
    ASSERT_EQ(rgba.size(), static_cast<size_t>(outW * outH * 4u));

    double lumSum = 0.0;
    double lumSqSum = 0.0;
    const size_t pxCount = static_cast<size_t>(outW) * outH;
    uint32_t nonBlack = 0;
    for (size_t i = 0; i < pxCount; ++i)
    {
        const double r = rgba[i * 4 + 0] / 255.0;
        const double g = rgba[i * 4 + 1] / 255.0;
        const double b = rgba[i * 4 + 2] / 255.0;
        if (rgba[i * 4 + 0] > 4 || rgba[i * 4 + 1] > 4 || rgba[i * 4 + 2] > 4)
            ++nonBlack;
        const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        lumSum += lum;
        lumSqSum += lum * lum;
    }
    const double meanLum = lumSum / static_cast<double>(pxCount);
    const double varLum = std::max(0.0, lumSqSum / static_cast<double>(pxCount) - meanLum * meanLum);
    const double stdLum = std::sqrt(varLum);
    EXPECT_GT(nonBlack, pxCount / 4u);
    EXPECT_GT(stdLum, 0.02);

    if (const char* envPng = std::getenv("GE_STORM_PASSAGE_PNG_OUT"); envPng && *envPng)
    {
        const std::filesystem::path pngOut(envPng);
        std::filesystem::create_directories(pngOut.parent_path(), ec);
        ASSERT_NE(stbi_write_png(pngOut.string().c_str(), static_cast<int>(outW), static_cast<int>(outH), 4,
                                 rgba.data(), static_cast<int>(outW * 4u)),
                  0);
    }

    session.Stop();
}

TEST(ThreeJsRuntimeTests, StormPassageRunsOnMetalHeadlessDevice)
{
    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
    if (!metalDev || !metalDev->Initialize(metalDesc) || metalDev->GetAPI() != Rendering::GraphicsAPI::Metal)
        GTEST_SKIP() << "Metal IDevice unavailable on this platform";

    const char* envEntry = std::getenv("GE_STORM_PASSAGE_NATIVE_ENTRY");
    if (!envEntry || !*envEntry)
        GTEST_SKIP() << "Set GE_STORM_PASSAGE_NATIVE_ENTRY to run Metal4 storm-passage test";
    const std::filesystem::path stormEntry(envEntry);
    if (!std::filesystem::exists(stormEntry))
        GTEST_SKIP() << "Bundled storm-passage native entry not present: " << stormEntry.string();

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path cacheDir =
        std::filesystem::temp_directory_path() / "lucia_storm_passage_metal_cache";
    std::error_code ec;
    std::filesystem::create_directories(cacheDir, ec);

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = stormEntry;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = stormEntry.parent_path();
    config.DeviceOverride = metalDev.get();
    config.ShaderCacheRoot = cacheDir;
    config.Viewport.Width = 640;
    config.Viewport.Height = 360;
    config.Viewport.DevicePixelRatio = 1.0;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    for (int i = 0; i < 4; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(18));
        ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    }

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    EXPECT_EQ(outW, 640u);
    EXPECT_EQ(outH, 360u);

    uint32_t nonBlack = 0;
    for (size_t i = 0; i < static_cast<size_t>(outW) * outH; ++i)
    {
        if (rgba[i * 4 + 0] > 4 || rgba[i * 4 + 1] > 4 || rgba[i * 4 + 2] > 4)
            ++nonBlack;
    }
    EXPECT_GT(nonBlack, (static_cast<size_t>(outW) * outH) / 4u);

    session.Stop();
    metalDev->Shutdown();
}

TEST(ThreeJsRuntimeTests, InterleavedPointsParticlesRenderOnVulkanAndMetal)
{
    if (!Rendering::ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "ShaderCompileService compiler unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_interleaved_points_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "entry.mjs";
    {
        FILE* f = std::fopen(entryJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer();
renderer.setSize(128, 128, false);
renderer.setClearColor(new THREE.Color(0, 0, 0), 1);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(45, 1, 0.1, 10);

const stride = 8;
const data = new Float32Array(16 * stride);
const ib = new THREE.InterleavedBuffer(data, stride);
ib.setUsage(THREE.DynamicDrawUsage);

const geom = new THREE.BufferGeometry();
geom.setAttribute('position', new THREE.InterleavedBufferAttribute(ib, 3, 0));
geom.setAttribute('birth', new THREE.InterleavedBufferAttribute(ib, 1, 3));
geom.setAttribute('appearance', new THREE.InterleavedBufferAttribute(ib, 4, 4));

const writeParticle = (slot, x, y, birth, r, g, b, a) => {
    const o = slot * stride;
    data[o + 0] = x; data[o + 1] = y; data[o + 2] = 0.0;
    data[o + 3] = birth;
    data[o + 4] = r; data[o + 5] = g; data[o + 6] = b; data[o + 7] = a;
};

// First batch: slot 0 red left, slot 1 green right, slot 2 expired at top (must cull)
writeParticle(0, -0.5,  0.0, 1.0, 1.0, 0.0, 0.0, 1.0);
writeParticle(1,  0.5,  0.0, 1.0, 0.0, 1.0, 0.0, 1.0);
writeParticle(2,  0.0,  0.5, 9.0, 1.0, 1.0, 0.0, 1.0);
ib.addUpdateRange(0, 3 * stride);
ib.needsUpdate = true;
geom.setDrawRange(0, 3);

const mat = new THREE.ShaderMaterial({
    uniforms: { uTime: { value: 1.0 } },
    transparent: true,
    depthTest: false,
    depthWrite: false,
    vertexShader: `
        uniform float uTime;
        attribute float birth;
        attribute vec4 appearance;
        varying vec4 vColor;
        void main() {
            if (abs(uTime - birth) > 0.5) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                gl_PointSize = 1.0;
                return;
            }
            vColor = appearance;
            gl_Position = vec4(position.xy, 0.0, 1.0);
            gl_PointSize = 36.0;
        }
    `,
    fragmentShader: `
        varying vec4 vColor;
        void main() {
            vec2 p = gl_PointCoord - 0.5;
            if (length(p) > 0.45) discard;
            gl_FragColor = vColor;
        }
    `,
});
const pts = new THREE.Points(geom, mat);
pts.frustumCulled = false;
scene.add(pts);

renderer.render(scene, camera);

// Incremental updateRange commit for slot 3 (blue bottom) + partial drawRange advance
writeParticle(3, 0.0, -0.5, 1.0, 0.0, 0.0, 1.0, 1.0);
ib.clearUpdateRanges();
ib.addUpdateRange(3 * stride, stride);
ib.needsUpdate = true;
geom.setDrawRange(0, 4);

renderer.render(scene, camera);
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    auto runOnDevice = [&](Rendering::IDevice* device, const char* backendLabel) {
        ECS::World world;
        ThreeJsSessionConfig config;
        config.EntryScript = entryJs;
        config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
        config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
        config.ProjectRoot = tempDir;
        config.DeviceOverride = device;
        config.ShaderCacheRoot = tempDir / (std::string("shader-cache-") + backendLabel);
        config.Viewport.Width = 128;
        config.Viewport.Height = 128;
        config.Viewport.EnableHardwareAudio = false;

        ThreeJsSession session;
        std::string error;
        ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << backendLabel << ": " << error;
        EXPECT_TRUE(session.GetStatus().LastError.empty()) << backendLabel << ": " << session.GetStatus().LastError;

        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error))
            << backendLabel << ": " << error;
        ASSERT_EQ(rgba.size(), static_cast<size_t>(128 * 128 * 4));

        auto px = [&](uint32_t x, uint32_t y) {
            const size_t i = (static_cast<size_t>(y) * 128u + x) * 4u;
            return std::array<uint8_t, 4>{rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
        };

        const auto leftRed = px(32, 64);
        EXPECT_GT(leftRed[0], 200u) << backendLabel;
        EXPECT_LT(leftRed[1], 20u) << backendLabel;
        EXPECT_LT(leftRed[2], 20u) << backendLabel;

        // Circular discard via gl_PointCoord: corner at (+16, +16) from (32, 64) is outside radius 16.2
        const auto cornerDiscarded = px(48, 80);
        EXPECT_LT(cornerDiscarded[0], 20u) << backendLabel;

        const auto rightGreen = px(96, 64);
        EXPECT_LT(rightGreen[0], 20u) << backendLabel;
        EXPECT_GT(rightGreen[1], 200u) << backendLabel;
        EXPECT_LT(rightGreen[2], 20u) << backendLabel;

        // Slot 2 has birth=9.0 -> must be rejected by shader
        const auto topCulled = px(64, 32);
        EXPECT_LT(topCulled[0], 20u) << backendLabel;
        EXPECT_LT(topCulled[1], 20u) << backendLabel;
        EXPECT_LT(topCulled[2], 20u) << backendLabel;

        // Slot 3 was uploaded via incremental addUpdateRange(3 * stride, stride)
        const auto bottomBlue = px(64, 96);
        EXPECT_LT(bottomBlue[0], 20u) << backendLabel;
        EXPECT_LT(bottomBlue[1], 20u) << backendLabel;
        EXPECT_GT(bottomBlue[2], 200u) << backendLabel;

        session.Stop();
    };

    if (Rendering::IDevice* vkDev = SharedHeadlessDevice())
        runOnDevice(vkDev, "Vulkan");

    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    if (auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
        metalDev && metalDev->Initialize(metalDesc) && metalDev->GetAPI() == Rendering::GraphicsAPI::Metal)
    {
        runOnDevice(metalDev.get(), "Metal");
        metalDev->Shutdown();
    }

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, WebAudioFastPathsMatchExactBehavior)
{
    // 1) Compressor below threshold must leave a quiet signal unattenuated (fast-path bypass)
    {
        WebAudioEngine engine;
        ASSERT_TRUE(engine.Initialize(/*enableHardwareOutput=*/false, 48000));
        ASSERT_TRUE(engine.Resume());

        const uint32_t osc = engine.CreateNode(AudioNodeType::Oscillator);
        engine.SetOscillatorType(osc, OscillatorWaveform::Sine);
        engine.SetParamValue(osc, AudioParamId::Frequency, 440.0f);
        engine.SetParamValue(osc, AudioParamId::Detune, 0.0f);

        const uint32_t gain = engine.CreateNode(AudioNodeType::Gain);
        engine.SetParamValue(gain, AudioParamId::Gain, 0.1f); // -20 dB peak

        const uint32_t comp = engine.CreateNode(AudioNodeType::DynamicsCompressor);
        engine.SetParamValue(comp, AudioParamId::Threshold, -6.0f);
        engine.SetParamValue(comp, AudioParamId::Knee, 4.0f);
        engine.SetParamValue(comp, AudioParamId::Ratio, 8.0f);

        engine.Connect(osc, gain);
        engine.Connect(gain, comp);
        engine.Connect(comp, engine.DestinationNodeId());
        engine.StartSource(osc, 0.0);

        std::vector<float> pcm(4800 * 2, 0.0f);
        engine.RenderFrames(pcm.data(), 4800);
        float maxAbs = 0.0f;
        for (float s : pcm)
        {
            ASSERT_TRUE(std::isfinite(s));
            maxAbs = std::max(maxAbs, std::abs(s));
        }
        EXPECT_NEAR(maxAbs, 0.1f, 0.002f);
        engine.Shutdown();
    }

    // 2) Compressor above threshold attenuates; constant StereoPanner pans left; looping BufferSource wraps cleanly
    {
        WebAudioEngine engine;
        ASSERT_TRUE(engine.Initialize(/*enableHardwareOutput=*/false, 48000));
        ASSERT_TRUE(engine.Resume());

        const uint32_t bufId = engine.CreateBuffer(1, 64, 48000);
        std::vector<float> monoSamples(64, 0.8f);
        ASSERT_TRUE(engine.SetBufferChannelData(bufId, 0, monoSamples.data(), monoSamples.size()));

        const uint32_t src = engine.CreateNode(AudioNodeType::BufferSource);
        engine.SetSourceBuffer(src, bufId);
        engine.SetSourceLoop(src, true, 0.0, 0.0);
        engine.SetParamValue(src, AudioParamId::PlaybackRate, 1.0f);

        const uint32_t panner = engine.CreateNode(AudioNodeType::StereoPanner);
        engine.SetParamValue(panner, AudioParamId::Pan, -1.0f);

        const uint32_t comp = engine.CreateNode(AudioNodeType::DynamicsCompressor);
        engine.SetParamValue(comp, AudioParamId::Threshold, -20.0f);
        engine.SetParamValue(comp, AudioParamId::Knee, 0.0f);
        engine.SetParamValue(comp, AudioParamId::Ratio, 10.0f);
        engine.SetParamValue(comp, AudioParamId::Attack, 0.001f);

        engine.Connect(src, panner);
        engine.Connect(panner, comp);
        engine.Connect(comp, engine.DestinationNodeId());
        engine.StartSource(src, 0.0);

        std::vector<float> pcm(4800 * 2, 0.0f);
        engine.RenderFrames(pcm.data(), 4800);
        double energyL = 0.0;
        double energyR = 0.0;
        for (size_t i = 0; i < 4800; ++i)
        {
            ASSERT_TRUE(std::isfinite(pcm[i * 2 + 0]));
            ASSERT_TRUE(std::isfinite(pcm[i * 2 + 1]));
            energyL += static_cast<double>(pcm[i * 2 + 0]) * pcm[i * 2 + 0];
            energyR += static_cast<double>(pcm[i * 2 + 1]) * pcm[i * 2 + 1];
        }
        EXPECT_GT(energyL, 1.0);
        EXPECT_LT(energyR, 1e-6);
        EXPECT_LT(std::abs(pcm.back()), 0.5f); // hard-compressed well below unattenuated 0.8

        engine.SetOutputMuted(true);
        EXPECT_TRUE(engine.IsOutputMuted());
        EXPECT_FLOAT_EQ(engine.LastOutputRms(), 0.0f);
        engine.SetOutputMuted(false);
        EXPECT_FALSE(engine.IsOutputMuted());

        engine.Shutdown();
    }
}

TEST(ThreeJsRuntimeTests, NativeWebGLTextureFlipAndNoDepthPassRenderCleanly)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_tex_nodepth_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path mainPath = tempDir / "main.mjs";
    {
        FILE* f = std::fopen(mainPath.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128, false);
const rt = new THREE.WebGLRenderTarget(128, 128);

// Initial texture upload (immediately overwritten in the same frame to verify in-place coalescing).
const data = new Uint8Array([
    0, 255, 0, 255,   0, 255, 0, 255,
    0, 255, 0, 255,   0, 255, 0, 255,
]);
const tex = new THREE.DataTexture(data, 2, 2);
tex.magFilter = THREE.NearestFilter;
tex.minFilter = THREE.NearestFilter;
tex.needsUpdate = true;

const quadGeo = new THREE.PlaneGeometry(2, 2);
const pass1Scene = new THREE.Scene();
const pass1Cam = new THREE.OrthographicCamera(-1, 1, 1, -1, 0, 1);
const pass1Mat = new THREE.RawShaderMaterial({
    vertexShader: `
        attribute vec3 position;
        attribute vec2 uv;
        varying vec2 vUv;
        void main() { vUv = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }
    `,
    fragmentShader: `
        precision highp float;
        uniform sampler2D uTex;
        varying vec2 vUv;
        void main() { gl_FragColor = texture2D(uTex, vUv); }
    `,
    uniforms: { uTex: { value: tex } },
    depthTest: true,
    depthWrite: true,
});
pass1Scene.add(new THREE.Mesh(quadGeo, pass1Mat));

const pass2Scene = new THREE.Scene();
const pass2Mat = new THREE.RawShaderMaterial({
    vertexShader: `
        attribute vec3 position;
        attribute vec2 uv;
        varying vec2 vUv;
        void main() { vUv = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }
    `,
    fragmentShader: `
        precision highp float;
        uniform sampler2D uRt;
        varying vec2 vUv;
        void main() { gl_FragColor = texture2D(uRt, vUv); }
    `,
    uniforms: { uRt: { value: rt.texture } },
    depthTest: false,
    depthWrite: false,
});
pass2Scene.add(new THREE.Mesh(quadGeo, pass2Mat));

renderer.setRenderTarget(rt);
renderer.render(pass1Scene, pass1Cam);

// Overwrite DataTexture in-place before final pass: row 0 (bottom) = RED, row 1 (top) = BLUE.
data.set([
    255, 0, 0, 255,   255, 0, 0, 255,
    0, 0, 255, 255,   0, 0, 255, 255,
]);
tex.needsUpdate = true;

renderer.setRenderTarget(rt);
renderer.render(pass1Scene, pass1Cam);

// Fullscreen no-depth pass onto primary target
renderer.setRenderTarget(null);
renderer.render(pass2Scene, pass1Cam);
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    auto runOnDevice = [&](Rendering::IDevice* dev, const char* backendLabel) {
        ECS::World world;

        ThreeJsSessionConfig config;
        config.EntryScript = mainPath;
        config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
        config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
        config.ProjectRoot = tempDir;
        config.ShaderCacheRoot = tempDir / (std::string("shader-cache-") + backendLabel);
        config.Viewport = {1280, 720, 1.0, false};
        config.DeviceOverride = dev;
        config.AutoExecuteStandaloneWebGL = true;

        ThreeJsSession session;
        std::string error;
        ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << backendLabel << ": " << error;
        EXPECT_TRUE(session.GetStatus().LastError.empty()) << backendLabel << ": " << session.GetStatus().LastError;

        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << backendLabel << ": " << error;
        ASSERT_EQ(outW, 128u);
        ASSERT_EQ(outH, 128u);

        auto px = [&](uint32_t x, uint32_t y) {
            const size_t idx = (static_cast<size_t>(y) * outW + x) * 4u;
            return std::array<uint8_t, 4>{rgba[idx], rgba[idx + 1], rgba[idx + 2], rgba[idx + 3]};
        };

        // Top row (y=16) must be BLUE, bottom row (y=112) must be RED.
        const auto topPx = px(64, 16);
        EXPECT_LT(topPx[0], 20u) << backendLabel;
        EXPECT_GT(topPx[2], 200u) << backendLabel;

        const auto botPx = px(64, 112);
        EXPECT_GT(botPx[0], 200u) << backendLabel;
        EXPECT_LT(botPx[2], 20u) << backendLabel;

        session.Stop();
    };

    if (Rendering::IDevice* vkDev = SharedHeadlessDevice())
        runOnDevice(vkDev, "Vulkan");

    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    if (auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
        metalDev && metalDev->Initialize(metalDesc) && metalDev->GetAPI() == Rendering::GraphicsAPI::Metal)
    {
        runOnDevice(metalDev.get(), "Metal");
        metalDev->Shutdown();
    }

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, ThreeJsSceneMirrorSyncsHierarchyTransformsBoundsAndTwoWayEdits)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() /
        ("lucia_threejs_mirror_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path mainPath = tempDir / "main.mjs";
    {
        FILE* f = std::fopen(mainPath.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128, false);
renderer.setClearColor(new THREE.Color(0x000000), 1.0);

const scene = new THREE.Scene();
scene.name = 'MainTestScene';

const hullGroup = new THREE.Group();
hullGroup.name = 'HullGroup';
hullGroup.position.set(2, 3, -5);
scene.add(hullGroup);

const hullGeo = new THREE.BoxGeometry(2, 4, 6);
const hullMat = new THREE.ShaderMaterial({
    vertexShader: `void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }`,
    fragmentShader: `void main() { gl_FragColor = vec4(0.0, 1.0, 0.0, 1.0); }`,
});
const hullMesh = new THREE.Mesh(hullGeo, hullMat);
hullMesh.name = 'HullMesh';
hullGroup.add(hullMesh);

const cam = new THREE.PerspectiveCamera(60, 1.0, 0.2, 250);
cam.name = 'MainCam';
cam.position.set(12, 3, 2);
cam.lookAt(12, 3, -5);
scene.add(cam);

const extraNodes = new THREE.Group();
extraNodes.name = 'ExtraNodes';
globalThis.__addMirrorNodes = () => {
    for (let i = 0; i < 80; ++i) {
        const node = new THREE.Object3D();
        node.name = `ExtraNode${i}`;
        node.position.set(i, 2, -3);
        extraNodes.add(node);
    }
    scene.add(extraNodes);
};
globalThis.__removeMirrorNodes = () => scene.remove(extraNodes);

globalThis.__mirrorProbe = () => ({
    worldX: hullGroup.matrixWorld.elements[12],
    groupX: hullGroup.position.x,
    groupY: hullGroup.position.y,
    groupZ: hullGroup.position.z,
});

renderer.setAnimationLoop(() => { throw Error('replaced callback ran'); });
renderer.setAnimationLoop(() => renderer.render(scene, cam));
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    Rendering::IDevice* dev = SharedHeadlessDevice();
    ASSERT_NE(dev, nullptr);

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = mainPath;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {1280, 720, 1.0, false};
    config.DeviceOverride = dev;
    config.AutoExecuteStandaloneWebGL = true;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_EQ(session.SceneMirror().OwnedEntityCount(), 4u);

    auto findByName = [&](std::string_view targetName) -> ECS::EntityHandle {
        ECS::EntityHandle found{};
        world.Query<ECS::Read<Components::Name>>().Each(
            [&](ECS::EntityHandle entity, const Components::Name& name) {
                if (name.View() == targetName)
                    found = entity;
            });
        return found;
    };

    const ECS::EntityHandle rootEnt = findByName("Three.js Scene");
    const ECS::EntityHandle groupEnt = findByName("HullGroup");
    const ECS::EntityHandle meshEnt = findByName("HullMesh");
    const ECS::EntityHandle camEnt = findByName("MainCam");
    ASSERT_TRUE(world.IsValid(rootEnt));
    ASSERT_TRUE(world.IsValid(groupEnt));
    ASSERT_TRUE(world.IsValid(meshEnt));
    ASSERT_TRUE(world.IsValid(camEnt));

    EXPECT_FALSE(world.HasComponent<Components::RuntimeOnlyEntity>(rootEnt));
    for (const ECS::EntityHandle childEnt : {groupEnt, meshEnt, camEnt})
    {
        const auto* rt = world.GetComponent<Components::RuntimeOnlyEntity>(childEnt);
        ASSERT_NE(rt, nullptr);
        EXPECT_TRUE(rt->Active);
        EXPECT_TRUE(rt->VisibleInHierarchy);
    }
    EXPECT_TRUE(session.WebGLBridge().HasInitialAppCamera());
    EXPECT_NEAR(session.WebGLBridge().InitialAppCamera().NearClip, 0.2f, 1e-4f);
    EXPECT_NEAR(session.WebGLBridge().InitialAppCamera().FarClip, 250.0f, 1e-2f);

    const auto* groupParent = world.GetComponent<Components::Parent>(groupEnt);
    const auto* meshParent = world.GetComponent<Components::Parent>(meshEnt);
    ASSERT_NE(groupParent, nullptr);
    ASSERT_NE(meshParent, nullptr);
    EXPECT_EQ(groupParent->Entity, rootEnt);
    EXPECT_EQ(meshParent->Entity, groupEnt);

    const auto* groupTf = world.GetComponent<Components::Transform>(groupEnt);
    ASSERT_NE(groupTf, nullptr);
    EXPECT_NEAR(groupTf->Position.X, 2.0, 1e-4);
    EXPECT_NEAR(groupTf->Position.Y, 3.0, 1e-4);
    EXPECT_NEAR(groupTf->Position.Z, 5.0, 1e-4); // Z reflected into Lucia LH

    const auto* meshBounds = world.GetComponent<Components::LocalBounds>(meshEnt);
    ASSERT_NE(meshBounds, nullptr);
    EXPECT_NEAR(meshBounds->Box.center.x, 0.0f, 1e-4f);
    EXPECT_NEAR(meshBounds->Box.center.y, 0.0f, 1e-4f);
    EXPECT_NEAR(meshBounds->Box.center.z, 0.0f, 1e-4f);
    EXPECT_NEAR(meshBounds->Box.halfExtents.x, 1.0f, 1e-4f);
    EXPECT_NEAR(meshBounds->Box.halfExtents.y, 2.0f, 1e-4f);
    EXPECT_NEAR(meshBounds->Box.halfExtents.z, 3.0f, 1e-4f);
    EXPECT_TRUE(session.SceneMirror().IsPickableEntity(meshEnt));

    const auto* ecsCam = world.GetComponent<Components::Camera>(camEnt);
    ASSERT_NE(ecsCam, nullptr);
    EXPECT_NEAR(ecsCam->FovY, 60.0f, 1e-3f);
    EXPECT_NEAR(ecsCam->NearZ, 0.2f, 1e-3f);
    EXPECT_NEAR(ecsCam->FarZ, 250.0f, 1e-3f);

    // Edit mirrored ECS entity position: cube moves from x=2 to x=12 directly in front of MainCam!
    auto* mutGroupTf = world.GetComponentForWrite<Components::Transform>(groupEnt);
    ASSERT_NE(mutGroupTf, nullptr);
    mutGroupTf->Position.X += 10.0;

    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    const auto mirrorStats = session.SceneMirror().GetLastSyncStats();
    EXPECT_GE(mirrorStats.SyncCount, 2u);
    EXPECT_GE(mirrorStats.TotalNodes, 3u);
    EXPECT_GE(mirrorStats.SkippedCleanNodes, 1u);

    const auto* tfAfter = world.GetComponent<Components::Transform>(groupEnt);
    ASSERT_NE(tfAfter, nullptr);
    EXPECT_NEAR(tfAfter->Position.X, 12.0, 1e-4);

    // JS rendered matrixWorld reflects x=12 without compounding, and center pixel shows GREEN HullMesh.
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "if (Math.abs(globalThis.__mirrorProbe().worldX - 12.0) > 1e-3 || "
        "Math.abs(globalThis.__mirrorProbe().groupX - 2.0) > 1e-3) throw new Error('Mirror edit mismatch');",
        "<verify-mirror>", error))
        << error;
    {
        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
        const size_t idx = (64u * outW + 64u) * 4u;
        EXPECT_GT(rgba[idx + 1], 200u); // visible green mesh centered at x=12
    }

    // Disabling the mirrored entity hides the mesh in the Three.js render pass.
    ECS::Entity(&world, meshEnt).SetEnabled(false);
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    EXPECT_FALSE(ECS::Entity(&world, meshEnt).IsEnabled());
    {
        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
        const size_t idx = (64u * outW + 64u) * 4u;
        EXPECT_LT(rgba[idx + 1], 20u); // hidden mesh reveals black clear
    }

    // Grow the scene past the initial packet capacity and then shrink it.
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("__addMirrorNodes();", "<grow-mirror>", error)) << error;
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    EXPECT_EQ(session.SceneMirror().OwnedEntityCount(), 85u);
    const auto extraParent = findByName("ExtraNodes");
    const auto lastExtra = findByName("ExtraNode79");
    ASSERT_TRUE(world.IsValid(extraParent));
    ASSERT_TRUE(world.IsValid(lastExtra));
    const auto* parent = world.GetComponent<Components::Parent>(lastExtra);
    const auto* transform = world.GetComponent<Components::Transform>(lastExtra);
    ASSERT_NE(parent, nullptr);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(parent->Entity, extraParent);
    EXPECT_NEAR(transform->Position.X, 79.0, 1e-4);
    EXPECT_NEAR(transform->Position.Z, 3.0, 1e-4);

    ASSERT_TRUE(session.JsRuntime().EvaluateScript("__removeMirrorNodes();", "<shrink-mirror>", error)) << error;
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    EXPECT_EQ(session.SceneMirror().OwnedEntityCount(), 4u);
    EXPECT_FALSE(world.IsValid(lastExtra));

    session.Stop();
    EXPECT_EQ(session.SceneMirror().OwnedEntityCount(), 0u);
    EXPECT_FALSE(world.IsValid(rootEnt));
    EXPECT_FALSE(world.IsValid(groupEnt));
    EXPECT_FALSE(world.IsValid(meshEnt));
    EXPECT_FALSE(world.IsValid(camEnt));

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, EditCameraOverrideRendersFromExternalLuciaCamera)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() /
        ("lucia_threejs_editcam_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path mainPath = tempDir / "main.mjs";
    {
        FILE* f = std::fopen(mainPath.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128, false);
renderer.setClearColor(new THREE.Color(0x0000ff), 1.0);

const scene = new THREE.Scene();
const cube = new THREE.Mesh(
    new THREE.BoxGeometry(8, 8, 8),
    new THREE.ShaderMaterial({
        vertexShader: `void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }`,
        fragmentShader: `void main() { gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0); }`,
    })
);
cube.position.set(0, 0, -5);
scene.add(cube);

const cam = new THREE.PerspectiveCamera(60, 1.0, 0.1, 100.0);
cam.position.set(0, 0, 5);
cam.lookAt(0, 0, -5);
scene.add(cam);

function animate() {
    requestAnimationFrame(animate);
    renderer.render(scene, cam);
}
animate();
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    Rendering::IDevice* dev = SharedHeadlessDevice();
    ASSERT_NE(dev, nullptr);

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = mainPath;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {1280, 720, 1.0, false};
    config.DeviceOverride = dev;
    config.AutoExecuteStandaloneWebGL = true;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.WebGLBridge().HasInitialAppCamera());

    auto centerPx = [&]() -> std::array<uint8_t, 4> {
        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        if (!session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error) || outW != 128u || outH != 128u)
            return {0, 0, 0, 0};
        const size_t idx = (64u * outW + 64u) * 4u;
        return {rgba[idx], rgba[idx + 1], rgba[idx + 2], rgba[idx + 3]};
    };

    // Frame 0 uses app camera looking at red cube (-Z) -> center pixel must be bright RED.
    const auto appPx = centerPx();
    EXPECT_GT(appPx[0], 200u);
    EXPECT_LT(appPx[2], 30u);

    // Override camera to look in +Z (away from cube): center pixel must become clear BLUE.
    EditCameraOverride ov{};
    ov.Enabled = true;
    // Rotate 180 degrees around Y: right = (-1,0,0), up = (0,1,0), back = (0,0,-1), eye = (0,0,5).
    ov.ViewMatrix[0] = -1.0f;
    ov.ViewMatrix[5] = 1.0f;
    ov.ViewMatrix[10] = -1.0f;
    ov.ViewMatrix[14] = 5.0f;
    ov.ViewMatrix[15] = 1.0f;
    ov.CameraPosition[2] = 5.0f;
    ov.CameraPosition[3] = 1.0f;
    const float tanHalf = std::tan(60.0f * 0.5f * 3.14159265f / 180.0f);
    const float n = 0.1f;
    const float f = 100.0f;
    std::fill(std::begin(ov.ProjectionMatrix), std::end(ov.ProjectionMatrix), 0.0f);
    ov.ProjectionMatrix[0] = 1.0f / tanHalf;
    ov.ProjectionMatrix[5] = 1.0f / tanHalf;
    ov.ProjectionMatrix[10] = -(f + n) / (f - n);
    ov.ProjectionMatrix[11] = -1.0f;
    ov.ProjectionMatrix[14] = -(2.0f * f * n) / (f - n);

    session.WebGLBridge().SetEditCameraOverride(ov);
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;

    const auto editPx = centerPx();
    EXPECT_LT(editPx[0], 30u);
    EXPECT_GT(editPx[2], 200u);

    // Clearing override restores app camera looking back at the red cube.
    session.WebGLBridge().ClearEditCameraOverride();
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;

    const auto restoredPx = centerPx();
    EXPECT_GT(restoredPx[0], 200u);
    EXPECT_LT(restoredPx[2], 30u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, ThreeJsSceneEditsPersistAcrossSceneSaveAndReload)
{
    RegisterThreeJsSceneComponentAndSchema();

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() /
        ("lucia_threejs_persist_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path mainPath = tempDir / "main.mjs";
    const std::filesystem::path scenePath = tempDir / "SavedThreeJs.scene";
    {
        FILE* f = std::fopen(mainPath.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128, false);
renderer.setClearColor(new THREE.Color(0x000000), 1.0);

const scene = new THREE.Scene();
const hullGroup = new THREE.Group();
hullGroup.name = 'HullGroup';
hullGroup.position.set(2, 0, 0);
scene.add(hullGroup);

const hullMesh = new THREE.Mesh(
    new THREE.BoxGeometry(2, 2, 2),
    new THREE.ShaderMaterial({
        vertexShader: `void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }`,
        fragmentShader: `void main() { gl_FragColor = vec4(0.0, 1.0, 0.0, 1.0); }`,
    })
);
hullMesh.name = 'HullMesh';
hullGroup.add(hullMesh);

const extraMesh = new THREE.Mesh(
    new THREE.BoxGeometry(2, 2, 2),
    new THREE.ShaderMaterial({
        vertexShader: `void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }`,
        fragmentShader: `void main() { gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0); }`,
    })
);
extraMesh.name = 'ExtraMesh';
extraMesh.position.set(12, 0, 0);
scene.add(extraMesh);

const cam = new THREE.PerspectiveCamera(60, 1.0, 0.1, 100.0);
cam.name = 'MainCam';
cam.position.set(12, 0, 5);
cam.lookAt(12, 0, 0);
scene.add(cam);

globalThis.__persistProbe = () => ({
    worldX: hullMesh.matrixWorld.elements[12],
    hullVisible: hullMesh.visible,
    extraVisible: extraMesh.visible,
});

function animate() {
    requestAnimationFrame(animate);
    renderer.render(scene, cam);
}
animate();
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    Rendering::IDevice* dev = SharedHeadlessDevice();
    ASSERT_NE(dev, nullptr);

    // 1. Author worldA with "Three.js Scene" root carrying Components::ThreeJsScene
    ECS::World worldA;
    const ECS::EntityHandle rootA = worldA.CreateEntity();
    ASSERT_TRUE(worldA.IsValid(rootA));
    worldA.AddComponentImmediate(rootA, Components::Transform{});
    worldA.AddComponentImmediate(rootA, Components::Name{Components::MakeName("Three.js Scene")});
    Components::ThreeJsScene sceneCompA{};
    SetEntryScript(sceneCompA, mainPath.string());
    sceneCompA.AutoStart = true;
    worldA.AddComponentImmediate(rootA, sceneCompA);

    ThreeJsSessionConfig configA;
    configA.EntryScript = mainPath;
    configA.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    configA.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    configA.ProjectRoot = tempDir;
    configA.ShaderCacheRoot = tempDir / "shader-cache-a";
    configA.Viewport = {128, 128, 1.0, false};
    configA.DeviceOverride = dev;
    configA.AutoExecuteStandaloneWebGL = true;
    configA.MirrorRootEntity = rootA;

    ThreeJsSession sessionA;
    std::string error;
    ASSERT_TRUE(sessionA.Start(configA, worldA, nullptr, nullptr, error)) << error;

    auto findByName = [](ECS::World& w, std::string_view targetName) -> ECS::EntityHandle {
        ECS::EntityHandle found{};
        w.Query<ECS::Read<Components::Name>>().IncludeDisabled().Each(
            [&](ECS::EntityHandle entity, const Components::Name& name) {
                if (name.View() == targetName)
                    found = entity;
            });
        return found;
    };

    const ECS::EntityHandle groupA = findByName(worldA, "HullGroup");
    const ECS::EntityHandle meshA = findByName(worldA, "HullMesh");
    const ECS::EntityHandle extraA = findByName(worldA, "ExtraMesh");
    ASSERT_TRUE(worldA.IsValid(groupA));
    ASSERT_TRUE(worldA.IsValid(meshA));
    ASSERT_TRUE(worldA.IsValid(extraA));

    EXPECT_FALSE(worldA.HasComponent<Components::RuntimeOnlyEntity>(rootA));
    for (const ECS::EntityHandle ch : {groupA, meshA, extraA})
    {
        const auto* rt = worldA.GetComponent<Components::RuntimeOnlyEntity>(ch);
        ASSERT_NE(rt, nullptr);
        EXPECT_TRUE(rt->VisibleInHierarchy);
    }

    // Move HullGroup (2 -> 12), hide HullMesh, and delete ExtraMesh.
    auto* tfGroupA = worldA.GetComponentForWrite<Components::Transform>(groupA);
    ASSERT_NE(tfGroupA, nullptr);
    tfGroupA->Position.X += 10.0;
    ECS::Entity(&worldA, meshA).SetEnabled(false);
    worldA.DestroyEntityImmediate(extraA);

    ASSERT_TRUE(sessionA.Tick(1.0f / 60.0f, error)) << error;
    ASSERT_TRUE(sessionA.Tick(1.0f / 60.0f, error)) << error;

    const auto* savedCompA = worldA.GetComponent<Components::ThreeJsScene>(rootA);
    ASSERT_NE(savedCompA, nullptr);
    EXPECT_EQ(GetOverrideCount(*savedCompA), 3u);

    // Save worldA to .scene and verify proxy entities are NOT serialized into the file.
    Scene::SceneWriteOptions writeOpts{};
    writeOpts.ensureSceneEntityTags = true;
    const Scene::SceneIOResult writeRes = Scene::WriteSceneFile(worldA, scenePath, writeOpts);
    ASSERT_TRUE(static_cast<bool>(writeRes)) << (writeRes.Error ? writeRes.Error->message : "unknown save error");

    std::ifstream inScene(scenePath);
    ASSERT_TRUE(inScene.is_open());
    std::stringstream ss;
    ss << inScene.rdbuf();
    const std::string sceneText = ss.str();
    EXPECT_NE(sceneText.find("ThreeJsScene.entryScript"), std::string::npos);
    EXPECT_NE(sceneText.find("ThreeJsScene.overrides.count = 3"), std::string::npos);
    EXPECT_NE(sceneText.find("Name.value = \"Three.js Scene\""), std::string::npos);
    EXPECT_EQ(sceneText.find("Name.value = \"HullGroup\""), std::string::npos);
    EXPECT_EQ(sceneText.find("Name.value = \"HullMesh\""), std::string::npos);
    EXPECT_EQ(sceneText.find("Name.value = \"ExtraMesh\""), std::string::npos);
    EXPECT_EQ(sceneText.find("Name.value = \"MainCam\""), std::string::npos);

    sessionA.Stop();
    EXPECT_TRUE(worldA.IsValid(rootA)); // Authored root survives mirror Shutdown()

    // 2. Load SavedThreeJs.scene into brand-new worldB and verify authored root + overrides restored cleanly.
    ECS::World worldB;
    const Scene::SceneInstantiateResult readRes = Scene::ReadSceneInto(worldB, scenePath);
    ASSERT_TRUE(static_cast<bool>(readRes)) << (readRes.Error ? readRes.Error->message : "unknown read error");

    const ECS::EntityHandle rootB = findByName(worldB, "Three.js Scene");
    ASSERT_TRUE(worldB.IsValid(rootB));
    EXPECT_FALSE(worldB.HasComponent<Components::RuntimeOnlyEntity>(rootB));
    EXPECT_FALSE(worldB.IsValid(findByName(worldB, "HullGroup")));
    EXPECT_FALSE(worldB.IsValid(findByName(worldB, "HullMesh")));

    const auto* loadedCompB = worldB.GetComponent<Components::ThreeJsScene>(rootB);
    ASSERT_NE(loadedCompB, nullptr);
    EXPECT_EQ(GetEntryScript(*loadedCompB), mainPath.string());
    EXPECT_TRUE(loadedCompB->AutoStart);
    EXPECT_EQ(GetOverrideCount(*loadedCompB), 3u);

    // 3. Boot sessionB against loaded rootB: overrides replay immediately with zero 1-frame flash.
    ThreeJsSessionConfig configB = configA;
    configB.ShaderCacheRoot = tempDir / "shader-cache-b";
    configB.MirrorRootEntity = rootB;

    ThreeJsSession sessionB;
    ASSERT_TRUE(sessionB.Start(configB, worldB, nullptr, nullptr, error)) << error;

    const ECS::EntityHandle groupB = findByName(worldB, "HullGroup");
    const ECS::EntityHandle meshB = findByName(worldB, "HullMesh");
    const ECS::EntityHandle extraB = findByName(worldB, "ExtraMesh");
    ASSERT_TRUE(worldB.IsValid(groupB));
    ASSERT_TRUE(worldB.IsValid(meshB));
    EXPECT_FALSE(worldB.IsValid(extraB)); // Deleted node stays deleted across save/load!

    const auto* tfGroupB = worldB.GetComponent<Components::Transform>(groupB);
    ASSERT_NE(tfGroupB, nullptr);
    EXPECT_NEAR(tfGroupB->Position.X, 12.0, 1e-3);
    EXPECT_FALSE(ECS::Entity(&worldB, meshB).IsEnabled()); // Visibility override preserved!

    ASSERT_TRUE(sessionB.JsRuntime().EvaluateScript(
        "const p = globalThis.__persistProbe(); "
        "if (Math.abs(p.worldX - 12.0) > 1e-3) throw new Error('Expected worldX=12, got ' + p.worldX);",
        "<verify-persist>", error))
        << error;

    // Both HullMesh (hidden) and ExtraMesh (deleted) stay absent -> center pixel stays black.
    {
        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(sessionB.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
        const size_t idx = (64u * outW + 64u) * 4u;
        EXPECT_LT(rgba[idx + 0], 20u);
        EXPECT_LT(rgba[idx + 1], 20u);
    }

    // Re-enabling HullMesh makes the moved GREEN box at X=12 appear centered in front of MainCam!
    ECS::Entity(&worldB, meshB).SetEnabled(true);
    ASSERT_TRUE(sessionB.Tick(1.0f / 60.0f, error)) << error;
    {
        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(sessionB.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
        const size_t idx = (64u * outW + 64u) * 4u;
        EXPECT_GT(rgba[idx + 1], 200u);
    }

    sessionB.Stop();
    EXPECT_TRUE(worldB.IsValid(rootB));
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, VirtualClockPauseFreezesAnimationAndResumesWithoutJump)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() /
        ("lucia_threejs_clockpause_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path mainPath = tempDir / "main.mjs";
    {
        FILE* f = std::fopen(mainPath.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(64, 64, false);

const scene = new THREE.Scene();
const box = new THREE.Mesh(
    new THREE.BoxGeometry(1, 1, 1),
    new THREE.ShaderMaterial({
        vertexShader: `void main() { gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }`,
        fragmentShader: `void main() { gl_FragColor = vec4(1.0); }`,
    })
);
box.name = 'AnimatedBox';
scene.add(box);

const cam = new THREE.PerspectiveCamera(60, 1.0, 0.1, 100.0);
cam.name = 'MainCam';
cam.position.set(0, 0, 5);
scene.add(cam);

const clock = new THREE.Clock();
let simTime = 0;
let lastMs = 0;

globalThis.__clockProbe = () => ({
    simTime,
    elapsed: clock.getElapsedTime(),
    rotY: box.rotation.y,
    worldX: box.matrixWorld.elements[12],
});

function animate(ms) {
    const first = lastMs === 0;
    const delta = first ? 1 / 60 : Math.max(0, (ms - lastMs) * 0.001);
    lastMs = ms;
    const dt = clock.getDelta();
    simTime += delta + dt * 0.0;
    box.rotation.y = simTime;
    box.position.x = simTime;
    renderer.render(scene, cam);
    requestAnimationFrame(animate);
}
requestAnimationFrame(animate);
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    Rendering::IDevice* dev = SharedHeadlessDevice();
    ASSERT_NE(dev, nullptr);

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = mainPath;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, false};
    config.DeviceOverride = dev;
    config.AutoExecuteStandaloneWebGL = true;
    config.StartPaused = true;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().ClockPaused);
    EXPECT_GE(session.GetStatus().FrameCount, 1u);

    auto readProbe = [&](double& outSim, double& outElapsed, double& outRotY, double& outWorldX) {
        ASSERT_TRUE(session.JsRuntime().EvaluateScript(
            "globalThis.__cp = globalThis.__clockProbe();", "<probe>", error))
            << error;
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue cp = JS_GetPropertyStr(ctx, g, "__cp");
        auto getF = [&](const char* key) {
            JSValue v = JS_GetPropertyStr(ctx, cp, key);
            double d = 0.0;
            JS_ToFloat64(ctx, &d, v);
            JS_FreeValue(ctx, v);
            return d;
        };
        outSim = getF("simTime");
        outElapsed = getF("elapsed");
        outRotY = getF("rotY");
        outWorldX = getF("worldX");
        JS_FreeValue(ctx, cp);
        JS_FreeValue(ctx, g);
    };

    double initSim = 0.0, initElapsed = 0.0, initRotY = 0.0, initWorldX = 0.0;
    readProbe(initSim, initElapsed, initRotY, initWorldX);

    // Tick 5 times while paused with real wall-time delays: animation must stay frozen.
    for (int i = 0; i < 5; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        ASSERT_TRUE(session.Tick(0.0f, error)) << error;
    }
    double pSim = 0.0, pElapsed = 0.0, pRotY = 0.0, pWorldX = 0.0;
    readProbe(pSim, pElapsed, pRotY, pWorldX);
    EXPECT_DOUBLE_EQ(pSim, initSim);
    EXPECT_DOUBLE_EQ(pElapsed, initElapsed);
    EXPECT_DOUBLE_EQ(pRotY, initRotY);

    // Mirror edits still apply live while virtual clock is frozen!
    ECS::EntityHandle boxEnt{};
    world.Query<ECS::Read<Components::Name>>().Each([&](ECS::EntityHandle e, const Components::Name& name) {
        if (name.View() == "AnimatedBox")
            boxEnt = e;
    });
    ASSERT_TRUE(world.IsValid(boxEnt));
    auto* boxTf = world.GetComponentForWrite<Components::Transform>(boxEnt);
    ASSERT_NE(boxTf, nullptr);
    boxTf->Position.X += 5.0;
    ASSERT_TRUE(session.Tick(0.0f, error)) << error;
    readProbe(pSim, pElapsed, pRotY, pWorldX);
    EXPECT_NEAR(pWorldX, initWorldX + 5.0, 1e-3);
    EXPECT_DOUBLE_EQ(pSim, initSim);

    // Unpause (Play): animation advances smoothly without jumping over the ~90ms paused wall time!
    session.Shims().SetClockPaused(false);
    EXPECT_FALSE(session.GetStatus().ClockPaused);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    ASSERT_TRUE(session.Tick(1.0f / 60.0f, error)) << error;
    double runSim = 0.0, runElapsed = 0.0, runRotY = 0.0, runWorldX = 0.0;
    readProbe(runSim, runElapsed, runRotY, runWorldX);
    EXPECT_GT(runSim, initSim + 0.015);
    EXPECT_LT(runSim, initSim + 0.25); // no jump across paused wall time
    EXPECT_GT(runElapsed, initElapsed + 0.015);

    // Re-pause (Pause button): settle one frame at T_pause, then verify subsequent ticks stay frozen cleanly.
    session.Shims().SetClockPaused(true);
    EXPECT_TRUE(session.GetStatus().ClockPaused);
    ASSERT_TRUE(session.Tick(0.0f, error)) << error;
    readProbe(initSim, initElapsed, initRotY, initWorldX);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    ASSERT_TRUE(session.Tick(0.0f, error)) << error;
    readProbe(pSim, pElapsed, pRotY, pWorldX);
    EXPECT_DOUBLE_EQ(pSim, initSim);
    EXPECT_DOUBLE_EQ(pElapsed, initElapsed);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGLReversedZResolvesThinLayerSeparationAndAnisotropy)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless IDevice unavailable";
    if (!Rendering::ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "ShaderCompileService compiler unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_reversed_z_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "reversed_z.mjs";
    {
        FILE* f = std::fopen(entryJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128, false);

// 1. Depth-only shadow target (PerspectiveCamera near=1, far=11 -> quad at z=-5 writes Forward-Z ~0.88)
const depthTex = new THREE.DepthTexture(64, 64);
depthTex.minFilter = depthTex.magFilter = THREE.NearestFilter;
const depthRt = new THREE.WebGLRenderTarget(64, 64, { depthTexture: depthTex });
const depthCam = new THREE.PerspectiveCamera(60, 1.0, 1.0, 11.0);
depthCam.position.set(0, 0, 0);
const depthScene = new THREE.Scene();
const depthQuad = new THREE.Mesh(
    new THREE.PlaneGeometry(40, 40),
    new THREE.MeshDepthMaterial()
);
depthQuad.position.set(0, 0, -5.0);
depthScene.add(depthQuad);

// 2. Repeating texture with anisotropy = 4 to exercise ConfigureTexture/ResolveSampler anisotropy wiring
const texData = new Uint8Array([
    255, 255, 255, 255,  64, 64, 64, 255,
    64, 64, 64, 255,     255, 255, 255, 255,
]);
const anisoTex = new THREE.DataTexture(texData, 2, 2, THREE.RGBAFormat);
anisoTex.wrapS = anisoTex.wrapT = THREE.RepeatWrapping;
anisoTex.minFilter = THREE.LinearMipmapLinearFilter;
anisoTex.magFilter = THREE.LinearFilter;
anisoTex.generateMipmaps = true;
anisoTex.anisotropy = 4;
anisoTex.needsUpdate = true;

// 3. Main PerspectiveCamera matching storm-passage (near=0.11, far=1900)
const cam = new THREE.PerspectiveCamera(44, 1.0, 0.11, 1900.0);
cam.position.set(0, 0, 0);
const mainScene = new THREE.Scene();

const frontMat = new THREE.ShaderMaterial({
    uniforms: {
        uDepth: { value: depthTex },
        uTex: { value: anisoTex },
    },
    vertexShader: `
        varying vec2 vUv;
        void main() {
            vUv = uv;
            gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
        }
    `,
    fragmentShader: `
        uniform sampler2D uDepth;
        uniform sampler2D uTex;
        varying vec2 vUv;
        void main() {
            float d = texture2D(uDepth, vec2(0.5, 0.5)).r;
            float t = texture2D(uTex, vUv * 4.0).r;
            gl_FragColor = vec4(0.0, 0.85 + 0.1 * t, d, 1.0);
        }
    `,
});
const backMat = new THREE.ShaderMaterial({
    vertexShader: `
        void main() {
            gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
        }
    `,
    fragmentShader: `
        void main() {
            gl_FragColor = vec4(1.0, 0.0, 0.0, 1.0);
        }
    `,
});

const frontQuad = new THREE.Mesh(new THREE.PlaneGeometry(300, 300), frontMat);
frontQuad.position.set(0, 0, -220.000);
frontQuad.renderOrder = 0;

// 7 mm behind frontQuad (matching storm-passage cabin.ts glass vs rubber separation), drawn AFTER frontQuad
const backQuad = new THREE.Mesh(new THREE.PlaneGeometry(300, 300), backMat);
backQuad.position.set(0, 0, -220.007);
backQuad.renderOrder = 1;

mainScene.add(frontQuad);
mainScene.add(backQuad);

renderer.setRenderTarget(depthRt);
renderer.render(depthScene, depthCam);
renderer.setRenderTarget(null);
renderer.render(mainScene, cam);
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport.Width = 128;
    config.Viewport.Height = 128;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().LastError.empty()) << session.GetStatus().LastError;

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);
    ASSERT_EQ(rgba.size(), static_cast<size_t>(128 * 128 * 4));

    // Center pixel must come from frontQuad (green + Forward-Z depth in B ~ 0.88*255), NEVER backQuad (red).
    const size_t centerIdx = (64u * 128u + 64u) * 4u;
    EXPECT_LT(rgba[centerIdx + 0], 20u);
    EXPECT_GT(rgba[centerIdx + 1], 200u);
    EXPECT_GT(rgba[centerIdx + 2], 195u);
    EXPECT_LT(rgba[centerIdx + 2], 245u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGLColorPlusDepthAndMrtRenderTargets)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_mrt_depth_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.mjs";
    {
        FILE* f = std::fopen(entryJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        static constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128);

// Part A: Simultaneous color + depthTexture render target
const sceneA = new THREE.Scene();
const camA = new THREE.PerspectiveCamera(60, 1, 0.5, 20);
camA.position.z = 4;
camA.updateMatrixWorld();

const quadMatA = new THREE.ShaderMaterial({
    vertexShader: `
        varying vec2 vUv;
        void main() {
            vUv = uv;
            gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
        }
    `,
    fragmentShader: `
        void main() {
            gl_FragColor = vec4(0.95, 0.1, 0.1, 1.0);
        }
    `,
});
const meshA = new THREE.Mesh(new THREE.PlaneGeometry(6, 6), quadMatA);
sceneA.add(meshA);

const rtColorDepth = new THREE.WebGLRenderTarget(128, 128, {
    depthBuffer: true,
});
rtColorDepth.depthTexture = new THREE.DepthTexture(128, 128);

// Part B: 2-attachment MRT render target using gl_FragData[0..1]
const mrtScene = new THREE.Scene();
const mrtCam = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
mrtCam.position.z = 1;
const mrtMat = new THREE.ShaderMaterial({
    vertexShader: `
        void main() {
            gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
        }
    `,
    fragmentShader: `
        void main() {
            gl_FragData[0] = vec4(0.9, 0.05, 0.05, 1.0);
            gl_FragData[1] = vec4(0.05, 0.1, 0.92, 1.0);
        }
    `,
});
mrtScene.add(new THREE.Mesh(new THREE.PlaneGeometry(2, 2), mrtMat));

const rtMrt = new THREE.WebGLRenderTarget(128, 128, {
    count: 2,
    depthBuffer: false,
});

// Composite pass sampling rtColorDepth (color.r + depth.r) on left half,
// and rtMrt (textures[0].r + textures[1].b) on right half.
const compScene = new THREE.Scene();
const compMat = new THREE.ShaderMaterial({
    uniforms: {
        tCdColor: { value: rtColorDepth.texture },
        tCdDepth: { value: rtColorDepth.depthTexture },
        tMrt0: { value: rtMrt.textures[0] },
        tMrt1: { value: rtMrt.textures[1] },
    },
    vertexShader: `
        varying vec2 vUv;
        void main() {
            vUv = uv;
            gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
        }
    `,
    fragmentShader: `
        uniform sampler2D tCdColor;
        uniform sampler2D tCdDepth;
        uniform sampler2D tMrt0;
        uniform sampler2D tMrt1;
        varying vec2 vUv;
        void main() {
            if (vUv.x < 0.5) {
                float r = texture2D(tCdColor, vUv).r;
                float d = texture2D(tCdDepth, vUv).r;
                gl_FragColor = vec4(r, 0.0, d, 1.0);
            } else {
                float m0 = texture2D(tMrt0, vUv).r;
                float m1 = texture2D(tMrt1, vUv).b;
                gl_FragColor = vec4(m0, m1, 0.0, 1.0);
            }
        }
    `,
});
compScene.add(new THREE.Mesh(new THREE.PlaneGeometry(2, 2), compMat));

globalThis.__render = () => {
    renderer.setRenderTarget(rtColorDepth);
    renderer.render(sceneA, camA);
    renderer.setRenderTarget(rtMrt);
    renderer.render(mrtScene, mrtCam);
    renderer.setRenderTarget(null);
    renderer.render(compScene, mrtCam);
};
globalThis.__render();
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport.Width = 128;
    config.Viewport.Height = 128;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().LastError.empty()) << session.GetStatus().LastError;

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    // Left half: simultaneous color R (~0.95) and non-trivial Forward-Z depth in B
    const size_t leftIdx = (64u * 128u + 32u) * 4u;
    EXPECT_GT(rgba[leftIdx + 0], 210u);
    EXPECT_LT(rgba[leftIdx + 1], 20u);
    EXPECT_GT(rgba[leftIdx + 2], 40u);
    EXPECT_LT(rgba[leftIdx + 2], 250u);

    // Right half: MRT attachment 0 (.r in R) + MRT attachment 1 (.b in G)
    const size_t rightIdx = (64u * 128u + 96u) * 4u;
    EXPECT_GT(rgba[rightIdx + 0], 200u);
    EXPECT_GT(rgba[rightIdx + 1], 200u);
    EXPECT_LT(rgba[rightIdx + 2], 20u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGLMotionBlurPassBlursMovingCameraPreservesStatic)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_motion_blur_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.mjs";
    {
        FILE* f = std::fopen(entryJs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        static constexpr const char* kScript = R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: false });
renderer.setSize(128, 128);
renderer.setClearColor(0x000000, 1.0);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(60, 1, 0.5, 50);
camera.position.set(0, 0, 5);
camera.updateMatrixWorld();

const whiteQuad = new THREE.Mesh(
    new THREE.PlaneGeometry(1.2, 6.0),
    new THREE.MeshBasicMaterial({ color: 0xffffff })
);
scene.add(whiteQuad);

globalThis.__cam = camera;
globalThis.__render = () => {
    camera.updateMatrixWorld();
    renderer.render(scene, camera);
};
globalThis.__render();
)JS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport.Width = 128;
    config.Viewport.Height = 128;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    WebGLMotionBlurSettings mb{};
    mb.Enabled = true;
    mb.Intensity = 1.0f;
    mb.MaxVelocityPixels = 32.0f;
    mb.SampleCount = 12;
    mb.VelocityThreshold = 0.5f;
    mb.DepthWeight = 0.0f;
    session.WebGLRenderer().SetMotionBlurSettings(mb);

    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().LastError.empty()) << session.GetStatus().LastError;

    // Frame 1 at identical static camera pose -> zero velocity, edges must remain sharp
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("globalThis.__render();", "<mb-static>", error)) << error;
    ASSERT_TRUE(session.WebGLRenderer().ExecuteStandalone(error)) << error;

    std::vector<uint8_t> staticRgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(staticRgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    int staticIntermediateCount = 0;
    for (uint32_t x = 0; x < 128u; ++x)
    {
        const uint8_t r = staticRgba[(64u * 128u + x) * 4u];
        if (r > 15u && r < 240u)
            ++staticIntermediateCount;
    }
    EXPECT_LE(staticIntermediateCount, 2) << "static camera should not introduce motion blur";

    // Frame 2 with camera shifted horizontally -> velocity present across edge, creating intermediate blur pixels
    ASSERT_TRUE(
        session.JsRuntime().EvaluateScript("globalThis.__cam.position.x = 0.6; globalThis.__render();", "<mb-move>",
                                           error))
        << error;
    ASSERT_TRUE(session.WebGLRenderer().ExecuteStandalone(error)) << error;

    std::vector<uint8_t> movedRgba;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(movedRgba, outW, outH, error)) << error;

    int movedIntermediateCount = 0;
    for (uint32_t x = 0; x < 128u; ++x)
    {
        const uint8_t r = movedRgba[(64u * 128u + x) * 4u];
        if (r > 15u && r < 240u)
            ++movedIntermediateCount;
    }
    EXPECT_GT(movedIntermediateCount, staticIntermediateCount + 2)
        << "moving camera must blur the high-contrast edge";

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, ThreeRtPathAndWebGpuSamplesRunNatively)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_threert_ts_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryTs = tempDir / "scene.ts";
    {
        FILE* f = std::fopen(entryTs.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        static constexpr const char* kScript = R"TS(
import type { Scene } from 'three';
import * as THREE from '@threert/three';
import { getCanvas, setupScene } from '@threert/scene';
import { WebGPURenderer, MeshBasicNodeMaterial } from 'three/webgpu';
import { color, float, pass } from 'three/tsl';

interface RenderOpts {
    hex: number;
    useAlpha?: boolean;
}

type ColorCode = number;

function pickHex(opts: RenderOpts, fallback: number = 0x11cc44): ColorCode {
    return (opts.hex ? opts.hex : fallback) as number;
}

const canvas = getCanvas();
const ctx2d = document.createElement('canvas').getContext('2d');
if (ctx2d) {
    ctx2d.fillStyle = '#00ff44';
    ctx2d.fillRect(0, 0, 16, 16);
}

const renderer = new WebGPURenderer({ canvas });
const scene: Scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);
camera.position.z = 2;

const tint: ColorCode = pickHex({ hex: 0x22dd55 });
const mat = new MeshBasicNodeMaterial({ colorNode: color(tint) });
const mesh = new THREE.Mesh(new THREE.PlaneGeometry(4, 4), mat);
scene.add(mesh);

const _p = pass(scene, camera);
const _f = float(1.0).mul(0.5);
void setupScene;
void _p;
void _f;

(async () => {
    await renderer.init();
    await renderer.renderAsync(scene, camera);
    if (typeof __native !== 'undefined' && __native.sys && typeof __native.sys.exit === 'function') {
        __native.sys.exit(42);
    }
})();
)TS";
        std::fwrite(kScript, 1, std::strlen(kScript), f);
        std::fclose(f);
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryTs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport.Width = 128;
    config.Viewport.Height = 128;
    config.Viewport.EnableHardwareAudio = false;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().LastError.empty()) << session.GetStatus().LastError;

    // Drain microtasks to finish async `await renderer.init(); await renderer.renderAsync(...)`
    ASSERT_TRUE(session.Tick(0.016f, error)) << error;

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    const size_t centerIdx = (64u * 128u + 64u) * 4u;
    EXPECT_GT(rgba[centerIdx + 1], 170u);
    EXPECT_LT(rgba[centerIdx + 0], 80u);

    EXPECT_TRUE(session.JsRuntime().EvaluateScript(
        "if (globalThis.__threertExitCode !== 42) throw new Error('exit code mismatch: ' + globalThis.__threertExitCode);",
        "<check-threert-exit>", error))
        << error;

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, PlatformShimsWebpDecodeWorkerAndAudioWorklet)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_phase3_shims_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    // 4x4 lossless VP8L WebP: top 2 rows pure red (255,0,0,255), bottom 2 rows pure blue (0,0,255,255).
    static constexpr uint8_t kWebp4x4[] = {
        0x52, 0x49, 0x46, 0x46, 0x1e, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50, 0x56,
        0x50, 0x38, 0x4c, 0x12, 0x00, 0x00, 0x00, 0x2f, 0x03, 0xc0, 0x00, 0x00, 0x0f,
        0x10, 0xf3, 0xbf, 0xff, 0xf3, 0x1f, 0x0e, 0xe6, 0x21, 0xa2, 0xff, 0x31,
    };
    {
        std::ofstream wf(tempDir / "test.webp", std::ios::binary | std::ios::trunc);
        wf.write(reinterpret_cast<const char*>(kWebp4x4), sizeof(kWebp4x4));
        std::ofstream worker(tempDir / "square_worker.js", std::ios::binary | std::ios::trunc);
        worker << R"JS(
self.onmessage = function(ev) {
    const arr = ev.data.values;
    const out = new Float32Array(arr.length);
    for (let i = 0; i < arr.length; ++i) out[i] = arr[i] * arr[i];
    self.postMessage({ squared: out });
};
)JS";
        std::ofstream worklet(tempDir / "tone_worklet.js", std::ios::binary | std::ios::trunc);
        worklet << R"JS(
class ToneGenProcessor extends AudioWorkletProcessor {
    process(_inputs, outputs) {
        const L = outputs[0][0];
        const R = outputs[0][1];
        for (let i = 0; i < L.length; ++i) {
            L[i] = 0.5;
            R[i] = -0.5;
        }
        return true;
    }
}
registerProcessor('tone-gen', ToneGenProcessor);
)JS";
    }

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
globalThis.__phase3Result = { webpOk: false, readerOk: false, workerOk: false, topRed: 0, botBlue: 0 };

(async () => {
    // 1. WebP decode via Image + Apple ImageIO + orientation check
    await new Promise((resolve, reject) => {
        const img = new Image();
        img.onload = () => {
            globalThis.__phase3Result.topRed = img.__luciaRgba[0];
            const lastRowIdx = (3 * 4) * 4;
            globalThis.__phase3Result.botBlue = img.__luciaRgba[lastRowIdx + 2];
            globalThis.__phase3Result.webpOk =
                img.width === 4 && img.height === 4 &&
                img.__luciaRgba[0] > 220 && img.__luciaRgba[2] < 30 &&
                img.__luciaRgba[lastRowIdx + 2] > 220 && img.__luciaRgba[lastRowIdx + 0] < 30;
            resolve();
        };
        img.onerror = () => reject(new Error('webp Image.onload failed'));
        img.src = 'test.webp';
    });

    // 2. fetch + Response.body.getReader()
    const resp = await fetch('test.webp');
    const reader = resp.body.getReader();
    let totalBytes = 0;
    while (true) {
        const chunk = await reader.read();
        if (chunk.done) break;
        totalBytes += chunk.value.byteLength;
    }
    globalThis.__phase3Result.readerOk = resp.ok && totalBytes === 38 && resp.headers.get('content-type') === 'image/webp';

    // 2b. DOM innerHTML fragment parsing, dataset kebab-to-camelCase, descendant querySelector
    const panel = document.createElement('div');
    panel.id = 'panel';
    panel.innerHTML = '<button data-rex-bytes="24899632"><i></i>Rainforest</button><div class="hero"><img src="test.webp" /></div>';
    document.body.appendChild(panel);
    const btn = panel.firstElementChild;
    btn.firstChild.style.background = '#224466';
    const queriedImg = document.querySelector('#panel img');
    globalThis.__phase3Result.domOk =
        btn.firstChild.tagName === 'I' &&
        btn.firstChild.style.background === '#224466' &&
        btn.lastChild.textContent === 'Rainforest' &&
        btn.dataset.rexBytes === '24899632' &&
        btn.getAttribute('data-rex-bytes') === '24899632' &&
        queriedImg !== null && queriedImg.tagName === 'IMG';

    // 3. Web Worker with Float32Array payload
    const w = new Worker('square_worker.js');
    w.onmessage = (ev) => {
        const sq = ev.data && ev.data.squared;
        globalThis.__phase3Result.workerOk =
            sq instanceof Float32Array && sq.length === 4 &&
            sq[0] === 1 && sq[1] === 4 && sq[2] === 9 && sq[3] === 16;
        w.terminate();
    };
    w.postMessage({ values: new Float32Array([1, 2, 3, 4]) });

    // 4. AudioWorklet
    const ac = new AudioContext();
    await ac.audioWorklet.addModule('tone_worklet.js');
    const awNode = new AudioWorkletNode(ac, 'tone-gen');
    awNode.connect(ac.destination);
})();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.Viewport = {64, 64, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    bool workerDone = false;
    for (int i = 0; i < 60 && !workerDone; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue r = JS_GetPropertyStr(ctx, g, "__phase3Result");
        JSValue wv = JS_GetPropertyStr(ctx, r, "workerOk");
        workerDone = (JS_ToBool(ctx, wv) > 0);
        JS_FreeValue(ctx, wv);
        JS_FreeValue(ctx, r);
        JS_FreeValue(ctx, g);
    }
    EXPECT_TRUE(workerDone);

    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "if (!globalThis.__phase3Result.webpOk) throw new Error('webp decode/orient failed: ' + JSON.stringify(globalThis.__phase3Result));"
        "if (!globalThis.__phase3Result.readerOk) throw new Error('fetch stream reader failed');"
        "if (!globalThis.__phase3Result.domOk) throw new Error('DOM innerHTML/dataset/querySelector check failed');",
        "<verify-phase3-shims>", error))
        << error;

    // Pump AudioWorklet output through WebAudioEngine deterministically
    std::vector<float> audioOut(768u * 2u, 0.0f);
    session.Shims().AudioEngine().RenderFrames(audioOut.data(), 768u);
    EXPECT_GT(session.Shims().AudioEngine().LastOutputRms(), 0.25f);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGL2RunsRealThreeJsPbrAndOnBeforeCompile)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    if (!std::filesystem::exists(sourceRoot / "Apps/WebLibrary/ts/node_modules/three/build/three.module.js"))
        GTEST_SKIP() << "three.module.js not present";

    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_phase3_webgl2_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three/__raw__';

const canvas = document.createElement('canvas');
const gl = canvas.getContext('webgl2');
if (!(gl instanceof WebGL2RenderingContext)) {
    throw new Error('Expected native WebGL2RenderingContext');
}
// Verify initial default 1280x720 FBO allocation is complete and writable without prior resize.
if (canvas.width !== 1280 || canvas.height !== 720) {
    throw new Error('Expected default 1280x720 canvas, got ' + canvas.width + 'x' + canvas.height);
}
if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) {
    throw new Error('Default 1280x720 framebuffer incomplete: 0x' + gl.checkFramebufferStatus(gl.FRAMEBUFFER).toString(16));
}
gl.clearColor(0.85, 0.15, 0.1, 1.0);
gl.clear(gl.COLOR_BUFFER_BIT);
const initPx = new Uint8Array(4);
gl.readPixels(640, 360, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, initPx);
if (gl.getError() !== 0 || initPx[0] < 180 || initPx[3] !== 255) {
    throw new Error('Default 1280x720 FBO readPixels failed: ' + Array.from(initPx).join(','));
}

canvas.width = 128;
canvas.height = 128;

const renderer = new THREE.WebGLRenderer({ canvas, context: gl, antialias: false });
renderer.setSize(128, 128, false);
renderer.shadowMap.enabled = true;

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x000000);
const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
camera.position.set(0, 0, 2);

const ambient = new THREE.AmbientLight(0xffffff, 0.8);
scene.add(ambient);
const dir = new THREE.DirectionalLight(0xffffff, 1.5);
dir.position.set(0, 0, 2);
scene.add(dir);

// DataArrayTexture exercises texStorage3D / texSubImage3D + sampler2DArray
const arrayData = new Uint8Array(2 * 2 * 2 * 4);
for (let i = 0; i < 4; ++i) {
    arrayData[i * 4 + 0] = 255; arrayData[i * 4 + 3] = 255; // layer 0: red
    arrayData[16 + i * 4 + 2] = 255; arrayData[16 + i * 4 + 3] = 255; // layer 1: blue
}
const arrTex = new THREE.DataArrayTexture(arrayData, 2, 2, 2);
arrTex.needsUpdate = true;

// Real Three.js PBR MeshStandardMaterial + onBeforeCompile hook!
const topMat = new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 0.4, metalness: 0.1 });
topMat.onBeforeCompile = (shader) => {
    shader.fragmentShader = shader.fragmentShader.replace(
        '#include <dithering_fragment>',
        '#include <dithering_fragment>\ngl_FragColor = vec4(0.95, 0.15, 0.10, 1.0);'
    );
};
const botMat = new THREE.MeshStandardMaterial({ color: 0x1a55ee, roughness: 0.5, metalness: 0.0 });
botMat.onBeforeCompile = (shader) => {
    shader.uniforms.uArr = { value: arrTex };
    shader.fragmentShader = 'uniform sampler2DArray uArr;\n' + shader.fragmentShader;
    shader.fragmentShader = shader.fragmentShader.replace(
        '#include <dithering_fragment>',
        '#include <dithering_fragment>\ngl_FragColor = texture(uArr, vec3(0.5, 0.5, 1.0));'
    );
};

const topMesh = new THREE.Mesh(new THREE.PlaneGeometry(2.0, 1.0), topMat);
topMesh.position.set(0, 0.5, 0);
scene.add(topMesh);

const botMesh = new THREE.Mesh(new THREE.PlaneGeometry(2.0, 1.0), botMat);
botMesh.position.set(0, -0.5, 0);
scene.add(botMesh);

renderer.render(scene, camera);
const err = gl.getError();
if (err !== 0) {
    throw new Error('WebGL2 GL error after PBR render: 0x' + err.toString(16));
}
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {1280, 720, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.WebGL2Context().IsActive());

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    // Top row (y = 24): PBR + onBeforeCompile red
    const size_t topIdx = (24u * 128u + 64u) * 4u;
    EXPECT_GT(rgba[topIdx + 0], 200u);
    EXPECT_LT(rgba[topIdx + 2], 50u);

    // Bottom row (y = 104): sampler2DArray layer 1 blue via onBeforeCompile
    const size_t botIdx = (104u * 128u + 64u) * 4u;
    EXPECT_GT(rgba[botIdx + 2], 200u);
    EXPECT_LT(rgba[botIdx + 0], 50u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGpuBridgeCompilesWgslAndRendersOnWgpuNative)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_phase3_webgpu_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
globalThis.__wgpuResult = { computeOk: false, rendered: false };

(async () => {
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) throw new Error('navigator.gpu.requestAdapter returned null');
    const dev = await adapter.requestDevice();

    // 1. WGSL Compute shader verification
    const computeMod = dev.createShaderModule({
        code: `
            @group(0) @binding(0) var<storage, read_write> outBuf: array<u32>;
            @compute @workgroup_size(4)
            fn main(@builtin(global_invocation_id) id: vec3<u32>) {
                outBuf[id.x] = (id.x + 1u) * 11u;
            }
        `
    });
    const outGpuBuf = dev.createBuffer({
        size: 16,
        usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC,
    });
    const stagingBuf = dev.createBuffer({
        size: 16,
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ,
    });
    const bgl = dev.createBindGroupLayout({
        entries: [{ binding: 0, visibility: GPUShaderStage.COMPUTE, buffer: { type: 'storage' } }],
    });
    const pl = dev.createPipelineLayout({ bindGroupLayouts: [bgl] });
    const cp = dev.createComputePipeline({
        layout: pl,
        compute: { module: computeMod, entryPoint: 'main' },
    });
    const bg = dev.createBindGroup({
        layout: bgl,
        entries: [{ binding: 0, resource: { buffer: outGpuBuf } }],
    });

    // 2. WGSL Render shader into canvas.getContext('webgpu')
    const canvas = document.createElement('canvas');
    canvas.width = 64;
    canvas.height = 64;
    const ctx = canvas.getContext('webgpu');
    const fmt = navigator.gpu.getPreferredCanvasFormat();
    ctx.configure({ device: dev, format: fmt });

    const renderMod = dev.createShaderModule({
        code: `
            @vertex fn vsMain(@builtin(vertex_index) idx: u32) -> @builtin(position) vec4<f32> {
                var pos = array<vec2<f32>, 3>(
                    vec2<f32>(-1.0, -1.0),
                    vec2<f32>(3.0, -1.0),
                    vec2<f32>(-1.0, 3.0)
                );
                return vec4<f32>(pos[idx], 0.0, 1.0);
            }
            @fragment fn fsMain() -> @location(0) vec4<f32> {
                return vec4<f32>(0.1, 0.9, 0.4, 1.0);
            }
        `
    });
    const rp = dev.createRenderPipeline({
        layout: 'auto',
        vertex: { module: renderMod, entryPoint: 'vsMain' },
        fragment: { module: renderMod, entryPoint: 'fsMain', targets: [{ format: fmt }] },
        primitive: { topology: 'triangle-list' },
    });

    const enc = dev.createCommandEncoder();
    const cpass = enc.beginComputePass();
    cpass.setPipeline(cp);
    cpass.setBindGroup(0, bg);
    cpass.dispatchWorkgroups(1);
    cpass.end();
    enc.copyBufferToBuffer(outGpuBuf, 0, stagingBuf, 0, 16);

    const rpass = enc.beginRenderPass({
        colorAttachments: [{
            view: ctx.getCurrentTexture().createView(),
            loadOp: 'clear',
            storeOp: 'store',
            clearValue: [0, 0, 0, 1],
        }],
    });
    rpass.setPipeline(rp);
    rpass.draw(3);
    rpass.end();
    dev.queue.submit([enc.finish()]);

    await stagingBuf.mapAsync(GPUMapMode.READ);
    const arr = new Uint32Array(stagingBuf.getMappedRange());
    globalThis.__wgpuResult.computeOk = (arr[0] === 11 && arr[1] === 22 && arr[2] === 33 && arr[3] === 44);
    stagingBuf.unmap();
    globalThis.__wgpuResult.rendered = true;
})();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    ASSERT_TRUE(session.Tick(0.016f, error)) << error;
    EXPECT_TRUE(session.WebGpuBridge().IsActive());

    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "if (!globalThis.__wgpuResult.computeOk) throw new Error('WebGPU compute failed');"
        "if (!globalThis.__wgpuResult.rendered) throw new Error('WebGPU render failed');",
        "<verify-wgpu>", error))
        << error;

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 64u);
    ASSERT_EQ(outH, 64u);
    const size_t centerIdx = (32u * 64u + 32u) * 4u;
    EXPECT_LT(rgba[centerIdx + 0], 50u);
    EXPECT_GT(rgba[centerIdx + 1], 200u);
    EXPECT_GT(rgba[centerIdx + 2], 80u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGLRendererHardwarePathTracerRendersShadowsAndIndirectLight)
{
    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
    if (!metalDev || !metalDev->Initialize(metalDesc) || metalDev->GetAPI() != Rendering::GraphicsAPI::Metal)
        GTEST_SKIP() << "Metal IDevice unavailable";
    if (!metalDev->GetCapabilities().supportsRayQuery || metalDev->GetAccelerationStructureBackend() == nullptr)
        GTEST_SKIP() << "Hardware ray-query acceleration structures unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    if (!std::filesystem::exists(sourceRoot / "Apps/WebLibrary/ts/node_modules/three/build/three.module.js"))
        GTEST_SKIP() << "three.module.js not present";

    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_phase4_pathtracer_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three';

const canvas = document.createElement('canvas');
canvas.width = 128;
canvas.height = 128;

const renderer = new THREE.WebGLRenderer({
    canvas,
    antialias: false,
    pathTracing: { enabled: true, maxBounces: 3, samplesPerPixel: 2, accumulate: true, skyIntensity: 0.35 }
});
renderer.setSize(128, 128, false);

const stats = renderer.getPathTracingStats();
if (!stats || !stats.supported) {
    throw new Error('Expected path tracing supported on Metal ray-query device');
}

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(45, 1.0, 0.1, 100);
camera.position.set(0, 6.5, 7.5);
camera.lookAt(0, 0.2, 0);
globalThis.__ptCamera = camera;

const ground = new THREE.Mesh(
    new THREE.PlaneGeometry(24, 24),
    new THREE.MeshStandardMaterial({ color: 0xe6e6e6, roughness: 0.85, metalness: 0.0 })
);
ground.rotation.x = -Math.PI / 2;
scene.add(ground);

// Shadow-casting tall box near origin
const occluder = new THREE.Mesh(
    new THREE.BoxGeometry(1.8, 3.2, 1.8),
    new THREE.MeshStandardMaterial({ color: 0xd9483b, roughness: 0.5, metalness: 0.0 })
);
occluder.position.set(0, 1.6, 0);
scene.add(occluder);

// Metallic reflective sphere + colored back wall
const sphere = new THREE.Mesh(
    new THREE.SphereGeometry(0.9, 20, 14),
    new THREE.MeshStandardMaterial({ color: 0x3b88ee, roughness: 0.12, metalness: 0.9 })
);
sphere.position.set(2.4, 0.9, 0.2);
scene.add(sphere);

const wall = new THREE.Mesh(
    new THREE.PlaneGeometry(16, 6),
    new THREE.MeshStandardMaterial({ color: 0x33aa55, roughness: 0.7, metalness: 0.0 })
);
wall.position.set(0, 3.0, -4.5);
scene.add(wall);

// Strong low-angle sun from +X casting a hard shadow to -X behind the box
const sun = new THREE.DirectionalLight(0xfff4e0, 4.5);
sun.position.set(6, 3.0, 0.5);
scene.add(sun);

const amb = new THREE.AmbientLight(0x405060, 0.35);
scene.add(amb);

function renderFrame() {
    renderer.render(scene, camera);
    requestAnimationFrame(renderFrame);
}
renderFrame();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = metalDev.get();
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {128, 128, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    EXPECT_TRUE(session.WebGLRenderer().IsPathTracingSupported());

    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;

    EXPECT_TRUE(session.WebGLRenderer().PathTracingSettings().Enabled);
    EXPECT_GE(session.WebGLRenderer().PathTracingAccumulatedSamples(), 4u);

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    auto regionLum = [&](uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        double sum = 0.0;
        uint32_t cnt = 0;
        for (uint32_t y = y0; y < y1; ++y)
        {
            for (uint32_t x = x0; x < x1; ++x)
            {
                const size_t i = (static_cast<size_t>(y) * outW + x) * 4u;
                sum += 0.2126 * rgba[i] + 0.7152 * rgba[i + 1] + 0.0722 * rgba[i + 2];
                ++cnt;
            }
        }
        return cnt > 0 ? sum / cnt : 0.0;
    };

    // Lower-right ground is directly lit by sun; left strip behind/beside box (y=64..72, x=12..44) sits inside box shadow
    const double litGroundLum = regionLum(92, 92, 118, 114);
    const double shadowGroundLum = regionLum(12, 64, 44, 72);
    EXPECT_GT(litGroundLum, 70.0);
    EXPECT_LT(shadowGroundLum * 1.5, litGroundLum);

    session.Stop();
    EXPECT_FALSE(session.WebGLRenderer().PathTracingSettings().Enabled);
    metalDev->Shutdown();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, NativeWebGLRendererPathTracerDenoiserReducesLowSppNoiseAndPreservesEdges)
{
    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
    if (!metalDev || !metalDev->Initialize(metalDesc) || metalDev->GetAPI() != Rendering::GraphicsAPI::Metal)
        GTEST_SKIP() << "Metal IDevice unavailable";
    if (!metalDev->GetCapabilities().supportsRayQuery || metalDev->GetAccelerationStructureBackend() == nullptr)
        GTEST_SKIP() << "Hardware ray-query acceleration structures unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    if (!std::filesystem::exists(sourceRoot / "Apps/WebLibrary/ts/node_modules/three/build/three.module.js"))
        GTEST_SKIP() << "three.module.js not present";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_phase4_pathtracer_denoiser_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three';

const canvas = document.createElement('canvas');
canvas.width = 128;
canvas.height = 128;

const renderer = new THREE.WebGLRenderer({
    canvas,
    antialias: false,
    pathTracing: {
        enabled: true,
        maxBounces: 4,
        samplesPerPixel: 1,
        accumulate: false,
        skyIntensity: 0.35,
        denoise: false
    }
});
renderer.setSize(128, 128, false);
globalThis.__ptRenderer = renderer;

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(45, 1.0, 0.1, 100);
camera.position.set(0, 6.5, 7.5);
camera.lookAt(0, 0.2, 0);
globalThis.__ptCamera = camera;

const ground = new THREE.Mesh(
    new THREE.PlaneGeometry(24, 24),
    new THREE.MeshStandardMaterial({ color: 0xe6e6e6, roughness: 0.85, metalness: 0.0 })
);
ground.rotation.x = -Math.PI / 2;
scene.add(ground);

const occluder = new THREE.Mesh(
    new THREE.BoxGeometry(1.8, 3.2, 1.8),
    new THREE.MeshStandardMaterial({ color: 0xd9483b, roughness: 0.5, metalness: 0.0 })
);
occluder.position.set(0, 1.6, 0);
scene.add(occluder);

const sphere = new THREE.Mesh(
    new THREE.SphereGeometry(0.9, 20, 14),
    new THREE.MeshStandardMaterial({ color: 0x3b88ee, roughness: 0.12, metalness: 0.9 })
);
sphere.position.set(2.4, 0.9, 0.2);
scene.add(sphere);

const wall = new THREE.Mesh(
    new THREE.PlaneGeometry(16, 6),
    new THREE.MeshStandardMaterial({ color: 0x33aa55, roughness: 0.7, metalness: 0.0 })
);
wall.position.set(0, 3.0, -4.5);
scene.add(wall);

const sun = new THREE.DirectionalLight(0xfff4e0, 4.5);
sun.position.set(6, 3.0, 0.5);
scene.add(sun);

const amb = new THREE.AmbientLight(0x405060, 0.35);
scene.add(amb);

function renderFrame() {
    renderer.render(scene, camera);
    requestAnimationFrame(renderFrame);
}
renderFrame();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = metalDev.get();
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {128, 128, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    ASSERT_TRUE(session.Tick(0.016f, error)) << error;
    EXPECT_FALSE(session.WebGLRenderer().PathTracingSettings().Denoise);

    std::vector<uint8_t> rawRgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rawRgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    // Enable the GPU A-Trous denoiser via JS API and verify stats + 1-spp output
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        R"JS(
            globalThis.__ptRenderer.setPathTracing({
                enabled: true,
                maxBounces: 4,
                samplesPerPixel: 1,
                accumulate: false,
                skyIntensity: 0.35,
                denoise: true,
                denoiseStrength: 1.0,
                denoiseIterations: 3
            });
            const st = globalThis.__ptRenderer.getPathTracingStats();
            if (!st.denoise || st.denoiseIterations !== 3 || Math.abs(st.denoiseStrength - 1.0) > 1e-4) {
                throw new Error('Unexpected denoiser stats: ' + JSON.stringify(st));
            }
        )JS",
        "<enable-denoiser>", error))
        << error;
    ASSERT_TRUE(session.Tick(0.016f, error)) << error;

    EXPECT_TRUE(session.WebGLRenderer().PathTracingSettings().Denoise);
    std::vector<uint8_t> denRgba;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(denRgba, outW, outH, error)) << error;

    auto lumAt = [outW](const std::vector<uint8_t>& buf, uint32_t x, uint32_t y) {
        const size_t i = (static_cast<size_t>(y) * outW + x) * 4u;
        return 0.2126 * buf[i] + 0.7152 * buf[i + 1] + 0.0722 * buf[i + 2];
    };
    auto regionLum = [&](const std::vector<uint8_t>& buf, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        double sum = 0.0;
        uint32_t cnt = 0;
        for (uint32_t y = y0; y < y1; ++y)
            for (uint32_t x = x0; x < x1; ++x, ++cnt)
                sum += lumAt(buf, x, y);
        return cnt > 0 ? sum / cnt : 0.0;
    };
    auto regionNeighborDiff = [&](const std::vector<uint8_t>& buf, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        double sum = 0.0;
        uint32_t cnt = 0;
        for (uint32_t y = y0; y + 1u < y1; ++y)
        {
            for (uint32_t x = x0; x + 1u < x1; ++x)
            {
                const double c = lumAt(buf, x, y);
                sum += std::abs(c - lumAt(buf, x + 1u, y)) + std::abs(c - lumAt(buf, x, y + 1u));
                cnt += 2u;
            }
        }
        return cnt > 0 ? sum / cnt : 0.0;
    };

    const double rawNoise = regionNeighborDiff(rawRgba, 86, 86, 120, 118) +
                            regionNeighborDiff(rawRgba, 14, 64, 44, 72);
    const double denNoise = regionNeighborDiff(denRgba, 86, 86, 120, 118) +
                            regionNeighborDiff(denRgba, 14, 64, 44, 72);
    EXPECT_GT(rawNoise, 1.5);
    EXPECT_LT(denNoise, rawNoise * 0.55);

    // Shadow-to-lit contrast across the box shadow boundary must stay crisp after denoising
    const double denLitLum = regionLum(denRgba, 92, 92, 118, 114);
    const double denShadowLum = regionLum(denRgba, 12, 64, 44, 72);
    EXPECT_GT(denLitLum, 70.0);
    EXPECT_LT(denShadowLum * 1.5, denLitLum);

    // Move camera across 5 frames with temporal accumulation + SVGF denoiser ON and verify
    // reprojection keeps moving frames smooth and contrast-preserving without restarting to 1-spp noise.
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        R"JS(
            globalThis.__ptRenderer.setPathTracing({
                enabled: true,
                maxBounces: 4,
                samplesPerPixel: 1,
                accumulate: true,
                skyIntensity: 0.35,
                denoise: true,
                denoiseStrength: 1.0,
                denoiseIterations: 4
            });
        )JS",
        "<enable-temporal-denoiser>", error))
        << error;
    for (int step = 0; step < 5; ++step)
    {
        const double camX = -0.3 + 0.08 * static_cast<double>(step);
        ASSERT_TRUE(session.JsRuntime().EvaluateScript(
            "globalThis.__ptCamera.position.set(" + std::to_string(camX) + ", 3.2, 7.5);"
            "globalThis.__ptCamera.lookAt(0, 0.2, 0);",
            "<move-pt-cam>", error))
            << error;
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
    }
    std::vector<uint8_t> movingRgba;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(movingRgba, outW, outH, error)) << error;
    const double movingNoise = regionNeighborDiff(movingRgba, 86, 86, 120, 118) +
                               regionNeighborDiff(movingRgba, 14, 64, 44, 72);
    EXPECT_LT(movingNoise, rawNoise * 0.55);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, RealThreeJsWebGpuRendererCompilesTslToWgslOnWgpuNative)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    if (!std::filesystem::exists(sourceRoot / "Apps/WebLibrary/ts/node_modules/three/build/three.webgpu.js"))
        GTEST_SKIP() << "three.webgpu.js not present";

    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_threejs_phase4_real_tsl_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.mjs";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three/webgpu';
import { Fn, color, uv, mix } from 'three/tsl';

const canvas = document.createElement('canvas');
canvas.width = 64;
canvas.height = 64;

const renderer = new THREE.WebGPURenderer({ canvas, antialias: false });
const scene = new THREE.Scene();
const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
camera.position.set(0, 0, 2);

const tslMat = new THREE.MeshBasicNodeMaterial();
tslMat.colorNode = Fn(() => mix(color(0xff2222), color(0x2244ff), uv().y))();

const quad = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), tslMat);
scene.add(quad);

globalThis.__realTslState = { ok: false, err: '' };

(async () => {
    try {
        await renderer.init();
        renderer.setSize(64, 64, false);
        await renderer.renderAsync(scene, camera);
        globalThis.__realTslState.ok = true;
    } catch (e) {
        globalThis.__realTslState.err = String(e && (e.message || e)) + '\n' + (e && e.stack ? e.stack : '');
    }
})();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    bool done = false;
    for (int i = 0; i < 40 && !done; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue st = JS_GetPropertyStr(ctx, g, "__realTslState");
        JSValue okv = JS_GetPropertyStr(ctx, st, "ok");
        JSValue errv = JS_GetPropertyStr(ctx, st, "err");
        done = (JS_ToBool(ctx, okv) > 0);
        if (const char* es = JS_ToCString(ctx, errv))
        {
            if (*es)
            {
                FAIL() << "Real WebGPURenderer / TSL failed: " << es;
            }
            JS_FreeCString(ctx, es);
        }
        JS_FreeValue(ctx, errv);
        JS_FreeValue(ctx, okv);
        JS_FreeValue(ctx, st);
        JS_FreeValue(ctx, g);
    }
    EXPECT_TRUE(done);
    EXPECT_TRUE(session.WebGpuBridge().IsActive());
    EXPECT_GT(session.WebGpuBridge().CompiledShaderModuleCount(), 0u);

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 64u);
    ASSERT_EQ(outH, 64u);

    // uv().y == 1 at top -> blue (0x2244ff), uv().y == 0 at bottom -> red (0xff2222)
    const size_t topIdx = (2u * 64u + 32u) * 4u;
    const size_t botIdx = (61u * 64u + 32u) * 4u;
    EXPECT_GT(rgba[topIdx + 2], 180u);
    EXPECT_LT(rgba[topIdx + 0], 100u);
    EXPECT_GT(rgba[botIdx + 0], 180u);
    EXPECT_LT(rgba[botIdx + 2], 100u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, ThreeJsSceneSchemaPersistsPathTracingSettings)
{
    RegisterThreeJsSceneComponentAndSchema();

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() /
        ("lucia_threejs_pt_schema_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path scenePath = tempDir / "PathTraceSettings.scene";

    ECS::World worldA;
    const ECS::EntityHandle rootA = worldA.CreateEntity();
    ASSERT_TRUE(worldA.IsValid(rootA));
    worldA.AddComponentImmediate(rootA, Components::Name{Components::MakeName("Three.js Scene")});
    Components::ThreeJsScene src{};
    SetEntryScript(src, "Scripts/pathtrace.mjs");
    src.AutoStart = false;
    src.PathTracingEnabled = true;
    src.PathTracingMaxBounces = 6u;
    src.PathTracingSamplesPerPixel = 3u;
    src.PathTracingAccumulate = false;
    src.PathTracingExposure = 1.75f;
    src.PathTracingSkyIntensity = 0.65f;
    src.PathTracingDenoise = false;
    src.PathTracingDenoiseStrength = 1.45f;
    src.PathTracingDenoiseIterations = 4u;
    worldA.AddComponentImmediate(rootA, src);

    Scene::SceneWriteOptions writeOpts{};
    writeOpts.ensureSceneEntityTags = true;
    const Scene::SceneIOResult writeRes = Scene::WriteSceneFile(worldA, scenePath, writeOpts);
    ASSERT_TRUE(static_cast<bool>(writeRes)) << (writeRes.Error ? writeRes.Error->message : "unknown save error");

    ECS::World worldB;
    const Scene::SceneInstantiateResult readRes = Scene::ReadSceneInto(worldB, scenePath);
    ASSERT_TRUE(static_cast<bool>(readRes)) << (readRes.Error ? readRes.Error->message : "unknown read error");

    ECS::EntityHandle rootB{};
    worldB.Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&rootB](ECS::EntityHandle e, const Components::ThreeJsScene&) {
            if (!rootB.IsValid())
                rootB = e;
        });
    ASSERT_TRUE(worldB.IsValid(rootB));

    const auto* loaded = worldB.GetComponent<Components::ThreeJsScene>(rootB);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(GetEntryScript(*loaded), "Scripts/pathtrace.mjs");
    EXPECT_FALSE(loaded->AutoStart);
    EXPECT_TRUE(loaded->PathTracingEnabled);
    EXPECT_EQ(loaded->PathTracingMaxBounces, 6u);
    EXPECT_EQ(loaded->PathTracingSamplesPerPixel, 3u);
    EXPECT_FALSE(loaded->PathTracingAccumulate);
    EXPECT_NEAR(loaded->PathTracingExposure, 1.75f, 1e-4f);
    EXPECT_NEAR(loaded->PathTracingSkyIntensity, 0.65f, 1e-4f);
    EXPECT_FALSE(loaded->PathTracingDenoise);
    EXPECT_NEAR(loaded->PathTracingDenoiseStrength, 1.45f, 1e-4f);
    EXPECT_EQ(loaded->PathTracingDenoiseIterations, 4u);

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, JscCompatGuardsAppleHeaderAndBuildSources)
{
    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path headerPath = sourceRoot / "Packages/threejs-runtime/Core/JscCompat.h";
    const std::filesystem::path cmakePath = sourceRoot / "Packages/threejs-runtime/CMakeLists.txt";

    auto readText = [](const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        EXPECT_TRUE(file.is_open()) << "Failed to open " << path.string();
        std::ostringstream buffer;
        buffer << file.rdbuf();
        return buffer.str();
    };

    const std::string header = readText(headerPath);
    const std::string cmake = readText(cmakePath);
    ASSERT_FALSE(header.empty());
    ASSERT_FALSE(cmake.empty());

    const size_t ifdefPos = header.find("#ifdef GE_THREEJS_USE_JSC");
    const size_t includePos = header.find("#include <JavaScriptCore/JavaScriptCore.h>");
    ASSERT_NE(ifdefPos, std::string::npos);
    ASSERT_NE(includePos, std::string::npos);
    EXPECT_LT(ifdefPos, includePos);
    EXPECT_EQ(header.find("JS_IsNumber(JSContext*"), std::string::npos);
    EXPECT_EQ(header.find("JS_IsBool(JSContext*"), std::string::npos);

    const size_t addLibPos = cmake.find("add_library(ThreeJsRuntimeCore STATIC");
    ASSERT_NE(addLibPos, std::string::npos);
    const size_t addLibEnd = cmake.find(')', addLibPos);
    ASSERT_NE(addLibEnd, std::string::npos);
    const std::string addLibBlock = cmake.substr(addLibPos, addLibEnd - addLibPos);
    EXPECT_EQ(addLibBlock.find("Core/JscCompat.cpp"), std::string::npos);
    EXPECT_EQ(addLibBlock.find("Core/JscCompat.h"), std::string::npos);

    const size_t jscIfPos = cmake.find("if(_ge_use_jsc)");
    ASSERT_NE(jscIfPos, std::string::npos);
    const size_t jscElsePos = cmake.find("else()", jscIfPos);
    ASSERT_NE(jscElsePos, std::string::npos);
    const std::string jscBlock = cmake.substr(jscIfPos, jscElsePos - jscIfPos);
    EXPECT_NE(jscBlock.find("target_sources(ThreeJsRuntimeCore"), std::string::npos);
    EXPECT_NE(jscBlock.find("Core/JscCompat.cpp"), std::string::npos);
    EXPECT_NE(jscBlock.find("Core/JscCompat.h"), std::string::npos);
}

#ifdef GE_THREEJS_HAS_EDITOR_SDK
TEST(ThreeJsRuntimeTests, EditorPluginKeepsSessionRunningAcrossPlayModeAndPausesOnPause)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path entryScript =
        std::filesystem::temp_directory_path() / "lucia_threejs_playmode_test.mjs";
    {
        std::ofstream out(entryScript);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
(async () => {
    const abi = await globalThis.__luciaNativeHost.loadCore();
    const label = new TextEncoder().encode("#playmode");
    const ptr = abi._malloc(label.length + 1);
    abi.HEAPU8.set(label, ptr);
    abi.HEAPU8[ptr + label.length] = 0;
    await abi.ge_create(ptr, 0);
    abi._free(ptr);
    abi.ge_entity_create();
    let ticks = 0;
    function loop() {
        ++ticks;
        abi.ge_tick(0);
        requestAnimationFrame(loop);
    }
    requestAnimationFrame(loop);
})();
)JS";
    }

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct EngineCleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Script;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~EngineCleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code ec;
            std::filesystem::remove(Script, ec);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, entryScript};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    plugin.OnEditorAttach({});

    nlohmann::json runResult;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", entryScript.string()}}, runResult));
    ASSERT_TRUE(runResult.value("running", false)) << runResult.dump();
    EXPECT_GE(runResult.value("entities", 0u), 1u);

    // Entering Play Mode clears transient Three.js entities before PlayModeManager snapshots the world.
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::EnteringPlay);
    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("running", true));

    // Once Play starts, the Three.js session restarts cleanly inside Play Mode and keeps ticking.
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("running", false)) << "Three.js session must resume running in Play Mode";
    EXPECT_GE(status.value("entities", 0u), 1u);

    const uint64_t framesAfterPlayStart = status.value("frameCount", 0ull);
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_GT(status.value("frameCount", 0ull), framesAfterPlayStart);

    // Pausing Play Mode freezes Three.js ticking while keeping its entities alive for Scene View navigation.
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Paused);
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    const uint64_t framesAtPause = status.value("frameCount", 0ull);
    EXPECT_TRUE(status.value("running", false));
    plugin.OnEditorUpdate();
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_EQ(status.value("frameCount", 0ull), framesAtPause);

    // Resuming Play Mode continues ticking from the paused frame without restarting.
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_EQ(status.value("frameCount", 0ull), framesAtPause + 1);

    // Exiting Play Mode tears down play entities before snapshot restore, then restores the Edit session.
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::ExitingPlay);
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("running", true));

    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Edit);
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("running", false)) << status.dump();
    EXPECT_GE(status.value("entities", 0u), 1u);

    // A real scene invalidation (opening another scene) stops permanently and does not resurrect on Play.
    plugin.OnSceneInvalidated();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("running", true));
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::EnteringPlay);
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("running", true));
}

TEST(ThreeJsRuntimeTests, EditorPluginUsesSceneViewCameraDuringPlayModeForWebGLSession)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path entryScript =
        std::filesystem::temp_directory_path() / "lucia_threejs_playmode_webgl_nav_test.mjs";
    {
        std::ofstream out(entryScript);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const viewScratch = new Float32Array(16);
const projScratch = new Float32Array(16);
const camPosScratch = new Float32Array(4);
globalThis.__lastEditOverride = false;
globalThis.__lastCamX = 0;
function loop() {
    __luciaPullMirrorEdits();
    __luciaGlSubmitPass({
        rtId: 0,
        width: 128,
        height: 128,
        clearColor: true,
        clearDepth: false,
        clearRgba: [0, 0, 0, 1],
        draws: []
    });
    const hasEdit = Boolean(__luciaFillEditCamera(viewScratch, projScratch, camPosScratch));
    globalThis.__lastEditOverride = hasEdit;
    if (hasEdit)
        globalThis.__lastCamX = camPosScratch[0];
    requestAnimationFrame(loop);
}
requestAnimationFrame(loop);
)JS";
    }

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct EngineCleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Script;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~EngineCleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code ec;
            std::filesystem::remove(Script, ec);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, entryScript};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    bool isPlaying = false;
    bool isPaused = false;
    Editor::EditorViewportState vpState{};
    vpState.SceneViewVisible = true;
    vpState.GameViewVisible = false;

    Editor::EditorSceneViewCameraSnapshot camSnap{};
    camSnap.Eye.X = 1.0;
    camSnap.Eye.Y = 2.0;
    camSnap.Eye.Z = -5.0;
    camSnap.Forward.X = 0.0;
    camSnap.Forward.Y = 0.0;
    camSnap.Forward.Z = 1.0;

    Editor::EditorHostServices host{};
    host.IsPlayingOrPaused = [&] { return isPlaying; };
    host.IsPaused = [&] { return isPaused; };
    host.GetViewportState = [&](uint64_t, Editor::EditorViewportState& outState) {
        outState = vpState;
        return true;
    };
    host.GetSceneViewCamera = [&](uint64_t, Editor::EditorSceneViewCameraSnapshot& outCam) {
        outCam = camSnap;
        return true;
    };

    plugin.OnEditorAttach(host);

    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", entryScript.string()}}, status));
    ASSERT_TRUE(status.value("running", false)) << status.dump();
    EXPECT_TRUE(status.value("webglActive", false));

    // Edit Mode always drives the WebGL session from the Scene View camera.
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("usingSceneViewCamera", false));

    // Entering Play Mode with the Game View tab active yields camera control to the Three.js app.
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::EnteringPlay);
    isPlaying = true;
    isPaused = false;
    vpState.SceneViewVisible = false;
    vpState.GameViewVisible = true;
    vpState.GameViewHasInputFocus = true;
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("running", false)) << status.dump();
    EXPECT_FALSE(status.value("usingSceneViewCamera", true));

    // Switching to the Scene View tab during Play Mode restores Scene View camera override while keeping Play live.
    vpState.SceneViewVisible = true;
    vpState.GameViewVisible = false;
    vpState.GameViewHasInputFocus = false;
    const uint64_t framesBeforeSceneTab = status.value("frameCount", 0ull);
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("usingSceneViewCamera", false));
    EXPECT_GT(status.value("frameCount", 0ull), framesBeforeSceneTab);

    // Pausing Play Mode on the Scene View tab freezes ticks while stationary and redraws immediately when navigating.
    isPaused = true;
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Paused);
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    const uint64_t framesAtPause = status.value("frameCount", 0ull);
    EXPECT_TRUE(status.value("paused", false));
    EXPECT_TRUE(status.value("usingSceneViewCamera", false));

    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_EQ(status.value("frameCount", 0ull), framesAtPause);

    camSnap.Eye.X = 6.5;
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_EQ(status.value("frameCount", 0ull), framesAtPause + 1);
    EXPECT_TRUE(status.value("clockPaused", false));

    // Switching back to the Game View tab while paused triggers one redraw back to the Game camera.
    vpState.SceneViewVisible = false;
    vpState.GameViewVisible = true;
    vpState.GameViewHasInputFocus = true;
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("usingSceneViewCamera", true));
    EXPECT_EQ(status.value("frameCount", 0ull), framesAtPause + 2);

    // Side-by-side layout: follow Scene View capture or camera motion, and return to Game View on Game View focus.
    isPaused = false;
    plugin.OnPlayModeStateChanged(Editor::EditorPlayModePhase::Play);
    vpState.SceneViewVisible = true;
    vpState.GameViewVisible = true;
    vpState.GameViewHasInputFocus = true;
    vpState.SceneViewMouseCaptured = false;
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("usingSceneViewCamera", true));

    vpState.SceneViewMouseCaptured = true;
    vpState.GameViewHasInputFocus = false;
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("usingSceneViewCamera", false));

    vpState.SceneViewMouseCaptured = false;
    vpState.GameViewHasInputFocus = true;
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_FALSE(status.value("usingSceneViewCamera", true));

    camSnap.Eye.Z = -12.0;
    plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("usingSceneViewCamera", false));
}

TEST(ThreeJsRuntimeTests, EditorPluginMatchesOutputAspectAndInitialViewportSize)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path entryScript =
        std::filesystem::temp_directory_path() / "lucia_threejs_aspect_regression_test.mjs";
    {
        std::ofstream out(entryScript);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const viewScratch = new Float32Array(16);
const projScratch = new Float32Array(16);
const camPosScratch = new Float32Array(4);
globalThis.__lastProjAspect = 0;
function draw() {
    __luciaGlSubmitPass({ rtId: 0, width: globalThis.innerWidth, height: globalThis.innerHeight, clearColor: true, clearDepth: false, clearRgba: [0,0,0,1], draws: [] });
    if (__luciaFillEditCamera(viewScratch, projScratch, camPosScratch) && Math.abs(projScratch[0]) > 1e-6) {
        globalThis.__lastProjAspect = projScratch[5] / projScratch[0];
    }
    requestAnimationFrame(draw);
}
requestAnimationFrame(draw);
)JS";
    }

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct EngineCleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Script;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~EngineCleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code ec;
            std::filesystem::remove(Script, ec);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, entryScript};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    Editor::EditorViewportState vpState{};
    vpState.SceneViewVisible = true;
    vpState.GameViewVisible = false;

    Editor::EditorSceneViewCameraSnapshot camSnap{};
    camSnap.Eye.Z = -6.0;
    camSnap.Forward.Z = 1.0;
    camSnap.FovYDeg = 60.0f;
    camSnap.ViewportWidth = 1531u;
    camSnap.ViewportHeight = 1030u;

    Editor::EditorHostServices host{};
    host.IsPlayingOrPaused = [] { return false; };
    host.IsPaused = [] { return false; };
    host.GetViewportSize = [](uint64_t, uint32_t& outW, uint32_t& outH) {
        outW = 1531u;
        outH = 1030u;
        return true;
    };
    host.GetViewportState = [&](uint64_t, Editor::EditorViewportState& outState) {
        outState = vpState;
        return true;
    };
    host.GetSceneViewCamera = [&](uint64_t, Editor::EditorSceneViewCameraSnapshot& outCam) {
        outCam = camSnap;
        return true;
    };

    plugin.OnEditorAttach(host);

    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", entryScript.string()}}, status));
    ASSERT_TRUE(status.value("running", false));
    // Default launch uses the live Editor viewport size instead of hardcoded 1280x720.
    EXPECT_EQ(status.value("outputWidth", 0u), 1531u);
    EXPECT_EQ(status.value("outputHeight", 0u), 1030u);

    const std::filesystem::path fixedSizeScript =
        std::filesystem::temp_directory_path() / "lucia_threejs_aspect_fixed_test.mjs";
    {
        std::ofstream out(fixedSizeScript);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const viewScratch = new Float32Array(16);
const projScratch = new Float32Array(16);
const camPosScratch = new Float32Array(4);
let ticks = 0;
let verifiedEdit = false;
function draw() {
    ++ticks;
    __luciaGlSetSize(1280, 720);
    __luciaGlSubmitPass({ rtId: 0, width: 1280, height: 720, clearColor: true, clearDepth: false, clearRgba: [0,0,0,1], draws: [] });
    const hasEdit = Boolean(__luciaFillEditCamera(viewScratch, projScratch, camPosScratch));
    if (hasEdit) {
        verifiedEdit = true;
        const projAspect = projScratch[5] / projScratch[0];
        if (Math.abs(projAspect - 1280.0 / 720.0) > 0.02)
            throw new Error("Expected projAspect 1.778 matching 1280x720, got " + projAspect);
    } else if (ticks >= 6) {
        throw new Error("Expected active Scene View edit camera override");
    }
    requestAnimationFrame(draw);
}
requestAnimationFrame(draw);
)JS";
    }
    struct ScriptGuard
    {
        const std::filesystem::path& P;
        ~ScriptGuard()
        {
            std::error_code ec;
            std::filesystem::remove(P, ec);
        }
    } fixedGuard{fixedSizeScript};

    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", fixedSizeScript.string()}}, status));
    ASSERT_TRUE(status.value("running", false)) << status.dump();
    for (int i = 0; i < 6; ++i)
        plugin.OnEditorUpdate();
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("running", false)) << status.dump();
    EXPECT_EQ(status.value("lastError", std::string()), "");
    EXPECT_TRUE(status.value("usingSceneViewCamera", false));
    EXPECT_EQ(status.value("outputWidth", 0u), 1280u);
    EXPECT_EQ(status.value("outputHeight", 0u), 720u);
    EXPECT_GE(status.value("frameCount", 0ull), 6ull);
}

TEST(ThreeJsRuntimeTests, ThreeJsSceneInspectorUiRegistersTraitsAndControls)
{
    ThreeJsEditorPlugin plugin;
    plugin.RegisterInspectors();

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ThreeJsScene>();
    Editor::EditorComponentTraits traits{};
    ASSERT_TRUE(Editor::EditorComponentTraitsRegistry::Get().TryGet(typeId, traits));
    EXPECT_EQ(traits.DisplayName, "Three.js Scene");

    InspectorFn* fn = InspectorRegistry::Get().TryGetComponentInspector<Components::ThreeJsScene>();
    ASSERT_NE(fn, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(world.IsValid(entity));
    world.AddComponentImmediate(entity, Components::Name{Components::MakeName("Three.js Scene")});
    Components::ThreeJsScene comp{};
    comp.PathTracingEnabled = true;
    comp.PathTracingMaxBounces = 6u;
    comp.PathTracingSamplesPerPixel = 2u;
    world.AddComponentImmediate(entity, comp);

    auto root = std::make_unique<UIElement>();
    InspectorContext ctx{};
    ctx.Parent = root.get();
    ctx.World = &world;
    ctx.Entity = entity;
    ctx.GetWorld = [&world]() { return &world; };
    (*fn)(ctx);

    std::string collected;
    std::function<void(const UIElement&)> collectText = [&](const UIElement& el) {
        if (const auto* lbl = dynamic_cast<const Label*>(&el))
            collected += lbl->GetText() + "\n";
        if (const auto* fld = dynamic_cast<const Foldout*>(&el))
            collected += fld->GetTitle() + "\n";
        if (const auto* btn = dynamic_cast<const Button*>(&el))
            collected += btn->GetText() + "\n";
        for (const auto& ch : el.GetChildren())
            collectText(*ch);
    };
    collectText(*root);

    for (const char* expected : {"Hardware Path Tracing", "Enable Path Tracing", "Max Bounces", "Samples / Pixel",
                                 "Accumulate", "Exposure", "Sky Intensity", "Denoiser", "Denoise Strength",
                                 "Denoise Passes", "Reset Accumulation", "Run", "Stop"})
    {
        EXPECT_NE(collected.find(expected), std::string::npos) << "Missing expected UI text: " << expected;
    }
}
#endif

TEST(ThreeJsRuntimeTests, HtmlWebGpuMultiScriptAndAudioModulation)
{
#ifndef GE_THREEJS_HAS_WGPU
    GTEST_SKIP() << "wgpu-native unavailable";
#else
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_html_webgpu_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path htmlPath = tempDir / "app.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!doctype html>
<html>
<head><title>HTML WebGPU Test</title></head>
<body>
  <canvas id="view"></canvas>
  <button id="btn" data-mode="2">Go</button>
  <script>
    const SCALE = 0.5;
    function expectedRed() { return 0.25 + SCALE; }
  </script>
  <script>
    'use strict';
    const btn = document.getElementById('btn');
    globalThis.__btnClicked = false;
    btn.onclick = () => { globalThis.__btnClicked = Number(btn.dataset.mode) === 2; };
    btn.click();

    const actx = new AudioContext();
    const osc = actx.createOscillator();
    osc.frequency.value = 220;
    const gain = actx.createGain();
    gain.gain.value = 0.2;
    const lfo = actx.createOscillator();
    lfo.frequency.value = 10;
    const depth = actx.createGain();
    depth.gain.value = 0.15;
    lfo.connect(depth).connect(gain.gain);
    lfo.start(0);
    osc.connect(gain).connect(actx.destination);
    osc.start(0);

    const buf = actx.createBuffer(1, 12000, 12000);
    const ch = buf.getChannelData(0);
    for (let i = 0; i < 12000; ++i) ch[i] = i >= 6000 ? 0.5 : 0.0;
    const bsrc = actx.createBufferSource();
    bsrc.buffer = buf;
    const bgain = actx.createGain();
    bgain.gain.value = 0.4;
    bsrc.connect(bgain).connect(actx.destination);
    bsrc.start(0, 0.5, 0.25);

    globalThis.__htmlDone = false;
    globalThis.__htmlErr = '';
    (async () => {
      try {
        const adapter = await navigator.gpu.requestAdapter();
        const device = await adapter.requestDevice();
        const canvas = document.getElementById('view');
        canvas.width = 64;
        canvas.height = 64;
        const ctx = canvas.getContext('webgpu');
        const fmt = navigator.gpu.getPreferredCanvasFormat();
        ctx.configure({ device, format: fmt, alphaMode: 'opaque' });

        const ubo = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
        if (!(ubo instanceof GPUBuffer)) throw new Error('GPUBuffer instanceof check failed');
        device.queue.writeBuffer(ubo, 0, new Float32Array([expectedRed(), 0.1, 0.8, 1.0]));

        const tex = device.createTexture({
          size: [8, 8, 2],
          format: 'rgba16float',
          usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.STORAGE_BINDING
        });
        const compCode = `
          @group(0) @binding(0) var<uniform> col: vec4f;
          @group(0) @binding(1) var dst: texture_storage_2d_array<rgba16float, write>;
          @compute @workgroup_size(1,1)
          fn main(@builtin(global_invocation_id) id: vec3u) {
            textureStore(dst, id.xy, id.z, col);
          }
        `;
        const cpipe = device.createComputePipeline({
          layout: 'auto',
          compute: { module: device.createShaderModule({ code: compCode }), entryPoint: 'main' }
        });
        const cbg = device.createBindGroup({
          layout: cpipe.getBindGroupLayout(0),
          entries: [
            { binding: 0, resource: { buffer: ubo } },
            { binding: 1, resource: tex.createView() }
          ]
        });

        const rcode = `
          @group(0) @binding(0) var src: texture_2d_array<f32>;
          @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
            let p = array<vec2f, 3>(vec2f(-1,-1), vec2f(3,-1), vec2f(-1,3));
            return vec4f(p[i], 0., 1.);
          }
          @fragment fn fs() -> @location(0) vec4f {
            return textureLoad(src, vec2u(0u, 0u), 0u, 0);
          }
        `;
        const rmod = device.createShaderModule({ code: rcode });
        const rpipe = device.createRenderPipeline({
          layout: 'auto',
          vertex: { module: rmod, entryPoint: 'vs' },
          fragment: { module: rmod, entryPoint: 'fs', targets: [{ format: fmt }] }
        });
        const rbg = device.createBindGroup({
          layout: rpipe.getBindGroupLayout(0),
          entries: [{ binding: 0, resource: tex.createView() }]
        });

        const enc = device.createCommandEncoder();
        const cp = enc.beginComputePass();
        cp.setPipeline(cpipe);
        cp.setBindGroup(0, cbg);
        cp.dispatchWorkgroups(8, 8, 2);
        cp.end();
        const rp = enc.beginRenderPass({
          colorAttachments: [{ view: ctx.getCurrentTexture().createView(), loadOp: 'clear', storeOp: 'store' }]
        });
        rp.setPipeline(rpipe);
        rp.setBindGroup(0, rbg);
        rp.draw(3);
        rp.end();
        device.queue.submit([enc.finish()]);
        globalThis.__htmlDone = true;
      } catch (e) {
        globalThis.__htmlErr = String(e && (e.message || e));
      }
    })();
  </script>
</body>
</html>
)HTML";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = htmlPath;
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, /*EnableHardwareAudio=*/false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    bool done = false;
    for (int i = 0; i < 20 && !done; ++i)
    {
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue dv = JS_GetPropertyStr(ctx, g, "__htmlDone");
        JSValue ev = JS_GetPropertyStr(ctx, g, "__htmlErr");
        done = (JS_ToBool(ctx, dv) > 0);
        if (const char* es = JS_ToCString(ctx, ev))
        {
            if (*es)
                FAIL() << "HTML WebGPU error: " << es;
            JS_FreeCString(ctx, es);
        }
        JS_FreeValue(ctx, ev);
        JS_FreeValue(ctx, dv);
        JS_FreeValue(ctx, g);
    }
    EXPECT_TRUE(done);
    EXPECT_TRUE(session.WebGpuBridge().IsActive());

    JSContext* ctx = session.JsRuntime().Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue clicked = JS_GetPropertyStr(ctx, g, "__btnClicked");
    EXPECT_TRUE(JS_ToBool(ctx, clicked) > 0);
    JS_FreeValue(ctx, clicked);
    JS_FreeValue(ctx, g);

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 64u);
    ASSERT_EQ(outH, 64u);
    const size_t idx = (32u * 64u + 32u) * 4u;
    EXPECT_GT(rgba[idx + 0], 170u); // 0.75 * 255 ~= 191
    EXPECT_LT(rgba[idx + 1], 50u);  // 0.1 * 255 ~= 25
    EXPECT_GT(rgba[idx + 2], 180u); // 0.8 * 255 ~= 204

    // Render 200 ms of WebAudio (modulated osc + 12kHz buffer at 0.5s offset)
    std::vector<float> pcm(9600 * 2u, 0.0f);
    session.Shims().AudioEngine().RenderFrames(pcm.data(), 9600);
    double rms = 0.0;
    for (float s : pcm)
    {
        ASSERT_TRUE(std::isfinite(s));
        rms += static_cast<double>(s) * s;
    }
    rms = std::sqrt(rms / static_cast<double>(pcm.size()));
    EXPECT_GT(rms, 0.05);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
#endif
}

TEST(ThreeJsRuntimeTests, OpenWaterHtmlRendersAllChaptersViaWebGpu)
{
#ifndef GE_THREEJS_HAS_WGPU
    GTEST_SKIP() << "wgpu-native unavailable";
#else
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    std::filesystem::path htmlPath;
    if (const char* envPath = std::getenv("GE_OPEN_WATER_HTML"); envPath && *envPath)
    {
        htmlPath = envPath;
    }
    else if (const char* home = std::getenv("HOME"); home && *home)
    {
        htmlPath = std::filesystem::path(home) / "Downloads" / "open-water.html";
    }
    else if (const char* userProfile = std::getenv("USERPROFILE"); userProfile && *userProfile)
    {
        htmlPath = std::filesystem::path(userProfile) / "Downloads" / "open-water.html";
    }
    if (htmlPath.empty() || !std::filesystem::is_regular_file(htmlPath))
        GTEST_SKIP() << "open-water.html not found (set GE_OPEN_WATER_HTML or place in ~/Downloads/open-water.html)";

    const std::filesystem::path tempCache =
        std::filesystem::temp_directory_path() / "lucia_threejs_open_water_cache";
    std::error_code ec;
    std::filesystem::create_directories(tempCache, ec);

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = htmlPath;
    config.ProjectRoot = htmlPath.parent_path();
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempCache;
    config.Viewport = {960, 540, 1.0, /*EnableHardwareAudio=*/false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    // Wait up to 30 ticks for async WebGPU init() + first rendered frame
    for (int i = 0; i < 30 && !session.WebGpuBridge().IsActive(); ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
    }

    EXPECT_TRUE(session.WebGpuBridge().IsActive());
    EXPECT_GE(session.WebGpuBridge().CompiledShaderModuleCount(), 10u);

    auto checkNoErrors = [&]() {
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue st = JS_GetPropertyStr(ctx, g, "stopped");
        JSValue el = JS_GetPropertyStr(ctx, g, "statusEl");
        JSValue txt = JS_GetPropertyStr(ctx, el, "textContent");
        const bool stopped = JS_ToBool(ctx, st) > 0;
        const char* txtStr = JS_ToCString(ctx, txt);
        const std::string statusText = txtStr ? txtStr : "";
        if (txtStr)
            JS_FreeCString(ctx, txtStr);
        JS_FreeValue(ctx, txt);
        JS_FreeValue(ctx, el);
        JS_FreeValue(ctx, st);
        JS_FreeValue(ctx, g);
        EXPECT_FALSE(stopped) << "open-water.html reported error: " << statusText;
    };
    checkNoErrors();

    const char* dumpDirEnv = std::getenv("GE_OPEN_WATER_DUMP_DIR");
    const std::filesystem::path dumpDir = (dumpDirEnv && *dumpDirEnv) ? std::filesystem::path(dumpDirEnv)
                                                                     : std::filesystem::path{};
    if (!dumpDir.empty())
        std::filesystem::create_directories(dumpDir, ec);

    struct ChapterSpec
    {
        const char* Key;
        const char* Code;
        const char* Name;
    };
    constexpr std::array<ChapterSpec, 5> kChapters{{
        {"1", "Digit1", "chapter1_breach.png"},
        {"2", "Digit2", "chapter2_dive.png"},
        {"3", "Digit3", "chapter3_reef.png"},
        {"4", "Digit4", "chapter4_wreck.png"},
        {"5", "Digit5", "chapter5_finale.png"},
    }};

    std::vector<std::vector<uint8_t>> chapterFrames;
    for (size_t c = 0; c < kChapters.size(); ++c)
    {
        const std::string keyJs =
            std::string("window.dispatchEvent({ type: 'keydown', key: '") + kChapters[c].Key + "', code: '" +
            kChapters[c].Code +
            "', ctrlKey: false, metaKey: false, altKey: false, repeat: false, "
            "target: document.body, preventDefault(){} });";
        ASSERT_TRUE(session.JsRuntime().EvaluateScript(keyJs, "<open-water-chapter>", error)) << error;
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        checkNoErrors();

        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
        ASSERT_EQ(outW, 960u);
        ASSERT_EQ(outH, 540u);

        double sumLum = 0.0;
        double sumLumSq = 0.0;
        const size_t pxCount = static_cast<size_t>(outW) * static_cast<size_t>(outH);
        for (size_t p = 0; p < pxCount; ++p)
        {
            const double lum = 0.2126 * rgba[p * 4u + 0u] + 0.7152 * rgba[p * 4u + 1u] + 0.0722 * rgba[p * 4u + 2u];
            sumLum += lum;
            sumLumSq += lum * lum;
        }
        const double meanLum = sumLum / static_cast<double>(pxCount);
        const double stddev = std::sqrt(std::max(0.0, sumLumSq / static_cast<double>(pxCount) - meanLum * meanLum));
        EXPECT_GT(meanLum, 5.0) << kChapters[c].Name << " is nearly black";
        EXPECT_GT(stddev, 5.0) << kChapters[c].Name << " has flat image";

        if (!chapterFrames.empty())
        {
            const auto& prev = chapterFrames.back();
            double absDiff = 0.0;
            for (size_t i = 0; i < rgba.size(); i += 4u)
            {
                absDiff += std::abs(static_cast<int>(rgba[i]) - static_cast<int>(prev[i])) +
                           std::abs(static_cast<int>(rgba[i + 1]) - static_cast<int>(prev[i + 1])) +
                           std::abs(static_cast<int>(rgba[i + 2]) - static_cast<int>(prev[i + 2]));
            }
            const double meanDiff = absDiff / static_cast<double>(pxCount * 3u);
            EXPECT_GT(meanDiff, 2.0) << kChapters[c].Name << " did not visibly change from previous chapter";
        }

        if (!dumpDir.empty())
        {
            const std::filesystem::path pngPath = dumpDir / kChapters[c].Name;
            stbi_write_png(pngPath.string().c_str(), static_cast<int>(outW), static_cast<int>(outH), 4, rgba.data(),
                           static_cast<int>(outW * 4u));
        }
        chapterFrames.push_back(std::move(rgba));
    }

    // Pause with Space so chapter keys jump to their `data-still` showcase frames:
    // '1' -> 4.1s (mid-breach), '5' -> 88.4s (macro `lastDrop` pipeline).
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "window.dispatchEvent({ type: 'keydown', key: ' ', code: 'Space', ctrlKey: false, metaKey: false, "
        "altKey: false, repeat: false, target: document.body, preventDefault(){} });",
        "<open-water-pause>", error))
        << error;
    for (const auto& still : {ChapterSpec{"1", "Digit1", "chapter1_breach_still.png"},
                              ChapterSpec{"5", "Digit5", "chapter5_finale_drop.png"}})
    {
        const std::string keyJs =
            std::string("window.dispatchEvent({ type: 'keydown', key: '") + still.Key + "', code: '" + still.Code +
            "', ctrlKey: false, metaKey: false, altKey: false, repeat: false, "
            "target: document.body, preventDefault(){} });";
        ASSERT_TRUE(session.JsRuntime().EvaluateScript(keyJs, "<open-water-still>", error)) << error;
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        checkNoErrors();

        std::vector<uint8_t> rgba;
        uint32_t outW = 0, outH = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
        ASSERT_EQ(outW, 960u);
        ASSERT_EQ(outH, 540u);

        double sumLum = 0.0;
        double sumLumSq = 0.0;
        const size_t pxCount = static_cast<size_t>(outW) * static_cast<size_t>(outH);
        for (size_t p = 0; p < pxCount; ++p)
        {
            const double lum = 0.2126 * rgba[p * 4u + 0u] + 0.7152 * rgba[p * 4u + 1u] + 0.0722 * rgba[p * 4u + 2u];
            sumLum += lum;
            sumLumSq += lum * lum;
        }
        const double meanLum = sumLum / static_cast<double>(pxCount);
        const double stddev = std::sqrt(std::max(0.0, sumLumSq / static_cast<double>(pxCount) - meanLum * meanLum));
        EXPECT_GT(meanLum, 5.0) << still.Name << " is nearly black";
        EXPECT_GT(stddev, 5.0) << still.Name << " has flat image";

        if (!dumpDir.empty())
        {
            const std::filesystem::path pngPath = dumpDir / still.Name;
            stbi_write_png(pngPath.string().c_str(), static_cast<int>(outW), static_cast<int>(outH), 4, rgba.data(),
                           static_cast<int>(outW * 4u));
        }
    }

    // Resume playback and enable ocean sounds via 'm' key, then render audio frames
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "window.dispatchEvent({ type: 'keydown', key: ' ', code: 'Space', ctrlKey: false, metaKey: false, "
        "altKey: false, repeat: false, target: document.body, preventDefault(){} });"
        "window.dispatchEvent({ type: 'keydown', key: 'm', code: 'KeyM', ctrlKey: false, metaKey: false, "
        "altKey: false, repeat: false, target: document.body, preventDefault(){} });",
        "<open-water-audio>", error))
        << error;
    ASSERT_TRUE(session.Tick(0.016f, error)) << error;
    EXPECT_TRUE(session.Shims().AudioEngine().IsRunning());
    std::vector<float> audioPcm(4800 * 2u, 0.0f);
    session.Shims().AudioEngine().RenderFrames(audioPcm.data(), 4800);
    double audioEnergy = 0.0;
    for (float s : audioPcm)
    {
        ASSERT_TRUE(std::isfinite(s));
        audioEnergy += std::abs(s);
    }
    EXPECT_GT(audioEnergy, 0.0);

    session.Stop();
    std::filesystem::remove_all(tempCache, ec);
#endif
}

TEST(ThreeJsRuntimeTests, HtmlImportMapResolvesExactAndPrefixSpecifiers)
{
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_importmap_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir / "pkg", ec);

    {
        std::ofstream out(tempDir / "helper.js", std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << "export const readBase = () => { return 40 }\n"
               "export const increment = 1\n";
    }
    {
        std::ofstream out(tempDir / "pkg" / "math.js", std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << "export function addOne(x) { return x + 1; }\n";
    }
    const std::filesystem::path htmlPath = tempDir / "index.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html>
<head>
  <title>ImportMap Test</title>
  <script type="importmap">
  {
    "imports": {
      "three": "https://cdn.example.invalid/three.module.js",
      "my-helper": "./helper.js",
      "@pkg/": "./pkg/"
    }
  }
  </script>
</head>
<body>
  <script type="module">
    import { readBase, increment } from 'my-helper';
    import { addOne } from '@pkg/math.js';
    globalThis.__importMapResult = addOne(readBase() + increment);
  </script>
</body>
</html>)HTML";
    }

    QuickJsRuntime runtime;
    std::string error;
    ModuleLoaderConfig cfg{};
    cfg.ProjectRoot = tempDir;
    ASSERT_TRUE(runtime.Initialize(cfg, error)) << error;
    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {800, 600, 1.0}, tempDir, error)) << error;
    ASSERT_TRUE(runtime.EvaluateHtmlFile(htmlPath, error)) << error;

    JSContext* ctx = runtime.Context();
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue res = JS_GetPropertyStr(ctx, global, "__importMapResult");
    int32_t val = 0;
    EXPECT_EQ(JS_ToInt32(ctx, &val, res), 0);
    EXPECT_EQ(val, 42);
    JS_FreeValue(ctx, res);
    JS_FreeValue(ctx, global);

    shims.Shutdown();
    runtime.Shutdown();
    std::filesystem::remove_all(tempDir, ec);
}

#ifdef GE_THREEJS_HAS_WGPU
TEST(ThreeJsRuntimeTests, NativeWebGpuBridgeReportsWgslCompilationErrorsAndErrorScopes)
{
    QuickJsRuntime runtime;
    std::string error;
    ASSERT_TRUE(runtime.Initialize(ModuleLoaderConfig{}, error)) << error;

    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {800, 600, 1.0}, std::filesystem::temp_directory_path(), error)) << error;

    NativeWebGpuBridge bridge;
    ASSERT_TRUE(bridge.Install(runtime, error)) << error;

    static constexpr const char* kTestJs = R"JS(
globalThis.__done = false;
globalThis.__err = '';
globalThis.__validMsgCount = -1;
globalThis.__badScopeKind = '';
globalThis.__badInfoCount = -1;
globalThis.__badHasLine = false;
globalThis.__uncapturedCount = 0;
(async () => {
    try {
        const adapter = await navigator.gpu.requestAdapter();
        const device = await adapter.requestDevice();
        device.addEventListener('uncapturederror', (ev) => {
            if (ev && ev.error && ev.error.message) globalThis.__uncapturedCount += 1;
        });

        const validMod = device.createShaderModule({
            code: '@vertex fn vs() -> @builtin(position) vec4f { return vec4f(0.0, 0.0, 0.0, 1.0); }'
        });
        const validInfo = await validMod.getCompilationInfo();
        globalThis.__validMsgCount = validInfo && Array.isArray(validInfo.messages) ? validInfo.messages.length : -1;

        device.pushErrorScope('validation');
        const badMod = device.createShaderModule({
            code: '@vertex fn vs() -> @builtin(position) vec4f { return undefined_symbol; }'
        });
        const badInfo = await badMod.getCompilationInfo();
        globalThis.__badInfoCount = badInfo && Array.isArray(badInfo.messages) ? badInfo.messages.length : 0;
        if (badInfo && badInfo.messages && badInfo.messages.length > 0) {
            const first = badInfo.messages[0];
            globalThis.__badHasLine = first.type === 'error' && first.lineNum >= 1 && String(first.message).length > 0;
        }
        const scopedErr = await device.popErrorScope();
        globalThis.__badScopeKind = scopedErr ? (scopedErr instanceof GPUValidationError ? 'validation' : 'other') : 'none';

        // Trigger one uncaptured validation error outside any error scope.
        device.createShaderModule({
            code: '@vertex fn vs_uncaptured() -> @builtin(position) vec4f { return uncaptured_missing_ident; }'
        });
    } catch (e) {
        globalThis.__err = String(e && e.stack ? e.stack : e);
    } finally {
        globalThis.__done = true;
    }
})();
)JS";

    ASSERT_TRUE(runtime.EvaluateScript(kTestJs, "<wgpu-error-test>", error)) << error;
    for (int i = 0; i < 16; ++i)
    {
        if (!runtime.DrainMicrotasks(error))
            FAIL() << error;
        JSContext* ctx = runtime.Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue doneVal = JS_GetPropertyStr(ctx, g, "__done");
        const bool done = JS_ToBool(ctx, doneVal) > 0;
        JS_FreeValue(ctx, doneVal);
        JS_FreeValue(ctx, g);
        if (done)
            break;
    }

    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    auto getStr = [&](const char* k) {
        JSValue v = JS_GetPropertyStr(ctx, g, k);
        std::string s;
        if (const char* c = JS_ToCString(ctx, v))
        {
            s = c;
            JS_FreeCString(ctx, c);
        }
        JS_FreeValue(ctx, v);
        return s;
    };
    auto getI32 = [&](const char* k) {
        JSValue v = JS_GetPropertyStr(ctx, g, k);
        int32_t out = -1;
        JS_ToInt32(ctx, &out, v);
        JS_FreeValue(ctx, v);
        return out;
    };

    EXPECT_EQ(getStr("__err"), "");
    EXPECT_EQ(getI32("__validMsgCount"), 0);
    EXPECT_EQ(getStr("__badScopeKind"), "validation");
    EXPECT_GE(getI32("__badInfoCount"), 1);
    EXPECT_FALSE(bridge.DrainUncapturedErrors().empty());
    EXPECT_FALSE(bridge.LastError().empty());
    JS_FreeValue(ctx, g);

    bridge.Shutdown();
    shims.Shutdown();
    runtime.Shutdown();
}

TEST(ThreeJsRuntimeTests, NativeWebGpuBridgeAsyncReadbackRingPresentsConsecutiveFrames)
{
    QuickJsRuntime runtime;
    std::string error;
    ASSERT_TRUE(runtime.Initialize(ModuleLoaderConfig{}, error)) << error;

    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {800, 600, 1.0}, std::filesystem::temp_directory_path(), error)) << error;

    NativeWebGpuBridge bridge;
    ASSERT_TRUE(bridge.Install(runtime, error)) << error;

    static constexpr const char* kSetupJs = R"JS(
globalThis.__ready = false;
globalThis.__err = '';
(async () => {
    try {
        const adapter = await navigator.gpu.requestAdapter();
        const device = await adapter.requestDevice();
        const canvas = document.createElement('canvas');
        canvas.width = 32;
        canvas.height = 32;
        const ctx = canvas.getContext('webgpu');
        const fmt = navigator.gpu.getPreferredCanvasFormat();
        ctx.configure({ device, format: fmt, alphaMode: 'opaque' });
        globalThis.__renderClear = (r, g, b) => {
            const enc = device.createCommandEncoder();
            const rp = enc.beginRenderPass({
                colorAttachments: [{
                    view: ctx.getCurrentTexture().createView(),
                    clearValue: { r, g, b, a: 1.0 },
                    loadOp: 'clear',
                    storeOp: 'store',
                }],
            });
            rp.end();
            device.queue.submit([enc.finish()]);
        };
        globalThis.__ready = true;
    } catch (e) {
        globalThis.__err = String(e);
    }
})();
)JS";

    ASSERT_TRUE(runtime.EvaluateScript(kSetupJs, "<wgpu-ring-setup>", error)) << error;
    ASSERT_TRUE(runtime.DrainMicrotasks(error)) << error;

    struct FrameExpect
    {
        float R;
        float G;
        float B;
        uint8_t ExpectR;
        uint8_t ExpectG;
        uint8_t ExpectB;
        bool ForceSync;
    };
    const FrameExpect frames[] = {
        {1.0f, 0.0f, 0.0f, 255, 0, 0, false},
        {0.0f, 1.0f, 0.0f, 0, 255, 0, true},
        {0.0f, 0.0f, 1.0f, 0, 0, 255, true},
        {1.0f, 1.0f, 0.0f, 255, 255, 0, true},
    };

    for (size_t i = 0; i < std::size(frames); ++i)
    {
        const FrameExpect& f = frames[i];
        const std::string callJs = "__renderClear(" + std::to_string(f.R) + ", " + std::to_string(f.G) + ", " +
                                   std::to_string(f.B) + ");";
        ASSERT_TRUE(runtime.EvaluateScript(callJs, "<wgpu-ring-frame>", error)) << error;
        std::vector<uint8_t> rgba;
        uint32_t w = 0;
        uint32_t h = 0;
        ASSERT_TRUE(bridge.ConsumeDirtyFrame(rgba, w, h, f.ForceSync)) << "Frame " << i << " did not present";
        ASSERT_EQ(w, 32u);
        ASSERT_EQ(h, 32u);
        ASSERT_EQ(rgba.size(), 32u * 32u * 4u);
        EXPECT_NEAR(rgba[0], f.ExpectR, 3) << "Frame " << i << " red";
        EXPECT_NEAR(rgba[1], f.ExpectG, 3) << "Frame " << i << " green";
        EXPECT_NEAR(rgba[2], f.ExpectB, 3) << "Frame " << i << " blue";
    }

    bridge.Shutdown();
    shims.Shutdown();
    runtime.Shutdown();
}
#endif

#ifdef GE_THREEJS_HAS_EDITOR_SDK
TEST(ThreeJsRuntimeTests, ThreeJsEditorPluginReflectsHtmlPageControlsAndHotReloads)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_editor_controls_hotreload_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path htmlPath = tempDir / "controls.html";

    auto writeHtmlV1 = [&]() {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html>
<head><title>Controls V1</title></head>
<body>
  <label for="swell">Swell</label>
  <input type="range" id="swell" min="0.1" max="2.0" step="0.05" value="0.5">
  <label for="fx">Enable FX</label>
  <input type="checkbox" id="fx" checked>
  <button id="go">InitialGo</button>
  <script type="module">
    const sw = document.getElementById('swell');
    const fx = document.getElementById('fx');
    const go = document.getElementById('go');
    const updateLabel = () => {
      go.textContent = 'S:' + Number(sw.value).toFixed(2) + ':C:' + (fx.checked ? '1' : '0');
    };
    sw.addEventListener('input', updateLabel);
    fx.addEventListener('change', updateLabel);
    go.addEventListener('click', () => {
      const tag = document.createElement('button');
      tag.textContent = 'ClickedDone';
      document.body.appendChild(tag);
    });
  </script>
</body>
</html>)HTML";
    };
    writeHtmlV1();

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct EngineCleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~EngineCleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, tempDir};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    Editor::EditorHostServices host{};
    host.IsPlayingOrPaused = [] { return false; };
    host.IsPaused = [] { return false; };
    plugin.RegisterInspectors();
    plugin.OnEditorAttach(host);

    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", htmlPath.string()}}, status));
    ASSERT_TRUE(status.value("running", false));

    ECS::World* world = engine.GetPrimaryWorld();
    ASSERT_NE(world, nullptr);
    ECS::EntityHandle sceneEntity{};
    world->Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&](ECS::EntityHandle e, const Components::ThreeJsScene&) { sceneEntity = e; });
    ASSERT_TRUE(sceneEntity.IsValid());

    InspectorFn* fn = InspectorRegistry::Get().TryGetComponentInspector<Components::ThreeJsScene>();
    ASSERT_NE(fn, nullptr);

    auto collectUi = [](const UIElement& root, std::string& outText, Slider*& outSwell, Toggle*& outFx,
                        Button*& outGo) {
        std::function<void(const UIElement&)> walk = [&](const UIElement& el) {
            if (const auto* lbl = dynamic_cast<const Label*>(&el))
                outText += lbl->GetText() + "\n";
            if (const auto* fld = dynamic_cast<const Foldout*>(&el))
                outText += fld->GetTitle() + "\n";
            if (auto* btn = const_cast<Button*>(dynamic_cast<const Button*>(&el)))
            {
                outText += btn->GetText() + "\n";
                if (btn->GetText() == "InitialGo")
                    outGo = btn;
            }
            if (auto* sl = const_cast<Slider*>(dynamic_cast<const Slider*>(&el)))
            {
                if (std::abs(sl->GetMin() - 0.1f) < 0.01f && std::abs(sl->GetMax() - 2.0f) < 0.01f)
                    outSwell = sl;
            }
            if (auto* tg = const_cast<Toggle*>(dynamic_cast<const Toggle*>(&el)))
            {
                if (tg->IsChecked() && !outFx)
                    outFx = tg;
            }
            for (const auto& ch : el.GetChildren())
                walk(*ch);
        };
        walk(root);
    };

    auto buildAndInspect = [&](std::string& outText, Slider*& outSwell, Toggle*& outFx, Button*& outGo) {
        auto root = std::make_unique<UIElement>();
        InspectorContext ctx{};
        ctx.Parent = root.get();
        ctx.World = world;
        ctx.Entity = sceneEntity;
        ctx.GetWorld = [world]() { return world; };
        (*fn)(ctx);
        collectUi(*root, outText, outSwell, outFx, outGo);
        return root;
    };

    std::string uiText1;
    Slider* swellSlider = nullptr;
    Toggle* fxToggle = nullptr;
    Button* goBtn = nullptr;
    auto root1 = buildAndInspect(uiText1, swellSlider, fxToggle, goBtn);
    EXPECT_NE(uiText1.find("Page Controls"), std::string::npos);
    EXPECT_NE(uiText1.find("Swell"), std::string::npos);
    EXPECT_NE(uiText1.find("Enable FX"), std::string::npos);
    EXPECT_NE(uiText1.find("InitialGo"), std::string::npos);
    ASSERT_NE(swellSlider, nullptr);
    ASSERT_NE(goBtn, nullptr);

    // Exercise reflected slider, toggle, and button interactions against the live HTML DOM.
    swellSlider->SetValue(1.25f);
    if (fxToggle)
        fxToggle->SetValue(false);
    goBtn->TriggerClick();

    std::string uiText2;
    Slider* dummySl = nullptr;
    Toggle* dummyTg = nullptr;
    Button* dummyBtn = nullptr;
    auto root2 = buildAndInspect(uiText2, dummySl, dummyTg, dummyBtn);
    EXPECT_NE(uiText2.find("S:1.25:"), std::string::npos);
    EXPECT_NE(uiText2.find("ClickedDone"), std::string::npos);

    // Overwrite HTML file and pump OnEditorUpdate past the 250ms watcher debounce to verify hot-reload.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html><head><title>Controls V2</title></head>
<body><button id="reloaded">ReloadedV2</button></body></html>)HTML";
    }

    bool reloaded = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        plugin.OnEditorUpdate();
        std::string pollText;
        Slider* sl = nullptr;
        Toggle* tg = nullptr;
        Button* btn = nullptr;
        auto rootPoll = buildAndInspect(pollText, sl, tg, btn);
        if (pollText.find("ReloadedV2") != std::string::npos)
        {
            reloaded = true;
            break;
        }
    }
    EXPECT_TRUE(reloaded) << "FileWatcher hot-reload did not refresh HTML entry within timeout";
}
#endif

TEST(ThreeJsRuntimeTests, GlslTranspilerCompilesGlsl300EsWithFlatVaryingsAndTextureCalls)
{
    static constexpr const char* kVs300 = R"GLSL(
        #version 300 es
        precision highp float;
        layout(location = 0) in vec3 position;
        in vec2 uv;
        in vec4 aTint;
        uniform mat4 uCustomXform;
        out vec2 vUv;
        out vec4 vTint;
        flat out int vLayerId;
        void main() {
            vUv = uv;
            vTint = aTint;
            vLayerId = 2;
            gl_Position = projectionMatrix * modelViewMatrix * uCustomXform * vec4(position, 1.0);
        }
    )GLSL";

    static constexpr const char* kFs300 = R"GLSL(
        #version 300 es
        precision highp float;
        in vec2 vUv;
        in vec4 vTint;
        flat in int vLayerId;
        uniform sampler2D uAlbedo;
        uniform samplerCube uEnv;
        layout(location = 0) out vec4 fragColor;
        void main() {
            vec4 tex = texture(uAlbedo, vUv);
            vec4 env = textureLod(uEnv, vec3(0.0, 1.0, 0.0), 0.0);
            float scale = (vLayerId == 2) ? 1.0 : 0.25;
            fragColor = vec4((tex.rgb + env.rgb * 0.1) * vTint.rgb * scale, 1.0);
        }
    )GLSL";

    const TranspiledProgram prog = GlslTranspiler::Transpile(kVs300, kFs300);
    ASSERT_TRUE(prog.Success) << prog.Error;
    EXPECT_EQ(prog.ColorOutputCount, 1u);
    EXPECT_NE(prog.VertexGlsl450.find("flat out int vLayerId"), std::string::npos) << prog.VertexGlsl450;
    EXPECT_NE(prog.FragmentGlsl450.find("flat in int vLayerId"), std::string::npos) << prog.FragmentGlsl450;
    EXPECT_NE(prog.FragmentGlsl450.find("_ge_tex(uAlbedo"), std::string::npos) << prog.FragmentGlsl450;

    if (Rendering::ShaderCompileService::IsCompilerAvailable())
    {
        const std::filesystem::path cacheRoot =
            std::filesystem::temp_directory_path() / "lucia_threejs_glsl300_cache";
        std::error_code ec;
        std::filesystem::remove_all(cacheRoot, ec);
        std::filesystem::create_directories(cacheRoot, ec);
        CompileTranspiledPairToSpirV("ThreeJs.Glsl300EsFlatVarying", prog, cacheRoot);
        std::filesystem::remove_all(cacheRoot, ec);
    }
}

TEST(ThreeJsRuntimeTests, NativeWebGL2MultiPassFloatTargetsFlipYAndJsArrayUniforms)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_webgl2_multipass_gaps_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
const canvas = document.createElement('canvas');
const gl = canvas.getContext('webgl2');
if (!(gl instanceof WebGL2RenderingContext)) {
    throw new Error('Expected native WebGL2RenderingContext');
}

// 1. Verify getInternalformatParameter + samplerParameterf exist and succeed.
if (typeof gl.getInternalformatParameter !== 'function') {
    throw new Error('Missing gl.getInternalformatParameter');
}
if (typeof gl.samplerParameterf !== 'function') {
    throw new Error('Missing gl.samplerParameterf');
}
const sampleCounts = gl.getInternalformatParameter(gl.RENDERBUFFER, gl.RGBA8, gl.SAMPLES);
if (!sampleCounts || sampleCounts.length === 0) {
    throw new Error('Expected non-empty MSAA sample counts for RGBA8');
}
const smp = gl.createSampler();
gl.samplerParameterf(smp, gl.TEXTURE_MIN_LOD, 0.0);
gl.samplerParameterf(smp, gl.TEXTURE_MAX_LOD, 4.0);
gl.deleteSampler(smp);

// 2. Verify clearBufferfv accepts a plain JS Array on an offscreen RGBA16F FBO.
const fbo = gl.createFramebuffer();
const fboTex = gl.createTexture();
gl.bindTexture(gl.TEXTURE_2D, fboTex);
gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA16F, 4, 4);
gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, fboTex, 0);
gl.clearBufferfv(gl.COLOR, 0, [0.1, 0.9, 0.2, 1.0]);
const cleared = new Float32Array(4);
gl.readPixels(1, 1, 1, 1, gl.RGBA, gl.FLOAT, cleared);
if (cleared[1] < 0.8 || cleared[0] > 0.25) {
    throw new Error('clearBufferfv with plain JS Array failed: ' + Array.from(cleared).join(','));
}
gl.bindFramebuffer(gl.FRAMEBUFFER, null);
gl.deleteFramebuffer(fbo);
gl.deleteTexture(fboTex);

// 3. Verify uniformMatrix4fv accepts a plain JS Array AND FloatType texImage2D honors UNPACK_FLIP_Y_WEBGL
//    across a 2-pass RGBA16F render target -> default FBO GLSL 300 es shader pipeline.
canvas.width = 64;
canvas.height = 64;
gl.viewport(0, 0, 64, 64);

const compile = (type, src) => {
    const s = gl.createShader(type);
    gl.shaderSource(s, src);
    gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {
        throw new Error('Shader compile failed: ' + gl.getShaderInfoLog(s));
    }
    return s;
};
const link = (vsSrc, fsSrc) => {
    const p = gl.createProgram();
    gl.attachShader(p, compile(gl.VERTEX_SHADER, vsSrc));
    gl.attachShader(p, compile(gl.FRAGMENT_SHADER, fsSrc));
    gl.linkProgram(p);
    if (!gl.getProgramParameter(p, gl.LINK_STATUS)) {
        throw new Error('Program link failed: ' + gl.getProgramInfoLog(p));
    }
    return p;
};

const prog = link(
`#version 300 es
in vec2 aPos;
in vec2 aUv;
uniform mat4 uMat;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = uMat * vec4(aPos, 0.0, 1.0);
}`,
`#version 300 es
precision highp float;
in vec2 vUv;
uniform sampler2D uTex;
out vec4 fragColor;
void main() {
    fragColor = texture(uTex, vUv);
}`);

const vao = gl.createVertexArray();
gl.bindVertexArray(vao);
const vbo = gl.createBuffer();
gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([
    -1, -1, 0, 0,
     1, -1, 1, 0,
    -1,  1, 0, 1,
     1,  1, 1, 1,
]), gl.STATIC_DRAW);
const posLoc = gl.getAttribLocation(prog, 'aPos');
const uvLoc = gl.getAttribLocation(prog, 'aUv');
gl.enableVertexAttribArray(posLoc);
gl.vertexAttribPointer(posLoc, 2, gl.FLOAT, false, 16, 0);
gl.enableVertexAttribArray(uvLoc);
gl.vertexAttribPointer(uvLoc, 2, gl.FLOAT, false, 16, 8);

// Upload RGBA32F texture with UNPACK_FLIP_Y_WEBGL = true:
// Row 0 = RED (1,0,0,1), Row 1 = GREEN (0,1,0,1).
// With UNPACK_FLIP_Y_WEBGL = true, row 0 flips to top (UV y=1) and row 1 flips to bottom (UV y=0).
const floatTex = gl.createTexture();
gl.activeTexture(gl.TEXTURE0);
gl.bindTexture(gl.TEXTURE_2D, floatTex);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 1);
gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA32F, 2, 2, 0, gl.RGBA, gl.FLOAT, new Float32Array([
    1, 0, 0, 1,   1, 0, 0, 1,
    0, 1, 0, 1,   0, 1, 0, 1,
]));
gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 0);

// Pass 1: render into RGBA16F offscreen FBO using uniformMatrix4fv with plain JS Array identity.
const rtTex = gl.createTexture();
gl.bindTexture(gl.TEXTURE_2D, rtTex);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
gl.texStorage2D(gl.TEXTURE_2D, 1, gl.RGBA16F, 64, 64);
const rtFbo = gl.createFramebuffer();
gl.bindFramebuffer(gl.FRAMEBUFFER, rtFbo);
gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, rtTex, 0);

gl.useProgram(prog);
const matLoc = gl.getUniformLocation(prog, 'uMat');
gl.uniformMatrix4fv(matLoc, false, [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]);
gl.uniform1i(gl.getUniformLocation(prog, 'uTex'), 0);
gl.bindTexture(gl.TEXTURE_2D, floatTex);
gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

// Pass 2: sample RGBA16F render target into default framebuffer.
gl.bindFramebuffer(gl.FRAMEBUFFER, null);
gl.bindTexture(gl.TEXTURE_2D, rtTex);
gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

const err = gl.getError();
if (err !== 0) {
    throw new Error('GL error after multi-pass FloatType+HalfFloatType+GLSL3 render: 0x' + err.toString(16));
}
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 64u);
    ASSERT_EQ(outH, 64u);

    // Top row (y = 8) should be RED (row 0 of input after flipY=true).
    const size_t topIdx = (8u * 64u + 32u) * 4u;
    EXPECT_GT(rgba[topIdx + 0], 200u);
    EXPECT_LT(rgba[topIdx + 1], 40u);

    // Bottom row (y = 56) should be GREEN (row 1 of input after flipY=true).
    const size_t botIdx = (56u * 64u + 32u) * 4u;
    EXPECT_GT(rgba[botIdx + 1], 200u);
    EXPECT_LT(rgba[botIdx + 0], 40u);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, ThreeJsPackageDiscoversDisjointRuntimeAndEditorModules)
{
    const std::filesystem::path pkgRoot = std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Packages/threejs-runtime";
    const std::vector<GameEngine::DiscoveredPackageModule> modules =
        GameEngine::DiscoverPackageCodeModules(pkgRoot, "threejs-runtime");
    bool hasCppRuntime = false;
    bool hasCppEditor = false;
    for (const auto& mod : modules)
    {
        if (mod.Lang != GameEngine::PackageModuleRecord::ModuleLang::Cpp)
            continue;
        if (mod.Kind == GameEngine::PackageModuleRecord::ModuleKind::Runtime)
        {
            hasCppRuntime = true;
            EXPECT_EQ(mod.RootDir.filename(), "Native");
        }
        else if (mod.Kind == GameEngine::PackageModuleRecord::ModuleKind::Editor)
        {
            hasCppEditor = true;
            EXPECT_EQ(mod.RootDir.filename(), "Editor");
        }
    }
    EXPECT_TRUE(hasCppRuntime);
    EXPECT_TRUE(hasCppEditor);
}

TEST(ThreeJsRuntimeTests, CdnThreeUrlsAndImportMapRemapOfflineToLocalBundle)
{
    const std::filesystem::path threeRoot =
        std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three";
    if (!std::filesystem::exists(threeRoot / "build" / "three.module.js"))
        GTEST_SKIP() << "Local three package not installed under Apps/WebLibrary/ts/node_modules/three";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_cdn_remap_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path htmlPath = tempDir / "cdn_demo.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html>
<head>
  <title>CDN Offline Remap</title>
  <script type="importmap">
  {
    "imports": {
      "three-cdn": "https://cdn.jsdelivr.net/npm/three@0.172.0/build/three.module.js",
      "cdn-addons/": "https://unpkg.com/three@0.172.0/examples/jsm/"
    }
  }
  </script>
</head>
<body>
  <script type="module">
    import { Vector3 } from 'three-cdn';
    import { OrbitControls } from 'cdn-addons/controls/OrbitControls.js';
    import { Color } from 'https://esm.sh/three@0.172.0/build/three.module.js';
    const v = new Vector3(3, 4, 0);
    const c = new Color(0xff0000);
    globalThis.__cdnOfflineOk = (v.length() === 5) && (c.r === 1) && (typeof OrbitControls === 'function');
  </script>
</body>
</html>)HTML";
    }

    QuickJsRuntime runtime;
    std::string error;
    ModuleLoaderConfig cfg{};
    cfg.ThreeRoot = threeRoot;
    cfg.ProjectRoot = tempDir;
    ASSERT_TRUE(runtime.Initialize(cfg, error)) << error;
    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {800, 600, 1.0}, tempDir, error)) << error;
    ASSERT_TRUE(runtime.EvaluateHtmlFile(htmlPath, error)) << error;

    JSContext* ctx = runtime.Context();
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue okVal = JS_GetPropertyStr(ctx, global, "__cdnOfflineOk");
    EXPECT_GT(JS_ToBool(ctx, okVal), 0);
    JS_FreeValue(ctx, okVal);
    JS_FreeValue(ctx, global);

    shims.Shutdown();
    runtime.Shutdown();
    std::filesystem::remove_all(tempDir, ec);
}

#ifdef GE_THREEJS_HAS_WGPU
TEST(ThreeJsRuntimeTests, ResizeObserverAndWebGpuRenderBundlesAndQueueWorkDone)
{
    QuickJsRuntime runtime;
    std::string error;
    ASSERT_TRUE(runtime.Initialize(ModuleLoaderConfig{}, error)) << error;

    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {320, 240, 1.0}, std::filesystem::temp_directory_path(), error)) << error;

    NativeWebGpuBridge bridge;
    ASSERT_TRUE(bridge.Install(runtime, error)) << error;

    static constexpr const char* kJs = R"JS(
globalThis.__done = false;
globalThis.__err = '';
globalThis.__obsSizes = [];
(async () => {
    try {
        const canvas = document.createElement('canvas');
        canvas.width = 64;
        canvas.height = 64;
        const obs = new ResizeObserver((entries) => {
            for (const entry of entries) {
                globalThis.__obsSizes.push([entry.contentRect.width, entry.contentRect.height]);
            }
        });
        obs.observe(canvas);
        await Promise.resolve();

        const adapter = await navigator.gpu.requestAdapter();
        const device = await adapter.requestDevice();
        const ctx = canvas.getContext('webgpu');
        const fmt = navigator.gpu.getPreferredCanvasFormat();
        ctx.configure({ device, format: fmt, alphaMode: 'opaque' });

        const mod = device.createShaderModule({
            code: `
                @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
                    let p = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));
                    return vec4f(p[i], 0.0, 1.0);
                }
                @fragment fn fs() -> @location(0) vec4f {
                    return vec4f(0.0, 1.0, 0.25, 1.0);
                }
            `,
        });
        const pipe = device.createRenderPipeline({
            layout: 'auto',
            vertex: { module: mod, entryPoint: 'vs' },
            fragment: { module: mod, entryPoint: 'fs', targets: [{ format: fmt }] },
        });
        const rbe = device.createRenderBundleEncoder({ colorFormats: [fmt] });
        if (!(rbe instanceof GPURenderBundleEncoder)) throw new Error('GPURenderBundleEncoder proto failed');
        rbe.setPipeline(pipe);
        rbe.draw(3, 1, 0, 0);
        const bundle = rbe.finish();
        if (!(bundle instanceof GPURenderBundle)) throw new Error('GPURenderBundle proto failed');

        const enc = device.createCommandEncoder();
        const rp = enc.beginRenderPass({
            colorAttachments: [{
                view: ctx.getCurrentTexture().createView(),
                clearValue: { r: 0, g: 0, b: 0, a: 1 },
                loadOp: 'clear',
                storeOp: 'store',
            }],
        });
        rp.executeBundles([bundle]);
        rp.end();
        device.queue.submit([enc.finish()]);
        await device.queue.onSubmittedWorkDone();

        globalThis.__canvasRef = canvas;
    } catch (e) {
        globalThis.__err = String(e && e.stack ? e.stack : e);
    } finally {
        globalThis.__done = true;
    }
})();
)JS";

    ASSERT_TRUE(runtime.EvaluateScript(kJs, "<wgpu-bundle-resize-test>", error)) << error;
    for (int i = 0; i < 16; ++i)
    {
        if (!runtime.DrainMicrotasks(error))
            FAIL() << error;
        JSContext* ctx = runtime.Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue d = JS_GetPropertyStr(ctx, g, "__done");
        const bool done = JS_ToBool(ctx, d) > 0;
        JS_FreeValue(ctx, d);
        JS_FreeValue(ctx, g);
        if (done)
            break;
    }

    // Trigger a viewport resize after resizing canvas dimensions and confirm ResizeObserver fires.
    ASSERT_TRUE(runtime.EvaluateScript("if (__canvasRef) { __canvasRef.width = 640; __canvasRef.height = 360; }",
                                       "<wgpu-resize-canvas>", error))
        << error;
    shims.ResizeViewport(640, 360, 1.0);

    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue errVal = JS_GetPropertyStr(ctx, g, "__err");
    if (const char* es = JS_ToCString(ctx, errVal))
    {
        EXPECT_STREQ(es, "");
        JS_FreeCString(ctx, es);
    }
    JS_FreeValue(ctx, errVal);

    JSValue sizesVal = JS_GetPropertyStr(ctx, g, "__obsSizes");
    int32_t obsLen = 0;
    JSValue lenVal = JS_GetPropertyStr(ctx, sizesVal, "length");
    JS_ToInt32(ctx, &obsLen, lenVal);
    JS_FreeValue(ctx, lenVal);
    ASSERT_GE(obsLen, 2);
    JSValue lastEntry = JS_GetPropertyUint32(ctx, sizesVal, static_cast<uint32_t>(obsLen - 1));
    JSValue wVal = JS_GetPropertyUint32(ctx, lastEntry, 0);
    JSValue hVal = JS_GetPropertyUint32(ctx, lastEntry, 1);
    int32_t obsW = 0, obsH = 0;
    JS_ToInt32(ctx, &obsW, wVal);
    JS_ToInt32(ctx, &obsH, hVal);
    EXPECT_EQ(obsW, 640);
    EXPECT_EQ(obsH, 360);
    JS_FreeValue(ctx, wVal);
    JS_FreeValue(ctx, hVal);
    JS_FreeValue(ctx, lastEntry);
    JS_FreeValue(ctx, sizesVal);
    JS_FreeValue(ctx, g);

    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    ASSERT_TRUE(bridge.ConsumeDirtyFrame(rgba, w, h, true));
    ASSERT_EQ(w, 64u);
    ASSERT_EQ(h, 64u);
    EXPECT_LT(rgba[0], 10u);
    EXPECT_GT(rgba[1], 240u);
    EXPECT_NEAR(rgba[2], 64u, 4u);

    bridge.Shutdown();
    shims.Shutdown();
    runtime.Shutdown();
}
#endif

TEST(ThreeJsRuntimeTests, ThreeJsSceneSchemaPersistsResolutionScale)
{
    RegisterThreeJsSceneComponentAndSchema();

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_resolution_scale_schema_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path scenePath = tempDir / "threejs_res_scale.scene";

    ECS::World worldA;
    const ECS::EntityHandle rootA = worldA.CreateEntity();
    ASSERT_TRUE(worldA.IsValid(rootA));
    worldA.AddComponentImmediate(rootA, Components::Name{Components::MakeName("Three.js Scene")});
    Components::ThreeJsScene src{};
    SetEntryScript(src, "Scripts/res.mjs");
    src.ResolutionScale = 0.65f;
    worldA.AddComponentImmediate(rootA, src);

    Scene::SceneWriteOptions writeOpts{};
    writeOpts.ensureSceneEntityTags = true;
    const Scene::SceneIOResult writeRes = Scene::WriteSceneFile(worldA, scenePath, writeOpts);
    ASSERT_TRUE(static_cast<bool>(writeRes)) << (writeRes.Error ? writeRes.Error->message : "unknown save error");

    ECS::World worldB;
    const Scene::SceneInstantiateResult readRes = Scene::ReadSceneInto(worldB, scenePath);
    ASSERT_TRUE(static_cast<bool>(readRes)) << (readRes.Error ? readRes.Error->message : "unknown read error");

    ECS::EntityHandle rootB{};
    worldB.Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&rootB](ECS::EntityHandle e, const Components::ThreeJsScene&) {
            if (!rootB.IsValid())
                rootB = e;
        });
    ASSERT_TRUE(worldB.IsValid(rootB));
    const auto* loaded = worldB.GetComponent<Components::ThreeJsScene>(rootB);
    ASSERT_NE(loaded, nullptr);
    EXPECT_NEAR(loaded->ResolutionScale, 0.65f, 1e-4f);

    std::filesystem::remove_all(tempDir, ec);
}

#ifdef GE_THREEJS_HAS_EDITOR_SDK
TEST(ThreeJsRuntimeTests, ThreeJsEditorPluginReflectsSelectColorNumberOutputAndPressedButtons)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_rich_page_controls_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path htmlPath = tempDir / "rich_controls.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html>
<head><title>Rich Controls</title></head>
<body>
  <label for="preset">Preset</label>
  <select id="preset">
    <option value="day">Day</option>
    <option value="night">Night</option>
  </select>
  <label for="tint">Tint</label>
  <input type="color" id="tint" value="#112233">
  <label for="speed">Speed</label>
  <input type="number" id="speed" min="0" max="10" value="2">
  <output id="speed_out" for="speed">2.0</output>
  <button id="mode" aria-pressed="true">ActiveMode</button>
  <script type="module">
    const sel = document.getElementById('preset');
    const col = document.getElementById('tint');
    const num = document.getElementById('speed');
    const out = document.getElementById('speed_out');
    const btn = document.getElementById('mode');
    const syncOut = () => {
      out.textContent = sel.value + '|' + col.value + '|' + Number(num.value).toFixed(1);
    };
    sel.addEventListener('change', syncOut);
    col.addEventListener('change', syncOut);
    num.addEventListener('change', syncOut);
    btn.addEventListener('click', () => {
      const next = btn.getAttribute('aria-pressed') !== 'true';
      btn.setAttribute('aria-pressed', next ? 'true' : 'false');
      btn.textContent = next ? 'ActiveMode' : 'IdleMode';
    });
  </script>
</body>
</html>)HTML";
    }

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct CleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~CleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, tempDir};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    Editor::EditorHostServices host{};
    host.IsPlayingOrPaused = [] { return false; };
    host.IsPaused = [] { return false; };
    plugin.RegisterInspectors();
    plugin.OnEditorAttach(host);

    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", htmlPath.string()}}, status));
    ASSERT_TRUE(status.value("running", false));

    ECS::World* world = engine.GetPrimaryWorld();
    ASSERT_NE(world, nullptr);
    ECS::EntityHandle sceneEntity{};
    world->Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&](ECS::EntityHandle e, const Components::ThreeJsScene&) { sceneEntity = e; });
    ASSERT_TRUE(sceneEntity.IsValid());

    InspectorFn* fn = InspectorRegistry::Get().TryGetComponentInspector<Components::ThreeJsScene>();
    ASSERT_NE(fn, nullptr);

    struct UiRefs
    {
        std::string Text;
        Dropdown* PresetDropdown = nullptr;
        TextField* ColorHexField = nullptr;
        FloatField* SpeedField = nullptr;
        Button* ModeBtn = nullptr;
        Slider* ResolutionSlider = nullptr;
    };

    auto inspectNow = [&]() {
        UiRefs refs;
        auto root = std::make_unique<UIElement>();
        InspectorContext ctx{};
        ctx.Parent = root.get();
        ctx.World = world;
        ctx.Entity = sceneEntity;
        ctx.GetWorld = [world]() { return world; };
        (*fn)(ctx);

        std::function<void(const UIElement&)> walk = [&](const UIElement& el) {
            if (const auto* lbl = dynamic_cast<const Label*>(&el))
                refs.Text += lbl->GetText() + "\n";
            if (const auto* fld = dynamic_cast<const Foldout*>(&el))
                refs.Text += fld->GetTitle() + "\n";
            if (auto* btn = const_cast<Button*>(dynamic_cast<const Button*>(&el)))
            {
                refs.Text += btn->GetText() + "\n";
                if (btn->GetText() == "ActiveMode" || btn->GetText() == "IdleMode")
                    refs.ModeBtn = btn;
            }
            if (auto* dd = const_cast<Dropdown*>(dynamic_cast<const Dropdown*>(&el)))
                refs.PresetDropdown = dd;
            if (auto* tf = const_cast<TextField*>(dynamic_cast<const TextField*>(&el)))
            {
                if (!tf->GetValue().empty() && tf->GetValue()[0] == '#')
                    refs.ColorHexField = tf;
            }
            if (auto* ff = const_cast<FloatField*>(dynamic_cast<const FloatField*>(&el)))
            {
                if (std::abs(ff->GetValue() - 2.0f) < 0.01f)
                    refs.SpeedField = ff;
            }
            if (auto* sl = const_cast<Slider*>(dynamic_cast<const Slider*>(&el)))
            {
                if (std::abs(sl->GetMin() - 0.25f) < 0.01f && std::abs(sl->GetMax() - 2.0f) < 0.01f)
                    refs.ResolutionSlider = sl;
            }
            for (const auto& ch : el.GetChildren())
                walk(*ch);
        };
        walk(*root);
        return std::make_pair(std::move(root), refs);
    };

    auto [root1, refs1] = inspectNow();
    EXPECT_NE(refs1.Text.find("Resolution Scale"), std::string::npos);
    EXPECT_NE(refs1.Text.find("2.0"), std::string::npos);
    ASSERT_NE(refs1.ResolutionSlider, nullptr);
    ASSERT_NE(refs1.PresetDropdown, nullptr);
    ASSERT_NE(refs1.ColorHexField, nullptr);
    ASSERT_NE(refs1.SpeedField, nullptr);
    ASSERT_NE(refs1.ModeBtn, nullptr);
    EXPECT_TRUE(refs1.ModeBtn->HasClass("primary"));
    EXPECT_EQ(refs1.ColorHexField->GetValue(), "#112233");

    refs1.PresetDropdown->SetSelectedValue("night");
    refs1.ColorHexField->SetValue("#445566");
    refs1.ColorHexField->NotifyValueChanged();
    refs1.SpeedField->SetValue(4.5f);
    refs1.SpeedField->NotifyValueChanged();
    refs1.ModeBtn->TriggerClick();

    auto [root2, refs2] = inspectNow();
    EXPECT_NE(refs2.Text.find("night|#445566|4.5"), std::string::npos) << refs2.Text;
    EXPECT_NE(refs2.Text.find("IdleMode"), std::string::npos);
    ASSERT_NE(refs2.ModeBtn, nullptr);
    EXPECT_TRUE(refs2.ModeBtn->HasClass("secondary"));
}
#endif

TEST(ThreeJsRuntimeTests, ThreeJsSceneComponentRemainsCompactAndRoundTripsOutOfLineData)
{
    static_assert(std::is_trivially_copyable_v<Components::ThreeJsScene>);
    static_assert(sizeof(Components::ThreeJsScene) <= 256);
    EXPECT_LE(sizeof(Components::ThreeJsScene), 256u);

    RegisterThreeJsSceneComponent();
    RegisterThreeJsSceneSchema();

    const ECS::ComponentRegistry::ComponentInfo* info =
        ECS::ComponentRegistry::GetComponentInfo(ECS::GetComponentTypeId<Components::ThreeJsScene>());
    ASSERT_NE(info, nullptr);
    EXPECT_LE(info->Size, 256u);

    Components::ThreeJsScene comp{};
    EXPECT_TRUE(GetEntryScript(comp).empty());
    EXPECT_EQ(GetOverrideCount(comp), 0u);

    SetEntryScript(comp, "Scripts/custom/entry.mjs");
    SetThreeRoot(comp, "Vendor/three");
    SetWebLibraryRoot(comp, "Vendor/weblibrary");
    UpsertNodeOverride(comp, "Scene/HeroMesh", [](Components::ThreeJsNodeOverrideEntry& ov) {
        ov.HasVisibilityOverride = true;
        ov.Visible = false;
        const float dpos[3] = {1.5f, -0.5f, 2.0f};
        const float dquat[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        const float dscale[3] = {1.25f, 1.25f, 1.25f};
        ComposeTransformOverride(ov, dpos, dquat, dscale);
    });

    EXPECT_EQ(GetEntryScript(comp), "Scripts/custom/entry.mjs");
    EXPECT_EQ(GetThreeRoot(comp), "Vendor/three");
    EXPECT_EQ(GetWebLibraryRoot(comp), "Vendor/weblibrary");
    EXPECT_EQ(GetOverrideCount(comp), 1u);
    const auto ov = FindNodeOverride(comp, "Scene/HeroMesh");
    ASSERT_TRUE(ov.has_value());
    EXPECT_TRUE(ov->HasVisibilityOverride);
    EXPECT_FALSE(ov->Visible);
    EXPECT_TRUE(ov->HasTransformDelta);
    EXPECT_NEAR(ov->DeltaPos[0], 1.5f, 1e-4f);
    EXPECT_NEAR(ov->ScaleMult[0], 1.25f, 1e-4f);

    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "ge_threejs_compact_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path scenePath = tempDir / "compact_roundtrip.scene";

    ECS::World worldA;
    const ECS::EntityHandle rootA = worldA.CreateEntity();
    ASSERT_TRUE(worldA.IsValid(rootA));
    worldA.AddComponentImmediate(rootA, Components::Name{Components::MakeName("ThreeJsCompact")});
    worldA.AddComponentImmediate(rootA, comp);

    Scene::SceneWriteOptions writeOpts{};
    writeOpts.ensureSceneEntityTags = true;
    const Scene::SceneIOResult writeRes = Scene::WriteSceneFile(worldA, scenePath, writeOpts);
    ASSERT_TRUE(static_cast<bool>(writeRes)) << (writeRes.Error ? writeRes.Error->message : "unknown save error");

    ECS::World worldB;
    const Scene::SceneInstantiateResult readRes = Scene::ReadSceneInto(worldB, scenePath);
    ASSERT_TRUE(static_cast<bool>(readRes)) << (readRes.Error ? readRes.Error->message : "unknown read error");

    ECS::EntityHandle rootB{};
    worldB.Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&rootB](ECS::EntityHandle e, const Components::ThreeJsScene&) {
            if (!rootB.IsValid())
                rootB = e;
        });
    ASSERT_TRUE(worldB.IsValid(rootB));
    const auto* loaded = worldB.GetComponent<Components::ThreeJsScene>(rootB);
    ASSERT_NE(loaded, nullptr);
    EXPECT_NE(loaded->DataId, 0u);
    EXPECT_NE(loaded->DataId, comp.DataId);
    EXPECT_EQ(GetEntryScript(*loaded), "Scripts/custom/entry.mjs");
    EXPECT_EQ(GetThreeRoot(*loaded), "Vendor/three");
    EXPECT_EQ(GetWebLibraryRoot(*loaded), "Vendor/weblibrary");
    EXPECT_EQ(GetOverrideCount(*loaded), 1u);
    const auto loadedOv = FindNodeOverride(*loaded, "Scene/HeroMesh");
    ASSERT_TRUE(loadedOv.has_value());
    EXPECT_TRUE(loadedOv->HasVisibilityOverride);
    EXPECT_FALSE(loadedOv->Visible);
    EXPECT_NEAR(loadedOv->DeltaPos[0], 1.5f, 1e-4f);

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, GlslTranspilerCompilesIntegerAndShadowSamplersAndExplicitInstanceMatrix)
{
    static constexpr const char* kVs300 = R"GLSL(
        #version 300 es
        precision highp float;
        in vec3 position;
        in vec2 uv;
        in mat4 instanceMatrix;
        in vec4 aTint;
        out vec2 vUv;
        out vec4 vTint;
        void main() {
            vUv = uv;
            vTint = aTint;
            gl_Position = projectionMatrix * modelViewMatrix * instanceMatrix * vec4(position, 1.0);
        }
    )GLSL";

    static constexpr const char* kFs300 = R"GLSL(
        #version 300 es
        precision highp float;
        precision highp usampler2D;
        precision highp isampler3D;
        precision highp sampler2DShadow;
        in vec2 vUv;
        in vec4 vTint;
        uniform usampler2D uIds;
        uniform isampler3D uVoxels;
        uniform sampler2DShadow uShadow;
        uniform sampler2DArray uLayers;
        layout(location = 0) out vec4 fragColor;
        void main() {
            uvec4 id = texture(uIds, vUv);
            ivec4 vox = textureLod(uVoxels, vec3(vUv, 0.5), 0.0);
            float sh = texture(uShadow, vec3(vUv, 0.5));
            vec4 layer = texture(uLayers, vec3(vUv, 1.0));
            fragColor = vec4((float(id.r) + float(vox.r)) * 0.01 + layer.rgb * sh * vTint.rgb, 1.0);
        }
    )GLSL";

    const TranspiledProgram prog = GlslTranspiler::Transpile(kVs300, kFs300);
    ASSERT_TRUE(prog.Success) << prog.Error;
    EXPECT_TRUE(prog.UsesInstanceMatrix);
    EXPECT_EQ(prog.Samplers.size(), 4u);
    EXPECT_TRUE(prog.Uniforms.empty());

    if (Rendering::ShaderCompileService::IsCompilerAvailable())
    {
        const std::filesystem::path cacheRoot =
            std::filesystem::temp_directory_path() / "lucia_threejs_glsl300_int_shadow_cache";
        std::error_code ec;
        std::filesystem::remove_all(cacheRoot, ec);
        std::filesystem::create_directories(cacheRoot, ec);
        CompileTranspiledPairToSpirV("ThreeJs.Glsl300EsIntShadowSamplers", prog, cacheRoot);
        std::filesystem::remove_all(cacheRoot, ec);
    }
}

TEST(ThreeJsRuntimeTests, NativeWebGL2RunsRealThreeJsPmremInstancedMeshData3DTextureAndPoints)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    if (!std::filesystem::exists(sourceRoot / "Apps/WebLibrary/ts/node_modules/three/build/three.module.js"))
        GTEST_SKIP() << "three.module.js not present";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_webgl2_pmrem_instanced_3d_points_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three/__raw__';

const canvas = document.createElement('canvas');
const gl = canvas.getContext('webgl2');
if (!(gl instanceof WebGL2RenderingContext)) {
    throw new Error('Expected native WebGL2RenderingContext');
}
canvas.width = 128;
canvas.height = 128;

const renderer = new THREE.WebGLRenderer({ canvas, context: gl, antialias: false });
renderer.setSize(128, 128, false);
renderer.debug.onShaderError = (context, program, vertex, fragment) => {
    throw new Error([context.getProgramInfoLog(program), context.getShaderInfoLog(vertex),
                     context.getShaderInfoLog(fragment)].join('\n'));
};

// 1. Real THREE.PMREMGenerator from an emissive yellow room scene (exercises CubeCamera / PMREM cubemap passes).
const pmrem = new THREE.PMREMGenerator(renderer);
const envScene = new THREE.Scene();
envScene.background = new THREE.Color(0xffee22);
const envBox = new THREE.Mesh(
    new THREE.BoxGeometry(10, 10, 10),
    new THREE.MeshBasicMaterial({ color: 0xffee22, side: THREE.BackSide })
);
envScene.add(envBox);
const pmremRT = pmrem.fromScene(envScene, 0.02);
pmrem.dispose();

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x000000);
scene.environment = pmremRT.texture;
const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
camera.position.set(0, 0, 2);

// Top-left quadrant [-1..0, 0..1]: pure metallic PBR plane lit ONLY by scene.environment (no scene lights!).
const iblQuad = new THREE.Mesh(
    new THREE.PlaneGeometry(0.9, 0.9),
    new THREE.MeshStandardMaterial({ color: 0xffffff, metalness: 1.0, roughness: 0.12 })
);
iblQuad.position.set(-0.5, 0.5, 0.0);
scene.add(iblQuad);

// 2. Top-right quadrant [0..1, 0..1]: THREE.InstancedMesh + GLSL3 RawShaderMaterial + Data3DTexture (sampler3D)
//    + GLSL 300 es packUnorm2x16/unpackUnorm2x16 round-trip.
const volData = new Uint8Array(2 * 2 * 2 * 4);
for (let i = 0; i < 4; ++i) {
    // z = 0: red
    volData[i * 4 + 0] = 255; volData[i * 4 + 3] = 255;
    // z = 1: cyan
    volData[16 + i * 4 + 1] = 255; volData[16 + i * 4 + 2] = 255; volData[16 + i * 4 + 3] = 255;
}
const volTex = new THREE.Data3DTexture(volData, 2, 2, 2);
volTex.minFilter = THREE.NearestFilter;
volTex.magFilter = THREE.NearestFilter;
volTex.needsUpdate = true;

const instMat = new THREE.RawShaderMaterial({
    glslVersion: THREE.GLSL3,
    uniforms: { uVolume: { value: volTex } },
    vertexShader: `
        in vec3 position;
        in mat4 instanceMatrix;
        uniform mat4 modelViewMatrix;
        uniform mat4 projectionMatrix;
        flat out int vInstId;
        void main() {
            vInstId = gl_InstanceID;
            gl_Position = projectionMatrix * modelViewMatrix * instanceMatrix * vec4(position, 1.0);
        }
    `,
    fragmentShader: `
        precision highp float;
        precision highp sampler3D;
        uniform sampler3D uVolume;
        flat in int vInstId;
        out vec4 fragColor;
        void main() {
            float zCoord = (vInstId == 0) ? 0.25 : 0.75;
            vec4 sampleColor = texture(uVolume, vec3(0.5, 0.5, zCoord));
            uint packedColor = packUnorm2x16(sampleColor.rg);
            vec2 unpacked = unpackUnorm2x16(packedColor);
            fragColor = vec4(unpacked, sampleColor.b, 1.0);
        }
    `,
});
const instMesh = new THREE.InstancedMesh(new THREE.PlaneGeometry(0.42, 0.9), instMat, 2);
const m0 = new THREE.Matrix4().makeTranslation(0.25, 0.5, 0.0);
const m1 = new THREE.Matrix4().makeTranslation(0.75, 0.5, 0.0);
instMesh.setMatrixAt(0, m0);
instMesh.setMatrixAt(1, m1);
instMesh.instanceMatrix.needsUpdate = true;
scene.add(instMesh);

// 3. Bottom-left quadrant [-1..0, -1..0]: THREE.Points with size=24 (requires GL_PROGRAM_POINT_SIZE on GL 4.1 Core).
const ptGeo = new THREE.BufferGeometry();
ptGeo.setAttribute('position', new THREE.Float32BufferAttribute([-0.5, -0.5, 0.0], 3));
const ptMat = new THREE.PointsMaterial({ color: 0x00ff00, size: 24, sizeAttenuation: false });
scene.add(new THREE.Points(ptGeo, ptMat));

// 4. Bottom-right quadrant [0..1, -1..0]: DataArrayTexture uploaded via texSubImage3D with UNPACK_FLIP_Y_WEBGL=true.
//    Row 0 = magenta (255,0,255), Row 1 = blue (0,0,255); with flipY=true, top half (uv.y=1) is magenta.
const flipArrData = new Uint8Array([
    // slice 0, row 0 (magenta)
    255, 0, 255, 255,  255, 0, 255, 255,
    // slice 0, row 1 (blue)
      0, 0, 255, 255,    0, 0, 255, 255,
]);
const flipArrTex = gl.createTexture();
gl.activeTexture(gl.TEXTURE0);
gl.bindTexture(gl.TEXTURE_2D_ARRAY, flipArrTex);
gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
gl.texStorage3D(gl.TEXTURE_2D_ARRAY, 1, gl.RGBA8, 2, 2, 1);
gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 1);
gl.texSubImage3D(gl.TEXTURE_2D_ARRAY, 0, 0, 0, 0, 2, 2, 1, gl.RGBA, gl.UNSIGNED_BYTE, flipArrData);
gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 0);

// Render the scene first, then verify gl.readPixels with WebGL 2 dstOffset (8th argument) on the live canvas!
renderer.render(scene, camera);

// Verify UNPACK_FLIP_Y_WEBGL on TEXTURE_2D_ARRAY by attaching slice 0 to an FBO and reading row 1 (top, y=1).
const checkFbo = gl.createFramebuffer();
gl.bindFramebuffer(gl.FRAMEBUFFER, checkFbo);
gl.framebufferTextureLayer(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, flipArrTex, 0, 0);
const slicePx = new Uint8Array(8); // first 4 bytes must stay 0; dstOffset=4 writes into bytes 4..7!
gl.readPixels(0, 1, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, slicePx, 4);
gl.bindFramebuffer(gl.FRAMEBUFFER, null);
gl.deleteFramebuffer(checkFbo);
gl.deleteTexture(flipArrTex);

if (slicePx[0] !== 0 || slicePx[1] !== 0 || slicePx[2] !== 0 || slicePx[3] !== 0) {
    throw new Error('readPixels dstOffset clobbered prefix bytes: ' + Array.from(slicePx).join(','));
}
if (slicePx[4] < 200 || slicePx[5] > 20 || slicePx[6] < 200 || slicePx[7] < 200) {
    throw new Error('texSubImage3D UNPACK_FLIP_Y_WEBGL or readPixels dstOffset failed: ' + Array.from(slicePx).join(','));
}

const err = gl.getError();
if (err !== 0) {
    throw new Error('GL error after PMREM+InstancedMesh+Data3DTexture+Points render: 0x' + err.toString(16));
}
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {128, 128, 1.0, false};

    ThreeJsSession session;
    std::string error;
    if (!session.Start(config, world, nullptr, nullptr, error))
    {
        if (error.find("Expected native WebGL2RenderingContext") != std::string::npos)
        {
            std::filesystem::remove_all(tempDir, ec);
            GTEST_SKIP() << "Offscreen OpenGL 4.1 Core context unavailable on this runner";
        }
        FAIL() << error;
    }

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 128u);
    ASSERT_EQ(outH, 128u);

    auto px = [&](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
        const size_t i = (size_t(y) * 128u + x) * 4u;
        return {rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
    };

    // 1. Top-left (32, 32): metallic quad lit by yellow PMREM environment -> warm yellow (R & G bright, B low).
    const auto ibl = px(32, 32);
    EXPECT_GT(ibl[0], 140u) << "PMREM metallic quad R channel too dark";
    EXPECT_GT(ibl[1], 120u) << "PMREM metallic quad G channel too dark";
    EXPECT_LT(ibl[2], 120u) << "PMREM metallic quad B channel unexpected";

    // 2. Top-right left instance (80, 32): Data3DTexture z=0 -> RED.
    const auto inst0 = px(80, 32);
    EXPECT_GT(inst0[0], 200u);
    EXPECT_LT(inst0[1], 30u);
    EXPECT_LT(inst0[2], 30u);

    // 2b. Top-right right instance (112, 32): Data3DTexture z=1 -> CYAN.
    const auto inst1 = px(112, 32);
    EXPECT_LT(inst1[0], 30u);
    EXPECT_GT(inst1[1], 200u);
    EXPECT_GT(inst1[2], 200u);

    // 3. Bottom-left (32, 96) + offset (38, 102): 24px green point must cover an offset pixel 6px from center!
    const auto ptCenter = px(32, 96);
    const auto ptOffset = px(38, 102);
    EXPECT_GT(ptCenter[1], 200u) << "Points center pixel missing";
    EXPECT_GT(ptOffset[1], 200u) << "GL_PROGRAM_POINT_SIZE not active: 24px point only drew 1px";

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}


#ifdef GE_THREEJS_HAS_WGPU
TEST(ThreeJsRuntimeTests, WebGpuZeroCopyMetalPresentationCopiesPixelsWithoutCpuReadback)
{
    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
    if (!metalDev || !metalDev->Initialize(metalDesc) || metalDev->GetAPI() != Rendering::GraphicsAPI::Metal)
        GTEST_SKIP() << "Zero-copy Metal interop test requires Metal IDevice";
    Rendering::IDevice* device = metalDev.get();

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_wgpu_zerocopy_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.js";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
(async () => {
    const canvas = document.createElement('canvas');
    canvas.width = 64;
    canvas.height = 64;
    document.body.appendChild(canvas);
    const ctx = canvas.getContext('webgpu');
    const adapter = await navigator.gpu.requestAdapter();
    const device = await adapter.requestDevice();
    ctx.configure({ device, format: 'rgba8unorm' });

    const shader = device.createShaderModule({
        code: `
            struct Color { c: vec4<f32>, };
            @group(0) @binding(0) var<uniform> u: Color;
            @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
                let p = array<vec2<f32>, 3>(vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
                return vec4<f32>(p[i], 0.0, 1.0);
            }
            @fragment fn fs() -> @location(0) vec4<f32> {
                return u.c;
            }
        `
    });
    const bgl = device.createBindGroupLayout({
        entries: [{ binding: 0, visibility: GPUShaderStage.FRAGMENT, buffer: { type: 'uniform' } }],
    });
    const ubuf = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const bg = device.createBindGroup({ layout: bgl, entries: [{ binding: 0, resource: { buffer: ubuf } }] });
    const pipe = device.createRenderPipeline({
        layout: device.createPipelineLayout({ bindGroupLayouts: [bgl] }),
        vertex: { module: shader, entryPoint: 'vs' },
        fragment: { module: shader, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
        primitive: { topology: 'triangle-list' },
    });

    globalThis.__renderSolid = (w, h, r, g, b) => {
        canvas.width = w;
        canvas.height = h;
        device.queue.writeBuffer(ubuf, 0, new Float32Array([r, g, b, 1.0]));
        const enc = device.createCommandEncoder();
        const rp = enc.beginRenderPass({
            colorAttachments: [{
                view: ctx.getCurrentTexture().createView(),
                clearValue: { r: 0, g: 0, b: 0, a: 1 },
                loadOp: 'clear',
                storeOp: 'store',
            }],
        });
        rp.setPipeline(pipe);
        rp.setBindGroup(0, bg);
        rp.draw(3, 1, 0, 0);
        rp.end();
        device.queue.submit([enc.finish()]);
    };
    globalThis.__renderSolid(64, 64, 0.0, 1.0, 0.25);
    globalThis.__ready = true;
})();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "cache";
    config.Viewport = {64, 64, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    for (int i = 0; i < 16 && !session.GetStatus().WebGpuZeroCopyActive; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
    }

    const ThreeJsSessionStatus st1 = session.GetStatus();
    EXPECT_TRUE(st1.WebGpuActive);
    EXPECT_TRUE(st1.WebGpuZeroCopyActive);
    EXPECT_GE(st1.WebGpuZeroCopyFrames, 1u);
    EXPECT_EQ(st1.WebGpuCpuReadbackFrames, 0u);

    std::vector<uint8_t> rgba1;
    uint32_t w1 = 0, h1 = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba1, w1, h1, error)) << error;
    ASSERT_EQ(w1, 64u);
    ASSERT_EQ(h1, 64u);
    const size_t mid1 = (32u * 64u + 32u) * 4u;
    EXPECT_LT(rgba1[mid1 + 0u], 8u);
    EXPECT_GT(rgba1[mid1 + 1u], 245u);
    EXPECT_NEAR(rgba1[mid1 + 2u], 64u, 6u);

    // Resize dynamically to a new texture dimensions & color to verify zero-copy re-import.
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("if (globalThis.__renderSolid) globalThis.__renderSolid(96, 48, 1.0, 0.0, 0.5);",
                                                   "<wgpu-zerocopy-resize>", error))
        << error;
    ASSERT_TRUE(session.Tick(0.016f, error)) << error;

    const ThreeJsSessionStatus st2 = session.GetStatus();
    EXPECT_TRUE(st2.WebGpuZeroCopyActive);
    EXPECT_GE(st2.WebGpuZeroCopyFrames, 2u);
    EXPECT_EQ(st2.WebGpuCpuReadbackFrames, 0u);

    std::vector<uint8_t> rgba2;
    uint32_t w2 = 0, h2 = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba2, w2, h2, error)) << error;
    ASSERT_EQ(w2, 96u);
    ASSERT_EQ(h2, 48u);
    const size_t mid2 = (24u * 96u + 48u) * 4u;
    EXPECT_GT(rgba2[mid2 + 0u], 245u);
    EXPECT_LT(rgba2[mid2 + 1u], 8u);
    EXPECT_NEAR(rgba2[mid2 + 2u], 128u, 6u);

    session.Stop();
    metalDev->Shutdown();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, WebGpuMsaa4xResolveTargetRendersAntialiasedOutput)
{
    QuickJsRuntime runtime;
    std::string error;
    ASSERT_TRUE(runtime.Initialize({}, error)) << error;

    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {64, 64, 1.0, false}, {}, error)) << error;

    NativeWebGpuBridge bridge;
    ASSERT_TRUE(bridge.Install(runtime, error)) << error;

    static constexpr const char* kJs = R"JS(
globalThis.__msaaDone = false;
globalThis.__msaaErr = '';
(async () => {
    try {
        const canvas = document.createElement('canvas');
        canvas.width = 64;
        canvas.height = 64;
        const ctx = canvas.getContext('webgpu');
        const adapter = await navigator.gpu.requestAdapter();
        if (!adapter.features.has('core-features-and-limits')) throw Error('Missing core adapter profile');
        const device = await adapter.requestDevice({ requiredFeatures: [] });
        if (!device.features.has('core-features-and-limits')) throw Error('Missing core device profile');
        ctx.configure({ device, format: 'rgba8unorm' });

        // Diagonal triangle covering upper-left half (p0=(-1,-1), p1=(1,-1), p2=(-1,1) in NDC -> diagonal along row==col).
        const shader = device.createShaderModule({
            code: `
                @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
                    let p = array<vec2<f32>, 3>(vec2(-1.0, 1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0));
                    return vec4<f32>(p[i], 0.0, 1.0);
                }
                @fragment fn fs() -> @location(0) vec4<f32> {
                    return vec4<f32>(0.0, 1.0, 0.0, 1.0);
                }
            `
        });

        const pipe = device.createRenderPipeline({
            layout: device.createPipelineLayout({ bindGroupLayouts: [] }),
            vertex: { module: shader, entryPoint: 'vs' },
            fragment: { module: shader, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
            primitive: { topology: 'triangle-list' },
            multisample: { count: 4, mask: 0xFFFFFFFF, alphaToCoverageEnabled: false },
        });

        const msaaTex = device.createTexture({
            size: { width: 64, height: 64, depthOrArrayLayers: 1 },
            sampleCount: 4,
            format: 'rgba8unorm',
            usage: GPUTextureUsage.RENDER_ATTACHMENT,
        });

        const enc = device.createCommandEncoder();
        const rp = enc.beginRenderPass({
            colorAttachments: [{
                view: msaaTex.createView(),
                resolveTarget: ctx.getCurrentTexture().createView(),
                clearValue: { r: 0, g: 0, b: 0, a: 1 },
                loadOp: 'clear',
                storeOp: 'discard',
            }],
        });
        rp.setPipeline(pipe);
        rp.draw(3, 1, 0, 0);
        rp.end();
        device.queue.submit([enc.finish()]);
        await device.queue.onSubmittedWorkDone();
    } catch (e) {
        globalThis.__msaaErr = String(e && e.stack ? e.stack : e);
    } finally {
        globalThis.__msaaDone = true;
    }
})();
)JS";

    ASSERT_TRUE(runtime.EvaluateScript(kJs, "<wgpu-msaa-test>", error)) << error;
    for (int i = 0; i < 16; ++i)
    {
        ASSERT_TRUE(runtime.DrainMicrotasks(error)) << error;
        JSContext* ctx = runtime.Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue d = JS_GetPropertyStr(ctx, g, "__msaaDone");
        const bool done = JS_ToBool(ctx, d) > 0;
        JS_FreeValue(ctx, d);
        JS_FreeValue(ctx, g);
        if (done)
            break;
    }

    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue errVal = JS_GetPropertyStr(ctx, g, "__msaaErr");
    if (const char* es = JS_ToCString(ctx, errVal))
    {
        EXPECT_STREQ(es, "");
        JS_FreeCString(ctx, es);
    }
    JS_FreeValue(ctx, errVal);
    JS_FreeValue(ctx, g);

    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    ASSERT_TRUE(bridge.ConsumeDirtyFrame(rgba, w, h, true));
    ASSERT_EQ(w, 64u);
    ASSERT_EQ(h, 64u);

    // Top-left interior is fully covered -> green.
    const size_t topLeft = (8u * 64u + 8u) * 4u;
    EXPECT_GT(rgba[topLeft + 1u], 240u);
    // Bottom-right interior is uncovered -> black clear color.
    const size_t botRight = (56u * 64u + 56u) * 4u;
    EXPECT_LT(rgba[botRight + 1u], 10u);
    // Diagonal pixels have partial MSAA coverage (between 10 and 245).
    bool foundAntialiasedEdge = false;
    for (uint32_t p = 4; p < 60; ++p)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const uint32_t x = static_cast<uint32_t>(static_cast<int>(p) + dx);
            const size_t idx = (p * 64u + x) * 4u;
            if (rgba[idx + 1u] > 15u && rgba[idx + 1u] < 240u)
                foundAntialiasedEdge = true;
        }
    }
    EXPECT_TRUE(foundAntialiasedEdge);

    bridge.Shutdown();
    shims.Shutdown();
    runtime.Shutdown();
}

TEST(ThreeJsRuntimeTests, WebGpuFetchBlobCreateImageBitmapUploadsTexture)
{
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_wgpu_bitmap_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    // 4x4 lossless VP8L WebP: top 2 rows pure red (255,0,0,255), bottom 2 rows pure blue (0,0,255,255).
    static constexpr uint8_t kWebp4x4[] = {
        0x52, 0x49, 0x46, 0x46, 0x1e, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50, 0x56,
        0x50, 0x38, 0x4c, 0x12, 0x00, 0x00, 0x00, 0x2f, 0x03, 0xc0, 0x00, 0x00, 0x0f,
        0x10, 0xf3, 0xbf, 0xff, 0xf3, 0x1f, 0x0e, 0xe6, 0x21, 0xa2, 0xff, 0x31,
    };
    {
        std::ofstream wf(tempDir / "split.webp", std::ios::binary | std::ios::trunc);
        wf.write(reinterpret_cast<const char*>(kWebp4x4), sizeof(kWebp4x4));
    }

    QuickJsRuntime runtime;
    std::string error;
    ASSERT_TRUE(runtime.Initialize({}, error)) << error;

    BrowserShims shims;
    ASSERT_TRUE(shims.Install(runtime, {32, 32, 1.0, false}, tempDir, error)) << error;

    NativeWebGpuBridge bridge;
    ASSERT_TRUE(bridge.Install(runtime, error)) << error;

    static constexpr const char* kJs = R"JS(
globalThis.__bmpDone = false;
globalThis.__bmpErr = '';
(async () => {
    try {
        const res = await fetch('split.webp');
        const blob = await res.blob();
        const bmp = await createImageBitmap(blob, { imageOrientation: 'flipY' });

        const canvas = document.createElement('canvas');
        canvas.width = 32;
        canvas.height = 32;
        const ctx = canvas.getContext('webgpu');
        const adapter = await navigator.gpu.requestAdapter();
        const device = await adapter.requestDevice();
        ctx.configure({ device, format: 'rgba8unorm' });

        const tex = device.createTexture({
            size: { width: bmp.width, height: bmp.height, depthOrArrayLayers: 1 },
            format: 'rgba8unorm',
            usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT,
        });
        device.queue.copyExternalImageToTexture({ source: bmp }, { texture: tex }, [bmp.width, bmp.height]);

        const sampler = device.createSampler({ magFilter: 'nearest', minFilter: 'nearest' });
        const shader = device.createShaderModule({
            code: `
                @group(0) @binding(0) var s: sampler;
                @group(0) @binding(1) var t: texture_2d<f32>;
                struct VOut { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32>, };
                @vertex fn vs(@builtin(vertex_index) i: u32) -> VOut {
                    let pos = array<vec2<f32>, 3>(vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
                    let uv = array<vec2<f32>, 3>(vec2(0.0, 1.0), vec2(2.0, 1.0), vec2(0.0, -1.0));
                    var out: VOut;
                    out.pos = vec4<f32>(pos[i], 0.0, 1.0);
                    out.uv = uv[i];
                    return out;
                }
                @fragment fn fs(in: VOut) -> @location(0) vec4<f32> {
                    return textureSample(t, s, in.uv);
                }
            `
        });
        const bgl = device.createBindGroupLayout({
            entries: [
                { binding: 0, visibility: GPUShaderStage.FRAGMENT, sampler: { type: 'filtering' } },
                { binding: 1, visibility: GPUShaderStage.FRAGMENT, texture: { sampleType: 'float' } },
            ],
        });
        const bg = device.createBindGroup({
            layout: bgl,
            entries: [
                { binding: 0, resource: sampler },
                { binding: 1, resource: tex.createView() },
            ],
        });
        const pipe = device.createRenderPipeline({
            layout: device.createPipelineLayout({ bindGroupLayouts: [bgl] }),
            vertex: { module: shader, entryPoint: 'vs' },
            fragment: { module: shader, entryPoint: 'fs', targets: [{ format: 'rgba8unorm' }] },
            primitive: { topology: 'triangle-list' },
        });
        const enc = device.createCommandEncoder();
        const rp = enc.beginRenderPass({
            colorAttachments: [{
                view: ctx.getCurrentTexture().createView(),
                clearValue: { r: 0, g: 0, b: 0, a: 1 },
                loadOp: 'clear',
                storeOp: 'store',
            }],
        });
        rp.setPipeline(pipe);
        rp.setBindGroup(0, bg);
        rp.draw(3, 1, 0, 0);
        rp.end();
        device.queue.submit([enc.finish()]);
        await device.queue.onSubmittedWorkDone();
    } catch (e) {
        globalThis.__bmpErr = String(e && e.stack ? e.stack : e);
    } finally {
        globalThis.__bmpDone = true;
    }
})();
)JS";

    ASSERT_TRUE(runtime.EvaluateScript(kJs, "<wgpu-bitmap-test>", error)) << error;
    for (int i = 0; i < 16; ++i)
    {
        ASSERT_TRUE(runtime.DrainMicrotasks(error)) << error;
        JSContext* ctx = runtime.Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue d = JS_GetPropertyStr(ctx, g, "__bmpDone");
        const bool done = JS_ToBool(ctx, d) > 0;
        JS_FreeValue(ctx, d);
        JS_FreeValue(ctx, g);
        if (done)
            break;
    }

    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue errVal = JS_GetPropertyStr(ctx, g, "__bmpErr");
    if (const char* es = JS_ToCString(ctx, errVal))
    {
        EXPECT_STREQ(es, "");
        JS_FreeCString(ctx, es);
    }
    JS_FreeValue(ctx, errVal);
    JS_FreeValue(ctx, g);

    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    ASSERT_TRUE(bridge.ConsumeDirtyFrame(rgba, w, h, true));
    ASSERT_EQ(w, 32u);
    ASSERT_EQ(h, 32u);

    // Flipped vertically at decode: top rows should be blue, bottom rows should be red.
    const size_t topIdx = (4u * 32u + 16u) * 4u;
    const size_t botIdx = (28u * 32u + 16u) * 4u;
    EXPECT_LT(rgba[topIdx + 0u], 20u);
    EXPECT_GT(rgba[topIdx + 2u], 230u);
    EXPECT_GT(rgba[botIdx + 0u], 230u);
    EXPECT_LT(rgba[botIdx + 2u], 20u);

    bridge.Shutdown();
    shims.Shutdown();
    runtime.Shutdown();
    std::filesystem::remove_all(tempDir, ec);
}
#endif

TEST(ThreeJsRuntimeTests, ThreeJsInputForwarderCoversFullKeyboardAndModifiers)
{
    EXPECT_GE(ThreeJsInputForwarder::TrackedKeyCount(), 80u);
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("KeyQ", false), "q");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("KeyQ", true), "Q");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("Digit2", false), "2");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("Digit2", true), "@");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("F11", false), "F11");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("Tab", false), "Tab");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("Backspace", false), "Backspace");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("Delete", false), "Delete");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("PageDown", false), "PageDown");
    EXPECT_EQ(ThreeJsInputForwarder::DomKeyFromCode("BracketLeft", true), "{");

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_input_forwarder_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path jsPath = tempDir / "input_log.js";
    {
        std::ofstream out(jsPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const canvas = document.createElement('canvas');
canvas.width = 64;
canvas.height = 64;
document.body.appendChild(canvas);
const gl = canvas.getContext('webgl2');
gl.clearColor(0.1, 0.2, 0.3, 1.0);
gl.clear(gl.COLOR_BUFFER_BIT);
globalThis.__keyEvents = [];
window.addEventListener('keydown', (e) => {
    globalThis.__keyEvents.push({ type: 'keydown', code: e.code, key: e.key, shiftKey: !!e.shiftKey, ctrlKey: !!e.ctrlKey });
});
window.addEventListener('keyup', (e) => {
    globalThis.__keyEvents.push({ type: 'keyup', code: e.code, key: e.key, shiftKey: !!e.shiftKey });
});
)JS";
    }

    ECS::World world;
    RegisterThreeJsSceneComponent();
    ThreeJsSession session;
    ThreeJsSessionConfig cfg{};
    cfg.EntryScript = jsPath;
    cfg.Viewport.Width = 64;
    cfg.Viewport.Height = 64;

    struct Cleanup
    {
        ThreeJsSession& Session;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        ~Cleanup()
        {
            Session.Stop();
            Rs.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{session, renderServices, tempDir};

    std::string err;
    ASSERT_TRUE(session.Start(cfg, world, &renderServices, nullptr, err)) << err;
    ASSERT_TRUE(session.WebGLRenderer().HasUsedWebGL());

    Input::InputSystem input;
    input.OnWindowFocus(true);
    ThreeJsInputForwarder forwarder;

    input.OnKey(Input::kKeyCode_LeftShift, Input::kKeyActionPress, 0);
    input.OnKey(Input::kKeyCode_K, Input::kKeyActionPress, 0);
    input.OnKey(Input::kKeyCode_F7, Input::kKeyActionPress, 0);
    forwarder.ForwardInput(session, &input);

    input.OnKey(Input::kKeyCode_K, Input::kKeyActionRelease, 0);
    input.OnKey(Input::kKeyCode_F7, Input::kKeyActionRelease, 0);
    input.OnKey(Input::kKeyCode_LeftShift, Input::kKeyActionRelease, 0);
    forwarder.ForwardInput(session, &input);
    forwarder.ReleaseAll(&session, &input);

    const std::string dumpJs = "globalThis.__keyEventsJson = JSON.stringify(globalThis.__keyEvents || []);";
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(dumpJs, "<inspect-keys>", err)) << err;
    JSContext* ctx = session.JsRuntime().Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue jsonVal = JS_GetPropertyStr(ctx, g, "__keyEventsJson");
    const char* rawJson = JS_ToCString(ctx, jsonVal);
    const std::string jsonStr = rawJson ? rawJson : "[]";
    if (rawJson)
        JS_FreeCString(ctx, rawJson);
    JS_FreeValue(ctx, jsonVal);
    JS_FreeValue(ctx, g);
    const nlohmann::json events = nlohmann::json::parse(jsonStr);

    bool sawShiftKDown = false;
    bool sawF7Down = false;
    bool sawKUp = false;
    for (const auto& ev : events)
    {
        if (ev.value("type", "") == "keydown" && ev.value("code", "") == "KeyK" &&
            ev.value("key", "") == "K" && ev.value("shiftKey", false))
            sawShiftKDown = true;
        if (ev.value("type", "") == "keydown" && ev.value("code", "") == "F7" && ev.value("key", "") == "F7")
            sawF7Down = true;
        if (ev.value("type", "") == "keyup" && ev.value("code", "") == "KeyK")
            sawKUp = true;
    }
    EXPECT_TRUE(sawShiftKDown) << jsonStr;
    EXPECT_TRUE(sawF7Down) << jsonStr;
    EXPECT_TRUE(sawKUp) << jsonStr;
}

#ifdef GE_THREEJS_HAS_EDITOR_SDK
TEST(ThreeJsRuntimeTests, ThreeJsEditorPluginLiveSyncsPageControlsFromDomMutations)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_live_sync_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path htmlPath = tempDir / "live_sync.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html><body>
  <label for="gain">Gain</label>
  <input type="range" id="gain" min="0" max="10" step="0.5" value="2">
  <label for="tint">Tint</label>
  <input type="color" id="tint" value="#112233">
  <label for="count">Count</label>
  <input type="number" id="count" min="0" max="100" value="5">
  <label for="flag">Flag</label>
  <input type="checkbox" id="flag">
  <label for="mode">Mode</label>
  <select id="mode"><option value="a">Alpha</option><option value="b">Beta</option></select>
  <output id="readout" for="gain">init</output>
  <button id="toggle_btn" aria-pressed="false">Idle</button>
  <script>
    window.addEventListener('keydown', (e) => {
      if (e.code === 'KeyM') {
        document.getElementById('gain').value = '7.5';
        document.getElementById('tint').value = '#44aa88';
        document.getElementById('count').value = '99';
        document.getElementById('flag').checked = true;
        document.getElementById('mode').selectedIndex = 1;
        document.getElementById('mode').value = 'b';
        document.getElementById('readout').textContent = 'updated-live';
        const b = document.getElementById('toggle_btn');
        b.setAttribute('aria-pressed', 'true');
        b.textContent = 'Engaged';
      } else if (e.code === 'KeyX') {
        const extra = document.createElement('button');
        extra.textContent = 'Extra';
        document.body.appendChild(extra);
      }
    });
  </script>
</body></html>)HTML";
    }

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct CleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~CleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, tempDir};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    Editor::EditorHostServices host{};
    host.IsPlayingOrPaused = [] { return false; };
    host.IsPaused = [] { return false; };
    plugin.RegisterInspectors();
    plugin.OnEditorAttach(host);

    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_run", {{"entry", htmlPath.string()}}, status));
    ASSERT_TRUE(status.value("running", false));

    ECS::World* world = engine.GetPrimaryWorld();
    ASSERT_NE(world, nullptr);
    ECS::EntityHandle sceneEntity{};
    world->Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&](ECS::EntityHandle e, const Components::ThreeJsScene&) { sceneEntity = e; });
    ASSERT_TRUE(sceneEntity.IsValid());

    InspectorFn* fn = InspectorRegistry::Get().TryGetComponentInspector<Components::ThreeJsScene>();
    ASSERT_NE(fn, nullptr);

    UIManager ui{device};
    auto root = std::make_unique<UIElement>();
    bool refreshRequested = false;
    InspectorContext ctx{};
    ctx.Parent = root.get();
    ctx.World = world;
    ctx.Entity = sceneEntity;
    ctx.GetWorld = [world]() { return world; };
    ctx.RequestInspectorRefresh = [&refreshRequested]() { refreshRequested = true; };
    (*fn)(ctx);

    Slider* gainSlider = nullptr;
    FloatField* gainField = nullptr;
    FloatField* countField = nullptr;
    TextField* tintField = nullptr;
    Toggle* flagToggle = nullptr;
    Dropdown* modeDropdown = nullptr;
    Label* readoutLabel = nullptr;
    Button* toggleBtn = nullptr;

    std::function<void(UIElement&)> walk = [&](UIElement& el) {
        if (auto* sl = dynamic_cast<Slider*>(&el))
        {
            if (std::abs(sl->GetMax() - 10.0f) < 0.01f)
                gainSlider = sl;
        }
        if (auto* ff = dynamic_cast<FloatField*>(&el))
        {
            if (std::abs(ff->GetValue() - 2.0f) < 0.01f)
                gainField = ff;
            else if (std::abs(ff->GetValue() - 5.0f) < 0.01f)
                countField = ff;
        }
        if (auto* tf = dynamic_cast<TextField*>(&el))
        {
            if (tf->GetValue() == "#112233")
                tintField = tf;
        }
        if (auto* tg = dynamic_cast<Toggle*>(&el))
        {
            if (!tg->GetValue())
                flagToggle = tg;
        }
        if (auto* dd = dynamic_cast<Dropdown*>(&el))
        {
            modeDropdown = dd;
        }
        if (auto* lbl = dynamic_cast<Label*>(&el))
        {
            if (lbl->GetText() == "init")
                readoutLabel = lbl;
        }
        if (auto* btn = dynamic_cast<Button*>(&el))
        {
            if (btn->GetText() == "Idle")
                toggleBtn = btn;
        }
        for (const auto& ch : el.GetChildren())
            walk(*ch);
    };
    walk(*root);
    ASSERT_NE(gainSlider, nullptr);
    ASSERT_NE(gainField, nullptr);
    ASSERT_NE(countField, nullptr);
    ASSERT_NE(tintField, nullptr);
    ASSERT_NE(flagToggle, nullptr);
    ASSERT_NE(modeDropdown, nullptr);
    ASSERT_NE(readoutLabel, nullptr);
    ASSERT_NE(toggleBtn, nullptr);

    UIElement* rootPtr = root.get();
    ui.SetRoot(std::move(root));

    // Focus countField before mutating DOM: Update(0.01f) stamps InFocusChain before the 0.5s periodic tick.
    countField->SetId("focused_count_field");
    ui.FocusElement(countField);
    ui.Update(0.01f);
    ASSERT_TRUE(countField->IsInFocusChain());

    nlohmann::json keyOut;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_dispatch_key", {{"code", "KeyM"}, {"down", true}}, keyOut));

    ui.Update(0.6f);

    EXPECT_FALSE(refreshRequested);
    EXPECT_NEAR(gainSlider->GetValue(), 7.5f, 1e-4f);
    EXPECT_NEAR(gainField->GetValue(), 7.5f, 1e-4f);
    EXPECT_EQ(tintField->GetValue(), "#44aa88");
    EXPECT_NEAR(countField->GetValue(), 5.0f, 1e-4f); // Focused control must NOT be clobbered.
    EXPECT_TRUE(flagToggle->GetValue());
    EXPECT_EQ(modeDropdown->GetSelectedIndex(), 1);
    EXPECT_EQ(readoutLabel->GetText(), "updated-live");
    EXPECT_EQ(toggleBtn->GetText(), "Engaged");

    // Unfocus countField and verify next periodic tick syncs it too.
    ui.ClearFocus();
    ui.Update(0.6f);
    EXPECT_NEAR(countField->GetValue(), 99.0f, 1e-4f);

    // Adding a dynamic DOM control should trigger an inspector structure rebuild request.
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_dispatch_key", {{"code", "KeyX"}, {"down", true}}, keyOut));
    ui.Update(0.6f);
    EXPECT_TRUE(refreshRequested);
    (void)rootPtr;
    ui.SetRoot(nullptr);
}

TEST(ThreeJsRuntimeTests, ThreeJsEditorPluginOpensHtmlAssetViaAssetOpenerRegistry)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_opener_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path htmlPath = tempDir / "opened_scene.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html><html><body><script>
const c = document.createElement('canvas'); c.width = 32; c.height = 32;
document.body.appendChild(c);
const gl = c.getContext('webgl2'); gl.clearColor(0, 0.5, 1, 1); gl.clear(gl.COLOR_BUFFER_BIT);
</script></body></html>)HTML";
    }

    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct CleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        bool EngineInitialized = false;
        bool LoopEnabled = false;
        ~CleanupGuard()
        {
            Plugin.OnEditorShutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
            if (LoopEnabled)
                Engine.DisableRenderingLoop();
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
        }
    } guard{plugin, engine, renderServices, tempDir};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;
    ASSERT_TRUE(engine.EnableRenderingLoop(&renderServices));
    guard.LoopEnabled = true;

    Editor::EditorHostServices host{};
    plugin.OnEditorAttach(host);

    EXPECT_TRUE(Editor::AssetOpenerRegistry::Get().Open(htmlPath));

    nlohmann::json status;
    ASSERT_TRUE(plugin.TryInvokeCommand("threejs_status", {}, status));
    EXPECT_TRUE(status.value("running", false));
    EXPECT_EQ(std::filesystem::path(status.value("entry", "")).filename().string(), "opened_scene.html");

    ECS::World* world = engine.GetPrimaryWorld();
    ASSERT_NE(world, nullptr);
    size_t sceneCount = 0;
    world->Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&](ECS::EntityHandle, const Components::ThreeJsScene& c) {
            ++sceneCount;
            EXPECT_NE(GetEntryScript(c).find("opened_scene.html"), std::string::npos);
        });
    EXPECT_EQ(sceneCount, 1u);
}

TEST(ThreeJsRuntimeTests, ThreeJsEditorPluginAcceptsScriptAssetDropOnEntryScriptField)
{
    auto& engine = EngineCore::GetInstance();
    ThreeJsEditorPlugin plugin;
    struct CleanupGuard
    {
        ThreeJsEditorPlugin& Plugin;
        EngineCore& Engine;
        bool EngineInitialized = false;
        ~CleanupGuard()
        {
            Plugin.OnEditorShutdown();
            if (EngineInitialized)
                Engine.Shutdown();
        }
    } guard{plugin, engine};

    ASSERT_TRUE(engine.Initialize(ApplicationConfig{}));
    guard.EngineInitialized = true;

    plugin.RegisterInspectors();
    plugin.OnEditorAttach(Editor::EditorHostServices{});

    ECS::World localWorld;
    RegisterThreeJsSceneComponent();
    const ECS::EntityHandle entity = localWorld.CreateEntity();
    Components::ThreeJsScene comp{};
    comp.AutoStart = false;
    localWorld.AddComponentImmediate<Components::ThreeJsScene>(entity, comp);

    InspectorFn* fn = InspectorRegistry::Get().TryGetComponentInspector<Components::ThreeJsScene>();
    ASSERT_NE(fn, nullptr);

    auto root = std::make_unique<UIElement>();
    InspectorContext ctx{};
    ctx.Parent = root.get();
    ctx.World = &localWorld;
    ctx.Entity = entity;
    ctx.GetWorld = [&localWorld]() { return &localWorld; };
    (*fn)(ctx);

    UI::Interaction::IDropTarget* dropTarget = nullptr;
    TextField* entryTextField = nullptr;
    size_t visitedCount = 0;
    size_t textFieldCount = 0;
    size_t dropTargetCount = 0;
    std::function<void(UIElement&)> walk = [&](UIElement& el) {
        ++visitedCount;
        auto* dt = dynamic_cast<UI::Interaction::IDropTarget*>(&el);
        auto* tf = dynamic_cast<TextField*>(&el);
        if (dt)
            ++dropTargetCount;
        if (tf)
            ++textFieldCount;
        if (!dropTarget && dt && tf)
        {
            dropTarget = dt;
            entryTextField = tf;
        }
        for (const auto& ch : el.GetChildren())
            walk(*ch);
    };
    walk(*root);
    ASSERT_NE(dropTarget, nullptr) << "rootChildren=" << root->GetChildren().size()
                                   << " visited=" << visitedCount
                                   << " tf=" << textFieldCount
                                   << " dt=" << dropTargetCount;
    ASSERT_NE(entryTextField, nullptr);

    EXPECT_TRUE(dropTarget->AcceptsPayload(UI::Interaction::GetPayloadTypeId<Editor::AssetPathsDragPayload>()));

    auto makeAssetDrop = [](const std::filesystem::path& p, const std::string& label) {
        UI::Interaction::DropRequest req{};
        req.payload.TypeId = UI::Interaction::GetPayloadTypeId<Editor::AssetPathsDragPayload>();
        req.payload.Data = Editor::AssetPathsDragPayload{{p}, label, false};
        req.payload.DisplayLabel = label;
        return req;
    };

    const UI::Interaction::DropRequest badReq = makeAssetDrop("/tmp/not_a_script.png", "not_a_script.png");
    EXPECT_FALSE(dropTarget->CanDrop(badReq).Allowed);

    UI::Interaction::DropRequest htmlReq = makeAssetDrop("/tmp/ocean_demo.html", "ocean_demo.html");
    EXPECT_TRUE(dropTarget->CanDrop(htmlReq).Allowed);
    dropTarget->PerformDrop(htmlReq);

    const auto* updated = localWorld.GetComponent<Components::ThreeJsScene>(entity);
    ASSERT_NE(updated, nullptr);
    EXPECT_EQ(std::filesystem::path(GetEntryScript(*updated)).filename().string(), "ocean_demo.html");
    EXPECT_EQ(std::filesystem::path(entryTextField->GetValue()).filename().string(), "ocean_demo.html");
}
#endif

TEST(ThreeJsRuntimeTests, WebScriptAssetParserExtractsHtmlAndJsDependencies)
{
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_web_script_parser_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir / "Web" / "lib", ec);
    std::filesystem::create_directories(tempDir / "Web" / "styles", ec);
    std::filesystem::create_directories(tempDir / "Web" / "textures", ec);
    std::filesystem::create_directories(tempDir / "Web" / "shaders", ec);
    std::filesystem::create_directories(tempDir / "Scenes", ec);

    const std::filesystem::path htmlPath = tempDir / "Web" / "app.html";
    const std::filesystem::path jsPath = tempDir / "Web" / "app.mjs";
    const std::filesystem::path libPath = tempDir / "Web" / "lib" / "wave.js";
    const std::filesystem::path cssPath = tempDir / "Web" / "styles" / "main.css";
    const std::filesystem::path texPath = tempDir / "Web" / "textures" / "foam.png";
    const std::filesystem::path wgslPath = tempDir / "Web" / "shaders" / "water.wgsl";
    const std::filesystem::path scenePath = tempDir / "Scenes" / "main.scene";

    auto writeFile = [](const std::filesystem::path& p, const std::string& content) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open()) << p;
        out << content;
    };

    writeFile(libPath, "export const wave = 1;\n");
    writeFile(cssPath, "body { margin: 0; }\n");
    writeFile(texPath, "PNG");
    writeFile(wgslPath, "@fragment fn main() -> @location(0) vec4f { return vec4f(1.0); }\n");
    writeFile(jsPath, R"JS(
import { wave } from './lib/wave.js';
import * as THREE from 'three/webgpu';
import remotePkg from 'https://cdn.example.com/lib.js';
export async function boot() {
    await fetch('./textures/foam.png');
    return new URL('./shaders/water.wgsl', import.meta.url);
}
)JS");
    writeFile(htmlPath, R"HTML(<!DOCTYPE html>
<html>
<head>
  <link rel="stylesheet" href="./styles/main.css">
  <script type="importmap">
    { "imports": { "three": "./vendor/three.module.js", "remote": "https://cdn.example.com/three.js" } }
  </script>
</head>
<body>
  <script type="module" src="./app.mjs"></script>
</body>
</html>)HTML");
    writeFile(scenePath,
              "[scene name=\"Main\"]\n\n[entity id=\"1\"]\n"
              "ThreeJsScene.entryScript = \"Assets/Web/app.html\"\n"
              "[entity id=\"2\"]\n"
              "ThreeJsScene.entryScript = \"app.html\"\n");

    struct CollectSink final : public DepEdgeSink
    {
        std::vector<DepEdge> Edges;
        void Emit(DepEdge edge) override { Edges.push_back(std::move(edge)); }
    };

    WebScriptAssetParser webParser;
    const GUID dummyGuid = GUID::Generate();

    {
        AssetMetadata meta{};
        meta.Guid = dummyGuid;
        meta.Type = AssetType::Script;
        meta.Path = htmlPath;
        CollectSink sink;
        EXPECT_TRUE(webParser.ExtractDependencies(dummyGuid, meta, sink));

        std::vector<std::string> targets;
        for (const auto& e : sink.Edges)
            targets.push_back(e.TargetPath);
        EXPECT_NE(std::find(targets.begin(), targets.end(),
                            (tempDir / "Web" / "styles" / "main.css").lexically_normal().generic_string()),
                  targets.end());
        EXPECT_NE(std::find(targets.begin(), targets.end(),
                            (tempDir / "Web" / "app.mjs").lexically_normal().generic_string()),
                  targets.end());
        EXPECT_NE(std::find(targets.begin(), targets.end(),
                            (tempDir / "Web" / "vendor" / "three.module.js").lexically_normal().generic_string()),
                  targets.end());
        for (const auto& t : targets)
            EXPECT_EQ(t.find("https://"), std::string::npos) << t;
    }

    {
        AssetMetadata meta{};
        meta.Guid = dummyGuid;
        meta.Type = AssetType::Script;
        meta.Path = jsPath;
        CollectSink sink;
        EXPECT_TRUE(webParser.ExtractDependencies(dummyGuid, meta, sink));

        std::vector<std::string> targets;
        for (const auto& e : sink.Edges)
            targets.push_back(e.TargetPath);
        EXPECT_NE(std::find(targets.begin(), targets.end(),
                            (tempDir / "Web" / "lib" / "wave.js").lexically_normal().generic_string()),
                  targets.end());
        EXPECT_NE(std::find(targets.begin(), targets.end(),
                            (tempDir / "Web" / "textures" / "foam.png").lexically_normal().generic_string()),
                  targets.end());
        EXPECT_NE(std::find(targets.begin(), targets.end(),
                            (tempDir / "Web" / "shaders" / "water.wgsl").lexically_normal().generic_string()),
                  targets.end());
        for (const auto& t : targets)
        {
            EXPECT_EQ(t.find("three/webgpu"), std::string::npos) << t;
            EXPECT_EQ(t.find("https://"), std::string::npos) << t;
        }
    }

    {
        SceneAssetParser sceneParser(AssetType::Scene, ".scene");
        AssetMetadata meta{};
        meta.Guid = dummyGuid;
        meta.Type = AssetType::Scene;
        meta.Path = scenePath;
        CollectSink sink;
        EXPECT_TRUE(sceneParser.ExtractDependencies(dummyGuid, meta, sink));
        std::vector<std::string> targets;
        for (const auto& e : sink.Edges)
            targets.push_back(e.TargetPath);
        EXPECT_NE(std::find(targets.begin(), targets.end(), "Web/app.html"), targets.end());
        EXPECT_NE(std::find(targets.begin(), targets.end(), "app.html"), targets.end());
    }

    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, AssetCollectorCollectsThreeJsSceneEntryScriptAndTransitiveDeps)
{
    const std::filesystem::path projectRoot =
        std::filesystem::temp_directory_path() / "lucia_threejs_asset_collector_test";
    std::error_code ec;
    std::filesystem::remove_all(projectRoot, ec);
    std::filesystem::create_directories(projectRoot / "Assets" / "Scenes", ec);
    std::filesystem::create_directories(projectRoot / "Assets" / "Web" / "lib", ec);
    std::filesystem::create_directories(projectRoot / "Assets" / "Web" / "textures", ec);

    auto writeFile = [](const std::filesystem::path& p, const std::string& content) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open()) << p;
        out << content;
    };

    writeFile(projectRoot / "Assets" / "Web" / "lib" / "wave.mjs", "export const speed = 2;\n");
    writeFile(projectRoot / "Assets" / "Web" / "textures" / "foam.png", "PNG");
    writeFile(projectRoot / "Assets" / "Web" / "ocean.html", R"HTML(<!DOCTYPE html>
<html><body><script type="module">
import { speed } from './lib/wave.mjs';
fetch('./textures/foam.png');
</script></body></html>)HTML");
    writeFile(projectRoot / "Assets" / "Scenes" / "Main.scene",
              "[scene name=\"Main\"]\n\n[entity id=\"1\"]\n"
              "ThreeJsScene.entryScript = \"Assets/Web/ocean.html\"\n");

    AssetManager am;
    struct Cleanup
    {
        AssetManager& Am;
        const std::filesystem::path& Dir;
        ~Cleanup()
        {
            Am.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } cleanup{am, projectRoot};

    ASSERT_TRUE(am.Initialize(projectRoot / "Assets", nullptr, projectRoot / "AssetDatabase.assetdb",
                              projectRoot / ".Cache" / "AssetDatabase"));
    am.WaitForStartupScan("project");

    auto& reg = am.GetRegistry();
    const GUID sceneGuid = reg.GetAssetGUID(projectRoot / "Assets" / "Scenes" / "Main.scene");
    const GUID htmlGuid = reg.GetAssetGUID(projectRoot / "Assets" / "Web" / "ocean.html");
    const GUID mjsGuid = reg.GetAssetGUID(projectRoot / "Assets" / "Web" / "lib" / "wave.mjs");
    const GUID texGuid = reg.GetAssetGUID(projectRoot / "Assets" / "Web" / "textures" / "foam.png");
    ASSERT_FALSE(sceneGuid.IsNull());
    ASSERT_FALSE(htmlGuid.IsNull());
    ASSERT_FALSE(mjsGuid.IsNull());
    ASSERT_FALSE(texGuid.IsNull());

    AssetCollector collector(am);
    const AssetManifest manifest = collector.CollectFromScenes({"Scenes/Main.scene"});
    EXPECT_NE(manifest.FindByGuid(sceneGuid), nullptr) << "Main.scene missing from manifest";
    EXPECT_NE(manifest.FindByGuid(htmlGuid), nullptr) << "Web/ocean.html missing from manifest";
    EXPECT_NE(manifest.FindByGuid(mjsGuid), nullptr) << "Web/lib/wave.mjs missing from manifest";
    EXPECT_NE(manifest.FindByGuid(texGuid), nullptr) << "Web/textures/foam.png missing from manifest";
}

TEST(ThreeJsRuntimeTests, AssetCollectorCollectsThreeJsSceneThreeRootDirectory)
{
    const std::filesystem::path projectRoot =
        std::filesystem::temp_directory_path() / "lucia_threejs_threeroot_collect_test";
    std::error_code ec;
    std::filesystem::remove_all(projectRoot, ec);
    std::filesystem::create_directories(projectRoot / "Assets" / "Scenes", ec);
    std::filesystem::create_directories(projectRoot / "Assets" / "Vendor" / "three" / "build", ec);
    std::filesystem::create_directories(projectRoot / "Assets" / "Vendor" / "three" / "examples" / "jsm", ec);

    auto writeFile = [](const std::filesystem::path& p, const std::string& content) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open()) << p;
        out << content;
    };

    writeFile(projectRoot / "Assets" / "Vendor" / "three" / "build" / "three.module.js",
              "export const REVISION = '170';\n");
    writeFile(projectRoot / "Assets" / "Vendor" / "three" / "examples" / "jsm" / "OrbitControls.js",
              "export class OrbitControls {}\n");
    writeFile(projectRoot / "Assets" / "Main.js", "import * as THREE from 'three';\n");
    writeFile(projectRoot / "Assets" / "Scenes" / "Main.scene",
              "[scene name=\"Main\"]\n\n[entity id=\"1\"]\n"
              "ThreeJsScene.entryScript = \"Assets/Main.js\"\n"
              "ThreeJsScene.threeRoot = \"Assets/Vendor/three\"\n");

    AssetManager am;
    struct Cleanup
    {
        AssetManager& Am;
        const std::filesystem::path& Dir;
        ~Cleanup()
        {
            Am.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } cleanup{am, projectRoot};

    ASSERT_TRUE(am.Initialize(projectRoot / "Assets", nullptr, projectRoot / "AssetDatabase.assetdb",
                              projectRoot / ".Cache" / "AssetDatabase"));
    am.WaitForStartupScan("project");

    auto& reg = am.GetRegistry();
    const GUID threeModGuid =
        reg.GetAssetGUID(projectRoot / "Assets" / "Vendor" / "three" / "build" / "three.module.js");
    const GUID orbitGuid =
        reg.GetAssetGUID(projectRoot / "Assets" / "Vendor" / "three" / "examples" / "jsm" / "OrbitControls.js");
    ASSERT_FALSE(threeModGuid.IsNull());
    ASSERT_FALSE(orbitGuid.IsNull());

    AssetCollector collector(am);
    const AssetManifest manifest = collector.CollectFromScenes({"Scenes/Main.scene"});
    EXPECT_NE(manifest.FindByGuid(threeModGuid), nullptr) << "Vendor/three/build/three.module.js missing from manifest";
    EXPECT_NE(manifest.FindByGuid(orbitGuid), nullptr)
        << "Vendor/three/examples/jsm/OrbitControls.js missing from manifest";
}

TEST(ThreeJsRuntimeTests, ThreeJsRuntimePluginRunsAndPresentsSceneWithoutEditor)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_standalone_runtime_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir / "Assets", ec);
    const std::filesystem::path htmlPath = tempDir / "Assets" / "standalone.html";
    {
        std::ofstream out(htmlPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html><body><script>
const c = document.createElement('canvas');
c.width = 64;
c.height = 64;
document.body.appendChild(c);
const gl = c.getContext('webgl2');
gl.clearColor(0.2, 0.75, 0.35, 1.0);
gl.clear(gl.COLOR_BUFFER_BIT);
</script></body></html>)HTML";
    }

    auto& engine = EngineCore::GetInstance();
    std::error_code cwdEc;
    const std::filesystem::path savedCwd = std::filesystem::current_path(cwdEc);
    struct Cleanup
    {
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        std::filesystem::path PrevCwd;
        bool EngineInitialized = false;
        ~Cleanup()
        {
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
            if (!PrevCwd.empty())
            {
                std::error_code restoreEc;
                std::filesystem::current_path(PrevCwd, restoreEc);
            }
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{engine, renderServices, tempDir, savedCwd};

    ApplicationConfig appCfg{};
    appCfg.AssetDirectory = (tempDir / "Assets").string();
    appCfg.WorkspaceDirectory = tempDir.string();
    ASSERT_TRUE(engine.Initialize(appCfg));
    guard.EngineInitialized = true;

    renderServices.SetRuntimeExternalPresentManagedByEditor(false);
    ECS::World world;
    RegisterThreeJsSceneComponentAndSchema();
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::ThreeJsScene comp{};
    SetEntryScript(comp, "Assets/standalone.html");
    comp.AutoStart = true;
    world.AddComponentImmediate<Components::ThreeJsScene>(entity, comp);

    ThreeJsRuntimeSystem runtimeSystem(&renderServices);
    runtimeSystem.Update(world, 0.016f);

    ASSERT_NE(runtimeSystem.ActiveSession(), nullptr);
    EXPECT_TRUE(runtimeSystem.ActiveSession()->IsRunning());
    EXPECT_TRUE(runtimeSystem.ActiveSession()->WebGLRenderer().HasUsedWebGL());
    EXPECT_TRUE(renderServices.HasExternalRuntimePresentCallback());

    Rendering::RenderGraph::RGWindowFrame rgStream = Rendering::RenderGraph::MakeWindowRGFrame(*device);
    ASSERT_NE(rgStream.Frame, nullptr);
    rgStream.Frame->BeginFrame(0);
    const auto ext = renderServices.InvokeExternalRuntimePresent(*rgStream.Frame, 64, 64);
    EXPECT_TRUE(ext.Active);
    EXPECT_TRUE(ext.IsEncodedSrgb);
    EXPECT_TRUE(ext.Color.IsValid());
    rgStream.Frame->Execute();

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    std::string readErr;
    ASSERT_TRUE(runtimeSystem.ActiveSession()->WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, readErr))
        << readErr;
    ASSERT_EQ(outW, 64u);
    ASSERT_EQ(outH, 64u);
    const size_t midIdx = (32u * 64u + 32u) * 4u;
    EXPECT_LT(rgba[midIdx + 0u], 90u);
    EXPECT_GT(rgba[midIdx + 1u], 160u);
    EXPECT_LT(rgba[midIdx + 2u], 130u);

    // When Editor owns external presentation, standalone runtime must stand down cleanly.
    renderServices.SetRuntimeExternalPresentManagedByEditor(true);
    runtimeSystem.Update(world, 0.016f);
    EXPECT_FALSE(renderServices.HasExternalRuntimePresentCallback());
    EXPECT_FALSE(runtimeSystem.ActiveSession()->IsRunning());
}

TEST(ThreeJsRuntimeTests, ThreeJsRuntimeSystemAutoDiscoversThreeRootAndUsesWritableShaderCache)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_packaged_layout_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    const std::filesystem::path contentRoot = tempDir / "Bundle" / "Contents" / "Resources";
    const std::filesystem::path workspaceRoot = tempDir / "UserPrefs";
    std::filesystem::create_directories(contentRoot / "Assets" / "Web", ec);
    std::filesystem::create_directories(contentRoot / "Packages" / "threejs-runtime" / "Assets" / "three" / "build", ec);
    std::filesystem::create_directories(workspaceRoot, ec);

    {
        std::ofstream out(
            contentRoot / "Packages" / "threejs-runtime" / "Assets" / "three" / "build" / "three.module.js",
            std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << "export const TEST_COLOR = [0.1, 0.6, 0.85, 1.0];\n"
               "export class WebGLRenderer {}\n";
    }
    {
        std::ofstream out(contentRoot / "Assets" / "Web" / "packaged.html", std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"HTML(<!DOCTYPE html>
<html><body><script type="module">
import { TEST_COLOR } from 'three';
const c = document.createElement('canvas');
c.width = 32;
c.height = 32;
const gl = c.getContext('webgl2');
gl.clearColor(TEST_COLOR[0], TEST_COLOR[1], TEST_COLOR[2], TEST_COLOR[3]);
gl.clear(gl.COLOR_BUFFER_BIT);
</script></body></html>)HTML";
    }

    auto& engine = EngineCore::GetInstance();
    const std::filesystem::path savedCwd = std::filesystem::current_path(ec);
    struct Cleanup
    {
        EngineCore& Engine;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        std::filesystem::path PrevCwd;
        bool EngineInitialized = false;
        ~Cleanup()
        {
            if (EngineInitialized)
                Engine.Shutdown();
            Rs.Shutdown();
            if (!PrevCwd.empty())
            {
                std::error_code restoreEc;
                std::filesystem::current_path(PrevCwd, restoreEc);
            }
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{engine, renderServices, tempDir, savedCwd};

    ApplicationConfig appCfg{};
    appCfg.AssetDirectory = (contentRoot / "Assets").string();
    appCfg.WorkspaceDirectory = workspaceRoot.string();
    ASSERT_TRUE(engine.Initialize(appCfg));
    guard.EngineInitialized = true;

    renderServices.SetRuntimeExternalPresentManagedByEditor(false);
    ECS::World world;
    RegisterThreeJsSceneComponentAndSchema();
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::ThreeJsScene comp{};
    SetEntryScript(comp, "Assets/Web/packaged.html");
    comp.AutoStart = true;
    world.AddComponentImmediate<Components::ThreeJsScene>(entity, comp);

    ThreeJsRuntimeSystem runtimeSystem(&renderServices);
    runtimeSystem.Update(world, 0.016f);

    ASSERT_NE(runtimeSystem.ActiveSession(), nullptr);
    EXPECT_TRUE(runtimeSystem.ActiveSession()->IsRunning());
    EXPECT_EQ(runtimeSystem.ActiveSession()->JsRuntime().Config().ThreeRoot.lexically_normal(),
              (contentRoot / "Packages" / "threejs-runtime" / "Assets" / "three").lexically_normal());
    EXPECT_TRUE(std::filesystem::exists(workspaceRoot / ".Cache" / "ThreeJsShaderCache"));
    EXPECT_FALSE(std::filesystem::exists(contentRoot / "Intermediate"));
}

TEST(ThreeJsRuntimeTests, ThreeJsInputForwarderSupportsPointerLockAndRawMouseDelta)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_pointer_lock_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path jsPath = tempDir / "pointer_lock.js";
    {
        std::ofstream out(jsPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const canvas = document.createElement('canvas');
canvas.width = 64;
canvas.height = 64;
document.body.appendChild(canvas);
const gl = canvas.getContext('webgl2');
gl.clearColor(0.2, 0.2, 0.2, 1.0);
gl.clear(gl.COLOR_BUFFER_BIT);
globalThis.__plState = { changes: 0, locked: false, resolves: 0, moves: [] };
document.addEventListener('pointerlockchange', () => {
    globalThis.__plState.changes++;
    globalThis.__plState.locked = (document.pointerLockElement === canvas);
});
document.addEventListener('mousemove', (e) => {
    globalThis.__plState.moves.push({ mx: e.movementX, my: e.movementY });
});
globalThis.__reqLock = () => {
    canvas.requestPointerLock().then(() => { globalThis.__plState.resolves++; });
};
globalThis.__exitLock = () => { document.exitPointerLock(); };
)JS";
    }

    ECS::World world;
    RegisterThreeJsSceneComponent();
    ThreeJsSession session;
    ThreeJsSessionConfig cfg{};
    cfg.EntryScript = jsPath;
    cfg.Viewport.Width = 64;
    cfg.Viewport.Height = 64;

    struct Cleanup
    {
        ThreeJsSession& Session;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        ~Cleanup()
        {
            Session.Stop();
            Rs.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{session, renderServices, tempDir};

    std::string err;
    ASSERT_TRUE(session.Start(cfg, world, &renderServices, nullptr, err)) << err;
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("globalThis.__reqLock();", "<req-lock>", err)) << err;
    EXPECT_TRUE(session.Shims().IsPointerLockRequested());

    Input::InputSystem input;
    input.OnWindowFocus(true);
    ThreeJsInputForwarder forwarder;

    forwarder.ForwardInput(session, &input);
    EXPECT_EQ(input.GetPointerLockState(), Input::PointerLockState::Pending);

    // Host grants pointer lock and delivers raw mouse motion beyond the window.
    Input::IRawInputSink& rawSink = input;
    rawSink.OnPointerLock(true);
    input.OnMouseMove({100.0f, 100.0f}); // restart anchor after lock transitions
    input.OnMouseMove({127.0f, 82.0f});  // dx=+27, dy=-18
    input.Update(0.016f);
    forwarder.ForwardInput(session, &input);

    EXPECT_EQ(input.GetPointerLockState(), Input::PointerLockState::Locked);
    EXPECT_TRUE(session.Shims().IsPointerLockActive());

    // Simulate JS calling document.exitPointerLock() and releasing host request.
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("globalThis.__plJson = JSON.stringify(globalThis.__plState);",
                                                   "<read-pl>", err))
        << err;
    {
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue val = JS_GetPropertyStr(ctx, g, "__plJson");
        const char* raw = JS_ToCString(ctx, val);
        const std::string jsonStr = raw ? raw : "{}";
        if (raw)
            JS_FreeCString(ctx, raw);
        JS_FreeValue(ctx, val);
        JS_FreeValue(ctx, g);
        const nlohmann::json st = nlohmann::json::parse(jsonStr);
        EXPECT_TRUE(st.value("locked", false));
        EXPECT_EQ(st.value("changes", 0), 1);
        EXPECT_EQ(st.value("resolves", 0), 1);
        ASSERT_GE(st["moves"].size(), 1u);
        EXPECT_NEAR(st["moves"].back().value("mx", 0.0f), 27.0f, 1e-2f);
        EXPECT_NEAR(st["moves"].back().value("my", 0.0f), -18.0f, 1e-2f);
    }

    ASSERT_TRUE(session.JsRuntime().EvaluateScript("globalThis.__exitLock();", "<exit-lock>", err)) << err;
    forwarder.ForwardInput(session, &input);
    rawSink.OnPointerLock(false);
    forwarder.ForwardInput(session, &input);
    EXPECT_EQ(input.GetPointerLockState(), Input::PointerLockState::Unlocked);
    EXPECT_FALSE(session.Shims().IsPointerLockActive());
}

TEST(ThreeJsRuntimeTests, ThreeJsInputForwarderMapsStandardGamepadAndEvents)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_gamepad_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path jsPath = tempDir / "gamepad.js";
    {
        std::ofstream out(jsPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const canvas = document.createElement('canvas');
canvas.width = 64;
canvas.height = 64;
document.body.appendChild(canvas);
const gl = canvas.getContext('webgl2');
gl.clearColor(0.2, 0.2, 0.2, 1.0);
gl.clear(gl.COLOR_BUFFER_BIT);
globalThis.__gpLog = { connectedEvents: 0, disconnectedEvents: 0 };
window.addEventListener('gamepadconnected', (e) => {
    globalThis.__gpLog.connectedEvents++;
    globalThis.__gpLog.lastId = e.gamepad ? e.gamepad.id : '';
});
window.addEventListener('gamepaddisconnected', () => {
    globalThis.__gpLog.disconnectedEvents++;
});
)JS";
    }

    ECS::World world;
    RegisterThreeJsSceneComponent();
    ThreeJsSession session;
    ThreeJsSessionConfig cfg{};
    cfg.EntryScript = jsPath;
    cfg.Viewport.Width = 64;
    cfg.Viewport.Height = 64;

    struct Cleanup
    {
        ThreeJsSession& Session;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        ~Cleanup()
        {
            Session.Stop();
            Rs.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{session, renderServices, tempDir};

    std::string err;
    ASSERT_TRUE(session.Start(cfg, world, &renderServices, nullptr, err)) << err;

    Input::InputSystem input;
    input.OnWindowFocus(true);
    ThreeJsInputForwarder forwarder;

    // InputScriptApi: LeftY +1 is pushed UP -> W3C standard Gamepad axis[1] must be -1 (up).
    const std::array<float, Input::kGamepadAxisCount> axes{0.5f, 0.75f, -0.25f, -0.5f, 0.0f, 0.8f};
    input.OnGamepadState(0, axes.data(), static_cast<int>(axes.size()), true);
    input.OnGamepadButton(0, static_cast<int>(Input::GamepadButton::A), true);
    input.OnGamepadButton(0, static_cast<int>(Input::GamepadButton::DpadRight), true);
    forwarder.ForwardInput(session, &input);

    const std::string readJs = R"JS(
const pads = navigator.getGamepads();
globalThis.__gpSnap = JSON.stringify({
    len: pads.length,
    log: globalThis.__gpLog,
    gp0: pads[0] ? {
        connected: pads[0].connected,
        mapping: pads[0].mapping,
        axes: pads[0].axes,
        btnA: pads[0].buttons[0],
        btnRT: pads[0].buttons[7],
        btnDpadR: pads[0].buttons[15]
    } : null
});
)JS";
    ASSERT_TRUE(session.JsRuntime().EvaluateScript(readJs, "<read-gp>", err)) << err;
    {
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue val = JS_GetPropertyStr(ctx, g, "__gpSnap");
        const char* raw = JS_ToCString(ctx, val);
        const std::string jsonStr = raw ? raw : "{}";
        if (raw)
            JS_FreeCString(ctx, raw);
        JS_FreeValue(ctx, val);
        JS_FreeValue(ctx, g);
        const nlohmann::json snap = nlohmann::json::parse(jsonStr);
        EXPECT_EQ(snap.value("len", 0), 4);
        EXPECT_EQ(snap["log"].value("connectedEvents", 0), 1);
        ASSERT_FALSE(snap["gp0"].is_null());
        EXPECT_TRUE(snap["gp0"].value("connected", false));
        EXPECT_EQ(snap["gp0"].value("mapping", ""), "standard");
        EXPECT_NEAR(snap["gp0"]["axes"][0].get<float>(), 0.5f, 1e-3f);
        EXPECT_NEAR(snap["gp0"]["axes"][1].get<float>(), -0.75f, 1e-3f);
        EXPECT_NEAR(snap["gp0"]["axes"][2].get<float>(), -0.25f, 1e-3f);
        EXPECT_NEAR(snap["gp0"]["axes"][3].get<float>(), 0.5f, 1e-3f);
        EXPECT_TRUE(snap["gp0"]["btnA"].value("pressed", false));
        EXPECT_TRUE(snap["gp0"]["btnRT"].value("pressed", false));
        EXPECT_NEAR(snap["gp0"]["btnRT"].value("value", 0.0f), 0.8f, 1e-3f);
        EXPECT_TRUE(snap["gp0"]["btnDpadR"].value("pressed", false));
    }

    input.OnGamepadButton(0, static_cast<int>(Input::GamepadButton::A), false);
    input.OnGamepadButton(0, static_cast<int>(Input::GamepadButton::DpadRight), false);
    input.OnGamepadState(0, nullptr, 0, false);
    forwarder.ForwardInput(session, &input);

    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "globalThis.__gpAfter = JSON.stringify({ disconnected: globalThis.__gpLog.disconnectedEvents, p0: navigator.getGamepads()[0] });",
        "<read-gp-after>", err))
        << err;
    {
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue val = JS_GetPropertyStr(ctx, g, "__gpAfter");
        const char* raw = JS_ToCString(ctx, val);
        const std::string jsonStr = raw ? raw : "{}";
        if (raw)
            JS_FreeCString(ctx, raw);
        JS_FreeValue(ctx, val);
        JS_FreeValue(ctx, g);
        const nlohmann::json after = nlohmann::json::parse(jsonStr);
        EXPECT_EQ(after.value("disconnected", 0), 1);
        EXPECT_TRUE(after["p0"].is_null());
    }
}

TEST(ThreeJsRuntimeTests, BrowserShimsAndForwarderDispatchW3CTouchEvents)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    Engine::Renderer::RenderServices renderServices;
    if (!renderServices.Initialize(device))
        GTEST_SKIP() << "RenderServices did not initialize";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_touch_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);
    const std::filesystem::path jsPath = tempDir / "touch.js";
    {
        std::ofstream out(jsPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out << R"JS(
const canvas = document.createElement('canvas');
canvas.width = 64;
canvas.height = 64;
document.body.appendChild(canvas);
const gl = canvas.getContext('webgl2');
gl.clearColor(0.2, 0.2, 0.2, 1.0);
gl.clear(gl.COLOR_BUFFER_BIT);
globalThis.__touchDesktopCheck = {
    hasOnTouchStart: ('ontouchstart' in window),
    initialMaxTouchPoints: navigator.maxTouchPoints,
    events: []
};
canvas.addEventListener('touchstart', (e) => {
    e.preventDefault();
    globalThis.__touchDesktopCheck.events.push({
        type: 'touchstart',
        len: e.touches.length,
        changed: e.changedTouches.length,
        x0: e.touches.item(0) ? e.touches.item(0).clientX : -1,
        maxPoints: navigator.maxTouchPoints
    });
});
canvas.addEventListener('touchmove', (e) => {
    globalThis.__touchDesktopCheck.events.push({
        type: 'touchmove',
        len: e.touches.length,
        changed: e.changedTouches.length,
        x1: e.touches[1] ? e.touches[1].clientX : -1
    });
});
canvas.addEventListener('touchend', (e) => {
    globalThis.__touchDesktopCheck.events.push({
        type: 'touchend',
        len: e.touches.length,
        changed: e.changedTouches.length
    });
});
)JS";
    }

    ECS::World world;
    RegisterThreeJsSceneComponent();
    ThreeJsSession session;
    ThreeJsSessionConfig cfg{};
    cfg.EntryScript = jsPath;
    cfg.Viewport.Width = 64;
    cfg.Viewport.Height = 64;

    struct Cleanup
    {
        ThreeJsSession& Session;
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        ~Cleanup()
        {
            Session.Stop();
            Rs.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } guard{session, renderServices, tempDir};

    std::string err;
    ASSERT_TRUE(session.Start(cfg, world, &renderServices, nullptr, err)) << err;

    ThreeJsInputForwarder forwarder;
    // Two-finger pinch gesture: start id 1, start id 2, move id 2, end id 1.
    const bool notPrevented = forwarder.DispatchTouchEvent(session, "touchstart", {{1, 10.0f, 20.0f}});
    EXPECT_FALSE(notPrevented); // canvas listener called e.preventDefault()
    forwarder.DispatchTouchEvent(session, "touchstart", {{2, 50.0f, 20.0f}});
    forwarder.DispatchTouchEvent(session, "touchmove", {{2, 58.0f, 24.0f}});
    forwarder.DispatchTouchEvent(session, "touchend", {{1, 10.0f, 20.0f}});

    ASSERT_TRUE(session.JsRuntime().EvaluateScript(
        "globalThis.__touchJson = JSON.stringify(globalThis.__touchDesktopCheck);", "<read-touch>", err))
        << err;
    JSContext* ctx = session.JsRuntime().Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue val = JS_GetPropertyStr(ctx, g, "__touchJson");
    const char* raw = JS_ToCString(ctx, val);
    const std::string jsonStr = raw ? raw : "{}";
    if (raw)
        JS_FreeCString(ctx, raw);
    JS_FreeValue(ctx, val);
    JS_FreeValue(ctx, g);

    const nlohmann::json snap = nlohmann::json::parse(jsonStr);
    EXPECT_FALSE(snap.value("hasOnTouchStart", true));
    EXPECT_EQ(snap.value("initialMaxTouchPoints", -1), 0);
    ASSERT_EQ(snap["events"].size(), 4u);
    EXPECT_EQ(snap["events"][0].value("type", ""), "touchstart");
    EXPECT_EQ(snap["events"][0].value("len", 0), 1);
    EXPECT_NEAR(snap["events"][0].value("x0", 0.0f), 10.0f, 1e-2f);
    EXPECT_GE(snap["events"][0].value("maxPoints", 0), 1);
    EXPECT_EQ(snap["events"][1].value("type", ""), "touchstart");
    EXPECT_EQ(snap["events"][1].value("len", 0), 2);
    EXPECT_EQ(snap["events"][1].value("changed", 0), 1);
    EXPECT_EQ(snap["events"][2].value("type", ""), "touchmove");
    EXPECT_EQ(snap["events"][2].value("len", 0), 2);
    EXPECT_NEAR(snap["events"][2].value("x1", 0.0f), 58.0f, 1e-2f);
    EXPECT_EQ(snap["events"][3].value("type", ""), "touchend");
    EXPECT_EQ(snap["events"][3].value("len", 0), 1);
    EXPECT_EQ(snap["events"][3].value("changed", 0), 1);
}

TEST(ThreeJsRuntimeTests, RealWebGpuRendererMeshStandardNodeMaterialAndComputeWgsl)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    if (!std::filesystem::exists(sourceRoot / "Apps/WebLibrary/ts/node_modules/three/build/three.webgpu.js"))
        GTEST_SKIP() << "three.webgpu.js not present";

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_webgpu_pbr_compute_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.mjs";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three/webgpu';
import { Fn, instanceIndex, storage, vec4 } from 'three/tsl';

const canvas = document.createElement('canvas');
canvas.width = 64;
canvas.height = 64;

const renderer = new THREE.WebGPURenderer({ canvas, antialias: false });
const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(45, 1.0, 0.1, 50);
camera.position.set(0, 0, 3.2);
camera.lookAt(0, 0, 0);

const dirLight = new THREE.DirectionalLight(0xffffff, 3.0);
dirLight.position.set(1.5, 2.0, 3.0);
scene.add(dirLight);

const ptLight = new THREE.PointLight(0xffffff, 2.5, 20);
ptLight.position.set(-1.0, 1.0, 2.5);
scene.add(ptLight);

const ambLight = new THREE.AmbientLight(0xffffff, 0.8);
scene.add(ambLight);

const storageAttr = new THREE.StorageBufferAttribute(4, 4);
const storageNode = storage(storageAttr, 'vec4', 4);
const computeWrite = Fn(() => {
    storageNode.element(instanceIndex).assign(vec4(0.12, 0.92, 0.30, 1.0));
})().compute(4);

const pbrMat = new THREE.MeshStandardNodeMaterial({
    roughness: 0.4,
    metalness: 0.05,
});
pbrMat.colorNode = storageNode.element(0).xyz;

const mesh = new THREE.Mesh(new THREE.BoxGeometry(2.2, 2.2, 1.0), pbrMat);
scene.add(mesh);

globalThis.__pbrComputeState = { ok: false, err: '', computeRan: false };

(async () => {
    try {
        await renderer.init();
        renderer.setSize(64, 64, false);
        await renderer.computeAsync(computeWrite);
        globalThis.__pbrComputeState.computeRan = true;
        await renderer.renderAsync(scene, camera);
        globalThis.__pbrComputeState.ok = true;
    } catch (e) {
        globalThis.__pbrComputeState.err = String(e && (e.message || e)) + '\n' + (e && e.stack ? e.stack : '');
    }
})();
)JS";
    }

    ECS::World world;
    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, false};

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    bool done = false;
    bool computeRan = false;
    for (int i = 0; i < 60 && !done; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        JSContext* ctx = session.JsRuntime().Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue st = JS_GetPropertyStr(ctx, g, "__pbrComputeState");
        JSValue okv = JS_GetPropertyStr(ctx, st, "ok");
        JSValue compv = JS_GetPropertyStr(ctx, st, "computeRan");
        JSValue errv = JS_GetPropertyStr(ctx, st, "err");
        done = (JS_ToBool(ctx, okv) > 0);
        computeRan = (JS_ToBool(ctx, compv) > 0);
        if (const char* es = JS_ToCString(ctx, errv))
        {
            if (*es)
            {
                FAIL() << "Real WebGPURenderer MeshStandardNodeMaterial + computeAsync failed: " << es;
            }
            JS_FreeCString(ctx, es);
        }
        JS_FreeValue(ctx, errv);
        JS_FreeValue(ctx, compv);
        JS_FreeValue(ctx, okv);
        JS_FreeValue(ctx, st);
        JS_FreeValue(ctx, g);
    }
    EXPECT_TRUE(done);
    EXPECT_TRUE(computeRan);
    EXPECT_TRUE(session.WebGpuBridge().IsActive());
    EXPECT_GT(session.WebGpuBridge().CompiledShaderModuleCount(), 0u);
    EXPECT_GT(session.SceneMirror().OwnedEntityCount(), 0u);

    std::vector<uint8_t> rgba;
    uint32_t outW = 0, outH = 0;
    ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(rgba, outW, outH, error)) << error;
    ASSERT_EQ(outW, 64u);
    ASSERT_EQ(outH, 64u);

    const size_t midIdx = (32u * 64u + 32u) * 4u;
    EXPECT_GT(rgba[midIdx + 1u], 60u);
    EXPECT_GT(rgba[midIdx + 1u], rgba[midIdx + 0u]);
    EXPECT_GT(rgba[midIdx + 1u], rgba[midIdx + 2u]);

    // Verify Real WebGPU + PathTracingEnabled automatically selects unified native PathTracing mode
    Components::ThreeJsScene ptComp{};
    ptComp.PathTracingEnabled = true;
    ptComp.UseNativePathTracer = false;
    session.SyncNativePathTracingFromComponent(ptComp);
    EXPECT_TRUE(session.SceneMirror().IsNativePathTracingActive());
    EXPECT_TRUE(session.GetStatus().NativePathTracingActive);
    EXPECT_FALSE(session.WebGLRenderer().PathTracingSettings().Enabled);

    session.Stop();
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ThreeJsRuntimeTests, ThreeJsSceneMirrorUnifiesMeshesMaterialsLightsWithNativePathTracingService)
{
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    RegisterThreeJsSceneComponentAndSchema();

    const std::filesystem::path sourceRoot(GE_THREEJS_SOURCE_ROOT);
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "lucia_threejs_unified_mirror_pt_test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    const std::filesystem::path entryJs = tempDir / "main.mjs";
    {
        std::ofstream mf(entryJs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as THREE from 'three';

const renderer = new THREE.WebGLRenderer({ antialias: true });
renderer.setSize(64, 64);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(45, 1.0, 0.1, 100);
camera.position.set(0, 1.5, 5);
camera.lookAt(0, 0, 0);

const mat = new THREE.MeshStandardMaterial({
    color: 0xcc4422,
    roughness: 0.25,
    metalness: 0.75,
    emissive: 0x112233,
    emissiveIntensity: 2.0,
    side: THREE.DoubleSide,
});
const sphere = new THREE.Mesh(new THREE.SphereGeometry(0.8, 12, 8), mat);
sphere.name = 'HeroSphere';
sphere.castShadow = true;
sphere.receiveShadow = true;
scene.add(sphere);

// Geometry intentionally without normals to exercise computed fallback vertex normals
const noNormGeo = new THREE.BufferGeometry();
noNormGeo.setAttribute('position', new THREE.BufferAttribute(new Float32Array([
    -1, -1, 0,
     1, -1, 0,
     0,  1, 0,
]), 3));
const tri = new THREE.Mesh(noNormGeo, new THREE.MeshStandardMaterial({ color: 0x22cc44 }));
tri.name = 'NoNormalTri';
scene.add(tri);

// Unsupported in a shared raster scene. Keep a proxy for inspection.
const helper = new THREE.Mesh(new THREE.BoxGeometry(), new THREE.MeshStandardMaterial({ colorWrite: false }));
helper.name = 'InvisibleHelper';
scene.add(helper);

const sun = new THREE.DirectionalLight(0xfff0d0, 2.5);
sun.name = 'KeySun';
sun.castShadow = true;
sun.position.set(3, 4, 2);
sun.target.position.set(0, 0, 0);
scene.add(sun);
scene.add(sun.target);

const bulb = new THREE.PointLight(0x88ccff, 3.5, 12);
bulb.name = 'FillBulb';
bulb.position.set(-2, 1.5, 1);
scene.add(bulb);

const batch = new THREE.InstancedMesh(new THREE.BoxGeometry(), mat, 65);
batch.name = 'ThreeJsBatch';
batch.castShadow = true;
batch.position.set(3, 0, 0);
batch.setMatrixAt(0, new THREE.Matrix4().makeTranslation(1, 0, -2));
batch.setMatrixAt(1, new THREE.Matrix4().makeTranslation(4, 0, -3));
batch.setMatrixAt(2, new THREE.Matrix4().makeTranslation(7, 0, -4));
batch.setMatrixAt(64, new THREE.Matrix4().makeTranslation(100, 0, -4));
globalThis.setBatchX = (x) => { batch.position.x = x; };
globalThis.replaceFirstMatrix = (x) => {
    batch.instanceMatrix.array = batch.instanceMatrix.array.slice();
    batch.setMatrixAt(0, new THREE.Matrix4().makeTranslation(x, 0, -2));
};
globalThis.tintFirstInstance = (r) => batch.setColorAt(0, new THREE.Color().setRGB(r, 0.375, 0.75));
globalThis.setFirstInstance = (x) => batch.setMatrixAt(0, new THREE.Matrix4().makeTranslation(x, 0, -2));
globalThis.drawBatch = (count, visible = true) => {
    if (count < 0) {
        scene.remove(batch);
    } else {
        scene.add(batch);
        batch.count = count;
        batch.visible = visible;
    }
    renderer.render(scene, camera);
};

let colorBatch;
globalThis.drawColorBatch = phase => {
    if (phase < 0) {
        scene.remove(colorBatch);
    } else {
        const color = new THREE.Color();
        if (!colorBatch) {
            colorBatch = new THREE.InstancedMesh(
                new THREE.BoxGeometry(), new THREE.MeshStandardMaterial(), 10000);
            colorBatch.name = 'ColorBatch10000';
            colorBatch.castShadow = true;
            const matrix = new THREE.Matrix4();
            for (let index = 0; index < colorBatch.count; ++index) {
                colorBatch.setMatrixAt(index, matrix.makeTranslation(index % 100 * 0.25, 0, -Math.floor(index / 100) * 0.25));
                if (index % 2 === 0) colorBatch.setColorAt(index, color.setRGB(0.125, 0.5, 0.875));
            }
            scene.add(colorBatch);
        }
        if (phase === 1) {
            for (let index = 63; index < colorBatch.count; index += 100)
                colorBatch.setColorAt(index, color.setRGB(0.75, 0.25, 0.5));
        }
        if (phase === 2) {
            for (let index = 0; index < colorBatch.count; ++index)
                colorBatch.setColorAt(index, color.setRGB(0.875, index % 2 ? 0.75 : 0.25, 1.25));
        }
        if (phase === 3) colorBatch.instanceColor = null;
    }
    renderer.render(scene, camera);
};

renderer.render(scene, camera);
)JS";
    }

    Engine::Renderer::RenderServices renderServices;
    ASSERT_TRUE(renderServices.Initialize(device));
    struct RsCleanup
    {
        Engine::Renderer::RenderServices& Rs;
        const std::filesystem::path& Dir;
        ~RsCleanup()
        {
            Rs.Shutdown();
            std::error_code rmEc;
            std::filesystem::remove_all(Dir, rmEc);
        }
    } cleanup{renderServices, tempDir};

    ECS::World world;
    const ECS::EntityHandle rootEntity = world.CreateEntity();
    Components::ThreeJsScene sceneComp{};
    SetEntryScript(sceneComp, entryJs.string());
    sceneComp.PathTracingEnabled = false;
    sceneComp.UseNativePathTracer = false;
    world.AddComponentImmediate<Components::ThreeJsScene>(rootEntity, sceneComp);

    ThreeJsSessionConfig config;
    config.EntryScript = entryJs;
    config.ThreeRoot = sourceRoot / "Apps/WebLibrary/ts/node_modules/three";
    config.WebLibraryRoot = sourceRoot / "Apps/WebLibrary/ts/dist/src";
    config.ProjectRoot = tempDir;
    config.DeviceOverride = device;
    config.ShaderCacheRoot = tempDir / "shader-cache";
    config.Viewport = {64, 64, 1.0, false};
    config.MirrorRootEntity = rootEntity;

    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, &renderServices, nullptr, error)) << error;

    // Schema round-trip persistence for native presentation settings.
    {
        ECS::World schemaWorldA;
        const ECS::EntityHandle sRootA = schemaWorldA.CreateEntity();
        schemaWorldA.AddComponentImmediate(sRootA, Components::Name{Components::MakeName("Three.js Scene")});
        Components::ThreeJsScene src{};
        SetEntryScript(src, "Scripts/unified.mjs");
        src.PathTracingEnabled = true;
        src.UseNativePathTracer = true;
        src.UseSharedScene = true;
        schemaWorldA.AddComponentImmediate(sRootA, src);

        const std::filesystem::path schemaScenePath = tempDir / "UnifiedPt.scene";
        Scene::SceneWriteOptions writeOpts{};
        writeOpts.ensureSceneEntityTags = true;
        const auto writeRes = Scene::WriteSceneFile(schemaWorldA, schemaScenePath, writeOpts);
        ASSERT_TRUE(static_cast<bool>(writeRes)) << (writeRes.Error ? writeRes.Error->message : "write error");

        ECS::World schemaWorldB;
        const auto readRes = Scene::ReadSceneInto(schemaWorldB, schemaScenePath);
        ASSERT_TRUE(static_cast<bool>(readRes)) << (readRes.Error ? readRes.Error->message : "read error");
        bool checked = false;
        schemaWorldB.Query<ECS::Read<Components::ThreeJsScene>>().Each(
            [&](ECS::EntityHandle, const Components::ThreeJsScene& loaded) {
                EXPECT_TRUE(loaded.PathTracingEnabled);
                EXPECT_TRUE(loaded.UseNativePathTracer);
                EXPECT_TRUE(loaded.UseSharedScene);
                checked = true;
            });
        EXPECT_TRUE(checked);
    }

    // Before enabling unified mode: no native MeshRenderer, Light, or PathTracingEffect volume
    int mrCount = 0, lightCount = 0, ptVolCount = 0;
    world.Query<ECS::Read<Components::MeshRenderer>>().Each([&](ECS::EntityHandle, const Components::MeshRenderer&) {
        ++mrCount;
    });
    world.Query<ECS::Read<Components::Light>>().Each([&](ECS::EntityHandle, const Components::Light&) {
        ++lightCount;
    });
    world.Query<ECS::Read<Components::PathTracingEffect>>().Each(
        [&](ECS::EntityHandle, const Components::PathTracingEffect&) { ++ptVolCount; });
    EXPECT_EQ(mrCount, 0);
    EXPECT_EQ(lightCount, 0);
    EXPECT_EQ(ptVolCount, 0);

    const ECS::EntityHandle nativeCube = world.CreateEntity();
    world.AddComponentImmediate(nativeCube, Components::MeshRenderer{});

    sceneComp.UseSharedScene = true;
    session.SyncNativePathTracingFromComponent(sceneComp);
    EXPECT_TRUE(session.SceneMirror().UsesNativePresentation());
    EXPECT_FALSE(session.SceneMirror().IsNativePathTracingActive());

    int sharedMeshes = 0;
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::Name>>().Each(
        [&](ECS::EntityHandle, const Components::MeshRenderer& renderer, const Components::Name& name) {
            EXPECT_NE(name.View(), "InvisibleHelper");
            if (name.View() == "HeroSphere" || name.View() == "NoNormalTri")
            {
                ++sharedMeshes;
                EXPECT_EQ(renderer.receiveShadows, name.View() == "HeroSphere");
                EXPECT_EQ(renderer.shadowCasting,
                          name.View() == "HeroSphere" ? Components::ShadowCasting::On : Components::ShadowCasting::Off);
            }
        });
    EXPECT_EQ(sharedMeshes, 2);
    EXPECT_TRUE(world.HasComponent<Components::MeshRenderer>(nativeCube));
    world.Query<ECS::Read<Components::PathTracingEffect>>().Each(
        [](ECS::EntityHandle, const Components::PathTracingEffect&) { ADD_FAILURE() << "Shared Scene added path tracing"; });

    ASSERT_NE(renderServices.GetGPUScene(), nullptr);
    const auto liveInstances = [&renderServices]() { return renderServices.GetGPUScene()->GetLiveInstanceCount(); };
    const uint32_t previousInstances = liveInstances();
    const auto originalProxies = session.SceneMirror().OwnedEntityCount();
    const auto drawBatch = [&](const char* script) {
        if (!session.JsRuntime().EvaluateScript(script, "<batch-probe>", error))
            return false;
        renderServices.BeginWorldDrawFrame();
        renderServices.BuildWorldBatchKeys();
        return true;
    };
    const auto batchCamera = renderServices.Views().AllocateCamera("Three.js batch camera");
    const auto batchView = renderServices.Views().AllocateView("Three.js batch view", batchCamera);
    renderServices.Views().SetViewWorldId(batchView, world.GetWorldId());
    const auto submitted = [&]() { return renderServices.GetWorldDrawBuilder().GetSubmissions(batchView); };
    ASSERT_TRUE(drawBatch("drawBatch(3)")) << error;
    ASSERT_EQ(submitted().size(), 3u);
    EXPECT_EQ(liveInstances(), previousInstances + 3u);
    EXPECT_EQ(session.SceneMirror().OwnedEntityCount(), originalProxies + 1u);
    const auto& rows = renderServices.GetGPUScene()->GetInstances();
    ASSERT_GE(rows.size(), 3u);
    EXPECT_NEAR(rows[rows.size() - 3u].transform[3][0], 4.0f, 1e-4f);
    EXPECT_NEAR(rows[rows.size() - 3u].transform[3][2], 2.0f, 1e-4f);

    const uint64_t worldId = world.GetWorldId();
    const auto contentVersion = renderServices.RenderContentVersion(worldId);
    const auto casterVersion = renderServices.ReadShadowCasterContentVersion(worldId);
    ASSERT_TRUE(drawBatch("setFirstInstance(8); drawBatch(3)")) << error;
    EXPECT_EQ(submitted().size(), 3u);
    EXPECT_GT(renderServices.RenderContentVersion(worldId), contentVersion);
    EXPECT_GT(renderServices.ReadShadowCasterContentVersion(worldId), casterVersion);
    const auto steadyContentVersion = renderServices.RenderContentVersion(worldId);
    const auto steadyCasterVersion = renderServices.ReadShadowCasterContentVersion(worldId);
    ASSERT_TRUE(drawBatch("drawBatch(3)")) << error;
    EXPECT_EQ(renderServices.RenderContentVersion(worldId), steadyContentVersion);
    EXPECT_EQ(renderServices.ReadShadowCasterContentVersion(worldId), steadyCasterVersion);

    renderServices.Views().SetViewRenderLayerMask(batchView, Rendering::RenderLayerMask::FromLayer(1));
    ASSERT_TRUE(drawBatch("drawBatch(3)")) << error;
    EXPECT_TRUE(submitted().empty());
    renderServices.Views().SetViewRenderLayerMask(batchView, Rendering::RenderLayerMask::Default());
    ASSERT_TRUE(drawBatch("drawBatch(3)")) << error;
    EXPECT_EQ(submitted().size(), 3u);

    const uint32_t secondSlot = static_cast<uint32_t>(rows.size() - 2u);
    const auto secondStamp = renderServices.GetGPUScene()->GetInstanceContinuityStamp(secondSlot);
    ASSERT_TRUE(drawBatch("setFirstInstance(NaN); drawBatch(3)")) << error;
    EXPECT_EQ(liveInstances(), previousInstances + 2u);
    EXPECT_EQ(renderServices.GetGPUScene()->GetInstanceContinuityStamp(secondSlot), secondStamp);
    EXPECT_NEAR(rows[secondSlot].transform[3][0], 7.0f, 1e-4f);
    ASSERT_TRUE(drawBatch("setFirstInstance(1); drawBatch(3)")) << error;
    EXPECT_EQ(liveInstances(), previousInstances + 3u);

    ASSERT_TRUE(drawBatch("drawBatch(65)")) << error;
    ASSERT_EQ(liveInstances(), previousInstances + 65u);
    EXPECT_NEAR(rows.back().transform[3][0], 103.0f, 1e-4f);
    ASSERT_TRUE(drawBatch("drawBatch(3)")) << error;
    ASSERT_EQ(liveInstances(), previousInstances + 3u);
    ECS::EntityHandle dirtyBatchProxy{};
    world.Query<ECS::Read<Components::Name>>().Each([&](ECS::EntityHandle entity, const Components::Name& name) {
        if (name.View() == "ThreeJsBatch")
            dirtyBatchProxy = entity;
    });
    const auto* dirtyBatchBounds = world.GetComponent<Components::LocalBounds>(dirtyBatchProxy);
    ASSERT_NE(dirtyBatchBounds, nullptr);
    EXPECT_NEAR(dirtyBatchBounds->Box.ToAABB().max.x, 7.5f, 1e-4f);

    const uint32_t firstSlot = static_cast<uint32_t>(rows.size() - 3u);
    ASSERT_TRUE(drawBatch("tintFirstInstance(0.25); replaceFirstMatrix(2); drawBatch(3); drawBatch(3)")) << error;
    EXPECT_NEAR(rows[firstSlot].transform[3][0], 5.0f, 1e-4f);
    EXPECT_NEAR(rows[firstSlot].prevTransform[3][0], 4.0f, 1e-4f);
    EXPECT_FLOAT_EQ(rows[firstSlot].custom0.x, 0.25f);
    const auto firstMovedStamp = renderServices.GetGPUScene()->GetInstanceContinuityStamp(firstSlot);
    const auto adjacentStamp = renderServices.GetGPUScene()->GetInstanceContinuityStamp(firstSlot + 1u);
    ASSERT_TRUE(drawBatch("tintFirstInstance(0.5); drawBatch(3)")) << error;
    EXPECT_EQ(rows[firstSlot].prevTransform, rows[firstSlot].transform);
    EXPECT_FLOAT_EQ(rows[firstSlot].custom0.x, 0.5f);
    EXPECT_GT(renderServices.GetGPUScene()->GetInstanceContinuityStamp(firstSlot), firstMovedStamp);
    EXPECT_EQ(renderServices.GetGPUScene()->GetInstanceContinuityStamp(firstSlot + 1u), adjacentStamp);
    EXPECT_TRUE(renderServices.GetFrameMovers().empty());

    // Batch pose changes reach retained rows even when their local matrices stay byte-identical.
    ASSERT_TRUE(drawBatch("setBatchX(2048); drawBatch(3)")) << error;
    Mathematics::Vector3Int sector;
    Rendering::UnpackSector(rows[firstSlot].sectorPacked[0], rows[firstSlot].sectorPacked[1],
                            sector.X, sector.Y, sector.Z);
    EXPECT_GT(sector.X, 0);
    const auto sectorOrigin = static_cast<float>(sector.X) * Mathematics::kWorldSectorSize;
    EXPECT_NEAR(rows[firstSlot].transform[3][0] + sectorOrigin, 2050.0f, 1e-4f);
    EXPECT_NEAR(rows[firstSlot].prevTransform[3][0] + sectorOrigin, 5.0f, 1e-4f);
    ASSERT_TRUE(drawBatch("setBatchX(3); drawBatch(3)")) << error;

    ASSERT_TRUE(drawBatch("drawBatch(1)")) << error;
    EXPECT_EQ(liveInstances(), previousInstances + 1u);
    ASSERT_TRUE(drawBatch("drawBatch(1, false)")) << error;
    EXPECT_EQ(liveInstances(), previousInstances);
    EXPECT_TRUE(submitted().empty());
    ASSERT_TRUE(drawBatch("drawBatch(2)")) << error;
    EXPECT_EQ(liveInstances(), previousInstances + 2u);
    EXPECT_EQ(submitted().size(), 2u);
    ASSERT_TRUE(drawBatch("drawBatch(0)")) << error;
    ECS::EntityHandle batchProxy{};
    world.Query<ECS::Read<Components::Name>>().Each([&](ECS::EntityHandle entity, const Components::Name& name) {
        if (name.View() == "ThreeJsBatch")
            batchProxy = entity;
    });
    ASSERT_TRUE(batchProxy.IsValid());
    EXPECT_FALSE(session.SceneMirror().IsPickableEntity(batchProxy));
    EXPECT_FALSE(world.HasComponent<Components::LocalBounds>(batchProxy));

    // Visit every rendered row in a 10,000-copy batch, including white defaults and RGB edits.
    const auto verifyColors = [&](int phase) {
        const auto colorRows = submitted();
        ASSERT_EQ(colorRows.size(), 10000u);
        EXPECT_EQ(liveInstances(), previousInstances + 10000u);
        EXPECT_TRUE(renderServices.GetFrameMovers().empty());
        const auto& instances = renderServices.GetGPUScene()->GetInstances();
        std::vector<bool> visited(10000u);
        for (const auto& submission : colorRows)
        {
            ASSERT_LT(submission.instanceIndex, instances.size());
            const auto& row = instances[submission.instanceIndex];
            const int index = static_cast<int>(std::lround(row.transform[3][0] * 4.0f)) +
                              static_cast<int>(std::lround(row.transform[3][2] * 4.0f)) * 100;
            ASSERT_GE(index, 0);
            ASSERT_LT(index, 10000);
            EXPECT_FALSE(visited[index]);
            visited[index] = true;
            Mathematics::Vector4 expected{1.0f, 1.0f, 1.0f, 1.0f};
            if (phase <= 1 && index % 2 == 0)
                expected = {0.125f, 0.5f, 0.875f, 1.0f};
            if (phase == 1 && index % 100 == 63)
                expected = {0.75f, 0.25f, 0.5f, 1.0f};
            if (phase == 2)
                expected = {0.875f, index % 2 ? 0.75f : 0.25f, 1.25f, 1.0f};
            ASSERT_FLOAT_EQ(row.custom0.x, expected.x) << index;
            ASSERT_FLOAT_EQ(row.custom0.y, expected.y) << index;
            ASSERT_FLOAT_EQ(row.custom0.z, expected.z) << index;
            ASSERT_FLOAT_EQ(row.custom0.w, 1.0f);
        }
    };
    ASSERT_TRUE(drawBatch("drawColorBatch(0)")) << error;
    verifyColors(0);
    const auto beforeColorContent = renderServices.RenderContentVersion(worldId);
    const auto beforeColorShadows = renderServices.ReadShadowCasterContentVersion(worldId);
    ASSERT_TRUE(drawBatch("drawColorBatch(1); drawColorBatch(1)")) << error;
    verifyColors(1);
    EXPECT_GT(renderServices.RenderContentVersion(worldId), beforeColorContent);
    EXPECT_EQ(renderServices.ReadShadowCasterContentVersion(worldId), beforeColorShadows);
    ASSERT_TRUE(drawBatch("drawColorBatch(2)")) << error;
    verifyColors(2);
    ASSERT_TRUE(drawBatch("drawColorBatch(3)")) << error;
    verifyColors(3);
    ASSERT_TRUE(drawBatch("drawColorBatch(-1)")) << error;
    EXPECT_TRUE(submitted().empty());

    ASSERT_TRUE(drawBatch("drawBatch(2)")) << error;
    ASSERT_EQ(liveInstances(), previousInstances + 2u);

    const auto priorGeneration = renderServices.GPUSceneGeneration();
    renderServices.Shutdown();
    ASSERT_TRUE(renderServices.Initialize(device));
    ASSERT_NE(renderServices.GPUSceneGeneration(), priorGeneration);
    const auto sentinel = renderServices.GetGPUScene()->AddInstance({});
    ASSERT_NE(sentinel, Rendering::GPUScene::kInvalidInstanceIndex);
    ASSERT_TRUE(session.Tick(0.0f, error)) << error;
    renderServices.BeginWorldDrawFrame();
    renderServices.BuildWorldBatchKeys();
    EXPECT_EQ(liveInstances(), 3u);
    ASSERT_TRUE(drawBatch("drawBatch(-1)")) << error;
    EXPECT_EQ(liveInstances(), 1u);
    renderServices.GetGPUScene()->RemoveInstance(sentinel);
    EXPECT_EQ(session.SceneMirror().OwnedEntityCount(), originalProxies);

    sceneComp.UseSharedScene = false;
    session.SyncNativePathTracingFromComponent(sceneComp);
    EXPECT_FALSE(session.SceneMirror().UsesNativePresentation());
    EXPECT_TRUE(world.HasComponent<Components::MeshRenderer>(nativeCube));
    world.DestroyEntityImmediate(nativeCube);

    // Enable unified native path tracer mode
    sceneComp.PathTracingEnabled = true;
    sceneComp.UseNativePathTracer = true;
    sceneComp.PathTracingMaxBounces = 6;
    sceneComp.PathTracingSamplesPerPixel = 4;
    session.SyncNativePathTracingFromComponent(sceneComp);

    EXPECT_TRUE(session.SceneMirror().IsNativePathTracingActive());
    EXPECT_TRUE(session.GetStatus().NativePathTracingActive);
    EXPECT_FALSE(session.WebGLRenderer().PathTracingSettings().Enabled);

    int sphereCount = 0, triCount = 0, dirLightCount = 0, ptLightCount = 0;
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::Name>>().Each(
        [&](ECS::EntityHandle, const Components::MeshRenderer& mr, const Components::Name& nm) {
            const std::string_view nameStr = nm.View();
            if (nameStr == "HeroSphere" || nameStr == "NoNormalTri")
            {
                EXPECT_NE(mr.meshGpuHandleId, 0u);
                EXPECT_FALSE(mr.materialAssetGuid.IsNull());
                EXPECT_EQ(mr.shadowCasting, Components::ShadowCasting::On);
                const auto* mat = renderServices.Materials().Registry().Find(mr.materialAssetGuid.ToGuid());
                EXPECT_NE(mat, nullptr);
                if (nameStr == "HeroSphere")
                    ++sphereCount;
                else
                    ++triCount;
            }
        });
    EXPECT_EQ(sphereCount, 1);
    EXPECT_EQ(triCount, 1);

    world.Query<ECS::Read<Components::Light>, ECS::Read<Components::Name>, ECS::Read<Components::Transform>>().Each(
        [&](ECS::EntityHandle, const Components::Light& l, const Components::Name& nm, const Components::Transform& tf) {
            const std::string_view nameStr = nm.View();
            if (nameStr == "KeySun")
            {
                EXPECT_EQ(l.Type, Components::LightType::Directional);
                EXPECT_TRUE(l.CastsShadows);
                EXPECT_FLOAT_EQ(l.Intensity, 2.5f);
                // Lucia +Z forward column should point toward target (negative of sun position (3, 4, -2) in LH)
                const float* b = tf.Basis.Data();
                EXPECT_LT(b[6], -0.1f);
                EXPECT_LT(b[7], -0.1f);
                EXPECT_GT(b[8], 0.1f);
                ++dirLightCount;
            }
            else if (nameStr == "FillBulb")
            {
                EXPECT_EQ(l.Type, Components::LightType::Point);
                EXPECT_FLOAT_EQ(l.Intensity, 3.5f);
                EXPECT_FLOAT_EQ(l.Range, 12.0f);
                ++ptLightCount;
            }
        });
    EXPECT_EQ(dirLightCount, 1);
    EXPECT_EQ(ptLightCount, 1);

    int activePtVolumes = 0;
    world.Query<ECS::Read<Components::PostProcessVolume>, ECS::Read<Components::PathTracingEffect>>().Each(
        [&](ECS::EntityHandle, const Components::PostProcessVolume& vol, const Components::PathTracingEffect& pt) {
            EXPECT_TRUE(vol.IsGlobal);
            EXPECT_TRUE(pt.Enabled);
            EXPECT_EQ(pt.MaxBounces, 6);
            EXPECT_EQ(pt.SamplesPerPixel, 4);
            EXPECT_TRUE(pt.AdaptiveResolution);
            ++activePtVolumes;
        });
    EXPECT_EQ(activePtVolumes, 1);

    // Turning off PathTracing cleanly removes MeshRenderer, Light, and PathTracingEffect volume
    sceneComp.PathTracingEnabled = false;
    session.SyncNativePathTracingFromComponent(sceneComp);
    EXPECT_FALSE(session.SceneMirror().IsNativePathTracingActive());

    mrCount = 0;
    lightCount = 0;
    ptVolCount = 0;
    world.Query<ECS::Read<Components::MeshRenderer>>().Each([&](ECS::EntityHandle, const Components::MeshRenderer&) {
        ++mrCount;
    });
    world.Query<ECS::Read<Components::Light>>().Each([&](ECS::EntityHandle, const Components::Light&) {
        ++lightCount;
    });
    world.Query<ECS::Read<Components::PathTracingEffect>>().Each(
        [&](ECS::EntityHandle, const Components::PathTracingEffect&) { ++ptVolCount; });
    EXPECT_EQ(mrCount, 0);
    EXPECT_EQ(lightCount, 0);
    EXPECT_EQ(ptVolCount, 0);

    session.Stop();

    auto* savedComponent = world.GetComponentForWrite<Components::ThreeJsScene>(rootEntity);
    ASSERT_NE(savedComponent, nullptr);
    savedComponent->UseSharedScene = true;
    const ECS::EntityHandle authoredCamera = world.CreateEntity();
    world.AddComponentImmediate(authoredCamera, Components::Camera{});

    ASSERT_TRUE(session.Start(config, world, &renderServices, nullptr, error)) << error;
    EXPECT_TRUE(session.GetStatus().SharedSceneActive);
    EXPECT_FALSE(session.WebGLRenderer().HasUsedWebGL());
    int cameraCount = 0;
    world.Query<ECS::Read<Components::Camera>>().Each([&](ECS::EntityHandle entity, const Components::Camera&) {
        EXPECT_EQ(entity, authoredCamera);
        ++cameraCount;
    });
    EXPECT_EQ(cameraCount, 1);

    Components::ThreeJsScene standalone{};
    session.SyncNativePathTracingFromComponent(standalone);
    EXPECT_FALSE(session.GetStatus().SharedSceneActive);
    EXPECT_TRUE(session.WebGLRenderer().HasUsedWebGL()) << "the one-shot scene redraws when leaving Shared Scene";
    EXPECT_TRUE(world.HasComponent<Components::Camera>(authoredCamera));
    session.Stop();
}

TEST(ThreeJsRuntimeTests, NativeGlLoaderResolvesAllRequiredOpenGl410Symbols)
{
    static std::vector<std::string> s_Lookups;
    static std::string s_DenyName;
    s_Lookups.clear();
    s_DenyName.clear();

    auto mockLookup = [](const char* name) -> GlLoader::GlProcAddressFn {
        if (!name)
            return nullptr;
        if (!s_DenyName.empty() && s_DenyName == name)
            return nullptr;
        s_Lookups.emplace_back(name);
        return reinterpret_cast<GlLoader::GlProcAddressFn>(+[]() {});
    };

    GlLoader::NativeGlProcs procs{};
    const char* missing = nullptr;
    ASSERT_TRUE(GlLoader::LoadNativeGlProcs(mockLookup, procs, &missing))
        << "Missing symbol: " << (missing ? missing : "<none>");
    EXPECT_EQ(missing, nullptr);
    EXPECT_EQ(s_Lookups.size(), GlLoader::kRequiredGlProcCount);
    EXPECT_NE(procs.glGenFramebuffers, nullptr);
    EXPECT_NE(procs.glTexSubImage3D, nullptr);
    EXPECT_NE(procs.glDrawElementsInstanced, nullptr);
    EXPECT_NE(procs.glVertexAttribDivisor, nullptr);
    EXPECT_NE(procs.glReadPixels, nullptr);

    for (const std::string& sym : s_Lookups)
        EXPECT_TRUE(sym.starts_with("gl")) << sym;

    // Verify failure path reports the exact missing OpenGL 4.1 Core entry point name.
    s_Lookups.clear();
    s_DenyName = "glDrawElementsInstanced";
    EXPECT_FALSE(GlLoader::LoadNativeGlProcs(mockLookup, procs, &missing));
    ASSERT_NE(missing, nullptr);
    EXPECT_STREQ(missing, "glDrawElementsInstanced");

    // Null lookup fails cleanly without dereferencing.
    EXPECT_FALSE(GlLoader::LoadNativeGlProcs(nullptr, procs, &missing));
}

} // namespace

TEST(ThreeJsRuntimeTests, AuthoredPoseBindingFollowsComposedSimulationPose)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const auto tempDir = std::filesystem::temp_directory_path() /
        ("lucia_threejs_pose_binding_" + GUID::Generate().ToString());
    ASSERT_TRUE(std::filesystem::create_directories(tempDir));
    struct TempCleanup
    {
        const std::filesystem::path& Path;
        ~TempCleanup()
        {
            std::error_code error;
            std::filesystem::remove_all(Path, error);
        }
    } cleanup{tempDir};
    const auto entry = tempDir / "bind.mjs";
    std::ofstream(entry) << R"JS(
import * as THREE from 'three';
const renderer = new THREE.WebGLRenderer();
const scene = new THREE.Scene();
const missing = new THREE.Group();
missing.userData.luciaEntityId = 'x'.repeat(65);
scene.add(missing);
const group = new THREE.Group();
group.name = 'Follower Parent';
group.position.x = 2;
scene.add(group);
const visual = new THREE.Group();
visual.name = 'Follower';
visual.userData.luciaEntityId = 'car';
group.add(visual);
const camera = new THREE.PerspectiveCamera();
globalThis.drawFollower = (x, z) => {
    renderer.render(scene, camera);
    const position = new THREE.Vector3().setFromMatrixPosition(visual.matrixWorld);
    if (Math.abs(position.x - x) > 1e-5 || Math.abs(position.z - z) > 1e-5)
        throw new Error('Follower pose is ' + position.toArray());
};
globalThis.drawFollower(7, -3);
)JS";

    ECS::World world;
    const auto host = world.CreateEntity();
    Components::Transform hostTransform{};
    hostTransform.Position.X = 10.0;
    world.AddComponentImmediate(host, hostTransform);

    const auto parent = world.CreateEntity();
    Components::Transform parentTransform{};
    parentTransform.Position.X = 12.0;
    world.AddComponentImmediate(parent, parentTransform);
    const auto source = world.CreateEntity();
    world.AddComponentImmediate(source, Components::SceneEntityTag{{'c', 'a', 'r'}});
    world.AddComponentImmediate(source, Components::Parent{parent});
    Components::Transform sourceTransform{};
    sourceTransform.Position.X = 5.0;
    sourceTransform.Position.Z = 3.0;
    world.AddComponentImmediate(source, sourceTransform);

    ThreeJsSessionConfig config{};
    config.EntryScript = entry;
    config.ThreeRoot = std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps/WebLibrary/ts/node_modules/three";
    config.MirrorRootEntity = host;
    config.DeviceOverride = device;
    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;

    ECS::EntityHandle follower{};
    ECS::EntityHandle followerParent{};
    world.Query<ECS::Read<Components::Name>>().Each([&](ECS::EntityHandle entity, const Components::Name& name) {
        if (name.View() == "Follower")
            follower = entity;
        else if (name.View() == "Follower Parent")
            followerParent = entity;
    });
    ASSERT_TRUE(follower.IsValid());
    ASSERT_TRUE(followerParent.IsValid());
    world.AddComponentImmediate(followerParent, Components::WorldTransform{});
    world.AddComponentImmediate(follower, Components::WorldTransform{});
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("drawFollower(7, -3);", "<stationary-follower>", error)) << error;
    const auto* rendered = world.GetComponent<Components::WorldTransform>(follower);
    ASSERT_NE(rendered, nullptr);
    EXPECT_NEAR(rendered->Position.X, 17.0, 1e-5);
    const auto* renderedParent = world.GetComponent<Components::WorldTransform>(followerParent);
    ASSERT_NE(renderedParent, nullptr);
    EXPECT_NEAR(renderedParent->Position.X, 12.0, 1e-5);

    const auto duplicate = world.CreateEntity();
    world.AddComponentImmediate(duplicate, Components::SceneEntityTag{{'c', 'a', 'r'}});
    world.AddComponentImmediate(duplicate, Components::Transform{});
    EXPECT_FALSE(session.SceneMirror().ReadAuthoredPose("car").has_value());
    world.DestroyEntityImmediate(duplicate);

    auto* transform = world.GetComponentForWrite<Components::Transform>(source);
    ASSERT_NE(transform, nullptr);
    transform->Position.X = 8.0;
    transform->Position.Z = 5.0;
    ASSERT_TRUE(session.JsRuntime().EvaluateScript("drawFollower(10, -5);", "<entity-movement>", error)) << error;
    EXPECT_TRUE(world.IsValid(source));

    world.DestroyEntityImmediate(source);
    EXPECT_FALSE(session.SceneMirror().ReadAuthoredPose("car").has_value());
    session.Stop();
    EXPECT_TRUE(world.IsValid(host));
    EXPECT_TRUE(world.IsValid(parent));
}

TEST(ThreeJsRuntimeTests, JscCompatTypedArrayOffsetsAndDetachArrayBuffer)
{
    QuickJsRuntime runtime;
    std::string error;
    ASSERT_TRUE(runtime.Initialize(ModuleLoaderConfig{}, error)) << error;
    JSContext* ctx = runtime.Context();
    ASSERT_NE(ctx, nullptr);

    // 1. JS_NewTypedArray with byte offset and omitted length computes element count using elemSz.
    std::vector<uint8_t> raw(24u, 0u);
    const double val = 42.5;
    std::memcpy(raw.data() + 8u, &val, sizeof(val));
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue ab = JS_NewArrayBufferCopy(ctx, raw.data(), raw.size());
    JSValue off = JS_NewInt32(ctx, 8);
    JSValue f64Args[2] = {ab, off};
    JSValue f64 = JS_NewTypedArray(ctx, 2, f64Args, JS_TYPED_ARRAY_FLOAT64);
    EXPECT_FALSE(JS_IsException(f64)) << runtime.ConsumeException();
    JS_SetPropertyStr(ctx, g, "__testF64", f64);

    JSValue u16Args[2] = {JS_DupValue(ctx, ab), JS_NewInt32(ctx, 8)};
    JSValue u16 = JS_NewTypedArray(ctx, 2, u16Args, JS_TYPED_ARRAY_UINT16);
    EXPECT_FALSE(JS_IsException(u16)) << runtime.ConsumeException();
    JS_SetPropertyStr(ctx, g, "__testU16", u16);

    // Read view lengths before detaching the backing ArrayBuffer.
    EXPECT_TRUE(runtime.EvaluateScript(
        "globalThis.__f64Len = __testF64.length; globalThis.__u16Len = __testU16.length;"
        "globalThis.__f64Val = __testF64[0];",
        "<jsc-compat-before-detach>", error))
        << error;

    // 2. JS_DetachArrayBuffer detaches the backing ArrayBuffer (byteLength becomes 0).
    JS_SetPropertyStr(ctx, g, "__testAb", JS_DupValue(ctx, ab));
    JS_DetachArrayBuffer(ctx, ab);
    EXPECT_TRUE(runtime.EvaluateScript(
        "globalThis.__abLen = __testAb.byteLength; globalThis.__f64DetachedLen = __testF64.length;",
        "<jsc-compat-after-detach>", error))
        << error;

    JSValue f64Len = JS_GetPropertyStr(ctx, g, "__f64Len");
    JSValue u16Len = JS_GetPropertyStr(ctx, g, "__u16Len");
    JSValue f64Val = JS_GetPropertyStr(ctx, g, "__f64Val");
    JSValue abLen = JS_GetPropertyStr(ctx, g, "__abLen");
    JSValue f64DetachedLen = JS_GetPropertyStr(ctx, g, "__f64DetachedLen");
    int32_t f64LenVal = -1, u16LenVal = -1, abLenVal = -1, f64DetachedLenVal = -1;
    double f64First = 0.0;
    JS_ToInt32(ctx, &f64LenVal, f64Len);
    JS_ToInt32(ctx, &u16LenVal, u16Len);
    JS_ToFloat64(ctx, &f64First, f64Val);
    JS_ToInt32(ctx, &abLenVal, abLen);
    JS_ToInt32(ctx, &f64DetachedLenVal, f64DetachedLen);
    JS_FreeValue(ctx, f64Len);
    JS_FreeValue(ctx, u16Len);
    JS_FreeValue(ctx, f64Val);
    JS_FreeValue(ctx, abLen);
    JS_FreeValue(ctx, f64DetachedLen);
    JS_FreeValue(ctx, g);
    JS_FreeValue(ctx, off);
    JS_FreeValue(ctx, u16Args[0]);
    JS_FreeValue(ctx, u16Args[1]);
    JS_FreeValue(ctx, ab);

    EXPECT_EQ(f64LenVal, 2);
    EXPECT_EQ(u16LenVal, 8);
    EXPECT_DOUBLE_EQ(f64First, 42.5);
    EXPECT_EQ(abLenVal, 0);
    EXPECT_EQ(f64DetachedLenVal, 0);

    // 3. EvaluateScript handles non-NUL-terminated string_view slices cleanly.
    const std::string backing = "globalThis.__sliceOk = 123; @@@INVALID@@@";
    const std::string_view slice(backing.data(), 28u);
    ASSERT_TRUE(runtime.EvaluateScript(slice, "<slice-test>", error)) << error;
}

TEST(ThreeJsRuntimeTests, ThreeRtVirtualModulesExposePathAndHybridApisAndNativePathTracerAcceptsParityFeatures)
{
    QuickJsRuntime runtime;
    std::string error;
    ModuleLoaderConfig loaderConfig;
    const std::filesystem::path threeRoot =
        std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three";
    if (std::filesystem::exists(threeRoot / "build" / "three.webgpu.js"))
        loaderConfig.ThreeRoot = threeRoot;
    ASSERT_TRUE(runtime.Initialize(loaderConfig, error)) << error;

    const std::filesystem::path moduleDir =
        std::filesystem::temp_directory_path() / "lucia_threert_exports_test";
    std::error_code dirEc;
    std::filesystem::remove_all(moduleDir, dirEc);
    std::filesystem::create_directories(moduleDir, dirEc);
    const std::filesystem::path entryMjs = moduleDir / "check.mjs";
    {
        std::ofstream mf(entryMjs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import * as RT from '@threert/three';
import * as RTPath from '@threert/three/path';
import * as RTHybrid from '@threert/three/hybrid';
globalThis.__rtOk =
    typeof RT.PathTracedRenderer === 'function' &&
    typeof RT.PathTracingRenderer === 'function' &&
    typeof RT.ThreeRTSkyAtmosphere === 'function' &&
    typeof RT.ThreeRTVolume === 'function' &&
    typeof RT.PMREMGenerator === 'function' &&
    typeof RT.attachMaterialFunction === 'function' &&
    typeof RTPath.PathTracedRenderer === 'function' &&
    typeof RTHybrid.enableHybridRayTracing === 'function' &&
    typeof RTHybrid.isRayTracingView === 'function' &&
    typeof RTHybrid.rayTracingOptions === 'function' &&
    typeof RTHybrid.renderScales === 'object' &&
    typeof RTHybrid.HybridViews === 'function';
)JS";
    }
    const bool evalOk = runtime.EvaluateModuleFile(entryMjs, error);
    std::filesystem::remove_all(moduleDir, dirEc);
    ASSERT_TRUE(evalOk) << error;
    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue okVal = JS_GetPropertyStr(ctx, g, "__rtOk");
    EXPECT_TRUE(JS_ToBool(ctx, okVal) > 0);
    JS_FreeValue(ctx, okVal);
    JS_FreeValue(ctx, g);

    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";

    const std::filesystem::path cacheRoot =
        std::filesystem::temp_directory_path() / "lucia_threert_pt_v3_test";
    std::error_code ec;
    std::filesystem::create_directories(cacheRoot, ec);

    NativePathTracer tracer;
    if (!tracer.Initialize(device, cacheRoot) || !tracer.IsSupported())
        GTEST_SKIP() << "Hardware ray query unavailable on this headless device";

    // Upload a 2x2 RGBA8 albedo texture, quad with UVs, dielectric glass sphere, SpotLight, and RectAreaLight.
    const uint8_t texPixels[16] = {
        255u, 64u, 64u, 255u,  64u, 255u, 64u, 255u,
        64u, 64u, 255u, 255u,  255u, 255u, 255u, 255u,
    };
    tracer.UpsertTexture(7u, 2u, 2u, texPixels, false);

    PathTraceGeometryData geom;
    geom.Positions = {-1.0f, -1.0f, -2.0f,  1.0f, -1.0f, -2.0f,  1.0f, 1.0f, -2.0f, -1.0f, 1.0f, -2.0f};
    geom.Normals = {0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f};
    geom.Uvs = {0.0f, 0.0f,  1.0f, 0.0f,  1.0f, 1.0f,  0.0f, 1.0f};
    geom.Indices = {0u, 1u, 2u, 0u, 2u, 3u};
    geom.Version = 1u;
    tracer.UpsertGeometry(1u, geom);

    Rendering::TextureDesc dstDesc{};
    dstDesc.width = 32u;
    dstDesc.height = 32u;
    dstDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    dstDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                          Rendering::TextureUsage::ShaderResource |
                                          Rendering::TextureUsage::TransferSrc |
                                          Rendering::TextureUsage::TransferDst |
                                          Rendering::TextureUsage::UnorderedAccess);
    dstDesc.persistent = true;
    dstDesc.debugName = "ThreeRtParityTest";
    Rendering::TextureHandle dstTex = device->CreateTexture(dstDesc);
    ASSERT_TRUE(dstTex.IsValid());

    WebGLPathTracingSettings settings{};
    settings.Enabled = true;
    settings.MaxBounces = 4u;
    settings.SamplesPerPixel = 1u;
    settings.Accumulate = true;
    settings.RadianceClamp = 24.0f;
    settings.SkyMode = 2u;

    PathTraceFrameDesc frame{};
    frame.Width = 32u;
    frame.Height = 32u;
    frame.CameraPosition[2] = 2.0f;
    frame.ProjectionMatrix[0] = 1.0f;
    frame.ProjectionMatrix[5] = 1.0f;
    frame.ProjectionMatrix[10] = -1.0f;
    frame.ProjectionMatrix[11] = -1.0f;
    frame.ProjectionMatrix[14] = -0.2f;
    frame.ProjectionMatrix[15] = 0.0f;

    PathTraceInstance textured;
    textured.GeometryId = 1u;
    textured.AlbedoTexId = 7u;
    textured.Transmission = 0.85f;
    textured.Ior = 1.45f;
    textured.AlphaCutoff = 0.5f;
    textured.DoubleSided = true;
    frame.Instances.push_back(textured);

    PathTraceLight spot;
    spot.Type = 2u;
    spot.PositionOrDir[0] = 1.0f;
    spot.PositionOrDir[1] = 2.0f;
    spot.PositionOrDir[2] = 2.0f;
    spot.DirAndCone[0] = -0.3f;
    spot.DirAndCone[1] = -0.6f;
    spot.DirAndCone[2] = -0.7f;
    spot.DirAndCone[3] = 0.8f;
    spot.Extra[3] = 0.92f;
    spot.ColorAndIntensity[3] = 4.0f;
    frame.Lights.push_back(spot);

    PathTraceLight area;
    area.Type = 3u;
    area.PositionOrDir[1] = 3.0f;
    area.DirAndCone[1] = -1.0f;
    area.DirAndCone[3] = 2.0f;
    area.Extra[0] = 0.0f;
    area.Extra[1] = 0.0f;
    area.Extra[2] = 1.0f;
    area.Extra[3] = 1.5f;
    area.ColorAndIntensity[3] = 2.5f;
    frame.Lights.push_back(area);

    auto cl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    ASSERT_NE(cl, nullptr);
    cl->Begin();
    Rendering::ResourceState dstState = Rendering::ResourceState::Undefined;
    EXPECT_TRUE(tracer.RecordFrame(*cl, settings, frame, dstTex, dstState, 32u, 32u));
    cl->End();
    ASSERT_TRUE(device->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cl.get()}, {}, {}));
    device->WaitForSubmittedQueueWork(Rendering::IDevice::QueueType::Graphics);

    EXPECT_GE(tracer.AccumulatedSamples(), 1u);
    tracer.RemoveTexture(7u);
    tracer.RemoveGeometry(1u);
    tracer.Shutdown();
    device->DestroyTexture(dstTex);
    std::filesystem::remove_all(cacheRoot, ec);
}

TEST(ThreeJsRuntimeTests, NativePathTracerDispatchesHardwareRayQueriesOnMetalWithPbrMapsClearcoatEnvAndDof)
{
    QuickJsRuntime runtime;
    std::string error;
    ModuleLoaderConfig loaderConfig;
    const std::filesystem::path threeRoot =
        std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three";
    if (std::filesystem::exists(threeRoot / "build" / "three.webgpu.js"))
        loaderConfig.ThreeRoot = threeRoot;
    ASSERT_TRUE(runtime.Initialize(loaderConfig, error)) << error;

    const std::filesystem::path moduleDir =
        std::filesystem::temp_directory_path() / "lucia_threert_dof_api_test";
    std::error_code dirEc;
    std::filesystem::remove_all(moduleDir, dirEc);
    std::filesystem::create_directories(moduleDir, dirEc);
    const std::filesystem::path entryMjs = moduleDir / "check.mjs";
    {
        std::ofstream mf(entryMjs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import { PathTracedRenderer } from '@threert/three/path';
globalThis.__rtDofOk = typeof PathTracedRenderer.prototype.setDepthOfField === 'function';
)JS";
    }
    const bool evalOk = runtime.EvaluateModuleFile(entryMjs, error);
    std::filesystem::remove_all(moduleDir, dirEc);
    ASSERT_TRUE(evalOk) << error;
    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue okVal = JS_GetPropertyStr(ctx, g, "__rtDofOk");
    EXPECT_TRUE(JS_ToBool(ctx, okVal) > 0);
    JS_FreeValue(ctx, okVal);
    JS_FreeValue(ctx, g);

    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
    if (!metalDev || !metalDev->Initialize(metalDesc) || metalDev->GetAPI() != Rendering::GraphicsAPI::Metal)
        GTEST_SKIP() << "Metal IDevice unavailable on this platform";

    const std::filesystem::path cacheRoot =
        std::filesystem::temp_directory_path() / "lucia_threert_pt_v4_metal_test";
    std::error_code ec;
    std::filesystem::remove_all(cacheRoot, ec);
    std::filesystem::create_directories(cacheRoot, ec);

    NativePathTracer tracer;
    ASSERT_TRUE(tracer.Initialize(metalDev.get(), cacheRoot));
    ASSERT_TRUE(tracer.IsSupported()) << "Apple Silicon Metal device should expose hardware ray queries";

    const uint8_t albedoPx[16] = {
        220u, 180u, 140u, 255u, 180u, 220u, 140u, 255u,
        140u, 180u, 220u, 255u, 255u, 255u, 255u, 255u,
    };
    const uint8_t normalPx[16] = {
        128u, 128u, 255u, 255u, 140u, 128u, 250u, 255u,
        116u, 128u, 250u, 255u, 128u, 140u, 250u, 255u,
    };
    const uint8_t roughPx[16] = {
        90u, 90u, 90u, 255u, 140u, 140u, 140u, 255u,
        60u, 60u, 60u, 255u, 200u, 200u, 200u, 255u,
    };
    const uint8_t metalPx[16] = {
        0u, 0u, 0u, 255u, 255u, 255u, 255u, 255u,
        128u, 128u, 128u, 255u, 32u, 32u, 32u, 255u,
    };
    const uint8_t emissivePx[16] = {
        0u, 0u, 0u, 255u, 64u, 32u, 16u, 255u,
        0u, 0u, 0u, 255u, 16u, 32u, 64u, 255u,
    };
    const uint8_t envPx[32] = {
        32u, 64u, 140u, 255u, 64u, 96u, 180u, 255u, 96u, 128u, 210u, 255u, 140u, 170u, 240u, 255u,
        18u, 22u, 30u, 255u,  24u, 28u, 36u, 255u,  20u, 24u, 32u, 255u,   16u, 20u, 28u, 255u,
    };
    tracer.UpsertTexture(10u, 2u, 2u, albedoPx, false);
    tracer.UpsertTexture(11u, 2u, 2u, normalPx, false);
    tracer.UpsertTexture(12u, 2u, 2u, roughPx, false);
    tracer.UpsertTexture(13u, 2u, 2u, metalPx, false);
    tracer.UpsertTexture(14u, 2u, 2u, emissivePx, false);
    tracer.UpsertTexture(15u, 4u, 2u, envPx, false);

    PathTraceGeometryData geom;
    geom.Positions = {-1.0f, -1.0f, -2.0f,  1.0f, -1.0f, -2.0f,  1.0f, 1.0f, -2.0f, -1.0f, 1.0f, -2.0f};
    geom.Normals = {0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f,  0.0f, 0.0f, 1.0f};
    geom.Uvs = {0.0f, 0.0f,  1.0f, 0.0f,  1.0f, 1.0f,  0.0f, 1.0f};
    geom.Indices = {0u, 1u, 2u, 0u, 2u, 3u};
    geom.Version = 1u;
    tracer.UpsertGeometry(1u, geom);

    Rendering::TextureDesc dstDesc{};
    dstDesc.width = 32u;
    dstDesc.height = 32u;
    dstDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    dstDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                          Rendering::TextureUsage::ShaderResource |
                                          Rendering::TextureUsage::TransferSrc |
                                          Rendering::TextureUsage::TransferDst |
                                          Rendering::TextureUsage::UnorderedAccess);
    dstDesc.persistent = true;
    dstDesc.debugName = "ThreeRtMetalV4Test";
    Rendering::TextureHandle dstTex = metalDev->CreateTexture(dstDesc);
    ASSERT_TRUE(dstTex.IsValid());

    WebGLPathTracingSettings settings{};
    settings.Enabled = true;
    settings.MaxBounces = 4u;
    settings.SamplesPerPixel = 1u;
    settings.Accumulate = true;
    settings.Denoise = true;
    settings.RadianceClamp = 24.0f;
    settings.Aperture = 0.05f;
    settings.FocusDistance = 4.0f;

    PathTraceFrameDesc frame{};
    frame.Width = 32u;
    frame.Height = 32u;
    frame.EnvMapTexId = 15u;
    frame.EnvMapIntensity = 1.25f;
    frame.CameraPosition[2] = 2.0f;
    frame.ProjectionMatrix[0] = 1.0f;
    frame.ProjectionMatrix[5] = 1.0f;
    frame.ProjectionMatrix[10] = -1.0f;
    frame.ProjectionMatrix[11] = -1.0f;
    frame.ProjectionMatrix[14] = -0.2f;
    frame.ProjectionMatrix[15] = 0.0f;

    PathTraceInstance coated;
    coated.GeometryId = 1u;
    coated.AlbedoTexId = 10u;
    coated.NormalTexId = 11u;
    coated.RoughnessTexId = 12u;
    coated.MetalnessTexId = 13u;
    coated.EmissiveTexId = 14u;
    coated.NormalScale = 1.0f;
    coated.Clearcoat = 1.0f;
    coated.ClearcoatRoughness = 0.08f;
    coated.DoubleSided = true;
    frame.Instances.push_back(coated);

    PathTraceInstance glass;
    glass.GeometryId = 1u;
    glass.ModelMatrix[14] = 0.5f;
    glass.Transmission = 0.9f;
    glass.Ior = 1.5f;
    glass.AttenuationColor[0] = 0.4f;
    glass.AttenuationColor[1] = 0.9f;
    glass.AttenuationColor[2] = 0.7f;
    glass.AttenuationDistance = 1.5f;
    glass.DoubleSided = true;
    frame.Instances.push_back(glass);

    PathTraceLight sun;
    sun.Type = 0u;
    sun.PositionOrDir[0] = 0.3f;
    sun.PositionOrDir[1] = 0.8f;
    sun.PositionOrDir[2] = 0.5f;
    sun.ColorAndIntensity[0] = 1.0f;
    sun.ColorAndIntensity[1] = 0.95f;
    sun.ColorAndIntensity[2] = 0.9f;
    sun.ColorAndIntensity[3] = 3.0f;
    frame.Lights.push_back(sun);

    Rendering::ResourceState dstState = Rendering::ResourceState::Undefined;
    for (int f = 0; f < 2; ++f)
    {
        auto cl = metalDev->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        ASSERT_NE(cl, nullptr);
        cl->Begin();
        ASSERT_TRUE(tracer.RecordFrame(*cl, settings, frame, dstTex, dstState, 32u, 32u));
        cl->End();
        ASSERT_TRUE(metalDev->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cl.get()}, {}, {}));
        metalDev->WaitForSubmittedQueueWork(Rendering::IDevice::QueueType::Graphics);
    }

    EXPECT_GE(tracer.AccumulatedSamples(), 2u);
    for (uint32_t tid = 10u; tid <= 15u; ++tid)
        tracer.RemoveTexture(tid);
    tracer.RemoveGeometry(1u);
    tracer.Shutdown();
    metalDev->DestroyTexture(dstTex);
    std::filesystem::remove_all(cacheRoot, ec);
}

TEST(ThreeJsRuntimeTests, HybridModuleReportsDiagnosticsStatusAndCoverageMode)
{
    QuickJsRuntime runtime;
    std::string error;
    ModuleLoaderConfig loaderConfig;
    const std::filesystem::path threeRoot =
        std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three";
    if (std::filesystem::exists(threeRoot / "build" / "three.webgpu.js"))
        loaderConfig.ThreeRoot = threeRoot;
    ASSERT_TRUE(runtime.Initialize(loaderConfig, error)) << error;

    const std::filesystem::path moduleDir =
        std::filesystem::temp_directory_path() / "lucia_threert_hybrid_diag_test";
    std::error_code dirEc;
    std::filesystem::remove_all(moduleDir, dirEc);
    std::filesystem::create_directories(moduleDir, dirEc);
    const std::filesystem::path entryMjs = moduleDir / "check.mjs";
    {
        std::ofstream mf(entryMjs, std::ios::binary | std::ios::trunc);
        mf << R"JS(
import { enableHybridRayTracing, isRayTracingView, rayTracingOptions } from '@threert/three/hybrid';
const opts = rayTracingOptions({ diagnostics: 'coverage', budget: 'max' });
let lastCfg = null;
const mockRenderer = {
    setPathTracing(cfg) { lastCfg = cfg; },
    getPathTracingStats() {
        return {
            supported: true,
            hardwareRayQuery: true,
            samples: 4,
            compactedBlasCount: 2,
            inPlaceRefitCount: 5,
            incrementalVertexUploadCount: 3,
        };
    },
};
const ctrl = enableHybridRayTracing(mockRenderer, opts);
const st1 = ctrl.getStatus();
const st2 = ctrl.setDiagnostics('normals');
const st3 = ctrl.setEnabled(false);
globalThis.__hybridDiagOk =
    opts.diagnostics === 'coverage' &&
    opts.budget === 'max' &&
    isRayTracingView({ texture: { userData: { luciaRayTracingView: true } } }) &&
    st1.active === true &&
    st1.hardwareRayQuery === true &&
    st1.reflectionInput === 'hardware-ray-query' &&
    st1.compactedBlasCount === 2 &&
    st1.inPlaceRefitCount === 5 &&
    st1.diagnostics === 'coverage' &&
    st2.diagnostics === 'normals' &&
    st2.reflectionGuideReason === 'diagnostic-override' &&
    lastCfg && lastCfg.diagnosticMode === 2 && lastCfg.enabled === false &&
    st3.active === false &&
    st3.rasterReason === 'disabled' &&
    st3.reflectionInput === 'raster';
)JS";
    }
    const bool evalOk = runtime.EvaluateModuleFile(entryMjs, error);
    std::filesystem::remove_all(moduleDir, dirEc);
    ASSERT_TRUE(evalOk) << error;

    JSContext* ctx = runtime.Context();
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue okVal = JS_GetPropertyStr(ctx, g, "__hybridDiagOk");
    EXPECT_TRUE(JS_ToBool(ctx, okVal) > 0);
    JS_FreeValue(ctx, okVal);
    JS_FreeValue(ctx, g);
}

#ifdef GE_THREEJS_HAS_WGPU
TEST(ThreeJsRuntimeTests, NativeWebGpuBridgeStreamingDirectToBufferCancelAndTelemetry)
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "lucia_wgpu_stream_cache_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot / "assets", ec);
    const std::filesystem::path cacheDir = tempRoot / "pipeline_cache";
    const std::filesystem::path dataFile = tempRoot / "assets" / "mesh.bin";
    {
        std::ofstream f(dataFile, std::ios::binary | std::ios::trunc);
        const uint32_t payload[4] = {0x11223344u, 0x55667788u, 0x99AABBCBu, 0xDDEEFF00u};
        f.write(reinterpret_cast<const char*>(payload), sizeof(payload));
    }

    auto runPass = [&](bool checkStreaming) -> WebGpuPipelineTelemetry {
        QuickJsRuntime runtime;
        std::string error;
        EXPECT_TRUE(runtime.Initialize({}, error)) << error;
        NativeWebGpuBridge bridge;
        bridge.SetStreamingRootDirectory(tempRoot);
        bridge.SetPipelineCacheDirectory(cacheDir);
        EXPECT_TRUE(bridge.Install(runtime, error)) << error;

        std::string script = R"JS(
(async () => {
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) { globalThis.__done = { skipped: true }; return; }
    const device = await adapter.requestDevice();
    const shader = device.createShaderModule({
        code: '@compute @workgroup_size(1) fn main() {}'
    });
    const pipe = device.createComputePipeline({
        layout: 'auto',
        compute: { module: shader, entryPoint: 'main' }
    });
    const tel = device.getPipelineTelemetry();
    if (!CHECK_STREAM) {
        globalThis.__done = { skipped: false, ok: Boolean(pipe), tel };
        return;
    }
    const escaped = device.streaming.open('../outside.bin');
    const handle = device.streaming.open('assets/mesh.bin');
    const gpuBuf = device.createBuffer({
        size: 16,
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.COPY_SRC | GPUBufferUsage.STORAGE,
    });
    const op = handle.readToBuffer(gpuBuf, 0, 0, 16);
    const taken = device.streaming.take(op);

    const opCancel = handle.readToBuffer(gpuBuf, 0, 0, 16);
    const cancelledFlag = device.streaming.cancel(opCancel);
    const takenCancel = device.streaming.take(opCancel);
    handle.close();
    const times = device.streaming.times();

    globalThis.__done = {
        skipped: false,
        ok: Boolean(pipe) && escaped === null && taken.ok === true && taken.bytesRead === 16 &&
            cancelledFlag === true && takenCancel.cancelled === true &&
            times.totalBytes === 16 && times.cancelledOps === 1,
        tel,
        taken,
        times,
    };
})();
)JS";
        const size_t pos = script.find("CHECK_STREAM");
        if (pos != std::string::npos)
            script.replace(pos, 12, checkStreaming ? "true" : "false");

        EXPECT_TRUE(runtime.EvaluateScript(script, "<stream-test>", error)) << error;
        for (int i = 0; i < 64; ++i)
            runtime.DrainMicrotasks(error);
        const auto tel = bridge.GetPipelineTelemetry();
        JSContext* ctx = runtime.Context();
        JSValue g = JS_GetGlobalObject(ctx);
        JSValue done = JS_GetPropertyStr(ctx, g, "__done");
        EXPECT_TRUE(JS_IsObject(done));
        if (JS_IsObject(done))
        {
            JSValue skipV = JS_GetPropertyStr(ctx, done, "skipped");
            const bool skipped = JS_ToBool(ctx, skipV) > 0;
            JS_FreeValue(ctx, skipV);
            if (!skipped)
            {
                JSValue okV = JS_GetPropertyStr(ctx, done, "ok");
                EXPECT_TRUE(JS_ToBool(ctx, okV) > 0);
                JS_FreeValue(ctx, okV);
            }
        }
        JS_FreeValue(ctx, done);
        JS_FreeValue(ctx, g);
        bridge.Shutdown();
        return tel;
    };

    const auto tel1 = runPass(true);
    const auto tel2 = runPass(false);
    std::filesystem::remove_all(tempRoot, ec);
    if (tel1.ComputePipelines == 0u)
        GTEST_SKIP() << "wgpu-native adapter unavailable";
    EXPECT_GE(tel1.ComputePipelines, 1u);
    EXPECT_GE(tel2.CacheHits, 1u);
}
#endif

TEST(ThreeJsRuntimeTests, NativePathTracerRefitsInPlaceUploadsIncrementallyAndRendersCoverageDiagnostic)
{
    Rendering::DeviceDesc metalDesc{};
    metalDesc.preferredAPI = Rendering::GraphicsAPI::Metal;
    metalDesc.enableSwapchain = false;
    auto metalDev = Rendering::DeviceFactory::CreateDevice(metalDesc);
    if (!metalDev || !metalDev->Initialize(metalDesc) || metalDev->GetAPI() != Rendering::GraphicsAPI::Metal)
        GTEST_SKIP() << "Metal IDevice unavailable on this platform";

    const std::filesystem::path cacheRoot =
        std::filesystem::temp_directory_path() / "lucia_threert_pt_refit_diag_test";
    std::error_code ec;
    std::filesystem::remove_all(cacheRoot, ec);
    std::filesystem::create_directories(cacheRoot, ec);

    NativePathTracer tracer;
    ASSERT_TRUE(tracer.Initialize(metalDev.get(), cacheRoot));
    ASSERT_TRUE(tracer.IsSupported());

    Rendering::TextureDesc td{};
    td.width = 16u;
    td.height = 16u;
    td.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst | Rendering::TextureUsage::TransferSrc);
    const Rendering::TextureHandle dstTex = metalDev->CreateTexture(td);
    ASSERT_TRUE(dstTex.IsValid());
    Rendering::ResourceState dstState = Rendering::ResourceState::Undefined;

    PathTraceGeometryData geom{};
    geom.Positions = {-1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    geom.Indices = {0u, 1u, 2u};
    geom.Version = 1u;
    tracer.UpsertGeometry(1u, geom);

    PathTraceFrameDesc frame{};
    frame.Width = 16u;
    frame.Height = 16u;
    frame.CameraPosition[2] = 3.0f;
    // Identity view translated by -3 Z, simple perspective.
    frame.ViewMatrix[14] = -3.0f;
    frame.ProjectionMatrix[0] = 1.5f;
    frame.ProjectionMatrix[5] = 1.5f;
    frame.ProjectionMatrix[10] = -1.002f;
    frame.ProjectionMatrix[11] = -1.0f;
    frame.ProjectionMatrix[14] = -0.2f;
    frame.ProjectionMatrix[15] = 0.0f;
    PathTraceInstance inst{};
    inst.GeometryId = 1u;
    frame.Instances.push_back(inst);

    WebGLPathTracingSettings settings{};
    settings.Enabled = true;
    settings.DiagnosticMode = 1u; // Coverage
    settings.Denoise = false;

    auto renderOnce = [&]() {
        auto cl = metalDev->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        ASSERT_NE(cl, nullptr);
        cl->Begin();
        ASSERT_TRUE(tracer.RecordFrame(*cl, settings, frame, dstTex, dstState, 16u, 16u));
        cl->End();
        ASSERT_TRUE(metalDev->QueueSubmit(Rendering::IDevice::QueueType::Graphics, {cl.get()}, {}, {}));
        metalDev->WaitForSubmittedQueueWork(Rendering::IDevice::QueueType::Graphics);
    };

    renderOnce();
    // Update 1 promotes static BLAS to dynamic (AllowUpdate = true) with incremental vertex upload.
    geom.Positions[7] = 1.2f;
    geom.Version = 2u;
    tracer.UpsertGeometry(1u, geom);
    renderOnce();
    // Update 2 refits in place without destroying/recreating BLAS.
    geom.Positions[7] = 1.4f;
    geom.Version = 3u;
    tracer.UpsertGeometry(1u, geom);
    renderOnce();

    const NativePathTracerStats stats = tracer.GetStats();
    EXPECT_GE(stats.InPlaceRefitCount, 1u);
    EXPECT_GE(stats.IncrementalVertexUploadCount, 1u);
    EXPECT_EQ(stats.DiagnosticMode, 1u);

    tracer.RemoveGeometry(1u);
    tracer.Shutdown();
    metalDev->DestroyTexture(dstTex);
    std::filesystem::remove_all(cacheRoot, ec);
}

#ifdef GE_THREEJS_HAS_EDITOR_SDK
namespace
{
void WriteStubFile(const std::filesystem::path& path)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path);
    out << "export {};\n";
}
} // namespace

TEST(ThreeJsDemoModalTests, InstalledDemoWorksOfflineAndCustomScriptsPreferProjectPackages)
{
    const auto temp = std::filesystem::temp_directory_path() / "threejs installed demo test";
    std::error_code ec;
    std::filesystem::remove_all(temp, ec);
    const auto install = temp / "Editor.app/Contents/Resources";
    const auto demo = install / "Tools/ThreeJsDemo";
    const auto project = temp / "project";
    std::filesystem::create_directories(project);
    WriteStubFile(demo / "main.js");
    WriteStubFile(demo / "three/build/three.module.js");
    WriteStubFile(demo / "web/index.js");

    const auto bundled = InspectThreeJsDemoRequirements(install, project);
    EXPECT_TRUE(bundled.IsReady());
    EXPECT_EQ(bundled.DemoScriptPath, demo / "main.js");
    EXPECT_EQ(bundled.ThreeRoot, demo / "three");
    EXPECT_EQ(bundled.WebLibraryRoot, demo / "web");
    EXPECT_TRUE(BuildThreeJsInstallPlan(bundled).empty());
    EXPECT_TRUE(std::filesystem::is_empty(project));

    WriteStubFile(project / "custom.js");
    WriteStubFile(project / "node_modules/three/build/three.module.js");
    WriteStubFile(project / "node_modules/@lucia/web/dist/src/index.js");
    const auto custom = InspectThreeJsDemoRequirements(install, project, project / "custom.js");
    EXPECT_TRUE(custom.IsReady());
    EXPECT_EQ(custom.ThreeRoot, project / "node_modules/three");
    EXPECT_EQ(custom.WebLibraryRoot, project / "node_modules/@lucia/web/dist/src");
    EXPECT_EQ(InspectThreeJsDemoRequirements(install, project).ThreeRoot, bundled.ThreeRoot);
    EXPECT_EQ(InspectThreeJsDemoRequirements(install, project).WebLibraryRoot, bundled.WebLibraryRoot);
    std::filesystem::remove_all(temp, ec);
}

TEST(ThreeJsDemoModalTests, MissingRequirementsProduceInstallPlan)
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "threejs_demo_modal_missing_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const std::filesystem::path sourceRoot = tempRoot / "source";
    const std::filesystem::path projectRoot = tempRoot / "project";
    std::filesystem::create_directories(projectRoot);
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "package.json");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "tsconfig.build.json");

    const auto preflight = GameEngine::ThreeJsRuntime::InspectThreeJsDemoRequirements(sourceRoot, projectRoot);
    EXPECT_FALSE(preflight.HasDemoScript);
    EXPECT_FALSE(preflight.HasThree);
    EXPECT_FALSE(preflight.HasWebLibrary);
    EXPECT_FALSE(preflight.IsReady());
    EXPECT_TRUE(preflight.UsesRepoWebLibrary);
    EXPECT_TRUE(preflight.CanBuildWebLibrary);

    const auto plan = GameEngine::ThreeJsRuntime::BuildThreeJsInstallPlan(preflight);
    ASSERT_EQ(plan.size(), 2u);
    EXPECT_NE(plan[0].Command.find("npm install"), std::string::npos);
    EXPECT_NE(plan[1].Command.find("tsc -p tsconfig.build.json"), std::string::npos);
    std::filesystem::remove_all(tempRoot, ec);
}

TEST(ThreeJsDemoModalTests, CompleteRequirementsAreReadyWithNoInstallPlan)
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "threejs_demo_modal_ready_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const std::filesystem::path sourceRoot = tempRoot / "source";
    const std::filesystem::path projectRoot = tempRoot / "project";
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "examples" / "three" / "main.js");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three" / "build" / "three.module.js");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "dist" / "src" / "index.js");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "package.json");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "tsconfig.build.json");

    const auto preflight = GameEngine::ThreeJsRuntime::InspectThreeJsDemoRequirements(sourceRoot, projectRoot);
    EXPECT_TRUE(preflight.HasDemoScript);
    EXPECT_TRUE(preflight.HasThree);
    EXPECT_TRUE(preflight.HasWebLibrary);
    EXPECT_TRUE(preflight.IsReady());
    EXPECT_TRUE(GameEngine::ThreeJsRuntime::BuildThreeJsInstallPlan(preflight).empty());
    std::filesystem::remove_all(tempRoot, ec);
}

TEST(ThreeJsDemoModalTests, CustomScriptWithProjectDependenciesWorksWithoutSourceRoot)
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "threejs_demo_modal_custom_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const std::filesystem::path projectRoot = tempRoot / "project";
    const std::filesystem::path customScript = projectRoot / "demo.mjs";
    WriteStubFile(customScript);
    WriteStubFile(projectRoot / "node_modules" / "three" / "build" / "three.module.js");
    WriteStubFile(projectRoot / "node_modules" / "@lucia" / "web" / "dist" / "src" / "index.js");

    const auto preflight =
        GameEngine::ThreeJsRuntime::InspectThreeJsDemoRequirements({}, projectRoot, customScript);
    EXPECT_TRUE(preflight.IsReady());
    EXPECT_EQ(preflight.DemoScriptPath, customScript.lexically_normal());
    EXPECT_TRUE(GameEngine::ThreeJsRuntime::BuildThreeJsInstallPlan(preflight).empty());
    std::filesystem::remove_all(tempRoot, ec);
}

TEST(ThreeJsDemoModalTests, LegacyOpenEngineWebFallbackStillResolves)
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "threejs_demo_modal_legacy_web_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const std::filesystem::path projectRoot = tempRoot / "project";
    const std::filesystem::path customScript = projectRoot / "demo.mjs";
    WriteStubFile(customScript);
    WriteStubFile(projectRoot / "node_modules" / "three" / "build" / "three.module.js");
    WriteStubFile(projectRoot / "node_modules" / "@openengine" / "web" / "dist" / "src" / "index.js");

    const auto preflight =
        GameEngine::ThreeJsRuntime::InspectThreeJsDemoRequirements({}, projectRoot, customScript);
    EXPECT_TRUE(preflight.IsReady());
    std::filesystem::remove_all(tempRoot, ec);
}

TEST(ThreeJsDemoModalTests, MissingRuntimeOnlySchedulesBuildStep)
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "threejs_demo_modal_build_only_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const std::filesystem::path sourceRoot = tempRoot / "source";
    const std::filesystem::path projectRoot = tempRoot / "project";
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "examples" / "three" / "main.js");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three" / "build" / "three.module.js");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "package.json");
    WriteStubFile(sourceRoot / "Apps" / "WebLibrary" / "ts" / "tsconfig.build.json");

    const auto preflight = GameEngine::ThreeJsRuntime::InspectThreeJsDemoRequirements(sourceRoot, projectRoot);
    EXPECT_TRUE(preflight.HasDemoScript);
    EXPECT_TRUE(preflight.HasThree);
    EXPECT_FALSE(preflight.HasWebLibrary);
    EXPECT_FALSE(preflight.IsReady());
    const auto plan = GameEngine::ThreeJsRuntime::BuildThreeJsInstallPlan(preflight);
    ASSERT_EQ(plan.size(), 1u);
    EXPECT_EQ(plan[0].Label, "Building @lucia/web runtime");
    EXPECT_NE(plan[0].Command.find("tsc -p tsconfig.build.json"), std::string::npos);
    std::filesystem::remove_all(tempRoot, ec);
}

TEST(ThreeJsDemoModalTests, ChooseScriptButtonAppearsLeftOfStatusBadge)
{
    const std::filesystem::path uxmlPath =
        std::filesystem::path(GE_THREEJS_SOURCE_ROOT) /
        "Apps" / "Editor" / "Assets" / "UI" / "controls" / "ThreeJsDemoModal" / "ThreeJsDemoModal.uxml";
    std::ifstream file(uxmlPath);
    ASSERT_TRUE(file.good()) << uxmlPath;
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::size_t choosePos = content.find("id=\"threejs-demo-choose-script\"");
    const std::size_t badgePos = content.find("id=\"threejs-check-script-status\"");
    ASSERT_NE(choosePos, std::string::npos);
    ASSERT_NE(badgePos, std::string::npos);
    EXPECT_LT(choosePos, badgePos);
}
#endif
