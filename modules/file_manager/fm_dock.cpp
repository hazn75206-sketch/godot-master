#ifdef TOOLS_ENABLED

#include "fm_dock.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/resource_importer.h"
#include "core/io/zip_io.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "core/string/ustring.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/settings/editor_settings.h"
#include "editor/gui/editor_toaster.h"
#include "editor/gui/progress_dialog.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/separator.h"
#include "scene/gui/texture_rect.h"
#include "scene/main/window.h"
#include "scene/resources/style_box.h"
#include "scene/resources/style_box_flat.h"
#include "servers/display/display_server.h"

static String fm_clean_path(const String &p_path) {
	if (p_path == "/" || p_path.ends_with("://")) {
		return p_path;
	}
	String path = p_path;
	if (path.length() > 1) {
		path = path.rstrip("/");
	}
	return path;
}

static String fm_join_path(const String &p_dir, const String &p_name) {
	if (p_dir == "/") {
		return "/" + p_name;
	}
	return p_dir.rstrip("/") + "/" + p_name;
}

static String fm_parent_dir(const String &p_path) {
	String dir = fm_clean_path(p_path);
	int slash = dir.rfind("/");
	if (slash <= 0) {
		return "/";
	}
	return dir.left(slash);
}

static bool fm_path_inside_project(const String &p_path) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	if (!ps) {
		return false;
	}
	String proj = fm_clean_path(ps->globalize_path("res://"));
	String path = fm_clean_path(p_path);
	return path == proj || path.begins_with(proj + "/");
}

static bool fm_path_is_self_or_child(const String &p_dir, const String &p_path) {
	String dir = fm_clean_path(p_dir);
	String path = fm_clean_path(p_path);
	return path == dir || path.begins_with(dir + "/");
}

static Error fm_make_dir_recursive(const String &p_path) {
	Ref<DirAccess> dir = DirAccess::create(DirAccess::ACCESS_FILESYSTEM);
	if (dir.is_null()) {
		return ERR_CANT_CREATE;
	}
	return dir->make_dir_recursive(p_path);
}

static String fm_fmt_size(uint64_t p_bytes) {
	const char *u[] = { "B", "KB", "MB", "GB", "TB" };
	double v = (double)p_bytes;
	int i = 0;
	while (v >= 1024.0 && i < 4) {
		v /= 1024.0;
		i++;
	}
	return i == 0 ? vformat("%d %s", (uint64_t)v, u[i]) : vformat("%.1f %s", (double)v, u[i]);
}

static String fm_icon_for(const String &p_name, bool p_dir) {
	if (p_dir) {
		return "Folder";
	}
	String ext = p_name.get_extension().to_lower();
	if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "svg" || ext == "bmp" || ext == "gif" || ext == "tga" || ext == "ico") {
		return "Image";
	}
	if (ext == "mp4" || ext == "mov" || ext == "mkv" || ext == "webm" || ext == "avi") {
		return "VideoStream";
	}
	if (ext == "mp3" || ext == "ogg" || ext == "wav" || ext == "flac" || ext == "m4a") {
		return "AudioStream";
	}
	if (ext == "gd" || ext == "gdscript" || ext == "cs" || ext == "py" || ext == "sh" || ext == "gdshader") {
		return "Script";
	}
	if (ext == "tscn" || ext == "scn" || ext == "escn") {
		return "PackedScene";
	}
	if (ext == "tres" || ext == "res" || ext == "theme") {
		return "File";
	}
	if (ext == "txt" || ext == "md" || ext == "log" || ext == "json" || ext == "xml" || ext == "csv" || ext == "cfg" || ext == "godot" || ext == "import") {
		return "TextFile";
	}
	return "File";
}

static Color fm_theme_accent(Control *p_control) {
	if (p_control && p_control->has_theme_color(SNAME("accent_color"), SNAME("Editor"))) {
		return p_control->get_theme_color(SNAME("accent_color"), SNAME("Editor"));
	}
	return Color(0.36, 0.62, 0.96);
}

static Color fm_theme_text(Control *p_control) {
	if (p_control && p_control->has_theme_color(SNAME("font_color"), SNAME("Label"))) {
		return p_control->get_theme_color(SNAME("font_color"), SNAME("Label"));
	}
	return Color(0.9, 0.9, 0.9);
}

static String fm_ellipsize(const Ref<Font> &p_font, const String &p_text, int p_size, float p_width) {
	if (p_font.is_null() || p_width <= 1.0f) {
		return String();
	}
	if (p_font->get_string_size(p_text, HORIZONTAL_ALIGNMENT_LEFT, -1, p_size).x <= p_width) {
		return p_text;
	}
	String ell = "...";
	int lo = 0;
	int hi = p_text.length();
	while (lo < hi) {
		int mid = (lo + hi + 1) / 2;
		String candidate = p_text.left(mid) + ell;
		if (p_font->get_string_size(candidate, HORIZONTAL_ALIGNMENT_LEFT, -1, p_size).x <= p_width) {
			lo = mid;
		} else {
			hi = mid - 1;
		}
	}
	return p_text.left(lo) + ell;
}

struct FmEntrySort {
	bool operator()(const McpFileEntry &p_a, const McpFileEntry &p_b) const {
		if (p_a.is_dir != p_b.is_dir) {
			return p_a.is_dir;
		}
		return p_a.name.naturalnocasecmp_to(p_b.name) < 0;
	}
};

// ---------------------------------------------------------------- McpFileList

McpFileList::McpFileList() {
	set_focus_mode(Control::FOCUS_ALL);
	// PASS: event tetap sampai ke ScrollContainer induk untuk scroll sentuh.
	set_mouse_filter(Control::MOUSE_FILTER_PASS);
	set_process_internal(false);

	long_press_timer = memnew(Timer);
	long_press_timer->set_one_shot(true);
	long_press_timer->set_wait_time(0.45);
	long_press_timer->connect(SNAME("timeout"), callable_mp(this, &McpFileList::_on_long_press_timeout));
	add_child(long_press_timer);
}

void McpFileList::setup(McpFilePanel *p_panel) {
	panel = p_panel;
	set_h_size_flags(Control::SIZE_EXPAND_FILL);
	update_content_height();
}

float McpFileList::row_height() const {
	int fs = get_theme_font_size(SNAME("font_size"), SNAME("Label"));
	if (fs <= 0) {
		fs = 14;
	}
	int small = MAX(10, fs - 4);
	return MAX(52.0f, float(fs + small + 24));
}

void McpFileList::update_content_height() {
	if (!panel) {
		return;
	}
	float content_h = panel->get_total_rows() * row_height();
	float view_h = panel->get_scroll() ? panel->get_scroll()->get_size().y : 0.0f;
	set_custom_minimum_size(Vector2(0, MAX(content_h, view_h)));
	queue_redraw();
}

void McpFileList::_on_long_press_timeout() {
	if (press_active) {
		long_press_armed = true;
	}
}

void McpFileList::_reset_press() {
	if (long_press_timer) {
		long_press_timer->stop();
	}
	press_active = false;
	long_press_armed = false;
	dragging_started = false;
	press_on_item = false;
	press_on_icon = false;
	press_row = -1;
	press_max_distance = 0.0f;
}

void McpFileList::_clear_press_state() {
	_reset_press();
}

void McpFileList::cancel_drag_state() {
	_reset_press();
	if (panel) {
		panel->set_scroll_locked(false);
	}
}

void McpFileList::clear_screen_preview() {
	_clear_screen_preview();
}

void McpFileList::_begin_screen_preview(const Vector<String> &p_paths) {
	_clear_screen_preview();
	if (!panel || !panel->get_manager()) {
		return;
	}
	EditorInterface *ei = EditorInterface::get_singleton();
	Control *base = ei ? ei->get_base_control() : nullptr;
	if (!base) {
		return;
	}
	Control *overlay = panel->get_manager()->_create_drag_preview(p_paths);
	if (!overlay) {
		return;
	}
	overlay->hide();
	base->add_child(overlay);
	overlay->move_to_front();
	screen_preview_id = overlay->get_instance_id();
	set_process_internal(true);
}

void McpFileList::_update_screen_preview() {
	Control *overlay = ObjectDB::get_instance<Control>(screen_preview_id);
	if (!overlay) {
		screen_preview_id = ObjectID();
		set_process_internal(false);
		return;
	}
	Viewport *vp = get_viewport();
	EditorInterface *ei = EditorInterface::get_singleton();
	Control *base = ei ? ei->get_base_control() : nullptr;
	if (!vp || !base || !base->is_inside_tree()) {
		overlay->hide();
		return;
	}
	Vector2 screen_pos = DisplayServer::get_singleton()->mouse_get_position();
	Vector2 local_mouse = vp->get_screen_transform().affine_inverse().xform(screen_pos);
	bool inside = Rect2(Vector2(), vp->get_visible_rect().size).has_point(local_mouse);
	if (inside) {
		overlay->hide();
		return;
	}
	Vector2 base_pos = base->get_screen_transform().affine_inverse().xform(screen_pos);
	overlay->set_position(base_pos + Vector2(14, 14));
	overlay->show();
}

void McpFileList::_clear_screen_preview() {
	Control *overlay = ObjectDB::get_instance<Control>(screen_preview_id);
	if (overlay) {
		overlay->hide();
		overlay->queue_free();
	}
	screen_preview_id = ObjectID();
	set_process_internal(false);
}

void McpFileList::_notification(int p_what) {
	if (p_what == NOTIFICATION_INTERNAL_PROCESS) {
		if (screen_preview_id.is_null()) {
			set_process_internal(false);
			return;
		}
		Viewport *vp = get_viewport();
		if (!vp || !vp->gui_is_dragging() || !Input::get_singleton()->is_mouse_button_pressed(MouseButton::LEFT)) {
			_clear_screen_preview();
			cancel_drag_state();
			return;
		}
		_update_screen_preview();
	} else if (p_what == NOTIFICATION_DRAW) {
		_draw();
	} else if (p_what == NOTIFICATION_DRAG_END) {
		_clear_screen_preview();
		cancel_drag_state();
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		_clear_screen_preview();
		cancel_drag_state();
	} else if (p_what == NOTIFICATION_THEME_CHANGED) {
		if (panel) {
			update_content_height();
		}
		queue_redraw();
	}
}

void McpFileList::_show_context_at(const Vector2 &p_screen_pos, int p_row) {
	if (panel && panel->get_manager()) {
		panel->get_manager()->_on_context_requested(panel, p_row, p_screen_pos);
	}
}

void McpFileList::_handle_short_tap(int p_row, bool p_on_icon) {
	if (panel && panel->get_manager()) {
		panel->get_manager()->_on_row_activated(panel, p_row, p_on_icon);
	}
}

void McpFileList::_start_drag() {
	if (!panel || !panel->get_manager() || !panel->get_manager()->is_inside_tree()) {
		return;
	}
	const McpFileEntry *entry = panel->get_entry_for_row(press_row);
	if (!entry) {
		_reset_press();
		return;
	}
	if (!panel->is_selected(entry->path)) {
		panel->select_only(entry->path);
	}
	Vector<String> paths = panel->get_selected_paths();
	if (paths.is_empty()) {
		_reset_press();
		return;
	}
	McpFileManager *manager = panel->get_manager();
	Array files;
	for (const String &path : paths) {
		String p = fm_clean_path(path);
		if (DirAccess::exists(p)) {
			p += "/";
		}
		files.append(p);
	}
	Dictionary dd;
	dd["type"] = "files_and_dirs";
	dd["files"] = files;
	dd["fm_copy"] = !manager->is_drag_move_mode();
	dd["fm_internal"] = true;

	Control *preview = manager->_create_drag_preview(paths);
	if (!preview) {
		_reset_press();
		return;
	}
	_reset_press();
	dragging_started = true;
	panel->set_scroll_locked(true);
	_begin_screen_preview(paths);
	force_drag(dd, preview);
}

