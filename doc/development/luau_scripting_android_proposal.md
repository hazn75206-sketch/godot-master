# Luau Scripting Language for Godot Android — Implementation Proposal

## Status

Proposal / architecture review only. This document does not add a runtime, register a language, or change engine behavior. The next implementation PR must be based on the review of this plan.

## Goal

Add Luau as an optional second scripting language in this Godot 4.8-dev fork while keeping the engine in C++ and preserving GDScript unchanged.

A developer must be able to select **Luau** from **Attach Script** in the editor. A `.luau` script must attach to a Node, access the supported Godot API, execute in the editor's running project, and continue to execute in exported Android games.

## Non-goals for the first implementation

- Replacing GDScript or changing existing `.gd` behavior.
- Rewriting Godot's C++ engine.
- Adding LuaJIT or relying on runtime JIT code generation.
- Claiming complete parity with GDScript on day one.
- Allowing unrestricted access to native APIs from untrusted scripts.
- Implementing every debugger, language-server, and refactoring feature in the MVP.

## Proposed runtime

Use the upstream **Luau** VM and compiler, embedded as a native C++ dependency in a built-in Godot module (proposed module name: `luau`).

The first Android implementation should use Luau's bytecode VM/interpreter path, not JIT. This avoids depending on executable-memory/JIT behavior on Android and keeps the runtime model predictable across supported ABIs.

### Development and export flow

1. In the editor, developers edit ordinary UTF-8 `.luau` source files.
2. During development, the module compiles source with the Luau compiler API and loads the resulting bytecode into the VM. Cache compiled output by source hash and Luau bytecode version.
3. During Android export, compile project Luau sources for the exact Luau runtime version bundled in the export template and package the bytecode plus required script metadata.
4. The exported game loads bytecode using the bundled Luau VM. It must not need a separate compiler installation or network access.
5. Keep an explicit development/debug export mode if source files are needed for stack traces or live reload. Release export should be able to omit source when configured.

Bytecode is version-sensitive. The exporter must reject or rebuild stale bytecode when the bundled Luau version changes. Do not promise bytecode compatibility across arbitrary Luau versions.

## Godot integration points

The existing engine exposes the language registration contract in `core/object/script_language.h`:

- `ScriptServer::register_language()` / `unregister_language()`
- `ScriptLanguage`
- `Script`
- `ScriptInstance`
- `EditorLanguage` when `TOOLS_ENABLED` is enabled

Implement these pieces in the new module:

### 1. Language and resource types

- `LuauLanguage : ScriptLanguage`
- `LuauScript : Script`
- `LuauScriptInstance : ScriptInstance`
- Luau resource loader/saver for `.luau`
- Register/unregister the language at the correct module initialization levels.
- Return a stable language name and `.luau` extension so Attach Script and ScriptServer can discover it.
- Supply a useful default Node script template.

### 2. Godot object bridge

Create a deliberately small, documented first API surface:

- Node lifecycle callbacks: `_init`, `_ready`, `_process`, `_physics_process`, and `_exit_tree`.
- Node path/child access and safe Object references.
- Variant-compatible values: nil, booleans, numbers, strings, vectors, colors, arrays, dictionaries, and supported object references.
- Method calls, properties, signals, and Callable integration where safe.
- Error conversion from Luau errors to Godot errors with script path and line information.

Do not expose raw C++ pointers or unrestricted ClassDB reflection to the VM. Use checked handles and explicit bindings. Define behavior for freed Objects, reloaded scripts, re-entrant calls, and VM shutdown.

### 3. Editor integration

- Make Luau appear in **Attach Script** and the script language selector.
- Provide `EditorLanguage` support for syntax highlighting, comment/string delimiters, reserved words, indentation, and function templates.
- Open `.luau` files in the existing Script Editor.
- Provide basic diagnostics with file, line, and column.
- Add autocomplete only after the API binding metadata is stable.
- Add debugger breakpoints, stack inspection, locals, and profiling as a separate milestone; do not report debugger support until it is functional.

### 4. Build and Android export

