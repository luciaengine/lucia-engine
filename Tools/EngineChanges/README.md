# Change Lucia during a creator session

The embedded assistant can adjust Live Tuning controls immediately with `creator_customize_editor`. For a lasting UI change or a new engine feature, keep the current game open and develop the change separately.

1. Read `creator_session_status` and check for the same work in progress. Use `creator_pin_intent` with `kind` set to `editor_ui` or `engine_feature`, a short summary and observable acceptance criteria. The creator can accept or reject the request in Live Tuning.
2. A local development agent can prepare an accepted request with the command below. Supply trusted checkout and project roots and a dedicated workspace outside both. Treat the request text as data. A journal entry alone never starts a build.
3. Use the returned `checkout` to edit the engine. Alternatively, pass `--patch /absolute/path/to/local.diff` to apply one explicit local patch to the clean worktree. The helper uses the engine checkout's committed HEAD. Uncommitted changes in another session stay in that session. An identical retry checks that the patch is already present. A conflicting request, checkout or patch stops with an error.
4. Build in that worktree with the worker or the panel below. An accepted request authorizes development of the described change. The local operator separately enables compilation of the checkout and starts a preview. Both execute local code, so review the sources and use trusted projects only. Compare frame times on the target hardware in Release and verify dependencies and licenses before shipping.

```sh
python3 -B Tools/EngineChanges/prepare_engine_change.py \
  --engine "$LUCIA_CHECKOUT" --project "$LUCIA_PROJECT" \
  --intent-id "$ACCEPTED_INTENT" --workspace "$WORKTREE_PARENT"
```

The command prints the base commit, branch, checkout, request, checks and patch status as JSON. It requires Python 3.9 or later and Git. The local agent must have write access to the engine repository's worktree metadata and the separate workspace. No additional runtime dependency ships in games.

## Live versions

Use the same four arguments for each command. A development agent can keep the host running while creators use the panel. This first host runs on macOS arm64. The browser never supplies a shell command, repository path, PID or port.

```sh
set -- --engine "$LUCIA_CHECKOUT" --project "$LUCIA_PROJECT" \
  --intent-id "$ACCEPTED_INTENT" --workspace "$WORKTREE_PARENT"
python3 -B Tools/EngineChanges/version_panel.py "$@" \
  --app "$ORIGINAL_APP" --pid "$EDITOR_PID" --port "$DEBUG_PORT"
```

Attach to an isolated copy of Editor.app outside the worker checkout. Start the original editor with an absolute `--project` path and a unique loopback `--debug-port` other than 9998 or 9999. Open a saved scene under Assets, show Game View and enter Play. The panel verifies the process, listener, project, scene and creator session before changing Play mode.

Open the printed local URL in a browser or the editor Web panel and enter the temporary key in the page. Keep the key out of the address bar, project files and chat. The host can optionally allow embedding in one trusted local WebEditor with `--web-origin http://127.0.0.1:8080`. Use the actual origin of your local WebEditor. Anyone with the key can control this request. A second tab with an old session generation cannot repeat a command.

1. Select **Watch changes**. The first build may need to configure dependencies. Continue playing while the worker builds. Each subsequent change triggers an incremental build once edits settle. **Stop watching** leaves a completed version available.
2. Select **Try preview** on a ready version. A separate editor starts unfocused with silent audio, pointer lock disabled and a private copy of the saved project. The default preview layout shows Game View and Live Tuning. Pass `--layout` with a trusted editor settings file to seed a different dock layout. The host only takes layout fields from that file.
3. The host checks the saved scene and camera while the original keeps running. When both builds support gameplay transfer, the new editor pauses first. The host briefly pauses the original to copy the current simulation tick, motion and participating script state. The original stays parked in memory with its document and undo history. Starting from a paused game leaves both editors paused. If the preview rejects the transfer, the host discards it and restores the original Play mode.
4. Use **Capture active view** to refresh a Game View still. The panel compares independent frames. It does not stream the desktop. **Return to original** and **Resume preview** switch between the two warm instances. A preview process that exits triggers recovery while the host is running. An original that was already paused stays paused.
5. Return and explicitly discard the parked preview before trying a newer build. Changes made inside a preview are temporary. Closing the panel tab leaves the host alive. Stopping the host with Ctrl+C returns to the original and closes its temporary preview. A forced host termination may require resuming Play in the original window. The detached watcher has its own stop control.

### Frame times while building