void McpFileList::gui_input(const Ref<InputEvent> &p_event) {
	if (!panel || !panel->get_manager()) {
		return;
	}
	McpFileManager *manager = panel->get_manager();

	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid()) {
		Vector2 pos = mb->get_position();
		float rh = row_height();
		int row = int(pos.y / rh);
		if (row < 0 || row >= panel->get_total_rows()) {
			row = -1;
		}
		if (mb->get_button_index() == MouseButton::RIGHT && mb->is_pressed()) {
			panel->activate();
			if (row >= 0) {
				const McpFileEntry *entry = panel->get_entry_for_row(row);
				if (entry) {
					if (!panel->is_selected(entry->path)) {
						panel->select_only(entry->path);
					}
				}
			}
			_show_context_at(get_screen_transform().xform(pos), row);
			accept_event();
			return;
		}
		if (mb->get_button_index() == MouseButton::LEFT) {
			if (mb->is_pressed()) {
				_reset_press();
				press_active = true;
				press_pos = pos;
				press_row = row;
				press_on_item = false;
				press_on_icon = false;
				if (row >= 0) {
					const McpFileEntry *entry = panel->get_entry_for_row(row);
					if (entry) {
						press_on_item = true;
						float fs = get_theme_font_size(SNAME("font_size"), SNAME("Label"));
						float icon_size = CLAMP(fs * 1.5f, 22.0f, 30.0f);
						press_on_icon = pos.x <= (8.0f + icon_size + 10.0f);
					}
				}
				grab_focus();
				panel->activate();
				long_press_timer->start();
				// Sengaja tidak accept_event: ScrollContainer tetap dapat memproses scroll sentuh.
			} else {
				if (!press_active) {
					return;
				}
				long_press_timer->stop();
				bool was_armed = long_press_armed;
				bool moved = press_max_distance > 10.0f;
				int row_pressed = press_row;
				bool on_icon = press_on_icon;
				if (dragging_started) {
					return;
				}
				press_active = false;
				long_press_armed = false;
				if (!moved) {
					if (was_armed) {
						_show_context_at(get_screen_transform().xform(pos), row_pressed);
						accept_event();
					} else {
						_handle_short_tap(row_pressed, on_icon);
						accept_event();
					}
				}
				_reset_press();
			}
			return;
		}
		return;
	}

	Ref<InputEventMouseMotion> mm = p_event;
	if (mm.is_valid() && press_active && !dragging_started) {
		Vector2 pos = mm->get_position();
		float dist = pos.distance_to(press_pos);
		if (dist > press_max_distance) {
			press_max_distance = dist;
		}
		if (dist > 10.0f) {
			if (long_press_armed && press_on_item) {
				accept_event();
				_start_drag();
			} else if (!long_press_armed) {
				if (long_press_timer) {
					long_press_timer->stop();
				}
				press_active = false;
			}
		}
		return;
	}

	Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
		if (manager->_on_list_keyboard(this, key)) {
			accept_event();
		}
	}
}

void McpFileList::_draw() {
	if (!panel) {
		return;
	}
	float w = get_size().x;
	if (w <= 1.0f) {
		return;
	}
	float rh = row_height();
	int font_size = get_theme_font_size(SNAME("font_size"), SNAME("Label"));
	if (font_size <= 0) {
		font_size = 14;
	}
	int small_size = MAX(10, font_size - 4);
	Ref<Font> font = get_theme_font(SNAME("font"), SNAME("Label"));
	Ref<Font> small_font = font;
	Color text_color = fm_theme_text(this);
	Color accent = fm_theme_accent(this);
	float icon_size = CLAMP(font_size * 1.5f, 22.0f, 30.0f);
	const float left = 8.0f;
	const float text_x = left + icon_size + 10.0f;
	float avail = MAX(10.0f, w - text_x - 8.0f);
	bool parent = panel->has_parent_row();
	int rows = panel->get_total_rows();
	for (int row = 0; row < rows; row++) {
		float y = row * rh;
		const McpFileEntry *entry = panel->get_entry_for_row(row);
		bool is_parent = parent && row == 0;
		bool selected = entry && panel->is_selected(entry->path);
		bool cut = entry && panel->get_manager() && panel->get_manager()->_is_cut_path(entry->path);
		String name = is_parent ? String("..") : (entry ? entry->name : String());
		String secondary = is_parent ? String("Folder induk") : (entry ? (entry->is_dir ? String("Folder") : fm_fmt_size(entry->size)) : String());
		bool is_dir = is_parent || (entry && entry->is_dir);
		String icon_name = fm_icon_for(name, is_dir);

		if (selected) {
			Color sel = accent;
			sel.a = panel->is_active() ? 0.30f : 0.16f;
			draw_rect(Rect2(0, y, w, rh), sel);
		}
		if (row == panel->get_cursor_row() && has_focus()) {
			Color c = accent;
			c.a = 0.85f;
			draw_rect(Rect2(1.0f, y + 1.0f, w - 2.0f, rh - 2.0f), c, false, 2.0f);
		}

		Color name_col = text_color;
		if (is_parent) {
			name_col.a *= 0.78f;
		}
		Color icon_mod = Color(1, 1, 1, 1);
		if (cut) {
			name_col.a *= 0.42f;
			icon_mod.a = 0.42f;
		}
		if (has_theme_icon(icon_name, "EditorIcons")) {
			Ref<Texture2D> icon = get_theme_icon(icon_name, "EditorIcons");
			draw_texture_rect(icon, Rect2(left, y + (rh - icon_size) * 0.5f, icon_size, icon_size), false, icon_mod);
		}
		float name_h = font->get_height(font_size);
		float small_h = small_font->get_height(small_size);
		float total_h = name_h + small_h + 2.0f;
		float top = y + (rh - total_h) * 0.5f;
		String display_name = fm_ellipsize(font, name, font_size, avail);
		draw_string(font, Vector2(text_x, top + font->get_ascent(font_size)), display_name, HORIZONTAL_ALIGNMENT_LEFT, avail, font_size, name_col);
		Color sub_col = name_col;
		sub_col.a *= 0.62f;
		String display_secondary = fm_ellipsize(small_font, secondary, small_size, avail);
		draw_string(small_font, Vector2(text_x, top + name_h + 2.0f + small_font->get_ascent(small_size)), display_secondary, HORIZONTAL_ALIGNMENT_LEFT, avail, small_size, sub_col);
	}
}

bool McpFileList::can_drop_data(const Point2 &p_point, const Variant &p_data) const {
	if (!panel || !panel->get_manager()) {
		return false;
	}
	float rh = row_height();
	int row = int(p_point.y / rh);
	String target = panel->get_current_dir();
	if (row >= 0 && row < panel->get_total_rows()) {
		const McpFileEntry *entry = panel->get_entry_for_row(row);
		if (entry && entry->is_dir) {
			target = entry->path;
		}
	}
	return panel->get_manager()->_can_drop_to_dir(target, p_data);
}

void McpFileList::drop_data(const Point2 &p_point, const Variant &p_data) {
	if (!panel || !panel->get_manager()) {
		return;
	}
	float rh = row_height();
	int row = int(p_point.y / rh);
	String target = panel->get_current_dir();
	if (row >= 0 && row < panel->get_total_rows()) {
		const McpFileEntry *entry = panel->get_entry_for_row(row);
		if (entry && entry->is_dir) {
			target = entry->path;
		}
	}
	panel->get_manager()->_handle_drop(panel, target, p_data);
}

// -------------------------------------------------------------- McpFilePanel

void McpFilePanel::setup(McpFileManager *p_manager) {
	manager = p_manager;
	set_h_size_flags(Control::SIZE_EXPAND_FILL);
	set_v_size_flags(Control::SIZE_EXPAND_FILL);
	set_mouse_filter(Control::MOUSE_FILTER_STOP);

	VBoxContainer *box = memnew(VBoxContainer);
	box->add_theme_constant_override("separation", 4);
	add_child(box);

	path_label = memnew(Label);
	path_label->set_clip_text(true);
	path_label->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	path_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	path_label->set_custom_minimum_size(Vector2(0, 34));
	path_label->set_mouse_filter(Control::MOUSE_FILTER_PASS);
	box->add_child(path_label);

	scroll = memnew(ScrollContainer);
	scroll->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	scroll->set_mouse_filter(Control::MOUSE_FILTER_PASS);
	box->add_child(scroll);

	list = memnew(McpFileList);
	list->setup(this);
	scroll->add_child(list);
	scroll->connect(SceneStringName(resized), callable_mp(list, &McpFileList::update_content_height));
	path_label->connect(SceneStringName(gui_input), callable_mp(this, &McpFilePanel::_on_header_gui_input));
}

void McpFilePanel::_on_header_gui_input(const Ref<InputEvent> &p_event) {
	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid() && mb->is_pressed() && mb->get_button_index() == MouseButton::LEFT) {
		activate();
	}
}

void McpFilePanel::activate() {
	if (manager) {
		manager->_on_panel_activated(this);
	}
}

void McpFilePanel::set_active(bool p_active) {
	if (active == p_active) {
		return;
	}
	active = p_active;
	_apply_panel_style();
	if (list) {
		list->queue_redraw();
	}
}

void McpFilePanel::_apply_panel_style() {
	Ref<StyleBoxFlat> sb;
	sb.instantiate();
	bool dark = fm_theme_text(this).get_luminance() > 0.5f;
	Color bg = dark ? Color(0.145f, 0.145f, 0.155f, 0.96f) : Color(0.96f, 0.96f, 0.97f, 0.96f);
	Color border = dark ? Color(0.28f, 0.28f, 0.30f, 0.95f) : Color(0.72f, 0.72f, 0.75f, 0.95f);
	Color accent = fm_theme_accent(this);
	sb->set_bg_color(bg);
	sb->set_content_margin_all(8.0f);
	sb->set_corner_radius_all(5);
	sb->set_border_color(active ? accent : border);
	sb->set_border_width_all(active ? 2 : 1);
	add_theme_style_override(SNAME("panel"), sb);
	if (path_label) {
		Color tc = fm_theme_text(this);
		if (active) {
			tc = accent;
		} else {
			tc.a *= 0.82f;
		}
		path_label->add_theme_color_override(SNAME("font_color"), tc);
	}
}

void McpFilePanel::apply_theme() {
	_apply_panel_style();
	if (list) {
		list->update_content_height();
		list->queue_redraw();
	}
}

String McpFilePanel::_parent_dir() const {
	if (current_dir.is_empty() || current_dir == "/") {
		return String();
	}
	return fm_parent_dir(current_dir);
}

void McpFilePanel::initialize_dir(const String &p_dir) {
	String dir = fm_clean_path(p_dir);
	if (dir.is_empty()) {
		dir = "/";
	}
	if (!DirAccess::exists(dir)) {
		dir = fm_clean_path(ProjectSettings::get_singleton()->globalize_path("res://"));
		if (dir.is_empty() || !DirAccess::exists(dir)) {
			dir = "/storage/emulated/0";
		}
	}
	current_dir = dir;
	history.clear();
	history.push_back(dir);
	history_index = 0;
	selection.clear();
	cursor_row = -1;
	refresh();
	if (scroll) {
		scroll->set_v_scroll(0);
	}
}

void McpFilePanel::navigate_to(const String &p_dir, bool p_record_history) {
	String dir = fm_clean_path(p_dir);
	if (dir.is_empty()) {
		dir = "/";
	}
	if (!DirAccess::exists(dir)) {
		if (manager) {
			manager->_set_status("Folder tidak ada atau tidak bisa diakses: " + dir);
		}
		return;
	}
	if (p_record_history) {
		if (history_index >= 0 && history[history_index] == dir) {
			refresh();
			return;
		}
		if (history_index + 1 < history.size()) {
			history.resize(history_index + 1);
		}
		history.push_back(dir);
		history_index = history.size() - 1;
	} else if (history_index < 0) {
		history.push_back(dir);
		history_index = 0;
	}
	current_dir = dir;
	selection.clear();
	cursor_row = -1;
	refresh();
	if (scroll) {
		scroll->set_v_scroll(0);
	}
	if (manager) {
		manager->_update_controls();
	}
}

