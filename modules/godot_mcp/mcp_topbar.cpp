#include "mcp_topbar.h"

#ifdef TOOLS_ENABLED

#include "core/object/callable_mp.h"
#include "core/object/message_queue.h"
#include "editor/editor_node.h"
#include "editor/settings/editor_settings.h"
#include "editor/settings/editor_settings_dialog.h"
#include "mcp_server.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/separator.h"
#include "scene/gui/spin_box.h"
#include "servers/display/display_server.h"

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

void McpTopBarPlugin::_update_status() {
	McpServer *server = McpServer::get_singleton();
	bool enabled = server && server->get_enabled();
	bool running = server && server->is_running();
	String state = running ? "ONLINE" : (enabled ? "STARTING" : "OFFLINE");
	String url = server ? server->get_mcp_url() : String("-");

	if (status_label) {
		status_label->set_text(vformat("%s · %s", state, running ? "server menerima koneksi" : (enabled ? "menunggu project terbuka" : "server mati")));
		status_label->add_theme_color_override("font_color", running ? Color(0.45f, 1.0f, 0.55f) : (enabled ? Color(1.0f, 0.78f, 0.35f) : Color(0.72f, 0.72f, 0.72f)));
	}
	if (url_label) {
		url_label->set_text(url);
		url_label->set_tooltip_text(url);
	}
	if (toggle_button) {
		toggle_button->set_text(enabled ? "Matikan MCP" : "Nyalakan MCP");
	}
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
	_update_status();
}

void McpTopBarPlugin::_on_toggle_pressed() {
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		return;
	}
	server->set_enabled(!server->get_enabled());
	_refresh_fields();
	_update_status();
}

void McpTopBarPlugin::_on_copy_pressed() {
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		return;
	}
	DisplayServer::get_singleton()->clipboard_set(server->get_mcp_url());
	if (copy_button) {
		copy_button->set_text("Tersalin");
	}
}

void McpTopBarPlugin::_on_apply_pressed() {
	_apply_fields();
	if (apply_button) {
		apply_button->set_text("Diterapkan");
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

void McpTopBarPlugin::_on_tunnel_toggled(bool p_pressed) {
	if (!updating) {
		_apply_fields();
	}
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

void McpTopBarPlugin::_update_button() {
	if (!button) {
		return;
	}
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		button->set_text("● MCP");
		button->set_tooltip_text("MCP tidak tersedia.");
		return;
	}
	bool enabled = server->get_enabled();
	bool running = server->is_running();
	button->set_text(enabled ? "● MCP ON" : "● MCP OFF");
	button->set_self_modulate(running ? Color(0.45f, 1.0f, 0.55f) : (enabled ? Color(1.0f, 0.78f, 0.35f) : Color(0.72f, 0.72f, 0.72f)));
	String tip = running ? "MCP online" : (enabled ? "MCP menunggu project" : "MCP mati");
	tip += "\n" + server->get_mcp_url();
	tip += "\nKlik untuk membuka menu MCP.";
	button->set_tooltip_text(tip);
	if (popup && popup->is_visible()) {
		_update_status();
	}
}

void McpTopBarPlugin::_setup() {
	if (button || !EditorNode::get_singleton()) {
		return;
	}
	button = memnew(Button);
	button->set_name("McpTopBarButton");
	button->set_flat(true);
	button->set_focus_mode(Control::FOCUS_NONE);
	button->set_text("● MCP");
	button->set_tooltip_text("Menu MCP.");
	button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_open_popup));
	add_control_to_container(CONTAINER_TOOLBAR, button);
	_setup_popup();
	set_process(true);
	_update_button();
}

