#include "touch_ui.h"

#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/object/callable_mp.h"
#include "core/object/message_queue.h"
#include "editor/editor_interface.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/grid_container.h"
#include "scene/resources/style_box_flat.h"
#include "servers/display/display_server.h"

static BitField<MouseButtonMask> _mask_for_button(MouseButton p_button) {
	BitField<MouseButtonMask> mask;
	switch (p_button) {
		case MouseButton::LEFT:
			mask.set_flag(MouseButtonMask::LEFT);
			break;
		case MouseButton::RIGHT:
			mask.set_flag(MouseButtonMask::RIGHT);
			break;
		case MouseButton::MIDDLE:
			mask.set_flag(MouseButtonMask::MIDDLE);
			break;
		default:
			break;
	}
	return mask;
}

static MouseButton _button_for_index(int p_index) {
	switch (p_index) {
		case 0:
			return MouseButton::LEFT;
		case 1:
			return MouseButton::RIGHT;
		case 2:
			return MouseButton::MIDDLE;
		default:
			return MouseButton::NONE;
	}
}

Rect2 TouchVirtualMouse::_trackpad_rect() const {
	return Rect2(Vector2(8, 32), Vector2(MAX(1.0f, get_size().x - 16.0f), MAX(1.0f, get_size().y - 84.0f)));
}

Rect2 TouchVirtualMouse::_button_rect(int p_index) const {
	const float gap = 6.0f;
	const float width = (get_size().x - 16.0f - gap * 3.0f) / 4.0f;
	return Rect2(Vector2(8.0f + p_index * (width + gap), get_size().y - 44.0f), Vector2(width, 36.0f));
}

int TouchVirtualMouse::_button_at(const Point2 &p_pos) const {
	for (int i = 0; i < 4; i++) {
		if (_button_rect(i).has_point(p_pos)) {
			return i;
		}
	}
	return -1;
}

void TouchVirtualMouse::_send_button(MouseButton p_button, bool p_pressed) {
	Ref<InputEventMouseButton> event;
	event.instantiate();
	event->set_device(InputEvent::DEVICE_ID_EMULATION);
	event->set_button_index(p_button);
	event->set_pressed(p_pressed);
	event->set_position(cursor);
	event->set_global_position(cursor);
	event->set_button_mask(p_pressed ? _mask_for_button(p_button) : BitField<MouseButtonMask>());
	injecting = true;
	Input::get_singleton()->parse_input_event(event);
	injecting = false;
}

void TouchVirtualMouse::_send_motion(const Vector2 &p_delta) {
	if (p_delta.is_zero_approx()) {
		return;
	}
	Rect2 viewport_rect = get_viewport_rect();
	if (cursor == Point2()) {
		cursor = viewport_rect.get_center();
	}
	cursor = (cursor + p_delta).clamp(viewport_rect.position, viewport_rect.get_end());

	Ref<InputEventMouseMotion> event;
	event.instantiate();
	event->set_device(InputEvent::DEVICE_ID_EMULATION);
	event->set_position(cursor);
	event->set_global_position(cursor);
	event->set_relative(p_delta);
	event->set_relative_screen_position(p_delta);
	BitField<MouseButtonMask> mask;
	if (left_locked || held_button == 0) {
		mask.set_flag(MouseButtonMask::LEFT);
	}
	if (held_button == 1) {
		mask.set_flag(MouseButtonMask::RIGHT);
	}
	if (held_button == 2) {
		mask.set_flag(MouseButtonMask::MIDDLE);
	}
	event->set_button_mask(mask);
	injecting = true;
	Input::get_singleton()->parse_input_event(event);
	injecting = false;
}

void TouchVirtualMouse::_send_click() {
	_send_button(MouseButton::LEFT, true);
	_send_button(MouseButton::LEFT, false);
}

