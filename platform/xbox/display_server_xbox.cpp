/**************************************************************************/
/*  display_server_xbox.cpp                                               */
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

#include "display_server_xbox.h"

#include "servers/rendering/dummy/rasterizer_dummy.h"

#if defined(RD_ENABLED)
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#include "servers/rendering/rendering_device.h"
#endif

#if defined(D3D12_ENABLED)
#include "drivers/d3d12/rendering_context_driver_d3d12.h"
#endif

// The size of what is drawn to the console's screen.
static const int SCREEN_WIDTH = 1920;
static const int SCREEN_HEIGHT = 1080;

Vector<String> DisplayServerXbox::get_rendering_drivers_func() {
	Vector<String> drivers;
#if defined(D3D12_ENABLED)
	drivers.push_back("d3d12");
#endif
	drivers.push_back("dummy");
	return drivers;
}

DisplayServer *DisplayServerXbox::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	DisplayServer *display_server = memnew(DisplayServerXbox(p_rendering_driver, p_vsync_mode, r_error));
	if (r_error != OK) {
		memdelete(display_server);
		return nullptr;
	}
	return display_server;
}

void DisplayServerXbox::register_xbox_driver() {
	register_create_function("xbox", create_func, get_rendering_drivers_func);
}

Size2i DisplayServerXbox::screen_get_size(int p_screen) const {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return Size2i(SCREEN_WIDTH, SCREEN_HEIGHT);
	}
#endif
	return DisplayServerHeadless::screen_get_size(p_screen);
}

Rect2i DisplayServerXbox::screen_get_usable_rect(int p_screen) const {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return Rect2i(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
	}
#endif
	return DisplayServerHeadless::screen_get_usable_rect(p_screen);
}

void DisplayServerXbox::window_set_size(const Size2i p_size, DisplayServerEnums::WindowID p_window) {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return;
	}
#endif
	DisplayServerHeadless::window_set_size(p_size, p_window);
}

Size2i DisplayServerXbox::window_get_size(DisplayServerEnums::WindowID p_window) const {
#if defined(RD_ENABLED)
	if (rendering_device) {
		return Size2i(SCREEN_WIDTH, SCREEN_HEIGHT);
	}
#endif
	return DisplayServerHeadless::window_get_size(p_window);
}

Size2i DisplayServerXbox::window_get_size_with_decorations(DisplayServerEnums::WindowID p_window) const {
	return window_get_size(p_window);
}

void DisplayServerXbox::window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window) {
#if defined(RD_ENABLED)
	if (rendering_context) {
		rendering_context->window_set_vsync_mode(p_window, p_vsync_mode);
	}
#endif
}

DisplayServerEnums::VSyncMode DisplayServerXbox::window_get_vsync_mode(DisplayServerEnums::WindowID p_window) const {
#if defined(RD_ENABLED)
	if (rendering_context) {
		return rendering_context->window_get_vsync_mode(p_window);
	}
#endif
	return DisplayServerHeadless::window_get_vsync_mode(p_window);
}

bool DisplayServerXbox::window_can_draw(DisplayServerEnums::WindowID p_window) const {
	return p_window == DisplayServerEnums::MAIN_WINDOW_ID && can_any_window_draw();
}

bool DisplayServerXbox::can_any_window_draw() const {
#if defined(RD_ENABLED)
	return rendering_device != nullptr;
#else
	return false;
#endif
}

DisplayServerXbox::DisplayServerXbox(const String &p_rendering_driver, DisplayServerEnums::VSyncMode p_vsync_mode, Error &r_error) {
	r_error = OK;

#if defined(D3D12_ENABLED)
	if (p_rendering_driver == "d3d12") {
		// The console's screen as the one window, which a RenderingDevice draws to.
		rendering_context = memnew(RenderingContextDriverD3D12);
		if (rendering_context->initialize() != OK) {
			ERR_PRINT("Can't initialize the display server with the Direct3D 12 driver: its context did not start.");
			r_error = ERR_UNAVAILABLE;
			return;
		}
		RenderingContextDriverD3D12::WindowPlatformData window = {}; // (there are none.)
		if (rendering_context->window_create(DisplayServerEnums::MAIN_WINDOW_ID, &window) != OK) {
			ERR_PRINT("Failed to create the window.");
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
}

DisplayServerXbox::~DisplayServerXbox() {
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
