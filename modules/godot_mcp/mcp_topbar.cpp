#include "mcp_topbar.h"

#ifdef TOOLS_ENABLED

#include "core/io/image.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/message_queue.h"
#include "editor/editor_main_screen.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "editor/gui/editor_title_bar.h"
#include "editor/settings/editor_settings.h"
#include "editor/settings/editor_settings_dialog.h"
#include "editor/themes/editor_scale.h"
#include "mcp_server.h"
#include "mcp_tools.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/popup.h"
#include "scene/gui/rich_text_label.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/separator.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/texture_rect.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/theme.h"
#include "servers/display/display_server.h"

static Color _editor_theme_color(const StringName &p_name, const Color &p_fallback) {
	EditorNode *editor = EditorNode::get_singleton();
	Ref<Theme> theme = editor ? editor->get_editor_theme() : Ref<Theme>();
	if (theme.is_valid() && theme->has_color(p_name, SNAME("Editor"))) {
		return theme->get_color(p_name, SNAME("Editor"));
	}
	return p_fallback;
}

static Label *_make_section_label(Control *p_owner, const String &p_text) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	Ref<Font> bold = p_owner->get_theme_font(SNAME("bold"), EditorStringName(EditorFonts));
	if (bold.is_valid()) {
		label->add_theme_font_override("font", bold);
	}
	int font_size = p_owner->get_theme_font_size(SNAME("bold_size"), EditorStringName(EditorFonts));
	if (font_size > 0) {
		label->add_theme_font_size_override("font_size", font_size);
	}
	return label;
}

static Label *_make_field_label(const String &p_text) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	return label;
}

Variant McpTopBarPlugin::_get_setting(const String &p_key, const Variant &p_default) const {
	EditorSettings *es = EditorSettings::get_singleton();
	if (es && es->has_setting(p_key)) {
		return es->get_setting(p_key);
	}
	return p_default;
}

void McpTopBarPlugin::_set_setting(const String &p_key, const Variant &p_value) {
	EditorSettings *es = EditorSettings::get_singleton();
	if (es) {
		es->set_setting(p_key, p_value);
	}
}

Ref<Texture2D> McpTopBarPlugin::_make_dot_texture(const Color &p_color) const {
	const int size = MAX(8, int(12 * EDSCALE));
	Ref<Image> image = Image::create_empty(size, size, false, Image::FORMAT_RGBA8);
	image->fill(Color(0, 0, 0, 0));
	const float center = size * 0.5f;
	const float radius = center - 1.0f;
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++) {
			const float distance = Vector2(x + 0.5f, y + 0.5f).distance_to(Vector2(center, center));
			const float alpha = CLAMP(radius - distance + 0.5f, 0.0f, 1.0f);
			if (alpha > 0.0f) {
				image->set_pixel(x, y, Color(p_color.r, p_color.g, p_color.b, alpha));
			}
		}
	}
	return ImageTexture::create_from_image(image);
}

void McpTopBarPlugin::_refresh_theme_colors(bool p_force) {
	const Color success = _editor_theme_color(SNAME("success_color"), Color(0.37f, 0.85f, 0.55f));
	const Color error = _editor_theme_color(SNAME("error_color"), Color(0.95f, 0.42f, 0.42f));
	const Color warning = _editor_theme_color(SNAME("warning_color"), Color(0.95f, 0.75f, 0.35f));
	const Color font = _editor_theme_color(SNAME("font_color"), Color(0.85f, 0.85f, 0.85f));
	Color muted = font;
	muted.a *= 0.65f;
	if (!p_force && success == color_success && error == color_error && warning == color_warning && muted == color_muted) {
		return;
	}
	color_success = success;
	color_error = error;
	color_warning = warning;
	color_muted = muted;
	status_on_texture = _make_dot_texture(color_success);
	status_off_texture = _make_dot_texture(color_muted);
	status_error_texture = _make_dot_texture(color_error);
}

void McpTopBarPlugin::_update_button() {
	if (!button) {
		return;
	}
	_refresh_theme_colors();
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		button->set_button_icon(status_off_texture);
		button->set_tooltip_text(TTRC("MCP tidak tersedia."));
		button->set_accessibility_name(TTRC("MCP — Tidak tersedia"));
		return;
	}
	const bool running = server->is_running();
	const String error = server->get_last_error();
	const String state = running ? TTRC("Berjalan") : (!error.is_empty() ? TTRC("Error") : TTRC("Berhenti"));
	button->set_button_icon(running ? status_on_texture : (!error.is_empty() ? status_error_texture : status_off_texture));
	button->set_tooltip_text(vformat("MCP — %s", state));
	button->set_accessibility_name(vformat("MCP — %s", state));
	if (popup && popup->is_visible()) {
		_update_status();
		_update_log();
	}
}

