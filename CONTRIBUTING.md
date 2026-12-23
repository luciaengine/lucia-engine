# Contributing

This file is the short form of the rules every change to this repository follows, for people and for agents alike. `AGENTS.md` is the agents' entry point (how to build, test and land a change, and a map of the rest); the full working guidance for agents is `CLAUDE.md` at the repository root, with area conventions under `.claude/rules/`; the coding conventions are `CodingStyle.md`; the build is `BUILD.md`. When this file and `CLAUDE.md` disagree, `CLAUDE.md` wins.

## Everyone is welcome

Contributions can be code, bug reports, testing, documentation, art, or ideas. First-time contributors are welcome. Use an issue or Discord to discuss a larger change before implementing it.

AI-assisted contributions are welcome and follow the same review standards as any other contribution. Contributors are responsible for understanding, reviewing, and testing what they submit, and for having the right to contribute it under the project's license. Explain the change and its validation in the pull request; do not include restricted console material in prompts sent to unapproved services.

## Two repositories

- **The general engine repository** holds the public engine source, tests, shipped assets, packages, build system, user documentation, and general contributor and team workflow material. Keep maintained design documents, test maps, review guidance, follow-up briefs, and reusable agent scripts here alongside the code they support.
- **The private console repository** holds console-specific code and documentation restricted by platform agreements. Access is limited to authorized maintainers. Keep restricted SDK details, console build instructions, evidence, and reports there; never copy them into this repository or a public pull request.

General engine contributions are built, tested, and reviewed using this repository and its documented dependencies.

## Generated files and contribution evidence

Keep generated and temporary output out of Git: generated `.assetdb` files, build and test logs, hash lists, benchmark output, temporary screenshots and comparison images, per-review notes, scratch directories, and standalone test projects that are not part of the test suite.

Put validation results and review summaries in the pull request. Attach supporting screenshots, logs, and reports there, or keep them in an external evidence folder when they are only needed locally. Restricted console evidence stays in the private console repository.

Maintained documentation, design decisions, roadmaps, test maps, and reusable contributor tools belong in the general engine repository alongside the code they support.

## Documentation

- `docs/` is for users of the engine: how to use a feature, an authored format they write, or a concept they need to understand. Maintained development documentation — designs, decisions, investigations, test maps, and workflow guidance — belongs under `docs/development/` in this repository. Per-change review verdicts and generated measurements belong in the pull request or its attachments. Console-specific documentation stays in the private console repository. A code comment states the invariant, unit, convention or trap itself and may link the maintained document for context.
- New documentation is HTML: one canonical file per topic, undated filename, a changelog section, the repository's dark style (follow an existing canonical page in `docs/`). Existing Markdown stays Markdown when merely edited; the root files (`README.md`, `BUILD.md`, `CodingStyle.md`, `CLAUDE.md`, this file) are the exception by convention.
- A change to documented behaviour edits the canonical. A dated sibling file for "the same topic, another iteration" is a defect.
- No engine names (Unity, Unreal), third-party game titles, franchise names, or console/hardware brand names in user-facing strings, tooltips, enum display names, template metadata, comments, commit messages, or pull request bodies; describe mechanics and visual styles generically (e.g. "classic real-time strategy" or "16-bit pixel art"). Import features and hardware-mapping databases keep their proper names. User-facing text uses American spelling.

## Tests