void TouchVirtualMouse::_send_wheel(bool p_up) {
	Ref<InputEventMouseButton> event;
	event.instantiate();
	event->set_device(InputEvent::DEVICE_ID_EMULATION);
	event->set_button_index(p_up ? MouseButton::WHEEL_UP : MouseButton::WHEEL_DOWN);
	event->set_factor(1.0f);
	event->set_pressed(true);
	event->set_position(cursor);
	event->set_global_position(cursor);
	Input::get_singleton()->parse_input_event(event);

	Ref<InputEventMouseButton> release;
	release.instantiate();
	release->set_device(InputEvent::DEVICE_ID_EMULATION);
	release->set_button_index(p_up ? MouseButton::WHEEL_UP : MouseButton::WHEEL_DOWN);
	release->set_factor(1.0f);
	release->set_pressed(false);
	release->set_position(cursor);
	release->set_global_position(cursor);
	Input::get_singleton()->parse_input_event(release);
}

void TouchVirtualMouse::_notification(int p_what) {
	switch (p_what) {
			case NOTIFICATION_THEME_CHANGED:
		case NOTIFICATION_RESIZED:
		case NOTIFICATION_DRAW: {
			if (p_what == NOTIFICATION_DRAW) {
				_paint();
			} else {
				queue_redraw();
			}
		} break;
	}
}

void TouchVirtualMouse::gui_input(const Ref<InputEvent> &p_event) {
	if (injecting) {
		return;
	}

	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid() && get_rect().has_point(mb->get_position())) {
		accept_event();
		if (mb->get_button_index() != MouseButton::LEFT) {
			return;
		}
		if (mb->is_pressed()) {
			const int button = _button_at(mb->get_position());
			if (button == 3) {
				left_locked = !left_locked;
				_send_button(MouseButton::LEFT, left_locked);
				queue_redraw();
				return;
			}
			if (button >= 0) {
				held_button = button;
				_send_button(_button_for_index(button), true);
				return;
			}
			if (_trackpad_rect().has_point(mb->get_position())) {
				if (cursor == Point2()) {
					cursor = get_viewport_rect().get_center();
				}
				const Rect2 pad_rect = _trackpad_rect();
				if (mb->get_position().y < pad_rect.position.y + 18.0f) {
					_send_wheel(true);
					return;
				}
				if (mb->get_position().y > pad_rect.get_end().y - 18.0f) {
					_send_wheel(false);
					return;
				}
				dragging = true;
				moved = false;
				travel = 0.0f;
				drag_origin = mb->get_position();
			}
		} else {
			if (held_button >= 0) {
				_send_button(_button_for_index(held_button), false);
				held_button = -1;
			}
			if (dragging) {
				if (!moved) {
					_send_click();
				}
				dragging = false;
				travel = 0.0f;
			}
		}
		return;
	}

	Ref<InputEventMouseMotion> mm = p_event;
	if (mm.is_valid() && dragging) {
		const Vector2 delta = mm->get_relative();
		travel += delta.length();
		if (travel > 4.0f) {
			moved = true;
		}
		_send_motion(delta);
		accept_event();
	}
}

