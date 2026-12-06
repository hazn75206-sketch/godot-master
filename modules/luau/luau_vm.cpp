/**************************************************************************/
/*  luau_vm.cpp                                                           */
/**************************************************************************/

#include "luau_vm.h"

#include "core/object/class_db.h"
#include "core/string/ustring.h"
#include "scene/main/node.h"
#include "scene/3d/node_3d.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <cstdlib>
#include <cstring>


static Node *_get_bound_node(lua_State *p_state) {
	return static_cast<Node *>(lua_touserdata(p_state, lua_upvalueindex(1)));
}

static int _luau_node_get_name(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	if (!node) { lua_pushnil(p_state); return 1; }
	CharString value = String(node->get_name()).utf8();
	lua_pushlstring(p_state, value.get_data(), value.length());
	return 1;
}

static int _luau_node_queue_free(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	if (node) node->queue_free();
	return 0;
}

static int _luau_node_is_inside_tree(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	lua_pushboolean(p_state, node && node->is_inside_tree());
	return 1;
}

static int _luau_node_set_process(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	if (node) node->set_process(lua_toboolean(p_state, 2) != 0);
	return 0;
}

static int _luau_node_set_physics_process(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	if (node) node->set_physics_process(lua_toboolean(p_state, 2) != 0);
	return 0;
}

static int _luau_node_get_child_count(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	lua_pushinteger(p_state, node ? node->get_child_count() : 0);
	return 1;
}


static int _luau_node3d_rotate_y(lua_State *p_state) {
	Node3D *node = Object::cast_to<Node3D>(_get_bound_node(p_state));
	if (node) node->rotate_y((real_t)lua_tonumber(p_state, 2));
	return 0;
}

static int _luau_node3d_set_position(lua_State *p_state) {
	Node3D *node = Object::cast_to<Node3D>(_get_bound_node(p_state));
	if (node) node->set_position(Vector3((real_t)lua_tonumber(p_state, 2), (real_t)lua_tonumber(p_state, 3), (real_t)lua_tonumber(p_state, 4)));
	return 0;
}

static int _luau_node3d_get_position(lua_State *p_state) {
	Node3D *node = Object::cast_to<Node3D>(_get_bound_node(p_state));
	if (!node) { lua_pushnil(p_state); return 1; }
	Vector3 position = node->get_position();
	lua_newtable(p_state);
	lua_pushnumber(p_state, position.x); lua_setfield(p_state, -2, "x");
	lua_pushnumber(p_state, position.y); lua_setfield(p_state, -2, "y");
	lua_pushnumber(p_state, position.z); lua_setfield(p_state, -2, "z");
	return 1;
}

void LuauVM::bind_node(Node *p_node) {
	if (!state || !p_node) return;
	lua_newtable(state);
	struct Binding { const char *name; lua_CFunction function; };
	const Binding bindings[] = {
		{ "get_name", _luau_node_get_name },
		{ "queue_free", _luau_node_queue_free },
		{ "is_inside_tree", _luau_node_is_inside_tree },
		{ "set_process", _luau_node_set_process },
		{ "set_physics_process", _luau_node_set_physics_process },
		{ "get_child_count", _luau_node_get_child_count },
		{ "rotate_y", _luau_node3d_rotate_y },
		{ "set_position", _luau_node3d_set_position },
		{ "get_position", _luau_node3d_get_position },
	};
	for (const Binding &binding : bindings) {
		lua_pushlightuserdata(state, p_node);
		lua_pushcclosure(state, binding.function, binding.name, 1);
		lua_setfield(state, -2, binding.name);
	}
	lua_setreadonly(state, -1, true);
	lua_setreadonly(state, LUA_GLOBALSINDEX, false);
	lua_pushvalue(state, -1);
	lua_setglobal(state, "self");
	lua_setglobal(state, "node");
	// Keep the global environment writable so script chunks can declare callbacks.
}


LuauVM::LuauVM() {
	state = luaL_newstate();
	if (state) {
		luaL_openlibs(state);
	} else {
		last_error = "Unable to create Luau VM state.";
	}
}

LuauVM::~LuauVM() {
	reset();
}

