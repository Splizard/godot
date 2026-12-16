/**************************************************************************/
/*  rendering_context_driver_agc.cpp                                      */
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

#include "rendering_context_driver_agc.h"

#include "agc.h"
#include "rendering_device_driver_agc.h"

#include "core/os/memory.h"

Error RenderingContextDriverAGC::initialize() {
	ERR_FAIL_COND_V_MSG(!agc_start(), ERR_CANT_CREATE, "The console's graphics library did not start.");
	device.name = "PS5";
	device.vendor = Vendor::VENDOR_AMD;
	// (the GPU has the memory that the program has.)
	device.type = DEVICE_TYPE_INTEGRATED_GPU;
	return OK;
}

const RenderingContextDriver::Device &RenderingContextDriverAGC::device_get(uint32_t p_device_index) const {
	DEV_ASSERT(p_device_index == 0);
	return device;
}

uint32_t RenderingContextDriverAGC::device_get_count() const {
	return 1;
}

bool RenderingContextDriverAGC::device_supports_present(uint32_t p_device_index, SurfaceID p_surface) const {
	return true;
}

RenderingDeviceDriver *RenderingContextDriverAGC::driver_create() {
	return memnew(RenderingDeviceDriverAGC(this));
}

void RenderingContextDriverAGC::driver_free(RenderingDeviceDriver *p_driver) {
	memdelete(p_driver);
}

RenderingContextDriver::SurfaceID RenderingContextDriverAGC::surface_create(const void *p_platform_data) {
	// (there is the one screen, so nothing of the platform's says which.)
	Surface *surface = memnew(Surface);
	return SurfaceID(surface);
}

void RenderingContextDriverAGC::surface_set_size(SurfaceID p_surface, uint32_t p_width, uint32_t p_height) {
	Surface *surface = (Surface *)(p_surface);
	surface->width = p_width;
	surface->height = p_height;
	surface->needs_resize = true;
}

void RenderingContextDriverAGC::surface_set_vsync_mode(SurfaceID p_surface, DisplayServerEnums::VSyncMode p_vsync_mode) {
	Surface *surface = (Surface *)(p_surface);
	surface->vsync_mode = p_vsync_mode;
}

DisplayServerEnums::VSyncMode RenderingContextDriverAGC::surface_get_vsync_mode(SurfaceID p_surface) const {
	const Surface *surface = (const Surface *)(p_surface);
	return surface->vsync_mode;
}

// The screen's pictures are of 8 bits a channel, so there is no more range
// to ask for. They are also of the kind that the GPU encodes as it writes
// (sRGB), so the swap chain says that it takes linear values, which the
// engine scales by the reference luminance over the scale: both are 1 here.

void RenderingContextDriverAGC::surface_set_hdr_output_enabled(SurfaceID p_surface, bool p_enabled) {
}

bool RenderingContextDriverAGC::surface_get_hdr_output_enabled(SurfaceID p_surface) const {
	return false;
}

void RenderingContextDriverAGC::surface_set_hdr_output_reference_luminance(SurfaceID p_surface, float p_reference_luminance) {
}

float RenderingContextDriverAGC::surface_get_hdr_output_reference_luminance(SurfaceID p_surface) const {
	return 1.0f;
}

void RenderingContextDriverAGC::surface_set_hdr_output_max_luminance(SurfaceID p_surface, float p_max_luminance) {
}

float RenderingContextDriverAGC::surface_get_hdr_output_max_luminance(SurfaceID p_surface) const {
	return 1.0f;
}

void RenderingContextDriverAGC::surface_set_hdr_output_linear_luminance_scale(SurfaceID p_surface, float p_linear_luminance_scale) {
}

float RenderingContextDriverAGC::surface_get_hdr_output_linear_luminance_scale(SurfaceID p_surface) const {
	return 1.0f;
}

float RenderingContextDriverAGC::surface_get_hdr_output_max_value(SurfaceID p_surface) const {
	return 1.0f;
}

uint32_t RenderingContextDriverAGC::surface_get_width(SurfaceID p_surface) const {
	const Surface *surface = (const Surface *)(p_surface);
	return surface->width;
}

uint32_t RenderingContextDriverAGC::surface_get_height(SurfaceID p_surface) const {
	const Surface *surface = (const Surface *)(p_surface);
	return surface->height;
}

void RenderingContextDriverAGC::surface_set_needs_resize(SurfaceID p_surface, bool p_needs_resize) {
	Surface *surface = (Surface *)(p_surface);
	surface->needs_resize = p_needs_resize;
}

bool RenderingContextDriverAGC::surface_get_needs_resize(SurfaceID p_surface) const {
	const Surface *surface = (const Surface *)(p_surface);
	return surface->needs_resize;
}

void RenderingContextDriverAGC::surface_destroy(SurfaceID p_surface) {
	Surface *surface = (Surface *)(p_surface);
	memdelete(surface);
}

bool RenderingContextDriverAGC::is_debug_utils_enabled() const {
	return false;
}

bool RenderingContextDriverAGC::has_gpu() const {
#ifdef AGC_NO_GPU
	return false;
#else
	return true;
#endif
}

RenderingContextDriverAGC::RenderingContextDriverAGC() {
}

RenderingContextDriverAGC::~RenderingContextDriverAGC() {
}
