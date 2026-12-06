/**************************************************************************/
/*  luau_vm.cpp                                                           */
/**************************************************************************/

#include "luau_vm.h"

#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/templates/hashfuncs.h"
#include "core/variant/callable.h"
#include "core/string/ustring.h"
#include "scene/main/node.h"
#include "scene/3d/node_3d.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>


struct LuauNodeRef {
	ObjectID id;
};

static void _push_variant(lua_State *p_state, const Variant &p_value, LuauVM *p_vm = nullptr);
static Variant _pop_variant(lua_State *p_state, int p_index);
static void _push_node_proxy(lua_State *p_state, Node *p_node, LuauVM *p_vm);

static Node *_get_bound_node(lua_State *p_state) {
	LuauNodeRef *ref = static_cast<LuauNodeRef *>(lua_touserdata(p_state, lua_upvalueindex(1)));
	if (!ref) {
		return nullptr;
	}
	return Object::cast_to<Node>(ObjectDB::get_instance(ref->id));
}

static LuauVM *_get_bound_vm(lua_State *p_state) {
	return static_cast<LuauVM *>(lua_touserdata(p_state, lua_upvalueindex(2)));
}

static Node *_node_from_proxy(lua_State *p_state, int p_index) {
	LuauNodeRef *ref = static_cast<LuauNodeRef *>(lua_touserdata(p_state, p_index));
	if (!ref) {
		return nullptr;
	}
	return Object::cast_to<Node>(ObjectDB::get_instance(ref->id));
}

static int _luau_node_get(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	if (!node) {
		lua_pushnil(p_state);
		return 1;
	}
	const char *property = lua_tostring(p_state, 2);
	if (!property) {
		lua_pushnil(p_state);
		return 1;
	}
	bool valid = false;
	Variant value = node->get(StringName(property), &valid);
	if (!valid) {
		lua_pushnil(p_state);
		return 1;
	}
	_push_variant(p_state, value, _get_bound_vm(p_state));
	return 1;
}

static int _luau_node_set(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	const char *property = lua_tostring(p_state, 2);
	if (!node || !property) {
		return 0;
	}
	bool valid = false;
	node->set(StringName(property), _pop_variant(p_state, 3), &valid);
	return 0;
}

static int _luau_node_call(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	const char *method = lua_tostring(p_state, 2);
	if (!node || !method) {
		lua_pushnil(p_state);
		return 1;
	}
	const int argument_count = lua_gettop(p_state) - 2;
	Vector<Variant> arguments;
	Vector<const Variant *> argument_pointers;
	arguments.resize(argument_count);
	argument_pointers.resize(argument_count);
	for (int i = 0; i < argument_count; i++) {
		arguments.write[i] = _pop_variant(p_state, i + 3);
		argument_pointers.write[i] = &arguments[i];
	}
	Callable::CallError error;
	Variant result = node->callp(StringName(method), argument_pointers.ptrw(), argument_count, error);
	if (error.error != Callable::CallError::CALL_OK) {
		lua_pushnil(p_state);
		return 1;
	}
	_push_variant(p_state, result, _get_bound_vm(p_state));
	return 1;
}


static int _luau_node_get_node(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	const char *path = lua_tostring(p_state, 2);
	if (!node || !path) {
		lua_pushnil(p_state);
		return 1;
	}
	Node *child = node->get_node_or_null(NodePath(String::utf8(path)));
	if (!child) {
		lua_pushnil(p_state);
		return 1;
	}
	_push_node_proxy(p_state, child, _get_bound_vm(p_state));
	return 1;
}

static int _luau_node_get_parent(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	Node *parent = node ? node->get_parent() : nullptr;
	if (!parent) {
		lua_pushnil(p_state);
		return 1;
	}
	_push_node_proxy(p_state, parent, _get_bound_vm(p_state));
	return 1;
}

static int _luau_node_get_child(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	const int index = lua_tointeger(p_state, 2);
	if (!node || index < 0 || index >= node->get_child_count()) {
		lua_pushnil(p_state);
		return 1;
	}
	_push_node_proxy(p_state, node->get_child(index), _get_bound_vm(p_state));
	return 1;
}

static int _luau_node_get_children(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	const int count = node ? node->get_child_count() : 0;
	lua_createtable(p_state, count, 0);
	for (int i = 0; i < count; i++) {
		_push_node_proxy(p_state, node->get_child(i), _get_bound_vm(p_state));
		lua_rawseti(p_state, -2, i + 1);
	}
	return 1;
}

