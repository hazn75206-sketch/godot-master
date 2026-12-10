#include "mcp_topbar.h"

#ifdef TOOLS_ENABLED

#include "core/object/callable_mp.h"
#include "core/object/message_queue.h"
#include "editor/editor_node.h"
#include "mcp_server.h"
#include "scene/gui/button.h"

void McpTopBarPlugin::_update_button() {
	if (!button) {
		return;
	}
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		button->set_text("MCP");
		button->set_tooltip_text("MCP tidak tersedia.");
		return;
	}
	bool enabled = server->get_enabled();
	bool running = server->is_running();
	button->set_text(enabled ? "MCP ON" : "MCP OFF");
	button->set_self_modulate(running ? Color(0.45f, 1.0f, 0.55f) : (enabled ? Color(1.0f, 0.78f, 0.35f) : Color(0.72f, 0.72f, 0.72f)));
	String tip = enabled ? "MCP aktif" : "MCP nonaktif";
	if (running) {
		tip += "\n" + server->get_mcp_url();
	}
	tip += "\nKlik untuk " + String(enabled ? "mematikan" : "menyalakan") + " MCP.";
	button->set_tooltip_text(tip);
}

void McpTopBarPlugin::_on_pressed() {
	McpServer *server = McpServer::get_singleton();
	if (!server) {
		return;
	}
	server->set_enabled(!server->get_enabled());
	_update_button();
}

void McpTopBarPlugin::_setup() {
	if (button || !EditorNode::get_singleton()) {
		return;
	}
	button = memnew(Button);
	button->set_name("McpTopBarButton");
	button->set_flat(true);
	button->set_focus_mode(Control::FOCUS_NONE);
	button->set_text("MCP");
	button->set_tooltip_text("Aktifkan/nonaktifkan server MCP.");
	button->connect(SceneStringName(pressed), callable_mp(this, &McpTopBarPlugin::_on_pressed));
	add_control_to_container(CONTAINER_TOOLBAR, button);
	set_process(true);
	_update_button();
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
		} break;
	}
}

McpTopBarPlugin::McpTopBarPlugin() {
}

#endif // TOOLS_ENABLED
