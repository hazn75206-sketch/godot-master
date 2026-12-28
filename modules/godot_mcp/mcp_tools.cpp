#include "mcp_tools.h"

#include "editor/debugger/editor_debugger_node.h"
#include "editor/debugger/script_editor_debugger.h"
#include "editor/editor_node.h"
#include "core/config/engine.h"
#include "scene/gui/tree.h"
#include "scene/resources/style_box_flat.h"
#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/error/error_list.h"
#include "core/error/error_macros.h"
#include "core/math/math_funcs.h"
#include "core/input/input.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/resource_loader.h"
#include "editor/editor_undo_redo_manager.h"
#include "core/os/os.h"
#include "core/os/thread.h"
#include "core/os/time.h"
#include "core/string/ustring.h"
#include "core/io/json.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/editor_interface.h"
#include "editor/editor_data.h"
#include "editor/settings/editor_settings.h"
#include "mcp_server.h"
#include "scene/main/node.h"
#include "scene/main/scene_tree.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/visual_instance_3d.h"
#include "scene/resources/packed_scene.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "servers/display/display_server.h"
#include "core/input/input_event.h"
#include "core/object/class_db.h"
#include "core/io/resource_uid.h"
#include "core/templates/list.h"
#include "modules/gdscript/gdscript.h"

#include <functional>
#include <mutex>
#include <vector>

static std::vector<McpExternalToolRegistrar> &_mcp_external_registrars() {
	static std::vector<McpExternalToolRegistrar> registrars;
	return registrars;
}

void mcp_add_external_tool_registrar(McpExternalToolRegistrar p_registrar) {
	if (p_registrar) {
		_mcp_external_registrars().push_back(p_registrar);
	}
}

// ----------------------------------------------------------------- Log ring
// Small in-process ring buffer backing the `logs_read` tool. Fed by engine
// errors/warnings (via ErrorHandlerList) and by the MCP server lifecycle.
// Kept outside the TOOLS_ENABLED guard because mcp_server.cpp always
// references mcp_log_append().

struct McpLogLine {
	uint64_t msec = 0;
	String text;
	String file;
	int line = 0;
	String function;
	uint64_t error_seq = 0;
	bool is_error = false;
	bool is_warning = false;
};

static std::vector<McpLogLine> mcp_log_ring;
static std::mutex mcp_log_mu;
static uint64_t mcp_log_error_counter = 0;
static const int MCP_LOG_RING_CAP = 5000;

void mcp_log_append(const String &p_text, bool p_error, bool p_warning, const String &p_file, int p_line, const String &p_func) {
	std::lock_guard<std::mutex> lk(mcp_log_mu);
	McpLogLine line;
	line.msec = Time::get_singleton()->get_ticks_msec();
	line.text = p_text;
	line.file = p_file;
	line.line = p_line;
	line.function = p_func;
	line.is_error = p_error;
	line.is_warning = p_warning;
	if (p_error) {
		line.error_seq = ++mcp_log_error_counter;
	}
	mcp_log_ring.push_back(line);
	int overflow = (int)mcp_log_ring.size() - MCP_LOG_RING_CAP;
	if (overflow > 0) {
		mcp_log_ring.erase(mcp_log_ring.begin(), mcp_log_ring.begin() + overflow);
	}
}

uint64_t mcp_log_error_seq() {
	std::lock_guard<std::mutex> lk(mcp_log_mu);
	return mcp_log_error_counter;
}

Array mcp_log_tail(int p_limit, bool p_mcp_only) {
	Array out;
	std::lock_guard<std::mutex> lk(mcp_log_mu);
	int eligible = 0;
	for (const McpLogLine &l : mcp_log_ring) {
		if (p_mcp_only && !l.text.contains("Godot MCP:") && !l.text.contains("MCP")) {
			continue;
		}
		eligible++;
	}
	int skip = p_limit > 0 ? MAX(0, eligible - p_limit) : 0;
	int index = 0;
	for (const McpLogLine &l : mcp_log_ring) {
		if (p_mcp_only && !l.text.contains("Godot MCP:") && !l.text.contains("MCP")) {
			continue;
		}
		if (index++ < skip) {
			continue;
		}
		Dictionary d;
		d["level"] = l.is_error ? "error" : (l.is_warning ? "warning" : "info");
		d["text"] = l.text;
		d["msec"] = (double)l.msec;
		out.append(d);
	}
	return out;
}

Array mcp_log_errors_since(uint64_t p_seq) {
	Array out;
	std::lock_guard<std::mutex> lk(mcp_log_mu);
	for (const McpLogLine &l : mcp_log_ring) {
		if (!l.is_error || l.error_seq <= p_seq) {
			continue;
		}
		Dictionary d;
		d["level"] = "error";
		d["msec"] = (double)l.msec;
		d["error_seq"] = (int64_t)l.error_seq;
		d["text"] = l.text;
		if (!l.file.is_empty()) {
			d["file"] = l.file;
		}
		if (l.line > 0) {
			d["line"] = l.line;
		}
		if (!l.function.is_empty()) {
			d["function"] = l.function;
		}
		out.append(d);
	}
	return out;
}

#if defined(TOOLS_ENABLED)

Variant mcp_tool_ret_text(const String &p_text) {
	return Dictionary{ { "content", Array{ Dictionary{ { "type", "text" }, { "text", p_text } } } }, { "isError", false } };
}

Variant mcp_tool_ret_error(const String &p_text) {
	return Dictionary{ { "content", Array{ Dictionary{ { "type", "text" }, { "text", p_text } } } }, { "isError", true } };
}

Variant mcp_tool_ret_json(const Variant &p_value) {
	return Dictionary{ { "content", Array{ Dictionary{ { "type", "text" }, { "text", JSON::stringify(p_value) } } } }, { "isError", false } };
}

// Ask the editor to rescan/reload right after MCP changed files on disk, so
// new/modified scenes, scripts and assets show up immediately (no game run
// or app focus event needed, which never happen on the Android editor).
static void _mcp_refresh_editor() {
	if (!Thread::is_main_thread()) {
		return;
	}
	EditorNode *en = EditorNode::get_singleton();
	if (en) {
		en->refresh_external_changes();
	}
}

// ----------------------------------------------------------------- Error hook
// Installed by mcp_register_tools() (TOOLS builds only).

static ErrorHandlerList s_mcp_err_handler;

static void _mcp_log_err_cb(void *p_ud, const char *p_func, const char *p_file, int p_line, const char *p_error, const char *p_verbose_error, bool p_editor_notify, ErrorHandlerType p_type) {
	String text = vformat("[%s] %s (%s:%d)", p_type == ERR_HANDLER_WARNING ? "PERINGATAN" : "KESALAHAN", p_error, p_file, p_line);
	if (p_verbose_error && *p_verbose_error) {
		text += "\n" + String(p_verbose_error);
	}
	mcp_log_append(text, p_type != ERR_HANDLER_WARNING, p_type == ERR_HANDLER_WARNING, String(p_file ? p_file : ""), p_line, String(p_func ? p_func : ""));
}

struct McpCapturedErrors {
	Array errors;
	Array warnings;
};

static void _mcp_capture_cb(void *p_ud, const char *p_func, const char *p_file, int p_line, const char *p_error, const char *p_verbose_error, bool p_editor_notify, ErrorHandlerType p_type) {
	McpCapturedErrors *cap = static_cast<McpCapturedErrors *>(p_ud);
	if (!cap) {
		return;
	}
	Dictionary d;
	d["func"] = String(p_func ? p_func : "");
	d["file"] = String(p_file ? p_file : "");
	d["line"] = p_line;
	d["message"] = String(p_error ? p_error : "");
	if (p_verbose_error && *p_verbose_error) {
		d["details"] = String(p_verbose_error);
	}
	if (p_type == ERR_HANDLER_WARNING) {
		cap->warnings.append(d);
	} else {
		cap->errors.append(d);
	}
}

static void _mcp_capture_begin(ErrorHandlerList &r_handler, McpCapturedErrors &r_cap) {
	r_handler.errfunc = _mcp_capture_cb;
	r_handler.userdata = &r_cap;
	add_error_handler(&r_handler);
}

static void _mcp_capture_end(ErrorHandlerList &r_handler) {
	remove_error_handler(&r_handler);
}

// Human-readable summary of captured engine errors, with file:line when the
// engine reported it. Used by scene/resource validation failures.
static String _mcp_format_capture(const McpCapturedErrors &p_cap, int p_max = 12) {
	String out;
	int total = p_cap.errors.size();
	int shown = MIN(total, p_max);
	for (int i = 0; i < shown; i++) {
		Dictionary d = p_cap.errors[i];
		String file = d.get("file", String());
		int line = d.get("line", 0);
		out += "\n- " + String(d.get("message", String()));
		if (!file.is_empty() && file != "<unknown>") {
			out += vformat(" (%s:%d)", file, line);
		}
	}
	if (total > shown) {
		out += vformat("\n- ... (%d error lain)", total - shown);
	}
	if (total == 0) {
		out = String();
	}
	return out;
}

// Resolve "uid://..." to a res:// path; other paths pass through unchanged.
static String _mcp_resolve_uid_path(const String &p_path) {
	if (!p_path.begins_with("uid://")) {
		return p_path;
	}
	ResourceUID *uid = ResourceUID::get_singleton();
	if (!uid || !uid->has_id(uid->text_to_id(p_path))) {
		return p_path;
	}
	return uid->get_id_path(uid->text_to_id(p_path));
}

struct McpSceneCheck {
	bool ok = false;
	String reason;
	Ref<PackedScene> scene;
	McpCapturedErrors captured;
};

static McpSceneCheck _mcp_check_packed_scene(const String &p_path, bool p_replace_cache = false) {
	McpSceneCheck res;
	ErrorHandlerList handler;
	_mcp_capture_begin(handler, res.captured);
	Ref<PackedScene> ps = ResourceLoader::load(p_path, "PackedScene", p_replace_cache ? ResourceLoader::CACHE_MODE_REPLACE : ResourceLoader::CACHE_MODE_REUSE);
	_mcp_capture_end(handler);
	res.scene = ps;
	if (ps.is_null()) {
		res.reason = "ResourceLoader mengembalikan null (gagal parse/load)";
		return res;
	}
	if (!ps->can_instantiate()) {
		res.reason = "PackedScene tidak bisa di-instance (resource rusak/bergantung pada resource yang gagal dimuat)";
		return res;
	}
	res.ok = true;
	return res;
}

// ----------------------------------------------------------------- Helpers

static Node *_scene_root() {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return nullptr;
	}
	return ei->get_edited_scene_root();
}

static Node *_resolve_node(const String &p_path) {
	Node *root = _scene_root();
	if (!root) {
		return nullptr;
	}
	if (p_path.is_empty() || p_path == "." || p_path == "/") {
		return root;
	}
	String p = p_path.strip_edges();
	while (p.ends_with("/")) {
		p = p.substr(0, p.length() - 1);
	}
	if (p.is_empty()) {
		return root;
	}
	// 1) Scene-relative path, e.g. "MenuPanel/MenuBox" or "MainMenu".
	Node *n = root->get_node_or_null(NodePath(p));
	if (n) {
		return n;
	}
	if (p == root->get_name()) {
		return root;
	}
	// 2) First segment equals the scene root name or scene file base name
	// (clients often send "MainMenu/MenuPanel" or "/root/MainMenu/MenuPanel").
	String root_name = root->get_name();
	String root_file = root->get_scene_file_path().get_file().get_basename();
	Vector<String> segs = p.split("/");
	if (segs.size() >= 2 && (segs[0] == root_name || segs[0] == root_file)) {
		n = root->get_node_or_null(NodePath(p.substr(segs[0].length() + 1)));
		if (n) {
			return n;
		}
	}
	// 3) Tree-absolute path, e.g. "/root/@EditorNode@.../@SubViewport@.../MainMenu/MenuPanel".
	if (p.begins_with("/") && root->get_tree()) {
		n = root->get_tree()->get_root()->get_node_or_null(NodePath(p));
		if (n) {
			Node *check = n->get_parent();
			while (check) {
				if (check == root) {
					return n;
				}
				check = check->get_parent();
			}
		}
	}
	return nullptr;
}

static bool _has_project() {
	return ProjectSettings::get_singleton()->has_setting("application/config/name");
}

static String _scene_rel_path(Node *p_node) {
	Node *root = _scene_root();
	if (!root || !p_node) {
		return String();
	}
	return "/" + String(root->get_path_to(p_node));
}

static bool _wildcard_match(const String &p_pattern, const String &p_str) {
	if (!p_pattern.contains("*")) {
		return p_pattern == p_str;
	}
	Vector<String> parts = p_pattern.split("*");
	int idx = 0;
	for (int i = 0; i < parts.size(); i++) {
		String part = parts[i];
		if (part.is_empty()) {
			continue;
		}
		int found = p_str.find(part, idx);
		if (found == -1) {
			return false;
		}
		if (i == 0 && !p_str.begins_with(part)) {
			return false;
		}
		idx = found + part.length();
	}
	if (!p_pattern.ends_with("*") && !p_str.ends_with(parts[parts.size() - 1])) {
		return false;
	}
	return true;
}

static void _walk_assets(const String &p_dir, Array &r_out, const String &p_pattern, bool p_recursive, int p_depth) {
	if (p_depth > 32) {
		return;
	}
	Ref<DirAccess> d = DirAccess::open(p_dir);
	if (d.is_null()) {
		return;
	}
	d->list_dir_begin();
	String f = d->get_next();
	while (!f.is_empty()) {
		if (f == "." || f == "..") {
			f = d->get_next();
			continue;
		}
		String full = p_dir.path_join(f);
		if (d->current_is_dir()) {
			if (f == ".godot") {
				f = d->get_next();
				continue;
			}
			if (p_recursive) {
				_walk_assets(full, r_out, p_pattern, true, p_depth + 1);
			}
		} else {
			if (_wildcard_match(p_pattern, full.replace("res://", ""))) {
				Dictionary entry;
				entry["path"] = full.replace("res://", "");
				entry["size"] = FileAccess::get_size(full);
				r_out.append(entry);
			}
		}
		f = d->get_next();
	}
	d->list_dir_end();
	d.unref();
}

static void _walk_scene(Node *p_node, Node *p_root, Dictionary &r_out, bool p_include_all = false) {
	r_out["name"] = p_node->get_name();
	r_out["type"] = p_node->get_class();
	r_out["path"] = p_root->get_path_to(p_node);
	Ref<Script> scr = p_node->get_script();
	if (scr.is_valid()) {
		r_out["script"] = scr->get_path();
	}
	Dictionary props;
	if (p_node->has_method("get")) {
		bool ok = false;
		Variant v = p_node->get("position", &ok);
		if (ok && (v.get_type() == Variant::VECTOR2 || v.get_type() == Variant::VECTOR3)) {
			props["position"] = v;
		}
		v = p_node->get("rotation", &ok);
		if (ok) {
			props["rotation"] = v;
		}
		v = p_node->get("scale", &ok);
		if (ok && (v.get_type() == Variant::VECTOR2 || v.get_type() == Variant::VECTOR3)) {
			props["scale"] = v;
		}
		v = p_node->get("visible", &ok);
		if (ok && v.get_type() == Variant::BOOL) {
			props["visible"] = v;
		}
		v = p_node->get("text", &ok);
		if (ok && (v.get_type() == Variant::STRING || v.get_type() == Variant::STRING_NAME)) {
			props["text"] = v;
		}
	}
	if (!props.is_empty()) {
		r_out["properties"] = props;
	}
	if (p_include_all) {
		Node3D *n3d = Object::cast_to<Node3D>(p_node);
		if (n3d) {
			r_out["global_position"] = n3d->get_global_position();
		}
	}
	Array children;
	int n = p_node->get_child_count();
	for (int i = 0; i < n; i++) {
		Node *c = p_node->get_child(i);
		bool external = (c->get_owner() != p_root && c != p_root);
		if (!p_include_all && external) {
			continue;
		}
		if (String(c->get_name()).to_lower() == "editorpaint" && c->get_class() == "SubViewport") {
			continue;
		}
		Dictionary child;
		if (external) {
			child["external"] = true;
		}
		_walk_scene(c, p_root, child, p_include_all);
		children.append(child);
	}
	if (!children.is_empty()) {
		r_out["children"] = children;
	}
}

static void _append_icon(Dictionary &r_ret, const Ref<Image> &p_image) {
	PackedByteArray png = p_image->save_png_to_buffer();
	String b64 = CryptoCore::b64_encode_str(png.ptr(), png.size());
	Dictionary img;
	img["type"] = "image";
	img["data"] = b64;
	img["mimeType"] = "image/png";
	r_ret["content"] = Array{ img };
	r_ret["isError"] = false;
}

// ----------------------------------------------------------------- Tools