Keep Live versions open while a native build runs. With the original editor active, the host requests a summary from its existing frame history at most once every 3.5 seconds, shared across tabs. The first read establishes a boundary. Later reads use the newest 120 frames only when all 120 are new, the same build is still active, and the frame clock is real. Short builds can finish without a full window. The host skips editor sampling while idle or previewing a different build.

The median and p99 describe the last complete window. The peak covers every sampled window of this build. Frames between windows are unmeasured, so use a continuous recording for regression thresholds. These are native editor frame times, including any frame limiter wait. Both targets report elapsed time from the start of the build command through packaging and verification. Initial setup, watcher latency and preview startup are separate.

### What carries over

The native panel reports the starting tick, scene objects, rigid bodies, characters, participating scripts, active animation clips, gameplay tag sets and disabled components. It also shows how many untagged entities and other game systems use their own state. The transfer happens once on **Try preview**. Each warm instance continues independently. Returning leaves the preview's edits in its own copy.

- The active Game View camera keeps its field of view, label and step. Bindings, runtime handles and document revisions stay local.
- The receiver checks the saved scene file, scene IDs, parent links, simulation step and physics component kinds. It restores the simulation tick, time scale, game pause, entity activation and local transforms, including double precision positions. Moving platforms keep their direction, distance and endpoint hold. Physics bodies keep their poses, linear and angular velocities and awake state. Character controllers retain position, velocity, desired movement and the sampled ground response.
- Motion history includes each body's previous interpolation pose, the clock's fractional step and a character's pending animation displacement. The receiving editor keeps its step cap. A previous-format snapshot clears interpolation and pending displacement when it has no history.
- Camera transfer covers projection mode, vertical field of view, orthographic size, clip distances, focus, exposure compensation and the visible and volume layer masks. Older views retain the receiving camera’s masks. Lights with matching types and units keep their color, intensity, range, emission switch and shadow switch. The receiving scene supplies resource IDs and other settings.
- Mesh renderers keep their 32-bit layer mask, shadow casting mode, shadow reception and motion-vector switch. The receiving editor owns geometry, materials, variants and GPU bindings. Older snapshots leave these settings unchanged.
- Jolt dynamic rigid bodies keep the force and torque accumulated for the next step, including torque from off-center forces. The transfer replaces any forces queued during preview startup. Older snapshots clear startup forces. Backends without accumulator access exchange only the existing motion state and reject incoming force data.
- A game system can implement `GameEngine.Scripting.IGameSystemPreviewState` to provide a versioned record. Both editors have already run `OnCreate`. Keep the receiving session's own entities, UI objects and callbacks. Implement `CapturePreviewState()` as a read-only operation and validate the entire record before `TryRestorePreviewState` returns true. Systems must match by assembly name and full type name. The limit is 256 KiB per system and 1 MiB for all encoded records together. A rejection discards the child. No game code runs under the system registration lock.
- Alternatively, mark individual mutable instance fields on a `GameSystem` with `[PreviewField]`. Supported values are booleans, integers, finite floats and doubles, and strings up to 65,536 UTF-16 code units, System.Numerics Vector2, Vector3, Vector4 and Quaternion, and one-dimensional arrays of up to 1,024 of these values. Array fields receive fresh arrays. References to the original arrays remain local. Use at most 256 fields per system. Field names and types must match. Keep references, handles and secrets out of the selected fields. An explicit `IGameSystemPreviewState` takes precedence. Version 2 also preserves the enabled flags of named game and entity systems, running any required enable or disable transitions before applying payloads. Version 1 leaves those flags unchanged.
- An extended snapshot also captures gameplay tags, registered component switches that use ECS disabled tags, and AnimatorRef playback. Both current and outgoing clips must already be resident under the same GUID with matching durations. The receiver resolves its own handles, then restores speed, section, loop and pause flags, times and crossfade progress. A new receiver accepts the earlier unextended format. The panel checks support before sending extended data to an older editor.
- Alongside the 16,384 tagged objects, the current format recognizes up to 512 uniquely named runtime objects. Give each spawn a stable, distinct name across both builds. A name plus matching components identifies the object across startup, even if a game reuses that name later. A compatible object created during startup keeps its local handle. A missing object can be created with a transform, optional gameplay tags, a saved or named runtime parent or a built-in primitive with its default material. Supported dynamic boxes, spheres and Y-axis capsules must be unparented. Capsule radius and cylinder half-height use the same local scale rules as the live physics backend. Duplicate names, mismatches and unexpected supported spawns on the receiver reject the switch. A named runtime object with a transform and an unsupported component rejects the switch. Unnamed objects and non-spatial runtime records stay local and contribute to the untagged count.
- Jolt 5.7 transfers active collision and trigger events on boxes, spheres, planes, capsules and matching static compounds with primitive leaves. Static compounds support 32 ordered children per node, at most eight levels below the root and 128 nodes total. Top-level triangle meshes must have matching Jolt geometry. Each contact carries the local triangle vertices. The receiver queries its own mesh for a matching face and rejects ambiguous or unresolved geometry. Both bodies must have transferable identities. The receiver checks the complete child geometry, local poses, layers and sensor roles. A compound already present on both sides can have several contacts with the same body. New compound spawns, mesh children of compounds and CCD-only records are unsupported. An incompatible switch leaves the original running.
- Each of up to 8,192 manifolds carries up to four pairs of local anchors with normal impulses, two tangential impulses and angular friction. The receiving Jolt world resolves its own body and child IDs and recomputes collision geometry before using the warm start. Earlier snapshots preserve contact events across further paused switches. The first physics step supplies the missing impulses. Point, fixed, distance, hinge, slider and cone joints carry their solver impulses when both endpoints, anchors, settings, enabled state and motor targets agree. A joint can also attach to the fixed world. The receiving scene creates its own joints. Missing or ambiguous matches, unsupported joint types and more than 4,096 joints reject capture or restore. Older snapshots leave joint state local.
- Other component-specific flags, audio, animation graphs, unselected managed fields, external services and network connections remain outside this transfer. Use offline projects or disposable services. The preview runs project code during warmup, and a private copy cannot isolate external side effects.
- A source editor without the gameplay command retains its previous saved-scene preview and camera support. The panel discloses the restart. If the source supports gameplay transfer, an incompatible target stops the switch.

