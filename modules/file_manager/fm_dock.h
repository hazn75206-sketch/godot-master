#ifndef FM_DOCK_H
#define FM_DOCK_H

#ifdef TOOLS_ENABLED

#include "core/input/input_event.h"
#include "core/math/vector2.h"
#include "core/templates/hash_set.h"
#include "core/templates/vector.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/control.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/scroll_container.h"
#include "scene/main/timer.h"

class McpFileManager;
class McpFilePanel;

struct McpFileEntry {
	String name;
	String path;
	bool is_dir = false;
	uint64_t size = 0;
	uint64_t mtime = 0;
};

class McpFileList : public Control {
	GDSOFTCLASS(McpFileList, Control);

	McpFilePanel *panel = nullptr;
	Timer *long_press_timer = nullptr;

	bool press_active = false;
	bool long_press_armed = false;
	bool dragging_started = false;
	bool press_on_item = false;
	bool press_on_icon = false;
	Vector2 press_pos;
	int press_row = -1;
	float press_max_distance = 0.0f;

	ObjectID screen_preview_id;

	void _on_long_press_timeout();
	void _reset_press();
	void _clear_press_state();
	void _start_drag();
	void _begin_screen_preview(const Vector<String> &p_paths);
	void _update_screen_preview();
	void _clear_screen_preview();
	void _show_context_at(const Vector2 &p_screen_pos, int p_row);
	void _handle_short_tap(int p_row, bool p_on_icon);

protected:
	void _notification(int p_what);
	virtual void gui_input(const Ref<InputEvent> &p_event) override;
	void _draw();

public:
	McpFileList();
	void setup(McpFilePanel *p_panel);
	void update_content_height();
	float row_height() const;
	void cancel_drag_state();
	void clear_screen_preview();
	bool can_drop_data(const Point2 &p_point, const Variant &p_data) const override;
	void drop_data(const Point2 &p_point, const Variant &p_data) override;
};

class McpFilePanel : public PanelContainer {
	McpFileManager *manager = nullptr;
	Label *path_label = nullptr;
	ScrollContainer *scroll = nullptr;
	McpFileList *list = nullptr;

	String current_dir;
	Vector<String> history;
	int history_index = -1;
	Vector<McpFileEntry> entries;
	HashSet<String> selection;
	int cursor_row = -1;
	bool active = false;
	int scroll_lock_count = 0;

	void _on_header_gui_input(const Ref<InputEvent> &p_event);
	void _apply_panel_style();
	String _parent_dir() const;

public:
	void setup(McpFileManager *p_manager);
	void activate();
	void set_active(bool p_active);
	bool is_active() const { return active; }

	void initialize_dir(const String &p_dir);
	void navigate_to(const String &p_dir, bool p_record_history = true);
	void refresh();
	bool can_go_back() const { return history_index > 0; }
	bool can_go_forward() const { return history_index >= 0 && history_index + 1 < history.size(); }
	bool go_back();
	bool go_forward();
	bool go_up();
	void sync_to(const String &p_dir);

	const String &get_current_dir() const { return current_dir; }
	const Vector<McpFileEntry> &get_entries() const { return entries; }
	int get_total_rows() const;
	bool has_parent_row() const;
	const McpFileEntry *get_entry_for_row(int p_row) const;
	int get_row_for_path(const String &p_path) const;
	int get_entry_row(int p_entry_index) const;

	bool is_selected(const String &p_path) const { return selection.has(p_path); }
	Vector<String> get_selected_paths() const;
	bool has_selection() const { return !selection.is_empty(); }
	void clear_selection();
	void select_only(const String &p_path);
	void toggle_selection(const String &p_path);
	void select_all();

	int get_cursor_row() const { return cursor_row; }
	void set_cursor_row(int p_row, bool p_scroll = true);
	const McpFileEntry *get_cursor_entry() const;
	void ensure_cursor_visible();

