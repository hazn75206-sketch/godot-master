/**************************************************************************/
/*  luau_script.cpp                                                       */
/**************************************************************************/

#include "luau_script.h"

#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/templates/hash_set.h"
#include "core/templates/local_vector.h"
#include "scene/main/node.h"

#include "Luau/Allocator.h"
#include "Luau/Ast.h"
#include "Luau/Lexer.h"
#include "Luau/ParseResult.h"
#include "Luau/Parser.h"

#ifdef TOOLS_ENABLED
#include "core/object/editor_language.h"
#endif

LuauLanguage *luau_language = nullptr;

static int _find_first_of(const String &p_text, const char *p_chars) {
	int best = -1;
	for (int i = 0; i < p_text.length(); i++) {
		const char32_t c = p_text[i];
		for (const char *p = p_chars; *p; p++) {
			if (c == char32_t(*p)) {
				if (best < 0 || i < best) {
					best = i;
				}
				break;
			}
		}
	}
	return best;
}

static String _ast_name_to_string(const Luau::AstName &p_name) {
	return p_name.value ? String::utf8(p_name.value) : String();
}

static void _append_unique_method(Vector<MethodInfo> &r_methods, const StringName &p_name) {
	if (p_name.is_empty()) {
		return;
	}
	for (const MethodInfo &method : r_methods) {
		if (method.name == String(p_name)) {
			return;
		}
	}
	r_methods.push_back(MethodInfo(String(p_name)));
}

class LuauMethodCollector : public Luau::AstVisitor {
public:
	Vector<MethodInfo> methods;

	bool visit(Luau::AstStatFunction *p_node) override {
		if (!p_node || !p_node->name) {
			return true;
		}
		if (Luau::AstExprGlobal *global = p_node->name->as<Luau::AstExprGlobal>()) {
			_append_unique_method(methods, StringName(_ast_name_to_string(global->name)));
		} else if (Luau::AstExprIndexName *index = p_node->name->as<Luau::AstExprIndexName>()) {
			_append_unique_method(methods, StringName(_ast_name_to_string(index->index)));
		}
		return true;
	}

	bool visit(Luau::AstStatLocalFunction *p_node) override {
		if (p_node && p_node->name) {
			_append_unique_method(methods, StringName(_ast_name_to_string(p_node->name->name)));
		}
		return true;
	}
};

static StringName _extract_base_type(const String &p_source) {
	const int line_count = p_source.get_slice_count("\n");
	for (int i = 0; i < line_count; i++) {
		const String line = p_source.get_slice("\n", i).strip_edges();
		if (line.begins_with("--!base ")) {
			const String base = line.substr(8).strip_edges();
			if (!base.is_empty()) {
				return StringName(base);
			}
		}
	}
	return StringName();
}

void LuauScript::_rebuild_methods() {
	methods.clear();
	if (source_code.is_empty()) {
		return;
	}
	CharString source_utf8 = source_code.utf8();
	Luau::Allocator allocator;
	Luau::AstNameTable names(allocator);
	try {
		Luau::ParseResult result = Luau::Parser::parse(source_utf8.get_data(), source_utf8.length(), names, allocator);
		if (!result.errors.empty() || !result.root) {
			return;
		}
		LuauMethodCollector collector;
		result.root->visit(&collector);
		methods = collector.methods;
	} catch (const Luau::ParseErrors &) {
		return;
	} catch (const Luau::ParseError &) {
		return;
	}
}

void LuauScript::_rebuild_metadata() {
	properties.clear();
	script_signals.clear();
	global_name = StringName();
	const int line_count = source_code.get_slice_count("\n");
	for (int i = 0; i < line_count; i++) {
		const String line = source_code.get_slice("\n", i).strip_edges();
		if (line.begins_with("--!class ")) {
			global_name = StringName(line.substr(9).strip_edges());
		} else if (line.begins_with("--!signal ")) {
			String name = line.substr(10).strip_edges();
			const int cut = _find_first_of(name, " (:");
			if (cut >= 0) {
				name = name.substr(0, cut);
			}
			if (!name.is_empty()) {
				script_signals.insert(StringName(name));
			}
		} else if (line.begins_with("--!export ")) {
			String name = line.substr(10).strip_edges();
			const int cut = _find_first_of(name, " :=");
			if (cut >= 0) {
				name = name.substr(0, cut);
			}
			if (!name.is_empty()) {
				properties.push_back(PropertyInfo(Variant::NIL, name));
			}
		} else if (line.begins_with("signal ")) {
			String name = line.substr(7).strip_edges();
			const int cut = _find_first_of(name, " (:");
			if (cut >= 0) {
				name = name.substr(0, cut);
			}
			if (!name.is_empty()) {
				script_signals.insert(StringName(name));
			}
		}
	}
}