static Variant _tool_project_info(const Dictionary &p_args) {
	if (!_has_project()) {
		return mcp_tool_ret_error("Tidak ada proyek yang sedang terbuka.");
	}
	ProjectSettings *ps = ProjectSettings::get_singleton();
	Dictionary info;
	info["name"] = ps->get_setting("application/config/name", String());
	info["main_scene"] = ps->get_setting("application/run/main_scene", String());
	info["path"] = ProjectSettings::get_singleton()->globalize_path("res://");
	info["version"] = String("4.8-dev");
	return mcp_tool_ret_json(info);
}

static Variant _tool_list_assets(const Dictionary &p_args) {
	if (!_has_project()) {
		return mcp_tool_ret_error("Tidak ada proyek yang sedang terbuka.");
	}
	String pattern = p_args.get("pattern", "*");
	bool recursive = p_args.get("recursive", true);
	Array out;
	_walk_assets("res://", out, pattern, recursive, 0);
	return mcp_tool_ret_json(out);
}

static Variant _tool_read_file(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("File tidak ditemukan: %s", path));
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat membuka file: %s", path));
	}
	if (p_args.get("binary", false)) {
		uint64_t len = f->get_length();
		if (len == 0) {
			return mcp_tool_ret_error(vformat("File kosong: %s", path));
		}
		Vector<uint8_t> buf;
		buf.resize(len);
		if (f->get_buffer(buf.ptrw(), len) != (int64_t)len) {
			return mcp_tool_ret_error(vformat("Gagal membaca biner: %s", path));
		}
		Dictionary out;
		out["path"] = path;
		out["size"] = buf.size();
		out["base64"] = CryptoCore::b64_encode_str(buf.ptr(), buf.size());
		return mcp_tool_ret_json(out);
	}
	String content = f->get_as_text();
	if (p_args.get("json", false)) {
		Variant parsed = JSON::parse_string(content);
		if (parsed.get_type() != Variant::NIL) {
			return mcp_tool_ret_json(parsed);
		}
	}
	return mcp_tool_ret_text(content);
}

// Extract the uid="uid://..." value from a .tscn [gd_scene] header, or "".
static String _tscn_header_uid(const String &p_content) {
	int h = p_content.find("[gd_scene");
	if (h == -1) {
		return String();
	}
	int end = p_content.find("\n", h);
	if (end == -1) {
		end = p_content.length();
	}
	String header = p_content.substr(h, end - h);
	int p = header.find("uid=\"uid://");
	if (p == -1) {
		return String();
	}
	int q = header.find("\"", p + 5);
	if (q == -1) {
		return String();
	}
	return header.substr(p + 5, q - (p + 5));
}

// Rewrite the [gd_scene] header so its uid matches p_uid, inserting the
// attribute when missing and replacing it when it differs.
static String _tscn_set_header_uid(const String &p_content, const String &p_uid) {
	int h = p_content.find("[gd_scene");
	if (h == -1) {
		return p_content;
	}
	int end = p_content.find("\n", h);
	if (end == -1) {
		end = p_content.length();
	}
	String header = p_content.substr(h, end - h);
	// Remove every existing uid token first: it may sit inside or outside the
	// [gd_scene ...] brackets (the latter produced invalid headers before).
	int up = -1;
	while ((up = header.find("uid=")) != -1) {
		int q1 = header.find("\"", up + 4);
		int q2 = q1 == -1 ? -1 : header.find("\"", q1 + 1);
		if (q2 == -1) {
			int stop = up + 4;
			while (stop < header.length() && header[stop] != ' ' && header[stop] != ']') {
				stop++;
			}
			header = header.substr(0, up) + header.substr(stop);
		} else {
			header = header.substr(0, up) + header.substr(q2 + 1);
		}
		while (header.contains("  ")) {
			header = header.replace("  ", " ");
		}
	}
	int close = header.rfind("]");
	if (close == -1) {
		return p_content;
	}
	String attrs = header.substr(0, close).strip_edges();
	String tail = header.substr(close);
	String new_header = attrs + " uid=\"" + p_uid + "\"" + tail;
	return p_content.substr(0, h) + new_header + p_content.substr(end);
}

static Variant _tool_write_file(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	String content = p_args.get("content", String());
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	bool uid_preserved = false;
	if (path.ends_with(".tscn") && FileAccess::exists(path)) {
		Ref<FileAccess> of = FileAccess::open(path, FileAccess::READ);
		if (of.is_valid()) {
			String old_uid = _tscn_header_uid(of->get_as_text());
			if (!old_uid.is_empty() && _tscn_header_uid(content) != old_uid) {
				content = _tscn_set_header_uid(content, old_uid);
				uid_preserved = true;
			}
		}
	}
	// Ensure parent dirs exist.
	String dir = path.get_base_dir();
	if (!dir.is_empty() && dir != "." && !dir.begins_with("res://")) {
		DirAccess::make_dir_recursive_absolute(dir);
	} else if (dir.begins_with("res://")) {
		DirAccess::make_dir_recursive_absolute(ProjectSettings::get_singleton()->globalize_path(dir));
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat menulis file: %s", path));
	}
	f->store_string(content);
	f->close();
	_mcp_refresh_editor();
	if (uid_preserved) {
		return mcp_tool_ret_text(vformat("Berhasil menulis %d byte ke %s (UID scene asli dipertahankan)", content.utf8().length(), path));
	}
	return mcp_tool_ret_text(vformat("Berhasil menulis %d byte ke %s", content.utf8().length(), path));
}

static Variant _tool_get_project_setting(const Dictionary &p_args) {
	if (!_has_project()) {
		return mcp_tool_ret_error("Tidak ada proyek yang sedang terbuka.");
	}
	String name = p_args.get("name", String());
	if (name.is_empty()) {
		return mcp_tool_ret_error("Argumen 'name' wajib diisi.");
	}
	Variant value = ProjectSettings::get_singleton()->get_setting(name);
	if (value.get_type() == Variant::NIL) {
		return mcp_tool_ret_error(vformat("Setting tidak ditemukan: %s", name));
	}
	Dictionary out;
	out["name"] = name;
	out["value"] = value;
	return mcp_tool_ret_json(out);
}

static Variant _tool_set_project_setting(const Dictionary &p_args) {
	if (!_has_project()) {
		return mcp_tool_ret_error("Tidak ada proyek yang sedang terbuka.");
	}
	String name = p_args.get("name", String());
	if (name.is_empty()) {
		return mcp_tool_ret_error("Argumen 'name' wajib diisi.");
	}
	Variant value = p_args.get("value", Variant());
	ProjectSettings::get_singleton()->set_setting(name, value);
	if (p_args.get("save", true)) {
		ProjectSettings::get_singleton()->save();
		_mcp_refresh_editor();
	}
	return mcp_tool_ret_text(vformat("Setting '%s' diperbarui.", name));
}

static Variant _tool_get_scene_tree(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	Node *root = _scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	Dictionary tree;
	tree["scene_path"] = root->get_scene_file_path().is_empty() ? String("<untitled>") : root->get_scene_file_path();
	Dictionary r;
	bool expand = p_args.get("expand_instances", false);
	_walk_scene(root, root, r, expand);
	tree["root"] = r;
	return mcp_tool_ret_json(tree);
}

static Variant _tool_game_tree(const Dictionary &p_args) {
	(void)p_args;
	SceneTree *st = SceneTree::get_singleton();
	if (!st) {
		return mcp_tool_ret_error("SceneTree tidak tersedia.");
	}
	Node *root = st->get_current_scene();
	if (!root) {
		EditorInterface *ei = EditorInterface::get_singleton();
		if (ei && ei->is_playing_scene()) {
			return mcp_tool_ret_error("Game berjalan, tetapi hierarki scene game tidak dapat dibaca dari proses editor (game berjalan terpisah). Gunakan debugger_errors / errors_summary untuk error runtime.");
		}
		return mcp_tool_ret_error("Game tidak berjalan (tidak ada current scene).");
	}
	Dictionary tree;
	tree["scene_path"] = root->get_scene_file_path().is_empty() ? String("<runtime>") : root->get_scene_file_path();
	Dictionary r;
	_walk_scene(root, root, r, true);
	tree["root"] = r;
	return mcp_tool_ret_json(tree);
}

static Variant _tool_open_scene(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	String path = _mcp_resolve_uid_path(p_args.get("path", String()));
	if (path.is_empty() || !path.ends_with(".tscn") || !FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Scene tidak ditemukan: %s", path));
	}
	String norm = ProjectSettings::get_singleton()->localize_path(path);
	McpSceneCheck check = _mcp_check_packed_scene(norm, true);
	if (!check.ok) {
		return mcp_tool_ret_error(vformat("Scene gagal dibuka (invalid/corrupt): %s\nAlasan: %s%s", path, check.reason, _mcp_format_capture(check.captured)));
	}
	Node *current = ei->get_edited_scene_root();
	String current_path = current ? current->get_scene_file_path() : String();
	if (!current_path.is_empty() && (current_path == path || current_path == norm)) {
		return mcp_tool_ret_text(vformat("Scene sudah terbuka: %s", current_path));
	}
	ei->open_scene_from_path(norm);
	Node *root = ei->get_edited_scene_root();
	String opened = root ? root->get_scene_file_path() : String();
	if (!root || (opened != path && opened != norm)) {
		String shown = opened.is_empty() ? String() : vformat("\nEditor masih menampilkan: %s", opened);
		return mcp_tool_ret_error(vformat("Scene gagal dibuka: %s\nAlasan: editor tidak mengganti scene aktif (perubahan belum disimpan, atau loader menolak scene).%s%s", path, shown, _mcp_format_capture(check.captured)));
	}
	return mcp_tool_ret_text(vformat("Scene dibuka: %s", opened));
}

static Variant _tool_save_scene(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	String path = p_args.get("path", String());
	if (!path.is_empty()) {
		if (path.ends_with(".tscn") || path.ends_with(".scn")) {
			ei->save_scene_as(path);
		} else {
			return mcp_tool_ret_error("Path harus diakhiri .tscn atau .scn");
		}
	} else {
		ei->save_scene();
	}
	return mcp_tool_ret_text("Scene berhasil disimpan.");
}

static Variant _tool_create_scene(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	String root_class = p_args.get("root_class", "Node");
	String root_name = p_args.get("root_name", "Root");
	if (path.is_empty() || !path.ends_with(".tscn")) {
		return mcp_tool_ret_error("Missing 'path' (must end with .tscn).");
	}
	if (FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Scene sudah ada: %s", path));
	}
	String content = vformat("[gd_scene format=3]\n\n[node name=\"%s\" type=\"%s\"]\n", root_name, root_class);
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat menulis scene: %s", path));
	}
	f->store_string(content);
	f->close();
	EditorInterface *ei = EditorInterface::get_singleton();
	if (ei) {
		ei->open_scene_from_path(path);
	}
	_mcp_refresh_editor();
	return mcp_tool_ret_text(vformat("Scene dibuat: %s", path));
}

static Variant _tool_add_node(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String class_name = p_args.get("class", "Node");
	String name = p_args.get("name", String());
	String parent_path = p_args.get("parent", String());
	Node *parent = parent_path.is_empty() || parent_path == "." ? root : _resolve_node(parent_path);
	if (!parent) {
		return mcp_tool_ret_error(vformat("Parent tidak ditemukan: %s", parent_path));
	}
	if (!ClassDB::class_exists(class_name)) {
		return mcp_tool_ret_error(vformat("Class tidak ditemukan: %s", class_name));
	}
	Object *obj = ClassDB::instantiate(class_name);
	Node *node = Object::cast_to<Node>(obj);
	if (!node) {
		memdelete(obj);
		return mcp_tool_ret_error(vformat("Class bukan Node: %s", class_name));
	}
	String final_name = name.is_empty() ? class_name : name;
	node->set_name(final_name);
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: menambahkan node %s", final_name));
	ur->add_do_method(parent, "add_child", node, true);
	ur->add_do_method(node, "set_owner", root);
	ur->add_undo_method(node, "set_owner", (Object *)nullptr);
	ur->add_undo_method(parent, "remove_child", node);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Menambahkan %s \'%s\' di bawah %s", class_name, final_name, _scene_rel_path(parent)));
}

