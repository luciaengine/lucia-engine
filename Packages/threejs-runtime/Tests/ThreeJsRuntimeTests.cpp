#include "Core/BrowserShims.h"
#include "Core/NativeAbiBridge.h"
#include "Core/QuickJsRuntime.h"
#include "Core/ThreeJsSession.h"

#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/PageResources/PageReflection.h"
#include "Engine/PageResources/PageResourceContext.h"
#include "Engine/Rendering/RenderServices.h"
#include "SharedHeadlessDevice.h"

#include <nlohmann/json.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <unordered_map>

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
        constexpr const char* kHelper = "export function addNumbers(a, b) { return a + b; }\n";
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
        GTEST_SKIP() << "@openengine/web dist output not built at " << webLibraryRoot.string();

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

TEST(ThreeJsRuntimeTests, OpenWaterOceanDemoRunsAndAnimatesNatively)
{
    RunThreeJsExampleAndVerify("Apps/WebLibrary/examples/open-water/main.js",
                               DemoExpectation{.MinEntities = 6,
                                               .MinMeshes = 5,
                                               .MinMaterials = 5,
                                               .MinTextures = 1,
                                               .MinChangedMeshes = 1});
}

} // namespace