## Browser builds

The same panel can instead control a managed WebEditor target. It operates on a trusted local request and checkout. It cannot reach into a browser's private project storage. The project supplied to the host needs a saved local copy with the accepted request.

Use the host tool, shader cook, .NET wasm-tools and pinned SDK setup from the managed Web Editor job in `.github/workflows/weekly-release.yml`. Configure its threaded `wasm-release` preset with `GE_WEB_MANAGED_EDITOR=ON` **in the prepared checkout** using `-B build/web-editor`. The worker also recognizes a checkout with only the older configured `build/wasm-release` directory. Keep that toolchain environment active when launching the panel. The build adapter reuses this CMake tree and the existing `Tools/Web/stage_web_editor.py` checks.

```sh
python3 -B Tools/EngineChanges/version_panel.py "$@" --target web \
  --web-origin http://127.0.0.1:8080
```

**Watch changes** builds WebEditor. **Prepare WebEditor preview** verifies the published files and serves them under a fresh loopback origin. **Open WebEditor preview** opens another tab. Switch tabs to compare editors. The original tab retains its session and its origin-private file system. No project, unsaved edits, live world or camera settings transfer between browser origins. **Stop serving preview** closes only that site's server. A tab still loading files from it may stop working.

### Two WebEditors in one window

Use two trusted staged output folders that include the live session bridge. Provide the same named project in both builds, for example through a bundled seed. Start the session before editing. The host cannot attach to or take over an already open tab.

```sh
python3 -B Tools/EngineChanges/web_session.py --original "$SITE_A" --preview "$SITE_B" \
  --project HarborLive --open
```

The original uses a stable local port (48985 by default). Keep the printed URL private. Each launch assigns the second editor a separate loopback origin. The preview has its own browser storage. Closing or refreshing the window loses the live games. Save work that you want to keep. Discarding a preview closes its frame and leaves its browser storage alone.

1. Press **Play** once in the original. With **Auto preview** enabled the second editor loads in the background, enters Play, and waits for its physics world and script initialization. The original keeps running. Clear the checkbox before Play for manual startup or select **Preload preview** before Play to load the second runtime early. Two editors reserve memory and may run workers even while one is parked.
2. Select **Try preview**. At a frame boundary the host parks the original and sends a one-time record to the waiting preview through a private message port. The preview restores the scene and physics before resuming managed ticks. The toolbar shows the transferred tick and counts. A rejected transfer closes the preview and resumes the original.
3. **Return to original** and **Resume preview** keep each game at its own position. Use **Discard preview** twice to close the parked preview. Stop Play to close an automatic preview that you have never visited.

