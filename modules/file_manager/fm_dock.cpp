#ifdef TOOLS_ENABLED

#include "fm_dock.h"

#include "core/input/input.h"
#include "core/input/input_enums.h"
#include "core/input/input_event.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/zip_io.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "core/string/ustring.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/settings/editor_settings.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_toaster.h"
#include "editor/gui/progress_dialog.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/flow_container.h"
#include "scene/gui/label.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/scroll_container.h"
#include "scene/main/window.h"
#include "scene/resources/style_box.h"
#include "servers/display/display_server.h"

// DirAccess::make_dir_recursive is an instance method in this Godot version.
static Error fm_make_dir_recursive(const String &p_path) {
	Ref<DirAccess> dir = DirAccess::create(DirAccess::ACCESS_FILESYSTEM);
	if (dir.is_null()) {
		return ERR_CANT_CREATE;
	}
	return dir->make_dir_recursive(p_path);
}

// ---------------------------------------------------------------- McpFileTree

Variant McpFileTree::get_drag_data(const Point2 &p_point) {
	TreeItem *hit = get_item_at_position(p_point);
	if (!hit || !hit->is_selected(0)) {
		return Variant();
	}
	Array files;
	TreeItem *it = get_next_selected(nullptr);
	while (it) {
		String path = it->get_metadata(0);
		// Konvensi drag FileSystemDock: path folder diakhiri "/" agar dikenali
		// sebagai folder (copy_directory), bukan file (copy_file) yang gagal.
		if (DirAccess::exists(path)) {
			path += "/";
		}
		files.append(path);
		it = get_next_selected(it);
	}
	if (files.is_empty()) {
		return Variant();
	}
	Dictionary dd;
	dd["type"] = "files_and_dirs";
	dd["files"] = files;
	dd["fm_copy"] = true; // Selalu COPY: file asli di storage tidak boleh hilang.
	// Preview ber-style (PanelContainer ikut tema) agar jelas selama di window FM.
	// Catatan engine: preview digambar di viewport asal, tidak ikut keluar window.
	PanelContainer *preview = memnew(PanelContainer);
	VBoxContainer *pv = memnew(VBoxContainer);
	preview->add_child(pv);
	Label *pt = memnew(Label);
	pt->set_text(vformat("%d item (salin)", files.size()));
	pv->add_child(pt);
	int shown = 0;
	TreeItem *it2 = get_next_selected(nullptr);
	while (it2 && shown < 3) {
		Label *pl = memnew(Label);
		pl->set_text(String(it2->get_metadata(0)).get_file());
		pv->add_child(pl);
		it2 = get_next_selected(it2);
		shown++;
	}
	set_drag_preview(preview);
	// Preview bawaan engine tidak ikut keluar batas jendela FM (di-clip viewport
	// asal). Overlay ini menjaga preview tetap terlihat saat pointer keluar.
	_begin_screen_preview(files.size());
	return dd;
}

void McpFileTree::_begin_screen_preview(int p_count) {
	_clear_screen_preview();

	EditorInterface *ei = EditorInterface::get_singleton();
	Control *base = ei ? ei->get_base_control() : nullptr;
	if (!base) {
		return;
	}

	PanelContainer *overlay = memnew(PanelContainer);
	overlay->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	VBoxContainer *box = memnew(VBoxContainer);
	// Klik-tembus wajib: overlay tidak boleh dianggap sebagai target drop.
	box->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	overlay->add_child(box);
	Label *title = memnew(Label);
	title->set_text(vformat("%d item (salin)", p_count));
	box->add_child(title);
	int shown = 0;
	TreeItem *it = get_next_selected(nullptr);
	while (it && shown < 3) {
		Label *name = memnew(Label);
		name->set_text(String(it->get_metadata(0)).get_file());
		box->add_child(name);
		it = get_next_selected(it);
		shown++;
	}

	base->add_child(overlay);
	overlay->hide();
	overlay->move_to_front();
	screen_preview_id = overlay->get_instance_id();
	set_process_internal(true);
}

