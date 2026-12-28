// SPDX-License-Identifier: MIT
#ifdef TOOLS_ENABLED

#include "sprite_editor.h"

#include "editor/editor_node.h"
#include "editor/editor_interface.h"
#include "editor/sprite_core.h"
#include "pixelart/PixelColor.h"
#include "pixelart/aseprite/AsepriteDocument.h"
#include "core/io/image.h"
#include "core/config/project_settings.h"
#include "core/string/ustring.h"
#include "scene/gui/file_dialog.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/separator.h"
#include "scene/resources/style_box_flat.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
namespace ase = jasperengine::editor::pixelart::aseprite;
namespace jpixel = jasperengine::pixelart;
namespace draw = jasperengine::editor::pixelart::draw;
using pixelart::PixelImage;
using pixelart::PixelProblem;
using pixelart::PixelRgba;

String fs_to_godot(const std::filesystem::path &p_path) {
	return String::utf8(p_path.generic_string().c_str());
}

std::filesystem::path godot_to_fs(const String &p_path) {
	const CharString utf8 = p_path.utf8();
	return std::filesystem::path(std::string(utf8.get_data(), utf8.length()));
}

String resolve_path(const String &p_path) {
	if (p_path.begins_with("res://") || p_path.begins_with("user://") || p_path.begins_with("/")) {
		return ProjectSettings::get_singleton()->globalize_path(p_path);
	}
	return ProjectSettings::get_singleton()->globalize_path("res://" + p_path);
}

nlohmann::json color_hex(const Color &p_color) {
	PixelRgba c{ static_cast<uint8_t>(p_color.get_r8()), static_cast<uint8_t>(p_color.get_g8()), static_cast<uint8_t>(p_color.get_b8()), static_cast<uint8_t>(p_color.get_a8()) };
	return jasper_tools::spriteHexColor(c);
}

int nearest_palette_index(const ase::Document &p_doc, const Color &p_color) {
	if (p_doc.palette.empty()) {
		return 0;
	}
	std::vector<jpixel::Rgba8> colors;
	colors.reserve(p_doc.palette.size());
	for (const ase::PaletteEntry &entry : p_doc.palette) {
		colors.push_back({ entry.color[0], entry.color[1], entry.color[2], entry.color[3] });
	}
	colors[std::min<size_t>(p_doc.transparentIndex, colors.size() - 1)].a = 0;
	jpixel::PaletteMatcher matcher(colors, jpixel::ColorMetric::OkLab);
	const jpixel::Rgba8 ink{ static_cast<uint8_t>(p_color.get_r8()), static_cast<uint8_t>(p_color.get_g8()), static_cast<uint8_t>(p_color.get_b8()), 255 };
	const int index = matcher.nearestUncached(ink).first;
	return std::max(0, index);
}
} // namespace

// ----------------------------------------------------------------- Canvas

void JasperSpriteCanvas::_notification(int p_what) {
	if (p_what == NOTIFICATION_RESIZED) {
		queue_redraw();
	} else if (p_what == NOTIFICATION_DRAW) {
		_draw_canvas();
	}
}

void JasperSpriteCanvas::set_pixels(const PixelImage &p_image) {
	tex_w = p_image.width();
	tex_h = p_image.height();
	if (p_image.empty()) {
		texture.unref();
		queue_redraw();
		return;
	}
	Vector<uint8_t> pixels;
	pixels.resize(static_cast<int>(p_image.pixels().size()));
	std::memcpy(pixels.ptrw(), p_image.pixels().data(), p_image.pixels().size());
	Ref<Image> image = Image::create_from_data(p_image.width(), p_image.height(), false, Image::FORMAT_RGBA8, pixels);
	texture = ImageTexture::create_from_image(image);
	queue_redraw();
}

void JasperSpriteCanvas::refresh() {
	if (!editor) {
		return;
	}
	int w = 0;
	int h = 0;
	Ref<ImageTexture> tex = editor->render_texture(w, h);
	texture = tex;
	tex_w = w;
	tex_h = h;
	const float zoom = std::max(1.0f, editor->get_zoom());
	set_custom_minimum_size(Vector2(w * zoom + 32.0f, h * zoom + 32.0f));
	queue_redraw();
}

