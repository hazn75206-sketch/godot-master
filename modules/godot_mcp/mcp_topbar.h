#pragma once

#ifdef TOOLS_ENABLED

#include "core/math/color.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/resources/texture.h"

class Button;
class CheckBox;
class Label;
class LineEdit;
class OptionButton;
class PopupPanel;
class RichTextLabel;
class ScrollContainer;
class SpinBox;
class TabContainer;
class TextureRect;
class VBoxContainer;

class McpTopBarPlugin : public EditorPlugin {
	GDCLASS(McpTopBarPlugin, EditorPlugin);

	Button *button = nullptr;
	Control *button_spacer = nullptr;
	PopupPanel *popup = nullptr;
	ScrollContainer *popup_scroll = nullptr;
	VBoxContainer *popup_content = nullptr;
	TabContainer *tabs = nullptr;

	TextureRect *state_dot = nullptr;
	Label *status_label = nullptr;
	Label *detail_label = nullptr;
	RichTextLabel *url_value = nullptr;
	Label *scope_label = nullptr;
	Label *token_state_label = nullptr;
	Button *toggle_button = nullptr;
	Button *copy_button = nullptr;
	Button *apply_button = nullptr;
	Button *settings_button = nullptr;
	Button *clear_token_button = nullptr;
	OptionButton *transport_option = nullptr;
	OptionButton *bind_option = nullptr;
	OptionButton *log_option = nullptr;
	SpinBox *port_spin = nullptr;
	LineEdit *token_edit = nullptr;
	LineEdit *relay_edit = nullptr;
	LineEdit *code_edit = nullptr;
	CheckBox *tunnel_check = nullptr;
	RichTextLabel *log_view = nullptr;

	Ref<Texture2D> status_on_texture;
	Ref<Texture2D> status_off_texture;
	Ref<Texture2D> status_error_texture;
	Color color_success;
	Color color_error;
	Color color_warning;
	Color color_muted;

	bool updating = false;
	double refresh_accum = 0.0;
	String last_log_text;

	void _setup();
	void _setup_popup();
	void _open_popup();
	void _on_toggle_pressed();
	void _on_copy_pressed();
	void _on_apply_pressed();
	void _on_open_settings_pressed();
	void _on_clear_token_pressed();
	void _clear_token();
	void _on_tunnel_toggled(bool p_pressed);
	void _on_option_changed(int p_index);
	void _on_port_changed(double p_value);
	void _update_button();
	void _update_status();
	void _update_log();
	void _refresh_fields();
	void _apply_fields();
	void _set_setting(const String &p_key, const Variant &p_value);
	Variant _get_setting(const String &p_key, const Variant &p_default = Variant()) const;
	Ref<Texture2D> _make_dot_texture(const Color &p_color) const;
	void _refresh_theme_colors(bool p_force = false);

protected:
	void _notification(int p_what);

public:
	McpTopBarPlugin();
};

#endif // TOOLS_ENABLED