static Variant _tool_instance_node(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String scene_path = _mcp_resolve_uid_path(p_args.get("scene", String()));
	String name = p_args.get("name", String());
	String parent_path = p_args.get("parent", String());
	if (scene_path.is_empty() || !FileAccess::exists(scene_path)) {
		return mcp_tool_ret_error(vformat("Scene tidak ditemukan: %s", scene_path));
	}
	Node *parent = parent_path.is_empty() || parent_path == "." ? root : _resolve_node(parent_path);
	if (!parent) {
		return mcp_tool_ret_error(vformat("Parent tidak ditemukan: %s", parent_path));
	}
	String norm = ProjectSettings::get_singleton()->localize_path(scene_path);
	McpSceneCheck check = _mcp_check_packed_scene(norm, true);
	if (!check.ok) {
		return mcp_tool_ret_error(vformat("Gagal memuat scene (invalid/corrupt): %s\nAlasan: %s%s", scene_path, check.reason, _mcp_format_capture(check.captured)));
	}
	Node *node = check.scene->instantiate();
	if (!node) {
		return mcp_tool_ret_error(vformat("Gagal meng-instance: %s", scene_path));
	}
	if (!name.is_empty()) {
		node->set_name(name);
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: meng-instance %s", scene_path));
	ur->add_do_method(parent, "add_child", node, true);
	ur->add_do_method(node, "set_owner", root);
	ur->add_undo_method(node, "set_owner", (Object *)nullptr);
	ur->add_undo_method(parent, "remove_child", node);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Meng-instance \'%s\' sebagai \'%s\' di bawah %s", scene_path, node->get_name(), _scene_rel_path(parent)));
}

static Variant _tool_remove_node(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *node = _resolve_node(path);
	if (!node || node == root) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	Node *parent = node->get_parent();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: menghapus node %s", node->get_name()));
	ur->add_do_method(parent, "remove_child", node);
	ur->add_undo_method(parent, "add_child", node, true);
	ur->add_undo_method(node, "set_owner", root);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Node dihapus: %s", path));
}

static Variant _tool_rename_node(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	String path = p_args.get("path", String());
	String new_name = p_args.get("name", String());
	Node *node = _resolve_node(path);
	if (!node) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	String old_name = node->get_name();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: mengganti nama node %s", old_name));
	ur->add_do_method(node, "set_name", new_name);
	ur->add_undo_method(node, "set_name", old_name);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Diganti nama %s -> %s", path, new_name));
}

// Resolve a property name that may be a dynamic (runtime generated) property,
// e.g. "theme_override_styles" on Control, which is not in ClassDB but appears
// in get_property_list() as "theme_override_styles/<item>". Returns true when
// found; r_name receives the concrete property to read/write.
static bool _resolve_property(Node *p_node, const String &p_prop, String &r_name) {
	bool ok = false;
	p_node->get(p_prop, &ok);
	if (ok) {
		r_name = p_prop;
		return true;
	}
	List<PropertyInfo> pinfo;
	p_node->get_property_list(&pinfo);
	for (const PropertyInfo &E : pinfo) {
		if (E.name == p_prop) {
			r_name = p_prop;
			return true;
		}
		if (E.name.begins_with(p_prop + "/")) {
			r_name = E.name;
			return true;
		}
	}
	return false;
}

static Variant _tool_get_node_property(const Dictionary &p_args) {
	Node *node = _resolve_node(p_args.get("path", String()));
	if (!node) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	String prop = p_args.get("property", String());
	if (prop.is_empty()) {
		return mcp_tool_ret_error("Argumen 'property' wajib diisi.");
	}
	int colon = prop.find(":");
	if (colon != -1) {
		// Sub-name syntax: "environment:glow_enabled" -> get sub-resource lalu baca sub-property.
		String base = prop.substr(0, colon);
		String sub = prop.substr(colon + 1);
		String concrete;
		if (!_resolve_property(node, base, concrete)) {
			return mcp_tool_ret_error(vformat("Property tidak ditemukan: %s", base));
		}
		bool ok = false;
		Variant bv = node->get(concrete, &ok);
		if (!ok) {
			return mcp_tool_ret_error(vformat("Property tidak dapat dibaca: %s", concrete));
		}
		Object *obj = bv;
		if (!obj) {
			return mcp_tool_ret_error(vformat("Property bukan Object: %s", concrete));
		}
		Variant v = obj->get(sub, &ok);
		if (!ok) {
			return mcp_tool_ret_error(vformat("Sub-property tidak dapat dibaca: %s", prop));
		}
		Dictionary out;
		out["path"] = p_args.get("path", String());
		out["property"] = prop;
		out["value"] = v;
		return mcp_tool_ret_json(out);
	}
	String concrete;
	if (!_resolve_property(node, prop, concrete)) {
		return mcp_tool_ret_error(vformat("Property tidak ditemukan: %s", prop));
	}
	bool ok = false;
	Variant v = node->get(concrete, &ok);
	if (!ok) {
		return mcp_tool_ret_error(vformat("Property tidak dapat dibaca: %s", concrete));
	}
	Dictionary out;
	out["path"] = p_args.get("path", String());
	out["property"] = concrete;
	out["value"] = v;
	return mcp_tool_ret_json(out);
}

static Variant _tool_set_node_property(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *node = _resolve_node(p_args.get("path", String()));
	if (!ei || !node) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	String prop = p_args.get("property", String());
	if (prop.is_empty()) {
		return mcp_tool_ret_error("Argumen 'property' wajib diisi.");
	}
	Object *target = node;
	String concrete;
	int colon = prop.find(":");
	if (colon != -1) {
		// Sub-name syntax: "environment:glow_enabled" -> set pada sub-resource (undoable).
		String base = prop.substr(0, colon);
		String sub = prop.substr(colon + 1);
		String base_concrete;
		if (!_resolve_property(node, base, base_concrete)) {
			return mcp_tool_ret_error(vformat("Property tidak ditemukan: %s", base));
		}
		bool ok0 = false;
		Variant bv = node->get(base_concrete, &ok0);
		if (!ok0) {
			return mcp_tool_ret_error(vformat("Property tidak dapat dibaca: %s", base_concrete));
		}
		target = bv;
		if (!target) {
			return mcp_tool_ret_error(vformat("Property bukan Object: %s", base_concrete));
		}
		concrete = sub;
	} else if (!_resolve_property(node, prop, concrete)) {
		return mcp_tool_ret_error(vformat("Property tidak ditemukan: %s", prop));
	}
	Variant value = p_args.get("value", Variant());

	// Auto-convert {r,g,b,a} JSON to Color(r,g,b,a) for color properties
	if (prop.begins_with("color") || prop.begins_with("theme_override_colors")) {
		if (value.get_type() == Variant::DICTIONARY) {
			Dictionary d = value;
			float r = d.get("r", 0.0);
			float g = d.get("g", 0.0);
			float b = d.get("b", 0.0);
			float a = d.get("a", 1.0);
			if (r >= 0 && r <= 1 && g >= 0 && g <= 1 && b >= 0 && b <= 1 && a >= 0 && a <= 1) {
				value = Color(r, g, b, a);
			}
		}
	}

	// Auto-construct StyleBoxFlat resource from inline dict for theme_override_styles
	if (prop.begins_with("theme_override_styles")) {
		if (value.get_type() == Variant::DICTIONARY) {
			Dictionary d = value;
			if (d.has("type") && d["type"] == "StyleBoxFlat") {
				Ref<StyleBoxFlat> sb;
				sb.instantiate();
				if (d.has("bg_color")) {
					Variant bg = d["bg_color"];
					if (bg.get_type() == Variant::STRING) {
						sb->set_bg_color(Color(bg));
					} else if (bg.get_type() == Variant::COLOR) {
						sb->set_bg_color(bg);
					}
				}
						if (d.has("border_width")) {
			sb->set_border_width_all(d["border_width"]);
		}
		if (d.has("border_width_left")) {
			sb->set_border_width(SIDE_LEFT, d["border_width_left"]);
		}
		if (d.has("border_width_right")) {
			sb->set_border_width(SIDE_RIGHT, d["border_width_right"]);
		}
		if (d.has("border_width_top")) {
			sb->set_border_width(SIDE_TOP, d["border_width_top"]);
		}
		if (d.has("border_width_bottom")) {
			sb->set_border_width(SIDE_BOTTOM, d["border_width_bottom"]);
		}
		// Corner radii
		if (d.has("corner_radius")) {
			sb->set_corner_radius_all(d["corner_radius"]);
		}
		if (d.has("corner_radius_top_left") || d.has("corner_radius_top_right") ||
			d.has("corner_radius_bottom_left") || d.has("corner_radius_bottom_right")) {
			int tl = d.has("corner_radius_top_left") ? (int)d["corner_radius_top_left"] : 0;
			int tr = d.has("corner_radius_top_right") ? (int)d["corner_radius_top_right"] : 0;
			int br = d.has("corner_radius_bottom_right") ? (int)d["corner_radius_bottom_right"] : 0;
			int bl = d.has("corner_radius_bottom_left") ? (int)d["corner_radius_bottom_left"] : 0;
			sb->set_corner_radius_individual(tl, tr, br, bl);
		}
		// Expand margins
		if (d.has("expand_margin")) {
			sb->set_expand_margin_all(d["expand_margin"]);
		}
		if (d.has("expand_margin_left") || d.has("expand_margin_top") ||
			d.has("expand_margin_right") || d.has("expand_margin_bottom")) {
			float l = d.has("expand_margin_left") ? (float)d["expand_margin_left"] : 0.0f;
			float t = d.has("expand_margin_top") ? (float)d["expand_margin_top"] : 0.0f;
			float r = d.has("expand_margin_right") ? (float)d["expand_margin_right"] : 0.0f;
			float b = d.has("expand_margin_bottom") ? (float)d["expand_margin_bottom"] : 0.0f;
			sb->set_expand_margin_individual(l, t, r, b);
		}
	// Shadow
				if (d.has("shadow_color")) {
					Variant sc = d["shadow_color"];
					if (sc.get_type() == Variant::STRING) {
						sb->set_shadow_color(Color(sc));
					} else if (sc.get_type() == Variant::COLOR) {
						sb->set_shadow_color(sc);
					}
				}

				if (d.has("shadow_offset")) {
					Variant so = d["shadow_offset"];
					if (so.get_type() == Variant::DICTIONARY) {
						Dictionary sod = so;
						sb->set_shadow_offset(Vector2(sod.get("x", 0.0), sod.get("y", 0.0)));
					}
				}
				if (d.has("shadow_size")) {
					sb->set_shadow_size(d["shadow_size"]);
				}
				// Draw center
				if (d.has("draw_center")) {
					sb->set_draw_center(d["draw_center"]);
				}
				value = sb;
			}
		}
	}

	// Capture old value for undo.
	bool ok = false;
	Variant old = target->get(concrete, &ok);

	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: menetapkan %s.%s", p_args.get("path", String()), concrete));
	ur->add_do_method(target, "set", concrete, value);
	ur->add_undo_method(target, "set", concrete, old);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Menetapkan %s.%s", p_args.get("path", String()), concrete));
}

static Variant _tool_reparent_node(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	Node *node = _resolve_node(p_args.get("path", String()));
	Node *new_parent = _resolve_node(p_args.get("new_parent", String()));
	if (!node || node == root) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	if (!new_parent) {
		return mcp_tool_ret_error(vformat("Parent tidak ditemukan: %s", p_args.get("new_parent", String())));
	}
	Node *old_parent = node->get_parent();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: memindahkan %s", node->get_name()));
	ur->add_do_method(new_parent, "add_child", node, true);
	ur->add_do_method(node, "set_owner", root);
	ur->add_undo_method(old_parent, "add_child", node, true);
	ur->add_undo_method(node, "set_owner", root);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Memindahkan %s di bawah %s", node->get_name(), _scene_rel_path(new_parent)));
}

static Variant _tool_read_script(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Script tidak ditemukan: %s", path));
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat membuka script: %s", path));
	}
	return mcp_tool_ret_text(f->get_as_text());
}

static Variant _tool_write_script(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	String content = p_args.get("content", String());
	if (path.is_empty() || !path.ends_with(".gd")) {
		return mcp_tool_ret_error("'path' harus diakhiri .gd");
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::WRITE);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat menulis script: %s", path));
	}
	f->store_string(content);
	f->close();
	_mcp_refresh_editor();
	return mcp_tool_ret_text(vformat("Script ditulis: %s (%d byte)", path, content.utf8().length()));
}

static Variant _tool_attach_script(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *node = _resolve_node(p_args.get("path", String()));
	if (!ei || !node) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	String script_path = p_args.get("script", String());
	if (script_path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'script' (path) wajib diisi.");
	}
	if (!FileAccess::exists(script_path)) {
		Ref<FileAccess> f = FileAccess::open(script_path, FileAccess::WRITE);
		if (f.is_null()) {
			return mcp_tool_ret_error(vformat("Tidak dapat membuat script: %s", script_path));
		}
		f->store_string("extends Node\n");
		f->close();
	}
	Ref<Script> script = ResourceLoader::load(script_path);
	if (script.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat memuat script: %s", script_path));
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: melampirkan %s ke %s", script_path, node->get_path()));
	ur->add_do_method(node, "set_script", script);
	ur->add_undo_method(node, "set_script", (Object *)nullptr);
	ur->commit_action();
	_mcp_refresh_editor();
	return mcp_tool_ret_text(vformat("Script %s dilampirkan ke %s", script_path, node->get_path()));
}

static String s_mcp_last_run_scene;

static Variant _mcp_run_scene_checked(EditorInterface *p_ei, const String &p_path) {
	if (p_ei->is_playing_scene()) {
		return mcp_tool_ret_error("Game sudah berjalan.");
	}
	if (p_path.is_empty() || !FileAccess::exists(p_path)) {
		return mcp_tool_ret_error(vformat("Scene tidak ditemukan: %s", p_path));
	}
	McpSceneCheck check = _mcp_check_packed_scene(p_path, true);
	if (!check.ok) {
		return mcp_tool_ret_error(vformat("Scene gagal dijalankan (invalid/corrupt): %s\nAlasan: %s%s", p_path, check.reason, _mcp_format_capture(check.captured)));
	}
	s_mcp_last_run_scene = p_path;
	p_ei->play_custom_scene(p_path);
	return mcp_tool_ret_text(vformat("Memulai scene %s", p_path));
}

static Variant _tool_run_main_scene(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	String main_scene = _mcp_resolve_uid_path(ProjectSettings::get_singleton()->get_setting("application/run/main_scene", String()));
	if (main_scene.is_empty()) {
		return mcp_tool_ret_error("Main scene belum disetel di project.godot (application/run/main_scene).");
	}
	if (ei->is_playing_scene()) {
		return mcp_tool_ret_error("Game sudah berjalan.");
	}
	McpSceneCheck check = _mcp_check_packed_scene(main_scene, true);
	if (!check.ok) {
		return mcp_tool_ret_error(vformat("Main scene gagal dijalankan (invalid/corrupt): %s\nAlasan: %s%s", main_scene, check.reason, _mcp_format_capture(check.captured)));
	}
	s_mcp_last_run_scene = main_scene;
	ei->play_main_scene();
	return mcp_tool_ret_text(vformat("Memulai main scene: %s", main_scene));
}

static Variant _tool_run_custom_scene(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	String path = _mcp_resolve_uid_path(p_args.get("path", String()));
	String norm = ProjectSettings::get_singleton()->localize_path(path);
	return _mcp_run_scene_checked(ei, norm);
}

static Variant _tool_stop_game(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	if (!ei->is_playing_scene()) {
		return mcp_tool_ret_text("Game tidak sedang berjalan.");
	}
	ei->stop_playing_scene();
	return mcp_tool_ret_text("Game dihentikan.");
}

static Variant _tool_game_state(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	Dictionary st;
	st["playing"] = ei->is_playing_scene();
	Node *root = _scene_root();
	if (root) {
		st["current_scene"] = root->get_scene_file_path();
	}
	if (ei->is_playing_scene()) {
		String playing = s_mcp_last_run_scene;
		if (playing.is_empty()) {
			playing = _mcp_resolve_uid_path(ProjectSettings::get_singleton()->get_setting("application/run/main_scene", String()));
		}
		st["playing_scene"] = playing;
	} else {
		st["playing_scene"] = String();
	}
	Engine *eng = Engine::get_singleton();
	st["fps"] = eng ? Math::snapped(eng->get_frames_per_second(), 0.1) : 0.0;
	return mcp_tool_ret_json(st);
}

static Key _key_from_name(const String &p_name) {
	if (p_name.is_empty()) {
		return Key::NONE;
	}
	if (p_name.is_valid_int()) {
		return (Key)p_name.to_int();
	}
	String n = p_name.to_upper();
	if (n.length() == 1 && n[0] >= 'A' && n[0] <= 'Z') {
		return (Key)(Key::A + (n[0] - 'A'));
	}
	if (n.length() == 1 && n[0] >= '0' && n[0] <= '9') {
		return (Key)(Key::KEY_0 + (n[0] - '0'));
	}
	struct KeyName {
		const char *name;
		Key key;
	};
	static const KeyName names[] = {
		{ "SPACE", Key::SPACE }, { "ENTER", Key::ENTER }, { "RETURN", Key::ENTER }, { "ESCAPE", Key::ESCAPE },
		{ "TAB", Key::TAB }, { "SHIFT", Key::SHIFT }, { "CTRL", Key::CTRL }, { "CONTROL", Key::CTRL },
		{ "ALT", Key::ALT }, { "LEFT", Key::LEFT }, { "RIGHT", Key::RIGHT }, { "UP", Key::UP }, { "DOWN", Key::DOWN },
		{ "BACKSPACE", Key::BACKSPACE }, { "DELETE", Key::KEY_DELETE }, { "HOME", Key::HOME }, { "END", Key::END },
		{ "PAGEUP", Key::PAGEUP }, { "PAGEDOWN", Key::PAGEDOWN }, { "F1", Key::F1 }, { "F2", Key::F2 },
		{ "F3", Key::F3 }, { "F4", Key::F4 }, { "F5", Key::F5 }, { "F6", Key::F6 }, { "F7", Key::F7 },
		{ "F8", Key::F8 }, { "F9", Key::F9 }, { "F10", Key::F10 }, { "F11", Key::F11 }, { "F12", Key::F12 },
	};
	for (const KeyName &kn : names) {
		if (n == kn.name) {
			return kn.key;
		}
	}
	return Key::NONE;
}

static Variant _tool_send_input(const Dictionary &p_args) {
	Input *in = Input::get_singleton();
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!in || !ei) {
		return mcp_tool_ret_error("Input tidak tersedia.");
	}
	String kind = p_args.get("kind", "action");
	if (kind == "action") {
		String action = p_args.get("action", String());
		if (action.is_empty()) {
			return mcp_tool_ret_error("Argumen 'action' wajib diisi.");
		}
		if (p_args.get("pressed", true)) {
			in->action_press(action);
		} else {
			in->action_release(action);
		}
		return mcp_tool_ret_text(vformat("Aksi %s %s", action, p_args.get("pressed", true) ? "ditekan" : "dilepas"));
	}
	if (kind == "key") {
		Key keycode = _key_from_name(p_args.get("key", String()));
		if (keycode == Key::NONE) {
			return mcp_tool_ret_error(vformat("Nama key tidak dikenal: %s", p_args.get("key", String())));
		}
		Ref<InputEventKey> ev = memnew(InputEventKey);
		ev->set_keycode(keycode);
		ev->set_physical_keycode(keycode);
		ev->set_pressed(p_args.get("pressed", true));
		in->parse_input_event(ev);
		return mcp_tool_ret_text(vformat("Key %s %s", p_args.get("key", String()), p_args.get("pressed", true) ? "ditekan" : "dilepas"));
	}
	if (kind == "mouse_button") {
		Ref<InputEventMouseButton> ev = memnew(InputEventMouseButton);
		ev->set_button_index((MouseButton)(int)p_args.get("button", 1));
		ev->set_pressed(p_args.get("pressed", true));
		if (p_args.has("position")) {
			Array pos = p_args["position"];
			if (pos.size() >= 2) {
				ev->set_position(Vector2(pos[0], pos[1]));
				ev->set_global_position(Vector2(pos[0], pos[1]));
			}
		}
		in->parse_input_event(ev);
		return mcp_tool_ret_text("Tombol mouse dikirim.");
	}
	return mcp_tool_ret_error(vformat("Jenis input tidak dikenal: %s", kind));
}

static AABB _mcp_node_aabb(Node *p_node) {
	AABB ab;
	bool has = false;
	Array stack;
	stack.push_back(p_node);
	while (!stack.is_empty()) {
		Node *n = Object::cast_to<Node>(stack.pop_back());
		if (!n) {
			continue;
		}
		VisualInstance3D *vi = Object::cast_to<VisualInstance3D>(n);
		if (vi) {
			AABB a = vi->get_global_transform().xform(vi->get_aabb());
			if (!has) {
				ab = a;
				has = true;
			} else {
				ab = ab.merge(a);
			}
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			stack.push_back(n->get_child(i));
		}
	}
	return has ? ab : AABB();
}