void McpFileTree::_update_screen_preview() {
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
	// Posisi kursor dari DisplayServer (koordinat layar) dipakai untuk dua hal:
	// cek di dalam/luar jendela FM dan posisi overlay, supaya tidak bergantung
	// pada viewport mana yang menerima event saat seret lintas jendela.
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

void McpFileTree::_clear_screen_preview() {
	Control *overlay = ObjectDB::get_instance<Control>(screen_preview_id);
	if (overlay) {
		overlay->queue_free();
	}
	screen_preview_id = ObjectID();
}

void McpFileTree::_notification(int p_what) {
	if (p_what == NOTIFICATION_INTERNAL_PROCESS) {
		if (screen_preview_id.is_null()) {
			set_process_internal(false);
			return;
		}
		Viewport *vp = get_viewport();
		// Bersihkan overlay saat drag berakhir, dibatalkan, atau saat tombol
		// sentuh sudah dilepas (fallback kalau state drag engine nyangkut,
		// mis. karena drop gagal) supaya preview tidak tertinggal di layar.
		if (!vp || !vp->gui_is_dragging() || !Input::get_singleton()->is_mouse_button_pressed(MouseButton::LEFT)) {
			_clear_screen_preview();
			set_process_internal(false);
			return;
		}
		_update_screen_preview();
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		_clear_screen_preview();
		set_process_internal(false);
	}
}

// -------------------------------------------------------------- McpFileManager

McpFileManager::McpFileManager() {
}

// UI dibangun saat masuk tree, bukan di constructor: ClassDB bisa
// meng-instansiasi kelas ini sementara (generate dokumentasi). Instance
// sementara itu tidak pernah masuk tree sehingga tidak membangun apa pun.
void McpFileManager::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && !ui_built) {
		ui_built = true;
		_build_ui();
		_apply_theme_background();
		const String project_dir = ProjectSettings::get_singleton()->globalize_path("res://").rstrip("/");
		auto add_shortcut = [this](const String &p_path) {
			if (!shortcuts.has(p_path)) {
				shortcuts.push_back(p_path);
			}
		};
		add_shortcut("/storage/emulated/0/Documents");
		add_shortcut("/storage/emulated/0/DCIM");
		add_shortcut("/storage/emulated/0/Download");
		add_shortcut(project_dir);
		_build_shortcuts();
		open_dir("/storage/emulated/0/Documents");
	} else if (p_what == NOTIFICATION_THEME_CHANGED && ui_built && !applying_theme_background) {
		_apply_theme_background();
		_apply_button_icons();
	}
}

void McpFileManager::_apply_theme_background() {
	// PanelContainer transparan di tema editor; isi dengan latar dialog editor
	// supaya warna tidak jatuh ke clear color viewport default (#4d4d4d).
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

Button *McpFileManager::_make_action(const char *p_icon, const char *p_label, const char *p_tip, void (McpFileManager::*p_method)()) {
	Button *b = memnew(Button);
	b->set_text(p_label);
	b->set_tooltip_text(p_tip);
	b->set_flat(false);
	b->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	b->set_custom_minimum_size(Vector2(0, 42));
	b->set_clip_text(true);
	if (has_theme_icon(p_icon, "EditorIcons")) {
		b->set_button_icon(get_theme_icon(p_icon, "EditorIcons"));
	}
	b->connect("pressed", callable_mp(this, p_method));
	action_buttons.append(b);
	action_icon_names.append(p_icon);
	return b;
}

void McpFileManager::_on_open_selected() {
	Vector<String> sel = _selected_paths();
	if (!sel.is_empty()) {
		_open_path(sel[0]);
	}
}

void McpFileManager::_on_item_activated() {
	TreeItem *it = list->get_next_selected(nullptr);
	if (it) {
		_open_path(String(it->get_metadata(0)));
	}
}

void McpFileManager::_open_path(const String &path) {
	if (DirAccess::exists(path)) {
		_go_to(path);
		return;
	}
	String ext = path.get_extension().to_lower();
	// Gambar tidak dibuka/dipratinjau saat diklik (fitur pratinjau dihapus).
	if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "bmp" || ext == "gif") {
		return;
	}
	if (ext == "zip" || ext == "tar" || ext == "gz" || ext == "tgz" || ext == "rar") {
		_do_extract(path);
		return;
	}
	OS::get_singleton()->shell_open(path);
}