void LuauVM::_bind_methods() {
	ClassDB::bind_method(D_METHOD("validate_source", "source"), &LuauVM::validate_source);
	ClassDB::bind_method(D_METHOD("execute_source", "source"), &LuauVM::execute_source);
	ClassDB::bind_method(D_METHOD("call_function", "function_name"), &LuauVM::call_function);
	ClassDB::bind_method(D_METHOD("call_function_with_number", "function_name", "argument"), &LuauVM::call_function_with_number);
	ClassDB::bind_method(D_METHOD("get_last_error"), &LuauVM::get_last_error);
	ClassDB::bind_method(D_METHOD("reset"), &LuauVM::reset);
}

Error LuauVM::validate_source(const String &p_source) {
	last_error = String();
	CharString source_utf8 = p_source.utf8();
	size_t bytecode_size = 0;
	char *bytecode = luau_compile(source_utf8.get_data(), source_utf8.length(), nullptr, &bytecode_size);
	if (!bytecode || bytecode_size == 0) {
		if (bytecode) free(bytecode);
		last_error = "Luau compiler returned empty bytecode.";
		return ERR_COMPILATION_FAILED;
	}
	if (bytecode[0] == 0) {
		last_error = String::utf8(bytecode + 1);
		free(bytecode);
		return ERR_PARSE_ERROR;
	}
	free(bytecode);
	return OK;
}

Error LuauVM::execute_source(const String &p_source) {
	last_error = String();
	if (!state) {
		last_error = "Luau VM is not initialized.";
		return ERR_UNAVAILABLE;
	}
	CharString source_utf8 = p_source.utf8();
	size_t bytecode_size = 0;
	char *bytecode = luau_compile(source_utf8.get_data(), source_utf8.length(), nullptr, &bytecode_size);
	if (!bytecode || bytecode_size == 0) {
		if (bytecode) free(bytecode);
		last_error = "Luau compiler returned empty bytecode.";
		return ERR_COMPILATION_FAILED;
	}
	const int load_result = luau_load(state, "godot_chunk", bytecode, bytecode_size, 0);
	free(bytecode);
	if (load_result != 0) {
		size_t error_length = 0;
		const char *error_text = lua_tolstring(state, -1, &error_length);
		last_error = error_text ? String::utf8(error_text, error_length) : String("Luau bytecode load failed.");
		lua_pop(state, 1);
		return ERR_PARSE_ERROR;
	}
	const int call_result = lua_pcall(state, 0, 0, 0);
	if (call_result != 0) {
		size_t error_length = 0;
		const char *error_text = lua_tolstring(state, -1, &error_length);
		last_error = error_text ? String::utf8(error_text, error_length) : String("Luau runtime error.");
		lua_pop(state, 1);
		return ERR_SCRIPT_FAILED;
	}
	return OK;
}

Error LuauVM::_call_function(const String &p_function_name, bool p_has_number_argument, double p_number_argument) {
	last_error = String();
	if (!state) {
		last_error = "Luau VM is not initialized.";
		return ERR_UNAVAILABLE;
	}
	CharString function_name = p_function_name.utf8();
	lua_getglobal(state, function_name.get_data());
	if (!lua_isfunction(state, -1)) {
		lua_pop(state, 1);
		last_error = vformat("Luau callback '%s' was not found or is not a function.", p_function_name);
		return ERR_DOES_NOT_EXIST;
	}
	int argument_count = 0;
	if (p_has_number_argument) {
		lua_pushnumber(state, p_number_argument);
		argument_count = 1;
	}
	const int call_result = lua_pcall(state, argument_count, 0, 0);
	if (call_result != 0) {
		size_t error_length = 0;
		const char *error_text = lua_tolstring(state, -1, &error_length);
		last_error = error_text ? String::utf8(error_text, error_length) : String("Luau callback runtime error.");
		lua_pop(state, 1);
		return ERR_SCRIPT_FAILED;
	}
	return OK;
}

Error LuauVM::call_function(const String &p_function_name) {
	return _call_function(p_function_name, false, 0.0);
}

Error LuauVM::call_function_with_number(const String &p_function_name, double p_argument) {
	return _call_function(p_function_name, true, p_argument);
}

String LuauVM::get_last_error() const {
	return last_error;
}

void LuauVM::reset() {
	if (state) {
		lua_close(state);
		state = nullptr;
	}
}