static Variant _tool_screenshot(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	String source = p_args.get("source", "editor");
	int max_width = int(p_args.get("max_width", 0));
	String save_path = p_args.get("save_path", String());
	bool hide_gizmos = p_args.get("hide_gizmos", false);
	String focus_node = p_args.get("focus_node", String());
	String actual = "editor";
	Ref<Image> img;
	bool playing = ei->is_playing_scene();
	if (source == "window") {
		// Jendela utama editor (seluruh UI: toolbar, dock, dialog). Untuk
		// screenshot UI seperti tombol toolbar; pakai max_width agar ringan.
		Control *base = ei->get_base_control();
		Window *mw = base ? base->get_window() : nullptr;
		if (mw) {
			img = mw->get_texture()->get_image();
			actual = "window";
		}
	} else if ((source == "game" || source == "game2d") && playing) {
		Window *w = SceneTree::get_singleton()->get_root();
		if (w) {
			img = w->get_texture()->get_image();
			actual = "game";
		}
	} else if (source == "game2d") {
		return mcp_tool_ret_error("Game tidak berjalan (source=game2d butuh play).");
	}
	Node3DEditorViewport *evp = nullptr;
	if (img.is_null()) {
		if (source == "2d") {
			SubViewport *vp = ei->get_editor_viewport_2d();
			if (vp) {
				img = vp->get_texture()->get_image();
			}
			actual = "editor_2d";
		} else {
			SubViewport *vp = ei->get_editor_viewport_3d();
			Node3DEditor *ne = Node3DEditor::get_singleton();
			if (ne) {
				evp = ne->get_editor_viewport(0);
			}
			if (hide_gizmos && evp) {
				evp->set_overlays_hidden(true);
			}
			if (vp) {
				img = vp->get_texture()->get_image();
			}
			if (hide_gizmos && evp) {
				evp->set_overlays_hidden(false);
			}
			actual = "editor";
		}
	}
	if (img.is_null() || img->is_empty()) {
		if (hide_gizmos && evp) {
			evp->set_overlays_hidden(false);
		}
		return mcp_tool_ret_error("Tidak dapat mengambil screenshot (apakah viewport tersedia?).");
	}
	// focus_node: crop ke AABB global node (tanpa gerakkan kamera).
	if (!focus_node.is_empty() && actual != "game") {
		Node *target = _resolve_node(focus_node);
		SubViewport *vp = ei->get_editor_viewport_3d();
		Camera3D *cam = vp ? vp->get_camera_3d() : nullptr;
		if (target && cam) {
			AABB ab = _mcp_node_aabb(target);
			if (ab.size.length() > 0.0001) {
				Vector2 lo(1e9, 1e9), hi(-1e9, -1e9);
				int vis = 0;
				for (int i = 0; i < 8; i++) {
					Vector3 p(
							ab.position.x + ((i & 1) ? ab.size.x : 0.0),
							ab.position.y + ((i & 2) ? ab.size.y : 0.0),
							ab.position.z + ((i & 4) ? ab.size.z : 0.0));
					if (cam->is_position_behind(p)) {
						continue;
					}
					Vector2 s = cam->unproject_position(p);
					lo.x = MIN(lo.x, s.x);
					lo.y = MIN(lo.y, s.y);
					hi.x = MAX(hi.x, s.x);
					hi.y = MAX(hi.y, s.y);
					vis++;
				}
				if (vis > 0) {
					float pad_x = (hi.x - lo.x) * 0.1 + 8.0;
					float pad_y = (hi.y - lo.y) * 0.1 + 8.0;
					Rect2i region(
							MAX(0, int(lo.x - pad_x)), MAX(0, int(lo.y - pad_y)),
							MIN(img->get_width(), int(hi.x + pad_x)) - MAX(0, int(lo.x - pad_x)),
							MIN(img->get_height(), int(hi.y + pad_y)) - MAX(0, int(lo.y - pad_y)));
					if (region.size.x > 8 && region.size.y > 8) {
						img = img->get_region(region);
					}
				}
			}
		}
	}
	if (max_width > 0 && img->get_width() > max_width) {
		int nh = int((float)img->get_height() * max_width / img->get_width());
		img->resize(max_width, MAX(nh, 1));
	}
	if (!save_path.is_empty()) {
		if (!save_path.ends_with(".png")) {
			return mcp_tool_ret_error("save_path harus diakhiri .png");
		}
		if (img->save_png(save_path) != OK) {
			return mcp_tool_ret_error(vformat("Gagal menyimpan screenshot: %s", save_path));
		}
		_mcp_refresh_editor();
		Dictionary out;
		out["saved"] = save_path;
		out["actual_source"] = actual;
		return mcp_tool_ret_json(out);
	}
	Dictionary ret;
	_append_icon(ret, img);
	ret["actual_source"] = actual;
	return ret;
}

// ----------------------------------------------------- godot-ai style tools

static String _tool_op(const Dictionary &p_args, const String &p_default = String()) {
	return p_args.get("op", p_default);
}

static String _unknown_op(const String &p_op, const String &p_valid) {
	return vformat("Operasi '%s' tidak dikenal. Operasi valid: %s", p_op, p_valid);
}

static Variant _tool_editor_state(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	McpServer *s = McpServer::get_singleton();
	Dictionary st;
	String readiness = "ready";
	if (ei) {
		if (ei->get_resource_filesystem()->is_scanning()) {
			readiness = "importing";
		} else if (ei->is_playing_scene()) {
			readiness = "playing";
		} else if (ei->get_edited_scene_root() == nullptr) {
			readiness = "no_scene";
		}
	}
	st["readiness"] = readiness;
	if (ei) {
		st["playing"] = ei->is_playing_scene();
		Node *root = ei->get_edited_scene_root();
		if (root) {
			st["current_scene"] = root->get_scene_file_path();
		}
	}
	st["server_running"] = s ? s->is_running() : false;
	st["url"] = s ? s->get_public_mcp_url() : String();
	st["port"] = s ? s->get_port() : -1;
	st["enabled"] = s ? s->get_enabled() : false;
	st["godot_version"] = Engine::get_singleton()->get_version_info().get("string", String());
	return mcp_tool_ret_json(st);
}

static Variant _tool_editor_mobile_info(const Dictionary &p_args) {
	Dictionary info;
	DisplayServer *ds = DisplayServer::get_singleton();
	if (ds) {
		info["touchscreen_available"] = ds->is_touchscreen_available();
		info["screen_size"] = ds->screen_get_size();
		info["usable_screen_rect"] = ds->screen_get_usable_rect();
		info["screen_dpi"] = ds->screen_get_dpi();
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	if (ei && ei->get_base_control()) {
		info["editor_viewport_size"] = ei->get_base_control()->get_size();
	}
	EditorSettings *es = EditorSettings::get_singleton();
	if (es) {
		Dictionary touch;
		static const char *touch_keys[] = {
			"interface/touchscreen/enable_touch_optimizations",
			"interface/touchscreen/enable_long_press_as_right_click",
			"interface/touchscreen/enable_pan_and_scale_gestures",
			"interface/touchscreen/haptic_on_long_press",
			"interface/touchscreen/scale_gizmo_handles",
			"interface/touchscreen/touch_actions_panel"
		};
		for (const char *key : touch_keys) {
			String setting = key;
			if (es->has_setting(setting)) {
				touch[setting] = es->get_setting(setting);
			}
		}
		info["touch_settings"] = touch;
	}
	return mcp_tool_ret_json(info);
}

static Variant _session_info() {
	Dictionary d;
	d["status"] = "active";
	d["project_path"] = ProjectSettings::get_singleton() ? ProjectSettings::get_singleton()->globalize_path("res://") : String();
	d["godot_version"] = Engine::get_singleton()->get_version_info().get("string", String());
	Node *root = _scene_root();
	if (root) {
		d["current_scene"] = root->get_scene_file_path();
	}
	return d;
}

static Variant _tool_session_activate(const Dictionary &p_args) {
	return mcp_tool_ret_json(_session_info());
}

static Variant _tool_session_manage(const Dictionary &p_args) {
	String op = _tool_op(p_args, "info");
	if (op == "info" || op == "activate") {
		return mcp_tool_ret_json(_session_info());
	}
	return mcp_tool_ret_error(_unknown_op(op, "info|activate"));
}

static Variant _tool_node_manage(const Dictionary &p_args) {
	String op = _tool_op(p_args, "remove");
	if (op == "remove") {
		return _tool_remove_node(p_args);
	}
	if (op == "rename") {
		return _tool_rename_node(p_args);
	}
	if (op == "reparent") {
		return _tool_reparent_node(p_args);
	}
	return mcp_tool_ret_error(_unknown_op(op, "remove|rename|reparent"));
}

static Variant _tool_scene_manage(const Dictionary &p_args) {
	String op = _tool_op(p_args, "create");
	if (op == "create") {
		return _tool_create_scene(p_args);
	}
	return mcp_tool_ret_error(_unknown_op(op, "create"));
}

static Variant _tool_filesystem_manage(const Dictionary &p_args) {
	String op = _tool_op(p_args, "read");
	if (op == "read") {
		return _tool_read_file(p_args);
	}
	if (op == "write") {
		return _tool_write_file(p_args);
	}
	if (op == "list") {
		return _tool_list_assets(p_args);
	}
	if (op == "remove") {
		String path = p_args.get("path", String());
		bool confirm = p_args.get("confirm", false);
		if (path.is_empty()) {
			return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
		}
		if (!confirm) {
			return mcp_tool_ret_error("Hapus file butuh confirm=true.");
		}
		if (!FileAccess::exists(path) && !DirAccess::exists(path)) {
			return mcp_tool_ret_error(vformat("Path tidak ditemukan: %s", path));
		}
		Error err = DirAccess::remove_absolute(path);
		if (err != OK) {
			return mcp_tool_ret_error(vformat("Gagal menghapus %s (err %d). Direktori harus kosong.", path, (int)err));
		}
		_mcp_refresh_editor();
		return mcp_tool_ret_text(vformat("Dihapus: %s", path));
	}
	if (op == "move" || op == "rename") {
		String path = p_args.get("path", String());
		String dest = p_args.get("dest", String());
		if (dest.is_empty()) {
			dest = p_args.get("new_path", String());
		}
		if (path.is_empty() || dest.is_empty()) {
			return mcp_tool_ret_error("Argumen 'path' dan 'dest' wajib diisi.");
		}
		if (!FileAccess::exists(path)) {
			return mcp_tool_ret_error(vformat("File tidak ditemukan: %s", path));
		}
		Error err = DirAccess::rename_absolute(path, dest);
		if (err != OK) {
			return mcp_tool_ret_error(vformat("Gagal memindah %s -> %s (err %d).", path, dest, (int)err));
		}
		_mcp_refresh_editor();
		return mcp_tool_ret_text(vformat("Dipindah: %s -> %s", path, dest));
	}
	return mcp_tool_ret_error(_unknown_op(op, "read|write|list|remove|move"));
}

static Variant _tool_script_patch(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	String find = p_args.get("find", String());
	String replace = p_args.get("replace", String());
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	if (find.is_empty()) {
		return mcp_tool_ret_error("Argumen 'find' wajib diisi.");
	}
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Script tidak ditemukan: %s", path));
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat membuka script: %s", path));
	}
	String content = f->get_as_text();
	f->close();
	bool all = p_args.get("all", false);
	int count = 0;
	int idx = 0;
	while (true) {
		int pos = content.find(find, idx);
		if (pos == -1) {
			break;
		}
		content = content.substr(0, pos) + replace + content.substr(pos + find.length());
		idx = pos + replace.length();
		count++;
		if (!all) {
			break;
		}
	}
	if (count == 0) {
		return mcp_tool_ret_error(vformat("Pola tidak ditemukan di %s", path));
	}
	Ref<FileAccess> w = FileAccess::open(path, FileAccess::WRITE);
	if (w.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat menulis script: %s", path));
	}
	w->store_string(content);
	w->close();
	_mcp_refresh_editor();
	return mcp_tool_ret_text(vformat("Ditambal %s (%d penggantian)", path, count));
}

static Variant _tool_project_manage(const Dictionary &p_args) {
	String op = _tool_op(p_args, "info");
	if (op == "info") {
		return _tool_project_info(p_args);
	}
	if (op == "get_setting") {
		return _tool_get_project_setting(p_args);
	}
	if (op == "set_setting") {
		return _tool_set_project_setting(p_args);
	}
	if (op == "reimport") {
		String path = p_args.get("path", String());
		if (path.is_empty() || !FileAccess::exists(path)) {
			return mcp_tool_ret_error(vformat("File tidak ditemukan: %s", path));
		}
		EditorFileSystem *efs = EditorFileSystem::get_singleton();
		if (!efs) {
			return mcp_tool_ret_error("EditorFileSystem tidak tersedia.");
		}
		Vector<String> files;
		files.push_back(path);
		efs->reimport_files(files);
		return mcp_tool_ret_text(vformat("Reimport diminta: %s", path));
	}
	return mcp_tool_ret_error(_unknown_op(op, "info|get_setting|set_setting|reimport"));
}

static Variant _tool_project_run(const Dictionary &p_args) {
	String op = _tool_op(p_args, "play");
	if (op == "play" || op == "run") {
		return _tool_run_main_scene(p_args);
	}
	if (op == "run_scene" || op == "run_custom") {
		return _tool_run_custom_scene(p_args);
	}
	if (op == "stop" || op == "quit") {
		return _tool_stop_game(p_args);
	}
	if (op == "state") {
		return _tool_game_state(p_args);
	}
	return mcp_tool_ret_error(_unknown_op(op, "play|run_scene|stop|state"));
}

static Variant _tool_game_manage(const Dictionary &p_args) {
	String op = _tool_op(p_args, "state");
	if (op == "state") {
		return _tool_game_state(p_args);
	}
	if (op == "send_action") {
		Dictionary a = p_args;
		a["kind"] = "action";
		return _tool_send_input(a);
	}
	if (op == "send_key") {
		Dictionary a = p_args;
		a["kind"] = "key";
		return _tool_send_input(a);
	}
	if (op == "send_mouse") {
		Dictionary a = p_args;
		a["kind"] = "mouse_button";
		return _tool_send_input(a);
	}
	if (op == "input") {
		return _tool_send_input(p_args);
	}
	return mcp_tool_ret_error(_unknown_op(op, "state|send_action|send_key|send_mouse|input"));
}

static Variant _tool_batch_execute(const Dictionary &p_args) {
	McpServer *s = McpServer::get_singleton();
	Variant ops_v = p_args.get("operations", Variant());
	Array ops;
	if (ops_v.get_type() == Variant::ARRAY) {
		ops = ops_v;
	} else if (ops_v.get_type() == Variant::STRING) {
		// Parse JSON string if operations sent as JSON string.
		Variant parsed = JSON::parse_string(ops_v);
		if (parsed.get_type() == Variant::ARRAY) {
			ops = parsed;
		}
	}
	if (ops.is_empty() && p_args.has("tools")) {
		ops = p_args.get("tools", Array());
	}
	if (ops.is_empty()) {
		return mcp_tool_ret_error("Missing 'operations' (array of {'tool': name, 'arguments': ...}). Gunakan bentuk: {\"operations\": [{\"tool\": \"...\", \"arguments\": {...}}]} atau kirim langsung array sebagai arguments.");
	}
	bool stop_on_error = p_args.get("stop_on_error", true);
	Array results;
	for (int i = 0; i < ops.size(); i++) {
		Variant v = ops[i];
		if (v.get_type() != Variant::DICTIONARY) {
			results.append(mcp_tool_ret_error(vformat("operations[%d] bukan sebuah objek", i)));
			if (stop_on_error) {
				break;
			}
			continue;
		}
		Dictionary op = v;
		String tool = op.get("tool", String());
		if (tool.is_empty()) {
			tool = op.get("name", String());
		}
		if (tool.is_empty()) {
			results.append(mcp_tool_ret_error(vformat("operations[%d] tidak memiliki \'tool\'", i)));
			if (stop_on_error) {
				break;
			}
			continue;
		}
		Dictionary args = op.get("arguments", Dictionary());
		if (args.is_empty() && op.has("args")) {
			Variant alt = op.get("args", Variant());
			if (alt.get_type() == Variant::DICTIONARY) {
				args = alt;
			}
		}
		Dictionary res = s->execute_tool(tool, args);
		results.append(res);
		if (stop_on_error && bool(res.get("isError", false))) {
			break;
		}
	}
	Dictionary out;
	Dictionary content_item;
	content_item["type"] = "text";
	content_item["text"] = JSON::stringify(results);
	out["content"] = Array{ content_item };
	out["isError"] = false;
	out["results"] = results;
	return out;
}

static Array _mcp_log_read_lines(const String &p_level, int p_limit, double p_since_msec, bool p_clear) {
	bool want_error = p_level == "all" || p_level == "error";
	bool want_warning = p_level == "all" || p_level == "warning";
	bool want_info = p_level == "all" || p_level == "info";
	Array lines;
	std::lock_guard<std::mutex> lk(mcp_log_mu);
	for (const McpLogLine &l : mcp_log_ring) {
		bool keep = l.is_error ? want_error : (l.is_warning ? want_warning : want_info);
		if (!keep) {
			continue;
		}
		if (p_since_msec > 0 && (double)l.msec < p_since_msec) {
			continue;
		}
		Dictionary d;
		d["level"] = l.is_error ? "error" : (l.is_warning ? "warning" : "info");
		d["text"] = l.text;
		d["msec"] = (double)l.msec;
		if (!l.file.is_empty()) {
			d["file"] = l.file;
		}
		if (l.line > 0) {
			d["line"] = l.line;
		}
		if (!l.function.is_empty()) {
			d["function"] = l.function;
		}
		lines.append(d);
	}
	if (p_limit > 0 && lines.size() > p_limit) {
		Array tail;
		for (int i = lines.size() - p_limit; i < lines.size(); i++) {
			tail.append(lines[i]);
		}
		lines = tail;
	}
	if (p_clear) {
		mcp_log_ring.clear();
	}
	return lines;
}