void McpFileManager::_build_ui() {
	// Layout ringkas untuk layar sentuh: latar ikut tema editor, tanpa header
	// duplikat karena judul sudah ada di title bar Window.
	MarginContainer *outer = memnew(MarginContainer);
	outer->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	outer->add_theme_constant_override("margin_left", 10);
	outer->add_theme_constant_override("margin_top", 8);
	outer->add_theme_constant_override("margin_right", 10);
	outer->add_theme_constant_override("margin_bottom", 8);
	add_child(outer);

	VBoxContainer *root = memnew(VBoxContainer);
	root->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	root->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	root->add_theme_constant_override("separation", 8);
	outer->add_child(root);

	HBoxContainer *nav = memnew(HBoxContainer);
	nav->add_theme_constant_override("separation", 4);
	root->add_child(nav);
	btn_back = memnew(Button);
	btn_back->set_tooltip_text("Naik satu folder");
	btn_back->set_flat(true);
	btn_back->set_custom_minimum_size(Vector2(42, 42));
	btn_back->connect("pressed", callable_mp(this, &McpFileManager::_go_up));
	nav->add_child(btn_back);
	btn_back->set_name("NavBack");
	btn_home = memnew(Button);
	btn_home->set_tooltip_text("Buka folder project aktif");
	btn_home->set_flat(true);
	btn_home->set_custom_minimum_size(Vector2(42, 42));
	btn_home->connect("pressed", callable_mp(this, &McpFileManager::_on_home));
	nav->add_child(btn_home);
	btn_home->set_name("NavHome");
	btn_refresh = memnew(Button);
	btn_refresh->set_tooltip_text("Segarkan daftar file");
	btn_refresh->set_flat(true);
	btn_refresh->set_custom_minimum_size(Vector2(42, 42));
	btn_refresh->connect("pressed", callable_mp(this, &McpFileManager::_refresh));
	nav->add_child(btn_refresh);
	btn_refresh->set_name("NavRefresh");

	crumb_scroll = memnew(ScrollContainer);
	crumb_scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	crumb_scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	crumb_scroll->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	nav->add_child(crumb_scroll);
	crumb_bar = memnew(HBoxContainer);
	crumb_bar->add_theme_constant_override("separation", 2);
	crumb_scroll->add_child(crumb_bar);

	HBoxContainer *search_row = memnew(HBoxContainer);
	search_row->add_theme_constant_override("separation", 6);
	root->add_child(search_row);
	search_box = memnew(LineEdit);
	search_box->set_placeholder("Cari file atau folder...");
	search_box->set_clear_button_enabled(true);
	search_box->set_custom_minimum_size(Vector2(0, 42));
	search_box->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	search_box->connect("text_changed", callable_mp(this, &McpFileManager::_on_search_changed));
	search_row->add_child(search_box);
	sort_box = memnew(OptionButton);
	sort_box->add_item("Nama", 0);
	sort_box->add_item("Ukuran", 1);
	sort_box->add_item("Terbaru", 2);
	sort_box->set_fit_to_longest_item(false);
	sort_box->set_custom_minimum_size(Vector2(104, 42));
	sort_box->connect("item_selected", callable_mp(this, &McpFileManager::_on_sort_changed));
	search_row->add_child(sort_box);

	shortcut_bar = memnew(HFlowContainer);
	shortcut_bar->add_theme_constant_override("h_separation", 5);
	shortcut_bar->add_theme_constant_override("v_separation", 5);
	shortcut_bar->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	root->add_child(shortcut_bar);

	GridContainer *actions = memnew(GridContainer);
	actions->set_columns(3);
	actions->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	actions->add_theme_constant_override("h_separation", 6);
	actions->add_theme_constant_override("v_separation", 6);
	root->add_child(actions);
	btn_open = _make_action("FileBrowse", "Buka", "Buka item terpilih", &McpFileManager::_on_open_selected);
	btn_copy = _make_action("ActionCopy", "Salin", "Salin item terpilih", &McpFileManager::_on_copy);
	btn_cut = _make_action("ActionCut", "Potong", "Pindahkan item terpilih", &McpFileManager::_on_cut);
	btn_paste = _make_action("ActionPaste", "Tempel", "Tempel item di folder ini", &McpFileManager::_on_paste);
	btn_rename = _make_action("Rename", "Ubah nama", "Ubah nama item", &McpFileManager::_on_rename);
	btn_delete = _make_action("Remove", "Hapus", "Hapus item terpilih", &McpFileManager::_on_delete);
	btn_mkdir = _make_action("FolderCreate", "Folder baru", "Buat folder baru", &McpFileManager::_on_mkdir);
	btn_extract = _make_action("Load", "Ekstrak", "Ekstrak arsip", &McpFileManager::_on_extract);
	btn_info = _make_action("Info", "Info", "Lihat properti item", &McpFileManager::_on_info);
	Button *action_order[] = { btn_open, btn_copy, btn_cut, btn_paste, btn_rename, btn_delete, btn_mkdir, btn_extract, btn_info };
	for (Button *b : action_order) {
		actions->add_child(b);
	}

	list = memnew(McpFileTree);
	list->set_columns(3);
	list->set_column_titles_visible(true);
	list->set_column_title(0, "Nama");
	list->set_column_title(1, "Ukuran");
	list->set_column_title(2, "Info");
	list->set_column_expand(0, true);
	list->set_column_expand_ratio(0, 3);
	list->set_column_clip_content(0, true);
	list->set_column_title_alignment(1, HORIZONTAL_ALIGNMENT_RIGHT);
	list->set_column_custom_minimum_width(1, 70);
	list->set_column_custom_minimum_width(2, 120);
	list->set_hide_root(true);
	list->set_select_mode(Tree::SELECT_MULTI);
	list->set_allow_rmb_select(true);
	list->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	list->connect("item_activated", callable_mp(this, &McpFileManager::_on_item_activated));
	list->connect("item_selected", callable_mp(this, &McpFileManager::_update_action_states));
	list->connect("nothing_selected", callable_mp(this, &McpFileManager::_update_action_states));
	list->connect("multi_selected", callable_mp(this, &McpFileManager::_on_multi_selected));
	root->add_child(list);

	status_label = memnew(Label);
	status_label->set_clip_text(true);
	status_label->set_modulate(Color(1, 1, 1, 0.8));
	status_label->set_text("Memuat file...");
	root->add_child(status_label);

	confirm_dialog = memnew(AcceptDialog);
	confirm_dialog->connect("confirmed", callable_mp(this, &McpFileManager::_on_confirm));
	add_child(confirm_dialog);

	input_dialog = memnew(AcceptDialog);
	input_edit = memnew(LineEdit);
	input_edit->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	input_dialog->add_child(input_edit);
	input_dialog->connect("confirmed", callable_mp(this, &McpFileManager::_on_input_confirm));
	add_child(input_dialog);

	info_dialog = memnew(AcceptDialog);
	info_dialog->set_title("Properti");
	info_label = memnew(Label);
	info_label->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	info_label->set_custom_minimum_size(Vector2(280, 160));
	info_dialog->add_child(info_label);
	add_child(info_dialog);
}

