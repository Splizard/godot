/**************************************************************************/
/*  agc_no_gpu.c                                                          */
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

// The console's graphics libraries (agc.h) for an editor, on a computer that
// has none: what is asked of them is done as far as the driver is concerned,
// and nothing is drawn. The renderer that runs with it is the console's in all
// that it asks the driver (which features and limits there are), so it makes
// the shaders that the console will, which is what they are baked from.

#ifdef AGC_NO_GPU

#include "agc.h"

#include <string.h>

bool agc_start(void) {
	return true;
}

int agc_video_open(void) {
	return -1;
}

void *agc_memory_map(uint64_t p_bytes, void *p_address) {
	// (the driver has the program's memory instead, see _memory_allocate.)
	return NULL;
}

bool agc_video_register(int p_handle, void *const *p_buffers, int p_count, uint32_t p_width, uint32_t p_height) {
	return false;
}

bool agc_shader_create(agc_shader *r_shader, uint8_t p_type, const uint32_t *p_code, uint32_t p_bytes) {
	memset(r_shader, 0, sizeof(*r_shader));
	return true;
}

uint32_t agc_flip(uint32_t *r_words, int p_handle, int p_index, int64_t p_argument) {
	return 0;
}

bool agc_submit(uint32_t *p_words, uint32_t p_count) {
	return true;
}

bool agc_flip_status(int p_handle, uint64_t *r_count, int32_t *r_pending) {
	return false;
}

void agc_sleep(uint32_t p_microseconds) {
}

#endif // AGC_NO_GPU
