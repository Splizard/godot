/**************************************************************************/
/*  display_server_switch.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/


#include "display_server_switch.h"

#include "nx.h"

#include "core/input/input.h"
#include "core/input/input_event.h"

#ifdef GLES3_ENABLED
#include "drivers/gles3/rasterizer_gles3.h"

#include "platform_gl.h"
#endif

Vector<String> DisplayServerSwitch::get_rendering_drivers_func() {
	Vector<String> drivers;
#ifdef GLES3_ENABLED
	drivers.push_back("opengl3");
#endif
	return drivers;
}

DisplayServer *DisplayServerSwitch::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	r_error = OK;
	DisplayServerSwitch *server = memnew(DisplayServerSwitch(p_rendering_driver, p_vsync_mode, r_error));
	if (r_error != OK) {
		memdelete(server);
		return nullptr;
	}
	return server;
}

void DisplayServerSwitch::register_switch_driver() {
	register_create_function("switch", create_func, get_rendering_drivers_func);
}

bool DisplayServerSwitch::has_feature(DisplayServerEnums::Feature p_feature) const {
	return p_feature == DisplayServerEnums::FEATURE_TOUCHSCREEN;
}

void DisplayServerSwitch::_process_pads() {
	Input *input = Input::get_singleton();
	for (int i = 0; i < NX_PADS; i++) {
		Pad &was = pads[i];
		nx_pad pad = {};
		bool connected = nx_pad_read(i, &pad);
		if (connected != was.connected) {
			// (a controller that leaves has its buttons let go of first.)
			if (!connected) {
				for (int button = 0; button < (int)JoyButton::SDL_MAX; button++) {
					if (was.buttons & (1u << button)) {
						input->joy_button(i, (JoyButton)button, false);
					}
				}
			}
			was = Pad();
			was.connected = connected;
			input->joy_connection_changed(i, connected, connected ? "Nintendo Switch Controller" : "");
		}
		if (!connected) {
			continue;
		}
		uint32_t changed = pad.buttons ^ was.buttons;
		for (int button = 0; changed; button++, changed >>= 1) {
			if (changed & 1) {
				input->joy_button(i, (JoyButton)button, pad.buttons & (1u << button));
			}
		}
		was.buttons = pad.buttons;
		input->joy_axis(i, JoyAxis::LEFT_X, pad.left_x);
		input->joy_axis(i, JoyAxis::LEFT_Y, pad.left_y);
		input->joy_axis(i, JoyAxis::RIGHT_X, pad.right_x);
		input->joy_axis(i, JoyAxis::RIGHT_Y, pad.right_y);
		// (the triggers are buttons on these controllers: all or nothing.)
		if (pad.left_trigger != was.left_trigger) {
			input->joy_axis(i, JoyAxis::TRIGGER_LEFT, pad.left_trigger ? 1.0f : 0.0f);
			was.left_trigger = pad.left_trigger;
		}
		if (pad.right_trigger != was.right_trigger) {
			input->joy_axis(i, JoyAxis::TRIGGER_RIGHT, pad.right_trigger ? 1.0f : 0.0f);
			was.right_trigger = pad.right_trigger;
		}
	}
}

void DisplayServerSwitch::_process_touches() {
	Input *input = Input::get_singleton();
	nx_touch now[NX_TOUCHES];
	int count = nx_touches(now, NX_TOUCHES);
	// The touch screen is the console's own, of 1280x720, whatever is drawn.
	Vector2 scale = Vector2(size) / Vector2(1280, 720);
	bool down[NX_TOUCHES] = {};
	for (int i = 0; i < count; i++) {
		if (now[i].finger >= NX_TOUCHES) {
			continue;
		}
		int finger = now[i].finger;
		Vector2 position = Vector2(now[i].x, now[i].y) * scale;
		down[finger] = true;
		Touch &was = touches[finger];
		if (!was.down) {
			Ref<InputEventScreenTouch> event;
			event.instantiate();
			event->set_index(finger);
			event->set_position(position);
			event->set_pressed(true);
			input->parse_input_event(event);
		} else if (position != was.position) {
			Ref<InputEventScreenDrag> event;
			event.instantiate();
			event->set_index(finger);
			event->set_position(position);
			event->set_relative(position - was.position);
			event->set_relative_screen_position(position - was.position);
			input->parse_input_event(event);
		}
		was.down = true;
		was.position = position;
	}
	for (int finger = 0; finger < NX_TOUCHES; finger++) {
		Touch &was = touches[finger];
		if (was.down && !down[finger]) {
			was.down = false;
			Ref<InputEventScreenTouch> event;
			event.instantiate();
			event->set_index(finger);
			event->set_position(was.position);
			event->set_pressed(false);
			input->parse_input_event(event);
		}
	}
}

void DisplayServerSwitch::process_events() {
	// (the system asks the program to exit, as a window is asked to close.)
	if (!nx_running() && !closing) {
		closing = true;
		if (window_event_callback.is_valid()) {
			window_event_callback.call(DisplayServerEnums::WINDOW_EVENT_CLOSE_REQUEST);
		}
	}
	_process_pads();
	_process_touches();
	Input::get_singleton()->flush_buffered_events();
}

int DisplayServerSwitch::screen_get_dpi(int p_screen) const {
	// (its own screen is 6.2 inches across at 1280x720, a television's is unknown.)
	return nx_docked() ? 96 : 236;
}

Vector<DisplayServerEnums::WindowID> DisplayServerSwitch::get_window_list() const {
	Vector<DisplayServerEnums::WindowID> windows;
	windows.push_back(DisplayServerEnums::MAIN_WINDOW_ID);
	return windows;
}

void DisplayServerSwitch::window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window) {
	vsync_mode = p_vsync_mode;
	if (drawing) {
		nx_gl_interval(p_vsync_mode == DisplayServerEnums::VSYNC_DISABLED ? 0 : 1);
	}
}

void DisplayServerSwitch::gl_window_make_current(DisplayServerEnums::WindowID p_window_id) {
	if (drawing) {
		nx_gl_current(true);
	}
}

void DisplayServerSwitch::release_rendering_thread() {
	if (drawing) {
		nx_gl_current(false);
	}
}

void DisplayServerSwitch::swap_buffers() {
	if (drawing) {
		nx_gl_swap();
	}
}

DisplayServerSwitch::DisplayServerSwitch(const String &p_rendering_driver, DisplayServerEnums::VSyncMode p_vsync_mode, Error &r_error) {
	vsync_mode = p_vsync_mode;
	pads.resize(NX_PADS);
	touches.resize(NX_TOUCHES);
	nx_input_start();
	// The screen is 1920x1080 on a television and 1280x720 in the hand.
	size = nx_docked() ? Size2i(1920, 1080) : Size2i(1280, 720);

#ifdef GLES3_ENABLED
	if (p_rendering_driver == "opengl3") {
		if (!nx_gl_start(size.x, size.y)) {
			r_error = ERR_UNAVAILABLE;
			ERR_FAIL_MSG("The screen could not be drawn to with OpenGL ES 3.");
		}
		if (!gladLoadGLES2((GLADloadfunc)nx_gl_function)) {
			nx_gl_stop();
			r_error = ERR_UNAVAILABLE;
			ERR_FAIL_MSG("The functions of OpenGL ES 3 could not be found.");
		}
		drawing = true;
		nx_gl_interval(p_vsync_mode == DisplayServerEnums::VSYNC_DISABLED ? 0 : 1);
		RasterizerGLES3::make_current(false);
		return;
	}
#endif
	r_error = ERR_UNAVAILABLE;
}

DisplayServerSwitch::~DisplayServerSwitch() {
	if (drawing) {
		nx_gl_stop();
	}
}