void McpFileManager::_build_shortcuts() {
	// Dibangun ulang tiap refresh shortcut (dipanggil sekali dari konstruktor).
	for (int i = shortcut_bar->get_child_count() - 1; i >= 0; i--) {
		shortcut_bar->get_child(i)->queue_free();
	}
	for (const String &s : shortcuts) {
		Button *b = memnew(Button);
		const String project_dir = ProjectSettings::get_singleton()->globalize_path("res://").rstrip("/");
		const bool is_project = s.rstrip("/") == project_dir;
		b->set_text(is_project ? String("Project") : (s.get_file().is_empty() ? s : s.get_file()));
		b->set_tooltip_text(s);
		b->connect("pressed", callable_mp(this, &McpFileManager::_go_to).bind(s));
		shortcut_bar->add_child(b);
	}
}

void McpFileManager::open_dir(const String &p_dir) {
	_go_to(p_dir);
}

void McpFileManager::_go_to(const String &p_dir) {
	if (!DirAccess::exists(p_dir)) {
		status_label->set_text("Folder tidak ada: " + p_dir);
		return;
	}
	current_dir = p_dir;
	_refresh();
}

void McpFileManager::_go_up() {
	if (current_dir == "/" || current_dir.is_empty()) {
		return;
	}
	_go_to(current_dir.get_base_dir());
}

void McpFileManager::_add_crumb(const String &p_label, const String &p_path) {
	Button *b = memnew(Button);
	b->set_text(p_label);
	b->set_flat(true);
	b->connect("pressed", callable_mp(this, &McpFileManager::_go_to).bind(p_path));
	crumb_bar->add_child(b);
}

void McpFileManager::_add_crumb_separator() {
	Label *sep = memnew(Label);
	sep->set_text(">");
	sep->set_modulate(Color(1, 1, 1, 0.45));
	sep->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
	crumb_bar->add_child(sep);
}

void McpFileManager::_refresh() {
	for (int i = crumb_bar->get_child_count() - 1; i >= 0; i--) {
		crumb_bar->get_child(i)->queue_free();
	}
	_add_crumb("/", "/");
	String acc;
	for (const String &part : current_dir.trim_prefix("/").split("/")) {
		if (part.is_empty()) {
			continue;
		}
		acc += "/" + part;
		_add_crumb_separator();
		_add_crumb(part, acc);
	}
	crumb_scroll->set_deferred("scroll_horizontal", 1000000);
	// Icon tombol nav + aksi (theme EditorIcons, hasil build modul).
	list->clear();
	TreeItem *troot = list->create_item();
	Ref<DirAccess> d = DirAccess::open(current_dir);
	if (d.is_null()) {
		status_label->set_text("Tidak bisa dibuka (izin?): " + current_dir);
		_update_action_states();
		return;
	}
	String filter = search_box->get_text().to_lower();
	Array rows;
	d->list_dir_begin();
	String fn = d->get_next();
	while (!fn.is_empty()) {
		if (!filter.is_empty() && fn.to_lower().find(filter) < 0) {
			fn = d->get_next();
			continue;
		}
		Dictionary r;
		r["name"] = fn;
		r["dir"] = d->current_is_dir();
		String full = current_dir.rstrip("/") + "/" + fn;
		r["path"] = full;
		if (bool(r["dir"])) {
			r["size"] = uint64_t(0);
			r["mtime"] = uint64_t(0);
		} else {
			Ref<FileAccess> f = FileAccess::open(full, FileAccess::READ);
			r["size"] = f.is_valid() ? f->get_length() : uint64_t(0);
			r["mtime"] = FileAccess::get_modified_time(full);
		}
		rows.append(r);
		fn = d->get_next();
	}
	d->list_dir_end();
	rows.sort_custom(callable_mp(this, &McpFileManager::_compare).bind(sort_mode));
	for (int i = 0; i < rows.size(); i++) {
		Dictionary r = rows[i];
		bool is_dir = bool(r["dir"]);
		TreeItem *it = list->create_item(troot);
		it->set_text(0, String(r["name"]));
		it->set_text(1, is_dir ? String() : _fmt_size(uint64_t(r["size"])));
		it->set_text_alignment(1, HORIZONTAL_ALIGNMENT_RIGHT);
		String ext = String(r["name"]).get_extension().to_lower();
		uint64_t mt = uint64_t(r["mtime"]);
		String modified = (!is_dir && mt > 0) ? Time::get_singleton()->get_datetime_string_from_unix_time(int64_t(mt)).left(10) : String();
		String type_label = is_dir ? "Folder" : (ext.is_empty() ? "File" : ext.to_upper());
		it->set_text(2, modified.is_empty() ? type_label : type_label + " - " + modified);
		it->set_tooltip_text(2, modified.is_empty() ? type_label : type_label + " - " + modified);
		String icon_name = _icon_for(String(r["name"]), is_dir);
		if (has_theme_icon(icon_name, "EditorIcons")) {
			it->set_icon(0, get_theme_icon(icon_name, "EditorIcons"));
		}
		it->set_metadata(0, String(r["path"]));
		it->set_tooltip_text(0, String(r["path"]));
		// Feedback visual untuk item yang di-cut: redupkan (ikut warna teks tema
		// supaya tetap terbaca di tema terang maupun gelap).
		if (clipboard_cut && clipboard.has(String(r["path"]))) {
			Color dim = get_theme_color(SNAME("font_color"), SNAME("Tree")) * Color(1, 1, 1, 0.45);
			for (int c = 0; c < 3; c++) {
				it->set_custom_color(c, dim);
			}
		}
	}
	status_label->set_text(vformat("%d item - %s", rows.size(), current_dir));
	_apply_button_icons();
	_update_action_states();
}