static Variant _tool_logs_read(const Dictionary &p_args) {
	String level = p_args.get("level", "all");
	int limit = (int)p_args.get("limit", 0);
	double since_msec = (double)p_args.get("since_msec", 0.0);
	bool clear = p_args.get("clear", false);
	return mcp_tool_ret_json(_mcp_log_read_lines(level, limit, since_msec, clear));
}

static int _mcp_debugger_clear() {
	EditorDebuggerNode *edn = EditorDebuggerNode::get_singleton();
	if (!edn) {
		return 0;
	}
	int cleared = 0;
	for (int i = 0; i < 32; i++) { // Sessions are a small fixed set of tabs.
		ScriptEditorDebugger *dbg = edn->get_debugger(i);
		if (!dbg) {
			break;
		}
		dbg->clear_errors_list();
		cleared++;
	}
	return cleared;
}

static Array _mcp_debugger_sessions(const String &p_level, bool p_dedup, int p_limit, bool p_want_stack) {
	Array out;
	EditorDebuggerNode *edn = EditorDebuggerNode::get_singleton();
	if (!edn) {
		return out;
	}
	for (int i = 0; i < 32; i++) { // Sessions are a small fixed set of tabs.
		ScriptEditorDebugger *dbg = edn->get_debugger(i);
		if (!dbg) {
			break;
		}
		Dictionary session;
		session["session"] = i;
		session["active"] = dbg->is_session_active();
		session["error_count"] = dbg->get_error_count();
		session["warning_count"] = dbg->get_warning_count();
		Array entries;
		Dictionary seen;
		int added = 0;
		Tree *tree = dbg->get_errors_tree();
		if (tree && tree->get_root()) {
			TreeItem *item = tree->get_root()->get_first_child();
			while (item) {
				String lv = item->has_meta("_is_warning") ? "warning" : "error";
				if ((p_level == "error" && lv != "error") || (p_level == "warning" && lv != "warning")) {
					item = item->get_next();
					continue;
				}
				if (p_limit > 0 && added >= p_limit) {
					break;
				}
				Dictionary e;
				e["level"] = lv;
				e["time"] = item->get_text(0);
				e["message"] = item->get_text(1);
				Array details;
				TreeItem *child = item->get_first_child();
				while (child) {
					// Kolom 0: info umum; kolom 1: frame callstack
					// ("file:line @ func") yang selama ini terbuang.
					String t0 = child->get_text(0);
					String t1 = child->get_text(1);
					if (!t0.is_empty()) {
						details.append(t0);
					}
					if (!t1.is_empty()) {
						details.append("at " + t1);
					}
					child = child->get_next();
				}
				if (!details.is_empty()) {
					e["details"] = details;
				}
				if (p_dedup) {
					String key = lv + "|" + String(e["message"]) + "|" + JSON::stringify(details);
					if (seen.has(key)) {
						Dictionary prev = entries[int(seen[key])];
						prev["count"] = int(prev.get("count", 1)) + 1;
						item = item->get_next();
						continue;
					}
					seen[key] = entries.size();
					e["count"] = 1;
				}
				entries.append(e);
				added++;
				item = item->get_next();
			}
		}
		session["entries"] = entries;
		if (p_want_stack) {
			Array frames;
			Tree *sdump = dbg->get_stack_dump();
			if (sdump && sdump->get_root()) {
				TreeItem *sitem = sdump->get_root()->get_first_child();
				while (sitem) {
					Dictionary meta = sitem->get_metadata(0);
					if (!meta.is_empty()) {
						frames.append(meta);
					} else {
						frames.append(sitem->get_text(0));
					}
					sitem = sitem->get_next();
				}
			}
			session["stack"] = frames;
			session["paused"] = !frames.is_empty();
		}
		out.append(session);
	}
	return out;
}

static Variant _tool_debugger_errors(const Dictionary &p_args) {
	// Reads the editor Debugger panel: errors/warnings reported by a running
	// game (which are delivered over the debugger protocol and are NOT seen
	// by the in-process error handler used by logs_read).
	// Args: level (all|error|warning), dedup (gabung pesan identik + count),
	// limit (maks entri per respons, 0 = tanpa batas), stack (sertakan
	// stack_dump live per session), clear (bersihkan panel dulu).
	if (p_args.get("clear", false)) {
		return mcp_tool_ret_text(vformat("Panel debugger dibersihkan (%d session).", _mcp_debugger_clear()));
	}
	String level = p_args.get("level", "all");
	bool dedup = p_args.get("dedup", true);
	int limit = int(p_args.get("limit", 0));
	bool want_stack = p_args.get("stack", false);
	return mcp_tool_ret_json(_mcp_debugger_sessions(level, dedup, limit, want_stack));
}

static Variant _tool_errors_summary(const Dictionary &p_args) {
	String level = p_args.get("level", "all");
	double since_msec = (double)p_args.get("since_msec", 0.0);
	bool clear = p_args.get("clear", false);
	Array editor = _mcp_log_read_lines(level, 0, since_msec, clear);
	Array game = _mcp_debugger_sessions(level, p_args.get("dedup", true), 0, p_args.get("stack", false));
	int editor_errors = 0;
	int editor_warnings = 0;
	for (int i = 0; i < editor.size(); i++) {
		Dictionary d = editor[i];
		String lv = d.get("level", String());
		if (lv == "error") {
			editor_errors++;
		} else if (lv == "warning") {
			editor_warnings++;
		}
	}
	int game_errors = 0;
	int game_warnings = 0;
	for (int i = 0; i < game.size(); i++) {
		Dictionary s = game[i];
		Array entries = s.get("entries", Array());
		for (int j = 0; j < entries.size(); j++) {
			Dictionary e = entries[j];
			if (String(e.get("level", String())) == "error") {
				game_errors++;
			} else {
				game_warnings++;
			}
		}
	}
	Dictionary out;
	out["editor"] = editor;
	out["game"] = game;
	out["editor_count"] = editor.size();
	out["game_count"] = game.size();
	out["error_count"] = editor_errors + game_errors;
	out["warning_count"] = editor_warnings + game_warnings;
	return mcp_tool_ret_json(out);
}

static Variant _tool_refresh(const Dictionary &p_args) {
	// Rescan the project filesystem and reload any scenes / project settings
	// that changed on disk, without restarting the editor.
	EditorNode *en = EditorNode::get_singleton();
	if (!en) {
		return Dictionary{ { "ok", false }, { "message", "Editor tidak siap" } };
	}
	en->refresh_external_changes();
	return Dictionary{ { "ok", true }, { "message", "Proyek disegarkan: pemindaian filesystem dijadwalkan; scene dan pengaturan proyek dimuat ulang dari disk." } };
}

static Variant _tool_undo(const Dictionary &p_args) {
	(void)p_args;
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	bool ok = ei->get_editor_undo_redo()->undo();
	return mcp_tool_ret_text(ok ? "Undo dijalankan." : "Tidak ada aksi untuk di-undo.");
}

static Variant _tool_redo(const Dictionary &p_args) {
	(void)p_args;
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("Editor tidak tersedia.");
	}
	bool ok = ei->get_editor_undo_redo()->redo();
	return mcp_tool_ret_text(ok ? "Redo dijalankan." : "Tidak ada aksi untuk di-redo.");
}

static Variant _tool_duplicate_node(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	Node *src = _resolve_node(p_args.get("path", String()));
	if (!src || src == root) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	Node *parent = src->get_parent();
	if (!parent) {
		return mcp_tool_ret_error("Node tidak punya parent.");
	}
	Node *dup = src->duplicate();
	String want = String(p_args.get("name", String()));
	String base = want.is_empty() ? String(src->get_name()) + "_copy" : want;
	String uname = base;
	int suffix = 1;
	while (parent->has_node(uname)) {
		suffix++;
		uname = base + "_" + itos(suffix);
	}
	dup->set_name(uname);
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: menduplikat node %s", src->get_name()));
	ur->add_do_method(parent, "add_child", dup, true);
	ur->add_do_method(dup, "set_owner", root);
	ur->add_undo_method(dup, "set_owner", (Object *)nullptr);
	ur->add_undo_method(parent, "remove_child", dup);
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Duplikat %s -> %s", _scene_rel_path(src), _scene_rel_path(dup)));
}

static Variant _tool_execute_script(const Dictionary &p_args) {
	String code = p_args.get("code", String());
	if (code.strip_edges().is_empty()) {
		return mcp_tool_ret_error("Argumen 'code' wajib diisi (badan fungsi GDScript; EditorInterface/Engine/ProjectSettings tersedia).");
	}
	String src = "extends RefCounted\nfunc __mcp_run__():\n";
	for (const String &line : code.split("\n")) {
		src += line.strip_edges().is_empty() ? "\n" : "\t" + line + "\n";
	}
	Ref<GDScript> scr;
	scr.instantiate();
	scr->set_source_code(src);
	Error err = scr->reload(true);
	if (err != OK) {
		String numbered;
		int ln = 0;
		for (const String &line : src.split("\n")) {
			numbered += vformat("%4d: %s\n", ++ln, line);
		}
		String kind = err == ERR_PARSE_ERROR ? "parse (sintaks)" : "kompilasi";
		return mcp_tool_ret_error(vformat("Script gagal %s (err %d). Kode satu baris pakai ';', multi-baris tanpa indentasi awal (otomatis 1 tab), akhiri dengan 'return ...' untuk nilai balik.\n--- source ---\n%s", kind, (int)err, numbered));
	}
	Ref<RefCounted> inst(Object::cast_to<RefCounted>(ClassDB::instantiate("RefCounted")));
	if (!inst.is_valid()) {
		return mcp_tool_ret_error("Script gagal diinstansiasi.");
	}
	scr->instance_create(inst.ptr());
	Variant ret = Variant(inst.ptr()).call(StringName("__mcp_run__"));
	String out = ret.get_type() == Variant::STRING ? String(ret) : JSON::stringify(ret);
	if (out.length() > 16000) {
		out = out.substr(0, 16000) + "\n...(dipotong)";
	}
	// Script bebas bisa tulis file; segarkan tanpa poll.
	_mcp_refresh_editor();
	return mcp_tool_ret_text(out.is_empty() ? "(tidak ada return)" : out);
}

static Dictionary _mcp_check_script(const String &p_norm) {
	Dictionary out;
	out["path"] = p_norm;
	McpCapturedErrors cap;
	ErrorHandlerList handler;
	_mcp_capture_begin(handler, cap);
	Error err = OK;
	Ref<GDScript> scr = ResourceLoader::load(p_norm, "GDScript");
	if (scr.is_null()) {
		err = ERR_FILE_CANT_OPEN;
	} else {
		Ref<FileAccess> f = FileAccess::open(p_norm, FileAccess::READ);
		if (f.is_valid()) {
			String disk = f->get_as_text();
			if (disk != scr->get_source_code()) {
				scr->set_source_code(disk);
			}
		}
		err = scr->reload(true);
	}
	_mcp_capture_end(handler);
	out["ok"] = err == OK;
	out["error"] = err == OK ? String() : String(error_names[err]);
	out["error_count"] = cap.errors.size();
	out["warning_count"] = cap.warnings.size();
	out["errors"] = cap.errors;
	out["warnings"] = cap.warnings;
	return out;
}

static Variant _tool_script_check(const Dictionary &p_args) {
	String path = _mcp_resolve_uid_path(p_args.get("path", String()));
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi (.gd).");
	}
	if (!path.ends_with(".gd")) {
		return mcp_tool_ret_error("'path' harus diakhiri .gd");
	}
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Script tidak ditemukan: %s", path));
	}
	String norm = ProjectSettings::get_singleton()->localize_path(path);
	return mcp_tool_ret_json(_mcp_check_script(norm));
}

static Variant _tool_resource_check(const Dictionary &p_args) {
	String path = _mcp_resolve_uid_path(p_args.get("path", String()));
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Resource tidak ditemukan: %s", path));
	}
	String norm = ProjectSettings::get_singleton()->localize_path(path);
	McpCapturedErrors cap;
	ErrorHandlerList handler;
	_mcp_capture_begin(handler, cap);
	Ref<Resource> res = ResourceLoader::load(norm);
	_mcp_capture_end(handler);
	Dictionary out;
	out["path"] = norm;
	out["ok"] = res.is_valid();
	if (res.is_valid()) {
		out["type"] = res->get_class();
		PackedScene *ps = Object::cast_to<PackedScene>(res.ptr());
		if (ps) {
			out["can_instantiate"] = ps->can_instantiate();
		}
		List<String> deps;
		ResourceLoader::get_dependencies(norm, &deps);
		Array dep_array;
		for (const String &d : deps) {
			dep_array.append(d);
		}
		out["dependencies"] = dep_array;
	} else {
		out["reason"] = "ResourceLoader mengembalikan null (gagal parse/load)";
	}
	out["error_count"] = cap.errors.size();
	out["warning_count"] = cap.warnings.size();
	out["errors"] = cap.errors;
	out["warnings"] = cap.warnings;
	return mcp_tool_ret_json(out);
}

static void _glob_walk(const String &p_base, const String &p_dir, const String &p_pattern, Array &r_out, int p_limit) {
	if ((int)r_out.size() >= p_limit) {
		return;
	}
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (!da.is_valid()) {
		return;
	}
	da->list_dir_begin();
	String f = da->get_next();
	while (!f.is_empty()) {
		if (f != "." && f != "..") {
			String full = p_dir.path_join(f);
			if (da->current_is_dir()) {
				if (f != ".godot" && f != ".git") {
					_glob_walk(p_base, full, p_pattern, r_out, p_limit);
				}
			} else if (f.match(p_pattern) || full.match(p_pattern) || full.trim_prefix(p_base).trim_prefix("/").match(p_pattern)) {
				r_out.append(full);
			}
		}
		f = da->get_next();
	}
	da->list_dir_end();
}

static Variant _tool_glob(const Dictionary &p_args) {
	String pattern = p_args.get("pattern", String());
	if (pattern.is_empty()) {
		return mcp_tool_ret_error("Argumen 'pattern' wajib diisi (mis. *.gd, **/*.tscn).");
	}
	String base = String(p_args.get("path", String("res://")));
	Array out;
	_glob_walk(base, base, pattern, out, 500);
	Dictionary d;
	d["pattern"] = pattern;
	d["count"] = out.size();
	d["files"] = out;
	return mcp_tool_ret_json(d);
}

static Variant _tool_project_script_check(const Dictionary &p_args) {
	String pattern = String(p_args.get("pattern", String("*.gd")));
	if (pattern.is_empty()) {
		pattern = "*.gd";
	}
	String base = String(p_args.get("path", String("res://")));
	int limit = (int)p_args.get("limit", 0);
	Array files;
	_glob_walk(base, base, pattern, files, limit > 0 ? limit : 1000000);
	Array results;
	int failed = 0;
	for (int i = 0; i < files.size(); i++) {
		String path = files[i];
		Dictionary res = _mcp_check_script(ProjectSettings::get_singleton()->localize_path(path));
		if (!(bool)res.get("ok", false)) {
			failed++;
		}
		results.append(res);
	}
	Dictionary out;
	out["pattern"] = pattern;
	out["checked"] = files.size();
	out["failed"] = failed;
	out["ok"] = failed == 0;
	out["results"] = results;
	return mcp_tool_ret_json(out);
}

static void _grep_walk(const String &p_dir, const String &p_pattern, const Vector<String> &p_exts, Array &r_out, int p_max, int &r_scanned) {
	if ((int)r_out.size() >= p_max) {
		return;
	}
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (!da.is_valid()) {
		return;
	}
	da->list_dir_begin();
	String f = da->get_next();
	while (!f.is_empty() && (int)r_out.size() < p_max) {
		if (f != "." && f != "..") {
			String full = p_dir.path_join(f);
			if (da->current_is_dir()) {
				if (f != ".godot" && f != ".git") {
					_grep_walk(full, p_pattern, p_exts, r_out, p_max, r_scanned);
				}
			} else {
				bool ext_ok = p_exts.is_empty();
				for (const String &e : p_exts) {
					if (f.ends_with(e)) {
						ext_ok = true;
						break;
					}
				}
				if (ext_ok && FileAccess::exists(full)) {
					r_scanned++;
					Error err = OK;
					String text = FileAccess::get_file_as_string(full, &err);
					if (err == OK && text.length() < 500000) {
						int ln = 0;
						for (const String &line : text.split("\n")) {
							ln++;
							if (line.contains(p_pattern)) {
								String shown = line.strip_edges();
								if (shown.length() > 300) {
									shown = shown.substr(0, 300) + "...";
								}
								r_out.append(vformat("%s:%d: %s", full, ln, shown));
								if ((int)r_out.size() >= p_max) {
									break;
								}
							}
						}
					}
				}
			}
		}
		f = da->get_next();
	}
	da->list_dir_end();
}

