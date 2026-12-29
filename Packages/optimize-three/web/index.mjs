// Lucia Engine Three.js runtime adapter for the vendored optimize-three kit.
// Re-exports all three-free upstream modules directly so this adapter works
// cleanly in both browser bundles and Node.js tests, and exposes
// attachLuciaOptimizeThree(...) to wire adaptive quality governance, even vsync
// frame pacing, idle tab sleep, shader variant pre-warming, static shadow map
// caching, context loss recovery, and an optional performance HUD.
export * from '../upstream/gpu-profile.js';
export * from '../upstream/frame-loop.js';
export * from '../upstream/quality.js';
export * from '../upstream/gpu-timer.js';
export * from '../upstream/shadow-cache.js';
export * from '../upstream/perf-hud.js';
export * from '../upstream/gpu-hint.js';
export * from '../upstream/lifecycle.js';

import { detectGpu } from '../upstream/gpu-profile.js';
import { createFrameLoop, wakeOnInput } from '../upstream/frame-loop.js';
import { createGovernor, defaultLadder, startIndexForTier } from '../upstream/quality.js';
import { createGpuTimer } from '../upstream/gpu-timer.js';
import { createShadowCache } from '../upstream/shadow-cache.js';
import { createPerfHud } from '../upstream/perf-hud.js';
import { createGpuHint } from '../upstream/gpu-hint.js';
import { handleContextLoss, bindPageLifecycle } from '../upstream/lifecycle.js';

function collectShadowLights(scene, explicitLights) {
  if (Array.isArray(explicitLights)) return explicitLights;
  const found = [];
  scene?.traverse?.((obj) => {
    if (obj?.isLight && obj.castShadow) found.push(obj);
  });
  return found;
}

function resizeShadowMap(light, size, renderer) {
  const shadow = light?.shadow;
  if (!shadow || !shadow.mapSize || !Number.isFinite(size)) return false;
  if (shadow.mapSize.x === size && shadow.mapSize.y === size) return false;
  shadow.map?.dispose?.();
  shadow.map = null;
  shadow.mapSize.set(size, size);
  if (renderer?.shadowMap) renderer.shadowMap.needsUpdate = true;
  return true;
}

/**
 * Build a Lucia-calibrated quality ladder (best first) and resolve the
 * starting index for a detected GPU tier.
 */
export function createLuciaQualityLadder({
  tier = 'mid',
  deviceDpr = globalThis.devicePixelRatio || 1,
  maxDpr = 2,
  minDpr = 0.75,
  shadow = [2048, 1024, 512],
  allow30 = true,
  levels,
  start,
} = {}) {
  const resolvedLevels = Array.isArray(levels) && levels.length > 0
    ? levels
    : defaultLadder({ deviceDpr, maxDpr, minDpr, shadow, allow30 });
  const resolvedStart = Number.isInteger(start)
    ? start
    : startIndexForTier(resolvedLevels, tier);
  return { levels: resolvedLevels, start: resolvedStart };
}

/**
 * Apply a quality rung to a Three.js renderer (and optional shadow lights,
 * composer, and size-matched render targets) without scaling CSS/UI layout.
 */
export function applyLuciaQualityLevel(renderer, level, {
  scene,
  lights,
  composer,
  targets = [],
  width,
  height,
  onResize,
} = {}) {
  if (!renderer || !level) return;
  const el = renderer.domElement;
  const w = width ?? el?.clientWidth ?? 0;
  const h = height ?? el?.clientHeight ?? 0;
  if (Number.isFinite(level.dpr)) {
    if (renderer.getPixelRatio?.() !== level.dpr) renderer.setPixelRatio?.(level.dpr);
    if (w > 0 && h > 0) {
      renderer.setSize?.(w, h, false);
      composer?.setPixelRatio?.(level.dpr);
      composer?.setSize?.(w, h);
      const pw = Math.max(1, Math.round(w * level.dpr));
      const ph = Math.max(1, Math.round(h * level.dpr));
      for (const target of targets) target?.setSize?.(pw, ph);
      onResize?.(w, h, level);
    }
  }
  if (Number.isFinite(level.shadow)) {
    const casters = collectShadowLights(scene, lights);
    for (const light of casters) resizeShadowMap(light, level.shadow, renderer);
  }
}