An unsaved **scene** can follow the first switch. Both editors need the draft bridge. While editing, select **Try preview** directly or start Play in the original. Entering Play captures the authored scene before scripts and physics run. The preview verifies the underlying saved file, recovers the draft in memory and enters Play if needed. Stop Play in the preview to see the same unsaved scene. Neither saved file is overwritten. A dirty receiver, mismatched base file or unresolved recovery stops the draft transfer. The encoded scene draft has a separate 16 MiB limit. Undo history, project files and runtime edits outside the gameplay record remain with their editor. Save modified terrain sidecars before switching.

Paired editors with version 4 of the bridge also copy unsaved C# documents at the moment of the switch. Up to 64 open or history-held files under the project asset root can transfer with 2 MiB each for the entire encoded packet and for the combined saved sources. The receiving editor checks the saved contents of every file before changing any buffer. A conflicting, missing or relocated file stops the switch. Open the corresponding script in the preview to see its edits. Running scripts still use the saved source. Saving is explicit.

Outside WebKit the invisible preview draws its first frame and leaves at least 150 ms after each native draw before starting another. Startup ticks continue during that interval. After activation it draws normally. The invisible preview uses a 24 ms timer during startup because a browser may throttle animation callbacks in a background frame. While the second editor starts, a visible playing original races its animation callback against a 20 ms fallback measured from frame start, allowing at least 4 ms to yield. Only one callback wins each frame. Where WebGPU exposes queue completion, the non-WebKit host checks for a backlog once a native tick costs at least 8 ms. It can defer a draw while that submission is pending. To avoid waiting indefinitely on a delayed callback, it retries after 24 ms for ticks below 16 ms or 48 ms for longer ticks. It doubles the interval up to 96 ms until the callback settles. Input, scripts and physics continue during deferred draws. Visible motion can still pause while the GPU is busy. Normal frame scheduling resumes when startup ends.

To follow a prepared request, start its browser watcher and replace the fixed preview folder with the same request details. The source project is the local folder containing the journal. The shorter project name selects the seeded project in each browser origin.

```sh
python3 -B Tools/EngineChanges/background_build.py start --target web --watch --jobs 2 \
  --engine "$LUCIA_CHECKOUT" --project "$LUCIA_PROJECT" \
  --intent-id "$ACCEPTED_INTENT" --workspace "$WORKTREE_PARENT"
python3 -B Tools/EngineChanges/web_session.py --original "$SITE_A" --project HarborLive --open \
  --engine "$LUCIA_CHECKOUT" --source-project "$LUCIA_PROJECT" \
  --intent-id "$ACCEPTED_INTENT" --workspace "$WORKTREE_PARENT"
```

The host checks for new publications every three seconds while the original is selected and no visited preview is open. It verifies the receipt and published bytes before launching a new build. A visited preview stays pinned until discarded, including when parked. This host only launches local builds from the chosen request. The single-build panel action opens a separate tab.

Both editors must include native transfer support to switch a playing world. The pair checks the saved scene path and SHA-256 digest (up to 64 MiB), compatible scene IDs and components, and a 16 MiB native record. The gameplay and opt-in script limits above apply. When scripts are running, the project and scene parameters, script paths and source text must match. Browser assemblies use per-compile identifiers, so only generated project assembly names are normalized. Older script-only originals use the previous manual Play flow. Browser storage, camera overrides and arbitrary script state stay local. Keep initialization safe to run in both editors. Script startup and native simulation warm-up happen before the preview is selected.

On repeated Play the managed WebEditor can reuse its last successful script image if source paths, order and text match. The cache keeps one image of at most 2 MiB and up to 1,024 sources totaling at most 1,048,576 UTF-16 code units including paths. Every Play loads into a fresh collectible context. Editing a script still runs the compiler.

## Automation and limits

```sh
python3 -B Tools/EngineChanges/background_build.py start "$@" --watch --jobs 2
python3 -B Tools/EngineChanges/background_build.py status "$@"
python3 -B Tools/EngineChanges/background_build.py log "$@" --lines 40
python3 -B Tools/EngineChanges/background_build.py stop "$@"
```

Use `--target web` on all four commands for browser builds. The native default is `macos-arm64-ninja`, DebugFast, target Editor. One writer owns a checkout at a time. Stop its watcher before changing targets. Use separate prepared requests for parallel work. Keep live processes out of the worker build directory.