static int _luau_node_add_child(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	Node *child = _node_from_proxy(p_state, 2);
	if (node && child) {
		node->add_child(child);
	}
	return 0;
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

static void _push_variant(lua_State *p_state, const Variant &p_value, LuauVM *p_vm) {
	switch (p_value.get_type()) {
		case Variant::NIL:
			lua_pushnil(p_state);
			break;
		case Variant::BOOL:
			lua_pushboolean(p_state, p_value.operator bool());
			break;
		case Variant::INT:
			lua_pushnumber(p_state, double(p_value.operator int64_t()));
			break;
		case Variant::FLOAT:
			lua_pushnumber(p_state, p_value.operator double());
			break;
		case Variant::STRING:
		case Variant::STRING_NAME:
		case Variant::NODE_PATH: {
			CharString text = String(p_value).utf8();
			lua_pushlstring(p_state, text.get_data(), text.length());
		} break;
		case Variant::VECTOR2: {
			Vector2 value = p_value;
			lua_createtable(p_state, 0, 2);
			lua_pushnumber(p_state, value.x);
			lua_setfield(p_state, -2, "x");
			lua_pushnumber(p_state, value.y);
			lua_setfield(p_state, -2, "y");
		} break;
		case Variant::VECTOR3: {
			Vector3 value = p_value;
			lua_createtable(p_state, 0, 3);
			lua_pushnumber(p_state, value.x);
			lua_setfield(p_state, -2, "x");
			lua_pushnumber(p_state, value.y);
			lua_setfield(p_state, -2, "y");
			lua_pushnumber(p_state, value.z);
			lua_setfield(p_state, -2, "z");
		} break;
		case Variant::COLOR: {
			Color value = p_value;
			lua_createtable(p_state, 0, 4);
			lua_pushnumber(p_state, value.r);
			lua_setfield(p_state, -2, "r");
			lua_pushnumber(p_state, value.g);
			lua_setfield(p_state, -2, "g");
			lua_pushnumber(p_state, value.b);
			lua_setfield(p_state, -2, "b");
			lua_pushnumber(p_state, value.a);
			lua_setfield(p_state, -2, "a");
		} break;
		case Variant::RECT2: {
			Rect2 value = p_value;
			lua_createtable(p_state, 0, 4);
			lua_pushnumber(p_state, value.position.x);
			lua_setfield(p_state, -2, "x");
			lua_pushnumber(p_state, value.position.y);
			lua_setfield(p_state, -2, "y");
			lua_pushnumber(p_state, value.size.x);
			lua_setfield(p_state, -2, "w");
			lua_pushnumber(p_state, value.size.y);
			lua_setfield(p_state, -2, "h");
		} break;
		case Variant::ARRAY: {
			Array value = p_value;
			lua_createtable(p_state, value.size(), 0);
			for (int i = 0; i < value.size(); i++) {
				_push_variant(p_state, value[i], p_vm);
				lua_rawseti(p_state, -2, i + 1);
			}
		} break;
		case Variant::DICTIONARY: {
			Dictionary value = p_value;
			Array keys = value.keys();
			lua_createtable(p_state, 0, keys.size());
			for (int i = 0; i < keys.size(); i++) {
				_push_variant(p_state, keys[i], p_vm);
				_push_variant(p_state, value[keys[i]], p_vm);
				lua_settable(p_state, -3);
			}
		} break;
		case Variant::OBJECT: {
			Object *object = p_value;
			if (Node *node = Object::cast_to<Node>(object)) {
				_push_node_proxy(p_state, node, p_vm);
			} else {
				lua_pushnil(p_state);
			}
		} break;
		default:
			lua_pushnil(p_state);
			break;
	}
}

static Variant _pop_variant(lua_State *p_state, int p_index) {
	switch (lua_type(p_state, p_index)) {
		case LUA_TNIL:
			return Variant();
		case LUA_TBOOLEAN:
			return Variant(lua_toboolean(p_state, p_index) != 0);
		case LUA_TNUMBER:
			return Variant(lua_tonumber(p_state, p_index));
		case LUA_TSTRING: {
			size_t length = 0;
			const char *text = lua_tolstring(p_state, p_index, &length);
			return String::utf8(text, length);
		}
		case LUA_TUSERDATA: {
			Node *node = _node_from_proxy(p_state, p_index);
			return node ? Variant(node) : Variant();
		}
		case LUA_TTABLE: {
			const int table_index = p_index > 0 ? p_index : lua_gettop(p_state) + p_index + 1;
			const size_t array_size = lua_objlen(p_state, table_index);
			bool is_array = true;
			int count = 0;
			lua_pushnil(p_state);
			while (lua_next(p_state, table_index) != 0) {
				count++;
				if (!lua_isnumber(p_state, -2)) {
					is_array = false;
				} else {
					const double key = lua_tonumber(p_state, -2);
					if (key < 1 || key > double(array_size) || std::floor(key) != key) {
						is_array = false;
					}
				}
				lua_pop(p_state, 1);
			}
			if (is_array && count == int(array_size)) {
				Array array;
				for (size_t i = 1; i <= array_size; i++) {
					lua_rawgeti(p_state, table_index, int(i));
					array.push_back(_pop_variant(p_state, -1));
					lua_pop(p_state, 1);
				}
				return array;
			}
			Dictionary dictionary;
			lua_pushnil(p_state);
			while (lua_next(p_state, table_index) != 0) {
				Variant key = _pop_variant(p_state, -2);
				Variant value = _pop_variant(p_state, -1);
				dictionary[key] = value;
				lua_pop(p_state, 1);
			}
			return dictionary;
		}
		default:
			return Variant();
	}
}

static void _open_safe_libs(lua_State *p_state) {
	struct Library {
		const char *name;
		lua_CFunction open;
	};
	static const Library libraries[] = {
		{ "", luaopen_base },
		{ LUA_COLIBNAME, luaopen_coroutine },
		{ LUA_TABLIBNAME, luaopen_table },
		{ LUA_STRLIBNAME, luaopen_string },
		{ LUA_MATHLIBNAME, luaopen_math },
		{ LUA_UTF8LIBNAME, luaopen_utf8 },
		{ LUA_BITLIBNAME, luaopen_bit32 },
		{ LUA_BUFFERLIBNAME, luaopen_buffer },
		{ LUA_VECLIBNAME, luaopen_vector },
	};
	for (const Library &library : libraries) {
		lua_pushcfunction(p_state, library.open, nullptr);
		lua_pushstring(p_state, library.name);
		lua_call(p_state, 1, 0);
	}
	luaL_sandbox(p_state);
}

class LuauCallable : public CallableCustom {
	Ref<LuauVM> vm;
	lua_State *state = nullptr;
	int function_ref = LUA_NOREF;

	static bool _compare_equal(const CallableCustom *p_a, const CallableCustom *p_b) {
		return p_a == p_b;
	}

	static bool _compare_less(const CallableCustom *p_a, const CallableCustom *p_b) {
		return p_a < p_b;
	}

public:
	LuauCallable(const Ref<LuauVM> &p_vm, lua_State *p_state, int p_index) :
			vm(p_vm), state(p_state) {
		if (state) {
			function_ref = lua_ref(state, p_index);
		}
	}

	~LuauCallable() override {
		if (state && function_ref != LUA_NOREF) {
			lua_unref(state, function_ref);
		}
	}

	uint32_t hash() const override {
		return hash_one_uint64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(this)));
	}

	String get_as_text() const override {
		return "LuauCallable";
	}

	CompareEqualFunc get_compare_equal_func() const override {
		return _compare_equal;
	}

	CompareLessFunc get_compare_less_func() const override {
		return _compare_less;
	}

	ObjectID get_object() const override {
		return ObjectID();
	}

	bool is_valid() const override {
		return state && function_ref != LUA_NOREF && vm.is_valid();
	}

	void call(const Variant **p_arguments, int p_argcount, Variant &r_return_value, Callable::CallError &r_call_error) const override {
		r_return_value = Variant();
		if (!is_valid()) {
			r_call_error.error = Callable::CallError::CALL_ERROR_INSTANCE_IS_NULL;
			return;
		}
		lua_getref(state, function_ref);
		if (!lua_isfunction(state, -1)) {
			lua_pop(state, 1);
			r_call_error.error = Callable::CallError::CALL_ERROR_INVALID_METHOD;
			return;
		}
		for (int i = 0; i < p_argcount; i++) {
			_push_variant(state, *p_arguments[i], vm.ptr());
		}
		if (lua_pcall(state, p_argcount, 1, 0) != 0) {
			lua_pop(state, 1);
			r_call_error.error = Callable::CallError::CALL_ERROR_INVALID_METHOD;
			return;
		}
		r_return_value = _pop_variant(state, -1);
		lua_pop(state, 1);
		r_call_error.error = Callable::CallError::CALL_OK;
	}
};

