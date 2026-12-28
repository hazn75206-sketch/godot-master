// SPDX-License-Identifier: MIT
#include "register_types.h"

#include "modules/godot_mcp/mcp_tools.h"

#ifdef TOOLS_ENABLED
void sprite_normals_register_mcp(McpServer *p_server);
#endif

void initialize_sprite_normals_module(ModuleInitializationLevel p_level) {
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		mcp_add_external_tool_registrar(sprite_normals_register_mcp);
	}
#endif
}

void uninitialize_sprite_normals_module(ModuleInitializationLevel p_level) {
}
