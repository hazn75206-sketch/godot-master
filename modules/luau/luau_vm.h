/**************************************************************************/
/*  luau_vm.h                                                             */
/**************************************************************************/

#pragma once

#include "core/object/ref_counted.h"
#include "core/variant/variant.h"

struct lua_State;
class Node;

class LuauVM : public RefCounted {
	GDCLASS(LuauVM, RefCounted);

	lua_State *state = nullptr;
	String last_error;
	Vector<Ref<RefCounted>> retained_objects;

	Error _call_function(const String &p_function_name, bool p_has_number_argument, double p_number_argument);

protected:
	static void _bind_methods();

public:
	LuauVM();
	~LuauVM();

	void bind_node(Node *p_node);
	Error validate_source(const String &p_source);
	Error execute_source(const String &p_source, const String &p_chunk_name = "godot_chunk");
	Error call_function(const String &p_function_name);
	Error call_function_with_args(const String &p_function_name, const Vector<Variant> &p_args, Variant *r_ret = nullptr);
	Error call_function_with_number(const String &p_function_name, double p_argument);
	String get_last_error() const;
	void retain_object(Object *p_object);
	Error get_global(const StringName &p_name, Variant *r_value) const;
	Error set_global(const StringName &p_name, const Variant &p_value);
	List<StringName> get_global_names() const;
	void bind_autoloads();
	void reset();
};