void TouchVirtualMouse::_paint() {
	const Color panel = Color(0.07f, 0.08f, 0.11f, 0.94f);
	const Color border = Color(0.38f, 0.44f, 0.56f, 0.95f);
	const Color pad = Color(0.12f, 0.14f, 0.19f, 0.96f);
	const Color pad_border = Color(0.28f, 0.33f, 0.42f, 0.95f);
	const Color text = Color(0.82f, 0.86f, 0.94f);

	draw_rect(Rect2(Vector2(), get_size()), panel);
	draw_rect(Rect2(Vector2(), get_size()), border, false, 2.0f);
	draw_rect(_trackpad_rect(), pad);
	draw_rect(_trackpad_rect(), pad_border, false, 1.0f);

	Ref<Font> font = get_theme_default_font();
	const int font_size = CLAMP(get_theme_default_font_size(), 11, 18);
	const char *labels[4] = { "L", "R", "M", "LK" };
	for (int i = 0; i < 4; i++) {
		Rect2 r = _button_rect(i);
		const bool active = (i == 3 && left_locked) || (i != 3 && held_button == i);
		draw_rect(r, active ? Color(0.25f, 0.55f, 0.85f, 0.95f) : Color(0.16f, 0.19f, 0.25f, 0.96f));
		draw_rect(r, pad_border, false, 1.0f);
		if (font.is_valid()) {
			draw_string(font, Vector2(r.position.x, r.position.y + r.size.y * 0.5f + font_size * 0.35f), labels[i], HORIZONTAL_ALIGNMENT_CENTER, r.size.x, font_size, text);
		}
	}

	if (font.is_valid()) {
		draw_string(font, Vector2(10, 24), "TOUCH MOUSE", HORIZONTAL_ALIGNMENT_LEFT, -1, font_size, text);
		const Rect2 pad_rect = _trackpad_rect();
		draw_string(font, Vector2(pad_rect.position.x, pad_rect.position.y + 14), "^", HORIZONTAL_ALIGNMENT_CENTER, pad_rect.size.x, font_size, text);
		draw_string(font, Vector2(pad_rect.position.x, pad_rect.get_end().y - 4), "v", HORIZONTAL_ALIGNMENT_CENTER, pad_rect.size.x, font_size, text);
	}
}

TouchVirtualMouse::TouchVirtualMouse() {
	set_custom_minimum_size(Vector2(300, 240));
	set_size(Vector2(300, 240));
	set_mouse_filter(MOUSE_FILTER_STOP);
	set_clip_contents(true);
}

void TouchJoystick::_send_look(bool p_pressed) {
	Ref<InputEventMouseButton> event;
	event.instantiate();
	event->set_device(InputEvent::DEVICE_ID_EMULATION);
	event->set_button_index(MouseButton::RIGHT);
	event->set_pressed(p_pressed);
	event->set_position(target);
	event->set_global_position(target);
	event->set_button_mask(p_pressed ? _mask_for_button(MouseButton::RIGHT) : BitField<MouseButtonMask>());
	Input::get_singleton()->parse_input_event(event);
}

void TouchJoystick::_send_look_motion(const Vector2 &p_delta) {
	if (p_delta.is_zero_approx()) {
		return;
	}
	Ref<InputEventMouseMotion> event;
	event.instantiate();
	event->set_device(InputEvent::DEVICE_ID_EMULATION);
	event->set_position(target);
	event->set_global_position(target);
	event->set_relative(p_delta);
	event->set_relative_screen_position(p_delta);
	event->set_button_mask(_mask_for_button(MouseButton::RIGHT));
	Input::get_singleton()->parse_input_event(event);
}

void TouchJoystick::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_THEME_CHANGED:
		case NOTIFICATION_RESIZED:
		case NOTIFICATION_DRAW: {
			if (p_what == NOTIFICATION_DRAW) {
				_paint();
			} else {
				queue_redraw();
			}
		} break;
	}
}

void TouchJoystick::gui_input(const Ref<InputEvent> &p_event) {
	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid() && mb->get_button_index() == MouseButton::LEFT) {
		if (mb->is_pressed()) {
			const Vector2 center = get_size() * 0.5f;
			if (mb->get_position().distance_to(center) <= get_size().x * 0.46f) {
				active = true;
				knob = Vector2();
				target = get_viewport_rect().get_center();
				_send_look(true);
				accept_event();
			}
		} else if (active) {
			active = false;
			knob = Vector2();
			_send_look(false);
			queue_redraw();
			accept_event();
		}
	}

	Ref<InputEventMouseMotion> mm = p_event;
	if (mm.is_valid() && active) {
		knob += mm->get_relative();
		const float radius = get_size().x * 0.30f;
		if (knob.length() > radius) {
			knob = knob.normalized() * radius;
		}
		_send_look_motion(mm->get_relative());
		queue_redraw();
		accept_event();
	}
}

