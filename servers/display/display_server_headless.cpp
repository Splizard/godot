/**************************************************************************/
/*  display_server_headless.cpp                                           */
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

#include "display_server_headless.h"

#include "core/input/input.h"
#include "core/input/input_event.h"
#include "servers/display/native_menu.h"
#include "servers/rendering/dummy/rasterizer_dummy.h"

#if defined(TOOLS_ENABLED) && defined(RD_ENABLED) && defined(VULKAN_ENABLED)
#include "core/os/os.h"
#include "drivers/vulkan/rendering_context_driver_vulkan.h"
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#include "servers/rendering/rendering_device.h"
#endif

DisplayServer *DisplayServerHeadless::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	r_error = OK;
	DisplayServerHeadless *display_server = memnew(DisplayServerHeadless());

#if defined(TOOLS_ENABLED) && defined(RD_ENABLED) && defined(VULKAN_ENABLED)
	// An editor that is told on its command line to render with Vulkan while
	// it has no display (--headless --rendering-driver vulkan) gets a rendering
	// device that draws to no screen, and the renderers that draw with one:
	// nothing is seen, but the renderers' shaders are there to be baked when a
	// project is exported (see ShaderBakerExportPlugin).
	if (p_rendering_driver == "vulkan" && OS::get_singleton()->get_current_rendering_driver_name_source() == OS::RENDERING_SOURCE_COMMANDLINE) {
		RenderingContextDriver *context = memnew(RenderingContextDriverVulkan);
		RenderingDevice *device = nullptr;
		if (context->initialize() == OK) {
			device = memnew(RenderingDevice);
			if (device->initialize(context) != OK) {
				memdelete(device);
				device = nullptr;
			}
		}
		if (device != nullptr) {
			display_server->rendering_context = context;
			display_server->rendering_device = device;
			RendererCompositorRD::make_current();
			return display_server;
		}
		memdelete(context);
		WARN_PRINT("No rendering device could be made without a display: nothing will be rendered, and no shaders will be baked.");
	}
#endif

	RasterizerDummy::make_current();
	return display_server;
}

void DisplayServerHeadless::_dispatch_input_events(const Ref<InputEvent> &p_event) {
	static_cast<DisplayServerHeadless *>(get_singleton())->_dispatch_input_event(p_event);
}

void DisplayServerHeadless::_dispatch_input_event(const Ref<InputEvent> &p_event) {
	if (input_event_callback.is_valid()) {
		input_event_callback.call(p_event);
	}
}

void DisplayServerHeadless::process_events() {
	Input::get_singleton()->flush_buffered_events();
}

DisplayServerHeadless::DisplayServerHeadless() {
	native_menu = memnew(NativeMenu);
	Input::get_singleton()->set_event_dispatch_function(_dispatch_input_events);
}

DisplayServerHeadless::~DisplayServerHeadless() {
	if (native_menu) {
		memdelete(native_menu);
		native_menu = nullptr;
	}
#if defined(TOOLS_ENABLED) && defined(RD_ENABLED) && defined(VULKAN_ENABLED)
	if (rendering_device) {
		memdelete(rendering_device);
		rendering_device = nullptr;
	}
	if (rendering_context) {
		memdelete(rendering_context);
		rendering_context = nullptr;
	}
#endif
}