void McpTopBarPlugin::_update_status() {
	_refresh_theme_colors();
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		if (state_dot) {
			state_dot->set_texture(status_off_texture);
		}
		if (status_label) {
			status_label->set_text(TTRC("Tidak tersedia"));
			status_label->add_theme_color_override("font_color", color_error);
		}
		if (detail_label) {
			detail_label->set_text(TTRC("Server MCP tidak tersedia di build ini."));
			detail_label->add_theme_color_override("font_color", color_muted);
		}
		if (toggle_button) {
			toggle_button->set_disabled(true);
			toggle_button->set_text(TTRC("Tidak tersedia"));
		}
		return;
	}

	const bool running = server->is_running();
	const String error = server->get_last_error();
	const bool failed = !running && !error.is_empty();
	const String state = running ? TTRC("Berjalan") : (failed ? TTRC("Gagal berjalan") : TTRC("Berhenti"));
	const Color state_color = running ? color_success : (failed ? color_error : color_muted);

	if (state_dot) {
		state_dot->set_texture(running ? status_on_texture : (failed ? status_error_texture : status_off_texture));
	}
	if (status_label) {
		status_label->set_text(state);
		status_label->add_theme_color_override("font_color", state_color);
	}
	if (detail_label) {
		String detail;
		if (running) {
			detail = TTRC("Server menerima koneksi MCP.");
		} else if (failed) {
			detail = error;
		} else {
			detail = TTRC("Server MCP tidak aktif.");
		}
		detail_label->set_text(detail);
		detail_label->add_theme_color_override("font_color", failed ? color_error : color_muted);
	}
	if (url_value) {
		const String url = server->get_public_mcp_url();
		url_value->set_text(url);
		url_value->set_tooltip_text(url);
	}
	if (scope_label) {
		scope_label->set_text(server->get_bind_mode() == 1 ? TTRC("Bind: Localhost") : TTRC("Bind: LAN"));
	}
	if (token_state_label) {
		const bool has_token = !server->get_token().is_empty();
		token_state_label->set_text(has_token ? TTRC("Token: aktif") : TTRC("Token: kosong — relay permanen tanpa token"));
		token_state_label->add_theme_color_override("font_color", has_token ? color_muted : color_warning);
	}
	if (toggle_button) {
		toggle_button->set_disabled(false);
		toggle_button->set_text(running ? TTRC("Hentikan server") : (failed ? TTRC("Coba lagi") : TTRC("Jalankan server")));
	}
}

void McpTopBarPlugin::_update_log() {
	if (!log_view) {
		return;
	}
	const Array lines = mcp_log_tail(40, true);
	String text;
	for (int i = 0; i < lines.size(); i++) {
		const Dictionary line = lines[i];
		if (!text.is_empty()) {
			text += "\n";
		}
		text += String(line.get("text", String()));
	}
	if (text == last_log_text && !log_view->get_text().is_empty()) {
		return;
	}
	last_log_text = text;
	log_view->set_text(text.is_empty() ? TTRC("Belum ada aktivitas MCP.") : text);
}

void McpTopBarPlugin::_refresh_fields() {
	updating = true;
	if (transport_option) {
		transport_option->select(CLAMP(int(_get_setting("network/mcp/transport", 0)), 0, transport_option->get_item_count() - 1));
	}
	if (bind_option) {
		bind_option->select(CLAMP(int(_get_setting("network/mcp/bind_mode", 0)), 0, bind_option->get_item_count() - 1));
	}
	if (log_option) {
		log_option->select(CLAMP(int(_get_setting("network/mcp/log_level", 2)), 0, log_option->get_item_count() - 1));
	}
	if (port_spin) {
		port_spin->set_value(int(_get_setting("network/mcp/port", 8766)));
	}
	if (token_edit) {
		token_edit->set_text(String(_get_setting("network/mcp/token", String())));
	}
	if (relay_edit) {
		relay_edit->set_text(String(_get_setting("network/mcp/relay_url", "https://godot-mcp-relay.vercel.app")));
	}
	if (code_edit) {
		code_edit->set_text(String(_get_setting("network/mcp/connect_code", String())));
	}
	if (tunnel_check) {
		tunnel_check->set_pressed_no_signal(bool(_get_setting("network/mcp/public_tunnel", false)));
	}
	updating = false;
}

