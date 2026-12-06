# Luau scripting module

This module embeds the upstream Luau compiler and VM and registers **Luau** as a second Godot script language. GDScript remains unchanged and available.

## Dependency

- Upstream: https://github.com/luau-lang/luau
- Pinned commit: `5d0e79e61d11ac01888802afabf2476d4e18a0f4`
- License: MIT. Keep upstream license and attribution.

Initialize the dependency before building:

```sh
git submodule update --init --recursive modules/luau/luau
```

SCons does not download unpinned sources.

## Current integration

- `.luau` script resource loading and saving.
- Luau appears as a script language through ScriptServer and can be selected in script creation.
- Script validation compiles source with Luau.
- Script instances execute source and dispatch Node lifecycle callbacks: `_enter_tree`, `_ready`, `_process(delta)`, `_physics_process(delta)`, and `_exit_tree`.
- The script receives `self` (also aliased as `node`) with a starting Node API: `get_name()`, `queue_free()`, `is_inside_tree()`, `set_process(bool)`, `set_physics_process(bool)`, `get_child_count()`, `get(property)`, `set(property, value)`, and `call(method, ...)`.
- Node3D helpers: `rotate_y(angle)`, `set_position(x, y, z)`, and `get_position()`.
- Add `--!base Node2D` (or another Node-derived class) at the top of a script so Attach Script uses the right base type.
- Unsafe Luau libraries (`os`, `io`, `debug`, `package`) are not exposed; safe libraries are sandboxed read-only.
- Luau VM/compiler are included in Android editor and runtime module builds.

## Example

```lua
--!strict
--!base Node2D

function _ready()
    print("Luau attached to " .. self:get_name())
    self:set("rotation", 0.5)
end

function _process(delta: number)
    -- Runs every process frame.
end
```

## Current limitations

This is an initial usable integration, not feature parity with GDScript. The Godot API binding is still small. Script properties/exports, script-defined signals, inheritance, node proxy lifetime guarantees, syntax highlighting/autocomplete, debugger stack integration, and bytecode export optimization are not implemented yet. Scripts are stored as source text and compiled by the embedded Luau compiler at runtime.

Luau is not fully compatible with standard Lua 5.4. Use Luau syntax and libraries.
