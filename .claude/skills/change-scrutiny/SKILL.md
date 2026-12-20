---
name: change-scrutiny
description: The pass every change runs on itself before its pull request opens — reuse (the engine's types, containers, utilities, controls, the job system), placement (the owner file and module), names, the public surface (whether a symbol should exist, be public, or be an existing API changed instead), the style pass (the whole of CodingStyle.md read against the diff), and the UI/UX pass (whether a user understands and can operate every surface the change adds or alters). Produces the "Reuse and surface" table the pull request body carries. Use after the code compiles and the suites are green, before `gh pr create`; use again at every fold that adds a symbol, a file or a user-facing surface.
---

# Change scrutiny

A change is reviewed twice: once by its author with this pass, once by the reviewer with the review rules. The author's pass is the cheaper one, so it runs first and its table goes into the pull request body under "Reuse and surface". The rules it enforces are `CodingStyle.md` (all of it: the Mathematics Types, Existing First and Public Surface sections carry the reuse and surface questions, section 5 below walks the rest) and `CLAUDE.md`'s engineering values, with section 6 asking whether a user understands what the change shows them; this skill is the method, not a second rule set.

## 1. Inventory the change

Choose the actual pull request target. For an open pull request get its branch with `gh pr view --json baseRefName --jq .baseRefName`. Before opening one, use the planned target, including a feature branch for a slice. Fetch the target from its remote and set `base` to that remote-tracking ref. Verify the checked-out head and run from the repository root.

| Scope | Inventory and diff | Scanner option |
|---|---|---|
| Local author pass | `git diff "$(git merge-base "$base" HEAD)"` and `git ls-files --others --exclude-standard` | default |
| Proposed commit | `git diff --cached "$(git merge-base "$base" HEAD)"` | `--staged` |
| Pull request | `git diff "$base"...HEAD` | `--committed` |

Add `--stat` for the file overview. Read new untracked files separately in the local pass. If local edits mask staged edits, check the index before committing. A pull request review uses the committed scope at the verified head.

From the selected inventory and diff, list:

- every file added, with its owner (the module and the class it holds);
- every type, function, constant and setting added or made public (a symbol in a public include folder, a `public:` member, a `*ScriptApi.h` declaration, a setting registered, a component field reflected);
- every piece of behavior written from scratch (a loop over strings, a container, a math expression, a thread, a drawing routine, a UI assembly, a hash);
- every surface a user sees or operates that the change adds or alters, in the editor or the Player: a panel, an inspector section, a setting, a dialog, a menu, a notice, a control, a line of user-facing text.

## 2. Reuse: for each piece written from scratch, find the engine's piece

Search before concluding it does not exist; the search is the evidence, named in the table.

| What the change does | Where the engine already does it |
|---|---|
| a position, direction, scale, color, quaternion, matrix, bounding box | `Engine/Modules/Mathematics` (`Vector2/3/4`, `Quaternion`, `Matrix4x4`, `Geometry.h`), `Types/Color.h` (`Color`, `ColorLinear`) |
| lerp, clamp to 0..1, smoothstep, remap, easing, noise | `Mathematics/Interpolation.h` (`Lerp`, `Clamp01`, `SmoothStep`), `Mathematics`, `Noise` |
| split, trim, join, case fold, prefix tests, number and byte formatting, parsing, path joining | `Types/StringUtils.h`, `Types/FormatNumber.h`, `Types/ParseNumber.h`, `Types/PathUtils.h`, `Types/NearestName.h` |
| a map, a set, a handle table, a view over a run, a hash | `Types/FlatMap.h` (and `FlatSet` when it lands), `Foundation/GenerationalVector`, `std::span`, `Types/Fnv1a.h` |
| parallel or deferred work, a worker, a poll, a future | `Engine/Modules/JobSystem` (a job, a batch, a continuation; a pool build like `HeightFieldShapeBuilder`) |
| a log line | `Logger` |
| a pool or arena, a frame allocator | `Engine/Modules/Memory` |
| a render pass, a GPU resource, a barrier | the render graph (`Engine/Source/Engine/Rendering` nodes; the pass declares its resources) |
| a drawn handle, a gizmo, a line in the Scene View | `Apps/Editor/Include/SceneView/SceneViewGizmos.h` |
| an inspector row, a section, a property editor | `Apps/Editor/Include/UI/InspectorSection.h`, the inspector registry |
| a control | `Engine/Modules/UI/Include/UI/Controls`, the module's own `UI/Controls` folder |
| a settings page, a post effect, a dockable, a search item | the registries (`Editor::EditorSettingsRegistry` and the others) |

The search: `ls Engine/Modules/`, then `grep -rn "<verb or noun>" Engine/Modules/<Candidate>/Include` for the function, and the test map for the suite that covers it. A piece that exists is used; a piece that exists but lacks a function is extended in its own file, in its own commit, then used; a piece that does not exist is added beside its siblings, never beside the caller.

## 3. Placement and names

- One class per file, named for the class; a free function in its module's utility header beside its kin, never a header of its own; nothing new in a hub (`EditorApplication`, `EditorContext`, `SettingsPanel`, `InspectorPanel`, `HierarchyPanel`, `SceneViewPanel`, `RenderServices`, `UIManager`, `UIElement`, `core.css`).
- The file lives with its owner: the module that owns the concept, under the folder its siblings use (`UI/Controls`, `UI/Inspectors`, `Systems`, `Shaders/<Area>`), and inside the feature's own folder when the feature has more than one file (`Panels/ProjectPicker/`, not loose in `Panels/`); a change that adds a second file to a feature creates the folder and moves the first file with it. The table names the folder of every added file.
- Names say what the thing does for the caller, in full words, PascalCase for types and functions, `m_PascalCase` for private members, `kPascalCase` for constants; a name that needs a comment to be understood is the wrong name.

## 4. The public surface, one question set per symbol

Ask these of every symbol the inventory marked public, and write the answer in the table:

1. **Who needs it, outside the module, today?** Name the caller in this change. No caller: the symbol is private, or deleted. "A future caller" is no caller.
2. **Does an existing API already carry this?** A sibling that does nearly the same thing is changed to do this thing, with its callers; a twin (an immediate, fast, asynchronous or overloaded version) is not added.
3. **Is a new symbol the right end state, or does a refactor remove the need?** When the need comes from a shape that is wrong (a flag threaded through, a special case, a pass-through), the shape is fixed instead.
4. **Is it a game-facing API?** Then it ships with its user documentation and a test, judged by what a game developer needs, not by who calls it inside the engine.
5. **Is the name the caller's word for it?** The verb for a function, the noun for a type; the engine's own terms where it has one.
6. **What is its narrowest reach?** Private by default; a `.cpp`-local or an internal header before a public include; a public include only for the consumer named in question 1.

A public symbol is a promise the engine keeps for every future caller; the smallest promise that serves the named caller is the right one.

## 5. Style and evidence

Read all of [CodingStyle.md](../../../CodingStyle.md) against the diff. Use it as the single source for style rules. Check the surrounding functions and include blocks, including the guide's migration requirements. Apply the licensing and contact-fix rules in `AGENTS.md`.

Run one scan with the scope from section 1. For a pull request run

```sh
python3 -I Tools/CleanupGate/scrutiny.py "$base" --committed
```

The scanner lists added lines worth checking for short names, raw arrays, include order, threads, reference captures, vague TODOs and history comments. Review each candidate in context. A successful exit means the scan ran. Zero candidates still requires the style review. Keep raw output in the evidence folder. Report the scope, files checked, fixes and justified exceptions in the **Style pass** line under section 8.

On a fold, compare the last verified head with the new head and recheck changed code and affected callers. Reuse a recorded scan only when the committed diff, scanner and rule inputs are identical. Record the base, head and evidence location. Rerun after local edits or when equivalence is uncertain. Reviewers independently check the diff and the author's claims. They may use matching scan output. Keep the build, test and capture requirements in `AGENTS.md`, including its rules for citing earlier green runs.

## 6. The UI/UX pass: every surface a user sees or operates

Review the task a person needs to complete on each changed surface. Use the running isolated editor or Player, or its recorded captures. Group answers for surfaces with the same interaction and evidence. Name the surfaces covered and record differences in focus, layout, state or behavior separately. Each required state still needs evidence. Link a shared capture once when it clearly shows several surfaces.

- **First use.** Check that labels, units, range and feedback make sense without an explanation. A person should be able to find the action and understand what changed.
- **Control choice.** Choose for the task, number of options, space and input methods. A dropdown works for many presets. A visible swatch strip can make comparison faster. Consider search for long lists and numeric entry for precise adjustments. Check keyboard access, focus visibility and navigation where applicable.
- **Defaults.** Use a sensible default. Keep an option when a specific workflow benefits, including accessibility, recovery, diagnostics or infrequent expert work. Put specialized options where they are discoverable without crowding the common path. Remove settings that offer no useful tradeoff.
- **Interaction.** Check the actions the surface supports, including selection, feedback, cancel, undo and recovery from errors. Check long content and constrained layouts where relevant. Report an actual missing action or risk instead of requiring a menu, shortcut or tooltip on every element.
- **Consistency and improvement.** Reuse the design system and shared controls under `CodingStyle.md` and `.claude/rules/editor-ui.md`. A familiar convention is a starting point. For a different interaction, name the limitation and show the result on the same task, such as fewer steps, clearer focus or less clipping. A reviewer raising an objection should identify a user impact or an applicable requirement. Preference alone does not block a design.
- **Prototypes.** Explore alternatives in an isolated prototype. Before landing, remove experimental copies and implement the chosen behavior through the owning module. Extend an existing control when possible. A genuinely new interaction may warrant a new reusable control. Verify existing callers when shared behavior changes.
- **Shown, not described.** A capture of each changed surface at rest and in use (the menu open, the notice visible, the long item selected), with the pose or state on the record line, taken against the Editor UI section of `docs/development/evidence-checklist.mdx`. The visual critics judge the captures for intuitiveness and look, not only for pixels. A surface the owner asked for is shown to her before it merges.
- **Text.** American spelling, plain words, no other engine's names, and the thing as it is now.

Resolve defects before opening the pull request. In the **UI/UX pass** line, summarize the tasks checked, link evidence and identify any limitations. For example, “Four material panels share the preset selector. Keyboard selection and undo checked in all four. The narrow inspector has a separate overflow capture.” When nothing visible changes, write `UI/UX pass: no user-facing surface`. Reviewers independently verify these claims and flag missing evidence.

## 7. Duplicates and the gate

- A second implementation of anything the engine has is a defect, in this change or found beside it: the change uses the one piece, or extends it, or says in the table why it could not (the piece is wrong) and reports the piece as a line of the group issue of its subsystem, or as an issue of its own when the defect is verified (`AGENTS.md`, Land).
- Where the cleanup gate test exists (`CleanupGateTests`, `Tools/CleanupGate/`), run it; a count above the baseline is this change's to fix before the pull request opens.

## 8. The table in the pull request body

```
## Reuse and surface
| Added | Kind | Engine piece used or why not | Public? Caller outside the module | Verdict |
|---|---|---|---|---|
| Foo::Bar() | function | Types/StringUtils.h TrimWhitespace | no (module-internal) | kept |
| BazCurve | type | Mathematics/Interpolation.h lacked Wrap: extended there (commit …) | yes: the Day Cycle window | kept, documented, tested |
| float heights[16] | field | boundary: the GPU upload struct pins its layout (comment names it) | no | kept, allowlisted |
```

A change with nothing public and nothing written from scratch says so in one line, followed by the style pass line and the UI/UX pass line. A reviewer reads this table first; a table that lies is a finding at the top of the review.
