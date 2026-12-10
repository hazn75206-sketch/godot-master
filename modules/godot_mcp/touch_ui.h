#pragma once

#include "core/input/input_event.h"
#include "scene/gui/control.h"
#include "scene/gui/panel_container.h"

#ifdef TOOLS_ENABLED
#include "editor/plugins/editor_plugin.h"
#endif

class Container;
class Button;
class TouchUIOverlay;

class TouchVirtualMouse : public Control {
	GDCLASS(TouchVirtualMouse, Control);

	bool dragging = false;
	bool moved = false;
	bool injecting = false;
	bool left_locked = false;
	int held_button = -1;
	float travel = 0.0f;
	Vector2 drag_origin;
	Point2 cursor;

	Rect2 _trackpad_rect() const;
	Rect2 _button_rect(int p_index) const;
	int _button_at(const Point2 &p_pos) const;
	void _send_button(MouseButton p_button, bool p_pressed);
	void _send_motion(const Vector2 &p_delta);
	void _send_click();
	void _send_wheel(bool p_up);

protected:
	void _notification(int p_what);
	virtual void gui_input(const Ref<InputEvent> &p_event) override;
	virtual void _draw() override;

public:
	TouchVirtualMouse();
};

class TouchJoystick : public Control {
	GDCLASS(TouchJoystick, Control);

	bool active = false;
	Vector2 knob;
	Point2 target;

	void _send_look(bool p_pressed);
	void _send_look_motion(const Vector2 &p_delta);

protected:
	void _notification(int p_what);
	virtual void gui_input(const Ref<InputEvent> &p_event) override;
	virtual void _draw() override;

public:
	TouchJoystick();
};

class TouchToolbar : public PanelContainer {
	GDCLASS(TouchToolbar, PanelContainer);

	TouchUIOverlay *owner = nullptr;
	Button *mouse_button = nullptr;
	Button *joystick_button = nullptr;
	bool dragging = false;
	Vector2 drag_offset;

	Button *_add_button(Container *p_box, const String &p_text, const String &p_tip);
	void _send_shortcut(int p_key, bool p_ctrl = false, bool p_shift = false);
	void _on_mouse_toggled(bool p_pressed);
	void _on_joystick_toggled(bool p_pressed);
	void _on_undo();
	void _on_redo();
	void _on_save();
	void _on_play();
	void _on_stop();
	void _on_keyboard();

protected:
	void _notification(int p_what);
	virtual void gui_input(const Ref<InputEvent> &p_event) override;

public:
	TouchToolbar(TouchUIOverlay *p_owner);
	void sync_toggles(bool p_mouse, bool p_joystick);
};

class TouchUIOverlay : public Control {
	GDCLASS(TouchUIOverlay, Control);

	TouchToolbar *toolbar = nullptr;
	TouchVirtualMouse *virtual_mouse = nullptr;
	TouchJoystick *joystick = nullptr;

protected:
	void _notification(int p_what);
	virtual void _draw() override;

public:
	TouchUIOverlay();

	void layout();
	void set_virtual_mouse_enabled(bool p_enabled);
	void set_joystick_enabled(bool p_enabled);
	bool is_virtual_mouse_enabled() const;
	bool is_joystick_enabled() const;
};

#ifdef TOOLS_ENABLED
class TouchUIPlugin : public EditorPlugin {
	GDCLASS(TouchUIPlugin, EditorPlugin);

	TouchUIOverlay *overlay = nullptr;

	void _setup();

protected:
	void _notification(int p_what);

public:
	TouchUIPlugin();
};
#endif
