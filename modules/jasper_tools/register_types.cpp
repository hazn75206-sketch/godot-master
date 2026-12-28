// SPDX-License-Identifier: MIT
#include "register_types.h"

#include "modules/godot_mcp/mcp_tools.h"

#ifdef TOOLS_ENABLED
#include "core/object/class_db.h"
#include "editor/editor_node.h"
#include "editor/sprite_editor.h"
#endif

void jasper_tools_register_mcp(McpServer *p_server);

void initialize_jasper_tools_module(ModuleInitializationLevel p_level) {
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(JasperSpriteCanvas);
		GDREGISTER_CLASS(JasperSpriteEditor);
		GDREGISTER_CLASS(JasperSpriteEditorPlugin);
	}
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		mcp_add_external_tool_registrar(jasper_tools_register_mcp);
		EditorNode::add_init_callback([]() {
			JasperSpriteEditorPlugin *plugin = memnew(JasperSpriteEditorPlugin);
			plugin->setup();
			EditorNode::get_singleton()->add_editor_plugin(plugin);
		});
	}
#endif
}

void uninitialize_jasper_tools_module(ModuleInitializationLevel p_level) {
}