bool McpFileManager::_compare(const Variant &p_a, const Variant &p_b, int p_mode) {
	Dictionary a = p_a;
	Dictionary b = p_b;
	bool ad = bool(a["dir"]);
	bool bd = bool(b["dir"]);
	if (ad != bd) {
		return ad > bd; // Folder dulu.
	}
	if (p_mode == 1) {
		uint64_t sa = uint64_t(a["size"]);
		uint64_t sb = uint64_t(b["size"]);
		if (sa != sb) {
			return sa < sb;
		}
	} else if (p_mode == 2) {
		uint64_t ma = uint64_t(a["mtime"]);
		uint64_t mb = uint64_t(b["mtime"]);
		if (ma != mb) {
			return ma > mb;
		}
	}
	return String(a["name"]).naturalnocasecmp_to(String(b["name"])) < 0;
}

String McpFileManager::_fmt_size(uint64_t p_bytes) const {
	const char *u[] = { "B", "KB", "MB", "GB" };
	double v = (double)p_bytes;
	int i = 0;
	while (v >= 1024.0 && i < 3) {
		v /= 1024.0;
		i++;
	}
	return vformat(i == 0 ? "%d %s" : "%.1f %s", i == 0 ? uint64_t(v) : v, u[i]);
}

String McpFileManager::_icon_for(const String &p_name, bool p_dir) const {
	// Icon standar EditorIcons (ikut tema terang/gelap, tanpa modulate hardcode).
	if (p_dir) {
		return "Folder";
	}
	String ext = p_name.get_extension().to_lower();
	if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "svg" || ext == "bmp" || ext == "gif") {
		return "Image";
	}
	if (ext == "mp4" || ext == "mov" || ext == "mkv" || ext == "webm" || ext == "avi") {
		return "VideoStream";
	}
	if (ext == "mp3" || ext == "ogg" || ext == "wav" || ext == "flac" || ext == "m4a") {
		return "AudioStream";
	}
	if (ext == "txt" || ext == "md" || ext == "log" || ext == "json" || ext == "xml" || ext == "csv") {
		return "TextFile";
	}
	return "File";
}

void McpFileManager::_apply_button_icons() {
	// Nav buttons (guard: theme bisa belum siap saat awal).
	if (btn_back && has_theme_icon("Back", "EditorIcons")) btn_back->set_button_icon(get_theme_icon("Back", "EditorIcons"));
	if (btn_home && has_theme_icon("FolderBrowse", "EditorIcons")) btn_home->set_button_icon(get_theme_icon("FolderBrowse", "EditorIcons"));
	if (btn_refresh && has_theme_icon("Reload", "EditorIcons")) btn_refresh->set_button_icon(get_theme_icon("Reload", "EditorIcons"));

	// Action button icons (dibuat di _make_action; guard theme belum siap).
	for (int i = 0; i < action_buttons.size() && i < action_icon_names.size(); i++) {
		Button *b = action_buttons[i];
		if (b && has_theme_icon(action_icon_names[i], "EditorIcons")) {
			b->set_button_icon(get_theme_icon(action_icon_names[i], "EditorIcons"));
		}
	}

	// Icon item list: jangan tempel null (bikin tampilan rusak).
	// (Diterapkan di _refresh via _icon_for + has_theme_icon.)
}

Vector<String> McpFileManager::_selected_paths() const {
	Vector<String> out;
	TreeItem *it = list->get_next_selected(nullptr);
	while (it) {
		out.append(String(it->get_metadata(0)));
		it = list->get_next_selected(it);
	}
	return out;
}