void McpFilePanel::refresh() {
	entries.clear();
	selection.clear();
	cursor_row = -1;
	Ref<DirAccess> d = DirAccess::open(current_dir);
	if (d.is_valid()) {
		d->list_dir_begin();
		String fn = d->get_next();
		while (!fn.is_empty()) {
			if (fn != "." && fn != "..") {
				McpFileEntry e;
				e.name = fn;
				e.path = fm_join_path(current_dir, fn);
				e.is_dir = d->current_is_dir();
				if (!e.is_dir) {
					Ref<FileAccess> f = FileAccess::open(e.path, FileAccess::READ);
					e.size = f.is_valid() ? f->get_length() : 0;
					e.mtime = FileAccess::get_modified_time(e.path);
				}
				entries.push_back(e);
			}
			fn = d->get_next();
		}
		d->list_dir_end();
		entries.sort_custom<FmEntrySort>();
	} else if (manager) {
		manager->_set_status("Tidak bisa dibuka (izin?): " + current_dir);
	}
	if (path_label) {
		path_label->set_text(current_dir);
		path_label->set_tooltip_text(current_dir);
	}
	notify_entries_changed();
	if (manager) {
		manager->_update_controls();
	}
}

void McpFilePanel::notify_entries_changed() {
	if (list) {
		list->update_content_height();
		list->queue_redraw();
	}
}

float McpFilePanel::get_row_height() const {
	return list ? list->row_height() : 52.0f;
}

bool McpFilePanel::go_back() {
	if (!can_go_back()) {
		return false;
	}
	history_index--;
	current_dir = history[history_index];
	selection.clear();
	cursor_row = -1;
	refresh();
	if (scroll) {
		scroll->set_v_scroll(0);
	}
	if (manager) {
		manager->_update_controls();
	}
	return true;
}

bool McpFilePanel::go_forward() {
	if (!can_go_forward()) {
		return false;
	}
	history_index++;
	current_dir = history[history_index];
	selection.clear();
	cursor_row = -1;
	refresh();
	if (scroll) {
		scroll->set_v_scroll(0);
	}
	if (manager) {
		manager->_update_controls();
	}
	return true;
}

bool McpFilePanel::go_up() {
	String parent = _parent_dir();
	if (parent.is_empty()) {
		return false;
	}
	navigate_to(parent, true);
	return true;
}

void McpFilePanel::sync_to(const String &p_dir) {
	navigate_to(p_dir, true);
}

int McpFilePanel::get_total_rows() const {
	return entries.size() + (has_parent_row() ? 1 : 0);
}

bool McpFilePanel::has_parent_row() const {
	return !current_dir.is_empty() && current_dir != "/";
}

int McpFilePanel::get_entry_row(int p_entry_index) const {
	int offset = has_parent_row() ? 1 : 0;
	int row = p_entry_index + offset;
	if (row < 0 || row >= get_total_rows()) {
		return -1;
	}
	return row;
}

const McpFileEntry *McpFilePanel::get_entry_for_row(int p_row) const {
	int idx = p_row - (has_parent_row() ? 1 : 0);
	if (idx < 0 || idx >= entries.size()) {
		return nullptr;
	}
	return &entries[idx];
}

int McpFilePanel::get_row_for_path(const String &p_path) const {
	for (int i = 0; i < entries.size(); i++) {
		if (entries[i].path == p_path) {
			return get_entry_row(i);
		}
	}
	return -1;
}

Vector<String> McpFilePanel::get_selected_paths() const {
	Vector<String> out;
	for (const McpFileEntry &e : entries) {
		if (selection.has(e.path)) {
			out.push_back(e.path);
		}
	}
	return out;
}

void McpFilePanel::clear_selection() {
	if (selection.is_empty()) {
		return;
	}
	selection.clear();
	if (list) {
		list->queue_redraw();
	}
	if (manager) {
		manager->_update_controls();
	}
}

void McpFilePanel::select_only(const String &p_path) {
	selection.clear();
	selection.insert(p_path);
	if (list) {
		list->queue_redraw();
	}
	if (manager) {
		manager->_update_controls();
	}
}

void McpFilePanel::toggle_selection(const String &p_path) {
	if (selection.has(p_path)) {
		selection.erase(p_path);
	} else {
		selection.insert(p_path);
	}
	if (list) {
		list->queue_redraw();
	}
	if (manager) {
		manager->_update_controls();
	}
}

void McpFilePanel::select_all() {
	for (const McpFileEntry &e : entries) {
		selection.insert(e.path);
	}
	if (list) {
		list->queue_redraw();
	}
	if (manager) {
		manager->_update_controls();
	}
}

const McpFileEntry *McpFilePanel::get_cursor_entry() const {
	return get_entry_for_row(cursor_row);
}

void McpFilePanel::set_cursor_row(int p_row, bool p_scroll) {
	if (p_row < -1 || p_row >= get_total_rows()) {
		return;
	}
	cursor_row = p_row;
	if (p_scroll) {
		ensure_cursor_visible();
	}
	if (list) {
		list->queue_redraw();
	}
}

void McpFilePanel::ensure_cursor_visible() {
	if (!scroll || !list || cursor_row < 0) {
		return;
	}
	float rh = get_row_height();
	float top = cursor_row * rh;
	float bottom = top + rh;
	float sc = scroll->get_v_scroll();
	float vh = scroll->get_size().y;
	if (top < sc) {
		scroll->set_v_scroll(int(top));
	} else if (bottom > sc + vh) {
		scroll->set_v_scroll(int(bottom - vh));
	}
}

void McpFilePanel::set_scroll_locked(bool p_locked) {
	if (!scroll) {
		return;
	}
	if (p_locked) {
		scroll_lock_count++;
		if (scroll_lock_count == 1) {
			scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
		}
	} else {
		if (scroll_lock_count > 0) {
			scroll_lock_count--;
		}
		if (scroll_lock_count == 0) {
			scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
		}
	}
}

bool McpFilePanel::can_drop_data(const Point2 &p_point, const Variant &p_data) const {
	if (!manager) {
		return false;
	}
	return manager->_can_drop_to_dir(current_dir, p_data);
}

void McpFilePanel::drop_data(const Point2 &p_point, const Variant &p_data) {
	if (manager) {
		manager->_handle_drop(this, current_dir, p_data);
	}
}

// ------------------------------------------------------------------ Rest follows.

// -------------------------------------------------------------- McpFileManager

McpFileManager::McpFileManager() {
}

void McpFileManager::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !ui_built) {
		ui_built = true;
		_build_ui();
		_apply_theme_background();
		_apply_button_icons();
		initialize_project_dirs();
	} else if (p_what == NOTIFICATION_THEME_CHANGED && ui_built && !applying_theme_background) {
		_apply_theme_background();
		_apply_button_icons();
		if (left_panel) {
			left_panel->apply_theme();
		}
		if (right_panel) {
			right_panel->apply_theme();
		}
	}
}

Color McpFileManager::_theme_accent_color() const {
	return fm_theme_accent(const_cast<McpFileManager *>(this));
}

Color McpFileManager::_theme_text_color() const {
	return fm_theme_text(const_cast<McpFileManager *>(this));
}

void McpFileManager::_apply_theme_background() {
	Ref<StyleBox> dialog_panel = get_theme_stylebox(SNAME("panel"), SNAME("AcceptDialog"));
	if (dialog_panel.is_null()) {
		return;
	}
	Ref<StyleBox> bg = dialog_panel->duplicate();
	bg->set_content_margin_all(0);
	applying_theme_background = true;
	add_theme_style_override(SNAME("panel"), bg);
	applying_theme_background = false;
}

void McpFileManager::_build_ui() {
	MarginContainer *outer = memnew(MarginContainer);
	outer->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	outer->add_theme_constant_override("margin_left", 6);
	outer->add_theme_constant_override("margin_top", 6);
	outer->add_theme_constant_override("margin_right", 6);
	outer->add_theme_constant_override("margin_bottom", 6);
	add_child(outer);

	VBoxContainer *root = memnew(VBoxContainer);
	root->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	root->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	root->add_theme_constant_override("separation", 6);
	outer->add_child(root);

	panel_row = memnew(HBoxContainer);
	panel_row->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	panel_row->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	panel_row->add_theme_constant_override("separation", 0);
	root->add_child(panel_row);

	left_panel = memnew(McpFilePanel);
	left_panel->setup(this);
	panel_row->add_child(left_panel);

	VSeparator *divider = memnew(VSeparator);
	divider->set_custom_minimum_size(Vector2(1, 0));
	divider->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	panel_row->add_child(divider);

	right_panel = memnew(McpFilePanel);
	right_panel->setup(this);
	panel_row->add_child(right_panel);

	HBoxContainer *footer = memnew(HBoxContainer);
	footer->add_theme_constant_override("separation", 6);
	root->add_child(footer);

	btn_mode_copy = memnew(Button);
	btn_mode_copy->set_text("Salin");
	btn_mode_copy->set_tooltip_text("Mode seret: Salin (tidak menghapus file asli)");
	btn_mode_copy->set_accessibility_name("Mode seret Salin");
	btn_mode_copy->set_toggle_mode(true);
	btn_mode_copy->set_custom_minimum_size(Vector2(0, 34));
	btn_mode_copy->connect(SceneStringName(pressed), callable_mp(this, &McpFileManager::_on_mode_copy_pressed));
	footer->add_child(btn_mode_copy);

	btn_mode_move = memnew(Button);
	btn_mode_move->set_text("Pindah");
	btn_mode_move->set_tooltip_text("Mode seret: Pindah (memindahkan file dari lokasi asal)");
	btn_mode_move->set_accessibility_name("Mode seret Pindah");
	btn_mode_move->set_toggle_mode(true);
	btn_mode_move->set_custom_minimum_size(Vector2(0, 34));
	btn_mode_move->connect(SceneStringName(pressed), callable_mp(this, &McpFileManager::_on_mode_move_pressed));
	footer->add_child(btn_mode_move);

	status_label = memnew(Label);
	status_label->set_clip_text(true);
	status_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	status_label->set_modulate(Color(1, 1, 1, 0.82));
	status_label->set_text("File Manager");
	footer->add_child(status_label);

	HBoxContainer *bottom = memnew(HBoxContainer);
	bottom->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	bottom->add_theme_constant_override("separation", 4);
	root->add_child(bottom);

	auto make_bottom_button = [bottom, this](const char *p_name, const String &p_tooltip, void (McpFileManager::*p_method)()) {
		Button *b = memnew(Button);
		b->set_name(p_name);
		b->set_flat(true);
		b->set_tooltip_text(p_tooltip);
		b->set_accessibility_name(p_tooltip);
		b->set_custom_minimum_size(Vector2(46, 44));
		b->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		b->connect(SceneStringName(pressed), callable_mp(this, p_method));
		bottom->add_child(b);
		return b;
	};
	btn_back = make_bottom_button("NavBack", "Mundur", &McpFileManager::_on_back_pressed);
	btn_forward = make_bottom_button("NavForward", "Maju", &McpFileManager::_on_forward_pressed);
	btn_new = make_bottom_button("NavNew", "Baru (folder baru)", &McpFileManager::_on_new_pressed);
	btn_sync = make_bottom_button("NavSync", "Samakan panel", &McpFileManager::_on_sync_pressed);
	btn_up = make_bottom_button("NavUp", "Naik", &McpFileManager::_on_up_pressed);

	context_menu = memnew(PopupMenu);
	context_menu->connect(SceneStringName(id_pressed), callable_mp(this, &McpFileManager::_on_context_id_pressed));
	add_child(context_menu);

	confirm_dialog = memnew(ConfirmationDialog);
	confirm_dialog->set_cancel_button_text("Batal");
	confirm_dialog->connect(SceneStringName(confirmed), callable_mp(this, &McpFileManager::_on_confirm_pressed));
	confirm_dialog->connect(SNAME("canceled"), callable_mp(this, &McpFileManager::_on_input_canceled));
	add_child(confirm_dialog);

	input_dialog = memnew(AcceptDialog);
	input_dialog->set_ok_button_text("OK");
	input_edit = memnew(LineEdit);
	input_edit->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	input_edit->set_custom_minimum_size(Vector2(240, 36));
	input_dialog->add_child(input_edit);
	input_dialog->register_text_enter(input_edit);
	input_dialog->connect(SceneStringName(confirmed), callable_mp(this, &McpFileManager::_on_input_confirmed));
	input_dialog->connect(SNAME("canceled"), callable_mp(this, &McpFileManager::_on_input_canceled));
	add_child(input_dialog);

	info_dialog = memnew(AcceptDialog);
	info_dialog->set_title("Info");
	info_label = memnew(Label);
	info_label->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	info_label->set_custom_minimum_size(Vector2(300, 160));
	info_dialog->add_child(info_label);
	add_child(info_dialog);
}

