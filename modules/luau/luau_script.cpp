/**************************************************************************/
/*  luau_script.cpp                                                       */
/**************************************************************************/

#include "luau_script.h"

#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/object/object_db.h"
#include "scene/main/node.h"

#ifdef TOOLS_ENABLED
#include "core/object/editor_language.h"
#endif

LuauLanguage *luau_language = nullptr;

void LuauScript::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_source_code"), &LuauScript::get_source_code);
	ClassDB::bind_method(D_METHOD("set_source_code", "source"), &LuauScript::set_source_code);
	ClassDB::bind_method(D_METHOD("reload"), &LuauScript::reload);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "source_code", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NO_EDITOR), "set_source_code", "get_source_code");
}

Error LuauScript::reload(bool p_keep_state) {
	Ref<LuauVM> validator;
	validator.instantiate();
	if (validator.is_null()) {
		valid = false;
		return ERR_CANT_CREATE;
	}
	Error err = validator->validate_source(source_code);
	valid = err == OK;
	if (!valid) {
		ERR_PRINT(vformat("Luau compile error in %s: %s", script_path, validator->get_last_error()));
	}
	return err;
}

ScriptInstance *LuauScript::instance_create(Object *p_this) {
	if (!valid || p_this == nullptr || p_this->get_script_instance() != nullptr) {
		return nullptr;
	}
	LuauScriptInstance *instance = memnew(LuauScriptInstance(p_this, Ref<LuauScript>(this)));
	p_this->set_script_instance(instance);
	if (Node *node = Object::cast_to<Node>(p_this)) {
		node->set_process(has_method("_process"));
		node->set_physics_process(has_method("_physics_process"));
	}
	return instance;
}

ScriptLanguage *LuauScript::get_language() const {
	return luau_language;
}

void LuauScript::get_script_method_list(List<MethodInfo> *r_list) const {
	for (int i = 0; i < source_code.get_slice_count("\n"); i++) {
		String line = source_code.get_slice("\n", i).strip_edges();
		if (!line.begins_with("function ")) {
			continue;
		}
		String signature = line.substr(9).get_slice("(", 0).strip_edges();
		signature = signature.get_slice(":", signature.get_slice_count(":") - 1).strip_edges();
		if (!signature.is_empty()) {
			r_list->push_back(MethodInfo(StringName(signature)));
		}
	}
}

bool LuauScript::has_method(const StringName &p_method) const {
	const String source = source_code;
	const String name = String(p_method);
	return source.contains("function " + name) || source.contains("function self:" + name) || source.contains("function script:" + name);
}

MethodInfo LuauScript::get_method_info(const StringName &p_method) const {
	return MethodInfo(p_method);
}

LuauScriptInstance::LuauScriptInstance(Object *p_owner, const Ref<LuauScript> &p_script) {
	owner = p_owner;
	script = p_script;
	vm.instantiate();
	if (vm.is_valid()) {
		vm->bind_node(Object::cast_to<Node>(owner));
		Error err = vm->execute_source(script->get_source_code());
		if (err != OK) {
			ERR_PRINT(vformat("Luau runtime error in %s: %s", script->get_script_path(), vm->get_last_error()));
		}
	}
}

LuauScriptInstance::~LuauScriptInstance() {
	if (owner && owner->get_script_instance() == this) {
		owner->set_script_instance(nullptr);
	}
}

Error LuauScriptInstance::_call(const StringName &p_method, const Variant **p_args, int p_argcount) {
	if (vm.is_null()) {
		return ERR_UNAVAILABLE;
	}
	if (p_argcount == 0) {
		return vm->call_function(String(p_method));
	}
	if (p_argcount == 1 && p_args[0]->get_type() == Variant::FLOAT) {
		return vm->call_function_with_number(String(p_method), (double)*p_args[0]);
	}
	return ERR_INVALID_PARAMETER;
}

void LuauScriptInstance::get_method_list(List<MethodInfo> *r_list) const {
	if (script.is_valid()) {
		script->get_script_method_list(r_list);
	}
}

bool LuauScriptInstance::has_method(const StringName &p_method) const {
	return script.is_valid() && script->has_method(p_method);
}

Variant LuauScriptInstance::callp(const StringName &p_method, const Variant **p_args, int p_argcount, Callable::CallError &r_error) {
	Error err = _call(p_method, p_args, p_argcount);
	if (err == OK) {
		r_error.error = Callable::CallError::CALL_OK;
		return Variant();
	}
	r_error.error = Callable::CallError::CALL_ERROR_INVALID_METHOD;
	return Variant();
}