void JasperSpriteCanvas::_draw_canvas() {
	draw_rect(Rect2(Vector2(), get_size()), Color(0.11f, 0.11f, 0.13f));
	if (!editor || texture.is_null() || tex_w <= 0 || tex_h <= 0) {
		return;
	}
	const float zoom = std::max(1.0f, editor->get_zoom());
	const Rect2 target(Vector2(16.0f, 16.0f), Vector2(tex_w * zoom, tex_h * zoom));
	draw_rect(target.grow(1.0f), Color(0.04f, 0.04f, 0.05f));
	texture->set_size_override(Vector2i(tex_w, tex_h));
	draw_texture_rect(texture, target, false);
	if (zoom >= 8.0f) {
		const Color grid_color(1, 1, 1, 0.12f);
		for (int x = 0; x <= tex_w; x++) {
			const float px = target.position.x + x * zoom;
			draw_line(Vector2(px, target.position.y), Vector2(px, target.get_end().y), grid_color, 1.0f);
		}
		for (int y = 0; y <= tex_h; y++) {
			const float py = target.position.y + y * zoom;
			draw_line(Vector2(target.position.x, py), Vector2(target.get_end().x, py), grid_color, 1.0f);
		}
	}
}

static bool canvas_point_to_pixel(JasperSpriteCanvas *p_canvas, const Vector2 &p_pos, float p_zoom, int &r_x, int &r_y) {
	const Vector2 local = (p_pos - Vector2(16.0f, 16.0f)) / std::max(1.0f, p_zoom);
	r_x = static_cast<int>(std::floor(local.x));
	r_y = static_cast<int>(std::floor(local.y));
	return r_x >= 0 && r_y >= 0;
}

void JasperSpriteCanvas::gui_input(const Ref<InputEvent> &p_event) {
	if (!editor) {
		return;
	}
	const float zoom = std::max(1.0f, editor->get_zoom());
	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid()) {
		if (mb->get_button_index() == MouseButton::WHEEL_UP && mb->is_pressed()) {
			editor->set_zoom_value(std::min(64.0f, zoom * 1.25f));
			accept_event();
			return;
		}
		if (mb->get_button_index() == MouseButton::WHEEL_DOWN && mb->is_pressed()) {
			editor->set_zoom_value(std::max(1.0f, zoom / 1.25f));
			accept_event();
			return;
		}
		if (mb->get_button_index() != MouseButton::LEFT) {
			return;
		}
		int x = 0;
		int y = 0;
		if (!canvas_point_to_pixel(this, mb->get_position(), zoom, x, y)) {
			painting = false;
			return;
		}
		if (mb->is_pressed()) {
			const int tool = editor->get_tool();
			if (tool == 3) {
				editor->pick_color_at(x, y);
				painting = false;
				accept_event();
				return;
			}
			painting = true;
			if (tool == 0 || tool == 1) {
				editor->apply_pixel_at(x, y, tool == 1, true);
			} else if (tool == 2) {
				editor->apply_bucket_at(x, y, true);
			}
			accept_event();
		} else {
			painting = false;
		}
		return;
	}
	Ref<InputEventMouseMotion> mm = p_event;
	if (mm.is_valid()) {
		if (!painting) {
			return;
		}
		int x = 0;
		int y = 0;
		if (!canvas_point_to_pixel(this, mm->get_position(), zoom, x, y)) {
			return;
		}
		const int tool = editor->get_tool();
		if (tool == 0 || tool == 1) {
			editor->apply_pixel_at(x, y, tool == 1, false);
		}
		accept_event();
	}
}

// ----------------------------------------------------------------- Editor

JasperSpriteEditor::JasperSpriteEditor() {
	set_title("Sprite Editor");
	set_ok_button_text("Tutup");
	set_size(Vector2i(1000, 700));
	set_min_size(Vector2i(640, 420));
	set_hide_on_ok(true);
	_build_ui();
	_refresh_ui();
}

void JasperSpriteEditor::open_path(const String &p_path) {
	_open_file(resolve_path(p_path));
}

