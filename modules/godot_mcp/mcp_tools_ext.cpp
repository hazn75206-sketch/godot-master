#include "mcp_tools.h"

#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "core/string/ustring.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "mcp_server.h"
#include "scene/2d/canvas_group.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/marker_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/node_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/rigid_body_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/3d/visual_instance_3d.h"
#include "scene/3d/world_environment.h"
#include "scene/gui/aspect_ratio_container.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/control.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/panel.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/subviewport_container.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/text_edit.h"
#include "scene/gui/texture_button.h"
#include "scene/gui/texture_rect.h"
#include "scene/gui/video_stream_player.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/node.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/cylinder_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/3d/sky_material.h"
#include "scene/resources/3d/sphere_shape_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/gradient.h"
#include "scene/resources/gradient_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"
#include "scene/resources/sky.h"
#include "scene/resources/video_stream.h"
#include "scene/resources/style_box_flat.h"

#include <vector>

#if defined(TOOLS_ENABLED)

// ---------------------------------------------------------------------------
// Shared helpers
// ---------------------------------------------------------------------------

static Node *_ext_scene_root() {
	EditorInterface *ei = EditorInterface::get_singleton();
	return ei ? ei->get_edited_scene_root() : nullptr;
}

static Node *_ext_resolve_node(const String &p_path) {
	Node *root = _ext_scene_root();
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
	Node *n = root->get_node_or_null(NodePath(p));
	if (n) {
		return n;
	}
	if (p == root->get_name()) {
		return root;
	}
	Vector<String> segs = p.split("/");
	if (segs.size() >= 2 && (segs[0] == root->get_name() || segs[0] == root->get_scene_file_path().get_file().get_basename())) {
		n = root->get_node_or_null(NodePath(p.substr(segs[0].length() + 1)));
		if (n) {
			return n;
		}
	}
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

static String _ext_rel_path(Node *p_node) {
	Node *root = _ext_scene_root();
	if (!root || !p_node) {
		return String();
	}
	return "/" + String(root->get_path_to(p_node));
}

static String _ext_unique_child_name(Node *p_parent, const String &p_base) {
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

static void _ext_set_owner_recursive(Node *p_node, Node *p_owner) {
	if (!p_node || !p_owner) {
		return;
	}
	p_node->set_owner(p_owner);
	for (int i = 0; i < p_node->get_child_count(); i++) {
		_ext_set_owner_recursive(p_node->get_child(i), p_owner);
	}
}

static Node *_ext_add_node(Node *p_parent, Node *p_node, Node *p_root, const String &p_action) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei || !p_parent || !p_node || !p_root) {
		if (p_node) {
			memdelete(p_node);
		}
		return nullptr;
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(p_action);
	ur->add_do_method(p_parent, "add_child", p_node, true);
	ur->add_do_method(p_node, "set_owner", p_root);
	ur->add_undo_method(p_node, "set_owner", (Object *)nullptr);
	ur->add_undo_method(p_parent, "remove_child", p_node);
	ur->commit_action();
	_ext_set_owner_recursive(p_node, p_root);
	return p_node;
}

static Node *_ext_find_class(Node *p_node, const String &p_class) {
	if (!p_node) {
		return nullptr;
	}
	if (p_node->is_class(p_class)) {
		return p_node;
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		Node *found = _ext_find_class(p_node->get_child(i), p_class);
		if (found) {
			return found;
		}
	}
	return nullptr;
}

static Vector3 _ext_vec3(const Variant &p_value, const Vector3 &p_fallback = Vector3()) {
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

static Vector2 _ext_vec2(const Variant &p_value, const Vector2 &p_fallback = Vector2()) {
	if (p_value.get_type() == Variant::ARRAY) {
		Array a = p_value;
		if (a.size() >= 2) {
			return Vector2(a[0], a[1]);
		}
	}
	if (p_value.get_type() == Variant::DICTIONARY) {
		Dictionary d = p_value;
		return Vector2(d.get("x", p_fallback.x), d.get("y", p_fallback.y));
	}
	return p_fallback;
}

static Array _ext_array3(const Vector3 &p_v) {
	Array a;
	a.append(p_v.x);
	a.append(p_v.y);
	a.append(p_v.z);
	return a;
}

static Array _ext_array2(const Vector2 &p_v) {
	Array a;
	a.append(p_v.x);
	a.append(p_v.y);
	return a;
}

static Color _ext_color(const Variant &p_value, const Color &p_fallback = Color(0.8, 0.8, 0.8, 1.0)) {
	if (p_value.get_type() == Variant::COLOR) {
		return p_value;
	}
	if (p_value.get_type() == Variant::STRING) {
		String s = String(p_value).strip_edges();
		if (!s.is_empty()) {
			return Color(s);
		}
	}
	if (p_value.get_type() == Variant::ARRAY) {
		Array a = p_value;
		if (a.size() >= 3) {
			float alpha = a.size() >= 4 ? (float)a[3] : 1.0f;
			return Color(a[0], a[1], a[2], alpha);
		}
	}
	if (p_value.get_type() == Variant::DICTIONARY) {
		Dictionary d = p_value;
		return Color(d.get("r", p_fallback.r), d.get("g", p_fallback.g), d.get("b", p_fallback.b), d.get("a", p_fallback.a));
	}
	return p_fallback;
}

static Dictionary _ext_schema_prop(const String &p_name) {
	static const char *const bools[] = {
		"collision", "recursive", "include_hidden", "create_dirs", "append", "autowrap",
		"clip_contents", "flat", "editable", "visible", "enabled", "shadow", "glow",
		"fog", "autoplay", "loop", "centered", "expand", "keep_aspect", "transparent",
		"emission", "unshaded", "double_sided", "case_sensitive", "all", "binary",
		"json", "confirm", "force", "overwrite", "primary", "stretch", "use_sky"
	};
	static const char *const ints[] = {
		"columns", "rows", "length", "start", "max_entries", "max_depth", "width",
		"height", "font_size", "corner_radius", "border_width", "tab_index", "context",
		"limit", "max", "margin", "separation", "priority"
	};
	static const char *const nums[] = {
		"metallic", "roughness", "transparency", "alpha", "energy", "range",
		"attenuation", "spot_angle", "spot_range", "exposure", "glow_intensity",
		"glow_strength", "fog_density", "near", "far", "ratio", "stretch_ratio",
		"scale_factor", "volume", "pitch", "sun_energy", "sun_angle", "fov"
	};
	static const char *const string_arrays[] = {
		"paths", "classes", "tags", "groups", "names", "args", "keys", "members",
		"scripts", "nodes", "properties_list", "pages", "colors"
	};
	static const char *const number_arrays[] = {
		"position", "rotation", "delta", "spacing", "center", "color", "size",
		"offset", "scale", "angles", "values_list", "from", "to", "min_size"
	};
	static const char *const object_arrays[] = {
		"operations", "steps", "items", "entries", "changes", "parts"
	};
	static const char *const objects[] = {
		"arguments", "properties", "params", "variables", "data", "values",
		"options", "metadata", "settings", "overrides"
	};

	if (p_name == "value") {
		return Dictionary();
	}
	for (const char *b : bools) {
		if (p_name == b) {
			return Dictionary{ { "type", "boolean" } };
		}
	}
	for (const char *i : ints) {
		if (p_name == i) {
			return Dictionary{ { "type", "integer" } };
		}
	}
	for (const char *n : nums) {
		if (p_name == n) {
			return Dictionary{ { "type", "number" } };
		}
	}
	for (const char *a : string_arrays) {
		if (p_name == a) {
			return Dictionary{ { "type", "array" }, { "items", Dictionary{ { "type", "string" } } } };
		}
	}
	for (const char *a : number_arrays) {
		if (p_name == a) {
			return Dictionary{ { "type", "array" }, { "items", Dictionary{ { "type", "number" } } } };
		}
	}
	for (const char *a : object_arrays) {
		if (p_name == a) {
			return Dictionary{ { "type", "array" }, { "items", Dictionary{ { "type", "object" } } } };
		}
	}
	for (const char *o : objects) {
		if (p_name == o) {
			if (p_name == "properties") {
				return Dictionary{ { "type", "object" }, { "additionalProperties", true } };
			}
			return Dictionary{ { "type", "object" } };
		}
	}
	return Dictionary{ { "type", "string" } };
}

static Dictionary _ext_schema(const Vector<String> &p_required, const Vector<String> &p_optional = Vector<String>()) {
	Dictionary props;
	for (const String &p : p_required) {
		props[p] = _ext_schema_prop(p);
	}
	for (const String &p : p_optional) {
		props[p] = _ext_schema_prop(p);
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

static Dictionary _ext_schema_any(const Vector<String> &p_optional = Vector<String>()) {
	return _ext_schema(Vector<String>(), p_optional);
}

// ---------------------------------------------------------------------------
// Unrestricted filesystem
// ---------------------------------------------------------------------------

static String _ext_fs_resolve(const String &p_path) {
	String path = p_path.strip_edges();
	if (path.is_empty()) {
		return path;
	}
	if (path.begins_with("res://") || path.begins_with("user://")) {
		return ProjectSettings::get_singleton()->globalize_path(path).simplify_path();
	}
	if (path == "~" || path.begins_with("~/")) {
		String home = OS::get_singleton()->get_system_dir(OS::SYSTEM_DIR_DOCUMENTS);
		if (!home.is_empty()) {
			path = path == "~" ? home : home.path_join(path.substr(2));
		}
	}
	if (!path.is_absolute_path()) {
		path = ProjectSettings::get_singleton()->globalize_path("res://").path_join(path);
	}
	return path.simplify_path();
}

static bool _ext_is_hidden_name(const String &p_name) {
	return p_name.begins_with(".");
}

static void _ext_fs_walk(const String &p_dir, const String &p_pattern, bool p_recursive, bool p_hidden, int p_depth, int p_max_depth, int p_max_entries, Array &r_out) {
	if (p_max_entries > 0 && (int)r_out.size() >= p_max_entries) {
		return;
	}
	if (p_depth > 64 || (p_max_depth > 0 && p_depth > p_max_depth)) {
		return;
	}
	Ref<DirAccess> da = DirAccess::open(p_dir);
	if (da.is_null()) {
		return;
	}
	da->list_dir_begin();
	String f = da->get_next();
	while (!f.is_empty()) {
		if (f == "." || f == "..") {
			f = da->get_next();
			continue;
		}
		if (p_max_entries > 0 && (int)r_out.size() >= p_max_entries) {
			break;
		}
		if (!p_hidden && _ext_is_hidden_name(f)) {
			f = da->get_next();
			continue;
		}
		String full = p_dir.path_join(f);
		bool is_dir = da->current_is_dir();
		bool match = p_pattern.is_empty() || p_pattern == "*" || f.match(p_pattern) || full.match(p_pattern);
		if (match) {
			Dictionary entry;
			entry["path"] = full;
			entry["name"] = f;
			entry["is_dir"] = is_dir;
			entry["size"] = is_dir ? 0 : FileAccess::get_size(full);
			r_out.append(entry);
		}
		if (is_dir && p_recursive) {
			_ext_fs_walk(full, p_pattern, true, p_hidden, p_depth + 1, p_max_depth, p_max_entries, r_out);
		}
		f = da->get_next();
	}
	da->list_dir_end();
}

static Variant _tool_fs_capabilities(const Dictionary &p_args) {
	Array roots;
	const char *candidates[] = {
		"/storage/emulated/0",
		"/sdcard",
		"/storage/emulated/0/Download",
		"/storage/emulated/0/Documents",
		"/storage/emulated/0/Android/data"
	};
	for (const char *c : candidates) {
		Ref<DirAccess> da = DirAccess::open(c);
		Dictionary d;
		d["path"] = String(c);
		d["readable"] = da.is_valid();
		roots.append(d);
	}
	Dictionary out;
	out["project_path"] = ProjectSettings::get_singleton()->globalize_path("res://").simplify_path();
	out["user_path"] = ProjectSettings::get_singleton()->globalize_path("user://").simplify_path();
	out["home"] = OS::get_singleton()->get_system_dir(OS::SYSTEM_DIR_DOCUMENTS);
	out["downloads"] = OS::get_singleton()->get_system_dir(OS::SYSTEM_DIR_DOWNLOADS);
	out["external_storage"] = DirAccess::open("/storage/emulated/0").is_valid();
	out["all_files_access"] = DirAccess::open("/storage/emulated/0").is_valid();
	out["roots"] = roots;
	out["note"] = "Akses mengikuti izin Android. Data privat app lain tidak dapat dibaca tanpa root.";
	return mcp_tool_ret_json(out);
}

static Variant _tool_fs_stat(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	if (in_path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	String path = _ext_fs_resolve(in_path);
	bool is_dir = DirAccess::dir_exists_absolute(path);
	bool is_file = FileAccess::exists(path);
	Dictionary out;
	out["input"] = in_path;
	out["path"] = path;
	out["exists"] = is_dir || is_file;
	out["is_dir"] = is_dir;
	out["is_file"] = is_file;
	if (is_file) {
		out["size"] = FileAccess::get_size(path);
		out["modified"] = (int64_t)FileAccess::get_modified_time(path);
	}
	return mcp_tool_ret_json(out);
}

static Variant _tool_fs_read(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	if (in_path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	String path = _ext_fs_resolve(in_path);
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("File tidak ditemukan: %s", path));
	}
	Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat membuka file (izin/ditolak): %s", path));
	}
	uint64_t total = f->get_length();
	int64_t start = (int64_t)p_args.get("start", (int64_t)p_args.get("offset", 0));
	if (start < 0) {
		start = 0;
	}
	if ((uint64_t)start > total) {
		start = (int64_t)total;
	}
	uint64_t available = total - (uint64_t)start;
	uint64_t wanted = (uint64_t)(int64_t)p_args.get("length", 0);
	if (wanted == 0 || wanted > available) {
		wanted = available;
	}
	if (start > 0) {
		f->seek((uint64_t)start);
	}
	Vector<uint8_t> buf;
	buf.resize((int)wanted);
	uint64_t got = wanted > 0 ? f->get_buffer(buf.ptrw(), wanted) : 0;
	if ((int)got < buf.size()) {
		buf.resize((int)got);
	}
	Dictionary out;
	out["input"] = in_path;
	out["path"] = path;
	out["size"] = (int64_t)total;
	out["start"] = start;
	out["length"] = (int64_t)got;
	out["eof"] = (uint64_t)start + got >= total;
	out["next_start"] = (int64_t)((uint64_t)start + got);
	if (p_args.get("binary", false)) {
		out["base64"] = CryptoCore::b64_encode_str(buf.ptr(), buf.size());
	} else {
		out["text"] = String::utf8((const char *)buf.ptr(), buf.size());
	}
	if (p_args.get("json", false) && !p_args.get("binary", false)) {
		Variant parsed = JSON::parse_string(out["text"]);
		if (parsed.get_type() != Variant::NIL) {
			out["json"] = parsed;
		}
	}
	return mcp_tool_ret_json(out);
}

static Variant _tool_fs_write(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	if (in_path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	String path = _ext_fs_resolve(in_path);
	bool append = p_args.get("append", false);
	bool create_dirs = p_args.get("create_dirs", true);
	if (create_dirs) {
		String dir = path.get_base_dir();
		if (!dir.is_empty()) {
			Error mk = DirAccess::make_dir_recursive_absolute(dir);
			if (mk != OK && mk != ERR_ALREADY_EXISTS) {
				return mcp_tool_ret_error(vformat("Gagal membuat direktori %s (err %d)", dir, (int)mk));
			}
		}
	}
	Ref<FileAccess> f;
	if (append && FileAccess::exists(path)) {
		f = FileAccess::open(path, FileAccess::READ_WRITE);
		if (f.is_valid()) {
			f->seek_end();
		}
	} else {
		f = FileAccess::open(path, FileAccess::WRITE);
	}
	if (f.is_null()) {
		return mcp_tool_ret_error(vformat("Tidak dapat menulis file: %s", path));
	}
	int64_t written = 0;
	if (p_args.get("base64", false)) {
		String b64 = p_args.get("content", String());
		CharString src = b64.utf8();
		Vector<uint8_t> data;
		data.resize(src.length());
		size_t decoded = 0;
		Error derr = CryptoCore::b64_decode(data.ptrw(), data.size(), &decoded, (const uint8_t *)src.ptr(), src.length());
		if (derr != OK) {
			f->close();
			return mcp_tool_ret_error("Base64 tidak valid.");
		}
		data.resize((int)decoded);
		f->store_buffer(data);
		written = data.size();
	} else {
		String content = p_args.get("content", String());
		f->store_string(content);
		written = content.utf8().length();
	}
	f->close();
	Dictionary out;
	out["input"] = in_path;
	out["path"] = path;
	out["bytes_written"] = written;
	out["append"] = append;
	return mcp_tool_ret_json(out);
}

static Variant _tool_fs_list(const Dictionary &p_args) {
	String in_path = p_args.get("path", String("/storage/emulated/0"));
	String path = _ext_fs_resolve(in_path);
	bool recursive = p_args.get("recursive", false);
	bool hidden = p_args.get("include_hidden", false);
	int max_depth = (int)p_args.get("max_depth", 0);
	int max_entries = (int)p_args.get("max_entries", 0);
	String pattern = p_args.get("pattern", String());
	Array entries;
	if (FileAccess::exists(path) && !DirAccess::dir_exists_absolute(path)) {
		Dictionary d;
		d["path"] = path;
		d["name"] = path.get_file();
		d["is_dir"] = false;
		d["size"] = FileAccess::get_size(path);
		entries.append(d);
	} else {
		_ext_fs_walk(path, pattern, recursive, hidden, 0, max_depth, max_entries, entries);
	}
	Dictionary out;
	out["input"] = in_path;
	out["path"] = path;
	out["recursive"] = recursive;
	out["count"] = entries.size();
	out["entries"] = entries;
	return mcp_tool_ret_json(out);
}

static Variant _tool_fs_mkdir(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	if (in_path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	String path = _ext_fs_resolve(in_path);
	Error err = DirAccess::make_dir_recursive_absolute(path);
	if (err != OK && err != ERR_ALREADY_EXISTS) {
		return mcp_tool_ret_error(vformat("Gagal membuat direktori %s (err %d)", path, (int)err));
	}
	return mcp_tool_ret_text(vformat("Direktori siap: %s", path));
}

static Error _ext_remove_recursive(const String &p_path) {
	if (DirAccess::dir_exists_absolute(p_path)) {
		Ref<DirAccess> da = DirAccess::open(p_path);
		if (da.is_null()) {
			return ERR_CANT_OPEN;
		}
		da->list_dir_begin();
		String f = da->get_next();
		while (!f.is_empty()) {
			if (f != "." && f != "..") {
				Error err = _ext_remove_recursive(p_path.path_join(f));
				if (err != OK) {
					da->list_dir_end();
					return err;
				}
			}
			f = da->get_next();
		}
		da->list_dir_end();
		return DirAccess::remove_absolute(p_path);
	}
	return DirAccess::remove_absolute(p_path);
}

static Variant _tool_fs_remove(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	if (in_path.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' wajib diisi.");
	}
	if (!p_args.get("confirm", false)) {
		return mcp_tool_ret_error("Hapus file/direktori butuh confirm=true.");
	}
	String path = _ext_fs_resolve(in_path);
	if (!FileAccess::exists(path) && !DirAccess::dir_exists_absolute(path)) {
		return mcp_tool_ret_error(vformat("Path tidak ditemukan: %s", path));
	}
	Error err = p_args.get("recursive", false) ? _ext_remove_recursive(path) : DirAccess::remove_absolute(path);
	if (err != OK) {
		return mcp_tool_ret_error(vformat("Gagal menghapus %s (err %d).", path, (int)err));
	}
	return mcp_tool_ret_text(vformat("Dihapus: %s", path));
}

static Variant _tool_fs_move(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	String in_dest = p_args.get("dest", String());
	if (in_path.is_empty() || in_dest.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' dan 'dest' wajib diisi.");
	}
	String path = _ext_fs_resolve(in_path);
	String dest = _ext_fs_resolve(in_dest);
	if (!FileAccess::exists(path) && !DirAccess::dir_exists_absolute(path)) {
		return mcp_tool_ret_error(vformat("Path tidak ditemukan: %s", path));
	}
	if (p_args.get("create_dirs", true)) {
		DirAccess::make_dir_recursive_absolute(dest.get_base_dir());
	}
	Error err = DirAccess::rename_absolute(path, dest);
	if (err != OK) {
		return mcp_tool_ret_error(vformat("Gagal memindah %s -> %s (err %d)", path, dest, (int)err));
	}
	return mcp_tool_ret_text(vformat("Dipindah: %s -> %s", path, dest));
}

static Variant _tool_fs_copy(const Dictionary &p_args) {
	String in_path = p_args.get("path", String());
	String in_dest = p_args.get("dest", String());
	if (in_path.is_empty() || in_dest.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' dan 'dest' wajib diisi.");
	}
	String path = _ext_fs_resolve(in_path);
	String dest = _ext_fs_resolve(in_dest);
	if (!FileAccess::exists(path)) {
		return mcp_tool_ret_error(vformat("File tidak ditemukan: %s", path));
	}
	if (p_args.get("create_dirs", true)) {
		DirAccess::make_dir_recursive_absolute(dest.get_base_dir());
	}
	Error err = DirAccess::copy_absolute(path, dest);
	if (err != OK) {
		return mcp_tool_ret_error(vformat("Gagal copy %s -> %s (err %d)", path, dest, (int)err));
	}
	return mcp_tool_ret_text(vformat("Dicopy: %s -> %s", path, dest));
}

static Variant _tool_fs_glob(const Dictionary &p_args) {
	String pattern = p_args.get("pattern", String());
	if (pattern.is_empty()) {
		pattern = "*";
	}
	String in_path = p_args.get("path", String("/storage/emulated/0"));
	String path = _ext_fs_resolve(in_path);
	bool recursive = p_args.get("recursive", true);
	bool hidden = p_args.get("include_hidden", false);
	int max_entries = (int)p_args.get("max_entries", 0);
	Array entries;
	_ext_fs_walk(path, pattern, recursive, hidden, 0, (int)p_args.get("max_depth", 0), max_entries, entries);
	Array files;
	for (int i = 0; i < entries.size(); i++) {
		Dictionary d = entries[i];
		if (!(bool)d.get("is_dir", false)) {
			files.append(d.get("path", String()));
		}
	}
	Dictionary out;
	out["pattern"] = pattern;
	out["path"] = path;
	out["count"] = files.size();
	out["files"] = files;
	return mcp_tool_ret_json(out);
}

static Variant _tool_fs_grep(const Dictionary &p_args) {
	String pattern = p_args.get("pattern", String());
	if (pattern.is_empty()) {
		return mcp_tool_ret_error("Argumen 'pattern' wajib diisi.");
	}
	String in_path = p_args.get("path", String("/storage/emulated/0"));
	String path = _ext_fs_resolve(in_path);
	bool recursive = p_args.get("recursive", true);
	bool hidden = p_args.get("include_hidden", false);
	bool case_sensitive = p_args.get("case_sensitive", true);
	int max_entries = (int)p_args.get("max_entries", 0);
	int context = MAX(0, (int)p_args.get("context", 0));
	String exts = p_args.get("ext", String());
	Vector<String> ext_list;
	for (const String &e : exts.split(",")) {
		if (!e.strip_edges().is_empty()) {
			ext_list.append(e.strip_edges());
		}
	}
	Array entries;
	_ext_fs_walk(path, String(), recursive, hidden, 0, (int)p_args.get("max_depth", 0), 0, entries);
	Array matches;
	int scanned = 0;
	for (int i = 0; i < entries.size() && (max_entries <= 0 || matches.size() < max_entries); i++) {
		Dictionary d = entries[i];
		if ((bool)d.get("is_dir", false)) {
			continue;
		}
		String file = d.get("path", String());
		bool ext_ok = ext_list.is_empty();
		for (const String &e : ext_list) {
			if (file.ends_with(e)) {
				ext_ok = true;
				break;
			}
		}
		if (!ext_ok || (int64_t)d.get("size", 0) > 8 * 1024 * 1024) {
			continue;
		}
		Ref<FileAccess> f = FileAccess::open(file, FileAccess::READ);
		if (f.is_null()) {
			continue;
		}
		scanned++;
		String text = f->get_as_text();
		Vector<String> lines = text.split("\n");
		String needle = case_sensitive ? pattern : pattern.to_lower();
		for (int ln = 0; ln < lines.size() && (max_entries <= 0 || matches.size() < max_entries); ln++) {
			String line = case_sensitive ? lines[ln] : lines[ln].to_lower();
			if (line.contains(needle)) {
				Dictionary m;
				m["path"] = file;
				m["line"] = ln + 1;
				m["text"] = lines[ln].strip_edges();
				if (context > 0) {
					Array before;
					Array after;
					for (int b = MAX(0, ln - context); b < ln; b++) {
						before.append(lines[b]);
					}
					for (int a = ln + 1; a <= MIN(lines.size() - 1, ln + context); a++) {
						after.append(lines[a]);
					}
					m["before"] = before;
					m["after"] = after;
				}
				matches.append(m);
			}
		}
	}
	Dictionary out;
	out["pattern"] = pattern;
	out["path"] = path;
	out["files_scanned"] = scanned;
	out["count"] = matches.size();
	out["matches"] = matches;
	return mcp_tool_ret_json(out);
}


// ---------------------------------------------------------------------------
// Modeling
// ---------------------------------------------------------------------------

static Node *_ext_parent_from(const Dictionary &p_args, String &r_err) {
	String parent_path = p_args.get("parent", String());
	Node *root = _ext_scene_root();
	if (!root) {
		r_err = "Tidak ada scene yang terbuka.";
		return nullptr;
	}
	if (parent_path.is_empty() || parent_path == "." || parent_path == "/") {
		return root;
	}
	Node *parent = _ext_resolve_node(parent_path);
	if (!parent) {
		r_err = vformat("Parent tidak ditemukan: %s", parent_path);
	}
	return parent;
}

static Ref<Mesh> _ext_make_mesh(const String &p_shape, const Vector3 &p_size) {
	String shape = p_shape.to_lower();
	Vector3 size = Vector3(MAX(0.01f, p_size.x), MAX(0.01f, p_size.y), MAX(0.01f, p_size.z));
	if (shape == "sphere") {
		Ref<SphereMesh> m;
		m.instantiate();
		float d = MIN(size.x, MIN(size.y, size.z));
		m->set_radius(d * 0.5f);
		m->set_height(d);
		return m;
	}
	if (shape == "cylinder") {
		Ref<CylinderMesh> m;
		m.instantiate();
		m->set_top_radius(size.x * 0.5f);
		m->set_bottom_radius(size.x * 0.5f);
		m->set_height(size.y);
		return m;
	}
	if (shape == "capsule") {
		Ref<CapsuleMesh> m;
		m.instantiate();
		m->set_radius(size.x * 0.5f);
		m->set_height(size.y);
		return m;
	}
	if (shape == "prism" || shape == "wedge") {
		Ref<PrismMesh> m;
		m.instantiate();
		m->set_size(size);
		return m;
	}
	Ref<BoxMesh> m;
	m.instantiate();
	m->set_size(size);
	return m;
}

static Ref<Shape3D> _ext_make_shape(const String &p_shape, const Vector3 &p_size) {
	String shape = p_shape.to_lower();
	Vector3 size = Vector3(MAX(0.01f, p_size.x), MAX(0.01f, p_size.y), MAX(0.01f, p_size.z));
	if (shape == "sphere") {
		Ref<SphereShape3D> s;
		s.instantiate();
		s->set_radius(MIN(size.x, MIN(size.y, size.z)) * 0.5f);
		return s;
	}
	if (shape == "cylinder") {
		Ref<CylinderShape3D> s;
		s.instantiate();
		s->set_radius(size.x * 0.5f);
		s->set_height(size.y);
		return s;
	}
	if (shape == "capsule") {
		Ref<CapsuleShape3D> s;
		s.instantiate();
		s->set_radius(size.x * 0.5f);
		s->set_height(size.y);
		return s;
	}
	Ref<BoxShape3D> s;
	s.instantiate();
	s->set_size(size);
	return s;
}

static void _ext_apply_shape(Node *p_target, const String &p_shape, const Vector3 &p_size) {
	if (!p_target) {
		return;
	}
	String shape = p_shape.to_lower();
	if (shape.is_empty()) {
		shape = p_target->has_meta("mcp_shape") ? String(p_target->get_meta("mcp_shape")) : String("box");
	}
	MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(p_target);
	if (!mesh) {
		mesh = Object::cast_to<MeshInstance3D>(p_target->get_node_or_null(NodePath("Mesh")));
	}
	if (mesh) {
		mesh->set_mesh(_ext_make_mesh(shape, p_size));
	}
	CollisionShape3D *col = Object::cast_to<CollisionShape3D>(p_target);
	if (!col) {
		col = Object::cast_to<CollisionShape3D>(p_target->get_node_or_null(NodePath("Body/Collision")));
	}
	if (col) {
		col->set_shape(_ext_make_shape(shape, p_size));
	}
	p_target->set_meta("mcp_shape", shape);
	p_target->set_meta("mcp_size", p_size);
}

static Variant _tool_model_create_part(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String shape = String(p_args.get("shape", String("box"))).to_lower();
	Vector3 size = _ext_vec3(p_args.get("size", Variant()), Vector3(1, 1, 1));
	Vector3 pos = _ext_vec3(p_args.get("position", Variant()), Vector3());
	Vector3 rot = _ext_vec3(p_args.get("rotation", Variant()), Vector3());
	String name = p_args.get("name", String("Part"));
	name = _ext_unique_child_name(parent, name);

	Node3D *part = memnew(Node3D);
	part->set_name(name);
	part->set_position(pos);
	part->set_rotation_degrees(rot);
	part->set_meta("mcp_shape", shape);
	part->set_meta("mcp_size", size);

	MeshInstance3D *mesh = memnew(MeshInstance3D);
	mesh->set_name("Mesh");
	mesh->set_mesh(_ext_make_mesh(shape, size));
	part->add_child(mesh);

	bool collision = p_args.get("collision", true);
	if (collision) {
		StaticBody3D *body = memnew(StaticBody3D);
		body->set_name("Body");
		CollisionShape3D *col = memnew(CollisionShape3D);
		col->set_name("Collision");
		col->set_shape(_ext_make_shape(shape, size));
		body->add_child(col);
		part->add_child(body);
	}

	if (!_ext_add_node(parent, part, root, vformat("MCP: membuat part %s", name))) {
		return mcp_tool_ret_error("Gagal menambahkan part.");
	}

	if (p_args.has("color") || p_args.has("hex")) {
		Variant cv = p_args.has("color") ? p_args["color"] : p_args["hex"];
		Ref<StandardMaterial3D> mat;
		mat.instantiate();
		mat->set_albedo(_ext_color(cv));
		mesh->set_material_override(mat);
	}

	Dictionary out;
	out["path"] = _ext_rel_path(part);
	out["name"] = name;
	out["shape"] = shape;
	out["size"] = _ext_array3(size);
	out["collision"] = collision;
	out["mesh_path"] = _ext_rel_path(mesh);
	if (collision) {
		out["body_path"] = _ext_rel_path(part->get_node_or_null(NodePath("Body")));
	}
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_create_model(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Model")));
	Node3D *n = memnew(Node3D);
	n->set_name(name);
	n->set_position(_ext_vec3(p_args.get("position", Variant()), Vector3()));
	n->set_rotation_degrees(_ext_vec3(p_args.get("rotation", Variant()), Vector3()));
	if (!_ext_add_node(parent, n, root, vformat("MCP: membuat model %s", name))) {
		return mcp_tool_ret_error("Gagal menambahkan model.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(n);
	out["name"] = name;
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_create_folder(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Folder")));
	Node *n = memnew(Node);
	n->set_name(name);
	if (!_ext_add_node(parent, n, root, vformat("MCP: membuat folder %s", name))) {
		return mcp_tool_ret_error("Gagal menambahkan folder.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(n);
	out["name"] = name;
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_create_mesh(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String mesh_path = p_args.get("mesh", String());
	Ref<Mesh> mesh;
	if (!mesh_path.is_empty()) {
		mesh = ResourceLoader::load(mesh_path, "Mesh");
		if (mesh.is_null()) {
			return mcp_tool_ret_error(vformat("Mesh tidak dapat dimuat: %s", mesh_path));
		}
	} else {
		String shape = String(p_args.get("shape", String("box"))).to_lower();
		mesh = _ext_make_mesh(shape, _ext_vec3(p_args.get("size", Variant()), Vector3(1, 1, 1)));
	}
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Mesh")));
	MeshInstance3D *mi = memnew(MeshInstance3D);
	mi->set_name(name);
	mi->set_mesh(mesh);
	mi->set_position(_ext_vec3(p_args.get("position", Variant()), Vector3()));
	mi->set_rotation_degrees(_ext_vec3(p_args.get("rotation", Variant()), Vector3()));
	mi->set_scale(_ext_vec3(p_args.get("scale", Variant()), Vector3(1, 1, 1)));
	if (!_ext_add_node(parent, mi, root, vformat("MCP: membuat mesh %s", name))) {
		return mcp_tool_ret_error("Gagal menambahkan mesh.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(mi);
	out["name"] = name;
	out["mesh"] = mi->get_mesh().is_valid() ? mi->get_mesh()->get_path() : String();
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_create_csg_union(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	if (!ClassDB::class_exists("CSGCombiner3D")) {
		return mcp_tool_ret_error("CSGCombiner3D tidak tersedia pada build ini.");
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("CSGUnion")));
	Object *obj = ClassDB::instantiate("CSGCombiner3D");
	Node *n = Object::cast_to<Node>(obj);
	if (!n) {
		if (obj) {
			memdelete(obj);
		}
		return mcp_tool_ret_error("Gagal membuat CSGCombiner3D.");
	}
	n->set_name(name);
	if (n->has_method("set_position")) {
		n->set("position", _ext_vec3(p_args.get("position", Variant()), Vector3()));
	}
	if (!_ext_add_node(parent, n, root, vformat("MCP: membuat CSG union %s", name))) {
		return mcp_tool_ret_error("Gagal menambahkan CSG union.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(n);
	out["name"] = name;
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_create_marker(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Marker3D")));
	Marker3D *m = memnew(Marker3D);
	m->set_name(name);
	m->set_position(_ext_vec3(p_args.get("position", Variant()), Vector3()));
	if (!_ext_add_node(parent, m, root, vformat("MCP: membuat marker %s", name))) {
		return mcp_tool_ret_error("Gagal menambahkan marker.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(m);
	out["name"] = name;
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_set_transform(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("EditorInterface tidak tersedia.");
	}
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		String one = p_args.get("path", String());
		if (!one.is_empty()) {
			paths.append(one);
		}
	}
	if (paths.is_empty()) {
		return mcp_tool_ret_error("Argumen 'path' atau 'paths' wajib diisi.");
	}
	bool has_pos = p_args.has("position");
	bool has_rot = p_args.has("rotation");
	bool has_scale = p_args.has("scale");
	if (!has_pos && !has_rot && !has_scale) {
		return mcp_tool_ret_error("Isi minimal salah satu: position, rotation, scale.");
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: mengubah transform model");
	int count = 0;
	Array missing;
	for (int i = 0; i < paths.size(); i++) {
		Node3D *n = Object::cast_to<Node3D>(_ext_resolve_node(paths[i]));
		if (!n) {
			missing.append(paths[i]);
			continue;
		}
		if (has_pos) {
			Vector3 old = n->get_position();
			ur->add_do_method(n, "set_position", _ext_vec3(p_args["position"], old));
			ur->add_undo_method(n, "set_position", old);
		}
		if (has_rot) {
			Vector3 old = n->get_rotation_degrees();
			ur->add_do_method(n, "set_rotation_degrees", _ext_vec3(p_args["rotation"], old));
			ur->add_undo_method(n, "set_rotation_degrees", old);
		}
		if (has_scale) {
			Vector3 old = n->get_scale();
			ur->add_do_method(n, "set_scale", _ext_vec3(p_args["scale"], old));
			ur->add_undo_method(n, "set_scale", old);
		}
		count++;
	}
	ur->commit_action();
	Dictionary out;
	out["changed"] = count;
	out["failed"] = missing;
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_set_size(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *n = _ext_resolve_node(p_args.get("path", String()));
	if (!ei || !n) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	Vector3 size = _ext_vec3(p_args.get("size", Variant()), Vector3(1, 1, 1));
	String shape = String(p_args.get("shape", String())).to_lower();
	if (shape.is_empty()) {
		shape = n->has_meta("mcp_shape") ? String(n->get_meta("mcp_shape")) : String("box");
	}
	MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(n);
	if (!mesh) {
		mesh = Object::cast_to<MeshInstance3D>(n->get_node_or_null(NodePath("Mesh")));
	}
	CollisionShape3D *col = Object::cast_to<CollisionShape3D>(n);
	if (!col) {
		col = Object::cast_to<CollisionShape3D>(n->get_node_or_null(NodePath("Body/Collision")));
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: mengubah ukuran model");
	if (mesh) {
		Ref<Mesh> old = mesh->get_mesh();
		ur->add_do_method(mesh, "set_mesh", _ext_make_mesh(shape, size));
		ur->add_undo_method(mesh, "set_mesh", old);
	}
	if (col) {
		Ref<Shape3D> old = col->get_shape();
		ur->add_do_method(col, "set_shape", _ext_make_shape(shape, size));
		ur->add_undo_method(col, "set_shape", old);
	}
	ur->add_do_method(n, "set_meta", "mcp_shape", shape);
	ur->add_do_method(n, "set_meta", "mcp_size", size);
	ur->add_undo_method(n, "set_meta", "mcp_shape", n->has_meta("mcp_shape") ? n->get_meta("mcp_shape") : Variant());
	ur->add_undo_method(n, "set_meta", "mcp_size", n->has_meta("mcp_size") ? n->get_meta("mcp_size") : Variant());
	ur->commit_action();
	if (!mesh && !col) {
		return mcp_tool_ret_error("Tidak ada MeshInstance3D/CollisionShape3D pada target.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(n);
	out["shape"] = shape;
	out["size"] = _ext_array3(size);
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_set_collision(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *n = _ext_resolve_node(p_args.get("path", String()));
	if (!ei || !n) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	Node *root = _ext_scene_root();
	bool enabled = p_args.get("collision", true);
	Node *body = n->get_node_or_null(NodePath("Body"));
	if (!enabled) {
		if (!body) {
			return mcp_tool_ret_text("Target tidak memiliki collision.");
		}
		Node *parent = body->get_parent();
		EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
		ur->create_action("MCP: menonaktifkan collision");
		ur->add_do_method(parent, "remove_child", body);
		ur->add_undo_method(parent, "add_child", body, true);
		ur->add_undo_method(body, "set_owner", root);
		ur->commit_action();
		return mcp_tool_ret_text("Collision dimatikan.");
	}
	if (body) {
		return mcp_tool_ret_text("Collision sudah aktif.");
	}
	String shape = n->has_meta("mcp_shape") ? String(n->get_meta("mcp_shape")) : String("box");
	Vector3 size = n->has_meta("mcp_size") ? Vector3(n->get_meta("mcp_size")) : Vector3(1, 1, 1);
	StaticBody3D *b = memnew(StaticBody3D);
	b->set_name("Body");
	CollisionShape3D *col = memnew(CollisionShape3D);
	col->set_name("Collision");
	col->set_shape(_ext_make_shape(shape, size));
	b->add_child(col);
	if (!_ext_add_node(n, b, root, "MCP: mengaktifkan collision")) {
		return mcp_tool_ret_error("Gagal membuat collision.");
	}
	return mcp_tool_ret_text("Collision diaktifkan.");
}

static Variant _tool_model_set_primary(const Dictionary &p_args) {
	EditorInterface *ei = EditorInterface::get_singleton();
	Node *n = _ext_resolve_node(p_args.get("path", String()));
	if (!ei || !n) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	bool old_has = n->has_meta("mcp_primary");
	Variant old = old_has ? n->get_meta("mcp_primary") : Variant();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: set primary");
	ur->add_do_method(n, "set_meta", "mcp_primary", true);
	if (old_has) {
		ur->add_undo_method(n, "set_meta", "mcp_primary", old);
	} else {
		ur->add_undo_method(n, "remove_meta", "mcp_primary");
	}
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Primary: %s", _ext_rel_path(n)));
}

static Variant _tool_model_group(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		return mcp_tool_ret_error("Argumen 'paths' wajib diisi.");
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Model")));
	Node3D *group = memnew(Node3D);
	group->set_name(name);
	if (!_ext_add_node(parent, group, root, vformat("MCP: membuat group %s", name))) {
		return mcp_tool_ret_error("Gagal membuat group.");
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: memasukkan node ke group");
	Array moved;
	Array failed;
	for (int i = 0; i < paths.size(); i++) {
		Node *n = _ext_resolve_node(paths[i]);
		if (!n || n == root || n == group) {
			failed.append(paths[i]);
			continue;
		}
		Node *old_parent = n->get_parent();
		ur->add_do_method(n, "reparent", group, true);
		ur->add_undo_method(n, "reparent", old_parent, true);
		moved.append(_ext_rel_path(n));
	}
	ur->commit_action();
	Dictionary out;
	out["group"] = _ext_rel_path(group);
	out["moved"] = moved;
	out["failed"] = failed;
	return mcp_tool_ret_json(out);
}

static Variant _tool_model_ungroup(const Dictionary &p_args) {
	Node *group = _ext_resolve_node(p_args.get("path", String()));
	Node *root = _ext_scene_root();
	if (!group || !root || group == root) {
		return mcp_tool_ret_error(vformat("Node tidak ditemukan: %s", p_args.get("path", String())));
	}
	Node *parent = group->get_parent();
	if (!parent) {
		return mcp_tool_ret_error("Group tidak punya parent.");
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: ungroup");
	Array children;
	for (int i = 0; i < group->get_child_count(); i++) {
		children.append(group->get_child(i));
	}
	for (int i = 0; i < children.size(); i++) {
		Node *child = Object::cast_to<Node>(children[i]);
		ur->add_do_method(child, "reparent", parent, true);
		ur->add_undo_method(child, "reparent", group, true);
	}
	ur->add_do_method(parent, "remove_child", group);
	ur->add_undo_method(parent, "add_child", group, true);
	ur->add_undo_method(group, "set_owner", root);
	ur->commit_action();
	Dictionary out;
	out["path"] = _ext_rel_path(group);
	out["children"] = children.size();
	return mcp_tool_ret_json(out);
}

// ---------------------------------------------------------------------------
// Materials and lighting
// ---------------------------------------------------------------------------

struct ExtColorPreset {
	const char *name;
	Color color;
};

static const ExtColorPreset ext_color_presets[] = {
	{ "amber", Color(1.00, 0.75, 0.00) },
	{ "beige", Color(0.96, 0.91, 0.78) },
	{ "black", Color(0.02, 0.02, 0.02) },
	{ "blue", Color(0.10, 0.35, 0.95) },
	{ "bronze", Color(0.55, 0.35, 0.18) },
	{ "brown", Color(0.35, 0.20, 0.10) },
	{ "charcoal", Color(0.16, 0.16, 0.18) },
	{ "chocolate", Color(0.35, 0.18, 0.10) },
	{ "copper", Color(0.72, 0.45, 0.20) },
	{ "coral", Color(1.00, 0.45, 0.35) },
	{ "crimson", Color(0.70, 0.05, 0.15) },
	{ "cyan", Color(0.00, 0.85, 0.90) },
	{ "dark_gray", Color(0.25, 0.25, 0.27) },
	{ "emerald", Color(0.05, 0.65, 0.35) },
	{ "forest_green", Color(0.10, 0.40, 0.15) },
	{ "gold", Color(1.00, 0.80, 0.20) },
	{ "gray", Color(0.55, 0.55, 0.55) },
	{ "green", Color(0.15, 0.75, 0.20) },
	{ "hot_pink", Color(1.00, 0.20, 0.55) },
	{ "ice_blue", Color(0.70, 0.90, 1.00) },
	{ "indigo", Color(0.30, 0.15, 0.70) },
	{ "ivory", Color(1.00, 0.98, 0.90) },
	{ "lavender", Color(0.72, 0.60, 0.90) },
	{ "light_gray", Color(0.82, 0.82, 0.82) },
	{ "lime", Color(0.60, 1.00, 0.10) },
	{ "magenta", Color(0.90, 0.05, 0.70) },
	{ "mint", Color(0.55, 0.95, 0.70) },
	{ "navy", Color(0.05, 0.10, 0.35) },
	{ "olive", Color(0.45, 0.45, 0.10) },
	{ "orange", Color(1.00, 0.45, 0.05) },
	{ "peach", Color(1.00, 0.70, 0.55) },
	{ "pink", Color(1.00, 0.55, 0.75) },
	{ "purple", Color(0.55, 0.10, 0.70) },
	{ "red", Color(0.90, 0.05, 0.05) },
	{ "royal_blue", Color(0.10, 0.20, 0.80) },
	{ "rust", Color(0.60, 0.25, 0.10) },
	{ "salmon", Color(0.95, 0.50, 0.45) },
	{ "sand", Color(0.85, 0.75, 0.55) },
	{ "scarlet", Color(0.85, 0.02, 0.05) },
	{ "silver", Color(0.75, 0.75, 0.78) },
	{ "sky_blue", Color(0.40, 0.70, 1.00) },
	{ "tan", Color(0.75, 0.60, 0.40) },
	{ "tangerine", Color(1.00, 0.55, 0.05) },
	{ "teal", Color(0.00, 0.55, 0.55) },
	{ "turquoise", Color(0.10, 0.85, 0.75) },
	{ "violet", Color(0.55, 0.25, 0.90) },
	{ "white", Color(0.95, 0.95, 0.95) },
	{ "yellow", Color(1.00, 0.92, 0.10) }
};

struct ExtMaterialPreset {
	const char *name;
	Color albedo;
	float metallic;
	float roughness;
	bool emission;
	Color emission_color;
	float alpha;
};

static const ExtMaterialPreset ext_material_presets[] = {
	{ "asphalt", Color(0.12, 0.12, 0.13), 0.0, 0.95, false, Color(), 1.0 },
	{ "basalt", Color(0.16, 0.15, 0.16), 0.1, 0.85, false, Color(), 1.0 },
	{ "brick", Color(0.55, 0.20, 0.12), 0.0, 0.85, false, Color(), 1.0 },
	{ "cardboard", Color(0.65, 0.48, 0.28), 0.0, 0.95, false, Color(), 1.0 },
	{ "carpet", Color(0.45, 0.18, 0.18), 0.0, 0.98, false, Color(), 1.0 },
	{ "ceramic_tiles", Color(0.82, 0.84, 0.86), 0.0, 0.25, false, Color(), 1.0 },
	{ "clay_roof_tiles", Color(0.55, 0.25, 0.14), 0.0, 0.80, false, Color(), 1.0 },
	{ "cobblestone", Color(0.38, 0.38, 0.36), 0.0, 0.92, false, Color(), 1.0 },
	{ "concrete", Color(0.55, 0.55, 0.52), 0.0, 0.92, false, Color(), 1.0 },
	{ "corroded_metal", Color(0.38, 0.32, 0.25), 0.75, 0.75, false, Color(), 1.0 },
	{ "cracked_lava", Color(0.18, 0.05, 0.02), 0.0, 0.85, true, Color(1.0, 0.25, 0.02), 1.0 },
	{ "diamond_plate", Color(0.70, 0.75, 0.80), 0.9, 0.20, false, Color(), 1.0 },
	{ "fabric", Color(0.55, 0.25, 0.35), 0.0, 0.98, false, Color(), 1.0 },
	{ "foil", Color(0.80, 0.82, 0.85), 0.95, 0.12, false, Color(), 1.0 },
	{ "force_field", Color(0.10, 0.70, 1.00), 0.0, 0.15, true, Color(0.1, 0.6, 1.0), 0.45 },
	{ "glacier", Color(0.65, 0.85, 1.00), 0.0, 0.18, false, Color(), 0.85 },
	{ "glass", Color(0.75, 0.90, 1.00), 0.0, 0.05, false, Color(), 0.30 },
	{ "granite", Color(0.45, 0.42, 0.40), 0.0, 0.55, false, Color(), 1.0 },
	{ "grass", Color(0.14, 0.55, 0.16), 0.0, 0.90, false, Color(), 1.0 },
	{ "ground", Color(0.30, 0.22, 0.14), 0.0, 0.95, false, Color(), 1.0 },
	{ "ice", Color(0.65, 0.88, 1.00), 0.0, 0.10, false, Color(), 0.75 },
	{ "leafy_grass", Color(0.10, 0.42, 0.12), 0.0, 0.95, false, Color(), 1.0 },
	{ "leather", Color(0.32, 0.16, 0.08), 0.0, 0.80, false, Color(), 1.0 },
	{ "limestone", Color(0.78, 0.75, 0.65), 0.0, 0.70, false, Color(), 1.0 },
	{ "marble", Color(0.88, 0.88, 0.90), 0.0, 0.25, false, Color(), 1.0 },
	{ "metal", Color(0.55, 0.58, 0.62), 0.85, 0.30, false, Color(), 1.0 },
	{ "mud", Color(0.28, 0.18, 0.10), 0.0, 0.98, false, Color(), 1.0 },
	{ "neon", Color(0.05, 0.9, 0.9), 0.0, 0.25, true, Color(0.0, 1.0, 1.0), 1.0 },
	{ "pavement", Color(0.48, 0.48, 0.46), 0.0, 0.95, false, Color(), 1.0 },
	{ "pebble", Color(0.45, 0.43, 0.40), 0.0, 0.92, false, Color(), 1.0 },
	{ "plaster", Color(0.82, 0.78, 0.70), 0.0, 0.80, false, Color(), 1.0 },
	{ "plastic", Color(0.65, 0.68, 0.72), 0.0, 0.45, false, Color(), 1.0 },
	{ "rock", Color(0.35, 0.33, 0.30), 0.0, 0.92, false, Color(), 1.0 },
	{ "roof_shingles", Color(0.30, 0.24, 0.20), 0.0, 0.90, false, Color(), 1.0 },
	{ "rubber", Color(0.10, 0.10, 0.10), 0.0, 0.98, false, Color(), 1.0 },
	{ "salt", Color(0.90, 0.90, 0.86), 0.0, 0.60, false, Color(), 1.0 },
	{ "sand", Color(0.82, 0.72, 0.50), 0.0, 0.92, false, Color(), 1.0 },
	{ "sandstone", Color(0.72, 0.58, 0.38), 0.0, 0.85, false, Color(), 1.0 },
	{ "slate", Color(0.28, 0.30, 0.32), 0.0, 0.65, false, Color(), 1.0 },
	{ "smooth_plastic", Color(0.55, 0.62, 0.72), 0.0, 0.25, false, Color(), 1.0 },
	{ "snow", Color(0.92, 0.95, 1.00), 0.0, 0.45, false, Color(), 1.0 },
	{ "water", Color(0.10, 0.35, 0.65), 0.0, 0.05, false, Color(), 0.65 },
	{ "wood", Color(0.42, 0.25, 0.12), 0.0, 0.80, false, Color(), 1.0 },
	{ "wood_planks", Color(0.50, 0.30, 0.15), 0.0, 0.78, false, Color(), 1.0 }
};

static Color _ext_named_color(const String &p_name, bool &r_found) {
	String name = p_name.to_lower().trim_prefix("paint_color_");
	for (const ExtColorPreset &p : ext_color_presets) {
		if (name == p.name) {
			r_found = true;
			return p.color;
		}
	}
	r_found = false;
	return Color();
}

static const ExtMaterialPreset *_ext_material_preset(const String &p_name) {
	String name = p_name.to_lower().trim_prefix("apply_material_");
	for (const ExtMaterialPreset &p : ext_material_presets) {
		if (name == p.name) {
			return &p;
		}
	}
	return nullptr;
}

static void _ext_collect_geometries(Node *p_node, Vector<GeometryInstance3D *> &r_out) {
	if (!p_node) {
		return;
	}
	GeometryInstance3D *gi = Object::cast_to<GeometryInstance3D>(p_node);
	if (gi) {
		r_out.push_back(gi);
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		_ext_collect_geometries(p_node->get_child(i), r_out);
	}
}

static Variant _ext_assign_material_to_paths(const Array &p_paths, const Ref<Material> &p_mat, const String &p_action) {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return mcp_tool_ret_error("EditorInterface tidak tersedia.");
	}
	Vector<GeometryInstance3D *> geoms;
	Array missing;
	for (int i = 0; i < p_paths.size(); i++) {
		Node *n = _ext_resolve_node(p_paths[i]);
		if (!n) {
			missing.append(p_paths[i]);
			continue;
		}
		Vector<GeometryInstance3D *> found;
		_ext_collect_geometries(n, found);
		for (GeometryInstance3D *g : found) {
			bool exists = false;
			for (GeometryInstance3D *e : geoms) {
				if (e == g) {
					exists = true;
					break;
				}
			}
			if (!exists) {
				geoms.push_back(g);
			}
		}
	}
	if (geoms.is_empty()) {
		return mcp_tool_ret_error(vformat("Tidak ada GeometryInstance3D pada target. Gagal: %s", JSON::stringify(missing)));
	}
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(p_action);
	for (GeometryInstance3D *g : geoms) {
		Ref<Material> old = g->get_material_override();
		ur->add_do_method(g, "set_material_override", p_mat);
		ur->add_undo_method(g, "set_material_override", old);
	}
	ur->commit_action();
	Array applied;
	for (GeometryInstance3D *g : geoms) {
		applied.append(_ext_rel_path(g));
	}
	Dictionary out;
	out["count"] = applied.size();
	out["applied"] = applied;
	out["failed"] = missing;
	return mcp_tool_ret_json(out);
}

static Variant _tool_material_set_color(const Dictionary &p_args) {
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		String one = p_args.get("path", String());
		if (one.is_empty()) {
			return mcp_tool_ret_error("Argumen 'path' atau 'paths' wajib diisi.");
		}
		paths.append(one);
	}
	Variant color_value;
	if (p_args.has("preset")) {
		bool found = false;
		Color c = _ext_named_color(p_args["preset"], found);
		if (!found) {
			return mcp_tool_ret_error(vformat("Preset warna tidak dikenal: %s", p_args["preset"]));
		}
		color_value = c;
	} else if (p_args.has("color")) {
		color_value = p_args["color"];
	} else if (p_args.has("hex")) {
		color_value = p_args["hex"];
	} else {
		return mcp_tool_ret_error("Isi 'preset', 'color', atau 'hex'.");
	}
	Color c = _ext_color(color_value);
	Ref<StandardMaterial3D> mat;
	mat.instantiate();
	mat->set_albedo(c);
	if (c.a < 0.999f) {
		mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	}
	return _ext_assign_material_to_paths(paths, mat, "MCP: mengubah warna material");
}

static Variant _tool_material_apply_preset(const Dictionary &p_args) {
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		String one = p_args.get("path", String());
		if (one.is_empty()) {
			return mcp_tool_ret_error("Argumen 'path' atau 'paths' wajib diisi.");
		}
		paths.append(one);
	}
	String preset_name = p_args.get("preset", p_args.get("material", String()));
	const ExtMaterialPreset *preset = _ext_material_preset(preset_name);
	if (!preset) {
		return mcp_tool_ret_error(vformat("Preset material tidak dikenal: %s", preset_name));
	}
	Ref<StandardMaterial3D> mat;
	mat.instantiate();
	mat->set_albedo(preset->albedo);
	mat->set_metallic(preset->metallic);
	mat->set_roughness(preset->roughness);
	if (preset->emission) {
		mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
		mat->set_emission(preset->emission_color);
		mat->set_emission_energy_multiplier(2.0f);
	}
	if (preset->alpha < 0.999f) {
		Color c = preset->albedo;
		c.a = preset->alpha;
		mat->set_albedo(c);
		mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	}
	if (p_args.has("properties")) {
		Dictionary props = p_args["properties"];
		if (props.has("metallic")) {
			mat->set_metallic(props["metallic"]);
		}
		if (props.has("roughness")) {
			mat->set_roughness(props["roughness"]);
		}
		if (props.has("color")) {
			mat->set_albedo(_ext_color(props["color"], preset->albedo));
		}
	}
	return _ext_assign_material_to_paths(paths, mat, vformat("MCP: material %s", String(preset->name)));
}

static Variant _tool_material_set_properties(const Dictionary &p_args) {
	Array paths = p_args.get("paths", Array());
	if (paths.is_empty()) {
		String one = p_args.get("path", String());
		if (one.is_empty()) {
			return mcp_tool_ret_error("Argumen 'path' atau 'paths' wajib diisi.");
		}
		paths.append(one);
	}
	Dictionary props = p_args.get("properties", Dictionary());
	if (props.is_empty()) {
		return mcp_tool_ret_error("Argumen 'properties' wajib diisi.");
	}
	Ref<StandardMaterial3D> mat;
	mat.instantiate();
	if (props.has("color") || props.has("albedo")) {
		mat->set_albedo(_ext_color(props.has("color") ? props["color"] : props["albedo"]));
	}
	if (props.has("metallic")) {
		mat->set_metallic(props["metallic"]);
	}
	if (props.has("roughness")) {
		mat->set_roughness(props["roughness"]);
	}
	if (props.has("emission")) {
		mat->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
		mat->set_emission(_ext_color(props["emission"], Color(1, 1, 1)));
	}
	if (props.has("emission_energy")) {
		mat->set_emission_energy_multiplier(props["emission_energy"]);
	}
	if (props.has("alpha") || props.has("transparency")) {
		float alpha = props.has("alpha") ? (float)props["alpha"] : (float)props["transparency"];
		Color c = props.has("color") ? _ext_color(props["color"]) : Color(0.8, 0.8, 0.8);
		c.a = CLAMP(alpha, 0.0f, 1.0f);
		mat->set_albedo(c);
		mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	}
	if (props.has("uv1_scale")) {
		Vector3 s = _ext_vec3(props["uv1_scale"], Vector3(1, 1, 1));
		mat->set_uv1_scale(s);
	}
	if (props.has("unshaded") && (bool)props["unshaded"]) {
		mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	}
	if (props.has("double_sided") && (bool)props["double_sided"]) {
		mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
	}
	return _ext_assign_material_to_paths(paths, mat, "MCP: mengubah properti material");
}


struct ExtLightPreset {
	const char *name;
	Color sky_top;
	Color sky_horizon;
	Color ground;
	Color ambient;
	Color sun_color;
	float sun_energy;
	Vector3 sun_rotation;
	bool glow;
	bool fog;
	Color fog_color;
	float fog_density;
};

static const ExtLightPreset ext_light_presets[] = {
	{ "day", Color(0.24, 0.52, 0.92), Color(0.72, 0.86, 1.0), Color(0.35, 0.38, 0.42), Color(0.55, 0.62, 0.72), Color(1.0, 0.96, 0.88), 1.1, Vector3(-50, -35, 0), false, false, Color(), 0.0 },
	{ "night", Color(0.01, 0.02, 0.09), Color(0.04, 0.08, 0.18), Color(0.01, 0.01, 0.03), Color(0.08, 0.10, 0.18), Color(0.55, 0.65, 1.0), 0.25, Vector3(-55, 25, 0), true, true, Color(0.04, 0.07, 0.14), 0.01 },
	{ "dawn", Color(0.22, 0.32, 0.62), Color(1.0, 0.62, 0.42), Color(0.30, 0.24, 0.22), Color(0.40, 0.34, 0.36), Color(1.0, 0.68, 0.45), 0.85, Vector3(-18, -80, 0), false, true, Color(0.55, 0.40, 0.35), 0.004 },
	{ "sunset", Color(0.18, 0.12, 0.35), Color(1.0, 0.35, 0.18), Color(0.24, 0.12, 0.10), Color(0.30, 0.20, 0.25), Color(1.0, 0.42, 0.18), 0.9, Vector3(-12, 80, 0), true, true, Color(0.35, 0.18, 0.12), 0.005 },
	{ "cyberpunk", Color(0.10, 0.01, 0.24), Color(0.55, 0.05, 0.55), Color(0.02, 0.02, 0.08), Color(0.18, 0.05, 0.28), Color(0.30, 0.75, 1.0), 0.8, Vector3(-35, 40, 0), true, true, Color(0.15, 0.05, 0.22), 0.008 },
	{ "horror", Color(0.04, 0.01, 0.01), Color(0.16, 0.03, 0.02), Color(0.02, 0.01, 0.01), Color(0.08, 0.02, 0.02), Color(0.70, 0.18, 0.12), 0.35, Vector3(-60, -120, 0), true, true, Color(0.12, 0.03, 0.02), 0.025 },
	{ "studio", Color(0.45, 0.47, 0.52), Color(0.62, 0.64, 0.68), Color(0.22, 0.22, 0.24), Color(0.55, 0.55, 0.58), Color(1.0, 0.98, 0.94), 1.35, Vector3(-45, -30, 0), false, false, Color(), 0.0 },
	{ "overcast", Color(0.48, 0.50, 0.54), Color(0.62, 0.64, 0.67), Color(0.30, 0.30, 0.31), Color(0.48, 0.50, 0.54), Color(0.80, 0.82, 0.86), 0.55, Vector3(-65, -20, 0), false, true, Color(0.42, 0.44, 0.47), 0.004 }
};

static WorldEnvironment *_ext_find_world_env(Node *p_root) {
	return Object::cast_to<WorldEnvironment>(_ext_find_class(p_root, "WorldEnvironment"));
}

static DirectionalLight3D *_ext_find_sun(Node *p_root) {
	Node *n = _ext_find_class(p_root, "DirectionalLight3D");
	return Object::cast_to<DirectionalLight3D>(n);
}

static WorldEnvironment *_ext_ensure_world_env(Node *p_root, String &r_err) {
	WorldEnvironment *we = _ext_find_world_env(p_root);
	if (we) {
		if (we->get_environment().is_null()) {
			Ref<Environment> env;
			env.instantiate();
			we->set_environment(env);
		}
		return we;
	}
	we = memnew(WorldEnvironment);
	we->set_name(_ext_unique_child_name(p_root, "WorldEnvironment"));
	Ref<Environment> env;
	env.instantiate();
	we->set_environment(env);
	if (!_ext_add_node(p_root, we, p_root, "MCP: membuat WorldEnvironment")) {
		r_err = "Gagal membuat WorldEnvironment.";
		return nullptr;
	}
	return we;
}

static Ref<Sky> _ext_make_sky(const Color &p_top, const Color &p_horizon, const Color &p_ground, float p_energy) {
	Ref<ProceduralSkyMaterial> sky_mat;
	sky_mat.instantiate();
	sky_mat->set_sky_top_color(p_top);
	sky_mat->set_sky_horizon_color(p_horizon);
	sky_mat->set_ground_bottom_color(p_ground);
	sky_mat->set_ground_horizon_color(p_horizon.darkened(0.15f));
	sky_mat->set_energy_multiplier(p_energy);
	Ref<Sky> sky;
	sky.instantiate();
	sky->set_material(sky_mat);
	return sky;
}

static void _ext_apply_env_preset(const Ref<Environment> &p_env, const ExtLightPreset &p_preset) {
	p_env->set_background(Environment::BG_SKY);
	p_env->set_sky(_ext_make_sky(p_preset.sky_top, p_preset.sky_horizon, p_preset.ground, 1.0f));
	p_env->set_ambient_source(Environment::AMBIENT_SOURCE_SKY);
	p_env->set_ambient_light_color(p_preset.ambient);
	p_env->set_ambient_light_energy(String(p_preset.name) == "night" ? 0.25f : 0.7f);
	p_env->set_tonemapper(Environment::TONE_MAPPER_FILMIC);
	p_env->set_tonemap_exposure(1.0f);
	p_env->set_glow_enabled(p_preset.glow);
	if (p_preset.glow) {
		p_env->set_glow_intensity(0.8f);
		p_env->set_glow_strength(1.0f);
	}
	p_env->set_fog_enabled(p_preset.fog);
	if (p_preset.fog) {
		p_env->set_fog_light_color(p_preset.fog_color);
		p_env->set_fog_density(p_preset.fog_density);
	}
}

static Variant _tool_lighting_apply_preset(const Dictionary &p_args) {
	Node *root = _ext_scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String name = String(p_args.get("preset", p_args.get("name", String("day")))).to_lower();
	const ExtLightPreset *preset = nullptr;
	for (const ExtLightPreset &p : ext_light_presets) {
		if (name == p.name) {
			preset = &p;
			break;
		}
	}
	if (!preset) {
		return mcp_tool_ret_error(vformat("Preset lighting tidak dikenal: %s", name));
	}
	String err;
	WorldEnvironment *we = _ext_ensure_world_env(root, err);
	if (!we) {
		return mcp_tool_ret_error(err);
	}
	Ref<Environment> old = we->get_environment();
	Ref<Environment> env;
	env.instantiate();
	_ext_apply_env_preset(env, *preset);
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action(vformat("MCP: lighting %s", preset->name));
	ur->add_do_method(we, "set_environment", env);
	ur->add_undo_method(we, "set_environment", old);
	ur->commit_action();

	DirectionalLight3D *sun = _ext_find_sun(root);
	bool created_sun = false;
	if (!sun) {
		sun = memnew(DirectionalLight3D);
		sun->set_name(_ext_unique_child_name(root, "Sun"));
		sun->set_shadow(true);
		if (!_ext_add_node(root, sun, root, "MCP: membuat Sun")) {
			return mcp_tool_ret_error("Gagal membuat DirectionalLight3D.");
		}
		created_sun = true;
	}
	sun->set_rotation_degrees(preset->sun_rotation);
	sun->set_color(preset->sun_color);
	sun->set_param(Light3D::PARAM_ENERGY, preset->sun_energy);

	Dictionary out;
	out["preset"] = preset->name;
	out["world_environment"] = _ext_rel_path(we);
	out["sun"] = _ext_rel_path(sun);
	out["sun_created"] = created_sun;
	return mcp_tool_ret_json(out);
}

static Variant _tool_lighting_get(const Dictionary &p_args) {
	Node *root = _ext_scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	WorldEnvironment *we = _ext_find_world_env(root);
	Dictionary out;
	out["found"] = we != nullptr;
	if (we) {
		out["path"] = _ext_rel_path(we);
		Ref<Environment> env = we->get_environment();
		if (env.is_valid()) {
			out["background"] = (int)env->get_background();
			out["ambient_light_color"] = env->get_ambient_light_color();
			out["ambient_light_energy"] = env->get_ambient_light_energy();
			out["tonemap_exposure"] = env->get_tonemap_exposure();
			out["glow_enabled"] = env->is_glow_enabled();
			out["fog_enabled"] = env->is_fog_enabled();
			out["fog_density"] = env->get_fog_density();
		}
	}
	DirectionalLight3D *sun = _ext_find_sun(root);
	out["sun_found"] = sun != nullptr;
	if (sun) {
		out["sun_path"] = _ext_rel_path(sun);
		out["sun_color"] = sun->get_color();
		out["sun_energy"] = sun->get_param(Light3D::PARAM_ENERGY);
		out["sun_rotation"] = _ext_array3(sun->get_rotation_degrees());
	}
	return mcp_tool_ret_json(out);
}

static Variant _tool_lighting_set(const Dictionary &p_args) {
	Node *root = _ext_scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String err;
	WorldEnvironment *we = _ext_ensure_world_env(root, err);
	if (!we) {
		return mcp_tool_ret_error(err);
	}
	Ref<Environment> env = we->get_environment();
	if (env.is_null()) {
		env.instantiate();
		we->set_environment(env);
	}
	if (p_args.has("ambient_color")) {
		env->set_ambient_light_color(_ext_color(p_args["ambient_color"], env->get_ambient_light_color()));
	}
	if (p_args.has("ambient_energy")) {
		env->set_ambient_light_energy(p_args["ambient_energy"]);
	}
	if (p_args.has("glow")) {
		env->set_glow_enabled(p_args["glow"]);
	}
	if (p_args.has("fog")) {
		env->set_fog_enabled(p_args["fog"]);
	}
	if (p_args.has("fog_color")) {
		env->set_fog_light_color(_ext_color(p_args["fog_color"], Color(0.5, 0.5, 0.5)));
	}
	if (p_args.has("fog_density")) {
		env->set_fog_density(p_args["fog_density"]);
	}
	if (p_args.has("exposure")) {
		env->set_tonemap_exposure(p_args["exposure"]);
	}
	if (p_args.has("background")) {
		env->set_background((Environment::BGMode)(int)p_args["background"]);
	}
	return _tool_lighting_get(p_args);
}

static Variant _tool_light_create(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String kind = String(p_args.get("kind", p_args.get("type", String("omni")))).to_lower();
	Light3D *light = nullptr;
	if (kind == "directional" || kind == "sun") {
		light = memnew(DirectionalLight3D);
	} else if (kind == "spot") {
		light = memnew(SpotLight3D);
	} else {
		light = memnew(OmniLight3D);
	}
	String name = _ext_unique_child_name(parent, p_args.get("name", String(kind == "spot" ? "SpotLight3D" : (kind == "directional" || kind == "sun" ? "Sun" : "OmniLight3D"))));
	light->set_name(name);
	Node3D *n3 = Object::cast_to<Node3D>(light);
	if (n3) {
		n3->set_position(_ext_vec3(p_args.get("position", Variant()), Vector3(0, 3, 0)));
		n3->set_rotation_degrees(_ext_vec3(p_args.get("rotation", Variant()), Vector3(-45, 0, 0)));
	}
	if (p_args.has("color")) {
		light->set_color(_ext_color(p_args["color"], light->get_color()));
	}
	if (p_args.has("energy")) {
		light->set_param(Light3D::PARAM_ENERGY, p_args["energy"]);
	}
	if (p_args.has("shadow")) {
		light->set_shadow(p_args["shadow"]);
	}
	if (p_args.has("range")) {
		light->set_param(Light3D::PARAM_RANGE, p_args["range"]);
	}
	if (p_args.has("spot_angle") && Object::cast_to<SpotLight3D>(light)) {
		light->set_param(Light3D::PARAM_SPOT_ANGLE, p_args["spot_angle"]);
	}
	if (!_ext_add_node(parent, light, root, vformat("MCP: membuat light %s", name))) {
		return mcp_tool_ret_error("Gagal membuat light.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(light);
	out["name"] = name;
	out["kind"] = kind;
	return mcp_tool_ret_json(out);
}

static Variant _tool_light_set(const Dictionary &p_args) {
	Node *n = _ext_resolve_node(p_args.get("path", String()));
	Light3D *light = Object::cast_to<Light3D>(n);
	if (!light) {
		return mcp_tool_ret_error(vformat("Light3D tidak ditemukan: %s", p_args.get("path", String())));
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: mengubah light");
	if (p_args.has("color")) {
		Color old = light->get_color();
		ur->add_do_method(light, "set_color", _ext_color(p_args["color"], old));
		ur->add_undo_method(light, "set_color", old);
	}
	if (p_args.has("energy")) {
		float old = light->get_param(Light3D::PARAM_ENERGY);
		ur->add_do_method(light, "set_param", Light3D::PARAM_ENERGY, (float)p_args["energy"]);
		ur->add_undo_method(light, "set_param", Light3D::PARAM_ENERGY, old);
	}
	if (p_args.has("shadow")) {
		bool old = light->has_shadow();
		ur->add_do_method(light, "set_shadow", (bool)p_args["shadow"]);
		ur->add_undo_method(light, "set_shadow", old);
	}
	if (p_args.has("range")) {
		float old = light->get_param(Light3D::PARAM_RANGE);
		ur->add_do_method(light, "set_param", Light3D::PARAM_RANGE, (float)p_args["range"]);
		ur->add_undo_method(light, "set_param", Light3D::PARAM_RANGE, old);
	}
	if (p_args.has("spot_angle")) {
		float old = light->get_param(Light3D::PARAM_SPOT_ANGLE);
		ur->add_do_method(light, "set_param", Light3D::PARAM_SPOT_ANGLE, (float)p_args["spot_angle"]);
		ur->add_undo_method(light, "set_param", Light3D::PARAM_SPOT_ANGLE, old);
	}
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Light diperbarui: %s", _ext_rel_path(light)));
}

static Variant _tool_sky_create(const Dictionary &p_args) {
	Node *root = _ext_scene_root();
	if (!root) {
		return mcp_tool_ret_error("Tidak ada scene yang terbuka.");
	}
	String err;
	WorldEnvironment *we = _ext_ensure_world_env(root, err);
	if (!we) {
		return mcp_tool_ret_error(err);
	}
	Color top = _ext_color(p_args.get("top", Variant()), Color(0.24, 0.52, 0.92));
	Color horizon = _ext_color(p_args.get("horizon", p_args.get("from", Variant())), Color(0.72, 0.86, 1.0));
	Color ground = _ext_color(p_args.get("ground", p_args.get("to", Variant())), Color(0.35, 0.38, 0.42));
	Ref<Environment> old = we->get_environment();
	Ref<Environment> env;
	env.instantiate();
	env->set_background(Environment::BG_SKY);
	env->set_sky(_ext_make_sky(top, horizon, ground, (float)p_args.get("energy", 1.0)));
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: membuat sky");
	ur->add_do_method(we, "set_environment", env);
	ur->add_undo_method(we, "set_environment", old);
	ur->commit_action();
	Dictionary out;
	out["world_environment"] = _ext_rel_path(we);
	out["top"] = top;
	out["horizon"] = horizon;
	out["ground"] = ground;
	return mcp_tool_ret_json(out);
}

// ---------------------------------------------------------------------------
// Camera
// ---------------------------------------------------------------------------

static Camera3D *_ext_editor_camera() {
	Node3DEditor *editor3d = Node3DEditor::get_singleton();
	Node3DEditorViewport *viewport = editor3d ? editor3d->get_editor_viewport(0) : nullptr;
	return viewport ? viewport->get_camera_3d() : nullptr;
}

static Camera3D *_ext_camera_from(const Dictionary &p_args, bool &r_editor) {
	String cam_path = p_args.get("camera", String());
	if (!cam_path.is_empty()) {
		Camera3D *cam = Object::cast_to<Camera3D>(_ext_resolve_node(cam_path));
		r_editor = false;
		return cam;
	}
	String path = p_args.get("path", String());
	Node *n = path.is_empty() ? nullptr : _ext_resolve_node(path);
	Camera3D *cam = Object::cast_to<Camera3D>(n);
	if (cam) {
		r_editor = false;
		return cam;
	}
	r_editor = true;
	return _ext_editor_camera();
}

static bool _ext_collect_aabb(Node *p_node, AABB &r_box) {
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
		AABB child;
		if (_ext_collect_aabb(p_node->get_child(i), child)) {
			r_box = has ? r_box.merge(child) : child;
			has = true;
		}
	}
	return has;
}

static Variant _ext_frame_camera(Camera3D *p_camera, const AABB &p_box, bool p_is_editor, const String &p_preset = String()) {
	if (!p_camera) {
		return mcp_tool_ret_error("Kamera tidak tersedia.");
	}
	Vector3 center = p_box.get_center();
	float radius = MAX(0.5f, p_box.size.length() * 0.5f);
	float fov = MAX(1.0f, p_camera->get_fov());
	float dist = radius / Math::tan(Math::deg_to_rad(fov * 0.5f)) * 1.6f;
	String preset = p_preset.to_lower();
	Vector3 dir = Vector3(0, 0, 1);
	Vector3 up = Vector3(0, 1, 0);
	if (preset == "top") {
		dir = Vector3(0, 1, 0.001);
		up = Vector3(0, 0, -1);
	} else if (preset == "front") {
		dir = Vector3(0, 0, 1);
	} else if (preset == "side") {
		dir = Vector3(1, 0, 0);
	} else if (preset == "isometric" || preset == "iso") {
		dir = Vector3(1, 1, 1).normalized();
	} else if (preset == "back") {
		dir = Vector3(0, 0, -1);
	}
	Vector3 pos = center + dir.normalized() * dist;
	p_camera->set_global_position(pos);
	p_camera->look_at(center, up);
	if (p_is_editor) {
		Node3DEditor *editor3d = Node3DEditor::get_singleton();
		Node3DEditorViewport *viewport = editor3d ? editor3d->get_editor_viewport(0) : nullptr;
		if (viewport) {
			viewport->queue_redraw();
		}
	}
	Dictionary out;
	out["camera"] = p_is_editor ? String("<editor>") : _ext_rel_path(p_camera);
	out["target"] = _ext_array3(center);
	out["distance"] = dist;
	out["position"] = _ext_array3(pos);
	out["preset"] = preset;
	return mcp_tool_ret_json(out);
}

static Variant _tool_camera_look_at(const Dictionary &p_args) {
	bool is_editor = false;
	Camera3D *cam = _ext_camera_from(p_args, is_editor);
	if (!cam) {
		return mcp_tool_ret_error("Kamera tidak tersedia.");
	}
	Vector3 target;
	if (p_args.has("target")) {
		target = _ext_vec3(p_args["target"], Vector3());
	} else if (p_args.has("target_path")) {
		Node3D *n = Object::cast_to<Node3D>(_ext_resolve_node(p_args["target_path"]));
		if (!n) {
			return mcp_tool_ret_error(vformat("Target tidak ditemukan: %s", p_args["target_path"]));
		}
		target = n->get_global_position();
	} else {
		return mcp_tool_ret_error("Isi 'target' atau 'target_path'.");
	}
	if (cam->get_global_position().is_equal_approx(target)) {
		return mcp_tool_ret_error("Posisi kamera sama dengan target.");
	}
	cam->look_at(target, Vector3(0, 1, 0));
	if (is_editor) {
		Node3DEditor *editor3d = Node3DEditor::get_singleton();
		Node3DEditorViewport *viewport = editor3d ? editor3d->get_editor_viewport(0) : nullptr;
		if (viewport) {
			viewport->queue_redraw();
		}
	}
	Dictionary out;
	out["camera"] = is_editor ? String("<editor>") : _ext_rel_path(cam);
	out["target"] = _ext_array3(target);
	return mcp_tool_ret_json(out);
}

static Variant _tool_camera_set_fov(const Dictionary &p_args) {
	bool is_editor = false;
	Camera3D *cam = _ext_camera_from(p_args, is_editor);
	if (!cam) {
		return mcp_tool_ret_error("Kamera tidak tersedia.");
	}
	float fov = (float)p_args.get("fov", cam->get_fov());
	cam->set_fov(CLAMP(fov, 1.0f, 179.0f));
	if (is_editor) {
		Node3DEditor *editor3d = Node3DEditor::get_singleton();
		Node3DEditorViewport *viewport = editor3d ? editor3d->get_editor_viewport(0) : nullptr;
		if (viewport) {
			viewport->queue_redraw();
		}
	}
	Dictionary out;
	out["camera"] = is_editor ? String("<editor>") : _ext_rel_path(cam);
	out["fov"] = cam->get_fov();
	return mcp_tool_ret_json(out);
}

static Variant _tool_camera_frame_node(const Dictionary &p_args) {
	bool is_editor = false;
	Camera3D *cam = _ext_camera_from(p_args, is_editor);
	Node *target = _ext_resolve_node(p_args.get("target_path", p_args.get("path", String())));
	if (!cam || !target) {
		return mcp_tool_ret_error("Kamera atau target tidak ditemukan.");
	}
	AABB box;
	if (!_ext_collect_aabb(target, box)) {
		return mcp_tool_ret_error("Target tidak memiliki VisualInstance3D/AABB.");
	}
	return _ext_frame_camera(cam, box, is_editor, String(p_args.get("preset", String())));
}

static Variant _tool_camera_frame_selection(const Dictionary &p_args) {
	bool is_editor = false;
	Camera3D *cam = _ext_camera_from(p_args, is_editor);
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!cam || !ei || !ei->get_selection()) {
		return mcp_tool_ret_error("Kamera/selection tidak tersedia.");
	}
	TypedArray<Node> selected = ei->get_selection()->get_selected_nodes();
	AABB box;
	bool has = false;
	for (int i = 0; i < selected.size(); i++) {
		AABB b;
		Node *selected_node = Object::cast_to<Node>(selected[i]);
		if (_ext_collect_aabb(selected_node, b)) {
			box = has ? box.merge(b) : b;
			has = true;
		}
	}
	if (!has) {
		return mcp_tool_ret_error("Selection tidak memiliki AABB.");
	}
	return _ext_frame_camera(cam, box, is_editor, String(p_args.get("preset", String())));
}

static Variant _tool_camera_apply_preset(const Dictionary &p_args) {
	bool is_editor = false;
	Camera3D *cam = _ext_camera_from(p_args, is_editor);
	Node *target = _ext_resolve_node(p_args.get("target_path", String()));
	if (!cam) {
		return mcp_tool_ret_error("Kamera tidak tersedia.");
	}
	AABB box;
	if (target) {
		if (!_ext_collect_aabb(target, box)) {
			return mcp_tool_ret_error("Target tidak memiliki AABB.");
		}
	} else {
		box = AABB(Vector3(-1, -1, -1), Vector3(2, 2, 2));
	}
	return _ext_frame_camera(cam, box, is_editor, String(p_args.get("preset", p_args.get("name", String("isometric")))));
}

static Variant _tool_camera_create(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Camera3D")));
	Camera3D *cam = memnew(Camera3D);
	cam->set_name(name);
	cam->set_position(_ext_vec3(p_args.get("position", Variant()), Vector3(0, 2, 5)));
	if (p_args.has("rotation")) {
		cam->set_rotation_degrees(_ext_vec3(p_args["rotation"], Vector3()));
	}
	if (p_args.has("fov")) {
		cam->set_fov(p_args["fov"]);
	}
	if (p_args.has("current")) {
		cam->set_current(p_args["current"]);
	}
	if (p_args.has("target")) {
		cam->look_at(_ext_vec3(p_args["target"], Vector3()), Vector3(0, 1, 0));
	} else if (p_args.has("target_path")) {
		Node3D *target = Object::cast_to<Node3D>(_ext_resolve_node(p_args["target_path"]));
		if (target) {
			cam->look_at(target->get_global_position(), Vector3(0, 1, 0));
		}
	}
	if (!_ext_add_node(parent, cam, root, vformat("MCP: membuat camera %s", name))) {
		return mcp_tool_ret_error("Gagal membuat camera.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(cam);
	out["name"] = name;
	out["fov"] = cam->get_fov();
	return mcp_tool_ret_json(out);
}


// ---------------------------------------------------------------------------
// UI toolkit
// ---------------------------------------------------------------------------

static Control *_ext_ui_target(const Dictionary &p_args, String &r_err) {
	String path = p_args.get("path", p_args.get("target", p_args.get("parent", String())));
	if (path.is_empty()) {
		r_err = "Argumen 'path' atau 'parent' wajib diisi.";
		return nullptr;
	}
	Control *c = Object::cast_to<Control>(_ext_resolve_node(path));
	if (!c) {
		r_err = vformat("Control tidak ditemukan: %s", path);
	}
	return c;
}

static void _ext_ui_apply_anchor(Control *p_control, const String &p_anchor) {
	if (!p_control || p_anchor.is_empty()) {
		return;
	}
	String a = p_anchor.to_lower();
	Control::LayoutPreset preset = Control::PRESET_TOP_LEFT;
	if (a == "full" || a == "full_rect" || a == "fill") {
		preset = Control::PRESET_FULL_RECT;
	} else if (a == "center") {
		preset = Control::PRESET_CENTER;
	} else if (a == "top_right") {
		preset = Control::PRESET_TOP_RIGHT;
	} else if (a == "bottom_left") {
		preset = Control::PRESET_BOTTOM_LEFT;
	} else if (a == "bottom_right") {
		preset = Control::PRESET_BOTTOM_RIGHT;
	} else if (a == "top_wide") {
		preset = Control::PRESET_TOP_WIDE;
	} else if (a == "bottom_wide") {
		preset = Control::PRESET_BOTTOM_WIDE;
	} else if (a == "left_wide") {
		preset = Control::PRESET_LEFT_WIDE;
	} else if (a == "right_wide") {
		preset = Control::PRESET_RIGHT_WIDE;
	} else if (a == "hcenter_wide") {
		preset = Control::PRESET_HCENTER_WIDE;
	} else if (a == "vcenter_wide") {
		preset = Control::PRESET_VCENTER_WIDE;
	}
	p_control->set_anchors_and_offsets_preset(preset);
}

static Control *_ext_ui_make(const Dictionary &p_args, const String &p_class, const String &p_default_name, String &r_err) {
	Node *parent = nullptr;
	String pp = p_args.get("parent", String());
	if (!pp.is_empty()) {
		parent = _ext_resolve_node(pp);
		if (!parent) {
			r_err = vformat("Parent tidak ditemukan: %s", pp);
			return nullptr;
		}
	} else {
		Node *root = _ext_scene_root();
		if (!root) {
			r_err = "Tidak ada scene yang terbuka.";
			return nullptr;
		}
		Node *layer = _ext_find_class(root, "CanvasLayer");
		if (layer) {
			Node *found = _ext_find_class(layer, "Control");
			parent = found ? found : layer;
		} else {
			CanvasLayer *cl = memnew(CanvasLayer);
			cl->set_name(_ext_unique_child_name(root, "UILayer"));
			Control *hud = memnew(Control);
			hud->set_name("HUD");
			hud->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
			cl->add_child(hud);
			if (!_ext_add_node(root, cl, root, "MCP: membuat UI layer")) {
				r_err = "Gagal membuat UI layer.";
				return nullptr;
			}
			_ext_set_owner_recursive(cl, root);
			parent = hud;
		}
	}
	Object *obj = ClassDB::instantiate(p_class);
	Control *c = Object::cast_to<Control>(obj);
	if (!c) {
		if (obj) {
			memdelete(obj);
		}
		r_err = vformat("Class bukan Control: %s", p_class);
		return nullptr;
	}
	String name = p_args.get("name", p_default_name);
	c->set_name(_ext_unique_child_name(parent, name));
	if (p_args.has("text")) {
		c->set("text", p_args["text"]);
	}
	if (p_args.has("position")) {
		c->set_position(_ext_vec2(p_args["position"], Vector2()));
	}
	if (p_args.has("size")) {
		c->set_size(_ext_vec2(p_args["size"], Vector2(100, 40)));
	}
	if (p_args.has("anchor")) {
		_ext_ui_apply_anchor(c, p_args["anchor"]);
	}
	if (p_args.has("visible")) {
		c->set_visible(p_args["visible"]);
	}
	if (p_args.has("properties")) {
		Dictionary props = p_args["properties"];
		Array keys = props.keys();
		for (int i = 0; i < keys.size(); i++) {
			String key = keys[i];
			Variant value = props[keys[i]];
			if (key.contains("color")) {
				value = _ext_color(value);
			}
			c->set(key, value);
		}
	}
	if (!_ext_add_node(parent, c, _ext_scene_root(), vformat("MCP: membuat UI %s", c->get_name()))) {
		r_err = "Gagal menambahkan UI.";
		return nullptr;
	}
	return c;
}

static Dictionary _ext_ui_ok(Control *p_control) {
	Dictionary out;
	out["path"] = _ext_rel_path(p_control);
	out["name"] = String(p_control->get_name());
	out["class"] = p_control->get_class();
	return out;
}

static Variant _tool_ui_create_screen(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("ScreenGui")));
	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_name(name);
	Control *hud = memnew(Control);
	hud->set_name("HUD");
	hud->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	layer->add_child(hud);
	if (!_ext_add_node(parent, layer, root, vformat("MCP: membuat screen %s", name))) {
		return mcp_tool_ret_error("Gagal membuat screen.");
	}
	_ext_set_owner_recursive(layer, root);
	Dictionary out;
	out["screen_path"] = _ext_rel_path(layer);
	out["hud_path"] = _ext_rel_path(hud);
	out["name"] = name;
	return mcp_tool_ret_json(out);
}

static Variant _tool_ui_create_control(const Dictionary &p_args) {
	String err;
	String cls = p_args.get("class", String("Control"));
	Control *c = _ext_ui_make(p_args, cls, cls, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_panel(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "Panel", "Panel", err);
	return c ? mcp_tool_ret_json(_ext_ui_ok(c)) : mcp_tool_ret_error(err);
}

static Variant _tool_ui_label(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "Label", "Label", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Label *l = Object::cast_to<Label>(c);
	if (l) {
		if (p_args.has("text")) {
			l->set_text(p_args["text"]);
		}
		if (p_args.has("autowrap") && (bool)p_args["autowrap"]) {
			l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
		}
		if (p_args.has("font_size")) {
			l->add_theme_font_size_override("font_size", p_args["font_size"]);
		}
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_button(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "Button", "Button", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Button *b = Object::cast_to<Button>(c);
	if (b && p_args.has("text")) {
		b->set_text(p_args["text"]);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_texture_button(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "TextureButton", "TextureButton", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	TextureButton *b = Object::cast_to<TextureButton>(c);
	if (b && p_args.has("texture")) {
		Ref<Texture2D> tex = ResourceLoader::load(p_args["texture"], "Texture2D");
		if (tex.is_valid()) {
			b->set_texture_normal(tex);
		}
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_texture_rect(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "TextureRect", "TextureRect", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	TextureRect *r = Object::cast_to<TextureRect>(c);
	if (r && p_args.has("texture")) {
		Ref<Texture2D> tex = ResourceLoader::load(p_args["texture"], "Texture2D");
		if (tex.is_valid()) {
			r->set_texture(tex);
		}
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_line_edit(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "LineEdit", "LineEdit", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	LineEdit *e = Object::cast_to<LineEdit>(c);
	if (e && p_args.has("text")) {
		e->set_text(p_args["text"]);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_text_edit(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "TextEdit", "TextEdit", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	TextEdit *e = Object::cast_to<TextEdit>(c);
	if (e && p_args.has("text")) {
		e->set_text(p_args["text"]);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_scroll(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "ScrollContainer", "ScrollContainer", err);
	return c ? mcp_tool_ret_json(_ext_ui_ok(c)) : mcp_tool_ret_error(err);
}

static Variant _tool_ui_box(const Dictionary &p_args) {
	String err;
	String orient = String(p_args.get("orientation", String("v"))).to_lower();
	Control *c = _ext_ui_make(p_args, orient == "h" || orient == "horizontal" ? "HBoxContainer" : "VBoxContainer", "BoxContainer", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	BoxContainer *b = Object::cast_to<BoxContainer>(c);
	if (b && p_args.has("separation")) {
		b->add_theme_constant_override("separation", p_args["separation"]);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_grid(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "GridContainer", "GridContainer", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	GridContainer *g = Object::cast_to<GridContainer>(c);
	if (g) {
		g->set_columns(p_args.get("columns", 2));
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_margin(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "MarginContainer", "MarginContainer", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	int margin = p_args.get("margin", 8);
	c->add_theme_constant_override("margin_left", margin);
	c->add_theme_constant_override("margin_top", margin);
	c->add_theme_constant_override("margin_right", margin);
	c->add_theme_constant_override("margin_bottom", margin);
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_aspect(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "AspectRatioContainer", "AspectRatioContainer", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	AspectRatioContainer *a = Object::cast_to<AspectRatioContainer>(c);
	if (a && p_args.has("ratio")) {
		a->set_ratio(p_args["ratio"]);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_dialog(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("Dialog")));
	AcceptDialog *d = memnew(AcceptDialog);
	d->set_name(name);
	if (p_args.has("title")) {
		d->set_title(p_args["title"]);
	}
	if (p_args.has("text")) {
		d->set_text(p_args["text"]);
	}
	if (p_args.has("size")) {
		Vector2 sz = _ext_vec2(p_args["size"], Vector2(400, 240));
		d->set_size(Size2i((int)sz.x, (int)sz.y));
	}
	if (!_ext_add_node(parent, d, root, vformat("MCP: membuat dialog %s", name))) {
		return mcp_tool_ret_error("Gagal membuat dialog.");
	}
	Dictionary out;
	out["path"] = _ext_rel_path(d);
	out["name"] = name;
	out["class"] = d->get_class();
	return mcp_tool_ret_json(out);
}

static Variant _tool_ui_viewport(const Dictionary &p_args) {
	String err;
	Control *container = _ext_ui_make(p_args, "SubViewportContainer", "ViewportFrame", err);
	if (!container) {
		return mcp_tool_ret_error(err);
	}
	SubViewportContainer *svc = Object::cast_to<SubViewportContainer>(container);
	if (svc) {
		svc->set_stretch(true);
	}
	SubViewport *vp = memnew(SubViewport);
	vp->set_name("SubViewport");
	vp->set_size(Size2i(p_args.get("width", 320), p_args.get("height", 180)));
	container->add_child(vp);
	vp->set_owner(_ext_scene_root());
	Dictionary out = _ext_ui_ok(container);
	out["viewport_path"] = _ext_rel_path(vp);
	return mcp_tool_ret_json(out);
}

static Variant _tool_ui_video(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "VideoStreamPlayer", "VideoFrame", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	VideoStreamPlayer *v = Object::cast_to<VideoStreamPlayer>(c);
	if (v && p_args.has("stream")) {
		Ref<VideoStream> stream = ResourceLoader::load(p_args["stream"], "VideoStream");
		if (stream.is_valid()) {
			v->set_stream(stream);
		}
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_canvas_group(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "Control", "CanvasGroup", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	c->set_clip_contents(true);
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_gradient(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "TextureRect", "Gradient", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	TextureRect *r = Object::cast_to<TextureRect>(c);
	Ref<Gradient> gradient;
	gradient.instantiate();
	Color from = _ext_color(p_args.get("from", Variant()), Color(0.1, 0.3, 0.9));
	Color to = _ext_color(p_args.get("to", Variant()), Color(0.9, 0.1, 0.4));
	gradient->set_colors(Vector<Color>{ from, to });
	gradient->set_offsets(Vector<float>{ 0.0f, 1.0f });
	Ref<GradientTexture2D> tex;
	tex.instantiate();
	tex->set_gradient(gradient);
	tex->set_width(p_args.get("width", 256));
	tex->set_height(p_args.get("height", 256));
	if (r) {
		r->set_texture(tex);
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_drag_detector(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "Control", "UIDragDetector", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	c->set_mouse_filter(Control::MOUSE_FILTER_STOP);
	c->set_meta("mcp_drag_detector", true);
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_corner(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Dictionary props = p_args.get("properties", Dictionary());
	int radius = p_args.get("corner_radius", props.get("CornerRadius", props.get("corner_radius", 8)));
	Ref<StyleBoxFlat> sb;
	sb.instantiate();
	sb->set_corner_radius_all(radius);
	sb->set_bg_color(_ext_color(p_args.get("bg_color", props.get("bg_color", Variant())), Color(0.2, 0.2, 0.24, 0.9)));
	String style = p_args.get("style", String("panel"));
	c->add_theme_style_override(style, sb);
	return mcp_tool_ret_text(vformat("Corner radius %d diterapkan ke %s", radius, _ext_rel_path(c)));
}

static Variant _tool_ui_stroke(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Dictionary props = p_args.get("properties", Dictionary());
	Ref<StyleBoxFlat> sb;
	sb.instantiate();
	sb->set_bg_color(Color(0, 0, 0, 0));
	sb->set_border_width_all(p_args.get("border_width", props.get("Thickness", 2)));
	sb->set_border_color(_ext_color(p_args.get("border_color", props.get("Color", Variant())), Color(1, 1, 1)));
	String style = p_args.get("style", String("panel"));
	c->add_theme_style_override(style, sb);
	return mcp_tool_ret_text(vformat("Stroke diterapkan ke %s", _ext_rel_path(c)));
}

static Variant _tool_ui_padding(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	int margin = p_args.get("margin", p_args.get("padding", 8));
	Dictionary props = p_args.get("properties", Dictionary());
	if (props.has("PaddingLeft")) {
		margin = props["PaddingLeft"];
	}
	c->add_theme_constant_override("margin_left", margin);
	c->add_theme_constant_override("margin_top", margin);
	c->add_theme_constant_override("margin_right", margin);
	c->add_theme_constant_override("margin_bottom", margin);
	return mcp_tool_ret_text(vformat("Padding %d diterapkan ke %s", margin, _ext_rel_path(c)));
}

static Variant _tool_ui_size_constraint(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Vector2 min_size = _ext_vec2(p_args.get("min_size", p_args.get("size", Variant())), Vector2(0, 0));
	c->set_custom_minimum_size(min_size);
	return mcp_tool_ret_text(vformat("Ukuran minimum %s diterapkan ke %s", min_size, _ext_rel_path(c)));
}

static Variant _tool_ui_text_size_constraint(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	int size = p_args.get("font_size", 16);
	c->add_theme_font_size_override("font_size", size);
	return mcp_tool_ret_text(vformat("Font size %d diterapkan ke %s", size, _ext_rel_path(c)));
}

static Variant _tool_ui_scale(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Vector2 scale = _ext_vec2(p_args.get("scale", p_args.get("size", Variant())), Vector2(1, 1));
	if (p_args.has("scale_factor")) {
		scale = Vector2(p_args["scale_factor"], p_args["scale_factor"]);
	}
	c->set_scale(scale);
	return mcp_tool_ret_text(vformat("Scale %s diterapkan ke %s", scale, _ext_rel_path(c)));
}

static Variant _tool_ui_flex_item(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	Dictionary props = p_args.get("properties", Dictionary());
	int h = p_args.get("size_flags_horizontal", props.get("GrowHorizontal", 0));
	int v = p_args.get("size_flags_vertical", props.get("GrowVertical", 0));
	if (p_args.has("stretch_ratio") || props.has("StretchRatio")) {
		c->set_stretch_ratio(p_args.get("stretch_ratio", props.get("StretchRatio", 1.0)));
	}
	c->set("size_flags_horizontal", h);
	c->set("size_flags_vertical", v);
	return mcp_tool_ret_text(vformat("Flex diterapkan ke %s", _ext_rel_path(c)));
}

static Variant _tool_ui_page_layout(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_make(p_args, "TabContainer", "PageLayout", err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	TabContainer *tabs = Object::cast_to<TabContainer>(c);
	Array pages = p_args.get("pages", Array());
	if (tabs && !pages.is_empty()) {
		for (int i = 0; i < pages.size(); i++) {
			Control *page = memnew(Control);
			page->set_name(vformat("Page%d", i + 1));
			page->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
			tabs->add_child(page);
			page->set_owner(_ext_scene_root());
			tabs->set_tab_title(i, String(pages[i]));
		}
	}
	return mcp_tool_ret_json(_ext_ui_ok(c));
}

static Variant _tool_ui_set_rect(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	ur->create_action("MCP: mengubah rect UI");
	if (p_args.has("anchor")) {
		_ext_ui_apply_anchor(c, p_args["anchor"]);
	}
	Vector2 old_pos = c->get_position();
	Vector2 old_size = c->get_size();
	if (p_args.has("position")) {
		Vector2 p = _ext_vec2(p_args["position"], old_pos);
		ur->add_do_method(c, "set_position", p);
		ur->add_undo_method(c, "set_position", old_pos);
	}
	if (p_args.has("size")) {
		Vector2 s = _ext_vec2(p_args["size"], old_size);
		ur->add_do_method(c, "set_size", s);
		ur->add_undo_method(c, "set_size", old_size);
	}
	ur->commit_action();
	Dictionary out;
	out["path"] = _ext_rel_path(c);
	out["position"] = _ext_array2(c->get_position());
	out["size"] = _ext_array2(c->get_size());
	return mcp_tool_ret_json(out);
}

static Variant _tool_ui_set_text(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	if (!p_args.has("text")) {
		return mcp_tool_ret_error("Argumen 'text' wajib diisi.");
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	EditorUndoRedoManager *ur = ei->get_editor_undo_redo();
	bool ok = false;
	Variant old = c->get("text", &ok);
	ur->create_action("MCP: mengubah teks UI");
	ur->add_do_method(c, "set", "text", p_args["text"]);
	if (ok) {
		ur->add_undo_method(c, "set", "text", old);
	}
	ur->commit_action();
	return mcp_tool_ret_text(vformat("Teks diperbarui: %s", _ext_rel_path(c)));
}

static Variant _tool_ui_set_texture(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	if (!p_args.has("texture")) {
		return mcp_tool_ret_error("Argumen 'texture' wajib diisi.");
	}
	Ref<Texture2D> tex = ResourceLoader::load(p_args["texture"], "Texture2D");
	if (tex.is_null()) {
		return mcp_tool_ret_error(vformat("Texture tidak dapat dimuat: %s", p_args["texture"]));
	}
	c->set("texture", tex);
	return mcp_tool_ret_text(vformat("Texture diperbarui: %s", _ext_rel_path(c)));
}

static Variant _tool_ui_set_theme(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	String style_name = p_args.get("style", String("panel"));
	Ref<StyleBoxFlat> sb;
	sb.instantiate();
	Dictionary props = p_args.get("properties", Dictionary());
	Color bg = _ext_color(p_args.get("bg_color", props.get("bg_color", Variant())), Color(0, 0, 0, 0));
	if (p_args.has("bg_color") || props.has("bg_color")) {
		sb->set_bg_color(bg);
	}
	if (p_args.has("border_width") || props.has("border_width")) {
		sb->set_border_width_all(p_args.get("border_width", props.get("border_width", 1)));
	}
	if (p_args.has("border_color") || props.has("border_color")) {
		sb->set_border_color(_ext_color(p_args.get("border_color", props.get("border_color", Variant())), Color(1, 1, 1)));
	}
	if (p_args.has("corner_radius") || props.has("corner_radius")) {
		sb->set_corner_radius_all(p_args.get("corner_radius", props.get("corner_radius", 0)));
	}
	c->add_theme_style_override(style_name, sb);
	if (p_args.has("font_size")) {
		c->add_theme_font_size_override("font_size", p_args["font_size"]);
	}
	if (p_args.has("font_color")) {
		c->add_theme_color_override("font_color", _ext_color(p_args["font_color"]));
	}
	return mcp_tool_ret_text(vformat("Theme diterapkan ke %s", _ext_rel_path(c)));
}

static Variant _tool_ui_set_layout(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	if (p_args.has("columns")) {
		c->set("columns", p_args["columns"]);
	}
	if (p_args.has("separation")) {
		c->add_theme_constant_override("separation", p_args["separation"]);
	}
	if (p_args.has("margin")) {
		int m = p_args["margin"];
		c->add_theme_constant_override("margin_left", m);
		c->add_theme_constant_override("margin_top", m);
		c->add_theme_constant_override("margin_right", m);
		c->add_theme_constant_override("margin_bottom", m);
	}
	return mcp_tool_ret_text(vformat("Layout diperbarui: %s", _ext_rel_path(c)));
}

static Variant _tool_ui_set_visible(const Dictionary &p_args) {
	String err;
	Control *c = _ext_ui_target(p_args, err);
	if (!c) {
		return mcp_tool_ret_error(err);
	}
	bool visible = p_args.get("visible", true);
	c->set_visible(visible);
	return mcp_tool_ret_text(vformat("%s: visible=%s", _ext_rel_path(c), visible ? "true" : "false"));
}

static Variant _tool_ui_hud_template(const Dictionary &p_args) {
	String err;
	Node *parent = _ext_parent_from(p_args, err);
	if (!parent) {
		return mcp_tool_ret_error(err);
	}
	Node *root = _ext_scene_root();
	String name = _ext_unique_child_name(parent, p_args.get("name", String("HUD")));
	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_name(name);
	Control *hud = memnew(Control);
	hud->set_name("HUD");
	hud->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	layer->add_child(hud);
	if (!_ext_add_node(parent, layer, root, "MCP: membuat HUD")) {
		return mcp_tool_ret_error("Gagal membuat HUD.");
	}
	_ext_set_owner_recursive(layer, root);
	Panel *bar = memnew(Panel);
	bar->set_name("TopBar");
	bar->set_anchors_and_offsets_preset(Control::PRESET_TOP_WIDE);
	bar->set_custom_minimum_size(Vector2(0, 56));
	hud->add_child(bar);
	bar->set_owner(root);
	Label *title = memnew(Label);
	title->set_name("Title");
	title->set_text(p_args.get("title", String("Godot")));
	title->set_position(Vector2(16, 12));
	title->add_theme_font_size_override("font_size", 22);
	bar->add_child(title);
	title->set_owner(root);
	Button *button = memnew(Button);
	button->set_name("Action");
	button->set_text(p_args.get("button", String("Action")));
	button->set_anchors_and_offsets_preset(Control::PRESET_TOP_RIGHT);
	button->set_position(Vector2(-140, 12));
	button->set_size(Vector2(124, 32));
	bar->add_child(button);
	button->set_owner(root);
	Dictionary out;
	out["screen_path"] = _ext_rel_path(layer);
	out["hud_path"] = _ext_rel_path(hud);
	out["top_bar"] = _ext_rel_path(bar);
	out["title"] = _ext_rel_path(title);
	out["button"] = _ext_rel_path(button);
	return mcp_tool_ret_json(out);
}


// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

static void _ext_reg(McpServer *p_server, const String &p_name, const String &p_desc, const Dictionary &p_schema, Variant (*p_handler)(const Dictionary &)) {
	p_server->register_tool(p_name, p_desc, p_schema, p_handler);
}

void mcp_register_ext_tools(McpServer *p_server) {
	// Filesystem (no project boundary).
	const Dictionary fs_read_schema = _ext_schema_any(Vector<String>{ "path", "start", "offset", "length", "binary", "json" });
	const Dictionary fs_write_schema = _ext_schema(Vector<String>{ "path" }, Vector<String>{ "content", "base64", "append", "create_dirs" });
	const Dictionary fs_list_schema = _ext_schema_any(Vector<String>{ "path", "pattern", "recursive", "include_hidden", "max_depth", "max_entries" });
	_ext_reg(p_server, "fs_capabilities", "Cek path project/user, shared storage, dan izin All Files Access. Args: tidak ada.", _ext_schema_any(), _tool_fs_capabilities);
	_ext_reg(p_server, "fs_stat", "Stat file/direktori absolut. Args: path.", _ext_schema(Vector<String>{ "path" }), _tool_fs_stat);
	_ext_reg(p_server, "fs_read", "Baca file absolut (di luar project juga). Args: path, start/offset, length, binary, json.", fs_read_schema, _tool_fs_read);
	_ext_reg(p_server, "fs_write", "Tulis file absolut. Args: path, content, base64, append, create_dirs.", fs_write_schema, _tool_fs_write);
	_ext_reg(p_server, "fs_list", "List direktori absolut. Args: path, pattern, recursive, include_hidden, max_depth, max_entries.", fs_list_schema, _tool_fs_list);
	_ext_reg(p_server, "fs_mkdir", "Buat direktori recursive. Args: path.", _ext_schema(Vector<String>{ "path" }), _tool_fs_mkdir);
	_ext_reg(p_server, "fs_remove", "Hapus file/direktori. Args: path, confirm=true, recursive.", _ext_schema(Vector<String>{ "path" }, Vector<String>{ "confirm", "recursive" }), _tool_fs_remove);
	_ext_reg(p_server, "fs_move", "Move/rename file/direktori. Args: path, dest, create_dirs.", _ext_schema(Vector<String>{ "path", "dest" }, Vector<String>{ "create_dirs" }), _tool_fs_move);
	_ext_reg(p_server, "fs_copy", "Copy file. Args: path, dest, create_dirs.", _ext_schema(Vector<String>{ "path", "dest" }, Vector<String>{ "create_dirs" }), _tool_fs_copy);
	_ext_reg(p_server, "fs_glob", "Glob absolut di luar project. Args: pattern, path, recursive, include_hidden, max_depth, max_entries.", _ext_schema_any(Vector<String>{ "pattern", "path", "recursive", "include_hidden", "max_depth", "max_entries" }), _tool_fs_glob);
	_ext_reg(p_server, "fs_grep", "Grep isi file absolut. Args: pattern, path, recursive, include_hidden, case_sensitive, ext, context, max_entries.", _ext_schema(Vector<String>{ "pattern" }, Vector<String>{ "path", "recursive", "include_hidden", "case_sensitive", "ext", "context", "max_entries", "max_depth" }), _tool_fs_grep);

	// Modeling.
	const Dictionary model_create_schema = _ext_schema_any(Vector<String>{ "parent", "name", "shape", "size", "position", "rotation", "collision", "color", "hex", "mesh", "scale" });
	const Dictionary model_transform_schema = _ext_schema_any(Vector<String>{ "path", "paths", "position", "rotation", "scale" });
	const Dictionary model_path_schema = _ext_schema_any(Vector<String>{ "path", "collision" });
	_ext_reg(p_server, "model_create_part", "Buat part 3D. Args: parent, name, shape (box|sphere|cylinder|capsule|prism), size, position, rotation, collision=true, color.", model_create_schema, _tool_model_create_part);
	_ext_reg(p_server, "model_create_model", "Buat grup model Node3D. Args: parent, name, position, rotation.", model_create_schema, _tool_model_create_model);
	_ext_reg(p_server, "model_create_folder", "Buat folder Node. Args: parent, name.", model_create_schema, _tool_model_create_folder);
	_ext_reg(p_server, "model_create_mesh", "Buat MeshInstance3D dari mesh path atau primitive. Args: parent, name, mesh, shape, size, position, rotation, scale.", model_create_schema, _tool_model_create_mesh);
	_ext_reg(p_server, "model_create_csg_union", "Buat CSGCombiner3D. Args: parent, name, position.", model_create_schema, _tool_model_create_csg_union);
	_ext_reg(p_server, "model_create_marker", "Buat Marker3D. Args: parent, name, position.", model_create_schema, _tool_model_create_marker);
	_ext_reg(p_server, "model_set_transform", "Set transform Node3D. Args: path/paths, position, rotation (derajat), scale.", model_transform_schema, _tool_model_set_transform);
	_ext_reg(p_server, "model_set_size", "Ubah ukuran mesh+collision part. Args: path, size, shape.", model_path_schema, _tool_model_set_size);
	_ext_reg(p_server, "model_set_collision", "Aktif/nonaktifkan collision. Args: path, collision.", model_path_schema, _tool_model_set_collision);
	_ext_reg(p_server, "model_set_primary", "Tandai node primary via metadata. Args: path.", _ext_schema(Vector<String>{ "path" }), _tool_model_set_primary);
	_ext_reg(p_server, "model_group", "Masukkan node ke group Node3D baru. Args: paths, parent, name.", _ext_schema(Vector<String>{ "paths" }, Vector<String>{ "parent", "name" }), _tool_model_group);
	_ext_reg(p_server, "model_ungroup", "Bongkar group dan reparent children. Args: path.", _ext_schema(Vector<String>{ "path" }), _tool_model_ungroup);

	// Material/lighting.
	const Dictionary material_schema = _ext_schema_any(Vector<String>{ "path", "paths", "preset", "material", "color", "albedo", "hex", "properties", "metallic", "roughness", "emission", "emission_energy", "transparency", "alpha" });
	_ext_reg(p_server, "material_set_color", "Set warna Material3D. Args: path/paths, preset (48 warna), color/hex.", material_schema, _tool_material_set_color);
	_ext_reg(p_server, "material_apply_preset", "Terapkan 44 preset material Rustudio. Args: path/paths, preset/material, properties.", material_schema, _tool_material_apply_preset);
	_ext_reg(p_server, "material_set_properties", "Set properti material. Args: path/paths, properties {color, metallic, roughness, emission, alpha, ...}.", material_schema, _tool_material_set_properties);
	_ext_reg(p_server, "lighting_apply_preset", "Terapkan preset lighting. Args: preset (day|night|dawn|sunset|cyberpunk|horror|studio|overcast).", _ext_schema_any(Vector<String>{ "preset", "name" }), _tool_lighting_apply_preset);
	_ext_reg(p_server, "lighting_get", "Baca WorldEnvironment + Sun. Args: tidak ada.", _ext_schema_any(), _tool_lighting_get);
	_ext_reg(p_server, "lighting_set", "Set ambient/glow/fog/exposure. Args: ambient_color, ambient_energy, glow, fog, fog_color, fog_density, exposure, background.", _ext_schema_any(Vector<String>{ "ambient_color", "ambient_energy", "glow", "fog", "fog_color", "fog_density", "exposure", "background" }), _tool_lighting_set);
	_ext_reg(p_server, "light_create", "Buat OmniLight3D/SpotLight3D/DirectionalLight3D. Args: parent, name, kind, position, rotation, color, energy, range, spot_angle, shadow.", _ext_schema_any(Vector<String>{ "parent", "name", "kind", "type", "position", "rotation", "color", "energy", "range", "spot_angle", "shadow" }), _tool_light_create);
	_ext_reg(p_server, "light_set", "Ubah light. Args: path, color, energy, range, spot_angle, shadow.", _ext_schema(Vector<String>{ "path" }, Vector<String>{ "color", "energy", "range", "spot_angle", "shadow" }), _tool_light_set);
	_ext_reg(p_server, "sky_create", "Buat sky prosedural. Args: top, horizon/from, ground/to, energy.", _ext_schema_any(Vector<String>{ "top", "horizon", "from", "ground", "to", "energy" }), _tool_sky_create);

	// Camera.
	const Dictionary camera_schema = _ext_schema_any(Vector<String>{ "camera", "path", "target", "target_path", "preset", "name", "fov", "position", "rotation" });
	_ext_reg(p_server, "camera_look_at", "Arahkan kamera editor/scene ke target. Args: camera, target/target_path.", camera_schema, _tool_camera_look_at);
	_ext_reg(p_server, "camera_set_fov", "Set FOV kamera. Args: camera, fov.", camera_schema, _tool_camera_set_fov);
	_ext_reg(p_server, "camera_frame_node", "Frame node berdasarkan AABB. Args: camera, target_path/path, preset.", camera_schema, _tool_camera_frame_node);
	_ext_reg(p_server, "camera_frame_selection", "Frame selection editor. Args: camera, preset.", camera_schema, _tool_camera_frame_selection);
	_ext_reg(p_server, "camera_apply_preset", "Preset kamera top/front/side/isometric. Args: camera, target_path, preset.", camera_schema, _tool_camera_apply_preset);
	_ext_reg(p_server, "camera_create", "Buat Camera3D di scene. Args: parent, name, position, rotation, fov, current, target/target_path.", camera_schema, _tool_camera_create);

	// UI.
	const Dictionary ui_schema = _ext_schema_any(Vector<String>{ "parent", "path", "target", "name", "class", "text", "texture", "stream", "position", "size", "anchor", "visible", "properties", "orientation", "separation", "columns", "margin", "ratio", "width", "height", "autowrap", "font_size", "pages", "title", "button" });
	const Dictionary ui_style_schema = _ext_schema_any(Vector<String>{ "path", "target", "parent", "style", "corner_radius", "bg_color", "border_color", "border_width", "properties", "font_size", "font_color", "margin", "padding", "min_size", "size", "scale", "scale_factor", "size_flags_horizontal", "size_flags_vertical", "stretch_ratio" });
	_ext_reg(p_server, "ui_create_screen", "Buat CanvasLayer + HUD full rect. Args: parent, name.", ui_schema, _tool_ui_create_screen);
	_ext_reg(p_server, "ui_create_control", "Buat Control class apa pun. Args: class, parent, name, text, position, size, anchor, properties.", ui_schema, _tool_ui_create_control);
	_ext_reg(p_server, "ui_create_panel", "Buat Panel. Args: parent, name, position, size.", ui_schema, _tool_ui_panel);
	_ext_reg(p_server, "ui_create_label", "Buat Label. Args: parent, text, font_size, autowrap.", ui_schema, _tool_ui_label);
	_ext_reg(p_server, "ui_create_button", "Buat Button. Args: parent, text.", ui_schema, _tool_ui_button);
	_ext_reg(p_server, "ui_create_texture_button", "Buat TextureButton. Args: texture.", ui_schema, _tool_ui_texture_button);
	_ext_reg(p_server, "ui_create_texture_rect", "Buat TextureRect. Args: texture.", ui_schema, _tool_ui_texture_rect);
	_ext_reg(p_server, "ui_create_line_edit", "Buat LineEdit. Args: text.", ui_schema, _tool_ui_line_edit);
	_ext_reg(p_server, "ui_create_text_edit", "Buat TextEdit. Args: text.", ui_schema, _tool_ui_text_edit);
	_ext_reg(p_server, "ui_create_scroll", "Buat ScrollContainer.", ui_schema, _tool_ui_scroll);
	_ext_reg(p_server, "ui_create_box", "Buat VBox/HBoxContainer. Args: orientation, separation.", ui_schema, _tool_ui_box);
	_ext_reg(p_server, "ui_create_grid", "Buat GridContainer. Args: columns.", ui_schema, _tool_ui_grid);
	_ext_reg(p_server, "ui_create_margin", "Buat MarginContainer. Args: margin.", ui_schema, _tool_ui_margin);
	_ext_reg(p_server, "ui_create_aspect", "Buat AspectRatioContainer. Args: ratio.", ui_schema, _tool_ui_aspect);
	_ext_reg(p_server, "ui_create_dialog", "Buat AcceptDialog. Args: title, text.", ui_schema, _tool_ui_dialog);
	_ext_reg(p_server, "ui_create_viewport", "Buat SubViewportContainer + SubViewport. Args: width, height.", ui_schema, _tool_ui_viewport);
	_ext_reg(p_server, "ui_create_video", "Buat VideoStreamPlayer. Args: stream.", ui_schema, _tool_ui_video);
	_ext_reg(p_server, "ui_create_canvas_group", "Buat Control canvas group (clip contents).", ui_schema, _tool_ui_canvas_group);
	_ext_reg(p_server, "ui_create_gradient", "Buat TextureRect gradient. Args: from, to, width, height.", ui_schema, _tool_ui_gradient);
	_ext_reg(p_server, "ui_create_drag_detector", "Buat drag area Control. Args: parent, name, position, size.", ui_schema, _tool_ui_drag_detector);
	_ext_reg(p_server, "ui_create_page_layout", "Buat TabContainer pages. Args: pages, parent, name.", ui_schema, _tool_ui_page_layout);
	_ext_reg(p_server, "ui_create_corner", "Terapkan corner radius ke Control. Args: path/parent, corner_radius, bg_color, style.", ui_style_schema, _tool_ui_corner);
	_ext_reg(p_server, "ui_create_stroke", "Terapkan border/stroke ke Control. Args: border_width, border_color, style.", ui_style_schema, _tool_ui_stroke);
	_ext_reg(p_server, "ui_create_padding", "Terapkan padding/margin ke Control. Args: margin/padding.", ui_style_schema, _tool_ui_padding);
	_ext_reg(p_server, "ui_create_size_constraint", "Terapkan ukuran minimum. Args: min_size/size.", ui_style_schema, _tool_ui_size_constraint);
	_ext_reg(p_server, "ui_create_text_size_constraint", "Terapkan font size. Args: font_size.", ui_style_schema, _tool_ui_text_size_constraint);
	_ext_reg(p_server, "ui_create_scale", "Terapkan scale ke Control. Args: scale/scale_factor.", ui_style_schema, _tool_ui_scale);
	_ext_reg(p_server, "ui_create_flex_item", "Terapkan flex/size flags. Args: size_flags_horizontal, size_flags_vertical, stretch_ratio.", ui_style_schema, _tool_ui_flex_item);
	_ext_reg(p_server, "ui_create_hud_template", "Buat HUD lengkap top bar + title + button. Args: title, button.", ui_schema, _tool_ui_hud_template);
	_ext_reg(p_server, "ui_set_rect", "Set anchor/position/size Control. Args: path, anchor, position, size.", ui_style_schema, _tool_ui_set_rect);
	_ext_reg(p_server, "ui_set_text", "Set teks Control. Args: path, text.", ui_style_schema, _tool_ui_set_text);
	_ext_reg(p_server, "ui_set_texture", "Set texture Control. Args: path, texture.", ui_style_schema, _tool_ui_set_texture);
	_ext_reg(p_server, "ui_set_theme", "Set style/font/theme Control. Args: path, bg_color, border_color, border_width, corner_radius, font_size, font_color, style.", ui_style_schema, _tool_ui_set_theme);
	_ext_reg(p_server, "ui_set_layout", "Set columns/separation/margin. Args: path, columns, separation, margin.", ui_style_schema, _tool_ui_set_layout);
	_ext_reg(p_server, "ui_set_visible", "Set visible Control. Args: path, visible.", ui_style_schema, _tool_ui_set_visible);


}

#endif // TOOLS_ENABLED