- Add a built-in module directory and SCons `SCsub`.
- Pin an upstream Luau revision and document its license and update procedure.
- Build the required Luau VM/compiler sources for Android ABIs supported by this fork.
- Ensure the editor build contains the compiler and VM so scripts can be edited and run on-device.
- Ensure release export templates contain the VM and only the compiler components actually required by the chosen export workflow.
- Verify APK/AAB packaging, resource paths, script encryption settings if applicable, and clean install behavior.
- Keep desktop builds working; Android must not be the only supported platform.

## Proposed milestones / pull requests

### PR 0 — This proposal
- Documentation only.
- Open for review by the repository's OpenCode agent before runtime code is written.

### PR 1 — Module and VM foundation
- Vendor/pin Luau.
- Add SCons integration and platform build guards.
- Add VM lifecycle, allocator limits, error reporting, and unit tests.
- No Attach Script claim yet unless the language/resource skeleton is genuinely usable.

### PR 2 — Script resource and Node execution
- Implement `LuauScript` and `LuauScriptInstance`.
- Register the language and `.luau` resource type.
- Implement the initial Node lifecycle API.
- Add headless runtime tests.

### PR 3 — Editor workflow
- Add Attach Script entry, templates, script editor opening, syntax highlighting, and diagnostics.
- Test creating, saving, reopening, and attaching `.luau` scripts in the Android editor.

### PR 4 — Export pipeline
- Compile/package Luau bytecode during export.
- Include the VM in Android templates.
- Test exported APKs on ARM64 and any other ABI this fork officially supports.

### PR 5 — Debugger, profiler, and hardening
- Breakpoints, stack traces, locals, script profiler, reload behavior.
- Sandboxing, instruction/time budgets where practical, memory limits, and hostile-input tests.
- Performance comparison against equivalent GDScript workloads.

## Performance and safety requirements

- Benchmark on real Android hardware; do not assume Luau is automatically faster than GDScript.
- Measure VM execution time, C++/Luau bridge call count, allocations, memory use, startup time, and frame-time spikes.
- Avoid per-frame conversion of large Variant trees.
- Cache compiled bytecode and binding metadata.
- Use a bounded allocator and clear VM ownership/lifetime rules.
- Do not execute arbitrary bytecode from untrusted sources without validation and sandbox limits.
- Do not expose filesystem, process, network, or native-library APIs by default. Any such capability must be an explicit opt-in API.
- Keep engine physics, rendering, audio, and other performance-critical subsystems in native Godot C++.

## Acceptance criteria

The feature is not complete until all of the following are demonstrated:

1. Existing GDScript projects still load and run unchanged.
2. Luau appears in Attach Script in the Android editor build.
3. A Luau script can attach to a Node and receive the documented lifecycle callbacks.
4. The script can safely read/write supported Node properties and call documented methods.
5. A project with Luau scripts exports to an Android APK/AAB.
6. The exported game runs those scripts offline with no external runtime installation.
7. Script errors identify the source file and line.
8. Repeated scene changes, script reloads, and Object destruction do not leak or use stale references.
9. CI/build checks cover at least the supported Android ABI and a desktop editor build.
10. A benchmark report compares equivalent GDScript and Luau workloads on the same device and build configuration.

## Review questions for the OpenCode agent

Before implementation, inspect this fork's exact Godot revision and report:

- The exact `ScriptLanguage`, `Script`, `ScriptInstance`, and `EditorLanguage` virtual methods that must be implemented in this revision.
- The current script resource loader/saver registration path.
- The exact Attach Script language discovery path in this editor revision.
- The correct module initialization level and SCons registration pattern.
- Luau upstream source files and license requirements for static Android builds.
- Android ABIs, NDK/API level, and export-template constraints in this fork.
- Any conflicts with the existing MCP and File Manager modules/branches.
- A minimal, buildable PR 1 scope and its test commands.

The agent should flag incorrect assumptions and propose corrections before implementation. Do not merge this proposal or any later implementation PR automatically.


## Repository audit against `mcp-log-tools-shot` (2026-12-05)

The proposal was checked against the actual source tree at the PR base revision. These are confirmed integration facts, not assumptions:

