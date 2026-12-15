/**************************************************************************/
/*  display_server_ps5.cpp                                                */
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

#include "display_server_ps5.h"

#include "sce.h"

#include "core/input/input.h"
#include "servers/rendering/dummy/rasterizer_dummy.h"

Vector<String> DisplayServerPS5::get_rendering_drivers_func() {
	Vector<String> drivers;
	drivers.push_back("dummy");
	return drivers;
}

DisplayServer *DisplayServerPS5::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	r_error = OK;
	RasterizerDummy::make_current();
	return memnew(DisplayServerPS5);
}

void DisplayServerPS5::register_ps5_driver() {
	register_create_function("ps5", create_func, get_rendering_drivers_func);
}

void DisplayServerPS5::process_events() {
	Input *input = Input::get_singleton();
	sce_pad pad = {};
	bool now = sce_pad_read(&pad);
	if (now != connected) {
		// (a controller that leaves has its buttons let go of first.)
		if (!now) {
			for (int button = 0; button < (int)JoyButton::SDL_MAX; button++) {
				if (buttons & (1u << button)) {
					input->joy_button(0, (JoyButton)button, false);
				}
			}
		}
		buttons = 0;
		connected = now;
		input->joy_connection_changed(0, now, now ? "PS5 Controller" : "");
	}
	if (now) {
		uint32_t changed = pad.buttons ^ buttons;
		for (int button = 0; changed; button++, changed >>= 1) {
			if (changed & 1) {
				input->joy_button(0, (JoyButton)button, pad.buttons & (1u << button));
			}
		}
		buttons = pad.buttons;
		input->joy_axis(0, JoyAxis::LEFT_X, pad.left_x);
		input->joy_axis(0, JoyAxis::LEFT_Y, pad.left_y);
		input->joy_axis(0, JoyAxis::RIGHT_X, pad.right_x);
		input->joy_axis(0, JoyAxis::RIGHT_Y, pad.right_y);
		input->joy_axis(0, JoyAxis::TRIGGER_LEFT, pad.left_trigger);
		input->joy_axis(0, JoyAxis::TRIGGER_RIGHT, pad.right_trigger);
	}
	input->flush_buffered_events();
}

DisplayServerPS5::DisplayServerPS5() {
	sce_pad_start();
}