void McpTopBarPlugin::_apply_fields() {
	if (updating) {
		return;
	}
	if (transport_option) {
		_set_setting("network/mcp/transport", transport_option->get_selected());
	}
	if (bind_option) {
		_set_setting("network/mcp/bind_mode", bind_option->get_selected());
	}
	if (log_option) {
		_set_setting("network/mcp/log_level", log_option->get_selected());
	}
	if (port_spin) {
		_set_setting("network/mcp/port", int(port_spin->get_value()));
	}
	if (token_edit) {
		_set_setting("network/mcp/token", token_edit->get_text().strip_edges());
	}
	if (relay_edit) {
		_set_setting("network/mcp/relay_url", relay_edit->get_text().strip_edges());
	}
	if (code_edit) {
		_set_setting("network/mcp/connect_code", code_edit->get_text().strip_edges());
	}
	if (tunnel_check) {
		_set_setting("network/mcp/public_tunnel", tunnel_check->is_pressed());
	}
	EditorSettings *es = EditorSettings::get_singleton();
	if (es) {
		es->save();
	}
	McpServer *server = McpServer::get_singleton();
	if (server) {
		server->apply_config();
	}
	_update_button();
	_update_status();
	_update_log();
}

void McpTopBarPlugin::_on_toggle_pressed() {
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		return;
	}
	if (server->is_running()) {
		server->set_enabled(false);
	} else {
		server->set_enabled(true);
	}
	_refresh_fields();
	_update_button();
	_update_status();
	_update_log();
}

void McpTopBarPlugin::_on_copy_pressed() {
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		return;
	}
	DisplayServer::get_singleton()->clipboard_set(server->get_public_mcp_url());
	if (copy_button) {
		copy_button->set_text(TTRC("Tersalin"));
	}
}

void McpTopBarPlugin::_on_apply_pressed() {
	_apply_fields();
	if (apply_button) {
		apply_button->set_text(TTRC("Diterapkan"));
	}
}

void McpTopBarPlugin::_on_open_settings_pressed() {
	EditorSettingsDialog *dialog = EditorSettingsDialog::get_singleton();
	if (dialog) {
		dialog->popup_edit_settings();
		dialog->set_current_section("network/mcp");
	}
	if (popup) {
		popup->hide();
	}
}

void McpTopBarPlugin::_on_clear_token_pressed() {
	_clear_token();
}

void McpTopBarPlugin::_clear_token() {
	if (token_edit) {
		token_edit->set_text(String());
	}
	_apply_fields();
	_refresh_fields();
	mcp_log_append("[MCP] Bearer token dikosongkan. Relay tetap berjalan tanpa Authorization.", false, false);
	_update_button();
	_update_status();
	_update_log();
}

void McpTopBarPlugin::_on_tunnel_toggled(bool) {
	if (updating) {
		return;
	}
	_apply_fields();
	_refresh_fields();
}

void McpTopBarPlugin::_on_option_changed(int p_index) {
	if (!updating) {
		_apply_fields();
	}
}

void McpTopBarPlugin::_on_port_changed(double p_value) {
	if (!updating) {
		_apply_fields();
	}
}

void McpTopBarPlugin::_setup() {
	if (button || !EditorNode::get_singleton()) {
		return;
	}

	_refresh_theme_colors(true);

	button = memnew(Button);
	button->set_name("McpTopBarButton");
	button->set_text("MCP");
	button->set_theme_type_variation("MainScreenButton");
	button->set_focus_mode(Control::FOCUS_ACCESSIBILITY);
	button->set_icon_alignment(HORIZONTAL_ALIGNMENT_LEFT);
	button->set_expand_icon(false);
	button->set_button_icon(status_off_texture);
	button->set_tooltip_text(TTRC("Menu MCP."));
	button->set_auto_translate_mode(AUTO_TRANSLATE_MODE_DISABLED);
	button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_open_popup));
	add_control_to_container(CONTAINER_TOOLBAR, button);

	EditorTitleBar *title_bar = EditorNode::get_title_bar();
	EditorMainScreen *main_screen = EditorNode::get_editor_main_screen();
	if (title_bar && main_screen && main_screen->get_internal_container()->get_parent() == title_bar) {
		HBoxContainer *workspace_tabs = main_screen->get_internal_container();
		title_bar->move_child(button, workspace_tabs->get_index());
		button_spacer = memnew(Control);
		button_spacer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
		button_spacer->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		title_bar->add_child(button_spacer);
		title_bar->move_child(button_spacer, button->get_index() + 1);
	}

	_setup_popup();
	set_process(true);
	_update_button();
}

