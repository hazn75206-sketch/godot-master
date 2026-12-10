#include "register_types.h"

#include "core/object/class_db.h"
#include "mcp_server.h"

#ifdef TOOLS_ENABLED
#include "editor/plugins/editor_plugin.h"
#include "mcp_topbar.h"
#include "touch_ui.h"
#endif

void initialize_godot_mcp_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(McpServer);
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorPlugins::add_by_type<TouchUIPlugin>();
		EditorPlugins::add_by_type<McpTopBarPlugin>();
	}
#endif
}

void uninitialize_godot_mcp_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	McpServer::get_singleton()->stop_server();
	McpServer::cleanup();
}