void JasperSpriteEditor::_build_ui() {
	VBoxContainer *root = memnew(VBoxContainer);
	root->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	add_child(root);
	root->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	root->set_v_size_flags(Control::SIZE_EXPAND_FILL);

	HBoxContainer *toolbar = memnew(HBoxContainer);
	root->add_child(toolbar);
	Button *open_button = memnew(Button);
	open_button->set_text("Buka");
	open_button->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_open_pressed));
	toolbar->add_child(open_button);
	Button *new_button = memnew(Button);
	new_button->set_text("Baru");
	new_button->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_new_pressed));
	toolbar->add_child(new_button);
	Button *save_button = memnew(Button);
	save_button->set_text("Simpan");
	save_button->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_save_pressed));
	toolbar->add_child(save_button);
	Button *save_as_button = memnew(Button);
	save_as_button->set_text("Simpan Sebagai");
	save_as_button->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_save_as_pressed));
	toolbar->add_child(save_as_button);
	toolbar->add_child(memnew(VSeparator));
	Button *undo_button = memnew(Button);
	undo_button->set_text("Undo");
	undo_button->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_undo_pressed));
	toolbar->add_child(undo_button);
	Button *redo_button = memnew(Button);
	redo_button->set_text("Redo");
	redo_button->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_redo_pressed));
	toolbar->add_child(redo_button);
	toolbar->add_child(memnew(VSeparator));

	tool_option = memnew(OptionButton);
	tool_option->add_item("Pensil");
	tool_option->add_item("Penghapus");
	tool_option->add_item("Bucket");
	tool_option->add_item("Picker");
	tool_option->connect("item_selected", callable_mp(this, &JasperSpriteEditor::_on_tool_selected));
	toolbar->add_child(tool_option);

	color_button = memnew(ColorPickerButton);
	color_button->set_custom_minimum_size(Vector2(48, 0));
	color_button->set_pick_color(selected_color);
	color_button->connect("color_changed", callable_mp(this, &JasperSpriteEditor::_on_color_changed));
	toolbar->add_child(color_button);

	toolbar->add_child(memnew(VSeparator));
	layer_option = memnew(OptionButton);
	layer_option->set_custom_minimum_size(Vector2(140, 0));
	layer_option->connect("item_selected", callable_mp(this, &JasperSpriteEditor::_on_layer_selected));
	toolbar->add_child(layer_option);
	Button *add_layer = memnew(Button);
	add_layer->set_text("+Layer");
	add_layer->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_add_layer_pressed));
	toolbar->add_child(add_layer);
	frame_spin = memnew(SpinBox);
	frame_spin->set_min(1);
	frame_spin->set_max(1);
	frame_spin->set_value(1);
	frame_spin->connect("value_changed", callable_mp(this, &JasperSpriteEditor::_on_frame_changed));
	toolbar->add_child(frame_spin);
	Button *add_frame = memnew(Button);
	add_frame->set_text("+Frame");
	add_frame->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_add_frame_pressed));
	toolbar->add_child(add_frame);
	Button *zoom_in = memnew(Button);
	zoom_in->set_text("+");
	zoom_in->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_zoom_in_pressed));
	toolbar->add_child(zoom_in);
	Button *zoom_out = memnew(Button);
	zoom_out->set_text("-");
	zoom_out->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_zoom_out_pressed));
	toolbar->add_child(zoom_out);

	title_label = memnew(Label);
	title_label->set_text("Belum ada sprite");
	root->add_child(title_label);

	palette_row = memnew(HFlowContainer);
	palette_row->set_custom_minimum_size(Vector2(0, 28));
	root->add_child(palette_row);

	HBoxContainer *body = memnew(HBoxContainer);
	body->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	body->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	root->add_child(body);

	scroll = memnew(ScrollContainer);
	scroll->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	body->add_child(scroll);

	canvas = memnew(JasperSpriteCanvas);
	canvas->set_editor(this);
	canvas->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	canvas->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->add_child(canvas);

	status_label = memnew(Label);
	status_label->set_text("Siap");
	root->add_child(status_label);

	file_dialog = memnew(FileDialog);
	file_dialog->set_access(FileDialog::ACCESS_FILESYSTEM);
	file_dialog->set_current_dir(ProjectSettings::get_singleton()->globalize_path("res://"));
	file_dialog->connect("file_selected", callable_mp(this, &JasperSpriteEditor::_on_file_selected));
	add_child(file_dialog);

	new_dialog = memnew(ConfirmationDialog);
	new_dialog->set_title("Sprite Baru");
	VBoxContainer *new_box = memnew(VBoxContainer);
	new_dialog->add_child(new_box);
	Label *w_label = memnew(Label);
	w_label->set_text("Lebar");
	new_box->add_child(w_label);
	new_width = memnew(SpinBox);
	new_width->set_min(1);
	new_width->set_max(4096);
	new_width->set_value(32);
	new_box->add_child(new_width);
	Label *h_label = memnew(Label);
	h_label->set_text("Tinggi");
	new_box->add_child(h_label);
	new_height = memnew(SpinBox);
	new_height->set_min(1);
	new_height->set_max(4096);
	new_height->set_value(32);
	new_box->add_child(new_height);
	new_mode = memnew(OptionButton);
	new_mode->add_item("RGBA");
	new_mode->add_item("Indexed");
	new_mode->add_item("Grayscale");
	new_box->add_child(new_mode);
	new_dialog->connect("confirmed", callable_mp(this, &JasperSpriteEditor::_on_new_confirmed));
	add_child(new_dialog);
}