void McpTopBarPlugin::_setup_popup() {
	popup = memnew(PopupPanel);
	popup->set_name("McpTopBarPopup");
	add_child(popup);

	MarginContainer *outer_margin = memnew(MarginContainer);
	const int outer_padding = int(14 * EDSCALE);
	outer_margin->add_theme_constant_override("margin_left", outer_padding);
	outer_margin->add_theme_constant_override("margin_top", outer_padding);
	outer_margin->add_theme_constant_override("margin_right", outer_padding);
	outer_margin->add_theme_constant_override("margin_bottom", outer_padding);
	popup->add_child(outer_margin);

	popup_scroll = memnew(ScrollContainer);
	popup_scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	popup_scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	popup_scroll->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	popup_scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	outer_margin->add_child(popup_scroll);

	popup_content = memnew(VBoxContainer);
	popup_content->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	popup_content->add_theme_constant_override("separation", int(10 * EDSCALE));
	popup_scroll->add_child(popup_content);

	PanelContainer *status_panel = memnew(PanelContainer);
	VBoxContainer *status_box = memnew(VBoxContainer);
	status_box->add_theme_constant_override("separation", int(6 * EDSCALE));
	status_panel->add_child(status_box);
	HBoxContainer *status_row = memnew(HBoxContainer);
	status_row->add_theme_constant_override("separation", int(10 * EDSCALE));
	status_box->add_child(status_row);

	Ref<Texture2D> mcp_icon;
	if (button->has_theme_icon(SNAME("Mcp"), EditorStringName(EditorIcons))) {
		mcp_icon = button->get_theme_icon(SNAME("Mcp"), EditorStringName(EditorIcons));
	}
	if (mcp_icon.is_valid()) {
		TextureRect *header_icon = memnew(TextureRect);
		header_icon->set_texture(mcp_icon);
		header_icon->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
		header_icon->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_CENTERED);
		header_icon->set_custom_minimum_size(Size2(28, 28) * EDSCALE);
		status_row->add_child(header_icon);
	}

	VBoxContainer *header_text = memnew(VBoxContainer);
	header_text->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	header_text->add_theme_constant_override("separation", int(2 * EDSCALE));
	Label *title = memnew(Label);
	title->set_text(TTRC("MCP Server"));
	Ref<Font> bold = popup->get_theme_font(SNAME("bold"), EditorStringName(EditorFonts));
	if (bold.is_valid()) {
		title->add_theme_font_override("font", bold);
	}
	const int title_size = popup->get_theme_font_size(SNAME("bold_size"), EditorStringName(EditorFonts));
	title->add_theme_font_size_override("font_size", MAX(int(16 * EDSCALE), title_size));
	header_text->add_child(title);

	HBoxContainer *state_row = memnew(HBoxContainer);
	state_row->add_theme_constant_override("separation", int(6 * EDSCALE));
	state_dot = memnew(TextureRect);
	state_dot->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
	state_dot->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_CENTERED);
	state_dot->set_custom_minimum_size(Size2(16, 16) * EDSCALE);
	state_dot->set_texture(status_off_texture);
	state_row->add_child(state_dot);

	status_label = memnew(Label);
	status_label->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
	state_row->add_child(status_label);
	header_text->add_child(state_row);
	status_row->add_child(header_text);

	toggle_button = memnew(Button);
	toggle_button->set_custom_minimum_size(Size2(168, 38) * EDSCALE);
	toggle_button->set_focus_mode(Control::FOCUS_ALL);
	toggle_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_toggle_pressed));
	status_row->add_child(toggle_button);

	detail_label = memnew(Label);
	detail_label->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	detail_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	status_box->add_child(detail_label);
	popup_content->add_child(status_panel);

	tabs = memnew(TabContainer);
	tabs->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	tabs->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	tabs->set_custom_minimum_size(Size2(0, 300 * EDSCALE));
	popup_content->add_child(tabs);

	VBoxContainer *connect_page = memnew(VBoxContainer);
	connect_page->set_name("Koneksi");
	connect_page->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	connect_page->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	connect_page->add_theme_constant_override("separation", int(8 * EDSCALE));
	tabs->add_child(connect_page);
	tabs->set_tab_title(0, TTRC("Koneksi"));

	PanelContainer *endpoint_panel = memnew(PanelContainer);
	VBoxContainer *endpoint_box = memnew(VBoxContainer);
	endpoint_box->add_theme_constant_override("separation", int(6 * EDSCALE));
	endpoint_panel->add_child(endpoint_box);
	Label *endpoint_title = memnew(Label);
	endpoint_title->set_text(TTRC("Endpoint"));
	endpoint_box->add_child(endpoint_title);

	HBoxContainer *endpoint_row = memnew(HBoxContainer);
	endpoint_row->add_theme_constant_override("separation", int(8 * EDSCALE));
	url_value = memnew(RichTextLabel);
	url_value->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	url_value->set_fit_content(true);
	url_value->set_scroll_active(false);
	url_value->set_selection_enabled(true);
	url_value->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	url_value->set_use_bbcode(false);
	endpoint_row->add_child(url_value);

	copy_button = memnew(Button);
	copy_button->set_text(TTRC("Salin"));
	copy_button->set_tooltip_text(TTRC("Salin URL MCP."));
	copy_button->set_accessibility_name(TTRC("Salin URL MCP"));
	copy_button->set_custom_minimum_size(Size2(0, 40 * EDSCALE));
	Ref<Texture2D> copy_icon = popup->get_theme_icon(SNAME("ActionCopy"), EditorStringName(EditorIcons));
	if (copy_icon.is_valid()) {
		copy_button->set_button_icon(copy_icon);
	}
	copy_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_copy_pressed));
	endpoint_row->add_child(copy_button);
	endpoint_box->add_child(endpoint_row);

	scope_label = memnew(Label);
	endpoint_box->add_child(scope_label);
	token_state_label = memnew(Label);
	endpoint_box->add_child(token_state_label);
	connect_page->add_child(endpoint_panel);

	Control *connect_spacer = memnew(Control);
	connect_spacer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	connect_spacer->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	connect_page->add_child(connect_spacer);

	VBoxContainer *config_page = memnew(VBoxContainer);
	config_page->set_name("Konfigurasi");
	config_page->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	config_page->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	config_page->add_theme_constant_override("separation", int(8 * EDSCALE));
	tabs->add_child(config_page);
	tabs->set_tab_title(1, TTRC("Konfigurasi"));

	VBoxContainer *config_columns = memnew(VBoxContainer);
	config_columns->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	config_columns->add_theme_constant_override("separation", int(14 * EDSCALE));
	config_page->add_child(config_columns);

	VBoxContainer *server_column = memnew(VBoxContainer);
	server_column->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	server_column->add_theme_constant_override("separation", int(6 * EDSCALE));
	config_columns->add_child(server_column);
	server_column->add_child(_make_section_label(server_column, TTRC("Server")));

	GridContainer *server_grid = memnew(GridContainer);
	server_grid->set_columns(2);
	server_grid->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	server_grid->add_theme_constant_override("h_separation", int(10 * EDSCALE));
	server_grid->add_theme_constant_override("v_separation", int(8 * EDSCALE));
	server_column->add_child(server_grid);

	server_grid->add_child(_make_field_label(TTRC("Transport")));
	transport_option = memnew(OptionButton);
	transport_option->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	transport_option->set_fit_to_longest_item(false);
	transport_option->add_item(TTRC("Keduanya (HTTP + SSE)"));
	transport_option->add_item(TTRC("Hanya Streamable HTTP"));
	transport_option->add_item(TTRC("Hanya SSE"));
	transport_option->connect(SceneStringName(item_selected), callable_mp(this, &McpTopBarPlugin::_on_option_changed));
	server_grid->add_child(transport_option);

	server_grid->add_child(_make_field_label(TTRC("Bind")));
	bind_option = memnew(OptionButton);
	bind_option->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	bind_option->set_fit_to_longest_item(false);
	bind_option->add_item(TTRC("LAN (bisa diakses perangkat lain)"));
	bind_option->add_item(TTRC("Hanya Localhost"));
	bind_option->connect(SceneStringName(item_selected), callable_mp(this, &McpTopBarPlugin::_on_option_changed));
	server_grid->add_child(bind_option);

	server_grid->add_child(_make_field_label(TTRC("Port")));
	port_spin = memnew(SpinBox);
	port_spin->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	port_spin->set_min(1);
	port_spin->set_max(65535);
	port_spin->set_step(1);
	port_spin->connect(SceneStringName(value_changed), callable_mp(this, &McpTopBarPlugin::_on_port_changed));
	server_grid->add_child(port_spin);

	server_grid->add_child(_make_field_label(TTRC("Log")));
	log_option = memnew(OptionButton);
	log_option->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	log_option->set_fit_to_longest_item(false);
	log_option->add_item(TTRC("Diam"));
	log_option->add_item(TTRC("Hanya koneksi"));
	log_option->add_item(TTRC("Semua"));
	log_option->connect(SceneStringName(item_selected), callable_mp(this, &McpTopBarPlugin::_on_option_changed));
	server_grid->add_child(log_option);

	VBoxContainer *tunnel_column = memnew(VBoxContainer);
	tunnel_column->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	tunnel_column->add_theme_constant_override("separation", int(6 * EDSCALE));
	config_columns->add_child(tunnel_column);
	tunnel_column->add_child(_make_section_label(tunnel_column, TTRC("Tunnel & Auth")));

	tunnel_check = memnew(CheckBox);
	tunnel_check->set_text(TTRC("Tunnel publik + relay permanen"));
	tunnel_check->connect(SceneStringName(toggled), callable_mp(this, &McpTopBarPlugin::_on_tunnel_toggled));
	tunnel_column->add_child(tunnel_check);

	tunnel_column->add_child(_make_field_label(TTRC("Relay URL")));
	relay_edit = memnew(LineEdit);
	relay_edit->set_placeholder("https://godot-mcp-relay.vercel.app");
	tunnel_column->add_child(relay_edit);

	tunnel_column->add_child(_make_field_label(TTRC("Key relay (internal)")));
	code_edit = memnew(LineEdit);
	code_edit->set_editable(false);
	code_edit->set_tooltip_text(TTRC("Key internal relay permanen. Tidak perlu diubah."));
	code_edit->set_secret(true);
	code_edit->set_placeholder(TTRC("Key relay permanen"));
	tunnel_column->add_child(code_edit);

	tunnel_column->add_child(_make_field_label(TTRC("Bearer token")));
	HBoxContainer *token_row = memnew(HBoxContainer);
	token_row->add_theme_constant_override("separation", int(8 * EDSCALE));
	token_edit = memnew(LineEdit);
	token_edit->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	token_edit->set_secret(true);
	token_edit->set_placeholder(TTRC("Opsional"));
	token_row->add_child(token_edit);
	clear_token_button = memnew(Button);
	clear_token_button->set_text(TTRC("Kosongkan token"));
	clear_token_button->set_tooltip_text(TTRC("Kosongkan Bearer token. Tunnel publik tetap berjalan."));
	clear_token_button->set_accessibility_name(TTRC("Kosongkan Bearer token"));
	clear_token_button->set_custom_minimum_size(Size2(0, 36 * EDSCALE));
	clear_token_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_clear_token_pressed));
	token_row->add_child(clear_token_button);
	tunnel_column->add_child(token_row);

	Control *config_spacer = memnew(Control);
	config_spacer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	config_spacer->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	config_page->add_child(config_spacer);

	HBoxContainer *config_actions = memnew(HBoxContainer);
	config_actions->add_theme_constant_override("separation", int(8 * EDSCALE));
	apply_button = memnew(Button);
	apply_button->set_text(TTRC("Terapkan pengaturan"));
	apply_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	apply_button->set_custom_minimum_size(Size2(0, 38 * EDSCALE));
	apply_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_apply_pressed));
	config_actions->add_child(apply_button);
	settings_button = memnew(Button);
	settings_button->set_text(TTRC("Pengaturan"));
	settings_button->set_tooltip_text(TTRC("Buka pengaturan MCP di Editor Settings."));
	settings_button->set_accessibility_name(TTRC("Buka pengaturan MCP"));
	settings_button->set_custom_minimum_size(Size2(0, 38 * EDSCALE));
	settings_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_open_settings_pressed));
	config_actions->add_child(settings_button);
	config_page->add_child(config_actions);

	VBoxContainer *activity_page = memnew(VBoxContainer);
	activity_page->set_name("Aktivitas");
	activity_page->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	activity_page->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	activity_page->add_theme_constant_override("separation", int(8 * EDSCALE));
	tabs->add_child(activity_page);
	tabs->set_tab_title(2, TTRC("Aktivitas"));

	log_view = memnew(RichTextLabel);
	log_view->set_custom_minimum_size(Size2(0, 240 * EDSCALE));
	log_view->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	log_view->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	log_view->set_scroll_active(true);
	log_view->set_scroll_follow(true);
	log_view->set_selection_enabled(true);
	log_view->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	log_view->set_fit_content(false);
	log_view->set_use_bbcode(false);
	Ref<Font> mono = popup->get_theme_font(SNAME("source"), EditorStringName(EditorFonts));
	if (mono.is_valid()) {
		log_view->add_theme_font_override("normal_font", mono);
	}
	const int mono_size = popup->get_theme_font_size(SNAME("source_size"), EditorStringName(EditorFonts));
	if (mono_size > 0) {
		log_view->add_theme_font_size_override("normal_font_size", mono_size);
	}
	activity_page->add_child(log_view);

	_refresh_fields();
	_update_status();
	_update_log();
}

