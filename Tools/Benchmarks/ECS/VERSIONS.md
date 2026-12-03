# Vendored ECS framework versions

Benchmark case shapes are modeled on https://github.com/abeimler/ecs_benchmark
(the repo itself is NOT built here; frameworks are vendored as amalgamated
single-file distributions and the harness is plain std::chrono — no
google-benchmark dependency).

| Framework | Version tag | Source | Files | Licence |
|-----------|-------------|--------|-------|---------|
| EnTT | `v3.16.0` | https://raw.githubusercontent.com/skypjack/entt/v3.16.0/single_include/entt/entt.hpp | `third_party/entt/entt.hpp` | MIT, `third_party/entt/LICENSE` |
| flecs | `v4.1.6` | https://raw.githubusercontent.com/SanderMertens/flecs/v4.1.6/distr/flecs.h and `distr/flecs.c` | `third_party/flecs/flecs.h`, `third_party/flecs/flecs.c` | MIT, `third_party/flecs/LICENSE` |
| gaia-ecs | `v0.9.2` | https://raw.githubusercontent.com/richardbiely/gaia-ecs/v0.9.2/single_include/gaia.h | `third_party/gaia/gaia.h` | MIT, `third_party/gaia/LICENSE` |
| GameEngine ECS | this tree (`Engine/Modules/ECS`) | in-repo | linked as the `ECS` CMake target | this repository |

Downloaded 2026-07-12. Each `LICENSE` is the upstream repository's `LICENSE`
at the same tag, copied verbatim.

`gaia.h` inlines a span implementation based on https://github.com/tcbrindle/span,
which is under the Boost Software License 1.0. `third_party/gaia/LICENSE_1_0.txt`
is that repository's `LICENSE_1_0.txt` at commit `836dc6a0ef` (it has no tags;
the file has not changed since it was added in `88b38fa093`), copied verbatim.

## Fairness rules

- Build every adapter and `flecs.c` in Release. Record the compiler, target ISA
  and link-time optimization settings for each host.
- Single-threaded documented idiom per framework:
  - ours: `World::CreateHandle(comps...)`, `DestroyEntityImmediate`,
    `AddComponentImmediate`/`RemoveComponentImmediate`,
    `World::Query<Read<...>, Write<...>>().Each(...)`
  - EnTT: `registry.create()` + `emplace`, `registry.destroy`,
    `view<...>().each(...)`
  - flecs: `world.entity().set(...)`, `entity.destruct()`, cached queries
    (`query_builder<...>().cache_kind(QueryCacheAuto).build()`) `.each(...)`
  - gaia-ecs: `world.add()` + `world.add<T>(e, value)`, `world.del`,
    `world.query().all<...>().each(...)`
- The mixed-frame case constructs all query and view objects before timing.
- Identical component layouts everywhere: `Position{float,float}`,
  `Velocity{float,float}`, `DataComp{int32,float}`, `Health{int32}`,
  `Damage{int32}`.
- `std::chrono::steady_clock`; median of 5 timed runs after 2 warmups for
  structural cases (create/destroy/add-remove/random-get), median of 9 timed
  runs after 3 warmups for per-frame iteration cases.
- Deterministic seed (`0x5EED`) for the shuffled random-access order.
- Rows with framework `ours-extra` (Changed<> gated iteration, BatchEach,
  ParallelBatchEach, CreateBatchHandle) are differentiating features measured
  for context. The churn-only deferred and reserved rows have the same
  observable frame state as the immediate path.

Use `--churn-only D` for the mixed gameplay case. Each entity starts without
Damage. Each frame toggles the next contiguous block of floor(N / D) entities,
then runs the health query. D = 0 leaves membership stable. The driver
warms up for 32 frames, saves 128 individual frame times, and compares final
health in creation order across the selected lanes. The reserved Lucia row
preallocates both archetypes before warmup. The deferred row includes command
recording and playback before the health query. EnTT is a separate sparse-set
control. Its timings describe the vendored EnTT version.

Configure with `-DGE_ECS_BENCH_WIDE_DATA=ON` to increase DataComp from
8 to 128 bytes across every framework. The update still writes the same two
fields. The result metadata records the actual size.

## Pinned reference adapter

The optional source in `reference/LuminaChurn.cpp` uses the native registry,
component pools and views from Lumina commit
`2492f0149b7b88d0a352a1acda0049c8e580dd18`. In a disposable checkout of
that revision, use it as the MinimalHost entry point and place
`src/BenchCommon.h` beside it. Build MinimalHost as a Shipping program with
Tracy disabled. Its CSV columns are entity count, churn divisor, timed frame,
final health checksum and elapsed milliseconds. Compare the 8-byte layout
with the matching Release driver on the same host. The reference uses its
own runtime initialization and allocator.