void TouchJoystick::_paint() {
	const Vector2 center = get_size() * 0.5f;
	const float radius = get_size().x * 0.42f;
	const Color ring = Color(0.25f, 0.55f, 0.85f, 0.35f);
	const Color ring_border = Color(0.55f, 0.75f, 1.0f, 0.75f);
	const Color knob_color = Color(0.30f, 0.65f, 0.95f, 0.85f);

	draw_circle(center, radius, ring);
	draw_circle(center, radius, ring_border, false, 3.0f);
	draw_circle(center + knob, radius * 0.30f, knob_color);
}

TouchJoystick::TouchJoystick() {
	set_custom_minimum_size(Vector2(190, 190));
	set_size(Vector2(190, 190));
	set_mouse_filter(MOUSE_FILTER_STOP);
}

Button *TouchToolbar::_add_button(Container *p_box, const String &p_text, const String &p_tip) {
	Button *button = memnew(Button);
	button->set_text(p_text);
	button->set_tooltip_text(p_tip);
	button->set_theme_type_variation("TouchActionsPanelButton");
	button->set_custom_minimum_size(Vector2(64, 42));
	button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	button->set_focus_mode(Control::FOCUS_ACCESSIBILITY);
	button->add_theme_font_size_override("font_size", 13);
	p_box->add_child(button);
	return button;
}

void TouchToolbar::_send_shortcut(int p_key, bool p_ctrl, bool p_shift) {
	Ref<InputEventKey> event;
	event.instantiate();
	event->set_keycode((Key)p_key);
	event->set_pressed(true);
	event->set_ctrl_pressed(p_ctrl);
	event->set_shift_pressed(p_shift);
	Input::get_singleton()->parse_input_event(event);

	Ref<InputEventKey> release;
	release.instantiate();
	release->set_keycode((Key)p_key);
	release->set_pressed(false);
	release->set_ctrl_pressed(p_ctrl);
	release->set_shift_pressed(p_shift);
	Input::get_singleton()->parse_input_event(release);
}

void TouchToolbar::_on_mouse_toggled(bool p_pressed) {
	if (owner) {
		owner->set_virtual_mouse_enabled(p_pressed);
	}
}

void TouchToolbar::_on_joystick_toggled(bool p_pressed) {
	if (owner) {
		owner->set_joystick_enabled(p_pressed);
	}
}

void TouchToolbar::_on_undo() {
	_send_shortcut((int)Key::Z, true, false);
}

void TouchToolbar::_on_redo() {
	_send_shortcut((int)Key::Z, true, true);
}

void TouchToolbar::_on_save() {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (ei) {
		ei->save_scene();
	}
}

void TouchToolbar::_on_play() {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (ei) {
		ei->play_main_scene();
	}
}

void TouchToolbar::_on_stop() {
	EditorInterface *ei = EditorInterface::get_singleton();
	if (ei) {
		ei->stop_playing_scene();
	}
}

void TouchToolbar::_on_keyboard() {
	DisplayServer::get_singleton()->virtual_keyboard_show(String(), Rect2());
}

void TouchToolbar::gui_input(const Ref<InputEvent> &p_event) {
	Ref<InputEventMouseButton> mb = p_event;
	if (mb.is_valid() && mb->get_button_index() == MouseButton::LEFT) {
		if (mb->is_pressed()) {
			dragging = true;
			drag_offset = mb->get_position();
			accept_event();
		} else if (dragging) {
			dragging = false;
			accept_event();
		}
		return;
	}

	Ref<InputEventMouseMotion> mm = p_event;
	if (mm.is_valid() && dragging) {
		const Vector2 parent_size = get_parent_area_size();
		Vector2 next = get_position() + mm->get_relative();
		next = next.clamp(Vector2(8, 8), (parent_size - get_size() - Vector2(8, 8)).max(Vector2(8, 8)));
		set_position(next);
		accept_event();
	}
}

