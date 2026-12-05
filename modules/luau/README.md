# Luau module (initial VM foundation)

This module embeds the upstream Luau compiler and VM in Godot.

## Dependency

The upstream source is pinned as a git submodule at:

- Repository: https://github.com/luau-lang/luau
- Commit: `5d0e79e61d11ac01888802afabf2476d4e18a0f4`
- License: MIT (retain the upstream `LICENSE.txt` and attribution).

Initialize/update the dependency before configuring SCons:

```sh
git submodule update --init --recursive modules/luau/luau
```

Do not fetch an unpinned branch or download sources from SCons.

## Current scope

- Builds upstream Common, Ast, Compiler, and VM source as a built-in Godot module.
- Exposes a minimal `LuauVM` RefCounted class with source execution and error retrieval.
- Uses Luau bytecode compilation followed by VM loading/execution.
- Does not require JIT/native code generation.
- VM state uses Luau's standard allocator and standard libraries with the safe environment enabled.

## Not implemented yet

This is not yet a full Godot scripting language. In particular, it does not yet implement `ScriptLanguage`, `Script`, or `ScriptInstance`; does not bind Node/SceneTree APIs; and does not provide Attach Script integration, editor syntax services, debugger integration, resource loading, or Android export-plugin handling. Those are subsequent milestones.

The module must be compiled and tested on each target ABI before claiming Android support. Luau bytecode is version-specific; exported bytecode must be regenerated when the embedded Luau version changes.