void McpFileManager::_apply_button_icons() {
	if (btn_back && has_theme_icon("Back", "EditorIcons")) {
		btn_back->set_button_icon(get_theme_icon("Back", "EditorIcons"));
	}
	if (btn_forward && has_theme_icon("Forward", "EditorIcons")) {
		btn_forward->set_button_icon(get_theme_icon("Forward", "EditorIcons"));
	}
	if (btn_new && has_theme_icon("Add", "EditorIcons")) {
		btn_new->set_button_icon(get_theme_icon("Add", "EditorIcons"));
	}
	if (btn_sync && has_theme_icon("TransitionSync", "EditorIcons")) {
		btn_sync->set_button_icon(get_theme_icon("TransitionSync", "EditorIcons"));
	}
	if (btn_up && has_theme_icon("ArrowUp", "EditorIcons")) {
		btn_up->set_button_icon(get_theme_icon("ArrowUp", "EditorIcons"));
	}
	if (btn_mode_copy && has_theme_icon("ActionCopy", "EditorIcons")) {
		btn_mode_copy->set_button_icon(get_theme_icon("ActionCopy", "EditorIcons"));
	}
	if (btn_mode_move && has_theme_icon("ActionCut", "EditorIcons")) {
		btn_mode_move->set_button_icon(get_theme_icon("ActionCut", "EditorIcons"));
	}
}

void McpFileManager::initialize_project_dirs() {
	String project_dir = fm_clean_path(ProjectSettings::get_singleton()->globalize_path("res://"));
	if (project_dir.is_empty() || !DirAccess::exists(project_dir)) {
		project_dir = "/storage/emulated/0";
	}
	if (!left_panel || !right_panel) {
		return;
	}
	left_panel->initialize_dir(project_dir);
	right_panel->initialize_dir(project_dir);
	active_panel = left_panel;
	left_panel->set_active(true);
	right_panel->set_active(false);
	_update_controls();
	_set_status(vformat("%d item - %s", left_panel->get_entries().size(), left_panel->get_current_dir()));
}

void McpFileManager::open_dir(const String &p_dir) {
	if (active_panel) {
		active_panel->navigate_to(p_dir, true);
	}
}

String McpFileManager::get_current_dir() const {
	return active_panel ? active_panel->get_current_dir() : String();
}

McpFilePanel *McpFileManager::_other_panel(McpFilePanel *p_panel) const {
	if (p_panel == left_panel) {
		return right_panel;
	}
	return left_panel;
}

void McpFileManager::_set_active_panel(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	active_panel = p_panel;
	if (left_panel) {
		left_panel->set_active(left_panel == p_panel);
	}
	if (right_panel) {
		right_panel->set_active(right_panel == p_panel);
	}
	_update_controls();
}

void McpFileManager::_update_controls() {
	if (!active_panel) {
		return;
	}
	McpFilePanel *a = active_panel;
	if (btn_back) {
		btn_back->set_disabled(!a->can_go_back());
	}
	if (btn_forward) {
		btn_forward->set_disabled(!a->can_go_forward());
	}
	if (btn_new) {
		btn_new->set_disabled(a->get_current_dir().is_empty());
	}
	if (btn_sync) {
		btn_sync->set_disabled(!left_panel || !right_panel || a->get_current_dir().is_empty());
	}
	if (btn_up) {
		btn_up->set_disabled(a->get_current_dir() == "/" || a->get_current_dir().is_empty());
	}
	if (btn_mode_copy) {
		btn_mode_copy->set_pressed_no_signal(!drag_move_mode);
	}
	if (btn_mode_move) {
		btn_mode_move->set_pressed_no_signal(drag_move_mode);
	}
}

void McpFileManager::_set_status(const String &p_text) {
	if (status_label) {
		status_label->set_text(p_text);
		status_label->set_tooltip_text(p_text);
	}
}

void McpFileManager::_refresh_panels() {
	if (left_panel) {
		left_panel->refresh();
	}
	if (right_panel) {
		right_panel->refresh();
	}
	_update_controls();
}

void McpFileManager::_on_panel_activated(McpFilePanel *p_panel) {
	_set_active_panel(p_panel);
}

void McpFileManager::_on_row_activated(McpFilePanel *p_panel, int p_row, bool p_on_icon) {
	_set_active_panel(p_panel);
	if (p_row < 0) {
		p_panel->clear_selection();
		_set_status(vformat("%d item - %s", p_panel->get_entries().size(), p_panel->get_current_dir()));
		return;
	}
	if (p_panel->has_parent_row() && p_row == 0) {
		p_panel->clear_selection();
		p_panel->go_up();
		_set_status(vformat("%d item - %s", p_panel->get_entries().size(), p_panel->get_current_dir()));
		return;
	}
	const McpFileEntry *entry = p_panel->get_entry_for_row(p_row);
	if (!entry) {
		return;
	}
	if (p_on_icon || p_panel->has_selection()) {
		p_panel->toggle_selection(entry->path);
		int count = p_panel->get_selected_paths().size();
		if (count > 0) {
			_set_status(vformat("%d item dipilih", count));
		} else {
			_set_status(vformat("%d item - %s", p_panel->get_entries().size(), p_panel->get_current_dir()));
		}
		return;
	}
	_open_path(p_panel, entry->path);
}

void McpFileManager::_on_context_requested(McpFilePanel *p_panel, int p_row, const Vector2 &p_screen_pos) {
	_set_active_panel(p_panel);
	_show_context_menu(p_panel, p_row, p_screen_pos);
}

bool McpFileManager::_on_list_keyboard(McpFileList *p_list, const Ref<InputEventKey> &p_key) {
	if (!p_key.is_valid()) {
		return false;
	}
	McpFilePanel *panel = nullptr;
	if (left_panel && left_panel->get_list() == p_list) {
		panel = left_panel;
	} else if (right_panel && right_panel->get_list() == p_list) {
		panel = right_panel;
	}
	if (!panel) {
		return false;
	}
	_set_active_panel(panel);
	Key code = p_key->get_keycode();
	bool ctrl = p_key->is_command_or_control_pressed();
	bool shift = p_key->is_shift_pressed();
	int rows = panel->get_total_rows();

	if (ctrl && code == Key::A) {
		panel->select_all();
		_set_status(vformat("%d item dipilih", panel->get_selected_paths().size()));
		return true;
	}
	if (ctrl && code == Key::C) {
		_copy_selection_to_clipboard(false);
		return true;
	}
	if (ctrl && code == Key::X) {
		_copy_selection_to_clipboard(true);
		return true;
	}
	if (ctrl && code == Key::V) {
		_paste_into_active();
		return true;
	}
	if (code == Key::F2) {
		_rename_selected(panel);
		return true;
	}
	if (code == Key::KEY_DELETE) {
		_delete_selected(panel);
		return true;
	}
	if (code == Key::ESCAPE) {
		panel->clear_selection();
		_set_status(vformat("%d item - %s", panel->get_entries().size(), panel->get_current_dir()));
		return true;
	}
	if (code == Key::UP || code == Key::DOWN) {
		if (rows <= 0) {
			return true;
		}
		int cur = panel->get_cursor_row();
		if (cur < 0) {
			cur = code == Key::DOWN ? 0 : rows - 1;
		} else {
			cur += code == Key::DOWN ? 1 : -1;
		}
		cur = CLAMP(cur, 0, rows - 1);
		panel->set_cursor_row(cur, true);
		if (shift) {
			const McpFileEntry *entry = panel->get_entry_for_row(cur);
			if (entry) {
				if (!panel->is_selected(entry->path)) {
					panel->toggle_selection(entry->path);
				}
				_set_status(vformat("%d item dipilih", panel->get_selected_paths().size()));
			}
		}
		return true;
	}
	if (code == Key::SPACE) {
		const McpFileEntry *entry = panel->get_cursor_entry();
		if (entry) {
			panel->toggle_selection(entry->path);
			int count = panel->get_selected_paths().size();
			_set_status(count > 0 ? vformat("%d item dipilih", count) : vformat("%d item - %s", panel->get_entries().size(), panel->get_current_dir()));
		}
		return true;
	}
	if (code == Key::ENTER || code == Key::KP_ENTER) {
		int row = panel->get_cursor_row();
		if (row < 0 && rows > 0) {
			row = 0;
			panel->set_cursor_row(0, true);
		}
		if (row >= 0) {
			if (panel->has_parent_row() && row == 0) {
				panel->go_up();
				_set_status(vformat("%d item - %s", panel->get_entries().size(), panel->get_current_dir()));
			} else {
				const McpFileEntry *entry = panel->get_entry_for_row(row);
				if (entry) {
					_open_path(panel, entry->path);
				}
			}
		}
		return true;
	}
	if (code == Key::MENU || (shift && code == Key::F10)) {
		int row = panel->get_cursor_row();
		if (row >= 0 && p_list) {
			float rh = p_list->row_height();
			Vector2 screen = p_list->get_screen_transform().xform(Vector2(8.0f, row * rh + rh * 0.5f));
			_show_context_menu(panel, row, screen);
		} else if (p_list) {
			_show_context_menu(panel, -1, p_list->get_screen_transform().xform(Vector2(8, 8)));
		}
		return true;
	}
	return false;
}

void McpFileManager::_show_context_menu(McpFilePanel *p_panel, int p_row, const Vector2 &p_screen_pos) {
	if (!p_panel || !context_menu) {
		return;
	}
	context_panel = p_panel;
	context_is_item = false;
	context_paths.clear();
	context_menu->clear();

	auto add_item = [this](int p_id, const String &p_label, const char *p_icon) {
		if (p_icon && has_theme_icon(p_icon, "EditorIcons")) {
			context_menu->add_icon_item(get_theme_icon(p_icon, "EditorIcons"), p_label, p_id);
		} else {
			context_menu->add_item(p_label, p_id);
		}
	};

	const McpFileEntry *entry = p_panel->get_entry_for_row(p_row);
	if (entry) {
		if (!p_panel->is_selected(entry->path)) {
			p_panel->select_only(entry->path);
		}
		context_paths = p_panel->get_selected_paths();
		if (context_paths.is_empty()) {
			context_paths.push_back(entry->path);
		}
		context_is_item = true;
		int count = context_paths.size();
		if (count == 1) {
			add_item(CTX_OPEN, "Buka", "FileBrowse");
		}
		add_item(CTX_COPY, "Salin", "ActionCopy");
		add_item(CTX_CUT, "Potong", "ActionCut");
		add_item(CTX_COPY_OTHER, "Salin ke panel lain", "Duplicate");
		add_item(CTX_MOVE_OTHER, "Pindahkan ke panel lain", "Forward");
		if (count == 1) {
			add_item(CTX_RENAME, "Ubah nama", "Rename");
		}
		add_item(CTX_DELETE, "Hapus", "Remove");
		if (count == 1) {
			String ext = context_paths[0].get_extension().to_lower();
			if (ext == "zip" || ext == "tar" || ext == "gz" || ext == "tgz") {
				add_item(CTX_EXTRACT, "Ekstrak", "Load");
			}
		}
		add_item(CTX_INFO, "Info", "Info");
	} else {
		if (!clipboard.is_empty()) {
			add_item(CTX_PASTE, "Tempel", "ActionPaste");
		}
		add_item(CTX_MKDIR, "Folder baru", "FolderCreate");
	}
	context_menu->reset_size();
	context_menu->popup(Rect2i(Vector2i(p_screen_pos), Size2i()));
}