void JasperSpriteEditor::_set_status(const String &p_text) {
	if (status_label) {
		status_label->set_text(p_text);
	}
}

void JasperSpriteEditor::_mark_dirty() {
	dirty = true;
}

void JasperSpriteEditor::_refresh_ui() {
	updating_ui = true;
	if (!sprite.isPng()) {
		current_frame = CLAMP(current_frame, 0, MAX(0, sprite.doc.frameCount() - 1));
	}
	if (layer_option) {
		layer_option->clear();
		int select = 0;
		int n = 0;
		for (int i = 0; i < static_cast<int>(sprite.doc.layers.size()); i++) {
			const ase::Layer &layer = sprite.doc.layers[static_cast<size_t>(i)];
			if (layer.isGroup()) {
				continue;
			}
			layer_option->add_item(String::utf8(sprite.doc.layerPath(i).c_str()));
			layer_option->set_item_metadata(n, i);
			if (i == current_layer) {
				select = n;
			}
			n++;
		}
		if (n > 0) {
			layer_option->select(select);
			current_layer = int(layer_option->get_item_metadata(select));
		}
	}
	if (frame_spin) {
		frame_spin->set_max(MAX(1, sprite.doc.frameCount()));
		frame_spin->set_value(current_frame + 1);
	}
	if (title_label) {
		String title = "Tanpa judul";
		if (!current_path.is_empty()) {
			title = current_path;
		}
		if (dirty) {
			title += " *";
		}
		title_label->set_text(vformat("%s — %dx%d, mode %s, frame %d/%d, layer %d", title, sprite.doc.width, sprite.doc.height, String(ase::colorModeName(sprite.doc.mode)), current_frame + 1, MAX(1, sprite.doc.frameCount()), current_layer));
	}
	if (palette_row) {
		while (palette_row->get_child_count() > 0) {
			Node *child = palette_row->get_child(palette_row->get_child_count() - 1);
			palette_row->remove_child(child);
			child->queue_free();
		}
		const int limit = std::min<int>(static_cast<int>(sprite.doc.palette.size()), 64);
		for (int i = 0; i < limit; i++) {
			const ase::PaletteEntry &entry = sprite.doc.palette[static_cast<size_t>(i)];
			Color c(entry.color[0] / 255.0f, entry.color[1] / 255.0f, entry.color[2] / 255.0f, entry.color[3] / 255.0f);
			Button *swatch = memnew(Button);
			swatch->set_custom_minimum_size(Vector2(22, 22));
			swatch->set_tooltip_text(vformat("Indeks %d", i));
			Ref<StyleBoxFlat> style = memnew(StyleBoxFlat);
			style->set_bg_color(c);
			swatch->add_theme_style_override("normal", style);
			swatch->add_theme_style_override("hover", style);
			swatch->add_theme_style_override("pressed", style);
			swatch->connect("pressed", callable_mp(this, &JasperSpriteEditor::_on_color_changed).bind(c));
			palette_row->add_child(swatch);
		}
	}
	updating_ui = false;
	_refresh_canvas();
}

