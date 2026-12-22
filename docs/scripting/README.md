# Scripting Documentation Index

This index groups the scripting guides in this directory by topic.

## Core gameplay and ECS

- [Play mode, input, and ECS](play-mode-input-ecs.mdx) - Getting started with gameplay scripts and systems.
- [C# ECS systems architecture](csharp-ecs-systems-architecture.mdx) - How managed systems register, schedule, and run.
- [The Entity type](entity.mdx) - Working with `Entity` values and views.
- [Entity handles](entity-handle.mdx) - Generational handle lifetime and validation.
- [Transform hierarchy](transform-hierarchy.mdx) - Parent and child transforms in world and local space.
- [ECS scheduler](ecs-scheduler.mdx) - System ordering, phases, and dependencies.
- [ECS parallel queries](ecs-parallel-queries.mdx) - Running queries safely across worker threads.
- [ECS immediate, deferred, and reserve](ecs-immediate-deferred-reserve.mdx) - Structural mutation rules.
- [ECS removal hook lifetime](ecs-removal-hook-lifetime.mdx) - Lifetime guarantees for component removal hooks.
- [Time and the simulation clock](time-and-the-simulation-clock.mdx) - Fixed step, variable delta, and time scaling.
- [Driven fields](driven-fields.mdx) - Exposing and driving component fields.
- [Prefabs](prefabs.mdx) - Spawning and managing prefab instances.
- [Scene loader](scene-loader.mdx) - Loading and unloading scenes from scripts.
- [Scene ready to show](scene-ready-to-show.mdx) - Coordinating presentation when a scene finishes loading.
- [Scene raycast](scene-raycast.mdx) - Picking rendered geometry directly against the scene.
- [Scene wind](scene-wind.mdx) - Reading and writing global wind settings.
- [Runtime spline layout](runtime-spline-layout.mdx) - Generating geometry along splines at runtime.
- [Spline recipes](spline-recipes.mdx) - Common spline construction patterns.
- [Gameplay tags](gameplay-tags.mdx) - Tagging and querying entities.
- [Gameplay networking](gameplay-networking.mdx) - Networking APIs for gameplay code.
- [AI from scripts](ai-from-scripts.mdx) - Controlling AI agents from scripts.
- [AI names in C#](ai-names-in-csharp.mdx) - Naming conventions for AI bindings.
- [Achievements](achievements.mdx) - Unlocking and querying platform achievements.
- [Application exit](application-exit.mdx) - Requesting application shutdown from scripts.
- [Device model](device-model.mdx) - Detecting runtime hardware and platform families.
- [Display information](display-information.mdx) - Querying viewport and monitor properties.
- [Player settings](player-settings.mdx) - Reading and modifying player settings at runtime.
- [Save files](save-files.mdx) - Reading and writing persistent save data.

## Physics and navigation

- [Physics from scripts](physics-from-scripts.mdx) - Ray casts, box and sphere overlaps, shape casts, impulses, forces, torques, character controllers, and contact/trigger events.
- [Kinematic bodies](kinematic-bodies.mdx) - Moving kinematic physics bodies safely.
- [Navigation surface](../navigation/navigation-surface.mdx) - Baking surfaces and running `SamplePosition`, `IsPointNavigable`, `Raycast`, and `FindPath` queries.

## Audio and camera

- [Playing audio](../audio/audio-playback.mdx) - Playing 2D and 3D clips, controlling voices, buses, reverb, and falloff from C++ and C#.
- [Audio mute](../audio/audio-mute.mdx) - Muting and unmuting speaker output in the editor and from code.
- [The ray under the cursor](screen-point-to-ray.mdx) - `GameCamera.ScreenPointToRay` and `GameCamera.WorldToScreenPoint`.

## Input and UI

- [Typed native input queries](input-queries.mdx) - Keys, mouse, actions, pointer lock, gamepad rumble, and multi-touch input.
- [Speech input](speech-input.mdx) - Voice and speech recognition hooks.
- [Localization and dynamic UI from scripts](localization-and-dynamic-ui.mdx) - Runtime JSON catalogs, locale switching, dynamic `Ui.Element` trees, and `Ui.Label.BindLocalization`.
- [Build dynamic UI trees](ui-element-builder.mdx) - Constructing dynamic UI subtrees in native C++.
- [Markdown text](markdown-text.mdx) - Rendering Markdown inside UI controls.

## Assets and paths

- [Runtime assets from scripts](assets-from-scripts.mdx) - Resolving asset paths to GUIDs, polling residency, and async load/unload.
- [Paths and settings](paths-and-settings.mdx) - Project, user, and runtime path concepts.
- [Paths and settings how-to](paths-and-settings-how-to.mdx) - Practical examples for resolving paths.
- [Script packages](script-packages.mdx) - Organizing and sharing reusable script packages.

## Debug, threading, and memory

- [Debug draw from scripts](debug-draw.mdx) - Thread-safe 3D wireframe lines, rays, boxes, spheres, and crosses.
- [The main thread](main-thread.mdx) - Main-thread rules for engine calls.
- [The main thread from a thread of your own](main-thread-post.mdx) - Posting callbacks safely from background threads.
- [Native logging](native-logging.mdx) - Logging from native code and scripts.
- [Memory](memory.mdx) - Memory model and ownership rules.
- [Memory allocators](memory-allocators.mdx) - Engine allocator usage.
- [String views](string-views.mdx) - Passing UTF-8 text without extra allocations.

## Hot reload, compilation, and initialization

- [Hot reload best practices](hot-reload-best-practices.mdx) - Collectible `AssemblyLoadContext` lifecycle and incremental builds.
- [InitializeOnLoad and logging](initialize-on-load-and-logging.mdx) - Startup hooks, assembly layout, and log forwarding.
- [Compile server](../contributing/compile-server.mdx) - Resident Roslyn compile server architecture and language settings.

## Native C++ and ABI

- [Native C++ scripting](native-cpp-scripting.mdx) - Writing gameplay logic directly in C++.
- [Native user systems](native-user-systems.mdx) - Registering native ECS systems.
- [Exposing a function](exposing-a-function.mdx) - Marking and exporting script APIs.
- [Scripting ABI](../contributing/scripting-abi.mdx) - Versioned C ABI, function tables, and building bindings for other languages.