The watcher uses Node's built-in filesystem notifications when available, with a periodic reconciliation and a polling fallback. It runs at reduced priority with at most two build jobs, falling back to one if the operating system denies the priority change. The worker checks the latest journal decision, checkout ownership, base and tracked or unignored source changes before publishing. Build output and ignored files are outside the source digest. Use a one-shot `start` without `--watch` after changing external toolchains, ignored inputs or build flags.

On macOS a warm native watcher can stage existing CSS, UXML and XML edits under supported UI asset roots into a private copy of the previous ad-hoc app. It verifies the old signature, updates the selected files, signs and verifies the copy and checks the source again. Mixed changes, added or removed files, unsupported roots and failed checks take the normal build path. Changes to toolchains or ignored inputs still need a one-shot build.

On a volume that supports macOS copy-on-write cloning, the worker can snapshot private signed app bundles and staged WebEditor framework directories. It falls back to copying on unsupported filesystems. Browser staging hashes in bounded chunks and reuses matching file hashes within one publication. A later launch still verifies the published bytes independently. Editing only the browser host module (`Managed/Scripting.Web/EditorHost/main.mjs`) refreshes the module without forcing a native link. C# and native source edits still participate in the ordinary build. For a dedicated managed WebEditor development build, configure CMake with `-DGE_WEB_EDITOR_PREVIEW_LINK=ON` to use a separate SDK output directory, omit DWARF and use a shorter WebAssembly link. The preview build precompiles stable library headers and tracks native object and archive contents. Identical compiler output can skip the SDK link. A real native change still requires a link. During preview publishing, the linker records hashes of stripped material packages and the shader reflection tool. A later publish reprocesses only changed packages. A missing record or changed tool triggers a full pass. Staged sites drop superseded native SDK modules without changing the original publish cache. The preview build repackages tracked UI styles, icons, layouts and project templates through Emscripten’s file packager. Asset-only changes skip managed publish and native linking. The editor loads the new assets on the next preview launch. In the preview profile the SDK generates the filesystem loader from a one-byte placeholder. Only the staged framework in the build output has the real archive and rewritten directory table. Never serve the SDK publish directory directly.

The preview shader cook keeps a local manifest beside the generated shader directory. It verifies preprocessor inputs, includes, compiler tools, desktop packages and output bytes. A changed include triggers preprocessing for the affected programs. A change to the set of shader paths invalidates the search inventory. For managed preview builds, the host MaterialVariantCook tool and the editor sources must both support `--web-stage-cache`. On a material rebuild each stage is preprocessed to resolve current conditional includes and shadowed files. The cook reuses validated WGSL from `WebEditorStageCache` for equivalent preprocessed input and the same toolchain, including across different variants. Damaged entries are recooked. The disposable cache stays outside the shipped material directory. Native material compilation, package verification and the initial cold cook still run. Standalone compute kernels are packaged separately, so a compute-only edit can update the preview without a material cook, managed publish or native link. The initial cook, a cache rebuild, a shared material include edit or a real C++ change can still be expensive.

The preview profile pairs `-O1` with Binaryen's `--optimize-level=2` for Asyncify. It omits the Wasm name section unless symbols were requested. Readable glue stays available to the loader. Measure shipping performance with the regular build. The regular configuration remains the default.

On macOS, preview links keep up to three Asyncify results under `WebEditorManagedPreview/binaryen-preview/cache`. The native linker still runs. When the complete input module, optimizer command, executable and Binaryen library match an earlier pass, the driver verifies the saved output and installs it atomically. New linked bytes require another pass. Preview builds stage the current commit and dirty flag in the browser module before native editor startup. Changing that label alone leaves the linked Wasm unchanged. A missing or corrupt result is rebuilt. The cache uses about 565 MiB for three typical editor builds. Set `LUCIA_PREVIEW_BINARYEN_CACHE=0` to bypass it for a comparison. An explicit `EM_BINARYEN_ROOT` takes precedence. The SDK installation stays untouched.

Each successful build has a version folder, manifest and source digest beside the checkout. Restarting a watch reuses a matching verified build. A failed, withdrawn or stale build cannot replace a live editor. Keep version folders until all previews using them have closed. The worker leaves published copies on disk for review. A ready build still needs functional, licensing and Release performance checks.

```sh
python3 -B -m unittest discover -s Tools/EngineChanges -v
node --test Tools/EngineChanges/test_versions.mjs Tools/EngineChanges/test_web_session.mjs
dotnet run --project Tools/Web/ScriptCacheTests -c Release
```