void JasperSpriteEditor::_refresh_canvas() {
	if (canvas) {
		canvas->refresh();
	}
}

Ref<ImageTexture> JasperSpriteEditor::render_texture(int &r_width, int &r_height) {
	if (sprite.doc.frameCount() <= 0) {
		r_width = r_height = 0;
		return Ref<ImageTexture>();
	}
	const int frame = CLAMP(current_frame, 0, sprite.doc.frameCount() - 1);
	PixelImage image = ase::renderFrame(sprite.doc, frame);
	r_width = image.width();
	r_height = image.height();
	if (image.empty()) {
		return Ref<ImageTexture>();
	}
	Vector<uint8_t> pixels;
	pixels.resize(static_cast<int>(image.pixels().size()));
	std::memcpy(pixels.ptrw(), image.pixels().data(), image.pixels().size());
	Ref<Image> img = Image::create_from_data(image.width(), image.height(), false, Image::FORMAT_RGBA8, pixels);
	return ImageTexture::create_from_image(img);
}

float JasperSpriteEditor::get_image_scale() const {
	return zoom;
}

void JasperSpriteEditor::set_zoom_value(float p_zoom) {
	zoom = CLAMP(p_zoom, 1.0f, 64.0f);
	_refresh_canvas();
}

void JasperSpriteEditor::refresh_canvas() {
	_refresh_canvas();
}

void JasperSpriteEditor::_push_undo() {
	undo_stack.push_back(sprite);
	if (undo_stack.size() > 32) {
		undo_stack.erase(undo_stack.begin());
	}
	redo_stack.clear();
}

void JasperSpriteEditor::_apply_request(const nlohmann::json &p_request, bool p_snapshot) {
	if (p_snapshot) {
		_push_undo();
	}
	draw::EditResult result;
	PixelProblem problem;
	int op_index = -1;
	if (!jasper_tools::spriteApplyOps(sprite, p_request, result, problem, op_index)) {
		_set_status(String(problem.kind.c_str()) + ": " + String(problem.message.c_str()));
		return;
	}
	_mark_dirty();
	_refresh_ui();
	_set_status(vformat("Diterapkan: %d piksel", result.pixels));
}

void JasperSpriteEditor::_apply_op(const nlohmann::json &p_op, bool p_snapshot) {
	nlohmann::json request = nlohmann::json::object();
	request["ops"] = nlohmann::json::array({ p_op });
	request["frame"] = current_frame + 1;
	request["layer"] = current_layer;
	_apply_request(request, p_snapshot);
}

void JasperSpriteEditor::apply_pixel_at(int p_x, int p_y, bool p_erase, bool p_snapshot) {
	if (sprite.doc.frameCount() <= 0) {
		return;
	}
	nlohmann::json op = { { "op", "pixel" }, { "points", { { p_x, p_y } } } };
	if (sprite.indexed()) {
		if (p_erase) {
			op["color"] = sprite.doc.transparentIndex;
		} else {
			op["color"] = nearest_palette_index(sprite.doc, selected_color);
		}
	} else if (p_erase) {
		op["color"] = "transparent";
	} else {
		op["color"] = color_hex(selected_color);
	}
	_apply_op(op, p_snapshot);
}

void JasperSpriteEditor::apply_bucket_at(int p_x, int p_y, bool p_snapshot) {
	nlohmann::json op = { { "op", "fill" }, { "at", { p_x, p_y } }, { "contiguous", true }, { "tolerance", 0 } };
	if (sprite.indexed()) {
		op["color"] = nearest_palette_index(sprite.doc, selected_color);
	} else {
		op["color"] = color_hex(selected_color);
	}
	_apply_op(op, p_snapshot);
}