	McpFileList *get_list() const { return list; }
	ScrollContainer *get_scroll() const { return scroll; }
	McpFileManager *get_manager() const { return manager; }
	void set_scroll_locked(bool p_locked);
	float get_row_height() const;
	void notify_entries_changed();

	void apply_theme();
	bool can_drop_data(const Point2 &p_point, const Variant &p_data) const override;
	void drop_data(const Point2 &p_point, const Variant &p_data) override;
};

class McpFileManager : public PanelContainer {
	GDCLASS(McpFileManager, PanelContainer);

	enum ContextItem {
		CTX_OPEN,
		CTX_COPY,
		CTX_CUT,
		CTX_COPY_OTHER,
		CTX_MOVE_OTHER,
		CTX_RENAME,
		CTX_DELETE,
		CTX_EXTRACT,
		CTX_INFO,
		CTX_PASTE,
		CTX_MKDIR,
	};

	enum class PendingKind {
		NONE,
		COPY,
		MOVE,
		DELETE,
		RENAME,
		EXTRACT,
	};

	enum class InputKind {
		NONE,
		RENAME,
		MKDIR,
	};

	struct PendingOp {
		PendingKind kind = PendingKind::NONE;
		Vector<String> sources;
		String dest_dir;
		String dest_path;
		McpFilePanel *target_panel = nullptr;
		bool clear_clipboard = false;
	};

	McpFilePanel *left_panel = nullptr;
	McpFilePanel *right_panel = nullptr;
	McpFilePanel *active_panel = nullptr;

	Button *btn_back = nullptr;
	Button *btn_forward = nullptr;
	Button *btn_new = nullptr;
	Button *btn_sync = nullptr;
	Button *btn_up = nullptr;
	Button *btn_mode_copy = nullptr;
	Button *btn_mode_move = nullptr;
	Label *status_label = nullptr;
	HBoxContainer *panel_row = nullptr;

	PopupMenu *context_menu = nullptr;
	ConfirmationDialog *confirm_dialog = nullptr;
	AcceptDialog *input_dialog = nullptr;
	AcceptDialog *info_dialog = nullptr;
	Label *info_label = nullptr;
	LineEdit *input_edit = nullptr;

	Vector<String> clipboard;
	bool clipboard_cut = false;
	bool drag_move_mode = false;

	PendingOp pending_op;
	InputKind input_kind = InputKind::NONE;
	McpFilePanel *context_panel = nullptr;
	Vector<String> context_paths;
	bool context_is_item = false;
	String input_source_path;
	String input_target_dir;
	McpFilePanel *input_panel = nullptr;

	Vector<String> shortcuts;
	bool ui_built = false;
	bool applying_theme_background = false;
	bool hot_reload_queued = false;

	void _build_ui();
	void _update_controls();
	void _apply_theme_background();
	void _apply_button_icons();
	McpFilePanel *_other_panel(McpFilePanel *p_panel) const;
	void _set_active_panel(McpFilePanel *p_panel);
	void _refresh_panels();

	// Panel callbacks.
	void _on_panel_activated(McpFilePanel *p_panel);
	void _on_row_activated(McpFilePanel *p_panel, int p_row, bool p_on_icon);
	void _on_context_requested(McpFilePanel *p_panel, int p_row, const Vector2 &p_screen_pos);
	bool _on_list_keyboard(McpFileList *p_list, const Ref<InputEventKey> &p_key);
	void _show_context_menu(McpFilePanel *p_panel, int p_row, const Vector2 &p_screen_pos);
	void _on_context_id_pressed(int p_id);

	// Navigation controls.
	void _on_back_pressed();
	void _on_forward_pressed();
	void _on_up_pressed();
	void _on_new_pressed();
	void _on_sync_pressed();
	void _on_mode_copy_pressed();
	void _on_mode_move_pressed();
	void _set_status(const String &p_text);