static Variant _tool_grep_code(const Dictionary &p_args) {
	String pattern = p_args.get("pattern", String());
	if (pattern.is_empty()) {
		return mcp_tool_ret_error("Argumen 'pattern' wajib diisi.");
	}
	String base = String(p_args.get("path", String("res://")));
	Vector<String> exts;
	for (const String &e : String(p_args.get("ext", String(".gd,.tscn,.cfg,.godot,.json,.md,.gdshader"))).split(",")) {
		if (!e.strip_edges().is_empty()) {
			exts.append(e.strip_edges());
		}
	}
	int mx = int(p_args.get("max", 50));
	if (mx < 1) {
		mx = 50;
	}
	if (mx > 200) {
		mx = 200;
	}
	Array out;
	int scanned = 0;
	_grep_walk(base, pattern, exts, out, mx, scanned);
	Dictionary d;
	d["pattern"] = pattern;
	d["files_scanned"] = scanned;
	d["count"] = out.size();
	d["matches"] = out;
	return mcp_tool_ret_json(d);
}

static Variant _tool_path_to_uid(const Dictionary &p_args) {
	String path = p_args.get("path", String());
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi (mis. res://icon.svg).");
	}
	ResourceUID::ID id = ResourceUID::get_singleton()->text_to_id(path);
	if (id == ResourceUID::INVALID_ID) {
		return mcp_tool_ret_text(vformat("%s -> (belum terdaftar di UID cache)", path));
	}
	return mcp_tool_ret_text(vformat("%s -> %s", path, ResourceUID::get_singleton()->id_to_text(id)));
}

static Variant _tool_uid_to_path(const Dictionary &p_args) {
	String uid = String(p_args.get("uid", String())).strip_edges();
	if (uid.is_empty()) {
		return mcp_tool_ret_error("Argumen 'uid' wajib diisi (mis. uid://abc123).");
	}
	ResourceUID::ID id = ResourceUID::get_singleton()->text_to_id(uid);
	if (id == ResourceUID::INVALID_ID || !ResourceUID::get_singleton()->has_id(id)) {
		return mcp_tool_ret_error(vformat("UID tidak dikenal: %s", uid));
	}
	return mcp_tool_ret_text(vformat("%s terdaftar di UID cache.", ResourceUID::get_singleton()->id_to_text(id)));
}

static Variant _tool_class_ref(const Dictionary &p_args) {
	String cls = p_args.get("class_name", String());
	if (cls.is_empty()) {
		return mcp_tool_ret_error("Argumen 'class_name' wajib diisi (mis. Node2D, CharacterBody3D).");
	}
	if (!ClassDB::class_exists(cls)) {
		return mcp_tool_ret_error(vformat("Class tidak ditemukan: %s", cls));
	}
	String member = String(p_args.get("member", String("all"))).to_lower();
	String out = "Class " + cls + " < " + ClassDB::get_parent_class(cls) + "\n";
	if (member == "all" || member == "methods") {
		List<MethodInfo> methods;
		ClassDB::get_method_list(cls, &methods);
		out += vformat("--- Methods (%d, maks 150) ---\n", methods.size());
		int n = 0;
		for (const MethodInfo &mi : methods) {
			if (n++ >= 150) {
				out += "...(dipotong)\n";
				break;
			}
			String args;
			for (int i = 0; i < mi.arguments.size(); i++) {
				if (i > 0) {
					args += ", ";
				}
				args += String(mi.arguments[i].name) + ": " + Variant::get_type_name(mi.arguments[i].type);
			}
			out += "func " + String(mi.name) + "(" + args + ")\n";
		}
	}
	if (member == "all" || member == "properties") {
		List<PropertyInfo> props;
		ClassDB::get_property_list(cls, &props);
		out += vformat("--- Properties (%d, maks 150) ---\n", props.size());
		int n = 0;
		for (const PropertyInfo &pi : props) {
			if (n++ >= 150) {
				out += "...(dipotong)\n";
				break;
			}
			out += String(pi.name) + ": " + Variant::get_type_name(pi.type) + "\n";
		}
	}
	if (member == "all" || member == "signals") {
		List<MethodInfo> sigs;
		ClassDB::get_signal_list(cls, &sigs);
		out += vformat("--- Signals (%d) ---\n", sigs.size());
		for (const MethodInfo &mi : sigs) {
			out += "signal " + String(mi.name) + "\n";
		}
	}
	if (member == "all" || member == "constants") {
		List<String> consts;
		ClassDB::get_integer_constant_list(cls, &consts);
		out += vformat("--- Constants (%d, maks 100) ---\n", consts.size());
		int n = 0;
		for (const String &c : consts) {
			if (n++ >= 100) {
				out += "...(dipotong)\n";
				break;
			}
			out += c + "\n";
		}
	}
	if (out.length() > 12000) {
		out = out.substr(0, 12000) + "\n...(dipotong)";
	}
	return mcp_tool_ret_text(out);
}

static Vector3 _mcp_vec3_from(const Variant &p_value, const Vector3 &p_fallback) {
	if (p_value.get_type() == Variant::ARRAY) {
		Array a = p_value;
		if (a.size() >= 3) {
			return Vector3(a[0], a[1], a[2]);
		}
	}
	if (p_value.get_type() == Variant::DICTIONARY) {
		Dictionary d = p_value;
		return Vector3(d.get("x", p_fallback.x), d.get("y", p_fallback.y), d.get("z", p_fallback.z));
	}
	return p_fallback;
}

static Array _mcp_vec3_to_array(const Vector3 &p_v) {
	Array a;
	a.append(p_v.x);
	a.append(p_v.y);
	a.append(p_v.z);
	return a;
}

static String _mcp_unique_child_name(Node *p_parent, const String &p_base) {
	String base = p_base.strip_edges();
	if (base.is_empty()) {
		base = "Node";
	}
	String name = base;
	int suffix = 1;
	while (p_parent->has_node(NodePath(name))) {
		suffix++;
		name = base + "_" + itos(suffix);
	}
	return name;
}

static void _mcp_collect_nodes(Node *p_node, const String &p_class, int p_limit, Array &r_out) {
	if (!p_node || (p_limit > 0 && (int)r_out.size() >= p_limit)) {
		return;
	}
	if (p_class.is_empty() || p_node->is_class(p_class)) {
		Dictionary d;
		d["path"] = _scene_rel_path(p_node);
		d["name"] = String(p_node->get_name());
		d["class"] = p_node->get_class();
		r_out.append(d);
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		if (p_limit > 0 && (int)r_out.size() >= p_limit) {
			break;
		}
		_mcp_collect_nodes(p_node->get_child(i), p_class, p_limit, r_out);
	}
}

static bool _mcp_collect_aabb(Node *p_node, AABB &r_box) {
	if (!p_node) {
		return false;
	}
	bool has = false;
	VisualInstance3D *vi = Object::cast_to<VisualInstance3D>(p_node);
	if (vi) {
		AABB box = vi->get_global_transform().xform(vi->get_aabb());
		r_box = has ? r_box.merge(box) : box;
		has = true;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		AABB child_box;
		if (_mcp_collect_aabb(p_node->get_child(i), child_box)) {
			r_box = has ? r_box.merge(child_box) : child_box;
			has = true;
		}
	}
	return has;
}

static void _mcp_count_classes(Node *p_node, const String &p_class, Dictionary &r_counts, int &r_total, int &r_matching) {
	if (!p_node) {
		return;
	}
	r_total++;
	String cls = p_node->get_class();
	int count = r_counts.has(cls) ? (int)r_counts[cls] : 0;
	r_counts[cls] = count + 1;
	if (!p_class.is_empty() && p_node->is_class(p_class)) {
		r_matching++;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		_mcp_count_classes(p_node->get_child(i), p_class, r_counts, r_total, r_matching);
	}
}

static void _mcp_collect_scripts(Node *p_node, int p_limit, Array &r_out) {
	if (!p_node || (p_limit > 0 && (int)r_out.size() >= p_limit)) {
		return;
	}
	Ref<Script> scr = p_node->get_script();
	if (scr.is_valid()) {
		Dictionary d;
		d["path"] = _scene_rel_path(p_node);
		d["name"] = String(p_node->get_name());
		d["class"] = p_node->get_class();
		d["script"] = scr->get_path();
		r_out.append(d);
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		if (p_limit > 0 && (int)r_out.size() >= p_limit) {
			break;
		}
		_mcp_collect_scripts(p_node->get_child(i), p_limit, r_out);
	}
}

static void _mcp_collect_group(Node *p_node, const StringName &p_group, int p_limit, Array &r_out) {
	if (!p_node || (p_limit > 0 && (int)r_out.size() >= p_limit)) {
		return;
	}
	if (p_node->is_in_group(p_group)) {
		Dictionary d;
		d["path"] = _scene_rel_path(p_node);
		d["name"] = String(p_node->get_name());
		d["class"] = p_node->get_class();
		r_out.append(d);
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		if (p_limit > 0 && (int)r_out.size() >= p_limit) {
			break;
		}
		_mcp_collect_group(p_node->get_child(i), p_group, p_limit, r_out);
	}
}

static Variant _tool_selection_get(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei || !ei->get_selection()) {
		return mcp_tool_ret_error("Editor selection tidak tersedia.");
	}
	List<Node *> selected = ei->get_selection()->get_full_selected_node_list();
	Array paths;
	Array nodes;
	for (Node *n : selected) {
		paths.append(_scene_rel_path(n));
		Dictionary d;
		d["path"] = _scene_rel_path(n);
		d["name"] = String(n->get_name());
		d["class"] = n->get_class();
		nodes.append(d);
	}
	Dictionary out;
	out["count"] = paths.size();
	out["paths"] = paths;
	out["nodes"] = nodes;
	return mcp_tool_ret_json(out);
}

static Variant _tool_selection_set(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei || !ei->get_selection()) {
		return mcp_tool_ret_error("Editor selection tidak tersedia.");
	}
	Array paths = p_args.get("paths", Array());
	EditorSelection *selection = ei->get_selection();
	selection->clear();
	Array missing;
	int count = 0;
	for (int i = 0; i < paths.size(); i++) {
		String path = paths[i];
		Node *node = _resolve_node(path);
		if (!node) {
			missing.append(path);
			continue;
		}
		selection->add_node(node);
		count++;
	}
	selection->update();
	Dictionary out;
	out["selected"] = count;
	out["missing"] = missing;
	return mcp_tool_ret_json(out);
}

static Variant _tool_selection_clear(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei || !ei->get_selection()) {
		return mcp_tool_ret_error("Editor selection tidak tersedia.");
	}
	ei->get_selection()->clear();
	ei->get_selection()->update();
	return mcp_tool_ret_text("Selection dibersihkan.");
}

static Variant _tool_camera_get(const Dictionary &p_args) {
	Node3DEditor *editor3d = Node3DEditor::get_singleton();
	Node3DEditorViewport *viewport = editor3d ? editor3d->get_editor_viewport(0) : nullptr;
	Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
	if (!camera) {
		return mcp_tool_ret_error("Kamera viewport 3D editor tidak tersedia.");
	}
	Vector3 rot = camera->get_global_rotation();
	Dictionary out;
	out["position"] = _mcp_vec3_to_array(camera->get_global_position());
	out["yaw"] = Math::rad_to_deg(rot.y);
	out["pitch"] = Math::rad_to_deg(rot.x);
	out["roll"] = Math::rad_to_deg(rot.z);
	out["fov"] = camera->get_fov();
	return mcp_tool_ret_json(out);
}

static Variant _tool_camera_set(const Dictionary &p_args) {
	Node3DEditor *editor3d = Node3DEditor::get_singleton();
	Node3DEditorViewport *viewport = editor3d ? editor3d->get_editor_viewport(0) : nullptr;
	Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
	if (!camera) {
		return mcp_tool_ret_error("Kamera viewport 3D editor tidak tersedia.");
	}
	if (p_args.has("position")) {
		camera->set_global_position(_mcp_vec3_from(p_args["position"], camera->get_global_position()));
	}
	Vector3 rot = camera->get_global_rotation();
	float yaw = p_args.has("yaw") ? (float)p_args["yaw"] : Math::rad_to_deg(rot.y);
	float pitch = p_args.has("pitch") ? (float)p_args["pitch"] : Math::rad_to_deg(rot.x);
	float roll = p_args.has("roll") ? (float)p_args["roll"] : Math::rad_to_deg(rot.z);
	camera->set_global_rotation(Vector3(Math::deg_to_rad(pitch), Math::deg_to_rad(yaw), Math::deg_to_rad(roll)));
	if (p_args.has("fov")) {
		camera->set_fov(CLAMP((float)p_args["fov"], 1.0f, 179.0f));
	}
	if (viewport) {
		viewport->queue_redraw();
	}
	return _tool_camera_get(p_args);
}