static int _luau_node_connect(lua_State *p_state) {
	Node *node = _get_bound_node(p_state);
	const char *signal = lua_tostring(p_state, 2);
	if (!node || !signal || !lua_isfunction(p_state, 3)) {
		return 0;
	}
	LuauVM *vm = _get_bound_vm(p_state);
	if (!vm) {
		return 0;
	}
	Ref<LuauVM> vm_ref(vm);
	LuauCallable *custom = memnew(LuauCallable(vm_ref, p_state, 3));
	Callable callable(custom);
	node->connect(StringName(signal), callable);
	return 0;
}

static void _push_node_proxy(lua_State *p_state, Node *p_node, LuauVM *p_vm) {
	if (!p_node) {
		lua_pushnil(p_state);
		return;
	}
	lua_newtable(p_state);
	const int table_index = lua_gettop(p_state);
	LuauNodeRef *ref = static_cast<LuauNodeRef *>(lua_newuserdata(p_state, sizeof(LuauNodeRef)));
	ref->id = p_node->get_instance_id();
	const int ref_index = lua_gettop(p_state);
	struct Binding {
		const char *name;
		lua_CFunction function;
	};
	static const Binding bindings[] = {
		{ "get_name", _luau_node_get_name },
		{ "queue_free", _luau_node_queue_free },
		{ "is_inside_tree", _luau_node_is_inside_tree },
		{ "set_process", _luau_node_set_process },
		{ "set_physics_process", _luau_node_set_physics_process },
		{ "get_child_count", _luau_node_get_child_count },
		{ "get", _luau_node_get },
		{ "set", _luau_node_set },
		{ "call", _luau_node_call },
		{ "get_node", _luau_node_get_node },
		{ "get_parent", _luau_node_get_parent },
		{ "get_child", _luau_node_get_child },
		{ "get_children", _luau_node_get_children },
		{ "add_child", _luau_node_add_child },
		{ "connect", _luau_node_connect },
		{ "rotate_y", _luau_node3d_rotate_y },
		{ "set_position", _luau_node3d_set_position },
		{ "get_position", _luau_node3d_get_position },
	};
	for (const Binding &binding : bindings) {
		lua_pushvalue(p_state, ref_index);
		lua_pushlightuserdata(p_state, p_vm);
		lua_pushcclosure(p_state, binding.function, binding.name, 2);
		lua_setfield(p_state, table_index, binding.name);
	}
	lua_setreadonly(p_state, table_index, true);
	lua_remove(p_state, ref_index);
}