void JasperSpriteEditor::pick_color_at(int p_x, int p_y) {
	if (current_frame < 0 || current_frame >= sprite.doc.frameCount()) {
		return;
	}
	const PixelImage image = ase::renderFrame(sprite.doc, current_frame);
	if (p_x < 0 || p_y < 0 || p_x >= image.width() || p_y >= image.height()) {
		return;
	}
	const PixelRgba c = image.at(p_x, p_y);
	selected_color = Color(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f);
	if (color_button) {
		color_button->set_pick_color(selected_color);
	}
	_set_status(vformat("Warna: #%02x%02x%02x%02x", c[0], c[1], c[2], c[3]));
}

void JasperSpriteEditor::begin_stroke() {
}

void JasperSpriteEditor::end_stroke() {
}

void JasperSpriteEditor::_open_file(const String &p_path) {
	const std::filesystem::path fs = godot_to_fs(p_path);
	PixelProblem problem;
	draw::SpriteDoc loaded;
	if (!jasper_tools::spriteRead(fs, loaded, problem)) {
		_set_status(String(problem.kind.c_str()) + ": " + String(problem.message.c_str()));
		return;
	}
	sprite = std::move(loaded);
	current_path = p_path;
	current_frame = 0;
	current_layer = 0;
	dirty = false;
	undo_stack.clear();
	redo_stack.clear();
	_set_status("Dibuka: " + p_path);
	_refresh_ui();
}

void JasperSpriteEditor::_save_file(const String &p_path) {
	String target = p_path;
	if (target.get_extension().is_empty()) {
		target += ".aseprite";
	}
	PixelProblem problem;
	if (!jasper_tools::spriteWrite(godot_to_fs(resolve_path(target)), sprite, problem)) {
		_set_status(String(problem.kind.c_str()) + ": " + String(problem.message.c_str()));
		return;
	}
	current_path = target;
	dirty = false;
	_set_status("Disimpan: " + target);
	_refresh_ui();
}

void JasperSpriteEditor::_new_sprite(int p_width, int p_height, const std::string &p_mode) {
	draw::SpriteDoc created;
	created.kind = draw::SpriteKind::Aseprite;
	created.doc.width = p_width;
	created.doc.height = p_height;
	created.doc.frameDurations = { 100 };
	if (p_mode == "indexed") {
		created.doc.mode = ase::ColorMode::Indexed;
		created.doc.palette.resize(256);
		created.doc.transparentIndex = 0;
	} else if (p_mode == "grayscale") {
		created.doc.mode = ase::ColorMode::Grayscale;
	} else {
		created.doc.mode = ase::ColorMode::Rgba;
	}
	ase::Layer layer;
	layer.name = "Layer 1";
	layer.flags = ase::kLayerVisible | ase::kLayerEditable | ase::kLayerBackground;
	created.doc.layers.push_back(layer);
	sprite = std::move(created);
	current_path = "res://untitled.aseprite";
	current_frame = 0;
	current_layer = 0;
	dirty = true;
	undo_stack.clear();
	redo_stack.clear();
	_refresh_ui();
	_set_status("Sprite baru; gunakan Simpan Sebagai");
}

void JasperSpriteEditor::_on_open_pressed() {
	file_dialog_mode = 0;
	file_dialog->set_file_mode(FileDialog::FILE_MODE_OPEN_FILE);
	file_dialog->popup_centered_ratio(0.8);
}

void JasperSpriteEditor::_on_save_pressed() {
	if (current_path.is_empty()) {
		_on_save_as_pressed();
		return;
	}
	_save_file(current_path);
}

void JasperSpriteEditor::_on_save_as_pressed() {
	file_dialog_mode = 1;
	file_dialog->set_file_mode(FileDialog::FILE_MODE_SAVE_FILE);
	file_dialog->popup_centered_ratio(0.8);
}

void JasperSpriteEditor::_on_new_pressed() {
	new_dialog->popup_centered();
}

void JasperSpriteEditor::_on_undo_pressed() {
	if (undo_stack.empty()) {
		return;
	}
	redo_stack.push_back(sprite);
	sprite = undo_stack.back();
	undo_stack.pop_back();
	dirty = true;
	_refresh_ui();
	_set_status("Undo");
}