void TouchToolbar::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_THEME_CHANGED: {
			queue_redraw();
		} break;
	}
}

TouchToolbar::TouchToolbar(TouchUIOverlay *p_owner) {
	owner = p_owner;

	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(Color(0.06f, 0.07f, 0.10f, 0.94f));
	style->set_border_color(Color(0.38f, 0.44f, 0.56f, 0.95f));
	style->set_border_width_all(2);
	style->set_corner_radius_all(10);
	style->set_content_margin_all(6);
	add_theme_style_override("panel", style);

	GridContainer *box = memnew(GridContainer);
	box->set_name("TouchToolbarBox");
	box->set_columns(3);
	box->set_mouse_filter(Control::MOUSE_FILTER_PASS);
	box->add_theme_constant_override("h_separation", 4);
	box->add_theme_constant_override("v_separation", 4);
	add_child(box);

	mouse_button = _add_button(box, "MOUSE", "Virtual mouse touchpad");
	mouse_button->set_toggle_mode(true);
	mouse_button->connect(SceneStringName(toggled), callable_mp(this, &TouchToolbar::_on_mouse_toggled));

	joystick_button = _add_button(box, "LOOK", "Touch camera look");
	joystick_button->set_toggle_mode(true);
	joystick_button->connect(SceneStringName(toggled), callable_mp(this, &TouchToolbar::_on_joystick_toggled));

	Button *undo_button = _add_button(box, "UNDO", "Undo");
	undo_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_on_undo));

	Button *redo_button = _add_button(box, "REDO", "Redo");
	redo_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_on_redo));

	Button *save_button = _add_button(box, "SAVE", "Save scene");
	save_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_on_save));

	Button *play_button = _add_button(box, "PLAY", "Play project");
	play_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_on_play));

	Button *stop_button = _add_button(box, "STOP", "Stop");
	stop_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_on_stop));

	Button *keyboard_button = _add_button(box, "KEY", "Show keyboard");
	keyboard_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_on_keyboard));

	Button *tab_button = _add_button(box, "TAB", "Insert tab");
	tab_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::TAB, false, false));

	Button *left_button = _add_button(box, "<", "Move left");
	left_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::LEFT, false, false));

	Button *right_button = _add_button(box, ">", "Move right");
	right_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::RIGHT, false, false));

	Button *down_button = _add_button(box, "v", "Move down");
	down_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::DOWN, false, false));

	Button *home_button = _add_button(box, "HOME", "Move to line start");
	home_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::HOME, false, false));

	Button *end_button = _add_button(box, "END", "Move to line end");
	end_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::END, false, false));

	Button *enter_button = _add_button(box, "ENT", "Insert newline");
	enter_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::ENTER, false, false));

	Button *delete_button = _add_button(box, "DEL", "Delete forward");
	delete_button->connect(SceneStringName(pressed), callable_mp(this, &TouchToolbar::_send_shortcut).bind((int)Key::KEY_DELETE, false, false));
}

void TouchToolbar::sync_toggles(bool p_mouse, bool p_joystick) {
	if (mouse_button) {
		mouse_button->set_pressed_no_signal(p_mouse);
	}
	if (joystick_button) {
		joystick_button->set_pressed_no_signal(p_joystick);
	}
}

