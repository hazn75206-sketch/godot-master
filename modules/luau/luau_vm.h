/**************************************************************************/
/*  luau_vm.h                                                             */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/variant.h"

struct lua_State;

/**
 * Owner for an embedded Luau VM.
 *
 * The VM can compile and execute source and invoke global callbacks. Godot
 * Object/Node bindings and ScriptLanguage integration are implemented by the
 * higher-level Luau script runtime.
 */
class LuauVM : public RefCounted {
    GDCLASS(LuauVM, RefCounted);

    lua_State *state = nullptr;
    String last_error;

    Error _call_function(const String &p_function_name, bool p_has_number_argument, double p_number_argument);

protected:
    static void _bind_methods();

public:
    LuauVM();
    ~LuauVM();

    Error execute_source(const String &p_source);
    Error call_function(const String &p_function_name);
    Error call_function_with_number(const String &p_function_name, double p_argument);
    String get_last_error() const;
    void reset();
};