void LuauVM::bind_node(Node *p_node) {
	if (!state || !p_node) {
		return;
	}
	_push_node_proxy(state, p_node, this);
	lua_setreadonly(state, LUA_GLOBALSINDEX, false);
	lua_pushvalue(state, -1);
	lua_setglobal(state, "self");
	lua_setglobal(state, "node");
	// Keep the global environment writable so script chunks can declare callbacks.
}


LuauVM::LuauVM() {
	state = luaL_newstate();
	if (state) {
		_open_safe_libs(state);
	} else {
		last_error = "Unable to create Luau VM state.";
	}
}

LuauVM::~LuauVM() {
	reset();
}

void LuauVM::_bind_methods() {
	ClassDB::bind_method(D_METHOD("validate_source", "source"), &LuauVM::validate_source);
	ClassDB::bind_method(D_METHOD("execute_source", "source", "chunk_name"), &LuauVM::execute_source, DEFVAL("godot_chunk"));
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

Error LuauVM::execute_source(const String &p_source, const String &p_chunk_name) {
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
	CharString chunk_name = p_chunk_name.utf8();
	const int load_result = luau_load(state, chunk_name.get_data(), bytecode, bytecode_size, 0);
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

Error LuauVM::call_function_with_args(const String &p_function_name, const Vector<Variant> &p_args, Variant *r_ret) {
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
	for (const Variant &argument : p_args) {
		_push_variant(state, argument, this);
	}
	const int return_count = r_ret ? 1 : 0;
	const int call_result = lua_pcall(state, int(p_args.size()), return_count, 0);
	if (call_result != 0) {
		size_t error_length = 0;
		const char *error_text = lua_tolstring(state, -1, &error_length);
		last_error = error_text ? String::utf8(error_text, error_length) : String("Luau callback runtime error.");
		lua_pop(state, 1);
		return ERR_SCRIPT_FAILED;
	}
	if (r_ret) {
		*r_ret = _pop_variant(state, -1);
		lua_pop(state, 1);
	}
	return OK;
}

Error LuauVM::call_function_with_number(const String &p_function_name, double p_argument) {
	Vector<Variant> args;
	args.push_back(p_argument);
	return call_function_with_args(p_function_name, args);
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
