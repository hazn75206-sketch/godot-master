// SPDX-License-Identifier: MIT
#pragma once

#ifdef TOOLS_ENABLED

#include "core/object/object.h"
#include "core/object/callable_mp.h"
#include "core/input/input_event.h"
#include "core/input/input_enums.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"
#include "scene/gui/control.h"
#include "scene/gui/button.h"
#include "scene/gui/color_picker.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/label.h"
#include "scene/gui/flow_container.h"
#include "scene/main/window.h"
#include "scene/resources/image_texture.h"

#include "draw/SpriteDoc.h"

#include "json.hpp"

#include <string>
#include <vector>

namespace pixelart = jasperengine::editor::pixelart;

class JasperSpriteEditor;

class JasperSpriteCanvas : public Control {
	GDCLASS(JasperSpriteCanvas, Control);

	JasperSpriteEditor *editor = nullptr;
	Ref<ImageTexture> texture;
	Ref<ImageTexture> checker_texture;
	int tex_w = 0;
	int tex_h = 0;
	bool painting = false;
	bool panning = false;
	bool fit_mode = true;
	bool fit_pending = true;
	bool has_view = false;
	float zoom = 8.0f;
	Vector2 view_origin;
	Vector2 pan_last;
	Vector2 last_viewport_size;

	void _ensure_checker_texture();
	void _update_texture(const pixelart::PixelImage &p_image);
	void _zoom_at(const Vector2 &p_pivot, float p_zoom);
	bool _screen_to_pixel(const Vector2 &p_screen, int &r_x, int &r_y) const;

protected:
	static void _bind_methods() {}
	void _notification(int p_what);
	void gui_input(const Ref<InputEvent> &p_event) override;
	void _draw_canvas();

public:
	JasperSpriteCanvas();
	void set_editor(JasperSpriteEditor *p_editor) { editor = p_editor; }
	void set_pixels(const pixelart::PixelImage &p_image);
	void refresh();
	void fit_to_view();
	float get_zoom() const { return zoom; }
	void set_zoom_value(float p_zoom);
	void zoom_by(float p_factor);
	Rect2 get_image_rect() const;
};

class JasperSpriteEditor : public AcceptDialog {
	GDCLASS(JasperSpriteEditor, AcceptDialog);

	pixelart::draw::SpriteDoc sprite;
	String current_path;
	int current_frame = 0;
	int current_layer = 0;
	int tool = 0;
	Color selected_color = Color(1, 1, 1, 1);
	bool dirty = false;
	bool updating_ui = false;

	std::vector<pixelart::draw::SpriteDoc> undo_stack;
	std::vector<pixelart::draw::SpriteDoc> redo_stack;

	JasperSpriteCanvas *canvas = nullptr;
	OptionButton *tool_option = nullptr;
	OptionButton *layer_option = nullptr;
	SpinBox *frame_spin = nullptr;
	ColorPickerButton *color_button = nullptr;
	Label *status_label = nullptr;
	Label *title_label = nullptr;
	HFlowContainer *palette_row = nullptr;
	FileDialog *file_dialog = nullptr;
	ConfirmationDialog *new_dialog = nullptr;
	SpinBox *new_width = nullptr;
	SpinBox *new_height = nullptr;
	OptionButton *new_mode = nullptr;
	int file_dialog_mode = 0;

	void _build_ui();
	void _refresh_ui();
	void _refresh_canvas();
	void _set_status(const String &p_text);
	void _mark_dirty();
	void _push_undo();
	void _apply_request(const nlohmann::json &p_request, bool p_snapshot);
	void _apply_op(const nlohmann::json &p_op, bool p_snapshot);
	void _open_file(const String &p_path);
	void _save_file(const String &p_path);
	void _new_sprite(int p_width, int p_height, const std::string &p_mode);

	void _on_open_pressed();
	void _on_save_pressed();
	void _on_save_as_pressed();
	void _on_new_pressed();
	void _on_undo_pressed();
	void _on_redo_pressed();
	void _on_layer_selected(int p_index);
	void _on_frame_changed(double p_value);
	void _on_color_changed(const Color &p_color);
	void _on_tool_selected(int p_index);
	void _on_add_frame_pressed();
	void _on_add_layer_pressed();
	void _on_zoom_in_pressed();
	void _on_zoom_out_pressed();
	void _on_fit_to_view_pressed();
	void _on_file_selected(const String &p_path);
	void _on_new_confirmed();
	void _on_window_close_requested();

protected:
	static void _bind_methods() {}
	void _notification(int p_what);

public:
	JasperSpriteEditor();
	void open_path(const String &p_path);

	Ref<ImageTexture> render_texture(int &r_width, int &r_height);
	void apply_pixel_at(int p_x, int p_y, bool p_erase, bool p_snapshot);
	void apply_bucket_at(int p_x, int p_y, bool p_snapshot);
	void pick_color_at(int p_x, int p_y);
	int get_frame() const { return current_frame; }
	int get_layer() const { return current_layer; }
	int get_tool() const { return tool; }
	float get_zoom() const { return canvas ? canvas->get_zoom() : 1.0f; }
	float get_image_scale() const;
	void set_zoom_value(float p_zoom);
	void refresh_canvas();
	void fit_view();
	void begin_stroke();
	void end_stroke();
};

class JasperSpriteEditorPlugin : public EditorPlugin {
	GDCLASS(JasperSpriteEditorPlugin, EditorPlugin);

	JasperSpriteEditor *editor = nullptr;
	Button *toolbar_button = nullptr;

	void _toggle_editor();

protected:
	static void _bind_methods() {}
	void _notification(int p_what);

public:
	JasperSpriteEditorPlugin();
	void setup();
};

#endif // TOOLS_ENABLED