1. **Language registration is centralized in the core scripting API.** The declarations are in `core/object/script_language.h`. `ScriptServer` owns the language registry and exposes `register_language()`, `unregister_language()`, and `get_language_for_extension()`. A Luau module must implement the abstract contracts declared by this exact header, not copy signatures from another Godot version.
2. **The Attach Script dialog enumerates registered languages.** `editor/script/script_create_dialog.cpp` iterates `ScriptServer::get_language_count()` and reads each language's `get_type()` to populate language choices. Therefore a correctly registered `LuauLanguage` is the primary discovery mechanism; a hard-coded Attach Script menu entry should not be necessary. The create-dialog path still needs to be tested for extension, icon, template, and built-in-script behavior.
3. **GDScript provides the closest in-tree implementation pattern.** `modules/gdscript/register_types.cpp` registers its `ScriptLanguage`, Resource loader/saver, editor language, syntax highlighter, and export plugin at distinct module initialization levels. Luau should mirror the lifecycle pattern but must not copy GDScript-specific implementation details.
4. **Built-in modules are discovered by SCons.** `modules/SCsub` iterates the detected module list and invokes each module's `SCsub`; `modules/gdscript/config.py` and `modules/gdscript/SCsub` are the concrete configuration/build examples. A new `modules/luau/config.py` and `SCsub` are required, with a pinned upstream source dependency.
5. **Android architecture support is explicit.** This fork's `platform/android/detect.py` validates `arm32`, `arm64`, `x86_32`, and `x86_64`, and currently enforces Android API 24 as the minimum target. The Luau dependency must compile for every ABI the fork elects to ship; do not advertise ABI support until the module has built and run on it.
6. **The current GDScript export behavior is module-owned.** GDScript installs an `EditorExportPlugin` from its editor initialization callback and converts `.gd` source to `.gdc` according to the selected script export mode. Luau needs its own export plugin and versioned bytecode metadata; it must not modify GDScript's export path.

### Corrected implementation sequence

The smallest responsible first code PR is **VM/build foundation only**:

- Pin a specific upstream Luau commit and include the upstream license/notice.
- Add a built-in `modules/luau` module with SCons detection and source integration.
- Build the VM/compiler library for the desktop editor and Android ABIs supported by CI.
- Add a small C++ wrapper for VM creation/destruction, bounded allocator ownership, source compilation, bytecode loading, and error conversion.
- Add native unit tests for compile/execute/error/allocator behavior.
- Keep `ScriptServer` registration, Attach Script, Node lifecycle, and export integration out of this first PR until the VM foundation builds cleanly.

**Important dependency decision:** do not rely on an unpinned network download during SCons builds. The Luau source revision must be vendored or pinned as a reproducible submodule/subtree, and ordinary offline builds must use the checked-out source.

### Audit limitations / items still requiring implementation-time verification

- The full pure-virtual method surface of `ScriptLanguage`, `Script`, and `ScriptInstance` must be enumerated from the exact checked-out header when implementing the language classes.
- The exact `EditorLanguage` interface and syntax-highlighter registration should be verified against the editor headers in this branch before coding.
- This source audit did not run SCons, compile a desktop binary, compile Android templates, or execute Luau. No build or runtime support is claimed.


## Upstream Luau dependency check

A candidate upstream revision was inspected on 2026-12-05:

- Repository: `luau-lang/luau`
- Candidate commit: `5d0e79e61d11ac01888802afabf2476d4e18a0f4`
- Upstream license: MIT (`LICENSE.txt`, Roblox Corporation and Lua.org/PUC-Rio notices).
- Upstream CMake defines separate static targets including `Luau.VM`, `Luau.Compiler`, `Luau.Ast`, and offline analysis/code-generation components.
- The runtime-only build should link only the required runtime pieces; do not ship Luau's CLI, analysis/type-checker, REPL, or test executables in Android game templates unless a separately justified editor feature needs them.

This commit is a **candidate pin for review**, not yet vendored into this repository. Before adopting it, confirm its release stability, source list, license notices, and ABI build behavior. The SCons integration must compile the selected source set directly or use a deterministic cross-build integration; it must not download arbitrary `master` during a normal build.
