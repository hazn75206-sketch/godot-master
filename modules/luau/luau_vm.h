/**************************************************************************/
/*  luau_vm.h                                                             */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/variant.h"

struct lua_State;

/**
 * Small owner for an embedded Luau VM.
 *
 * This is deliberately only the VM foundation. It does not yet expose Godot
 * Objects/Nodes to scripts and is not registered as a ScriptLanguage.
 */
class LuauVM : public RefCounted {
    GDCLASS(LuauVM, RefCounted);

    lua_State *state = nullptr;
    String last_error;

protected:
    static void _bind_methods();

public:
    LuauVM();
    ~LuauVM();

    Error execute_source(const String &p_source);
    Error call_function(const String &p_function_name);
    String get_last_error() const;
    void reset();
};