	// Clipboard and item operations.
	Vector<String> _context_selection() const;
	void _open_path(McpFilePanel *p_panel, const String &p_path);
	void _open_selected(McpFilePanel *p_panel);
	String _fmt_size(uint64_t p_bytes) const;
	String _icon_for(const String &p_name, bool p_dir) const;
	bool _is_cut_path(const String &p_path) const;
	void _copy_selection_to_clipboard(bool p_cut);
	void _paste_into_active();
	void _rename_selected(McpFilePanel *p_panel);
	void _delete_selected(McpFilePanel *p_panel);
	void _mkdir_in_panel(McpFilePanel *p_panel);
	void _extract_path(const String &p_path);
	void _show_info(const Vector<String> &p_paths);
	void _copy_to_other_panel(McpFilePanel *p_panel);
	void _move_to_other_panel(McpFilePanel *p_panel);

	void _request_copy_move(const Vector<String> &p_sources, const String &p_dest_dir, bool p_copy, McpFilePanel *p_target, bool p_clear_clipboard = false);
	bool _can_drop_to_dir(const String &p_dir, const Variant &p_data) const;

	// Confirm/input dialogs.
	void _show_conflict_dialog(const PendingOp &p_op);
	void _on_confirm_pressed();
	void _on_input_confirmed();
	void _on_input_canceled();
	void _ask_rename_conflict(const String &p_src, const String &p_dst, McpFilePanel *p_panel);
	bool _path_exists(const String &p_path) const;

	// Low level operations.
	bool _copy_recursive(const String &p_from, const String &p_to, int &r_count);
	Error _copy_recursive_impl(const String &p_from, const String &p_to, int &r_count);
	Error _remove_recursive(const String &p_path);
	bool _move_entry(const String &p_from, const String &p_to);
	bool _copy_entry(const String &p_from, const String &p_to, int &r_count);
	void _execute_copy_move(const PendingOp &p_op, bool p_overwrite);
	void _execute_delete(const Vector<String> &p_sources);
	void _execute_rename(const String &p_from, const String &p_to);
	void _execute_mkdir(const String &p_dir, const String &p_name);
	void _do_extract_now(const String &p_path);
	void _do_extract_tar(const String &p_path, bool p_gzipped);
	void _do_extract_zip(const String &p_zip);
	String _unique_copy_name(const String &p_src, const String &p_dst_dir) const;
	String _join_path(const String &p_dir, const String &p_name) const;
	Vector<String> _collect_conflicts(const Vector<String> &p_sources, const String &p_dst_dir, bool p_copy) const;
	void _hot_reload_paths(const Vector<String> &p_paths);
	void _queue_hot_reload();
	void _run_hot_reload();
	bool _is_project_path(const String &p_path) const;

	// Drag/drop and preview.
	friend class McpFileList;
	friend class McpFilePanel;
	void _handle_drop(McpFilePanel *p_panel, const String &p_target_dir, const Variant &p_data);
	Control *_create_drag_preview(const Vector<String> &p_paths);
	void _clear_all_drag_previews();
	Color _theme_accent_color() const;
	Color _theme_text_color() const;

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	bool is_drag_move_mode() const { return drag_move_mode; }
	void open_dir(const String &p_dir);
	String get_current_dir() const;
	void initialize_project_dirs();
	McpFileManager();
};

class McpFileManagerPlugin : public EditorPlugin {
	GDCLASS(McpFileManagerPlugin, EditorPlugin);

	Window *win = nullptr;
	McpFileManager *fm = nullptr;

	void _open_manager();

public:
	void setup();
	static void open_file_manager() {
		for (int i = instances.size() - 1; i >= 0; i--) {
			McpFileManagerPlugin *plugin = instances[i];
			if (plugin && plugin->is_inside_tree()) {
				plugin->_open_manager();
				return;
			}
		}
		WARN_PRINT("File Manager: no active plugin instance found for Inspector button.");
	}
	McpFileManagerPlugin();
	~McpFileManagerPlugin();

protected:
	void unhandled_key_input(const Ref<InputEvent> &p_event) override;

private:
	static Vector<McpFileManagerPlugin *> instances;
};

#endif // TOOLS_ENABLED

#endif // FM_DOCK_H
