/**************************************************************************/
/*  agc.c                                                                 */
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

#ifndef AGC_NO_GPU // (an editor has agc_no_gpu.c.)

#include "agc.h"

#include <string.h>

// The system's functions and what they take, as its programs are given them.

typedef struct {
	uint32_t *bottom, *top, *cursor_up, *cursor_down;
	void *callback, *user_data;
	uint32_t reserved_dw;
} command_buffer;

typedef struct {
	uint32_t *addr;
	uint32_t dw_num;
	uint8_t flags, reserved[3];
} packet;

typedef struct {
	uint32_t reserved0, tiling_mode, aspect_ratio, width, height, pitch;
	uint64_t option, pixel_format, dcc_clear_color;
	uint32_t dcc_control, pad0;
	uint64_t reserved1[3];
} buffer_attribute;

typedef struct {
	void *data, *metadata;
	uint64_t reserved[2];
} video_buffers;

typedef struct {
	uint64_t count, process_time, reserved0, flip_arg, reserved1, process_time_counter;
	int32_t queue_num, flip_pending_num, current_buffer, reserved2;
	uint64_t submit_time, reserved3[7];
} flip_status;

_Static_assert(sizeof(agc_shader_header) == 0x60, "the header of a shader is 0x60 bytes");
_Static_assert(sizeof(buffer_attribute) == 0x50, "the attributes of a picture are 0x50 bytes");
_Static_assert(sizeof(video_buffers) == 0x20, "a picture of the screen is 0x20 bytes");
_Static_assert(sizeof(command_buffer) == 0x38, "a command buffer is 0x38 bytes");
_Static_assert(sizeof(packet) == 0x10, "a packet is 0x10 bytes");

int sceVideoOutOpen(int p_user, int p_bus, int p_index, const void *p_parameters);
void sceVideoOutSetBufferAttribute2(buffer_attribute *r_attribute, uint64_t p_format, uint32_t p_tiling, uint32_t p_width, uint32_t p_height, uint64_t p_option, uint32_t p_dcc_control, uint64_t p_dcc_clear_color);
int sceVideoOutRegisterBuffers2(int p_handle, int p_set, int p_start, const video_buffers *p_buffers, int p_count, const buffer_attribute *p_attribute, int p_category, void *p_option);
int sceVideoOutGetFlipStatus(int p_handle, flip_status *r_status);

// The library's own start is imported under this name and not as sceAgcInit:
// the system knows the function by an identifier that is not made from its
// name as the others' are, so that identifier is put in place of this
// symbol's after the program is linked. Whatever does that looks for exactly
// "agc_AgcInit", so the name is not to be changed here alone.
int agc_AgcInit(uint32_t *r_state, uint32_t p_version);

int sceAgcCreateShader(agc_shader_header **r_shader, void *p_header, const void *p_code);
uint32_t *sceAgcDcbSetFlip(command_buffer *p_buffer, uint32_t p_handle, int32_t p_index, uint32_t p_mode, int64_t p_argument);
int sceAgcDriverSubmitDcb(const packet *p_commands);

int sceKernelAllocateDirectMemory(int64_t p_start, int64_t p_end, uint64_t p_length, uint64_t p_alignment, int p_type, int64_t *r_start);
int sceKernelMapDirectMemory(void **r_address, uint64_t p_length, int p_protection, int p_flags, int64_t p_start, uint64_t p_alignment);
uint64_t sceKernelGetDirectMemorySize(void);
int sceKernelUsleep(uint32_t p_microseconds);

// (the version of the library that the commands here are those of.)
#define AGC_VERSION 13

// The program and the GPU both read and write the memory.
#define PROTECTION_CPU_READ 0x01
#define PROTECTION_CPU_WRITE 0x02
#define PROTECTION_GPU_READ 0x10
#define PROTECTION_GPU_WRITE 0x20

// (the type of the memory, of the types the system has.)
#define MEMORY_TYPE 3

// (the main screen, as the system's own user, and a flip at its next refresh.)
#define VIDEO_USER_SYSTEM 255
#define VIDEO_BUS_MAIN 0
#define FLIP_MODE_VSYNC 1

static bool started = false;
static int video = -1;

bool agc_start(void) {
	if (!started) {
		uint32_t state = 0;
		started = agc_AgcInit(&state, AGC_VERSION) == 0;
	}
	return started;
}

int agc_video_open(void) {
	if (video < 0) {
		video = sceVideoOutOpen(VIDEO_USER_SYSTEM, VIDEO_BUS_MAIN, 0, NULL);
	}
	return video;
}