void McpFileManager::_on_context_id_pressed(int p_id) {
	if (!context_panel) {
		return;
	}
	McpFilePanel *panel = context_panel;
	switch (p_id) {
		case CTX_OPEN: {
			if (!context_paths.is_empty()) {
				_open_path(panel, context_paths[0]);
			}
		} break;
		case CTX_COPY:
		case CTX_CUT: {
			Vector<String> paths = context_paths;
			if (paths.is_empty()) {
				break;
			}
			clipboard = paths;
			clipboard_cut = (p_id == CTX_CUT);
			panel->clear_selection();
			_set_status(vformat("%d item %s clipboard", clipboard.size(), clipboard_cut ? "dipotong ke" : "disalin ke"));
			_refresh_panels();
		} break;
		case CTX_COPY_OTHER:
		case CTX_MOVE_OTHER: {
			Vector<String> paths = context_paths;
			McpFilePanel *other = _other_panel(panel);
			if (!paths.is_empty() && other) {
				_request_copy_move(paths, other->get_current_dir(), p_id == CTX_COPY_OTHER, other, false);
			}
		} break;
		case CTX_RENAME: {
			if (context_paths.size() == 1) {
				input_kind = InputKind::RENAME;
				input_source_path = context_paths[0];
				input_target_dir = input_source_path.get_base_dir();
				input_panel = panel;
				input_edit->set_text(input_source_path.get_file());
				input_dialog->set_title("Ubah nama");
				input_dialog->popup_centered(Vector2i(320, 140));
				input_edit->grab_focus();
				input_edit->select_all();
			}
		} break;
		case CTX_DELETE: {
			Vector<String> paths = context_paths;
			if (paths.is_empty()) {
				break;
			}
			pending_op = PendingOp();
			pending_op.kind = PendingKind::DELETE;
			pending_op.sources = paths;
			pending_op.target_panel = panel;
			confirm_dialog->set_title("Hapus");
			confirm_dialog->set_ok_button_text("Hapus");
			confirm_dialog->set_text(vformat("Hapus %d item? Tindakan ini tidak bisa dibatalkan.", paths.size()));
			confirm_dialog->popup_centered(Vector2i(340, 150));
		} break;
		case CTX_EXTRACT: {
			if (context_paths.size() == 1) {
				_extract_path(context_paths[0]);
			}
		} break;
		case CTX_INFO: {
			_show_info(context_paths);
		} break;
		case CTX_PASTE: {
			_set_active_panel(panel);
			_paste_into_active();
		} break;
		case CTX_MKDIR: {
			_set_active_panel(panel);
			_mkdir_in_panel(panel);
		} break;
		default:
			break;
	}
}

void McpFileManager::_on_back_pressed() {
	if (active_panel && active_panel->go_back()) {
		_set_status(vformat("%d item - %s", active_panel->get_entries().size(), active_panel->get_current_dir()));
	}
}

void McpFileManager::_on_forward_pressed() {
	if (active_panel && active_panel->go_forward()) {
		_set_status(vformat("%d item - %s", active_panel->get_entries().size(), active_panel->get_current_dir()));
	}
}

void McpFileManager::_on_up_pressed() {
	if (active_panel && active_panel->go_up()) {
		_set_status(vformat("%d item - %s", active_panel->get_entries().size(), active_panel->get_current_dir()));
	}
}

void McpFileManager::_on_new_pressed() {
	_mkdir_in_panel(active_panel);
}

void McpFileManager::_on_sync_pressed() {
	if (!active_panel) {
		return;
	}
	McpFilePanel *other = _other_panel(active_panel);
	if (other) {
		other->sync_to(active_panel->get_current_dir());
		_set_status("Panel lain disamakan: " + active_panel->get_current_dir());
	}
}

void McpFileManager::_on_mode_copy_pressed() {
	drag_move_mode = false;
	_update_controls();
	_set_status("Mode seret: Salin");
}

void McpFileManager::_on_mode_move_pressed() {
	drag_move_mode = true;
	_update_controls();
	_set_status("Mode seret: Pindah");
}

// ------------------------------------------------------ Clipboard / operations

String McpFileManager::_fmt_size(uint64_t p_bytes) const {
	return fm_fmt_size(p_bytes);
}

String McpFileManager::_icon_for(const String &p_name, bool p_dir) const {
	return fm_icon_for(p_name, p_dir);
}

bool McpFileManager::_is_cut_path(const String &p_path) const {
	return clipboard_cut && clipboard.has(p_path);
}

bool McpFileManager::_path_exists(const String &p_path) const {
	return FileAccess::exists(p_path) || DirAccess::exists(p_path);
}

Vector<String> McpFileManager::_context_selection() const {
	return context_paths;
}

void McpFileManager::_open_path(McpFilePanel *p_panel, const String &p_path) {
	if (!p_panel) {
		return;
	}
	String path = fm_clean_path(p_path);
	if (DirAccess::exists(path)) {
		p_panel->navigate_to(path, true);
		_set_status(vformat("%d item - %s", p_panel->get_entries().size(), p_panel->get_current_dir()));
		return;
	}
	String ext = path.get_extension().to_lower();
	if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "bmp" || ext == "gif") {
		return;
	}
	if (ext == "zip" || ext == "tar" || ext == "gz" || ext == "tgz" || ext == "rar") {
		_extract_path(path);
		return;
	}
	Error err = OS::get_singleton()->shell_open(path);
	if (err != OK) {
		_set_status("Tidak bisa membuka: " + path);
	}
}

void McpFileManager::_open_selected(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	Vector<String> sel = p_panel->get_selected_paths();
	if (!sel.is_empty()) {
		_open_path(p_panel, sel[0]);
	}
}

void McpFileManager::_copy_selection_to_clipboard(bool p_cut) {
	if (!active_panel) {
		return;
	}
	Vector<String> sel = active_panel->get_selected_paths();
	if (sel.is_empty()) {
		_set_status("Tidak ada item yang dipilih.");
		return;
	}
	clipboard = sel;
	clipboard_cut = p_cut;
	active_panel->clear_selection();
	_set_status(vformat("%d item %s clipboard", clipboard.size(), clipboard_cut ? "dipotong ke" : "disalin ke"));
	_refresh_panels();
}

void McpFileManager::_paste_into_active() {
	if (!active_panel || clipboard.is_empty()) {
		return;
	}
	Vector<String> src = clipboard;
	_request_copy_move(src, active_panel->get_current_dir(), !clipboard_cut, active_panel, clipboard_cut);
}

void McpFileManager::_rename_selected(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	Vector<String> sel = p_panel->get_selected_paths();
	if (sel.size() != 1) {
		_set_status("Pilih tepat 1 item untuk diganti nama.");
		return;
	}
	input_kind = InputKind::RENAME;
	input_source_path = sel[0];
	input_target_dir = fm_parent_dir(input_source_path);
	input_panel = p_panel;
	input_edit->set_text(input_source_path.get_file());
	input_dialog->set_title("Ubah nama");
	input_dialog->popup_centered(Vector2i(320, 140));
	input_edit->grab_focus();
	input_edit->select_all();
}

void McpFileManager::_delete_selected(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	Vector<String> sel = p_panel->get_selected_paths();
	if (sel.is_empty()) {
		return;
	}
	pending_op = PendingOp();
	pending_op.kind = PendingKind::DELETE;
	pending_op.sources = sel;
	pending_op.target_panel = p_panel;
	confirm_dialog->set_title("Hapus");
	confirm_dialog->set_ok_button_text("Hapus");
	confirm_dialog->set_text(vformat("Hapus %d item? Tindakan ini tidak bisa dibatalkan.", sel.size()));
	confirm_dialog->popup_centered(Vector2i(340, 150));
}

void McpFileManager::_mkdir_in_panel(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	input_kind = InputKind::MKDIR;
	input_target_dir = p_panel->get_current_dir();
	input_panel = p_panel;
	input_source_path = String();
	input_edit->set_text("Folder baru");
	input_dialog->set_title("Folder baru");
	input_dialog->popup_centered(Vector2i(320, 140));
	input_edit->grab_focus();
	input_edit->select_all();
}

void McpFileManager::_show_info(const Vector<String> &p_paths) {
	if (p_paths.is_empty()) {
		_set_status("Pilih minimal 1 item.");
		return;
	}
	String txt;
	for (const String &raw : p_paths) {
		String s = fm_clean_path(raw);
		if (DirAccess::exists(s)) {
			int sub = 0;
			Ref<DirAccess> d = DirAccess::open(s);
			if (d.is_valid()) {
				d->list_dir_begin();
				String fn = d->get_next();
				while (!fn.is_empty()) {
					if (fn != "." && fn != "..") {
						sub++;
					}
					fn = d->get_next();
				}
				d->list_dir_end();
			}
			txt += vformat("Folder: %s\nItem: %d\n\n", s, sub);
		} else {
			Ref<FileAccess> f = FileAccess::open(s, FileAccess::READ);
			uint64_t sz = f.is_valid() ? f->get_length() : 0;
			String dt = Time::get_singleton()->get_datetime_string_from_unix_time(int64_t(FileAccess::get_modified_time(s)));
			txt += vformat("File: %s\nUkuran: %s\nDiubah: %s\n\n", s, _fmt_size(sz), dt);
		}
	}
	info_label->set_text(txt);
	info_dialog->popup_centered(Vector2i(360, 240));
}

void McpFileManager::_copy_to_other_panel(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	McpFilePanel *other = _other_panel(p_panel);
	Vector<String> sel = p_panel->get_selected_paths();
	if (other && !sel.is_empty()) {
		_request_copy_move(sel, other->get_current_dir(), true, other, false);
	}
}

void McpFileManager::_move_to_other_panel(McpFilePanel *p_panel) {
	if (!p_panel) {
		return;
	}
	McpFilePanel *other = _other_panel(p_panel);
	Vector<String> sel = p_panel->get_selected_paths();
	if (other && !sel.is_empty()) {
		_request_copy_move(sel, other->get_current_dir(), false, other, false);
	}
}

// ------------------------------------------------------- Dialogs and requests

void McpFileManager::_show_conflict_dialog(const PendingOp &p_op) {
	Vector<String> conflicts = _collect_conflicts(p_op.sources, p_op.dest_dir, p_op.kind == PendingKind::COPY);
	String names;
	int shown = 0;
	for (const String &c : conflicts) {
		if (shown > 0) {
			names += "\n";
		}
		if (shown < 8) {
			names += c;
		}
		shown++;
	}
	if (conflicts.size() > 8) {
		names += vformat("\n... dan %d lainnya", conflicts.size() - 8);
	}
	pending_op = p_op;
	confirm_dialog->set_title("Konflik nama");
	confirm_dialog->set_ok_button_text("Ganti");
	confirm_dialog->set_text(vformat("%d item sudah ada di folder tujuan:\n%s\n\nGanti item yang ada?", conflicts.size(), names));
	confirm_dialog->popup_centered(Vector2i(380, 190));
}