void LuauScriptInstance::notification(int p_notification, bool p_reversed) {
	if (p_reversed || vm.is_null()) {
		return;
	}
	Node *node = Object::cast_to<Node>(owner);
	switch (p_notification) {
		case Node::NOTIFICATION_ENTER_TREE:
			vm->call_function("_enter_tree");
			break;
		case Node::NOTIFICATION_READY:
			vm->call_function("_ready");
			break;
		case Node::NOTIFICATION_PROCESS:
			if (node) {
				vm->call_function_with_number("_process", node->get_process_delta_time());
			}
			break;
		case Node::NOTIFICATION_PHYSICS_PROCESS:
			if (node) {
				vm->call_function_with_number("_physics_process", node->get_physics_process_delta_time());
			}
			break;
		case Node::NOTIFICATION_EXIT_TREE:
			vm->call_function("_exit_tree");
			break;
	}
}

ScriptLanguage *LuauScriptInstance::get_language() {
	return luau_language;
}

Vector<String> LuauLanguage::get_reserved_words() const {
	return Vector<String>({
		"and", "break", "continue", "do", "else", "elseif", "end", "export",
		"false", "for", "function", "if", "in", "local", "nil", "not", "or",
		"repeat", "return", "then", "true", "type", "typeof", "until", "while"
	});
}

bool LuauLanguage::is_control_flow_keyword(const String &p_string) const {
	return p_string == "if" || p_string == "then" || p_string == "else" ||
			p_string == "elseif" || p_string == "end" || p_string == "for" ||
			p_string == "while" || p_string == "repeat" || p_string == "until" ||
			p_string == "break" || p_string == "continue" || p_string == "return";
}

Ref<Script> LuauLanguage::make_template(const String &p_template, const String &p_class_name, const String &p_base_class_name) const {
	Ref<LuauScript> script;
	script.instantiate();
	String source = p_template;
	if (source.is_empty()) {
		source = "--!strict\n\nfunction _ready()\n\tprint(\"Luau script ready\")\nend\n\nfunction _process(delta: number)\nend\n";
	}
	script->set_source_code(source);
	script->reload();
	return script;
}

String LuauLanguage::make_function(const String &p_class, const String &p_name, const PackedStringArray &p_args) const {
	String args;
	for (int i = 0; i < p_args.size(); i++) {
		if (i > 0) args += ", ";
		args += p_args[i];
	}
	return "function " + p_name + "(" + args + ")\\n\\t\\nend\\n";
}

Ref<Resource> ResourceFormatLoaderLuau::load(const String &p_path, const String &p_original_path, Error *r_error, bool p_use_sub_threads, float *r_progress, CacheMode p_cache_mode) {
	Error err = OK;
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ, &err);
	if (file.is_null()) {
		if (r_error) *r_error = err;
		return Ref<Resource>();
	}
	Ref<LuauScript> script;
	script.instantiate();
	script->set_source_code(file->get_as_utf8_string());
	script->set_script_path(p_original_path.is_empty() ? p_path : p_original_path);
	script->set_path(p_original_path.is_empty() ? p_path : p_original_path);
	err = script->reload();
	if (r_error) *r_error = err;
	return script;
}

void ResourceFormatLoaderLuau::get_recognized_extensions(List<String> *p_extensions) const {
	p_extensions->push_back("luau");
}

bool ResourceFormatLoaderLuau::handles_type(const String &p_type) const {
	return p_type == "Script" || p_type == "LuauScript";
}

String ResourceFormatLoaderLuau::get_resource_type(const String &p_path) const {
	return p_path.get_extension().to_lower() == "luau" ? "LuauScript" : String();
}

Error ResourceFormatSaverLuau::save(const Ref<Resource> &p_resource, const String &p_path, uint32_t p_flags) {
	Ref<LuauScript> script = p_resource;
	ERR_FAIL_COND_V(script.is_null(), ERR_INVALID_PARAMETER);
	Error err = OK;
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::WRITE, &err);
	ERR_FAIL_COND_V(file.is_null(), err);
	file->store_string(script->get_source_code());
	return file->get_error() == OK || file->get_error() == ERR_FILE_EOF ? OK : ERR_CANT_CREATE;
}

void ResourceFormatSaverLuau::get_recognized_extensions(const Ref<Resource> &p_resource, List<String> *p_extensions) const {
	if (Object::cast_to<LuauScript>(*p_resource)) {
		p_extensions->push_back("luau");
	}
}

bool ResourceFormatSaverLuau::recognize(const Ref<Resource> &p_resource) const {
	return Object::cast_to<LuauScript>(*p_resource) != nullptr;
}