void *agc_memory_map(uint64_t p_bytes, void *p_address) {
	int64_t start = 0;
	void *address = p_address;
	if (sceKernelAllocateDirectMemory(0, (int64_t)sceKernelGetDirectMemorySize(), p_bytes, AGC_MEMORY_ALIGNMENT, MEMORY_TYPE, &start) != 0) {
		return NULL;
	}
	if (sceKernelMapDirectMemory(&address, p_bytes, PROTECTION_CPU_READ | PROTECTION_CPU_WRITE | PROTECTION_GPU_READ | PROTECTION_GPU_WRITE, 0, start, AGC_MEMORY_ALIGNMENT) != 0) {
		return NULL;
	}
	return address;
}

bool agc_video_register(int p_handle, void *const *p_buffers, int p_count, uint32_t p_width, uint32_t p_height) {
	// (the screen has up to 16 pictures.)
	video_buffers buffers[16];
	buffer_attribute attribute;
	if (p_count < 1 || p_count > 16) {
		return false;
	}
	memset(buffers, 0, sizeof(buffers));
	for (int i = 0; i < p_count; i++) {
		buffers[i].data = p_buffers[i];
	}
	sceVideoOutSetBufferAttribute2(&attribute, AGC_DISPLAY_FORMAT, 0, p_width, p_height, 0, 0, 0);
	return sceVideoOutRegisterBuffers2(p_handle, 0, 0, buffers, p_count, &attribute, 0, NULL) >= 0;
}

// (a pointer of the header: how far what it points to is from the pointer.)
#define RELATIVE(m_shader, m_field, m_to) ((m_shader)->header.m_field = (int64_t)((char *)(m_to) - (char *)&(m_shader)->header.m_field))

bool agc_shader_create(agc_shader *r_shader, uint8_t p_type, const uint32_t *p_code, uint32_t p_bytes) {
	// The pair of registers that have where the code of each kind of shader is.
	uint32_t program;
	agc_shader_header *created = NULL;
	switch (p_type) {
		case AGC_SHADER_COMPUTE:
			program = 0x20C; // COMPUTE_PGM_LO
			break;
		case AGC_SHADER_PIXEL:
			program = 0x8; // SPI_SHADER_PGM_LO_PS
			break;
		case AGC_SHADER_VERTEX:
			program = 0xC8; // SPI_SHADER_PGM_LO_ES
			break;
		default:
			return false;
	}
	memset(r_shader, 0, sizeof(*r_shader));
	r_shader->header.magic = 0x34333231;
	r_shader->header.version = 0x18;
	r_shader->header.header_size = sizeof(r_shader->header);
	r_shader->header.shader_size = p_bytes;
	r_shader->header.type = p_type;
	r_shader->header.num_sh_registers = 2;
	r_shader->program[0].offset = program;
	r_shader->program[1].offset = program + 1;
	RELATIVE(r_shader, user_data, r_shader->user_data);
	RELATIVE(r_shader, specials, r_shader->specials);
	RELATIVE(r_shader, sh_registers, r_shader->program);
	return sceAgcCreateShader(&created, r_shader, p_code) == 0;
}

uint32_t agc_flip(uint32_t *r_words, int p_handle, int p_index, int64_t p_argument) {
	// (the words have an address in them that only the system knows, so it is
	// the system that writes them: into a buffer of its kind that is r_words.)
	command_buffer buffer = { r_words, r_words + AGC_FLIP_WORDS, r_words, r_words + AGC_FLIP_WORDS, NULL, NULL, 0 };
	if (!sceAgcDcbSetFlip(&buffer, (uint32_t)p_handle, p_index, FLIP_MODE_VSYNC, p_argument)) {
		return 0;
	}
	return (uint32_t)(buffer.cursor_up - r_words);
}

bool agc_submit(uint32_t *p_words, uint32_t p_count) {
	packet submit = { p_words, p_count, 0, { 0, 0, 0 } };
	return sceAgcDriverSubmitDcb(&submit) == 0;
}

bool agc_flip_status(int p_handle, uint64_t *r_count, int32_t *r_pending) {
	flip_status status;
	memset(&status, 0, sizeof(status));
	if (sceVideoOutGetFlipStatus(p_handle, &status) != 0) {
		return false;
	}
	*r_count = status.count;
	*r_pending = status.flip_pending_num;
	return true;
}

void agc_sleep(uint32_t p_microseconds) {
	sceKernelUsleep(p_microseconds);
}

#endif // AGC_NO_GPU