/**
 * Attach the vendored optimize-three runtime kit to a Lucia Three.js scene and
 * renderer. Caller owns the scene/renderer by default (`disposeResources: false`).
 *
 * Returns `{ profile, levels, loop, governor, timer, shadows, hud, hint,
 * start, ready, warmup, invalidate, wake, setFps, setManual, step, report,
 * dispose }`.
 */
export function attachLuciaOptimizeThree(options = {}) {
  const {
    renderer,
    scene,
    camera,
    render = () => renderer.render(scene, camera),
    update = null,
    mode = 'continuous',
    fps = 60,
    shadows: shadowMode = true,
    shadowLights,
    shadowRoots,
    shadowSafetyMs = 10000,
    levels: customLevels,
    start: customStart,
    maxDpr = 2,
    minDpr = 0.75,
    shadowSizes = [2048, 1024, 512],
    allow30 = true,
    deviceDpr,
    apply,
    composer,
    targets = [],
    onResize,
    onQualityChange,
    onFrame,
    onState,
    persistKey = 'lucia.optimize-three.quality',
    locked = false,
    rules,
    search,
    observe,
    autoVisibility = true,
    wakeInput = false,
    wakeTarget,
    wakeMs = 900,
    hud: showHud = false,
    hudPosition = 'top-left',
    gpuHint = true,
    contextLoss = true,
    lifecycle = true,
    disposeResources = false,
    expose = true,
    warmup: customWarmup,
    raf,
    caf,
    clock,
    simStep,
    maxSubSteps,
    maxFrameDt,
    maxCatchUp,
    stallMs,
  } = options;

  if (!renderer) throw new Error('attachLuciaOptimizeThree: renderer is required');
  if (!scene) throw new Error('attachLuciaOptimizeThree: scene is required');
  if (!camera) throw new Error('attachLuciaOptimizeThree: camera is required');

  const profile = options.profile || detectGpu({ search });
  const ov = profile.overrides || {};
  const baseFps = ov.bench ? 0 : (ov.fps ?? fps);
  const { levels, start } = createLuciaQualityLadder({
    tier: profile.tier,
    deviceDpr: deviceDpr ?? profile.dpr ?? globalThis.devicePixelRatio ?? 1,
    maxDpr,
    minDpr,
    shadow: shadowSizes,
    allow30,
    levels: customLevels,
    start: customStart,
  });

  const timer = createGpuTimer(renderer, { every: ov.bench ? 1 : 2 });
  const enableShadows = shadowMode !== false && (renderer.shadowMap?.enabled || shadowMode === 'manual');
  const shadows = enableShadows
    ? createShadowCache({
        renderer,
        scene,
        camera,
        lights: shadowLights,
        roots: shadowRoots,
        safetyMs: shadowSafetyMs,
      })
    : null;

  const canUseDom = typeof document !== 'undefined' && typeof location !== 'undefined';
  const hint = gpuHint !== false && canUseDom ? createGpuHint({ profile }) : null;

  let loop = null;
  let hud = null;
  const applyFn = typeof apply === 'function'
    ? apply
    : (level) => applyLuciaQualityLevel(renderer, level, {
        scene,
        lights: shadowLights,
        composer,
        targets,
        onResize,
      });

  const governor = createGovernor({
    levels,
    start,
    targetFps: baseFps || 60,
    persistKey,
    gpuKey: profile.renderer,
    locked: !!(ov.tier || ov.dpr || ov.bench || locked),
    rules,
    apply(level, i, prev) {
      const effective = ov.dpr ? { ...level, dpr: ov.dpr } : level;
      applyFn(effective, i, prev);
      loop?.setFps(ov.fps != null || ov.bench ? baseFps : (effective.fps || baseFps));
      shadows?.invalidate();
      loop?.invalidate();
    },
    onChange: onQualityChange,
  });

  if (renderer.info) {
    hud = createPerfHud({
      renderer,
      profile,
      loop: () => loop,
      governor,
      timer,
      shadowCache: shadows,
      show: !!ov.perf || !!showHud,
      position: hudPosition,
    });
  }

  loop = createFrameLoop({
    fps: baseFps,
    mode,
    observe: observe === undefined ? renderer.domElement : observe,
    autoVisibility,
    update,
    raf,
    caf,
    clock,
    simStep,
    maxSubSteps,
    maxFrameDt,
    maxCatchUp,
    stallMs,
    render(frameInfo) {
      timer.poll();
      hud?.beginFrame();
      if (shadows && shadowMode !== 'manual') shadows.update();
      timer.begin();
      let again;
      try {
        again = render(frameInfo);
      } finally {
        timer.end();
      }
      return again;
    },
    onFrame(stats) {
      governor.sample({
        interval: stats.interval,
        cpuMs: stats.cpuMs,
        gpuMs: timer.ms,
        stall: stats.stall,
      });
      hud?.endFrame(stats);
      hint?.sample(stats.interval);
      onFrame?.(stats);
    },
    onState,
  });

  governor.init();
  if (ov.bench) loop.setFps(0);

  const canvas = renderer.domElement;
  const unbindInput = wakeInput && mode === 'demand' && (wakeTarget || canvas)
    && typeof addEventListener === 'function'
    ? wakeOnInput(loop, wakeTarget || canvas, wakeMs)
    : null;

  const lossOptions = typeof contextLoss === 'object' && contextLoss !== null ? contextLoss : {};
  const canBindLoss = contextLoss !== false && (renderer.isWebGPURenderer || typeof canvas?.addEventListener === 'function');
  const unbindLoss = canBindLoss
    ? handleContextLoss(renderer, { loop, shadowCache: shadows, ...lossOptions })
    : null;

  let disposed = false;
  const cleanupKit = () => {
    unbindInput?.();
    unbindLoss?.();
    hud?.dispose();
    timer.dispose();
    if (expose !== false && typeof window !== 'undefined' && window.__perf === kit) {
      delete window.__perf;
    }
  };

  const page = lifecycle !== false && typeof window !== 'undefined' && typeof addEventListener === 'function'
    ? bindPageLifecycle({
        renderer: disposeResources ? renderer : undefined,
        scene: disposeResources ? scene : undefined,
        loop,
        extraDispose: cleanupKit,
      })
    : null;

  async function warmup(warmupOptions = {}) {
    const runner = typeof customWarmup === 'function'
      ? customWarmup
      : (await import('../upstream/warmup.js')).warmup;
    return runner({
      renderer,
      scene,
      camera,
      targets: warmupOptions.targets ?? targets,
      variants: warmupOptions.variants ?? [],
      timeoutMs: warmupOptions.timeoutMs,
      onProgress: warmupOptions.onProgress,
    });
  }

  function dispose() {
    if (disposed) return;
    disposed = true;
    if (page) {
      page.unbind();
      page.dispose();
    } else {
      loop.dispose();
      cleanupKit();
    }
  }

  const kit = {
    profile,
    levels,
    loop,
    governor,
    timer,
    shadows,
    hud,
    hint,
    warmup,
    start() {
      loop.start();
      return kit;
    },
    ready() {
      governor.markReady();
      return kit;
    },
    invalidate: () => loop.invalidate(),
    wake: (ms) => loop.wake(ms),
    setFps: (value) => loop.setFps(value),
    setManual: (on) => loop.setManual(on),
    step: (ms) => loop.step(ms),
    report: () => ({
      ...(hud ? hud.report() : {}),
      profile: {
        renderer: profile.renderer,
        gpuClass: profile.gpuClass,
        tier: profile.tier,
        why: profile.why,
      },
    }),
    dispose,
  };

  if (expose !== false && typeof window !== 'undefined') window.__perf = kit;
  return kit;
}
