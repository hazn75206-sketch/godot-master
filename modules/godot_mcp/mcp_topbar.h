#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"

class Button;
class CheckBox;
class Label;
class LineEdit;
class OptionButton;
class PopupPanel;
class SpinBox;
class VBoxContainer;

class McpTopBarPlugin : public EditorPlugin {
	GDCLASS(McpTopBarPlugin, EditorPlugin);

	Button *button = nullptr;
	PopupPanel *popup = nullptr;
	VBoxContainer *popup_content = nullptr;

	Label *status_label = nullptr;
	Label *url_label = nullptr;
	Button *toggle_button = nullptr;
	Button *copy_button = nullptr;
	Button *apply_button = nullptr;
	Button *settings_button = nullptr;
	OptionButton *transport_option = nullptr;
	OptionButton *bind_option = nullptr;
	OptionButton *log_option = nullptr;
	SpinBox *port_spin = nullptr;
	LineEdit *token_edit = nullptr;
	LineEdit *relay_edit = nullptr;
	LineEdit *code_edit = nullptr;
	CheckBox *tunnel_check = nullptr;

	bool updating = false;
	double refresh_accum = 0.0;

	void _setup();
	void _setup_popup();
	void _open_popup();
	void _on_toggle_pressed();
	void _on_copy_pressed();
	void _on_apply_pressed();
	void _on_open_settings_pressed();
	void _on_tunnel_toggled(bool p_pressed);
	void _on_option_changed(int p_index);
	void _on_port_changed(double p_value);
	void _update_button();
	void _update_status();
	void _refresh_fields();
	void _apply_fields();
	void _set_setting(const String &p_key, const Variant &p_value);
	Variant _get_setting(const String &p_key, const Variant &p_default = Variant()) const;

protected:
	void _notification(int p_what);

public:
	McpTopBarPlugin();
};

#endif // TOOLS_ENABLED
