#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"

class Button;

class McpTopBarPlugin : public EditorPlugin {
	GDCLASS(McpTopBarPlugin, EditorPlugin);

	Button *button = nullptr;
	double refresh_accum = 0.0;

	void _setup();
	void _on_pressed();
	void _update_button();

protected:
	void _notification(int p_what);
	virtual void _process(double p_delta) override;

public:
	McpTopBarPlugin();
};

#endif // TOOLS_ENABLED
