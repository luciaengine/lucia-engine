#include "Core/ThreeJsSession.h"
#include "ECS/World.h"
#include "SharedHeadlessDevice.h"
#include "../../../Tests/TestTempDir.h"

#include <gtest/gtest.h>
#include <fstream>

namespace
{
using namespace GameEngine;
using namespace GameEngine::ThreeJsRuntime;

void CheckAutomaticBatching(bool webGpu)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "Headless GPU device unavailable";
    const auto three = std::filesystem::path(GE_THREEJS_SOURCE_ROOT) / "Apps/WebLibrary/ts/node_modules/three";
    if (!std::filesystem::exists(three / "build" / (webGpu ? "three.webgpu.js" : "three.module.js")))
        GTEST_SKIP() << "Three.js package unavailable";

    TestUtils::ScopedTempDir project(TestUtils::MakeUniqueTempDirectory("three-batching"));
    ThreeJsSessionConfig config;
    config.EntryScript = project.Path() / "main.mjs";
    config.ProjectRoot = project.Path();
    config.ThreeRoot = three;
    config.DeviceOverride = device;
    config.EnableSceneMirror = webGpu;
    config.Viewport = {128, 128, 1.0, false};
    {
        std::ofstream entry(config.EntryScript);
        entry << (webGpu ? "import * as T from 'three/webgpu';\n" : "import * as T from 'three';\n");
        entry << R"JS(
import { Batching, enableBatching } from '@threert/three/batching';
const renderer = T.WebGPURenderer ? new T.WebGPURenderer({ antialias: true }) : new T.WebGLRenderer();
renderer.setSize(128, 128, false);
const scene = new T.Scene();
const camera = new T.OrthographicCamera(-4, 4, 4, -4, 0.1, 10);
camera.position.z = 3;
const geometry = new T.PlaneGeometry(1, 1);
const red = T.WebGPURenderer ? new T.MeshStandardMaterial({color: 0xff0000}) : new T.MeshBasicMaterial({color: 0xff0000});
const blue = new T.MeshBasicMaterial({color: 0x0000ff});
if (T.WebGPURenderer) {
    renderer.shadowMap.enabled = true;
    const sun = new T.DirectionalLight();
    sun.castShadow = true;
    sun.shadow.mapSize.set(64, 64);
    sun.position.set(1, 2, 4);
    scene.add(sun, new T.AmbientLight(0xffffff, Math.PI));
}
const add = (material, x, y) => {
    const mesh = new T.Mesh(geometry, material);
    if (material === red) mesh.receiveShadow = mesh.castShadow = true;
    mesh.position.set(x, y, 0);
    scene.add(mesh);
    return mesh;
};
for (let i = 0; i < 4; ++i) {
    add(red, 2 * i - 3, 2);
    add(blue, 2 * i - 3, 0);
}
add(red, 1, -2).userData.threeRTBatch = false;
add(blue, -1, -2).visible = false;
add(new T.MeshBasicMaterial({color: 0x00ff00, transparent: true, opacity: 0.5}), -3, -2);
const instances = new T.InstancedMesh(geometry, blue, 1);
instances.setMatrixAt(0, new T.Matrix4().makeTranslation(3, -2, 0));
scene.add(instances);

const original = scene.children.slice();
const handle = renderer.batching;
if (!handle?.enabled || handle.options.min !== 4) throw Error('Expected batching at startup');
const pipeline = handle.before;
globalThis.checkFallbacks = () => {
    const batch = new Batching(renderer, { stillShadows: false });
    if (!T.WebGPURenderer) {
        if (!batch.enabled || batch !== renderer.batching) throw Error('Missing native batching control');
        batch.dispose();
        return;
    }

    const test = new T.Scene();
    const material = new T.MeshStandardMaterial();
    for (let i = 0; i < 5; ++i) test.add(new T.Mesh(geometry, material));
    const bone = new T.Bone();
    const lone = new T.Mesh(new T.BoxGeometry(), red);
    test.add(bone, lone, new T.Mesh(geometry, [red, blue]), new T.Mesh(geometry, new T.MeshNormalMaterial()));
    batch.collect(test);
    batch.collect(test);
    if (batch.stats.batched !== 5 || batch.singles.length !== 3) throw Error('Material fallback failed');
    material.transparent = true;
    batch.collect(test);
    if (batch.stats.batched !== 0) throw Error('Shared transparent material stayed in a batch');
    material.transparent = false;
    lone.visible = false;
    for (let i = 0; i < 600; ++i) batch.collect(test);
    lone.visible = true;
    batch.collect(test);
    if (batch.stats.batched !== 5 || !batch.singles.includes(lone)) throw Error('Expired mesh did not return');
    batch.dispose();

    const next = enableBatching(renderer);
    next.collect(test);
    if (bone._listeners?.childadded?.length > 1) throw Error('Skeleton retained a disposed pipeline');
    const attachment = new T.Mesh(geometry, blue);
    bone.add(attachment);
    next.collect(test);
    if (!next.singles.includes(attachment)) throw Error('Bone attachment disappeared');
    next.dispose();
};
globalThis.draw = mode => {
    if (mode === 'disable') renderer.batching.enabled = false;
    if (mode === 'enable' && (enableBatching(renderer) !== handle || new Batching(renderer) !== handle))
        throw Error('Manual enablement stacked another pipeline');
    if (mode === 'move') {
        handle.enabled = true;
        original.find(node => node.isMesh).position.set(-1, -2, 0);
    }
    if (mode === 'dispose') handle.dispose();
    const stats = handle?.stats;
    renderer.render(scene, camera);
    const active = mode !== 'disable' && mode !== 'dispose';
    if (!T.WebGPURenderer && renderer._perfDraws !== (active ? 5 : 11))
        throw Error('Unexpected native draw count ' + renderer._perfDraws);
    if (T.WebGPURenderer && (renderer.drawingPipeline === handle && handle.enabled) !== active)
        throw Error('Unexpected drawing pipeline state');
    if (active && (stats.batched !== 8 || stats.draws > (T.WebGPURenderer ? 7 : 5)))
        throw Error('Unexpected batch counts ' + JSON.stringify(stats));
    if (mode === 'dispose' && renderer.drawingPipeline !== pipeline)
        throw Error('Original drawing pipeline was lost');
    if (scene.children.length !== original.length || original.some((node, i) => scene.children[i] !== node))
        throw Error('Batching modified the scene');
};
globalThis.ready = !renderer.init;
if (renderer.init) renderer.init().then(() => { globalThis.ready = true; }, e => { globalThis.startError = String(e); });
)JS";
        ASSERT_TRUE(entry.good());
    }

    ECS::World world;
    ThreeJsSession session;
    std::string error;
    ASSERT_TRUE(session.Start(config, world, nullptr, nullptr, error)) << error;
    auto& runtime = session.JsRuntime();
    for (int attempt = 0; attempt < 40; ++attempt)
    {
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        auto* context = runtime.Context();
        JSValue global = JS_GetGlobalObject(context);
        JSValue ready = JS_GetPropertyStr(context, global, "ready");
        const bool initialized = JS_ToBool(context, ready) > 0;
        JS_FreeValue(context, ready);
        JS_FreeValue(context, global);
        if (initialized)
            break;
    }
    ASSERT_TRUE(runtime.EvaluateScript("if (!ready) throw Error(globalThis.startError || 'initializing');", "<init>", error)) << error;
    std::vector<uint8_t> initial;
    std::vector<uint8_t> moved;
    for (const char* mode : {"baseline", "disable", "enable", "move", "dispose"})
    {
        SCOPED_TRACE(mode);
        const auto syncs = session.SceneMirror().GetLastSyncStats().SyncCount;
        const auto script = std::string("draw('") + mode + "');";
        ASSERT_TRUE(runtime.EvaluateScript(script, "<batching>", error)) << error;
        ASSERT_TRUE(session.Tick(0.016f, error)) << error;
        ASSERT_TRUE(session.GetStatus().LastError.empty()) << session.GetStatus().LastError;
        ASSERT_EQ(session.WebGpuBridge().IsActive(), webGpu);
        if (webGpu)
            EXPECT_EQ(session.SceneMirror().GetLastSyncStats().SyncCount, syncs + 1) << "Only mirror the main camera";
        std::vector<uint8_t> pixels;
        uint32_t width = 0, height = 0;
        ASSERT_TRUE(session.WebGLRenderer().ReadbackOutputRgba8(pixels, width, height, error)) << error;
        ASSERT_EQ(width, 128u);
        ASSERT_EQ(height, 128u);
        ASSERT_EQ(pixels.size(), 128u * 128u * 4u);
        EXPECT_GT(pixels[(64 * 128 + 16) * 4 + 2], 180);
        if (std::string_view(mode) == "baseline")
        {
            initial = pixels;
            EXPECT_GT(initial[(32 * 128 + 16) * 4], 180);
            EXPECT_GT(initial[(96 * 128 + 112) * 4 + 2], 180);
        }
        else if (std::string_view(mode) == "move")
        {
            moved = pixels;
            EXPECT_LT(moved[(32 * 128 + 16) * 4], 32);
            EXPECT_GT(moved[(96 * 128 + 48) * 4], 180);
        }
        else
            EXPECT_EQ(pixels, moved.empty() ? initial : moved);
    }
    ASSERT_TRUE(runtime.EvaluateScript("checkFallbacks();", "<fallbacks>", error)) << error;
}

TEST(ThreeJsRuntimeTests, NativeMeshBatchingKeepsVisiblePixelsAndRestoresDraws)
{
    CheckAutomaticBatching(false);
}

#ifdef GE_THREEJS_HAS_WGPU
TEST(ThreeJsRuntimeTests, WebGpuBatchingKeepsVisiblePixelsAndRestoresDraws)
{
    CheckAutomaticBatching(true);
}
#endif
} // namespace
