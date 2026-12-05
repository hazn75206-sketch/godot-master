/**************************************************************************/
/*  luau_vm.cpp                                                           */
/**************************************************************************/

#include "luau_vm.h"

#include "core/object/class_db.h"
#include "core/string/ustring.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <cstdlib>
#include <cstring>

LuauVM::LuauVM() {
	state = luaL_newstate();
	if (state) {
		luaL_openlibs(state);
		luaL_sandbox(state);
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
