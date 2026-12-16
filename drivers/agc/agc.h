/**************************************************************************/
/*  agc.h                                                                 */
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

#pragma once

// What the driver uses of the console's own graphics libraries (its screen,
// the memory its GPU reads and the queue the GPU takes commands from), which
// agc.c declares for itself: nothing here is from a header of the system's.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A register of the GPU and what it is set to, as the system lists them.
typedef struct {
	uint32_t offset, value;
} agc_register;

// What the system is told of a shader, before its code: 0x60 bytes. The fields
// that point (user_data to output_semantics) are given as the distance from
// the field itself to what it points to, and the system makes addresses of
// them in place, so a header is created once and stays where it is.
typedef struct {
	uint32_t magic, version;
	int64_t user_data;
	const void *code;
	int64_t cx_registers, sh_registers, specials, input_semantics, output_semantics;
	uint32_t header_size, shader_size, constants_size, target, num_input_semantics;
	uint16_t scratch_size, num_output_semantics, special_sizes;
	uint8_t type, num_cx_registers, num_sh_registers, pad[3];
} agc_shader_header;

// A shader as the system is given it: what the header points to follows it.
// After agc_shader_create, program[0] and program[1] are the two registers
// (and their values) that make the GPU run the shader's code.
typedef struct {
	agc_shader_header header;
	uint8_t user_data[0x38];
	uint8_t specials[0x30];
	agc_register program[2];
} agc_shader;

// The kinds of shader, as the system numbers them (the vertex shader of a
// pipeline without tessellation is its "geometry" stage).
#define AGC_SHADER_COMPUTE 0
#define AGC_SHADER_PIXEL 1
#define AGC_SHADER_VERTEX 2

// Memory that the GPU reads is given out in units of this size, and what the
// screen shows starts on one.
#define AGC_MEMORY_ALIGNMENT 0x10000

// The format of what the screen shows (8 bits each of sRGB red, green, blue
// and alpha, in that order), and how its texels are arranged in memory.
#define AGC_DISPLAY_FORMAT 0x8000000022000000ull
#define AGC_DISPLAY_TILE_MODE 0x1B
// (in tiles of this many texels a side, which a picture is rounded up to.)
#define AGC_DISPLAY_TILE_TEXELS 128

// The words that agc_flip appends to a stream of commands.
#define AGC_FLIP_WORDS 64

// agc_start readies the graphics library, and is false when it could not.
// It may be called more than once.
bool agc_start(void);

// agc_video_open is the handle of the console's screen (the same one each
// time, as the screen opens once), or negative when it could not be opened.
int agc_video_open(void);

// agc_memory_map is p_bytes (a multiple of AGC_MEMORY_ALIGNMENT) of memory
// that both the program and the GPU read and write, aligned to
// AGC_MEMORY_ALIGNMENT, or NULL when there is not that much. It is at
// p_address if the system has nothing else there (NULL for anywhere).
void *agc_memory_map(uint64_t p_bytes, void *p_address);

// agc_video_register makes p_count pictures of p_width by p_height texels of
// AGC_DISPLAY_FORMAT what the screen can show: a flip names one by its index.
// Each starts on a multiple of AGC_MEMORY_ALIGNMENT.
bool agc_video_register(int p_handle, void *const *p_buffers, int p_count, uint32_t p_width, uint32_t p_height);

// agc_shader_create tells the system of p_bytes of the GPU's machine code
// (which starts on a multiple of 256 bytes and stays where it is), and fills
// r_shader in with the registers that run it. p_type is AGC_SHADER_*.
bool agc_shader_create(agc_shader *r_shader, uint8_t p_type, const uint32_t *p_code, uint32_t p_bytes);

// agc_flip writes the commands that show picture p_index of the screen once
// the commands before them are done, at r_words (which has room for
// AGC_FLIP_WORDS), and is how many words it wrote: 0 when it could not.
// p_argument is given back by the screen's status, to tell flips apart.
uint32_t agc_flip(uint32_t *r_words, int p_handle, int p_index, int64_t p_argument);

// agc_submit gives the GPU p_count words of commands to run, in the order of
// the calls. The words (and what they point to) are read some time later,
// so they stay unchanged until the GPU has got to the end of them.
bool agc_submit(uint32_t *p_words, uint32_t p_count);

// agc_flip_status is how many flips the screen has shown and how many it
// has yet to, and is false when the screen could not say.
bool agc_flip_status(int p_handle, uint64_t *r_count, int32_t *r_pending);

// agc_sleep waits for this many microseconds.
void agc_sleep(uint32_t p_microseconds);

#ifdef __cplusplus
}
#endif
