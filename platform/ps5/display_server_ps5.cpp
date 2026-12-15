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

#if defined(RD_ENABLED)
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#include "servers/rendering/rendering_device.h"
#endif

#if defined(AGC_ENABLED)
#include "drivers/agc/rendering_context_driver_agc.h"
#endif

// The size of what is drawn to the console's screen.
static const int SCREEN_WIDTH = 1920;
static const int SCREEN_HEIGHT = 1080;

Vector<String> DisplayServerPS5::get_rendering_drivers_func() {
	Vector<String> drivers;
#if defined(AGC_ENABLED)
	drivers.push_back("agc");
#endif
	drivers.push_back("dummy");
	return drivers;
}

DisplayServer *DisplayServerPS5::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	DisplayServer *display_server = memnew(DisplayServerPS5(p_rendering_driver, p_vsync_mode, r_error));
	if (r_error != OK) {
		memdelete(display_server);
		return nullptr;
	}
	return display_server;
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

Size2i DisplayServerPS5::screen_get_size(int p_screen) const {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return Size2i(SCREEN_WIDTH, SCREEN_HEIGHT);
	}
#endif
	return DisplayServerHeadless::screen_get_size(p_screen);
}

Rect2i DisplayServerPS5::screen_get_usable_rect(int p_screen) const {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return Rect2i(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	}
#endif
	return DisplayServerHeadless::screen_get_usable_rect(p_screen);
}

void DisplayServerPS5::window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return;
	}
#endif
	DisplayServerHeadless::window_set_size(p_size, p_window);
}

Size2i DisplayServerPS5::window_get_size(DisplayServerEnums::WindowID p_window) const {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return Size2i(SCREEN_WIDTH, SCREEN_HEIGHT);
	}
#endif
	return DisplayServerHeadless::window_get_size(p_window);
}

Size2i DisplayServerPS5::window_get_size_with_decorations(DisplayServerEnums::WindowID p_window) const {
	return window_get_size(p_window);
}

void DisplayServerPS5::window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window) {
#if defined(RD_ENABLED)
	if (rendering_context) {
		rendering_context->window_set_vsync_mode(p_window, p_vsync_mode);
	}
#endif
}

DisplayServerEnums::VSyncMode DisplayServerPS5::window_get_vsync_mode(DisplayServerEnums::WindowID p_window) const {
#if defined(RD_ENABLED)
	if (rendering_context) {
		return rendering_context->window_get_vsync_mode(p_window);
	}
#endif
	return DisplayServerHeadless::window_get_vsync_mode(p_window);
}

bool DisplayServerPS5::window_can_draw(DisplayServerEnums::WindowID p_window) const {
	return p_window == DisplayServerEnums::MAIN_WINDOW_ID && can_any_window_draw();
}

bool DisplayServerPS5::can_any_window_draw() const {
#if defined(RD_ENABLED)
	return rendering_device != nullptr;
#else
	return false;
#endif
}

DisplayServerPS5::DisplayServerPS5(const String &p_rendering_driver, DisplayServerEnums::VSyncMode p_vsync_mode, Error &r_error) {
	r_error = OK;

#if defined(AGC_ENABLED)
	if (p_rendering_driver == "agc") {
		// The console's screen as the one window, which a RenderingDevice draws to.
		rendering_context = memnew(RenderingContextDriverAGC);
		if (rendering_context->initialize() != OK) {
			ERR_PRINT("Can't initialize the display server with the AGC driver: its context did not start.");
			r_error = ERR_UNAVAILABLE;
			return;
		}
		if (rendering_context->window_create(DisplayServerEnums::MAIN_WINDOW_ID, nullptr) != OK) {
			ERR_PRINT("Failed to create the AGC window.");
			r_error = ERR_UNAVAILABLE;
			return;
		}
		rendering_context->window_set_size(DisplayServerEnums::MAIN_WINDOW_ID, SCREEN_WIDTH, SCREEN_HEIGHT);
		rendering_context->window_set_vsync_mode(DisplayServerEnums::MAIN_WINDOW_ID, p_vsync_mode);

		rendering_device = memnew(RenderingDevice);
		if (rendering_device->initialize(rendering_context, DisplayServerEnums::MAIN_WINDOW_ID) != OK) {
			memdelete(rendering_device);
			rendering_device = nullptr;
			r_error = ERR_UNAVAILABLE;
			return;
		}
		rendering_device->screen_create(DisplayServerEnums::MAIN_WINDOW_ID);

		RendererCompositorRD::make_current();
	}
#endif

#if defined(RD_ENABLED)
	if (!rendering_device) {
		RasterizerDummy::make_current();
	}
#else
	RasterizerDummy::make_current();
#endif

	sce_pad_start();
}

DisplayServerPS5::~DisplayServerPS5() {
#if defined(RD_ENABLED)
	if (rendering_device) {
		rendering_device->screen_free(DisplayServerEnums::MAIN_WINDOW_ID);
		memdelete(rendering_device);
		rendering_device = nullptr;
	}
	if (rendering_context) {
		rendering_context->window_destroy(DisplayServerEnums::MAIN_WINDOW_ID);
		memdelete(rendering_context);
		rendering_context = nullptr;
	}
#endif
}