- A test lives with the module it tests, registered under `BUILD_TESTING`, visible to `ctest -N -C <config>`, staged to run from the build output.
- Gate a change with its focused suites: the suites whose tests read or call the touched code (`BUILD.md`, *Tests*, says how to find them; use a maintained test map in this repository when available; a suite that only compiles a touched header is built, not run), each run whole in one process, with declared = ran + disabled reported and every skip named and justified. A filter that matches nothing is not a pass; an all-skips suite is not green. `AGENTS.md` (Test) has the full rule: steps, folds and the daily run of the full set.
- A behavioural claim needs a red control: revert the production change, keep the test, show it fails.
- Merge `origin/main` into the branch and build the merged tree before calling a change ready, unless main's delta cannot reach the branch (the `merge-main` skill's test). A clean textual merge does not mean the result compiles.
- Build every target that compiles a touched file (the focused suites' targets, and `Editor` or `Player` for an application source that no test target compiles, live check or not); never the whole tree. The gtest XML of each gate run goes into the change's evidence.

## Know what exists

The engine already has most of the vocabulary a change needs. Every subsystem is a module under `Engine/Modules/`; list that directory first (it is the full set; the layers below name only some of it), then `Engine/Include/` for engine-level services and `Apps/Editor/Include/` for the editor's shared pieces. Before writing math, noise, hashing, a container, a string or time utility, a drawing helper or a UI control, look in the module that owns the concept; the ones hit most often are `Engine/Modules/Mathematics`, `Engine/Modules/Types`, `Engine/Modules/Foundation`, `Engine/Modules/Platform`, `Engine/Modules/UI/Include/UI/Controls`, the gizmo API in `Apps/Editor/Include/SceneView/SceneViewGizmos.h`, and the inspector building blocks under `Apps/Editor/Include/UI/`. A second implementation of any of them is a defect. If the shared piece is missing or lacking, add it there first, in a commit of its own, then use it; it takes a pull request of its own when it changes what the other users of the piece get or when it is larger than the change that uses it.

Modules are layered: Foundation (`Logger`, `GenerationalVector`, `Types`), core services (`AssetCore`, `JobSystem`, `Memory`, `Platform`, `FileWatcher`, `Mathematics`), content (`AssetDatabase`, `AssetRuntime`, `Audio`, `Input`, `Text`), world (`ECS`, `Physics`, `PhysicsECS`, `Rendering`, `UI`, `Scheduler`), integration (`Scripting`, `Graph`, the VCS modules).

Code lives where its concept lives, as a named, reusable piece with one job: drawing in the gizmo API, noise in `Engine/Modules/Noise`, pickers in the UI controls, presentation in the inspector. A feature delivered as one large file of private helpers and local lambdas is reshaped before it merges.

## Pull requests

- Direction and behaviour come before correctness. Say whether the change is the right thing for the engine at all: the subsystem that owns the concept, the shape the design agreed, and what a user sees at the end. A change that follows its instructions to a bad end result is wrong, and the review says so; decline or defer is the owner's call.
- Every user-facing change is judged as a user meets it: the workflow, the number of steps, what the defaults do, what an error tells them, how the editor looks and feels. Editor UX that fights the user fails review even when the code is clean. For visible changes the author checks the recorded before and after captures and the authoring workflow.
- The author states the end-state judgement separately from the findings: "right change, right shape", or "works, wrong direction", with the reason.
- Maintainers and project teams record their own assessment, relevant platform effects and validation evidence before marking a pull request ready. Independent review, including visual review, is optional unless requested by the owner or required by repository rules. External contributions still receive maintainer review.
- Visual work ships with its evidence set captured at the final head, or at an earlier commit that no later change can reach: captures before and after, each with the build SHA, the full pose (camera position and orientation, field of view and viewport size), and authoring steps in the pull request. Use that evidence set for any additional review. A nit that needs new logic and has no effect that a user sees does not fold: it goes to the group issue of its subsystem (`AGENTS.md`, Land).
- One purpose per pull request and per commit, and the purpose complete. A purpose is one outcome that one sentence states and that a reviewer can check: a step of a feature, the fix of one defect, one refactor, or a defect batch (`AGENTS.md`, Land). Size follows the purpose: never split a purpose to keep a pull request small, never ship the thinnest commit that compiles, and never bundle a fix with a refactor that the fix does not need. `AGENTS.md` (Land) has the full rule: the boundaries where a pull request is split, and how small defects of one subsystem land together. Nothing unrelated rides along. The one exception is a contact fix: a small pre-existing defect in a file that the change's own commits edit is fixed in that change's pull request and listed in the body under "Fixed on contact" (`AGENTS.md`, Land).
- Opening a pull request certifies the contribution under the Developer Certificate of Origin 1.1 (the checkbox in the pull request template): the author has the right to submit it, keeps the copyright in it and licenses it under the repository's MIT licence. No per-commit sign-off line is needed; pull requests from outside the maintainers are squash-merged, so the merged commit carries the pull request and credits its author. A first contribution adds one line to `AUTHORS.md`; contributors keep the copyright in their contributions.
- Third-party code, shaders, or assets copied, ported, or directly adapted from external projects must use a license compatible with this repository's MIT license. Add the upstream source URL, copyright notice, and license text to `THIRD_PARTY_NOTICES.md` (or a package `Licenses/` file referenced from it), and note the provenance in directly adapted files. Clean-room original implementations written from scratch without copying external code, shaders, or assets do not require a `THIRD_PARTY_NOTICES.md` entry or provenance comment.
- The body explains the user's problem first, then the change, then the verification, then what is not verified. Retitle when the branch no longer does what the title says.
- Plain commits after review; never force-push a shared branch. No attribution lines or tool signatures in commits or bodies. Impersonal phrasing.
- No feature code in hubs (`EditorApplication`, `SettingsPanel`, `InspectorPanel`, `RenderServices`, `UIManager`, `core.css`). Extensible surfaces take registrations: settings through `EditorSettingsRegistry`, inspectors, post effects, dockables and search items through their registries.
- Few settings, high-quality defaults. A dial whose non-default values are all worse is deleted, not shipped.
- Reuse the engine's types: `GUID` or `StringId` for identity, the maths types, `Handle`, the job system, the event module. Every added function has a production caller in the same change; no compatibility shims, no dead code.
- No legacy by default: there are no users or released projects to preserve. For every API, saved format, and removal, update current callers and committed assets and delete the obsolete path. No backward compatibility, saved-data migrations, deprecated aliases, fallback readers, or legacy-only warnings and checks unless explicitly requested for a concrete consumer. Keep ordinary validation of supported data.
- Performance claims are measured in Release on a quiet machine against a rule stated before measuring.
- Editor UI is declared, not assembled: static layout in `.uxml`, style in the control's own `.css`, one selector per rule, no styling from C++, icons by class; inspectors compose `InspectorSection` and the shared field controls. No text below 12 px.
- Named functions over lambdas: a lambda is a short adapter handed to an API; anything longer, reused, or defined-then-called-once becomes a named function in the owning file.

### Landing a reviewed pull request

The `lucia-engine` GitHub account can use GitHub's squash merge. GitHub uses the signed-in account's identity for a squash, and the main branch requires the Lucia Engine author email. A maintainer who is authorized to push to main and use the project's commit identity can land from another GitHub account using a local squash.

In a maintainer checkout, run `git config --local core.hooksPath Tools/Git` to enable the main-branch identity check. If the checkout already uses another hooks directory, keep its hooks and arrange for its pre-push hook to call `Tools/Git/pre-push`.

1. Fetch `origin/main`. Confirm the pull request head and the tree verified during review. If main has advanced, follow the merge and verification rules in [AGENTS.md](AGENTS.md#test).
2. In an isolated worktree at current `origin/main`, squash the reviewed head and commit as Lucia Engine using the repository's approved author and committer identity. Use the pull request title followed by its number in parentheses, for example `Fix the export manifest (#123)`. Confirm the resulting tree matches the verified integration tree and the commit's parent is current `origin/main`.
3. Push the squash commit to `main` as a fast-forward. If main advances before the push, fetch and repeat from the new base. Once the commit is on main, close the pull request with a link to the landed commit. Close any linked issue the commit resolves if GitHub leaves it open.

### Importing an OpenEngine release

Follow [OpenEngine imports](docs/development/openengine-imports.mdx). Neither project has priority in a conflict: keep the better version or fix, whichever project wrote it, and say in the pull request which one stayed and why. Run `Tools/Scripts/check-openengine-import.py` in both modes before the import merges, and restore each Lucia change that the merge dropped.

## Platform and build

- Never resolve a runtime path back into the repository; stage the file and load it from the executable directory.
- Third-party changes are overlay ports under `cmake/ports/` (`cmake/macos-ports/` or `cmake/linux-ports/` for a change one platform alone needs) with a bumped port-version and no prose inside the hashed port directory (see `cmake/ports/README.md`).
- Web-only or compat paths are compiled out of the builds that do not need them; state the effect on the other platform.
- No platform-specific exceptions for hardware nobody on the team tests. Fix the cause.

## Commit messages

Every commit has a concise, imperative subject and a body separated by a blank line that says what changed and why. No subject-only commits. The body describes the final committed state, not the editing process; avoid "shortened", "changed from" or "now" unless the commit modifies behaviour that existed in its parent.