void McpFileManager::_update_action_states() {
	Vector<String> sel = _selected_paths();
	const int count = sel.size();
	const bool has_sel = count > 0;
	const bool single = count == 1;
	bool single_archive = false;
	if (single) {
		const String ext = sel[0].get_extension().to_lower();
		single_archive = ext == "zip" || ext == "tar" || ext == "gz" || ext == "tgz";
	}
	if (btn_open) btn_open->set_disabled(!has_sel);
	if (btn_copy) btn_copy->set_disabled(!has_sel);
	if (btn_cut) btn_cut->set_disabled(!has_sel);
	if (btn_paste) btn_paste->set_disabled(clipboard.is_empty());
	if (btn_rename) btn_rename->set_disabled(!single);
	if (btn_delete) btn_delete->set_disabled(!has_sel);
	if (btn_mkdir) btn_mkdir->set_disabled(current_dir.is_empty());
	if (btn_extract) btn_extract->set_disabled(!single_archive);
	if (btn_info) btn_info->set_disabled(!has_sel);
}

void McpFileManager::_on_multi_selected(TreeItem *p_item, int p_column, bool p_selected) {
	(void)p_item;
	(void)p_column;
	(void)p_selected;
	_update_action_states();
}

void McpFileManager::_scan_if_inside_project(const String &p_path) {
	String proj = ProjectSettings::get_singleton()->globalize_path("res://");
	if (p_path.begins_with(proj)) {
		EditorFileSystem *efs = EditorFileSystem::get_singleton();
		if (efs) {
			efs->scan_changes();
		}
	}
}

void McpFileManager::_on_search_changed(const String &p_text) {
	(void)p_text;
	_refresh();
}

void McpFileManager::_on_sort_changed(int p_idx) {
	sort_mode = p_idx;
	_refresh();
}

void McpFileManager::_on_home() {
	_go_to(ProjectSettings::get_singleton()->globalize_path("res://"));
}

void McpFileManager::_on_copy() {
	clipboard = _selected_paths();
	clipboard_cut = false;
	status_label->set_text(vformat("%d item disalin ke clipboard", clipboard.size()));
	_update_action_states();
}

void McpFileManager::_on_cut() {
	clipboard = _selected_paths();
	clipboard_cut = true;
	status_label->set_text(vformat("%d item dipotong ke clipboard", clipboard.size()));
	_update_action_states();
}

void McpFileManager::_on_paste() {
	if (clipboard.is_empty()) {
		return;
	}
	if (clipboard_cut) {
		// Simpan copy clipboard dulu, baru clear kalau move berhasil
		Vector<String> to_move = clipboard;
		if (_do_move(to_move, current_dir)) {
			clipboard.clear();
			clipboard_cut = false;
		}
	} else {
		_do_copy(clipboard, current_dir);
	}
	_refresh();
	_scan_if_inside_project(current_dir);
}

void McpFileManager::_on_rename() {
	Vector<String> sel = _selected_paths();
	if (sel.is_empty()) {
		status_label->set_text("Tidak ada item yang dipilih.");
		return;
	}
	if (sel.size() != 1) {
		status_label->set_text("Pilih tepat 1 item untuk ganti nama.");
		return;
	}
	// Gunakan delimiter | yang jarang ada di nama file
	input_action = "rename|" + sel[0];
	input_edit->set_text(sel[0].get_file());
	input_dialog->set_title("Ganti nama");
	input_dialog->popup_centered(Vector2i(300, 140));
	input_edit->grab_focus();
	input_edit->select_all();
}

void McpFileManager::_on_delete() {
	Vector<String> sel = _selected_paths();
	if (sel.is_empty()) {
		return;
	}
	confirm_dialog->set_text(vformat("Hapus %d item? Tidak bisa dibatalkan.", sel.size()));
	confirm_dialog->set_title("Hapus");
	confirm_dialog->popup_centered();
}

void McpFileManager::_on_mkdir() {
	input_action = "mkdir";
	input_edit->set_text("Folder baru");
	input_dialog->set_title("Folder baru");
	input_dialog->popup_centered(Vector2i(300, 140));
	input_edit->grab_focus();
	input_edit->select_all();
}

void McpFileManager::_on_extract() {
	Vector<String> sel = _selected_paths();
	if (sel.size() != 1) {
		status_label->set_text("Pilih tepat 1 file arsip.");
		return;
	}
	String ext = sel[0].get_extension().to_lower();
	if (ext != "zip" && ext != "tar" && ext != "gz" && ext != "tgz" && ext != "rar") {
		status_label->set_text("Bukan file arsip (zip/tar/gz/tgz/rar).");
		return;
	}
	_do_extract(sel[0]);
}

void McpFileManager::_on_info() {
	_show_info(_selected_paths());
}

void McpFileManager::_on_confirm() {
	_do_delete(_selected_paths());
	_refresh();
	_scan_if_inside_project(current_dir);
}

void McpFileManager::_on_input_confirm() {
	String v = input_edit->get_text().strip_edges();
	if (v.is_empty()) {
		return;
	}
	if (input_action.begins_with("rename|")) {
		_do_rename(input_action.trim_prefix("rename|"), v);
	} else if (input_action == "mkdir") {
		_do_mkdir(v);
	}
	input_action = "";
	_refresh();
	_scan_if_inside_project(current_dir);
}