void McpFileManager::_on_confirm_pressed() {
	PendingOp op = pending_op;
	pending_op = PendingOp();
	switch (op.kind) {
		case PendingKind::COPY:
		case PendingKind::MOVE: {
			_execute_copy_move(op, true);
		} break;
		case PendingKind::DELETE: {
			_execute_delete(op.sources);
		} break;
		case PendingKind::RENAME: {
			if (!op.sources.is_empty()) {
				_execute_rename(op.sources[0], op.dest_path);
			}
		} break;
		case PendingKind::EXTRACT: {
			if (!op.sources.is_empty()) {
				_do_extract_now(op.sources[0]);
			}
		} break;
		default:
			break;
	}
}

void McpFileManager::_on_input_canceled() {
	pending_op = PendingOp();
	input_kind = InputKind::NONE;
}

void McpFileManager::_on_input_confirmed() {
	if (input_kind == InputKind::NONE) {
		return;
	}
	String value = input_edit->get_text().strip_edges();
	if (value.is_empty() || value.find("/") >= 0 || value.find("\\") >= 0 || value == "." || value == "..") {
		_set_status("Nama tidak valid.");
		return;
	}
	InputKind kind = input_kind;
	input_kind = InputKind::NONE;
	if (kind == InputKind::RENAME) {
		String src = input_source_path;
		String dst = fm_join_path(input_target_dir, value);
		if (dst == src) {
			return;
		}
		if (_path_exists(dst)) {
			_ask_rename_conflict(src, dst, input_panel);
			return;
		}
		_execute_rename(src, dst);
	} else if (kind == InputKind::MKDIR) {
		String dst = fm_join_path(input_target_dir, value);
		if (DirAccess::exists(dst) || FileAccess::exists(dst)) {
			_set_status("Nama sudah dipakai: " + value);
			return;
		}
		_execute_mkdir(input_target_dir, value);
	}
}

void McpFileManager::_ask_rename_conflict(const String &p_src, const String &p_dst, McpFilePanel *p_panel) {
	pending_op = PendingOp();
	pending_op.kind = PendingKind::RENAME;
	pending_op.sources.push_back(p_src);
	pending_op.dest_path = p_dst;
	pending_op.target_panel = p_panel;
	confirm_dialog->set_title("Konflik nama");
	confirm_dialog->set_ok_button_text("Ganti");
	confirm_dialog->set_text(vformat("Nama \"%s\" sudah ada. Ganti item tersebut?", p_dst.get_file()));
	confirm_dialog->popup_centered(Vector2i(360, 170));
}

void McpFileManager::_request_copy_move(const Vector<String> &p_sources, const String &p_dest_dir, bool p_copy, McpFilePanel *p_target, bool p_clear_clipboard) {
	if (!p_target || p_sources.is_empty()) {
		return;
	}
	String dest_dir = fm_clean_path(p_dest_dir);
	if (!DirAccess::exists(dest_dir)) {
		_set_status("Folder tujuan tidak ada: " + dest_dir);
		return;
	}
	Vector<String> sources;
	for (const String &raw : p_sources) {
		String src = fm_clean_path(raw);
		if (src.is_empty() || !_path_exists(src)) {
			continue;
		}
		if (DirAccess::exists(src) && fm_path_is_self_or_child(src, dest_dir)) {
			_set_status("Tidak bisa menyalin folder ke dalam dirinya sendiri.");
			return;
		}
		sources.push_back(src);
	}
	if (sources.is_empty()) {
		return;
	}
	PendingOp op;
	op.kind = p_copy ? PendingKind::COPY : PendingKind::MOVE;
	op.sources = sources;
	op.dest_dir = dest_dir;
	op.target_panel = p_target;
	op.clear_clipboard = p_clear_clipboard;

	Vector<String> conflicts = _collect_conflicts(sources, dest_dir, p_copy);
	if (!conflicts.is_empty()) {
		_show_conflict_dialog(op);
		return;
	}
	_execute_copy_move(op, false);
}

Vector<String> McpFileManager::_collect_conflicts(const Vector<String> &p_sources, const String &p_dst_dir, bool p_copy) const {
	Vector<String> conflicts;
	for (const String &raw : p_sources) {
		String src = fm_clean_path(raw);
		String dst = fm_join_path(p_dst_dir, src.get_file());
		if (p_copy && dst == src) {
			continue;
		}
		if (!p_copy && dst == src) {
			continue;
		}
		if (FileAccess::exists(dst) || DirAccess::exists(dst)) {
			conflicts.push_back(dst.get_file());
		}
	}
	return conflicts;
}

// ------------------------------------------------------------ Low level fs op

String McpFileManager::_join_path(const String &p_dir, const String &p_name) const {
	return fm_join_path(p_dir, p_name);
}

String McpFileManager::_unique_copy_name(const String &p_src, const String &p_dst_dir) const {
	String name = p_src.get_file();
	String base;
	String ext;
	if (FileAccess::exists(p_src)) {
		base = name.get_basename();
		ext = name.get_extension();
	} else {
		base = name;
		ext = String();
	}
	String candidate = fm_join_path(p_dst_dir, base + "_salin" + (ext.is_empty() ? String() : "." + ext));
	int n = 2;
	while (FileAccess::exists(candidate) || DirAccess::exists(candidate)) {
		candidate = fm_join_path(p_dst_dir, base + vformat("_salin%d", n) + (ext.is_empty() ? String() : "." + ext));
		n++;
	}
	return candidate;
}

bool McpFileManager::_copy_recursive(const String &p_from, const String &p_to, int &r_count) {
	return _copy_recursive_impl(p_from, p_to, r_count) == OK;
}

Error McpFileManager::_copy_recursive_impl(const String &p_from, const String &p_to, int &r_count) {
	String from = fm_clean_path(p_from);
	String to = fm_clean_path(p_to);
	if (DirAccess::exists(from)) {
		if (fm_make_dir_recursive(to) != OK) {
			return ERR_CANT_CREATE;
		}
		Ref<DirAccess> d = DirAccess::open(from);
		if (d.is_null()) {
			return ERR_CANT_OPEN;
		}
		d->list_dir_begin();
		String fn = d->get_next();
		while (!fn.is_empty()) {
			if (fn != "." && fn != "..") {
				String ext = fn.get_extension().to_lower();
				if (ext == "import" || ext == "uid") {
					fn = d->get_next();
					continue;
				}
				Error err = _copy_recursive_impl(fm_join_path(from, fn), fm_join_path(to, fn), r_count);
				if (err != OK) {
					d->list_dir_end();
					return err;
				}
			}
			fn = d->get_next();
		}
		d->list_dir_end();
		return OK;
	}
	String ext = from.get_extension().to_lower();
	if (ext == "import" || ext == "uid") {
		return OK;
	}
	if (DirAccess::copy_absolute(from, to) != OK) {
		return ERR_CANT_CREATE;
	}
	r_count++;
	return OK;
}

bool McpFileManager::_copy_entry(const String &p_from, const String &p_to, int &r_count) {
	return _copy_recursive(p_from, p_to, r_count);
}

bool McpFileManager::_move_entry(const String &p_from, const String &p_to) {
	String from = fm_clean_path(p_from);
	String to = fm_clean_path(p_to);
	if (from == to) {
		return true;
	}
	bool source_is_dir = DirAccess::exists(from);
	bool source_in_project = fm_path_inside_project(from);
	bool dest_in_project = fm_path_inside_project(to);
	bool moved = false;
	if (DirAccess::rename_absolute(from, to) == OK) {
		moved = true;
	} else {
		int count = 0;
		if (_copy_recursive(from, to, count) != OK) {
			_remove_recursive(to);
			return false;
		}
		if (_remove_recursive(from) != OK) {
			_set_status("Gagal menghapus sumber setelah memindahkan: " + from);
			return false;
		}
		moved = true;
	}
	if (moved && !source_is_dir) {
		// Pindahkan sidecar Godot agar UID/import tetap menempel pada file.
		const char *sidecars[] = { ".import", ".uid" };
		for (const char *suffix : sidecars) {
			String side_from = from + suffix;
			if (!FileAccess::exists(side_from)) {
				continue;
			}
			String side_to = to + suffix;
			if (source_in_project && dest_in_project) {
				if (_path_exists(side_to)) {
					_remove_recursive(side_to);
				}
				if (DirAccess::rename_absolute(side_from, side_to) != OK) {
					if (DirAccess::copy_absolute(side_from, side_to) == OK) {
						DirAccess::remove_absolute(side_from);
					}
				}
			} else if (source_in_project || dest_in_project) {
				DirAccess::remove_absolute(side_from);
			}
		}
	}
	return moved;
}

Error McpFileManager::_remove_recursive(const String &p_path) {
	String path = fm_clean_path(p_path);
	if (DirAccess::exists(path)) {
		Ref<DirAccess> d = DirAccess::open(path);
		if (d.is_null()) {
			return ERR_CANT_OPEN;
		}
		d->list_dir_begin();
		String fn = d->get_next();
		while (!fn.is_empty()) {
			if (fn != "." && fn != "..") {
				Error err = _remove_recursive(fm_join_path(path, fn));
				if (err != OK) {
					d->list_dir_end();
					return err;
				}
			}
			fn = d->get_next();
		}
		d->list_dir_end();
	}
	if (FileAccess::exists(path) || DirAccess::exists(path)) {
		return DirAccess::remove_absolute(path);
	}
	return OK;
}

void McpFileManager::_execute_copy_move(const PendingOp &p_op, bool p_overwrite) {
	bool is_copy = p_op.kind == PendingKind::COPY;
	Vector<String> affected;
	int copied = 0;
	int moved = 0;
	bool failed = false;
	for (const String &raw : p_op.sources) {
		String src = fm_clean_path(raw);
		if (!_path_exists(src)) {
			continue;
		}
		String dst = fm_join_path(p_op.dest_dir, src.get_file());
		if (is_copy && dst == src) {
			dst = _unique_copy_name(src, p_op.dest_dir);
		}
		if (!is_copy && dst == src) {
			continue;
		}
		if (_path_exists(dst) && p_overwrite) {
			if (_remove_recursive(dst) != OK) {
				failed = true;
				break;
			}
		}
		if (is_copy) {
			int count = 0;
			if (!_copy_entry(src, dst, count)) {
				_remove_recursive(dst);
				failed = true;
				break;
			}
			copied += count;
			affected.push_back(dst);
		} else {
			if (!_move_entry(src, dst)) {
				failed = true;
				break;
			}
			moved++;
			affected.push_back(dst);
			affected.push_back(src);
		}
	}
	if (failed) {
		_set_status(is_copy ? "Gagal menyalin sebagian item." : "Gagal memindahkan sebagian item.");
	} else {
		if (is_copy) {
			_set_status(vformat("Disalin %d item.", copied));
			EditorToaster::get_singleton()->popup_str(vformat("File manager: disalin %d item.", copied));
		} else {
			_set_status(vformat("Dipindahkan %d item.", moved));
			EditorToaster::get_singleton()->popup_str(vformat("File manager: dipindahkan %d item.", moved));
			if (p_op.clear_clipboard) {
				clipboard.clear();
				clipboard_cut = false;
			}
		}
	}
	if (left_panel) {
		left_panel->clear_selection();
	}
	if (right_panel) {
		right_panel->clear_selection();
	}
	_refresh_panels();
	_hot_reload_paths(affected);
}