void McpTopBarPlugin::_open_popup() {
	if (!popup || !button) {
		return;
	}
	if (popup->is_visible()) {
		popup->hide();
		return;
	}
	_refresh_fields();
	_update_status();
	_update_log();

	DisplayServer *ds = DisplayServer::get_singleton();
	const Rect2i usable = ds ? ds->screen_get_usable_rect() : Rect2i(0, 0, 1280, 720);
	const int edge = MAX(6, int(8 * EDSCALE));
	const int max_width = MAX(240, usable.size.x - edge * 2);
	const int max_height = MAX(200, usable.size.y - edge * 2);
	const int width = MIN(MAX(320, int(620 * EDSCALE)), max_width);
	const int inner_width = MAX(1, width - int(28 * EDSCALE));
	popup_content->set_custom_minimum_size(Size2(inner_width, 0));
	popup_content->reset_size();
	const int wanted_height = popup_content->get_combined_minimum_size().y + int(28 * EDSCALE);
	const int height = CLAMP(wanted_height, MIN(int(320 * EDSCALE), max_height), max_height);

	const Point2i button_pos = button->get_screen_position();
	const Size2i button_size = button->get_size();
	int x = button_pos.x;
	if (x + width > usable.position.x + usable.size.x - edge) {
		x = button_pos.x + button_size.x - width;
	}
	x = CLAMP(x, usable.position.x + edge, MAX(usable.position.x + edge, usable.position.x + usable.size.x - width - edge));
	int y = button_pos.y + button_size.y + edge;
	if (y + height > usable.position.y + usable.size.y - edge) {
		const int above = button_pos.y - height - edge;
		y = above >= usable.position.y + edge ? above : usable.position.y + usable.size.y - height - edge;
	}
	y = CLAMP(y, usable.position.y + edge, MAX(usable.position.y + edge, usable.position.y + usable.size.y - height - edge));
	popup->popup(Rect2i(x, y, width, height));
}

void McpTopBarPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
		case NOTIFICATION_READY: {
			MessageQueue::get_singleton()->push_callable(callable_mp(this, &McpTopBarPlugin::_setup));
		} break;
		case NOTIFICATION_PROCESS: {
			refresh_accum += get_process_delta_time();
			if (refresh_accum < 0.5) {
				break;
			}
			refresh_accum = 0.0;
			_update_button();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			set_process(false);
			if (button_spacer) {
				if (button_spacer->get_parent()) {
					button_spacer->get_parent()->remove_child(button_spacer);
				}
				button_spacer->queue_free();
				button_spacer = nullptr;
			}
			if (button) {
				if (button->get_parent()) {
					remove_control_from_container(CONTAINER_TOOLBAR, button);
				}
				button->queue_free();
				button = nullptr;
			}
			if (popup) {
				popup->queue_free();
				popup = nullptr;
			}
		} break;
	}
}

McpTopBarPlugin::McpTopBarPlugin() {
}

#endif // TOOLS_ENABLED