void JasperSpriteEditor::_on_redo_pressed() {
	if (redo_stack.empty()) {
		return;
	}
	undo_stack.push_back(sprite);
	sprite = redo_stack.back();
	redo_stack.pop_back();
	dirty = true;
	_refresh_ui();
	_set_status("Redo");
}

void JasperSpriteEditor::_on_layer_selected(int p_index) {
	if (updating_ui) {
		return;
	}
	current_layer = int(layer_option->get_item_metadata(p_index));
	_refresh_ui();
}

void JasperSpriteEditor::_on_frame_changed(double p_value) {
	if (updating_ui) {
		return;
	}
	current_frame = CLAMP(static_cast<int>(p_value) - 1, 0, MAX(0, sprite.doc.frameCount() - 1));
	_refresh_ui();
}

void JasperSpriteEditor::_on_color_changed(const Color &p_color) {
	selected_color = p_color;
	if (color_button && color_button->get_pick_color() != p_color) {
		color_button->set_pick_color(p_color);
	}
}

void JasperSpriteEditor::_on_tool_selected(int p_index) {
	tool = p_index;
}

void JasperSpriteEditor::_on_add_frame_pressed() {
	nlohmann::json op = { { "op", "frame" }, { "action", "add" }, { "at", current_frame + 2 }, { "count", 1 }, { "copy", false } };
	_apply_op(op, true);
	current_frame = MIN(current_frame + 1, MAX(0, sprite.doc.frameCount() - 1));
	_refresh_ui();
}

void JasperSpriteEditor::_on_add_layer_pressed() {
	std::string name = "Layer " + std::to_string(sprite.doc.layers.size() + 1);
	nlohmann::json op = { { "op", "layer" }, { "action", "add" }, { "name", name } };
	_apply_op(op, true);
}

void JasperSpriteEditor::_on_zoom_in_pressed() {
	zoom = std::min(64.0f, zoom * 1.25f);
	_refresh_canvas();
}

void JasperSpriteEditor::_on_zoom_out_pressed() {
	zoom = std::max(1.0f, zoom / 1.25f);
	_refresh_canvas();
}

void JasperSpriteEditor::_on_file_selected(const String &p_path) {
	if (file_dialog_mode == 0) {
		_open_file(p_path);
	} else {
		_save_file(p_path);
	}
}

void JasperSpriteEditor::_on_new_confirmed() {
	const int w = static_cast<int>(new_width->get_value());
	const int h = static_cast<int>(new_height->get_value());
	const std::string modes[] = { "rgba", "indexed", "grayscale" };
	_new_sprite(w, h, modes[CLAMP(new_mode->get_selected(), 0, 2)]);
}

void JasperSpriteEditor::_on_window_close_requested() {
	hide();
}

void JasperSpriteEditor::_notification(int p_what) {
	if (p_what == NOTIFICATION_WM_CLOSE_REQUEST) {
		hide();
	}
}

// ----------------------------------------------------------------- Plugin

JasperSpriteEditorPlugin::JasperSpriteEditorPlugin() {}

void JasperSpriteEditorPlugin::setup() {
	toolbar_button = memnew(Button);
	toolbar_button->set_text("Sprite");
	toolbar_button->set_focus_mode(Control::FOCUS_ACCESSIBILITY);
	toolbar_button->set_tooltip_text("Buka Sprite Editor");
	toolbar_button->connect("pressed", callable_mp(this, &JasperSpriteEditorPlugin::_toggle_editor));
	add_control_to_container(CONTAINER_TOOLBAR, toolbar_button);
	editor = memnew(JasperSpriteEditor);
	EditorNode::get_singleton()->add_child(editor);
}

void JasperSpriteEditorPlugin::_toggle_editor() {
	if (!editor) {
		return;
	}
	if (editor->is_visible()) {
		editor->hide();
	} else {
		editor->popup_centered_ratio(0.96);
	}
}

void JasperSpriteEditorPlugin::_notification(int p_what) {
	if (p_what == NOTIFICATION_EXIT_TREE) {
		if (toolbar_button) {
			remove_control_from_container(CONTAINER_TOOLBAR, toolbar_button);
			toolbar_button->queue_free();
			toolbar_button = nullptr;
		}
	}
}

#endif // TOOLS_ENABLED