void McpFileManager::_execute_delete(const Vector<String> &p_sources) {
	Vector<String> affected;
	bool failed = false;
	for (const String &raw : p_sources) {
		String src = fm_clean_path(raw);
		if (!_path_exists(src)) {
			continue;
		}
		affected.push_back(src);
		if (_remove_recursive(src) != OK) {
			failed = true;
		}
	}
	if (failed) {
		_set_status("Gagal menghapus sebagian item.");
	} else {
		_set_status(vformat("Dihapus %d item.", p_sources.size()));
		EditorToaster::get_singleton()->popup_str("File manager: item dihapus.");
	}
	if (!clipboard.is_empty()) {
		for (const String &c : clipboard) {
			for (const String &a : affected) {
				if (fm_path_is_self_or_child(a, c)) {
					clipboard.clear();
					clipboard_cut = false;
					break;
				}
			}
			if (clipboard.is_empty()) {
				break;
			}
		}
	}
	_refresh_panels();
	_hot_reload_paths(affected);
}

void McpFileManager::_execute_rename(const String &p_from, const String &p_to) {
	String src = fm_clean_path(p_from);
	String dst = fm_clean_path(p_to);
	if (src == dst) {
		return;
	}
	if (_path_exists(dst)) {
		if (_remove_recursive(dst) != OK) {
			_set_status("Gagal mengganti nama.");
			return;
		}
	}
	if (!_move_entry(src, dst)) {
		_set_status("Gagal mengganti nama.");
	} else {
		_set_status("Nama diubah: " + dst.get_file());
	}
	Vector<String> affected;
	affected.push_back(src);
	affected.push_back(dst);
	_refresh_panels();
	_hot_reload_paths(affected);
}

void McpFileManager::_execute_mkdir(const String &p_dir, const String &p_name) {
	String path = fm_join_path(p_dir, p_name);
	if (fm_make_dir_recursive(path) != OK) {
		_set_status("Gagal membuat folder.");
		return;
	}
	_set_status("Folder dibuat: " + p_name);
	Vector<String> affected;
	affected.push_back(path);
	_refresh_panels();
	_hot_reload_paths(affected);
}

// --------------------------------------------------------------- Hot reload

bool McpFileManager::_is_project_path(const String &p_path) const {
	return fm_path_inside_project(p_path);
}

void McpFileManager::_collect_path_files(const String &p_path, Vector<String> &r_files) const {
	String path = fm_clean_path(p_path);
	if (FileAccess::exists(path)) {
		String ext = path.get_extension().to_lower();
		if (ext != "import" && ext != "uid") {
			r_files.push_back(path);
		}
		return;
	}
	if (DirAccess::exists(path)) {
		Ref<DirAccess> d = DirAccess::open(path);
		if (d.is_null()) {
			return;
		}
		d->list_dir_begin();
		String fn = d->get_next();
		while (!fn.is_empty()) {
			if (fn != "." && fn != "..") {
				_collect_path_files(fm_join_path(path, fn), r_files);
			}
			fn = d->get_next();
		}
		d->list_dir_end();
	}
}

void McpFileManager::_hot_reload_paths(const Vector<String> &p_paths) {
	bool touches_project = false;
	Vector<String> files;
	for (const String &raw : p_paths) {
		String path = fm_clean_path(raw);
		if (path.is_empty()) {
			continue;
		}
		if (_is_project_path(path)) {
			touches_project = true;
			_collect_path_files(path, files);
		}
	}
	if (!touches_project) {
		return;
	}
	EditorFileSystem *efs = EditorFileSystem::get_singleton();
	if (efs && !files.is_empty()) {
		efs->refresh_paths(files);
	}
	// Rescan for file/folder additions and removals and reload open scenes/settings.
	EditorNode *en = EditorNode::get_singleton();
	if (en) {
		en->refresh_external_changes();
	}
}

// ------------------------------------------------------------------- Extract

static String fm_extract_dest(const String &p_path) {
	String ext = p_path.get_extension().to_lower();
	String base;
	if (ext == "gz" || ext == "tgz") {
		base = p_path.get_file().get_basename().split(".")[0];
	} else {
		base = p_path.get_file().get_basename();
	}
	return fm_join_path(p_path.get_base_dir(), base);
}

void McpFileManager::_extract_path(const String &p_path) {
	String ext = p_path.get_extension().to_lower();
	if (ext == "rar") {
		_set_status("Format .rar tidak didukung. Gunakan tool eksternal.");
		if (EditorToaster::get_singleton()) {
			EditorToaster::get_singleton()->popup_str("Format .rar tidak didukung di Godot.");
		}
		return;
	}
	if (ext != "zip" && ext != "tar" && ext != "gz" && ext != "tgz") {
		_set_status("Bukan file arsip yang didukung: " + ext);
		return;
	}
	String dest = fm_extract_dest(p_path);
	if (DirAccess::exists(dest)) {
		pending_op = PendingOp();
		pending_op.kind = PendingKind::EXTRACT;
		pending_op.sources.push_back(p_path);
		pending_op.dest_path = dest;
		confirm_dialog->set_title("Konflik folder");
		confirm_dialog->set_ok_button_text("Lanjutkan");
		confirm_dialog->set_text(vformat("Folder tujuan sudah ada:\n%s\n\nLanjutkan ekstrak dan timpa file yang sama?", dest));
		confirm_dialog->popup_centered(Vector2i(380, 180));
		return;
	}
	_do_extract_now(p_path);
}

void McpFileManager::_do_extract_now(const String &p_path) {
	String ext = p_path.get_extension().to_lower();
	if (ext == "zip") {
		_do_extract_zip(p_path);
	} else if (ext == "tar") {
		_do_extract_tar(p_path, false);
	} else if (ext == "gz" || ext == "tgz") {
		_do_extract_tar(p_path, true);
	} else if (ext == "rar") {
		_set_status("Format .rar tidak didukung. Gunakan tool eksternal.");
		if (EditorToaster::get_singleton()) {
			EditorToaster::get_singleton()->popup_str("Format .rar tidak didukung di Godot.");
		}
	} else {
		_set_status("Format arsip tidak dikenali: " + ext);
	}
}

// Gunzip streaming ke file temp (hemat RAM untuk arsip besar).
static Error _fm_gunzip_to_temp(const String &p_src, const String &p_tmp) {
	z_stream zs = {};
	if (inflateInit2(&zs, 15 + 32) != Z_OK) {
		return ERR_CANT_OPEN;
	}
	Ref<FileAccess> fin = FileAccess::open(p_src, FileAccess::READ);
	if (fin.is_null()) {
		inflateEnd(&zs);
		return ERR_CANT_OPEN;
	}
	Ref<FileAccess> fout = FileAccess::open(p_tmp, FileAccess::WRITE);
	if (fout.is_null()) {
		inflateEnd(&zs);
		return ERR_CANT_CREATE;
	}
	const int CHUNK = 65536;
	Vector<uint8_t> inb;
	inb.resize(CHUNK);
	Vector<uint8_t> outb;
	outb.resize(CHUNK);
	bool stream_end = false;
	Error err = OK;
	while (!stream_end && fin->get_position() < (uint64_t)fin->get_length()) {
		uint64_t left = fin->get_length() - fin->get_position();
		int want = (int)MIN<uint64_t>(left, CHUNK);
		if (fin->get_buffer(inb.ptrw(), want) != want) {
			err = ERR_FILE_CORRUPT;
			break;
		}
		zs.next_in = (Bytef *)inb.ptr();
		zs.avail_in = want;
		do {
			zs.next_out = (Bytef *)outb.ptr();
			zs.avail_out = CHUNK;
			int ret = inflate(&zs, Z_NO_FLUSH);
			if (ret == Z_STREAM_ERROR || (ret != Z_OK && ret != Z_STREAM_END && ret != Z_BUF_ERROR)) {
				err = ERR_FILE_CORRUPT;
				break;
			}
			int have = CHUNK - zs.avail_out;
			if (have > 0) {
				fout->store_buffer(outb.ptr(), have);
			}
			if (ret == Z_STREAM_END) {
				stream_end = true;
				break;
			}
			if (ret == Z_BUF_ERROR && zs.avail_in == 0) {
				break;
			}
		} while (zs.avail_out == 0);
		if (err != OK) {
			break;
		}
	}
	inflateEnd(&zs);
	return err;
}

// Parse header TAR USTAR: nama + ukuran (oktal). Return false kalau blok akhir.
static bool _fm_tar_header(const uint8_t *p_hdr, String &r_name, uint64_t &r_size) {
	bool empty = true;
	for (int i = 0; i < 512; i++) {
		if (p_hdr[i] != 0) {
			empty = false;
			break;
		}
	}
	if (empty) {
		return false;
	}
	char name_buf[101] = {};
	memcpy(name_buf, p_hdr, 100);
	r_name = String::utf8(name_buf).strip_edges();
	if (p_hdr[257] == 'u' && p_hdr[258] == 's' && p_hdr[259] == 't' && p_hdr[260] == 'a' && p_hdr[261] == 'r') {
		char pre_buf[156] = {};
		memcpy(pre_buf, p_hdr + 345, 155);
		String pre = String::utf8(pre_buf).strip_edges();
		if (!pre.is_empty() && !r_name.is_empty()) {
			r_name = pre + "/" + r_name;
		}
	}
	char size_buf[13] = {};
	memcpy(size_buf, p_hdr + 124, 12);
	r_size = strtoull(size_buf, nullptr, 8);
	return true;
}

void McpFileManager::_do_extract_tar(const String &p_path, bool p_gzipped) {
	String tar_path = p_path;
	String tmp_path;
	if (p_gzipped) {
		tmp_path = p_path.get_base_dir().rstrip("/") + "/.fm_tmp.tar";
		if (_fm_gunzip_to_temp(p_path, tmp_path) != OK) {
			_set_status("Gagal decompress gzip.");
			DirAccess::remove_absolute(tmp_path);
			return;
		}
		tar_path = tmp_path;
	}
	Ref<FileAccess> f = FileAccess::open(tar_path, FileAccess::READ);
	if (f.is_null()) {
		_set_status("Gagal membuka arsip tar.");
		if (!tmp_path.is_empty()) {
			DirAccess::remove_absolute(tmp_path);
		}
		return;
	}
	String dest = fm_extract_dest(p_path) + "/";
	fm_make_dir_recursive(dest);
	// Pass 1: hitung file untuk progress real.
	const int64_t TBLOCK = 512;
	Vector<uint8_t> hdr;
	hdr.resize(TBLOCK);
	int total = 0;
	while (f->get_position() + TBLOCK <= (uint64_t)f->get_length()) {
		if (f->get_buffer(hdr.ptrw(), TBLOCK) != TBLOCK) {
			break;
		}
		String nm;
		uint64_t sz = 0;
		if (!_fm_tar_header(hdr.ptr(), nm, sz)) {
			break;
		}
		if (!nm.ends_with("/") && nm.find("..") < 0) {
			total++;
		}
		int64_t skip = ((int64_t(sz) + TBLOCK - 1) / TBLOCK) * TBLOCK;
		f->seek(f->get_position() + skip);
	}
	f->seek(0);
	ProgressDialog::get_singleton()->add_task("fm_extract", "Mengekstrak tar", total);
	// Pass 2: tulis file streaming 64KB.
	const int CHUNK = 65536;
	Vector<uint8_t> chunk;
	chunk.resize(CHUNK);
	int done = 0;
	while (f->get_position() + TBLOCK <= (uint64_t)f->get_length()) {
		if (f->get_buffer(hdr.ptrw(), TBLOCK) != TBLOCK) {
			break;
		}
		String nm;
		uint64_t sz = 0;
		if (!_fm_tar_header(hdr.ptr(), nm, sz)) {
			break;
		}
		bool skip_entry = nm.ends_with("/") || nm.find("..") >= 0 || nm.is_absolute_path() || nm.is_empty();
		String out = dest + nm;
		Ref<FileAccess> fout;
		if (!skip_entry) {
			fm_make_dir_recursive(out.get_base_dir());
			fout = FileAccess::open(out, FileAccess::WRITE);
			if (fout.is_null()) {
				skip_entry = true;
			}
		}
		uint64_t left = sz;
		while (left > 0) {
			int want = (int)MIN<uint64_t>(left, CHUNK);
			int got = f->get_buffer(chunk.ptrw(), want);
			if (got <= 0) {
				break;
			}
			if (!skip_entry && fout.is_valid()) {
				fout->store_buffer(chunk.ptr(), got);
			}
			left -= got;
		}
		int64_t pad = (((int64_t(sz) + TBLOCK - 1) / TBLOCK) * TBLOCK) - (int64_t)sz;
		if (pad > 0) {
			f->seek(f->get_position() + pad);
		}
		if (!skip_entry) {
			done++;
			ProgressDialog::get_singleton()->task_step("fm_extract", nm, total > 0 ? (done * 100 / total) : 0, true);
		}
	}
	ProgressDialog::get_singleton()->end_task("fm_extract");
	if (!tmp_path.is_empty()) {
		DirAccess::remove_absolute(tmp_path);
	}
	_set_status("Diekstrak ke: " + dest);
	if (EditorToaster::get_singleton()) {
		EditorToaster::get_singleton()->popup_str("File manager: ekstrak selesai.");
	}
	_refresh_panels();
	Vector<String> affected;
	affected.push_back(dest);
	_hot_reload_paths(affected);
}