void McpFileManager::_do_copy(const Vector<String> &p_src, const String &p_dst_dir) {
	int count = 0;
	Vector<String> copied;
	for (const String &s : p_src) {
		String dst = p_dst_dir.rstrip("/") + "/" + s.get_file();
		if (dst == s) {
			dst = p_dst_dir.rstrip("/") + "/" + s.get_basename() + "_salin." + s.get_extension();
		}
		if (_copy_recursive(s, dst, count) != OK) {
			status_label->set_text("Gagal menyalin: " + s);
			return;
		}
		copied.push_back(dst);
	}
	_reimport_copied(copied);
	status_label->set_text(vformat("Disalin %d item.", count));
	EditorToaster::get_singleton()->popup_str(vformat("File manager: disalin %d item.", count));
}

bool McpFileManager::_do_move(const Vector<String> &p_src, const String &p_dst_dir) {
	Vector<String> moved;
	for (const String &s : p_src) {
		String dst = p_dst_dir.rstrip("/") + "/" + s.get_file();
		if (dst == s) {
			continue;
		}
		if (DirAccess::rename_absolute(s, dst) != OK) {
			// Beda partisi: salin lalu hapus.
			int count = 0;
			if (_copy_recursive(s, dst, count) != OK || _remove_recursive(s) != OK) {
				status_label->set_text("Gagal memindah: " + s);
				return false;
			}
		}
		moved.push_back(dst);
	}
	_reimport_copied(moved);
	status_label->set_text("Dipindah.");
	EditorToaster::get_singleton()->popup_str("File manager: dipindah.");
	return true;
}

// File yang masuk ke project dari luar belum punya .import, jadi importir harus
// dijalankan supaya resource (gambar/audio/dll) tidak tampil rusak.
void McpFileManager::_reimport_copied(const Vector<String> &p_paths) {
	EditorFileSystem *efs = EditorFileSystem::get_singleton();
	if (!efs) {
		return;
	}
	String proj = ProjectSettings::get_singleton()->globalize_path("res://").rstrip("/");
	Vector<String> to_reimport;
	for (const String &s : p_paths) {
		if (!s.begins_with(proj + "/")) {
			continue;
		}
		String res_path = "res://" + s.trim_prefix(proj).trim_prefix("/");
		if (!FileAccess::exists(res_path + ".import")) {
			to_reimport.push_back(res_path);
		}
	}
	if (!to_reimport.is_empty()) {
		efs->reimport_files(to_reimport);
	}
}

void McpFileManager::_do_delete(const Vector<String> &p_src) {
	for (const String &s : p_src) {
		if (_remove_recursive(s) != OK) {
			status_label->set_text("Gagal menghapus: " + s);
			return;
		}
	}
	status_label->set_text("Dihapus.");
}

void McpFileManager::_do_rename(const String &p_src, const String &p_new_name) {
	String dst = p_src.get_base_dir().rstrip("/") + "/" + p_new_name;
	if (DirAccess::rename_absolute(p_src, dst) != OK) {
		status_label->set_text("Gagal ganti nama.");
	}
}

void McpFileManager::_do_mkdir(const String &p_name) {
	Ref<DirAccess> d = DirAccess::open(current_dir);
	if (d.is_null() || d->make_dir(p_name) != OK) {
		status_label->set_text("Gagal membuat folder.");
	}
}

Error McpFileManager::_copy_recursive(const String &p_from, const String &p_to, int &r_count) {
	if (DirAccess::exists(p_from)) {
		if (fm_make_dir_recursive(p_to) != OK) {
			return ERR_CANT_CREATE;
		}
		Ref<DirAccess> d = DirAccess::open(p_from);
		if (d.is_null()) {
			return ERR_CANT_OPEN;
		}
		d->list_dir_begin();
		String fn = d->get_next();
		while (!fn.is_empty()) {
			Error err = this->_copy_recursive(p_from.rstrip("/") + "/" + fn, p_to.rstrip("/") + "/" + fn, r_count);
			if (err != OK) {
				return err;
			}
			fn = d->get_next();
		}
		d->list_dir_end();
		return OK;
	}
	if (DirAccess::copy_absolute(p_from, p_to) != OK) {
		return ERR_CANT_CREATE;
	}
	r_count++;
	return OK;
}

Error McpFileManager::_remove_recursive(const String &p_path) {
	if (DirAccess::exists(p_path)) {
		Ref<DirAccess> d = DirAccess::open(p_path);
		if (d.is_null()) {
			return ERR_CANT_OPEN;
		}
		d->list_dir_begin();
		String fn = d->get_next();
		while (!fn.is_empty()) {
			Error err = this->_remove_recursive(p_path.rstrip("/") + "/" + fn);
			if (err != OK) {
				return err;
			}
			fn = d->get_next();
		}
		d->list_dir_end();
	}
	return DirAccess::remove_absolute(p_path);
}