void LuauScript::_bind_methods() {
	// Script already binds source_code, get_source_code(), set_source_code(), and reload().
	// Rebinding inherited members causes duplicate ClassDB registration errors.
}

void LuauScript::set_source_code(const String &p_code) {
	source_code = p_code;
	valid = false;
	compile_error = String();
	const StringName annotated_base = _extract_base_type(p_code);
	if (!annotated_base.is_empty()) {
		base_type = annotated_base;
	}
	_rebuild_metadata();
	_rebuild_methods();
}

Error LuauScript::reload(bool p_keep_state) {
	_rebuild_methods();
	Ref<LuauVM> validator;
	validator.instantiate();
	if (validator.is_null()) {
		valid = false;
		compile_error = "Unable to create Luau validator.";
		return ERR_CANT_CREATE;
	}
	Error err = validator->validate_source(source_code);
	valid = err == OK;
	compile_error = valid ? String() : validator->get_last_error();
	if (!valid) {
		ERR_PRINT(vformat("Luau compile error in %s: %s", script_path, compile_error));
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

bool LuauScript::has_script_signal(const StringName &p_signal) const {
	return script_signals.has(p_signal);
}

void LuauScript::get_script_signal_list(List<MethodInfo> *r_signals) const {
	for (const StringName &signal : script_signals) {
		r_signals->push_back(MethodInfo(String(signal)));
	}
}

void LuauScript::get_script_property_list(List<PropertyInfo> *p_list) const {
	for (const PropertyInfo &property : properties) {
		p_list->push_back(property);
	}
}

void LuauScript::get_script_method_list(List<MethodInfo> *r_list) const {
	for (const MethodInfo &method : methods) {
		r_list->push_back(method);
	}
}

bool LuauScript::has_method(const StringName &p_method) const {
	for (const MethodInfo &method : methods) {
		if (method.name == String(p_method)) {
			return true;
		}
	}
	return false;
}

MethodInfo LuauScript::get_method_info(const StringName &p_method) const {
	for (const MethodInfo &method : methods) {
		if (method.name == String(p_method)) {
			return method;
		}
	}
	return MethodInfo(String(p_method));
}

LuauScriptInstance::LuauScriptInstance(Object *p_owner, const Ref<LuauScript> &p_script) {
	owner = p_owner;
	script = p_script;
	vm.instantiate();
	if (vm.is_valid()) {
		vm->bind_node(Object::cast_to<Node>(owner));
		Error err = vm->execute_source(script->get_source_code(), script->get_script_path());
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

Error LuauScriptInstance::_call(const StringName &p_method, const Variant **p_args, int p_argcount, Variant *r_ret) {
	if (vm.is_null()) {
		return ERR_UNAVAILABLE;
	}
	Vector<Variant> args;
	for (int i = 0; i < p_argcount; i++) {
		args.push_back(*p_args[i]);
	}
	return vm->call_function_with_args(String(p_method), args, r_ret);
}

bool LuauScriptInstance::set(const StringName &p_name, const Variant &p_value) {
	if (vm.is_null()) {
		return false;
	}
	return vm->set_global(p_name, p_value) == OK;
}

bool LuauScriptInstance::get(const StringName &p_name, Variant &r_ret) const {
	if (vm.is_null()) {
		return false;
	}
	return vm->get_global(p_name, &r_ret) == OK;
}

void LuauScriptInstance::get_property_list(List<PropertyInfo> *r_properties) const {
	if (script.is_valid()) {
		script->get_script_property_list(r_properties);
	}
}

Variant::Type LuauScriptInstance::get_property_type(const StringName &p_name, bool *r_is_valid) const {
	if (r_is_valid) {
		*r_is_valid = false;
	}
	if (vm.is_null()) {
		return Variant::NIL;
	}
	Variant value;
	if (vm->get_global(p_name, &value) == OK) {
		if (r_is_valid) {
			*r_is_valid = true;
		}
		return value.get_type();
	}
	return Variant::NIL;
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
	Variant ret;
	Error err = _call(p_method, p_args, p_argcount, &ret);
	if (err == OK) {
		r_error.error = Callable::CallError::CALL_OK;
		return ret;
	}
	r_error.error = Callable::CallError::CALL_ERROR_INVALID_METHOD;
	return Variant();
}

void LuauScriptInstance::notification(int p_notification, bool p_reversed) {
	if (p_reversed || vm.is_null()) {
		return;
	}
	if (script.is_valid() && script->has_method("_notification")) {
		Vector<Variant> args;
		args.push_back(p_notification);
		vm->call_function_with_args("_notification", args);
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
	if (!p_base_class_name.is_empty() && p_base_class_name != "Node" && !source.begins_with("--!base ")) {
		source = "--!base " + p_base_class_name + "\n" + source;
	}
	script->set_source_code(source);
	script->set_base_type(p_base_class_name);
	script->reload();
	return script;
}

String LuauLanguage::make_function(const String &p_class, const String &p_name, const PackedStringArray &p_args) const {
	String args;
	for (int i = 0; i < p_args.size(); i++) {
		if (i > 0) args += ", ";
		args += p_args[i];
	}
	return "function " + p_name + "(" + args + ")\n\t\nend\n";
}

#ifdef TOOLS_ENABLED
static void _append_editor_parse_error(List<EditorLanguage::ScriptError> *r_errors, const Luau::ParseError &p_error, const String &p_path) {
	if (!r_errors) {
		return;
	}
	EditorLanguage::ScriptError error;
	error.path = p_path;
	error.start_line = int(p_error.getLocation().begin.line) + 1;
	error.start_column = int(p_error.getLocation().begin.column) + 1;
	error.end_line = int(p_error.getLocation().end.line) + 1;
	error.end_column = int(p_error.getLocation().end.column) + 1;
	error.message = String::utf8(p_error.getMessage().c_str());
	r_errors->push_back(error);
}

struct LuauEditorParse {
	Luau::Allocator allocator;
	Luau::AstNameTable names;
	Luau::ParseResult result;

	LuauEditorParse() : names(allocator) {}
};

static bool _parse_editor_source(const String &p_source, LuauEditorParse &p_parse, List<EditorLanguage::ScriptError> *r_errors, const String &p_path) {
	CharString source_utf8 = p_source.utf8();
	try {
		p_parse.result = Luau::Parser::parse(source_utf8.get_data(), source_utf8.length(), p_parse.names, p_parse.allocator);
	} catch (const Luau::ParseErrors &p_errors) {
		for (const Luau::ParseError &error : p_errors.getErrors()) {
			_append_editor_parse_error(r_errors, error, p_path);
		}
		return false;
	} catch (const Luau::ParseError &p_error) {
		_append_editor_parse_error(r_errors, p_error, p_path);
		return false;
	}
	for (const Luau::ParseError &error : p_parse.result.errors) {
		_append_editor_parse_error(r_errors, error, p_path);
	}
	return p_parse.result.errors.empty() && p_parse.result.root != nullptr;
}

class LuauEditorFunctionCollector : public Luau::AstVisitor {
public:
	String target;
	int target_line = -1;
	List<String> *functions = nullptr;
	HashSet<String> *seen = nullptr;

	void add_function(const String &p_name, int p_line) {
		if (p_name.is_empty()) {
			return;
		}
		if (functions && (!seen || !seen->has(p_name))) {
			functions->push_back(p_name);
			if (seen) {
				seen->insert(p_name);
			}
		}
		if (!target.is_empty() && target == p_name) {
			target_line = p_line;
		}
	}

	bool visit(Luau::AstStatFunction *p_node) override {
		if (p_node && p_node->name) {
			String name;
			if (Luau::AstExprGlobal *global = p_node->name->as<Luau::AstExprGlobal>()) {
				name = _ast_name_to_string(global->name);
			} else if (Luau::AstExprIndexName *index = p_node->name->as<Luau::AstExprIndexName>()) {
				name = _ast_name_to_string(index->index);
			}
			add_function(name, int(p_node->location.begin.line));
		}
		return true;
	}

	bool visit(Luau::AstStatLocalFunction *p_node) override {
		if (p_node && p_node->name) {
			add_function(_ast_name_to_string(p_node->name->name), int(p_node->location.begin.line));
		}
		return true;
	}
};

static void _collect_editor_functions(const String &p_source, List<String> *r_functions) {
	if (!r_functions) {
		return;
	}
	LuauEditorParse parse;
	_parse_editor_source(p_source, parse, nullptr, String());
	if (!parse.result.root) {
		return;
	}
	HashSet<String> seen;
	LuauEditorFunctionCollector collector;
	collector.functions = r_functions;
	collector.seen = &seen;
	parse.result.root->visit(&collector);
}

static int _find_editor_function(const String &p_source, const String &p_function) {
	LuauEditorParse parse;
	_parse_editor_source(p_source, parse, nullptr, String());
	if (!parse.result.root) {
		return -1;
	}
	LuauEditorFunctionCollector collector;
	collector.target = p_function;
	parse.result.root->visit(&collector);
	return collector.target_line;
}

static bool _is_word_char(char32_t p_char) {
	return (p_char >= 'a' && p_char <= 'z') || (p_char >= 'A' && p_char <= 'Z') || (p_char >= '0' && p_char <= '9') || p_char == '_';
}

static int _completion_word_start(const String &p_code, int p_caret) {
	int start = p_caret;
	while (start > 0 && _is_word_char(p_code[start - 1])) {
		start--;
	}
	return start;
}

static void _add_completion_option(List<EditorLanguage::CompletionOption> *r_options, HashSet<String> &r_seen, const String &p_text, EditorLanguage::CompletionKind p_kind, int p_location = EditorLanguage::CompletionLocation::LOCAL) {
	if (!r_options || p_text.is_empty() || r_seen.has(p_text)) {
		return;
	}
	r_seen.insert(p_text);
	r_options->push_back(EditorLanguage::CompletionOption(p_text, p_kind, p_location));
}

static void _add_class_completions(const String &p_prefix, List<EditorLanguage::CompletionOption> *r_options, HashSet<String> &r_seen) {
	LocalVector<StringName> classes;
	ClassDB::get_class_list(classes);
	int added = 0;
	for (uint32_t i = 0; i < classes.size() && added < 300; i++) {
		const String name = classes[i];
		if (!p_prefix.is_empty() && !name.begins_with(p_prefix)) {
			continue;
		}
		_add_completion_option(r_options, r_seen, name, EditorLanguage::CompletionKind::CLASS, EditorLanguage::CompletionLocation::OTHER);
		added++;
	}
}

void _append_property_completions(const String &p_class, const String &p_prefix, List<EditorLanguage::CompletionOption> *r_options, HashSet<String> &r_seen) {
	List<PropertyInfo> properties;
	ClassDB::get_property_list(StringName(p_class), &properties);
	for (const PropertyInfo &property : properties) {
		if (!p_prefix.is_empty() && !property.name.begins_with(p_prefix)) {
			continue;
		}
		_add_completion_option(r_options, r_seen, property.name, EditorLanguage::CompletionKind::MEMBER_VARIABLE);
	}
	List<MethodInfo> methods;
	ClassDB::get_method_list(StringName(p_class), &methods);
	for (const MethodInfo &method : methods) {
		if (!p_prefix.is_empty() && !method.name.begins_with(p_prefix)) {
			continue;
		}
		_add_completion_option(r_options, r_seen, method.name, EditorLanguage::CompletionKind::FUNCTION);
	}
	List<MethodInfo> signals;
	ClassDB::get_signal_list(StringName(p_class), &signals);
	for (const MethodInfo &signal : signals) {
		if (!p_prefix.is_empty() && !signal.name.begins_with(p_prefix)) {
			continue;
		}
		_add_completion_option(r_options, r_seen, signal.name, EditorLanguage::CompletionKind::SIGNAL);
	}
}
#endif

#ifdef TOOLS_ENABLED
Error LuauEditorLanguage::complete_code(const String &p_code, const String &p_path, Object *p_owner, List<EditorLanguage::CompletionOption> *r_options, bool &r_force, String &r_call_hint) {
	if (!r_options) {
		return ERR_INVALID_PARAMETER;
	}
	r_force = false;
	r_call_hint = String();

	const String sentinel = String::chr(0xFFFF);
	int caret = p_code.find(sentinel);
	String code = p_code;
	if (caret >= 0) {
		code = code.replace(sentinel, "");
	} else {
		caret = code.length();
	}
	caret = MIN(caret, code.length());
	const int word_start = _completion_word_start(code, caret);
	const String prefix = code.substr(word_start, caret - word_start);
	int receiver_end = word_start - 1;
	while (receiver_end >= 0 && code[receiver_end] == ' ') {
		receiver_end--;
	}
	const bool member_context = receiver_end >= 0 && (code[receiver_end] == ':' || code[receiver_end] == '.');
	String receiver;
	if (member_context) {
		int receiver_start = receiver_end;
		while (receiver_start > 0 && _is_word_char(code[receiver_start - 1])) {
			receiver_start--;
		}
		receiver = code.substr(receiver_start, receiver_end - receiver_start);
	}

	HashSet<String> seen;
	if (member_context) {
		String base = _extract_base_type(code);
		if (base.is_empty() && p_owner) {
			base = p_owner->get_class();
		}
		if (base.is_empty()) {
			base = "Node";
		}
		_append_property_completions(base, prefix, r_options, seen);
		if (receiver != "self" && receiver != "node" && p_owner) {
			_append_property_completions(p_owner->get_class(), prefix, r_options, seen);
		}
		return OK;
	}

	if (luau_language) {
		for (const String &keyword : luau_language->get_reserved_words()) {
			if (prefix.is_empty() || keyword.begins_with(prefix)) {
				_add_completion_option(r_options, seen, keyword, EditorLanguage::CompletionKind::KEYWORD);
			}
		}
	}
	static const char *globals[] = {
		"self", "node", "print", "type", "typeof", "create_instance", "load", "get_singleton", "Vector2", "Vector3", "Color", "Rect2"
	};
	for (const char *global : globals) {
		const String name = global;
		if (prefix.is_empty() || name.begins_with(prefix)) {
			const bool constructor = name == "Vector2" || name == "Vector3" || name == "Color" || name == "Rect2";
			_add_completion_option(r_options, seen, name, constructor ? EditorLanguage::CompletionKind::CLASS : EditorLanguage::CompletionKind::FUNCTION);
		}
	}
	_add_class_completions(prefix, r_options, seen);

	List<String> functions;
	_collect_editor_functions(code, &functions);
	for (const String &function : functions) {
		if (prefix.is_empty() || function.begins_with(prefix)) {
			_add_completion_option(r_options, seen, function, EditorLanguage::CompletionKind::FUNCTION);
		}
	}
	return OK;
}

Error LuauEditorLanguage::lookup_code(const String &p_code, const String &p_symbol, const String &p_path, Object *p_owner, LookupResult &r_result) {
	if (p_symbol.is_empty()) {
		return ERR_UNAVAILABLE;
	}
	if (ClassDB::class_exists(StringName(p_symbol))) {
		r_result.type = LookupResult::Type::CLASS;
		r_result.class_name = p_symbol;
		return OK;
	}
	if (Variant::get_type_by_name(p_symbol) < Variant::VARIANT_MAX) {
		r_result.type = LookupResult::Type::CLASS;
		r_result.class_name = p_symbol;
		return OK;
	}
	const int line = _find_editor_function(p_code, p_symbol);
	if (line >= 0) {
		r_result.type = LookupResult::Type::SCRIPT_LOCATION;
		r_result.script_path = p_path;
		r_result.location = line;
		return OK;
	}
	static const char *globals[] = {
		"print", "type", "typeof", "create_instance", "load", "get_singleton", "Vector2", "Vector3", "Color", "Rect2"
	};
	for (const char *global : globals) {
		if (p_symbol == global) {
			r_result.type = LookupResult::Type::CLASS_METHOD;
			r_result.class_name = "@Luau";
			r_result.class_member = p_symbol;
			return OK;
		}
	}
	return ERR_UNAVAILABLE;
}

Error LuauEditorLanguage::lookup_code_for_rename(const String &p_code, const String &p_symbol, const String &p_path, LookupResult &r_result) {
	return lookup_code(p_code, p_symbol, p_path, nullptr, r_result);
}

int32_t LuauEditorLanguage::find_function(const String &p_function, const String &p_code) const {
	return _find_editor_function(p_code, p_function);
}

void LuauEditorLanguage::format_code(String &r_code, uint32_t p_from_line, uint32_t p_to_line) const {
}

bool LuauEditorLanguage::validate(const String &p_code, const String &p_path, List<ScriptError> *r_errors, List<Warning> *r_warnings, List<String> *r_functions, HashSet<int> *r_safe_lines) const {
	LuauEditorParse parse;
	const bool ok = _parse_editor_source(p_code, parse, r_errors, p_path);
	if (r_functions && parse.result.root) {
		HashSet<String> seen;
		LuauEditorFunctionCollector collector;
		collector.functions = r_functions;
		collector.seen = &seen;
		parse.result.root->visit(&collector);
	}
	return ok;
}
#endif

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