void McpTopBarPlugin::_setup_popup() {
	popup = memnew(PopupPanel);
	popup->set_name("McpTopBarPopup");
	add_child(popup);

	ScrollContainer *scroll = memnew(ScrollContainer);
	scroll->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	popup->add_child(scroll);

	popup_content = memnew(VBoxContainer);
	popup_content->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	popup_content->add_theme_constant_override("separation", 8);
	scroll->add_child(popup_content);

	Label *title = memnew(Label);
	title->set_text("MCP Server");
	title->add_theme_font_size_override("font_size", 18);
	popup_content->add_child(title);

	status_label = memnew(Label);
	status_label->set_clip_text(true);
	popup_content->add_child(status_label);

	url_label = memnew(Label);
	url_label->set_clip_text(true);
	url_label->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	url_label->add_theme_color_override("font_color", Color(0.62f, 0.72f, 0.86f));
	popup_content->add_child(url_label);

	copy_button = memnew(Button);
	copy_button->set_text("Salin URL MCP");
	copy_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_copy_pressed));
	popup_content->add_child(copy_button);

	toggle_button = memnew(Button);
	toggle_button->set_text("Nyalakan MCP");
	toggle_button->set_custom_minimum_size(Size2(0, 40));
	toggle_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_toggle_pressed));
	popup_content->add_child(toggle_button);

	popup_content->add_child(memnew(HSeparator));

	Label *network_title = memnew(Label);
	network_title->set_text("Jaringan");
	network_title->add_theme_font_size_override("font_size", 15);
	popup_content->add_child(network_title);

	Label *transport_label = memnew(Label);
	transport_label->set_text("Transport");
	popup_content->add_child(transport_label);
	transport_option = memnew(OptionButton);
	transport_option->add_item("Keduanya (HTTP + SSE)");
	transport_option->add_item("Hanya Streamable HTTP");
	transport_option->add_item("Hanya SSE");
	transport_option->connect(SceneStringName(item_selected), callable_mp(this, &McpTopBarPlugin::_on_option_changed));
	popup_content->add_child(transport_option);

	Label *bind_label = memnew(Label);
	bind_label->set_text("Bind");
	popup_content->add_child(bind_label);
	bind_option = memnew(OptionButton);
	bind_option->add_item("LAN (bisa diakses perangkat lain)");
	bind_option->add_item("Hanya Localhost");
	bind_option->connect(SceneStringName(item_selected), callable_mp(this, &McpTopBarPlugin::_on_option_changed));
	popup_content->add_child(bind_option);

	Label *port_label = memnew(Label);
	port_label->set_text("Port");
	popup_content->add_child(port_label);
	port_spin = memnew(SpinBox);
	port_spin->set_min(1);
	port_spin->set_max(65535);
	port_spin->set_step(1);
	port_spin->connect(SceneStringName(value_changed), callable_mp(this, &McpTopBarPlugin::_on_port_changed));
	popup_content->add_child(port_spin);

	Label *log_label = memnew(Label);
	log_label->set_text("Log");
	popup_content->add_child(log_label);
	log_option = memnew(OptionButton);
	log_option->add_item("Diam");
	log_option->add_item("Hanya koneksi");
	log_option->add_item("Semua");
	log_option->connect(SceneStringName(item_selected), callable_mp(this, &McpTopBarPlugin::_on_option_changed));
	popup_content->add_child(log_option);

	Label *token_label = memnew(Label);
	token_label->set_text("Bearer token");
	popup_content->add_child(token_label);
	token_edit = memnew(LineEdit);
	token_edit->set_secret(true);
	token_edit->set_placeholder("Opsional");
	popup_content->add_child(token_edit);

	tunnel_check = memnew(CheckBox);
	tunnel_check->set_text("Tunnel publik + relay permanen");
	tunnel_check->connect(SceneStringName(toggled), callable_mp(this, &McpTopBarPlugin::_on_tunnel_toggled));
	popup_content->add_child(tunnel_check);

	Label *relay_label = memnew(Label);
	relay_label->set_text("Relay URL");
	popup_content->add_child(relay_label);
	relay_edit = memnew(LineEdit);
	relay_edit->set_placeholder("https://godot-mcp-relay.vercel.app");
	popup_content->add_child(relay_edit);

	Label *code_label = memnew(Label);
	code_label->set_text("Connect code");
	popup_content->add_child(code_label);
	code_edit = memnew(LineEdit);
	code_edit->set_secret(true);
	code_edit->set_placeholder("Dibuat otomatis");
	popup_content->add_child(code_edit);

	popup_content->add_child(memnew(HSeparator));

	apply_button = memnew(Button);
	apply_button->set_text("Terapkan");
	apply_button->set_custom_minimum_size(Size2(0, 38));
	apply_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_apply_pressed));
	popup_content->add_child(apply_button);

	settings_button = memnew(Button);
	settings_button->set_text("Buka Editor Settings > MCP");
	settings_button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_open_settings_pressed));
	popup_content->add_child(settings_button);

	_refresh_fields();
	_update_status();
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

	DisplayServer *ds = DisplayServer::get_singleton();
	Rect2i usable = ds ? ds->screen_get_usable_rect() : Rect2i(0, 0, 1280, 720);
	Point2i button_pos = button->get_screen_position();
	Size2i button_size = button->get_size();
	int width = CLAMP(420, 320, MAX(320, usable.size.x - 24));
	int height = CLAMP(640, 320, MAX(320, usable.size.y - 24));
	int x = CLAMP(button_pos.x + button_size.x - width, usable.position.x + 8, MAX(usable.position.x + 8, usable.position.x + usable.size.x - width - 8));
	int y = CLAMP(button_pos.y + button_size.y + 4, usable.position.y + 8, MAX(usable.position.y + 8, usable.position.y + usable.size.y - height - 8));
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
			if (button) {
				remove_control_from_container(CONTAINER_TOOLBAR, button);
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