// Dispatcher ekstrak: zip / tar / tar.gz+tgz native, rar ditolak baik-baik.
void McpFileManager::_do_extract(const String &p_path) {
	String ext = p_path.get_extension().to_lower();
	if (ext == "zip") {
		_do_extract_zip(p_path);
	} else if (ext == "tar") {
		_do_extract_tar(p_path, false);
	} else if (ext == "gz" || ext == "tgz") {
		_do_extract_tar(p_path, true);
	} else if (ext == "rar") {
		status_label->set_text("Format .rar tidak didukung. Gunakan tool eksternal.");
		EditorToaster::get_singleton()->popup_str("Format .rar tidak didukung di Godot.");
	} else {
		status_label->set_text("Format arsip tidak dikenali: " + ext);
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
			status_label->set_text("Gagal decompress gzip.");
			DirAccess::remove_absolute(tmp_path);
			return;
		}
		tar_path = tmp_path;
	}
	Ref<FileAccess> f = FileAccess::open(tar_path, FileAccess::READ);
	if (f.is_null()) {
		status_label->set_text("Gagal membuka arsip tar.");
		if (!tmp_path.is_empty()) {
			DirAccess::remove_absolute(tmp_path);
		}
		return;
	}
	String dest = p_path.get_base_dir().rstrip("/") + "/" + p_path.get_file().get_basename().split(".")[0] + "/";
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
	status_label->set_text("Diekstrak ke: " + dest);
	EditorToaster::get_singleton()->popup_str("File manager: ekstrak selesai.");
	_scan_if_inside_project(dest);
	_refresh();
}

void McpFileManager::_do_extract_zip(const String &p_zip) {
	Ref<FileAccess> io_fa;
	zlib_filefunc64_def io = zipio_create_io(&io_fa);
	unzFile pkg = unzOpen2_64(p_zip.utf8().get_data(), &io);
	if (!pkg) {
		status_label->set_text("Bukan file zip valid.");
		return;
	}
	String dest = p_zip.get_base_dir().rstrip("/") + "/" + p_zip.get_file().get_basename() + "/";
	fm_make_dir_recursive(dest);

	// Hitung total file dulu untuk progress real
	int total_files = 0;
	unzFile pkg_count = unzOpen2_64(p_zip.utf8().get_data(), &io);
	if (pkg_count) {
		int ret = unzGoToFirstFile(pkg_count);
		while (ret == UNZ_OK) {
			unz_file_info64 info;
			char fname[4096];
			unzGetCurrentFileInfo64(pkg_count, &info, fname, 4096, nullptr, 0, nullptr, 0);
			String rel = String::utf8(fname);
			if (!rel.is_absolute_path() && rel.find("..") < 0 && !rel.ends_with("/")) {
				total_files++;
			}
			ret = unzGoToNextFile(pkg_count);
		}
		unzClose(pkg_count);
	}

	ProgressDialog::get_singleton()->add_task("fm_extract", "Mengekstrak zip", total_files);
	int done = 0;
	int ret = unzGoToFirstFile(pkg);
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
						if (read <= 0) break;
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
	status_label->set_text("Diekstrak ke: " + dest);
	EditorToaster::get_singleton()->popup_str("File manager: ekstrak selesai.");
	_scan_if_inside_project(dest);
	_refresh();
}

void McpFileManager::_show_info(const Vector<String> &p_src) {
	if (p_src.is_empty()) {
		status_label->set_text("Pilih minimal 1 item.");
		return;
	}
	String txt;
	for (const String &s : p_src) {
		if (DirAccess::exists(s)) {
			txt += vformat("Folder: %s\n", s);
		} else {
			Ref<FileAccess> f = FileAccess::open(s, FileAccess::READ);
			uint64_t sz = f.is_valid() ? f->get_length() : 0;
			String dt = Time::get_singleton()->get_datetime_string_from_unix_time(int64_t(FileAccess::get_modified_time(s)));
			txt += vformat("File: %s\nUkuran: %s\nDiubah: %s\n\n", s, _fmt_size(sz), dt);
		}
	}
	info_label->set_text(txt);
	info_dialog->popup_centered();
}

void McpFileManager::_bind_methods() {
}

Vector<McpFileManagerPlugin *> McpFileManagerPlugin::instances;

// Constructor harus bebas efek samping: ClassDB meng-instansiasi kelas ini
// saat generate dokumentasi (DocTools::get_documentation_default_value),
// termasuk di Project Manager yang tidak punya EditorNode. Registrasi editor
// dipindah ke setup() yang hanya dipanggil dari init callback editor.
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
	// Shortcut default Ctrl+Shift+F, tercatat di EditorSettings agar bisa diubah user.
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
		// Ukuran minimum lama 640px terlalu lebar untuk editor Android portrait.
		win->set_min_size(Vector2i(300, 380));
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
		int target_width = CLAMP(int(viewport_size.x * 0.96f), 320, 720);
		int target_height = CLAMP(int(viewport_size.y * 0.86f), 420, 820);
		win->popup_centered(Vector2i(target_width, target_height));
		fm->open_dir(fm->get_current_dir().is_empty() ? "/storage/emulated/0/Documents" : fm->get_current_dir());
	}
}

#endif // TOOLS_ENABLED