void McpFileManager::_do_extract_zip(const String &p_zip) {
	Ref<FileAccess> io_fa;
	zlib_filefunc64_def io = zipio_create_io(&io_fa);
	unzFile pkg = unzOpen2_64(p_zip.utf8().get_data(), &io);
	if (!pkg) {
		_set_status("Bukan file zip valid.");
		return;
	}
	String dest = fm_extract_dest(p_zip) + "/";
	fm_make_dir_recursive(dest);

	// Hitung total file dulu untuk progress real, memakai handle yang sama.
	int total_files = 0;
	int ret = unzGoToFirstFile(pkg);
	while (ret == UNZ_OK) {
		unz_file_info64 info;
		char fname[4096];
		unzGetCurrentFileInfo64(pkg, &info, fname, 4096, nullptr, 0, nullptr, 0);
		String rel = String::utf8(fname);
		if (!rel.is_absolute_path() && rel.find("..") < 0 && !rel.ends_with("/")) {
			total_files++;
		}
		ret = unzGoToNextFile(pkg);
	}

	ProgressDialog::get_singleton()->add_task("fm_extract", "Mengekstrak zip", total_files);
	int done = 0;
	ret = unzGoToFirstFile(pkg);
	while (ret == UNZ_OK) {
		unz_file_info64 info;
		char fname[4096];
		unzGetCurrentFileInfo64(pkg, &info, fname, 4096, nullptr, 0, nullptr, 0);
		String rel = String::utf8(fname);
		// Tolak zip-slip: path absolut atau keluar folder tujuan.
		if (!rel.is_absolute_path() && rel.find("..") < 0 && !rel.ends_with("/")) {
			if (unzOpenCurrentFile(pkg) == UNZ_OK) {
				// Streaming write: chunk 64KB untuk anti-OOM
				const int CHUNK_SIZE = 65536;
				Vector<uint8_t> chunk;
				chunk.resize(CHUNK_SIZE);
				String out = dest + rel;
				fm_make_dir_recursive(out.get_base_dir());
				Ref<FileAccess> f = FileAccess::open(out, FileAccess::WRITE);
				if (f.is_valid()) {
					int64_t remaining = (int64_t)info.uncompressed_size;
					while (remaining > 0) {
						int to_read = (int)MIN<int64_t>(CHUNK_SIZE, remaining);
						int read = unzReadCurrentFile(pkg, chunk.ptrw(), to_read);
						if (read <= 0) {
							break;
						}
						f->store_buffer(chunk.ptr(), read);
						remaining -= read;
					}
				}
				unzCloseCurrentFile(pkg);
			}
		}
		done++;
		ProgressDialog::get_singleton()->task_step("fm_extract", rel, (total_files > 0) ? (done * 100 / total_files) : 0, true);
		ret = unzGoToNextFile(pkg);
	}
	unzClose(pkg);
	ProgressDialog::get_singleton()->end_task("fm_extract");
	_set_status("Diekstrak ke: " + dest);
	if (EditorToaster::get_singleton()) {
		EditorToaster::get_singleton()->popup_str("File manager: ekstrak selesai.");
	}
	_refresh_panels();
	Vector<String> affected;
	affected.push_back(dest);
	_hot_reload_paths(affected);
}

// ----------------------------------------------------------- Drag and drop

bool McpFileManager::_can_drop_to_dir(const String &p_dir, const Variant &p_data) const {
	if (p_data.get_type() != Variant::DICTIONARY) {
		return false;
	}
	Dictionary d = p_data;
	if (!d.has("files")) {
		return false;
	}
	String type = d.has("type") ? String(d["type"]) : String();
	if (type != "files_and_dirs" && type != "files") {
		return false;
	}
	Array files = d["files"];
	if (files.is_empty()) {
		return false;
	}
	String target = fm_clean_path(p_dir);
	if (!DirAccess::exists(target)) {
		return false;
	}
	for (int i = 0; i < files.size(); i++) {
		String src = fm_clean_path(String(files[i]));
		if (src.is_empty()) {
			continue;
		}
		if (DirAccess::exists(src) && fm_path_is_self_or_child(src, target)) {
			return false;
		}
	}
	return true;
}

void McpFileManager::_clear_all_drag_previews() {
	auto clear_list = [](McpFilePanel *p_panel) {
		if (p_panel && p_panel->get_list()) {
			p_panel->get_list()->clear_screen_preview();
			p_panel->get_list()->cancel_drag_state();
		}
	};
	clear_list(left_panel);
	clear_list(right_panel);
}

void McpFileManager::_handle_drop(McpFilePanel *p_panel, const String &p_target_dir, const Variant &p_data) {
	// Preview harus langsung hilang saat item dilepaskan, sebelum operasi/dialog apa pun.
	_clear_all_drag_previews();
	if (!p_panel || p_data.get_type() != Variant::DICTIONARY) {
		return;
	}
	Dictionary d = p_data;
	if (!d.has("files")) {
		return;
	}
	Array files = d["files"];
	Vector<String> paths;
	for (int i = 0; i < files.size(); i++) {
		String src = fm_clean_path(String(files[i]));
		if (!src.is_empty()) {
			paths.push_back(src);
		}
	}
	if (paths.is_empty()) {
		return;
	}
	bool internal = d.has("fm_internal") && bool(d["fm_internal"]);
	bool copy = true;
	if (internal) {
		copy = d.has("fm_copy") ? bool(d["fm_copy"]) : !drag_move_mode;
	}
	_set_active_panel(p_panel);
	_request_copy_move(paths, p_target_dir, copy, p_panel, false);
}

Control *McpFileManager::_create_drag_preview(const Vector<String> &p_paths) {
	if (p_paths.is_empty()) {
		return nullptr;
	}
	String first = fm_clean_path(p_paths[0]);
	bool is_dir = DirAccess::exists(first);
	String label_text = first.get_file();
	if (p_paths.size() > 1) {
		label_text += vformat(" +%d", p_paths.size() - 1);
	}
	Color text_color = _theme_text_color();
	bool dark = text_color.get_luminance() > 0.5f;
	Color bg = dark ? Color(0.14f, 0.14f, 0.15f, 0.96f) : Color(0.97f, 0.97f, 0.98f, 0.97f);
	Color border = dark ? Color(0.42f, 0.42f, 0.46f, 0.95f) : Color(0.62f, 0.62f, 0.66f, 0.95f);

	PanelContainer *preview = memnew(PanelContainer);
	preview->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	Ref<StyleBoxFlat> sb;
	sb.instantiate();
	sb->set_bg_color(bg);
	sb->set_border_color(border);
	sb->set_border_width_all(1);
	sb->set_corner_radius_all(6);
	sb->set_content_margin_all(8.0f);
	preview->add_theme_style_override(SNAME("panel"), sb);

	HBoxContainer *row = memnew(HBoxContainer);
	row->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	row->add_theme_constant_override("separation", 8);
	preview->add_child(row);

	String icon_name = fm_icon_for(first.get_file(), is_dir);
	if (!has_theme_icon(icon_name, "EditorIcons")) {
		icon_name = "File";
	}
	if (has_theme_icon(icon_name, "EditorIcons")) {
		TextureRect *icon = memnew(TextureRect);
		icon->set_texture(get_theme_icon(icon_name, "EditorIcons"));
		icon->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
		icon->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_CENTERED);
		icon->set_custom_minimum_size(Vector2(26, 26));
		icon->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
		row->add_child(icon);
	}

	Label *label = memnew(Label);
	label->set_text(label_text);
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	label->add_theme_color_override(SNAME("font_color"), text_color);
	row->add_child(label);
	return preview;
}

// ------------------------------------------------------------- MacpFileManagerPlugin

void McpFileManager::_bind_methods() {
}

Vector<McpFileManagerPlugin *> McpFileManagerPlugin::instances;

McpFileManagerPlugin::McpFileManagerPlugin() {
	instances.push_back(this);
}

McpFileManagerPlugin::~McpFileManagerPlugin() {
	for (int i = instances.size() - 1; i >= 0; i--) {
		if (instances[i] == this) {
			instances.remove_at(i);
			break;
		}
	}
}

void McpFileManagerPlugin::setup() {
	ERR_FAIL_NULL_MSG(EditorNode::get_singleton(), "File Manager plugin setup requires an editor instance.");
	add_tool_menu_item("File Manager", callable_mp(this, &McpFileManagerPlugin::_open_manager));
	EditorSettings *es = EditorSettings::get_singleton();
	if (es && !es->has_setting("shortcuts/mcp_file_manager")) {
		Ref<InputEventKey> k;
		k.instantiate();
		k->set_pressed(true);
		k->set_keycode(Key::F);
		k->set_ctrl_pressed(true);
		k->set_shift_pressed(true);
		es->set_initial_value("shortcuts/mcp_file_manager", k, false);
	}
	set_process_unhandled_key_input(true);
}

void McpFileManagerPlugin::unhandled_key_input(const Ref<InputEvent> &p_event) {
	EditorSettings *es = EditorSettings::get_singleton();
	if (es == nullptr || p_event.is_null()) {
		return;
	}
	if (!es->has_setting("shortcuts/mcp_file_manager")) {
		return;
	}
	Ref<InputEventKey> want = es->get_setting("shortcuts/mcp_file_manager");
	Ref<InputEventKey> got = p_event;
	if (want.is_null() || got.is_null() || !got->is_pressed() || got->is_echo()) {
		return;
	}
	if (got->get_keycode() == want->get_keycode() &&
			got->is_ctrl_pressed() == want->is_ctrl_pressed() &&
			got->is_shift_pressed() == want->is_shift_pressed() &&
			got->is_alt_pressed() == want->is_alt_pressed()) {
		_open_manager();
		get_viewport()->set_input_as_handled();
	}
}

void McpFileManagerPlugin::_open_manager() {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (!ei) {
		return;
	}
	if (!win) {
		win = memnew(Window);
		win->set_title("File Manager");
		win->set_min_size(Vector2i(280, 360));
		win->connect("close_requested", callable_mp(win, &Window::hide));
		fm = memnew(McpFileManager);
		fm->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
		win->add_child(fm);
		ei->get_base_control()->add_child(win);
	}
	if (win->is_visible()) {
		win->hide();
	} else {
		Vector2 viewport_size = ei->get_base_control()->get_viewport_rect().size;
		int target_width = MAX(300, int(viewport_size.x * 0.98f));
		int target_height = MAX(360, int(viewport_size.y * 0.94f));
		win->popup_centered(Vector2i(target_width, target_height));
	}
}

#endif // TOOLS_ENABLED