static Variant _tool_script_edit(const Dictionary &p_args) {
	String path = _mcp_resolve_uid_path(p_args.get("path", String()));
	String op = String(p_args.get("op", "append")).to_lower();
	if (path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("Script tidak ditemukan: %s", path));
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat membuka script: %s", path));
	}
	String content = f->get_as_text();
	f->close();
	String code = p_args.has("code") ? String(p_args["code"]) : String(p_args.get("text", String()));
	if ((op == "append" || op == "prepend" || op == "insert") && code.is_empty()) {
		return mcp_tool_ret_error("Argumen 'code' atau 'text' wajib diisi.");
	}
	int changed = 0;
	if (op == "append") {
		content += code;
		changed = code.length();
	} else if (op == "prepend") {
		content = code + content;
		changed = code.length();
	} else if (op == "insert") {
		Vector<String> lines = content.split("\n");
		int line = CLAMP((int)p_args.get("line", 1), 1, lines.size() + 1);
		lines.insert(line - 1, code);
		content = String("\n").join(lines);
		changed = code.length();
	} else if (op == "delete") {
		Vector<String> lines = content.split("\n");
		int start = CLAMP((int)p_args.get("start_line", 1), 1, lines.size());
		int end = CLAMP((int)p_args.get("end_line", start), 1, lines.size());
		if (start > end) {
			int tmp = start;
			start = end;
			end = tmp;
		}
		for (int i = end - 1; i >= start - 1; i--) {
			lines.remove_at(i);
		}
		content = String("\n").join(lines);
		changed = end - start + 1;
	} else if (op == "replace") {
		String find = p_args.get("find", String());
		String replace = p_args.get("replace", String());
		if (find.is_empty()) {
			return mcp_tool_ret_error("Argumen 'find' wajib diisi.");
		}
		bool all = p_args.get("all", false);
		int idx = 0;
		while (true) {
			int pos = content.find(find, idx);
			if (pos == -1) {
				break;
			}
			content = content.substr(0, pos) + replace + content.substr(pos + find.length());
			idx = pos + replace.length();
			changed++;
			if (!all) {
				break;
			}
		}
		if (changed == 0) {
			return mcp_tool_ret_error(vformat("Pola tidak ditemukan di %s", path));
		}
	} else {
		return mcp_tool_ret_error("Op tidak dikenal: gunakan append|prepend|insert|delete|replace.");
	}
	Ref<FileAccess> w = FileAccess::open(path, FileAccess::WRITE);
	if (w.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat menulis script: %s", path));
	}
	w->store_string(content);
	w->close();
	_mcp_refresh_editor();
	Dictionary out;
	out["path"] = path;
	out["op"] = op;
	out["changed"] = changed;
	out["bytes"] = content.utf8().length();
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_set_properties(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("EditorInterface tidak tersedia.");
	}
	Array paths = p_args.get("paths", Array());
	String prop = p_args.get("property", String());
	if (paths.is_empty() || prop.is_empty()) {
		return mcp_tool_ret_error("Argumen 'paths' dan 'property' wajib diisi.");
	}
	Variant value = p_args.get("value", Variant());
	std::vector<Node *> nodes;
	Vector<String> concrete_props;
	Vector<Variant> old_values;
	Array missing;
	for (int i = 0; i < paths.size(); i++) {
		String path = paths[i];
		Node *node = _resolve_node(path);
		if (!node) {
			missing.append(path);
			continue;
		}
		String concrete;
		if (!_resolve_property(node, prop, concrete)) {
			missing.append(path + " (" + prop + ")");
			continue;
		}
		bool ok = false;
		Variant old = node->get(concrete, &ok);
		if (!ok) {
			missing.append(path + " (" + concrete + ")");
			continue;
		}
		nodes.push_back(node);
		concrete_props.push_back(concrete);
		old_values.push_back(old);
	}
	if (nodes.empty()) {
		return mcp_tool_ret_error(vformat("Tidak ada node/properti yang valid. Gagal: %s", JSON::stringify(missing)));
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: set %s pada %d node", prop, (int)nodes.size()));
	for (size_t i = 0; i < nodes.size(); i++) {
		ur->add_do_method(nodes[i], "set", concrete_props[i], value);
		ur->add_undo_method(nodes[i], "set", concrete_props[i], old_values[i]);
	}
	ur->commit_action();
	Dictionary out;
	out["updated"] = (int)nodes.size();
	out["property"] = prop;
	out["failed"] = missing;
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_rename_batch(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		return mcp_tool_ret_error("Argumen 'paths' wajib diisi.");
	}
	String prefix = p_args.get("prefix", String());
	String suffix = p_args.get("suffix", String());
	String base_name = p_args.get("base_name", String());
	std::vector<Node *> nodes;
	Vector<String> old_names;
	Vector<String> new_names;
	Dictionary used;
	Array missing;
	for (int i = 0; i < paths.size(); i++) {
		String path = paths[i];
		Node *node = _resolve_node(path);
		if (!node || node == root || !node->get_parent()) {
			missing.append(path);
			continue;
		}
		String old_name = String(node->get_name());
		String next = prefix + (base_name.is_empty() ? old_name : base_name) + suffix;
		if (next.is_empty()) {
			next = old_name;
		}
		String unique = next;
		int n = 1;
		while (used.has(unique) || (unique != old_name && node->get_parent()->has_node(NodePath(unique)))) {
			n++;
			unique = next + "_" + itos(n);
		}
		used[unique] = true;
		nodes.push_back(node);
		old_names.push_back(old_name);
		new_names.push_back(unique);
	}
	if (nodes.empty()) {
		return mcp_tool_ret_error(vformat("Tidak ada node valid. Gagal: %s", JSON::stringify(missing)));
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: rename %d node", (int)nodes.size()));
	for (size_t i = 0; i < nodes.size(); i++) {
		ur->add_do_method(nodes[i], "set_name", new_names[i]);
		ur->add_undo_method(nodes[i], "set_name", old_names[i]);
	}
	ur->commit_action();
	Array names_out;
	for (const String &name : new_names) {
		names_out.append(name);
	}
	Dictionary out;
	out["renamed"] = (int)nodes.size();
	out["names"] = names_out;
	out["failed"] = missing;
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_clone_pattern(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *root = _scene_root();
	if (!ei || !root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *src = _resolve_node(path);
	if (!src || src == root) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	String parent_path = p_args.get("parent", String());
	Node *parent = parent_path.is_empty() ? src->get_parent() : _resolve_node(parent_path);
	if (!parent) {
		return mcp_tool_ret_error("Parent tidak ditemukan.");
	}
	Node3D *src3d = Object::cast_to<Node3D>(src);
	Node3D *parent3d = Object::cast_to<Node3D>(parent);
	Transform3D base_tf;
	Vector3 base_pos;
	if (src3d) {
		Transform3D parent_gt = parent3d ? parent3d->get_global_transform() : Transform3D();
		base_tf = parent_gt.affine_inverse() * src3d->get_global_transform();
		base_pos = base_tf.origin;
	}
	String op = String(p_args.get("op", "array")).to_lower();
	int count = CLAMP((int)p_args.get("count", 1), 1, 200);
	Vector3 step = _mcp_vec3_from(p_args.get("step", Variant()), Vector3(1, 0, 0));
	int rows = MAX(1, (int)p_args.get("rows", 1));
	int cols = MAX(1, (int)p_args.get("cols", 1));
	Vector3 spacing = _mcp_vec3_from(p_args.get("spacing", Variant()), Vector3(1, 0, 1));
	Vector3 center = _mcp_vec3_from(p_args.get("center", Variant()), Vector3());
	float radius = (float)p_args.get("radius", 1.0f);
	Array created;
	std::vector<Node *> duplicates;
	Dictionary used_names;
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: clone pola %s", op));
	int total = op == "grid" ? rows * cols : count;
	for (int i = 0; i < total && i < 200; i++) {
		Node *dup = src->duplicate();
		String unique = _mcp_unique_child_name(parent, String(src->get_name()) + "_copy");
		int suffix = 1;
		while (used_names.has(unique)) {
			suffix++;
			unique = String(src->get_name()) + "_copy_" + itos(suffix);
		}
		used_names[unique] = true;
		dup->set_name(unique);
		ur->add_do_method(parent, "add_child", dup, true);
		ur->add_do_method(dup, "set_owner", root);
		if (src3d) {
			Transform3D tf = base_tf;
			if (op == "grid") {
				int gx = i % cols;
				int gz = i / cols;
				tf.origin = base_pos + Vector3(gx * spacing.x, 0.0f, gz * spacing.z);
			} else if (op == "circle") {
				float angle = Math::TAU * (float)i / (float)MAX(1, count);
				tf.origin = center + Vector3(Math::cos(angle) * radius, 0.0f, Math::sin(angle) * radius);
			} else {
				tf.origin = base_pos + step * (float)i;
			}
			ur->add_do_method(dup, "set_transform", tf);
		}
		ur->add_undo_method(dup, "set_owner", (Object *)nullptr);
		ur->add_undo_method(parent, "remove_child", dup);
		duplicates.push_back(dup);
	}
	ur->commit_action();
	for (size_t i = 0; i < duplicates.size(); i++) {
		created.append(_scene_rel_path(duplicates[i]));
	}
	Dictionary out;
	out["op"] = op;
	out["count"] = created.size();
	out["paths"] = created;
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_translate(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("EditorInterface tidak tersedia.");
	}
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		return mcp_tool_ret_error("Argumen 'paths' wajib diisi.");
	}
	Vector3 delta = _mcp_vec3_from(p_args.get("delta", Variant()), Vector3());
	std::vector<Node3D *> nodes;
	Vector<Vector3> old_positions;
	Array missing;
	for (int i = 0; i < paths.size(); i++) {
		Node *n = _resolve_node(paths[i]);
		Node3D *n3 = Object::cast_to<Node3D>(n);
		if (!n3) {
			missing.append(paths[i]);
			continue;
		}
		nodes.push_back(n3);
		old_positions.push_back(n3->get_global_position());
	}
	if (nodes.empty()) {
		return mcp_tool_ret_error(vformat("Tidak ada Node3D valid. Gagal: %s", JSON::stringify(missing)));
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: translate %d node", (int)nodes.size()));
	for (size_t i = 0; i < nodes.size(); i++) {
		ur->add_do_method(nodes[i], "set_global_position", old_positions[i] + delta);
		ur->add_undo_method(nodes[i], "set_global_position", old_positions[i]);
	}
	ur->commit_action();
	Dictionary out;
	out["translated"] = (int)nodes.size();
	out["failed"] = missing;
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_bounding_box(const Dictionary &p_args) {
	Node *root = _scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *start = path.is_empty() ? root : _resolve_node(path);
	if (!start) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	AABB box;
	if (!_mcp_collect_aabb(start, box)) {
		return mcp_tool_ret_error("Tidak ada VisualInstance3D dengan AABB di subtree ini.");
	}
	Dictionary out;
	out["path"] = _scene_rel_path(start);
	out["min"] = _mcp_vec3_to_array(box.position);
	out["max"] = _mcp_vec3_to_array(box.position + box.size);
	out["center"] = _mcp_vec3_to_array(box.get_center());
	out["size"] = _mcp_vec3_to_array(box.size);
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_find(const Dictionary &p_args) {
	Node *root = _scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *start = path.is_empty() ? root : _resolve_node(path);
	if (!start) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	String cls = p_args.get("class", String());
	int limit = (int)p_args.get("limit", 200);
	Array nodes;
	_mcp_collect_nodes(start, cls, limit, nodes);
	Dictionary out;
	out["class"] = cls;
	out["count"] = nodes.size();
	out["nodes"] = nodes;
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_count(const Dictionary &p_args) {
	Node *root = _scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *start = path.is_empty() ? root : _resolve_node(path);
	if (!start) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	String cls = p_args.get("class", String());
	Dictionary counts;
	int total = 0;
	int matching = 0;
	_mcp_count_classes(start, cls, counts, total, matching);
	Dictionary out;
	out["total"] = total;
	out["matching"] = cls.is_empty() ? total : matching;
	out["class"] = cls;
	out["class_counts"] = counts;
	return mcp_tool_ret_json(out);
}

static Variant _tool_script_list(const Dictionary &p_args) {
	Node *root = _scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *start = path.is_empty() ? root : _resolve_node(path);
	if (!start) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	int limit = (int)p_args.get("limit", 500);
	Array scripts;
	_mcp_collect_scripts(start, limit, scripts);
	Dictionary out;
	out["count"] = scripts.size();
	out["scripts"] = scripts;
	return mcp_tool_ret_json(out);
}

static Variant _tool_node_group(const Dictionary &p_args) {
	String op = String(p_args.get("op", "")).to_lower();
	String group = p_args.get("group", String());
	if (op != "list" && group.is_empty()) {
		return mcp_tool_ret_error("Argumen 'group' wajib diisi.");
	}
	if (op == "find") {
		Node *root = _scene_root();
		if (!root) {
			return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
		}
		String path = p_args.get("path", String());
		Node *start = path.is_empty() ? root : _resolve_node(path);
		if (!start) {
			return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
		}
		int limit = (int)p_args.get("limit", 200);
		Array nodes;
		_mcp_collect_group(start, StringName(group), limit, nodes);
		Dictionary out;
		out["group"] = group;
		out["count"] = nodes.size();
		out["nodes"] = nodes;
		return mcp_tool_ret_json(out);
	}
	Node *node = _resolve_node(p_args.get("path", String()));
	if (!node) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	if (op == "add") {
		node->add_to_group(StringName(group));
		return mcp_tool_ret_text(vformat("Group '%s' ditambahkan ke %s", group, _scene_rel_path(node)));
	}
	if (op == "remove") {
		node->remove_from_group(StringName(group));
		return mcp_tool_ret_text(vformat("Group '%s' dihapus dari %s", group, _scene_rel_path(node)));
	}
	if (op == "list") {
		List<Node::GroupInfo> groups;
		node->get_groups(&groups);
		Array names;
		for (const Node::GroupInfo &gi : groups) {
			names.append(String(gi.name));
		}
		Dictionary out;
		out["path"] = _scene_rel_path(node);
		out["groups"] = names;
		return mcp_tool_ret_json(out);
	}
	return mcp_tool_ret_error("Op tidak dikenal: gunakan add|remove|list|find.");
}

static Variant _tool_scene_audit(const Dictionary &p_args) {
	Node *root = _scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String path = p_args.get("path", String());
	Node *start = path.is_empty() ? root : _resolve_node(path);
	if (!start) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", path));
	}
	Dictionary counts;
	int total = 0;
	int matching = 0;
	_mcp_count_classes(start, String(), counts, total, matching);
	Array scripts;
	_mcp_collect_scripts(start, 500, scripts);
	int visual_count = 0;
	int camera_count = 0;
	std::function<void(Node *)> count_visual = [&](Node *n) {
		if (!n) {
			return;
		}
		if (Object::cast_to<VisualInstance3D>(n)) {
			visual_count++;
		}
		if (Object::cast_to<Camera3D>(n)) {
			camera_count++;
		}
		for (int i = 0; i < n->get_child_count(); i++) {
			count_visual(n->get_child(i));
		}
	};
	count_visual(start);
	Dictionary out;
	out["scene"] = start == root ? root->get_scene_file_path() : _scene_rel_path(start);
	out["root"] = String(start->get_name());
	out["node_count"] = total;
	out["class_counts"] = counts;
	out["script_count"] = scripts.size();
	out["scripts"] = scripts;
	out["visual_count"] = visual_count;
	out["camera_count"] = camera_count;
	return mcp_tool_ret_json(out);
}

static bool _mcp_schema_name_in(const String &p_name, const char *const *p_list, int p_count) {
	for (int i = 0; i < p_count; i++) {
		if (p_name == p_list[i]) {
			return true;
		}
	}
	return false;
}

static Dictionary _schema_prop(const String &p_name) {
	static const char *const booleans[] = {
		"expand_instances", "recursive", "all", "json", "binary", "clear",
		"dedup", "stack", "hide_gizmos", "save", "confirm", "stop_on_error",
		"force", "overwrite", "append", "prepend", "include_instances",
		"include_scripts", "dry_run", "delete_extra", "remember",
		"discard_changes", "source_diffs", "skip", "pressed", "anchored",
		"can_collide", "live", "activate", "create_if_missing", "selected",
		"expanded", "reverse", "main_thread", "clear_selection",
		"include_properties", "include_children", "enabled"
	};
	static const char *const integers[] = {
		"limit", "since_msec", "max_width", "line", "start_line", "end_line",
		"count", "rows", "cols", "max", "min", "index", "frame", "duration",
		"fps", "timeout", "seconds", "amount", "max_results", "depth",
		"max_lines", "max_chars"
	};
	static const char *const numbers[] = {
		"x", "y", "z", "angle", "degrees", "yaw", "pitch", "roll", "fov",
		"radius", "step", "weight", "ratio"
	};
	static const char *const string_arrays[] = {
		"paths", "classes", "tags", "groups", "names", "args", "keys",
		"members", "scripts", "nodes", "properties_list"
	};
	static const char *const object_arrays[] = {
		"operations", "steps", "items", "entries", "changes"
	};
	static const char *const number_arrays[] = {
		"position", "rotation", "delta", "spacing", "center", "color",
		"size", "offset", "scale", "angles", "transform", "values_list"
	};
	static const char *const objects[] = {
		"arguments", "properties", "params", "variables", "data", "values",
		"options", "metadata", "settings", "overrides"
	};

	if (p_name == "value") {
		return Dictionary();
	}
	if (_mcp_schema_name_in(p_name, booleans, (int)(sizeof(booleans) / sizeof(booleans[0])))) {
		return Dictionary{ { "type", "boolean" } };
	}
	if (_mcp_schema_name_in(p_name, integers, (int)(sizeof(integers) / sizeof(integers[0])))) {
		return Dictionary{ { "type", "integer" } };
	}
	if (_mcp_schema_name_in(p_name, numbers, (int)(sizeof(numbers) / sizeof(numbers[0])))) {
		return Dictionary{ { "type", "number" } };
	}
	if (_mcp_schema_name_in(p_name, string_arrays, (int)(sizeof(string_arrays) / sizeof(string_arrays[0])))) {
		return Dictionary{ { "type", "array" }, { "items", Dictionary{ { "type", "string" } } } };
	}
	if (_mcp_schema_name_in(p_name, object_arrays, (int)(sizeof(object_arrays) / sizeof(object_arrays[0])))) {
		return Dictionary{ { "type", "array" }, { "items", Dictionary{ { "type", "object" } } } };
	}
	if (_mcp_schema_name_in(p_name, number_arrays, (int)(sizeof(number_arrays) / sizeof(number_arrays[0])))) {
		return Dictionary{ { "type", "array" }, { "items", Dictionary{ { "type", "number" } } } };
	}
	if (_mcp_schema_name_in(p_name, objects, (int)(sizeof(objects) / sizeof(objects[0])))) {
		return Dictionary{ { "type", "object" } };
	}
	return Dictionary{ { "type", "string" } };
}

static Dictionary _schema(bool p_required, const Vector<String> &p_props) {
	Dictionary props;
	for (const String &p : p_props) {
		props[p] = _schema_prop(p);
	}
	Dictionary s;
	s["type"] = "object";
	s["properties"] = props;
	if (p_required) {
		Array req;
		for (const String &p : p_props) {
			req.append(p);
		}
		s["required"] = req;
	}
	return s;
}

static Dictionary _schema_any(const Vector<String> &p_optional) {
	Dictionary props;
	for (const String &p : p_optional) {
		props[p] = _schema_prop(p);
	}
	Dictionary s;
	s["type"] = "object";
	s["properties"] = props;
	return s;
}

static Dictionary _schema_props(const Vector<String> &p_required, const Vector<String> &p_optional) {
	Dictionary props;
	for (const String &p : p_required) {
		props[p] = _schema_prop(p);
	}
	for (const String &p : p_optional) {
		props[p] = _schema_prop(p);
	}
	Dictionary s;
	s["type"] = "object";
	s["properties"] = props;
	if (!p_required.is_empty()) {
		Array req;
		for (const String &p : p_required) {
			req.append(p);
		}
		s["required"] = req;
	}
	return s;
}

void mcp_register_tools(McpServer *p_server) {
	// Capture engine errors/warnings for logs_read.
	static bool log_hooks_installed = false;
	if (!log_hooks_installed) {
		log_hooks_installed = true;
		s_mcp_err_handler.errfunc = _mcp_log_err_cb;
		add_error_handler(&s_mcp_err_handler);
	}

	// godot-ai compatible core tools.
	p_server->register_tool("editor_state", "Ambil status editor: kesiapan (importing|playing|no_scene|ready), status bermain, scene aktif, dan url server.", _schema_any(Vector<String>()), _tool_editor_state);
	p_server->register_tool("editor_mobile_info", "Diagnostik editor Android: ukuran layar, area aman, ukuran viewport, dukungan sentuh, dan pengaturan touchscreen aktif.", _schema_any(Vector<String>()), _tool_editor_mobile_info);
	p_server->register_tool("server_info", "Alias dari editor_state.", _schema_any(Vector<String>()), _tool_editor_state);
	p_server->register_tool("session_activate", "Aktifkan/laporkan session editor saat ini. Args: tidak ada.", _schema_any(Vector<String>()), _tool_session_activate);
	p_server->register_tool("session_manage", "Informasi session. Args: op (info|activate).", _schema_any(Vector<String>{ "op" }), _tool_session_manage);

	// Scene tools.
	p_server->register_tool("scene_get_hierarchy", "Ambil pohon scene saat ini sebagai JSON (nodes, tipe, path, properti utama). Args: expand_instances (bool, tampilkan isi instance).", _schema_any(Vector<String>{ "expand_instances" }), _tool_get_scene_tree);
	p_server->register_tool("get_scene_tree", "Alias dari scene_get_hierarchy.", _schema_any(Vector<String>()), _tool_get_scene_tree);
	p_server->register_tool("scene_open", "Buka scene .tscn di editor. Args: path.", _schema(true, Vector<String>{ "path" }), _tool_open_scene);
	p_server->register_tool("open_scene", "Alias dari scene_open.", _schema(true, Vector<String>{ "path" }), _tool_open_scene);
	p_server->register_tool("scene_save", "Simpan scene saat ini. Args: path (opsional, simpan sebagai).", _schema_any(Vector<String>{ "path" }), _tool_save_scene);
	p_server->register_tool("save_scene", "Alias dari scene_save.", _schema_any(Vector<String>{ "path" }), _tool_save_scene);
	p_server->register_tool("scene_manage", "Operasi scene. Args: op (create), path, root_class, root_name.", _schema(true, Vector<String>{ "op" }), _tool_scene_manage);
	p_server->register_tool("create_scene", "Alias dari scene_manage op=create. Args: path, root_class, root_name.", _schema(true, Vector<String>{ "path" }), _tool_create_scene);

	// Node tools.
	p_server->register_tool("node_create", "Tambahkan node ke scene. Args: class, name, parent (path relatif).", _schema(true, Vector<String>{ "class" }), _tool_add_node);
	p_server->register_tool("add_node", "Alias dari node_create.", _schema(true, Vector<String>{ "class" }), _tool_add_node);
	p_server->register_tool("node_instance", "Instance scene (.tscn/.glb/.fbx) ke scene terbuka. Args: scene, parent (path relatif), name (opsional).", _schema(true, Vector<String>{ "scene" }), _tool_instance_node);
	p_server->register_tool("node_manage", "Operasi node. Args: op (remove|rename|reparent), path, name, new_parent.", _schema(true, Vector<String>{ "op", "path" }), _tool_node_manage);
	p_server->register_tool("remove_node", "Alias dari node_manage op=remove. Args: path.", _schema(true, Vector<String>{ "path" }), _tool_remove_node);
	p_server->register_tool("rename_node", "Alias dari node_manage op=rename. Args: path, name.", _schema(true, Vector<String>{ "path", "name" }), _tool_rename_node);
	p_server->register_tool("reparent_node", "Alias dari node_manage op=reparent. Args: path, new_parent.", _schema(true, Vector<String>{ "path", "new_parent" }), _tool_reparent_node);
	p_server->register_tool("node_get_properties", "Baca properti node. Args: path, property.", _schema(true, Vector<String>{ "path", "property" }), _tool_get_node_property);
	p_server->register_tool("get_node_property", "Alias dari node_get_properties.", _schema(true, Vector<String>{ "path", "property" }), _tool_get_node_property);
	p_server->register_tool("node_set_property", "Atur properti node (dapat dibatalkan). Args: path, property, value.", _schema(true, Vector<String>{ "path", "property" }), _tool_set_node_property);
	p_server->register_tool("set_node_property", "Alias dari node_set_property.", _schema(true, Vector<String>{ "path", "property" }), _tool_set_node_property);

	// Script tools.
	p_server->register_tool("script_create", "Tulis file GDScript. Args: path, content.", _schema(true, Vector<String>{ "path", "content" }), _tool_write_script);
	p_server->register_tool("write_script", "Alias dari script_create.", _schema(true, Vector<String>{ "path", "content" }), _tool_write_script);
	p_server->register_tool("script_attach", "Lampirkan script ke node (dibuat otomatis jika belum ada). Args: path (node), script (path).", _schema(true, Vector<String>{ "path", "script" }), _tool_attach_script);
	p_server->register_tool("attach_script", "Alias dari script_attach.", _schema(true, Vector<String>{ "path", "script" }), _tool_attach_script);
	p_server->register_tool("script_patch", "Terapkan patch find/replace pada script. Args: path, find, replace, all (bool, ganti semua kemunculan).", _schema(true, Vector<String>{ "path", "find", "replace" }), _tool_script_patch);
	p_server->register_tool("script_manage", "Operasi script. Args: op (read), path.", _schema(true, Vector<String>{ "op", "path" }), _tool_read_script);
	p_server->register_tool("read_script", "Alias dari script_manage op=read. Args: path.", _schema(true, Vector<String>{ "path" }), _tool_read_script);
	p_server->register_tool("script_check", "Periksa parse/compile satu script GDScript tanpa menjalankan game. Args: path. Mengembalikan ok, error_count, errors [{file, line, message}], warnings.", _schema(true, Vector<String>{ "path" }), _tool_script_check);
	p_server->register_tool("project_script_check", "Periksa semua script .gd di proyek/folder. Args: pattern (default *.gd), path (default res://), limit (0=semua).", _schema_any(Vector<String>{ "pattern", "path", "limit" }), _tool_project_script_check);

	// Filesystem tools.
	p_server->register_tool("filesystem_manage", "Operasi filesystem. Args: op (read|write|list|remove|move), path, content, pattern, recursive, dest, confirm.", _schema_props(Vector<String>{ "op" }, Vector<String>{ "path", "content", "pattern", "recursive", "dest", "confirm" }), _tool_filesystem_manage);
	p_server->register_tool("read_file", "Alias dari filesystem_manage op=read. Args: path, json, binary (base64 untuk PNG/dll).", _schema(true, Vector<String>{ "path" }), _tool_read_file);
	p_server->register_tool("write_file", "Alias dari filesystem_manage op=write. Args: path, content.", _schema(true, Vector<String>{ "path", "content" }), _tool_write_file);
	p_server->register_tool("list_assets", "Alias dari filesystem_manage op=list. Args: pattern, recursive.", _schema_any(Vector<String>{ "pattern", "recursive" }), _tool_list_assets);

	// Project & run tools.
	p_server->register_tool("project_manage", "Operasi proyek. Args: op (info|get_setting|set_setting|reimport), name, value, save, path.", _schema_props(Vector<String>{ "op" }, Vector<String>{ "name", "value", "save", "path" }), _tool_project_manage);
	p_server->register_tool("project_info", "Alias dari project_manage op=info.", _schema_any(Vector<String>()), _tool_project_info);
	p_server->register_tool("get_project_setting", "Alias dari project_manage op=get_setting. Args: name.", _schema(true, Vector<String>{ "name" }), _tool_get_project_setting);
	p_server->register_tool("set_project_setting", "Alias dari project_manage op=set_setting. Args: name, value, save.", _schema_props(Vector<String>{ "name" }, Vector<String>{ "value", "save" }), _tool_set_project_setting);
	p_server->register_tool("project_run", "Jalankan/hentikan proyek. Args: op (play|run_scene|stop|state), path.", _schema(true, Vector<String>{ "op" }), _tool_project_run);
	p_server->register_tool("run_main_scene", "Alias dari project_run op=play.", _schema_any(Vector<String>()), _tool_run_main_scene);
	p_server->register_tool("run_custom_scene", "Alias dari project_run op=run_scene. Args: path.", _schema(true, Vector<String>{ "path" }), _tool_run_custom_scene);
	p_server->register_tool("stop_game", "Alias dari project_run op=stop.", _schema_any(Vector<String>()), _tool_stop_game);
	p_server->register_tool("game_state", "Alias dari project_run op=state (playing, current_scene, playing_scene, fps).", _schema_any(Vector<String>()), _tool_game_state);
	p_server->register_tool("game_tree", "Hierarki scene game yang sedang berjalan (termasuk isi instance + global_position). Args: tidak ada.", _schema_any(Vector<String>()), _tool_game_tree);

	// Game input.
	p_server->register_tool("game_manage", "Operasi game. Args: op (state|send_action|send_key|send_mouse|input), action/key/button, pressed, position, kind.", _schema(true, Vector<String>{ "op" }), _tool_game_manage);
	p_server->register_tool("send_input", "Alias dari game_manage op=input. Args: kind (action|key|mouse_button), action/key/button, pressed, position.", _schema(false, Vector<String>{ "kind", "action", "key", "button", "pressed", "position" }), _tool_send_input);

	// Editor utilities.
	p_server->register_tool("editor_screenshot", "Ambil screenshot viewport editor (atau game saat sedang berjalan). Mengembalikan gambar PNG + actual_source. Args: source (editor|2d|game|game2d|window=seluruh UI), max_width, save_path (.png), hide_gizmos (bool), focus_node (crop ke node).", _schema_any(Vector<String>{ "source", "max_width", "save_path", "hide_gizmos", "focus_node" }), _tool_screenshot);
	p_server->register_tool("screenshot", "Alias dari editor_screenshot.", _schema_any(Vector<String>{ "source", "max_width", "save_path", "hide_gizmos", "focus_node" }), _tool_screenshot);
	p_server->register_tool("batch_execute", "Jalankan beberapa tool dalam satu kali perjalanan. Args: operations (array berisi {tool: nama, arguments: {}}), stop_on_error (bool). Mengembalikan array hasil.", _schema_any(Vector<String>{ "operations", "stop_on_error" }), _tool_batch_execute);
	p_server->register_tool("logs_read", "Baca log error/peringatan/MCP editor. Args: level (all|error|warning|info), limit (0=semua), since_msec (hanya yang lebih baru), clear (kosongkan setelah dibaca).", _schema_any(Vector<String>{ "level", "limit", "since_msec", "clear" }), _tool_logs_read);
	p_server->register_tool("debugger_errors", "Baca error/peringatan panel Debugger editor (dari game berjalan). Args: level (all|error|warning), dedup (bool), limit (0=tanpa batas), stack (bool, sertakan stack live), clear (bool, bersihkan panel).", _schema_any(Vector<String>{ "level", "dedup", "limit", "stack", "clear" }), _tool_debugger_errors);
	p_server->register_tool("errors_summary", "Ringkasan gabungan error editor (logs) + panel Debugger game dalam satu panggilan. Args: level (all|error|warning), since_msec, clear (kosongkan log editor), dedup, stack.", _schema_any(Vector<String>{ "level", "since_msec", "clear", "dedup", "stack" }), _tool_errors_summary);
	p_server->register_tool("resource_check", "Muat satu resource (scene/script/texture/...) dan laporkan ok, tipe, can_instantiate, dependencies, serta error [{file, line, message}]. Args: path.", _schema(true, Vector<String>{ "path" }), _tool_resource_check);
	p_server->register_tool("refresh", "Pindai ulang filesystem proyek dan muat ulang scene/pengaturan proyek yang berubah di disk, tanpa memulai ulang editor.", _schema_any(Vector<String>()), _tool_refresh);
	p_server->register_tool("duplicate_node", "Duplikat node + subtree-nya sebagai sibling (undoable). Args: path, name (opsional).", _schema(true, Vector<String>{ "path" }), _tool_duplicate_node);
	p_server->register_tool("editor_undo", "Undo aksi terakhir di editor. Args: tidak ada.", _schema_any(Vector<String>()), _tool_undo);
	p_server->register_tool("editor_redo", "Redo aksi terakhir di editor. Args: tidak ada.", _schema_any(Vector<String>()), _tool_redo);
	p_server->register_tool("execute_script", "Jalankan snippet GDScript di editor dan kembalikan nilainya. WAJIB akhiri dengan 'return ...' untuk dapat output (maks 16000 char). Satu baris pakai ';'. EditorInterface/Engine/ProjectSettings tersedia. AWAS: infinite loop menggantung editor.", _schema(true, Vector<String>{ "code" }), _tool_execute_script);
	p_server->register_tool("glob", "Cari file se-project dengan pola (mis. *.gd, **/*.tscn; lewati .godot/.git). Args: pattern, path (default res://).", _schema(true, Vector<String>{ "pattern" }), _tool_glob);
	p_server->register_tool("grep_code", "Cari teks di file project (substring, per baris). Args: pattern, path (default res://), ext, max (default 50).", _schema(true, Vector<String>{ "pattern" }), _tool_grep_code);
	p_server->register_tool("path_to_uid", "Path res:// -> UID cache. Args: path.", _schema(true, Vector<String>{ "path" }), _tool_path_to_uid);
	p_server->register_tool("uid_to_path", "Cek UID terdaftar di UID cache. Args: uid.", _schema(true, Vector<String>{ "uid" }), _tool_uid_to_path);
	p_server->register_tool("class_ref", "Introspeksi ClassDB: method/properti/sinyal/konstanta sebuah class. Args: class_name, member (methods|properties|signals|constants|all).", _schema(true, Vector<String>{ "class_name" }), _tool_class_ref);

	// Rustudio-compatible generic editor tools.
	p_server->register_tool("selection_get", "Ambil node yang sedang dipilih di editor. Args: tidak ada.", _schema_any(Vector<String>()), _tool_selection_get);
	p_server->register_tool("selection_set", "Ganti selection editor dengan daftar path node. Args: paths (array string).", _schema(true, Vector<String>{ "paths" }), _tool_selection_set);
	p_server->register_tool("selection_clear", "Kosongkan selection editor. Args: tidak ada.", _schema_any(Vector<String>()), _tool_selection_clear);
	p_server->register_tool("camera_get", "Baca kamera viewport 3D editor: position, yaw/pitch/roll derajat, fov. Args: tidak ada.", _schema_any(Vector<String>()), _tool_camera_get);
	p_server->register_tool("camera_set", "Pindahkan kamera viewport 3D editor. Args: position [x,y,z], yaw, pitch, roll, fov.", _schema_any(Vector<String>{ "position", "yaw", "pitch", "roll", "fov" }), _tool_camera_set);
	p_server->register_tool("script_edit", "Edit isi script tanpa menulis ulang seluruh file. Args: op (append|prepend|insert|delete|replace), path, code/text, line, start_line, end_line, find, replace, all.", _schema_props(Vector<String>{ "op", "path" }, Vector<String>{ "code", "text", "line", "start_line", "end_line", "find", "replace", "all" }), _tool_script_edit);
	p_server->register_tool("node_set_properties", "Set satu properti pada banyak node dalam satu undo step. Args: paths, property, value.", _schema_props(Vector<String>{ "paths", "property" }, Vector<String>{ "value" }), _tool_node_set_properties);
	p_server->register_tool("node_rename_batch", "Rename banyak node dengan prefix/suffix/base_name. Args: paths, prefix, suffix, base_name.", _schema_props(Vector<String>{ "paths" }, Vector<String>{ "prefix", "suffix", "base_name" }), _tool_node_rename_batch);
	p_server->register_tool("node_clone_pattern", "Clone node dalam pola array/grid/circle. Args: path, op, count, step, rows, cols, spacing, center, radius, parent.", _schema_props(Vector<String>{ "path" }, Vector<String>{ "op", "count", "step", "rows", "cols", "spacing", "center", "radius", "parent" }), _tool_node_clone_pattern);
	p_server->register_tool("node_translate", "Geser banyak Node3D dengan delta global. Args: paths, delta [x,y,z].", _schema(true, Vector<String>{ "paths", "delta" }), _tool_node_translate);
	p_server->register_tool("node_bounding_box", "Hitung AABB global subtree VisualInstance3D. Args: path.", _schema_any(Vector<String>{ "path" }), _tool_node_bounding_box);
	p_server->register_tool("node_find", "Cari node berdasarkan class di subtree. Args: path, class, limit.", _schema_any(Vector<String>{ "path", "class", "limit" }), _tool_node_find);
	p_server->register_tool("node_count", "Hitung node dan class di subtree. Args: path, class.", _schema_any(Vector<String>{ "path", "class" }), _tool_node_count);
	p_server->register_tool("script_list", "Daftar script yang terpasang pada node di subtree. Args: path, limit.", _schema_any(Vector<String>{ "path", "limit" }), _tool_script_list);
	p_server->register_tool("node_group", "Kelola group Godot: op (add|remove|list|find), path, group, limit.", _schema_props(Vector<String>{ "op" }, Vector<String>{ "path", "group", "limit" }), _tool_node_group);
	p_server->register_tool("scene_audit", "Audit scene: jumlah node/class/script/visual/camera. Args: path.", _schema_any(Vector<String>{ "path" }), _tool_scene_audit);

	// Extended tools: unrestricted filesystem, modeling, materials/lighting,
	// camera framing and the full UI toolkit.
	mcp_register_ext_tools(p_server);
	for (McpExternalToolRegistrar registrar : _mcp_external_registrars()) {
		if (registrar) {
			registrar(p_server);
		}
	}
}

#endif // TOOLS_ENABLED