void TouchUIOverlay::layout() {
	const Size2 area = get_size();
	if (area.x <= 0 || area.y <= 0) {
		return;
	}

	if (toolbar) {
		Size2 toolbar_size = toolbar->get_combined_minimum_size();
		if (toolbar_size.x <= 0 || toolbar_size.y <= 0) {
			toolbar_size = Size2(212, 284);
		}
		toolbar->set_size(toolbar_size);
		toolbar->set_position(Vector2(area.x - toolbar_size.x - 10.0f, 64.0f));
	}

	if (virtual_mouse) {
		const Size2 mouse_size = virtual_mouse->get_custom_minimum_size();
		virtual_mouse->set_size(mouse_size);
		virtual_mouse->set_position(Vector2(area.x - mouse_size.x - 10.0f, area.y - mouse_size.y - 10.0f));
	}

	if (joystick) {
		const Size2 joystick_size = joystick->get_custom_minimum_size();
		joystick->set_size(joystick_size);
		joystick->set_position(Vector2(16.0f, area.y - joystick_size.y - 16.0f));
	}
}

void TouchUIOverlay::set_virtual_mouse_enabled(bool p_enabled) {
	if (virtual_mouse) {
		virtual_mouse->set_visible(p_enabled);
	}
	if (toolbar) {
		toolbar->sync_toggles(p_enabled, is_joystick_enabled());
	}
	layout();
}

void TouchUIOverlay::set_joystick_enabled(bool p_enabled) {
	if (joystick) {
		joystick->set_visible(p_enabled);
	}
	if (toolbar) {
		toolbar->sync_toggles(is_virtual_mouse_enabled(), p_enabled);
	}
	layout();
}

bool TouchUIOverlay::is_virtual_mouse_enabled() const {
	return virtual_mouse && virtual_mouse->is_visible();
}

bool TouchUIOverlay::is_joystick_enabled() const {
	return joystick && joystick->is_visible();
}

void TouchUIOverlay::_paint() {
	if (!is_virtual_mouse_enabled()) {
		return;
	}
	const Point2 cursor = Input::get_singleton()->get_mouse_position();
	draw_circle(cursor, 5.0f, Color(1.0f, 1.0f, 1.0f, 0.95f));
	draw_circle(cursor, 9.0f, Color(0.15f, 0.55f, 0.95f, 0.95f), false, 1.5f);
}

void TouchUIOverlay::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			set_process(true);
			layout();
		} break;
		case NOTIFICATION_PROCESS: {
			if (is_virtual_mouse_enabled()) {
				queue_redraw();
			}
		} break;
		case NOTIFICATION_DRAW: {
			_paint();
		} break;
		case NOTIFICATION_RESIZED: {
			layout();
		} break;
	}
}

TouchUIOverlay::TouchUIOverlay() {
	set_name("TouchUIOverlay");
	set_mouse_filter(MOUSE_FILTER_IGNORE);

	toolbar = memnew(TouchToolbar(this));
	add_child(toolbar);

	virtual_mouse = memnew(TouchVirtualMouse);
	virtual_mouse->set_visible(false);
	add_child(virtual_mouse);

	joystick = memnew(TouchJoystick);
	joystick->set_visible(false);
	add_child(joystick);

	if (toolbar) {
		toolbar->sync_toggles(false, false);
	}
}

#ifdef TOOLS_ENABLED
void TouchUIPlugin::_setup() {
	if (overlay) {
		return;
	}
	if (!DisplayServer::get_singleton()->is_touchscreen_available()) {
		return;
	}

	EditorInterface *ei = get_editor_interface();
	if (!ei) {
		ei = EditorInterface::get_singleton();
	}
	if (!ei) {
		return;
	}

	Control *base = ei->get_base_control();
	if (!base) {
		return;
	}

	overlay = memnew(TouchUIOverlay);
	base->add_child(overlay);
	overlay->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
	overlay->layout();
}

void TouchUIPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
		case NOTIFICATION_READY: {
			MessageQueue::get_singleton()->push_callable(callable_mp(this, &TouchUIPlugin::_setup));
		} break;
		case NOTIFICATION_EXIT_TREE: {
			if (overlay) {
				overlay->queue_free();
				overlay = nullptr;
			}
		} break;
	}
}

TouchUIPlugin::TouchUIPlugin() {
}
#endif
