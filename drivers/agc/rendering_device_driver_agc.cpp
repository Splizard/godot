/**************************************************************************/
/*  rendering_device_driver_agc.cpp                                       */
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

#include "rendering_device_driver_agc.h"

#include "rendering_context_driver_agc.h"
#include "rendering_shader_container_agc.h"

#include "core/os/memory.h"
#include "core/string/print_string.h"

#ifdef D3D12_SHADER_CONTAINER_ENABLED
#include "drivers/d3d12/rendering_shader_container_d3d12.h"
#endif

// (how wide a row of a texture is in memory: a multiple of this many bytes.)
static const uint32_t PITCH_BYTES = 256;

#ifndef AGC_NO_GPU
// How much memory the GPU and the program share: the driver asks for the
// first of these that the console has.
static const uint64_t MEMORY_BYTES[] = { 1ull << 30, 1ull << 29, 1ull << 28, 1ull << 27, 1ull << 26 };

// Where the memory that the GPU reads is asked to be: shaders are given the
// low 32 bits of an address, and were compiled with these as the rest.
static const uint64_t MEMORY_ADDRESS = (uint64_t)AGC_SHADER_ADDRESS_HIGH << 32;
#endif

// (how many words a stream of commands starts with room for.)
static const uint32_t STREAM_WORDS = 4096;

// The vertex shader that a clear is drawn with, in the GPU's machine code. It
// has no buffer: where each of its three vertices is comes from the vertex's
// number, and they are at (-0.5, -0.5), (0.5, -0.5) and (0, 0.5).
alignas(256) static const uint32_t clear_vertex_code[] = {
	0x36000A81, // v_and_b32 v0, 1, v5
	0x2C020A81, // v_lshrrev_b32 v1, 1, v5
	0x7E000D00, // v_cvt_f32_u32 v0, v0
	0x7E020D01, // v_cvt_f32_u32 v1, v1
	0x100402F0, // v_mul_f32 v2, 0.5, v1
	0x06000500, // v_add_f32 v0, v0, v2
	0x060000F1, // v_add_f32 v0, -0.5, v0
	0x060202F1, // v_add_f32 v1, -0.5, v1
	0x7E040280, // v_mov_b32 v2, 0
	0x7E0602F2, // v_mov_b32 v3, 1.0
	0xF80008CF, // exp pos0 v0, v1, v2, v3 done
	0x03020100,
	0xBF810000, // s_endpgm
};

// The pixel shader that a clear is drawn with: the same colour for every
// pixel, which is in the code as four numbers that are written here.
static const uint32_t CLEAR_PIXEL_WORDS = 11;

static void clear_pixel_code(uint32_t *r_words, const uint32_t *p_color) {
	// (an operand of 255 is the word that follows the instruction.)
	r_words[0] = 0x7E0002FF; // v_mov_b32 v0, red
	r_words[1] = p_color[0];
	r_words[2] = 0x7E0202FF; // v_mov_b32 v1, green
	r_words[3] = p_color[1];
	r_words[4] = 0x7E0402FF; // v_mov_b32 v2, blue
	r_words[5] = p_color[2];
	r_words[6] = 0x7E0602FF; // v_mov_b32 v3, alpha
	r_words[7] = p_color[3];
	r_words[8] = 0xF800180F; // exp mrt0 v0, v1, v2, v3 done vm
	r_words[9] = 0x03020100;
	r_words[10] = 0xBF810000; // s_endpgm
}

static uint64_t align_up(uint64_t p_value, uint64_t p_alignment) {
	return (p_value + p_alignment - 1) & ~(p_alignment - 1);
}

// What the GPU calls a format that it can draw to, and is false for one that
// the driver has no name for yet.
static bool color_target_format(RDD::DataFormat p_format, PM4ColorFormat &r_format, PM4NumberType &r_numbers, PM4ChannelOrder &r_order) {
	r_order = PM4_CHANNELS_STANDARD;
	switch (p_format) {
		case RDD::DATA_FORMAT_R8G8B8A8_UNORM:
			r_format = PM4_COLOR_8_8_8_8;
			r_numbers = PM4_NUMBER_UNORM;
			return true;
		case RDD::DATA_FORMAT_R8G8B8A8_SRGB:
			r_format = PM4_COLOR_8_8_8_8;
			r_numbers = PM4_NUMBER_SRGB;
			return true;
		case RDD::DATA_FORMAT_B8G8R8A8_UNORM:
			r_format = PM4_COLOR_8_8_8_8;
			r_numbers = PM4_NUMBER_UNORM;
			r_order = PM4_CHANNELS_ALTERNATE;
			return true;
		case RDD::DATA_FORMAT_B8G8R8A8_SRGB:
			r_format = PM4_COLOR_8_8_8_8;
			r_numbers = PM4_NUMBER_SRGB;
			r_order = PM4_CHANNELS_ALTERNATE;
			return true;
		case RDD::DATA_FORMAT_R8_UNORM:
			r_format = PM4_COLOR_8;
			r_numbers = PM4_NUMBER_UNORM;
			return true;
		case RDD::DATA_FORMAT_R8G8_UNORM:
			r_format = PM4_COLOR_8_8;
			r_numbers = PM4_NUMBER_UNORM;
			return true;
		case RDD::DATA_FORMAT_R16_UNORM:
			r_format = PM4_COLOR_16;
			r_numbers = PM4_NUMBER_UNORM;
			return true;
		case RDD::DATA_FORMAT_R16_SFLOAT:
			r_format = PM4_COLOR_16;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		case RDD::DATA_FORMAT_R16G16_SFLOAT:
			r_format = PM4_COLOR_16_16;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_UNORM:
			r_format = PM4_COLOR_16_16_16_16;
			r_numbers = PM4_NUMBER_UNORM;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_SFLOAT:
			r_format = PM4_COLOR_16_16_16_16;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		case RDD::DATA_FORMAT_R32_SFLOAT:
			r_format = PM4_COLOR_32;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		case RDD::DATA_FORMAT_R32G32_SFLOAT:
			r_format = PM4_COLOR_32_32;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		case RDD::DATA_FORMAT_R32G32B32A32_SFLOAT:
			r_format = PM4_COLOR_32_32_32_32;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		case RDD::DATA_FORMAT_A2B10G10R10_UNORM_PACK32:
			r_format = PM4_COLOR_2_10_10_10;
			r_numbers = PM4_NUMBER_UNORM;
			return true;
		case RDD::DATA_FORMAT_B10G11R11_UFLOAT_PACK32:
			r_format = PM4_COLOR_10_11_11;
			r_numbers = PM4_NUMBER_FLOAT;
			return true;
		// The integer ones. (a pixel shader is compiled to write floats to
		// every target, so what one writes to these is not right yet: they
		// are cleared, and what is drawn to them by a shader that writes
		// nothing else than zeros and ones is as it was meant.)
		// TODO(agc): Pixel shaders that write integers, compiled for a target of them.
		case RDD::DATA_FORMAT_R8_UINT:
			r_format = PM4_COLOR_8;
			r_numbers = PM4_NUMBER_UINT;
			return true;
		case RDD::DATA_FORMAT_R16_UINT:
			r_format = PM4_COLOR_16;
			r_numbers = PM4_NUMBER_UINT;
			return true;
		case RDD::DATA_FORMAT_R32_UINT:
			r_format = PM4_COLOR_32;
			r_numbers = PM4_NUMBER_UINT;
			return true;
		case RDD::DATA_FORMAT_R8G8B8A8_UINT:
			r_format = PM4_COLOR_8_8_8_8;
			r_numbers = PM4_NUMBER_UINT;
			return true;
		default:
			// TODO(agc): The rest of the formats that the GPU draws to.
			return false;
	}
}

// What the GPU calls a format that depth is tested against, and whether it
// has a stencil with it (which is 8 bits, in memory of its own): false for a
// format that the GPU has no depth target of (those of 24 bits).
static bool depth_target_format(RDD::DataFormat p_format, PM4DepthFormat &r_format, uint32_t &r_depth_bytes, bool &r_stencil) {
	r_stencil = false;
	switch (p_format) {
		case RDD::DATA_FORMAT_D16_UNORM_S8_UINT:
			r_stencil = true;
			[[fallthrough]];
		case RDD::DATA_FORMAT_D16_UNORM:
			r_format = PM4_DEPTH_16;
			r_depth_bytes = 2;
			return true;
		case RDD::DATA_FORMAT_D32_SFLOAT_S8_UINT:
			r_stencil = true;
			[[fallthrough]];
		case RDD::DATA_FORMAT_D32_SFLOAT:
			r_format = PM4_DEPTH_32_FLOAT;
			r_depth_bytes = 4;
			return true;
		case RDD::DATA_FORMAT_S8_UINT:
			r_stencil = true;
			r_format = PM4_DEPTH_INVALID;
			r_depth_bytes = 0;
			return true;
		default:
			return false;
	}
}

// What the GPU calls a format that a shader reads (of a texture or of a
// vertex's attribute), with how many components it has and whether they are
// blue first: false for one that the driver has no name for yet.
static bool shader_format(RDD::DataFormat p_format, uint32_t &r_format, uint32_t &r_components, bool &r_blue_first) {
	r_blue_first = false;
	r_components = 4;
	switch (p_format) {
		case RDD::DATA_FORMAT_R8_UNORM:
			r_format = 1;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R8_SNORM:
			r_format = 2;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R8_UINT:
			r_format = 5;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R8_SINT:
			r_format = 6;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R8_SRGB:
			r_format = 128;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R8G8_UNORM:
			r_format = 14;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R8G8_SNORM:
			r_format = 15;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R8G8_UINT:
			r_format = 18;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R8G8_SINT:
			r_format = 19;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R8G8_SRGB:
			r_format = 129;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_B8G8R8A8_UNORM:
			r_blue_first = true;
			[[fallthrough]];
		case RDD::DATA_FORMAT_R8G8B8A8_UNORM:
		case RDD::DATA_FORMAT_A8B8G8R8_UNORM_PACK32:
			r_format = 56;
			return true;
		case RDD::DATA_FORMAT_R8G8B8A8_SNORM:
		case RDD::DATA_FORMAT_A8B8G8R8_SNORM_PACK32:
			r_format = 57;
			return true;
		case RDD::DATA_FORMAT_R8G8B8A8_UINT:
		case RDD::DATA_FORMAT_A8B8G8R8_UINT_PACK32:
			r_format = 60;
			return true;
		case RDD::DATA_FORMAT_R8G8B8A8_SINT:
		case RDD::DATA_FORMAT_A8B8G8R8_SINT_PACK32:
			r_format = 61;
			return true;
		case RDD::DATA_FORMAT_B8G8R8A8_SRGB:
			r_blue_first = true;
			[[fallthrough]];
		case RDD::DATA_FORMAT_R8G8B8A8_SRGB:
		case RDD::DATA_FORMAT_A8B8G8R8_SRGB_PACK32:
			r_format = 130;
			return true;
		case RDD::DATA_FORMAT_A2B10G10R10_UNORM_PACK32:
			r_format = 50;
			return true;
		case RDD::DATA_FORMAT_A2B10G10R10_UINT_PACK32:
			r_format = 54;
			return true;
		case RDD::DATA_FORMAT_R16_UNORM:
		case RDD::DATA_FORMAT_D16_UNORM:
		case RDD::DATA_FORMAT_D16_UNORM_S8_UINT:
			r_format = 7;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R16_SNORM:
			r_format = 8;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R16_UINT:
			r_format = 11;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R16_SINT:
			r_format = 12;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R16_SFLOAT:
			r_format = 13;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R16G16_UNORM:
			r_format = 23;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R16G16_SNORM:
			r_format = 24;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R16G16_UINT:
			r_format = 27;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R16G16_SINT:
			r_format = 28;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R16G16_SFLOAT:
			r_format = 29;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_UNORM:
			r_format = 65;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_SNORM:
			r_format = 66;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_UINT:
			r_format = 69;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_SINT:
			r_format = 70;
			return true;
		case RDD::DATA_FORMAT_R16G16B16A16_SFLOAT:
			r_format = 71;
			return true;
		case RDD::DATA_FORMAT_R32_UINT:
			r_format = 20;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R32_SINT:
			r_format = 21;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R32_SFLOAT:
		case RDD::DATA_FORMAT_D32_SFLOAT:
		case RDD::DATA_FORMAT_D32_SFLOAT_S8_UINT:
			// (a shader reads the depth of a depth and stencil texture.)
			r_format = 22;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_R32G32_UINT:
			r_format = 62;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R32G32_SINT:
			r_format = 63;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R32G32_SFLOAT:
			r_format = 64;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_R32G32B32_UINT:
			r_format = 72;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_R32G32B32_SINT:
			r_format = 73;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_R32G32B32_SFLOAT:
			r_format = 74;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_R32G32B32A32_UINT:
			r_format = 75;
			return true;
		case RDD::DATA_FORMAT_R32G32B32A32_SINT:
			r_format = 76;
			return true;
		case RDD::DATA_FORMAT_R32G32B32A32_SFLOAT:
			r_format = 77;
			return true;
		case RDD::DATA_FORMAT_B10G11R11_UFLOAT_PACK32:
			r_format = 36;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_E5B9G9R9_UFLOAT_PACK32:
			r_format = 132;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_BC1_RGB_UNORM_BLOCK:
			r_components = 3;
			[[fallthrough]];
		case RDD::DATA_FORMAT_BC1_RGBA_UNORM_BLOCK:
			r_format = 169;
			return true;
		case RDD::DATA_FORMAT_BC1_RGB_SRGB_BLOCK:
			r_components = 3;
			[[fallthrough]];
		case RDD::DATA_FORMAT_BC1_RGBA_SRGB_BLOCK:
			r_format = 170;
			return true;
		case RDD::DATA_FORMAT_BC2_UNORM_BLOCK:
			r_format = 171;
			return true;
		case RDD::DATA_FORMAT_BC2_SRGB_BLOCK:
			r_format = 172;
			return true;
		case RDD::DATA_FORMAT_BC3_UNORM_BLOCK:
			r_format = 173;
			return true;
		case RDD::DATA_FORMAT_BC3_SRGB_BLOCK:
			r_format = 174;
			return true;
		case RDD::DATA_FORMAT_BC4_UNORM_BLOCK:
			r_format = 175;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_BC4_SNORM_BLOCK:
			r_format = 176;
			r_components = 1;
			return true;
		case RDD::DATA_FORMAT_BC5_UNORM_BLOCK:
			r_format = 177;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_BC5_SNORM_BLOCK:
			r_format = 178;
			r_components = 2;
			return true;
		case RDD::DATA_FORMAT_BC6H_UFLOAT_BLOCK:
			r_format = 179;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_BC6H_SFLOAT_BLOCK:
			r_format = 180;
			r_components = 3;
			return true;
		case RDD::DATA_FORMAT_BC7_UNORM_BLOCK:
			r_format = 181;
			return true;
		case RDD::DATA_FORMAT_BC7_SRGB_BLOCK:
			r_format = 182;
			return true;
		default:
			// TODO(agc): The rest of the formats that the GPU reads (the packed
			// ones of 16 bits, and depth with stencil).
			return false;
	}
}

// How a shader is given the four components of what it reads, three bits
// each: one of those in memory, or a constant.
enum {
	SELECT_ZERO = 0,
	SELECT_ONE = 1,
	SELECT_X = 4,
	SELECT_Y = 5,
	SELECT_Z = 6,
	SELECT_W = 7,
};

// The components of a format in the order a shader has them, with one for
// the alpha that a format has none of and zero for its other colours.
static void format_selection(uint32_t p_components, bool p_blue_first, uint32_t *r_selection) {
	r_selection[0] = p_blue_first ? SELECT_Z : SELECT_X;
	r_selection[1] = p_components >= 2 ? SELECT_Y : SELECT_ZERO;
	r_selection[2] = p_components >= 3 ? (p_blue_first ? SELECT_X : SELECT_Z) : SELECT_ZERO;
	r_selection[3] = p_components >= 4 ? SELECT_W : SELECT_ONE;
}

// What every pipeline has of PM4_PA_CL_CLIP_CNTL: a depth of 0 to 1, and
// attributes that are clipped in straight lines.
static const uint32_t CLIP_CONTROL = (1u << 19) | (1u << 24);

static PM4BlendFactor blend_factor(RDD::BlendFactor p_factor) {
	switch (p_factor) {
		case RDD::BLEND_FACTOR_ZERO:
			return PM4_BLEND_ZERO;
		case RDD::BLEND_FACTOR_ONE:
			return PM4_BLEND_ONE;
		case RDD::BLEND_FACTOR_SRC_COLOR:
			return PM4_BLEND_SRC_COLOR;
		case RDD::BLEND_FACTOR_ONE_MINUS_SRC_COLOR:
			return PM4_BLEND_ONE_MINUS_SRC_COLOR;
		case RDD::BLEND_FACTOR_DST_COLOR:
			return PM4_BLEND_DST_COLOR;
		case RDD::BLEND_FACTOR_ONE_MINUS_DST_COLOR:
			return PM4_BLEND_ONE_MINUS_DST_COLOR;
		case RDD::BLEND_FACTOR_SRC_ALPHA:
			return PM4_BLEND_SRC_ALPHA;
		case RDD::BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:
			return PM4_BLEND_ONE_MINUS_SRC_ALPHA;
		case RDD::BLEND_FACTOR_DST_ALPHA:
			return PM4_BLEND_DST_ALPHA;
		case RDD::BLEND_FACTOR_ONE_MINUS_DST_ALPHA:
			return PM4_BLEND_ONE_MINUS_DST_ALPHA;
		case RDD::BLEND_FACTOR_CONSTANT_COLOR:
			return PM4_BLEND_CONSTANT_COLOR;
		case RDD::BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR:
			return PM4_BLEND_ONE_MINUS_CONSTANT_COLOR;
		case RDD::BLEND_FACTOR_CONSTANT_ALPHA:
			return PM4_BLEND_CONSTANT_ALPHA;
		case RDD::BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA:
			return PM4_BLEND_ONE_MINUS_CONSTANT_ALPHA;
		case RDD::BLEND_FACTOR_SRC_ALPHA_SATURATE:
			return PM4_BLEND_SRC_ALPHA_SATURATE;
		case RDD::BLEND_FACTOR_SRC1_COLOR:
			return PM4_BLEND_SRC1_COLOR;
		case RDD::BLEND_FACTOR_ONE_MINUS_SRC1_COLOR:
			return PM4_BLEND_ONE_MINUS_SRC1_COLOR;
		case RDD::BLEND_FACTOR_SRC1_ALPHA:
			return PM4_BLEND_SRC1_ALPHA;
		case RDD::BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA:
			return PM4_BLEND_ONE_MINUS_SRC1_ALPHA;
		default:
			return PM4_BLEND_ONE;
	}
}

static PM4BlendFunction blend_function(RDD::BlendOperation p_operation) {
	switch (p_operation) {
		case RDD::BLEND_OP_SUBTRACT:
			return PM4_COMBINE_SRC_MINUS_DST;
		case RDD::BLEND_OP_REVERSE_SUBTRACT:
			return PM4_COMBINE_DST_MINUS_SRC;
		case RDD::BLEND_OP_MINIMUM:
			return PM4_COMBINE_MIN_DST_SRC;
		case RDD::BLEND_OP_MAXIMUM:
			return PM4_COMBINE_MAX_DST_SRC;
		default:
			return PM4_COMBINE_DST_PLUS_SRC;
	}
}

// How the GPU numbers what is done to a stencil.
static uint32_t stencil_operation(RDD::StencilOperation p_operation) {
	switch (p_operation) {
		case RDD::STENCIL_OP_KEEP:
			return 0;
		case RDD::STENCIL_OP_ZERO:
			return 1;
		case RDD::STENCIL_OP_REPLACE:
			return 3;
		case RDD::STENCIL_OP_INCREMENT_AND_CLAMP:
			return 5;
		case RDD::STENCIL_OP_DECREMENT_AND_CLAMP:
			return 6;
		case RDD::STENCIL_OP_INVERT:
			return 7;
		case RDD::STENCIL_OP_INCREMENT_AND_WRAP:
			return 8;
		case RDD::STENCIL_OP_DECREMENT_AND_WRAP:
			return 9;
		default:
			return 0;
	}
}

static uint32_t low_address(const void *p_memory) {
	return (uint32_t)(uintptr_t)p_memory;
}

// The four words that a shader is given for a buffer: where it is and how
// many bytes it has (after Mesa's ac_build_raw_buffer_descriptor).
static void buffer_descriptor(const uint8_t *p_memory, uint64_t p_bytes, uint32_t *r_words) {
	uint64_t address = (uint64_t)(uintptr_t)p_memory;
	r_words[0] = (uint32_t)address;
	r_words[1] = (uint32_t)(address >> 32) & 0xFFFF;
	r_words[2] = (uint32_t)align_up(p_bytes, 4);
	// (its bytes as they are: four 32-bit words that are x, y, z and w, and
	// bytes past its end read as nothing.)
	r_words[3] = SELECT_X | (SELECT_Y << 3) | (SELECT_Z << 6) | (SELECT_W << 9) | (16u << 12) | (1u << 24) | (3u << 28);
}

/*****************/
/**** GENERIC ****/
/*****************/

Error RenderingDeviceDriverAGC::initialize(uint32_t p_device_index, uint32_t p_frame_count) {
	ERR_FAIL_COND_V_MSG(!agc_start(), ERR_CANT_CREATE, "The console's graphics library did not start.");

#ifndef AGC_NO_GPU
	for (uint64_t bytes : MEMORY_BYTES) {
		memory.base = (uint8_t *)agc_memory_map(bytes, (void *)(uintptr_t)MEMORY_ADDRESS);
		if (memory.base != nullptr) {
			memory.bytes = bytes;
			break;
		}
	}
	ERR_FAIL_NULL_V_MSG(memory.base, ERR_OUT_OF_MEMORY, "The console has no memory for its GPU.");
	memory.unused.push_back({ 0, memory.bytes });
	// (a shader makes an address of 32 bits that it is given and the rest that
	// it was compiled with: all of the memory is to be where it looks.)
	uint64_t first = (uint64_t)(uintptr_t)memory.base;
	uint64_t last = first + memory.bytes - 1;
	ERR_FAIL_COND_V_MSG((first >> 32) != AGC_SHADER_ADDRESS_HIGH || (last >> 32) != AGC_SHADER_ADDRESS_HIGH, ERR_CANT_CREATE, vformat("The memory that the GPU reads is at 0x%x, where shaders do not look for it.", first));
#endif
	frame_count = MAX(p_frame_count, 1u);

	// (a stream that the GPU was given is kept for as long as the engine keeps
	// what a frame used, and a frame more.)
	retired_segments = p_frame_count + 1;

	labels = (uint32_t *)_memory_allocate(LABEL_MAX * sizeof(uint32_t), Memory::GRANULARITY, &labels_bytes);
	ERR_FAIL_NULL_V_MSG(labels, ERR_OUT_OF_MEMORY, "The console has no memory for what its GPU tells the driver.");
	memset(labels, 0, LABEL_MAX * sizeof(uint32_t));

	clear_vertex_shader_created = agc_shader_create(&clear_vertex_shader, AGC_SHADER_VERTEX, clear_vertex_code, sizeof(clear_vertex_code));
	if (!clear_vertex_shader_created) {
		ERR_PRINT("The console did not take the shader that render targets are cleared with.");
	}

	return OK;
}

/****************/
/**** MEMORY ****/
/****************/

uint8_t *RenderingDeviceDriverAGC::_memory_allocate(uint64_t p_bytes, uint64_t p_alignment, uint64_t *r_bytes) {
	uint64_t bytes = align_up(MAX(p_bytes, (uint64_t)1), Memory::GRANULARITY);
	uint64_t alignment = MAX(p_alignment, Memory::GRANULARITY);

#ifdef AGC_NO_GPU
	// (no GPU reads it, so it may be anywhere. What a GPU would have written
	// to it is read as zero.)
	uint8_t *allocated = (uint8_t *)::Memory::alloc_aligned_static(bytes, alignment);
	if (allocated != nullptr) {
		memset(allocated, 0, bytes);
		*r_bytes = bytes;
	}
	return allocated;
#else
	MutexLock lock(memory.mutex);
	// (the region starts on a multiple of any alignment asked for here, so
	// what is aligned from its start is aligned.)
	for (uint32_t i = 0; i < memory.unused.size(); i++) {
		const Memory::Range range = memory.unused[i];
		uint64_t start = align_up(range.offset, alignment);
		if (start + bytes > range.offset + range.bytes) {
			continue;
		}
		uint64_t before = start - range.offset;
		uint64_t after = range.offset + range.bytes - (start + bytes);
		if (before > 0 && after > 0) {
			memory.unused[i].bytes = before;
			memory.unused.insert(i + 1, { start + bytes, after });
		} else if (before > 0) {
			memory.unused[i].bytes = before;
		} else if (after > 0) {
			memory.unused[i] = { start + bytes, after };
		} else {
			memory.unused.remove_at(i);
		}
		memory.used += bytes;
		*r_bytes = bytes;
		return memory.base + start;
	}
	return nullptr;
#endif
}

void RenderingDeviceDriverAGC::_memory_free(uint8_t *p_memory, uint64_t p_bytes) {
	if (p_memory == nullptr || p_bytes == 0) {
		return;
	}
#ifdef AGC_NO_GPU
	::Memory::free_aligned_static(p_memory);
#else
	uint64_t offset = p_memory - memory.base;

	MutexLock lock(memory.mutex);
	uint32_t at = 0;
	while (at < memory.unused.size() && memory.unused[at].offset < offset) {
		at++;
	}
	memory.unused.insert(at, { offset, p_bytes });
	// What is unused beside it becomes one with it.
	if (at + 1 < memory.unused.size() && memory.unused[at].offset + memory.unused[at].bytes == memory.unused[at + 1].offset) {
		memory.unused[at].bytes += memory.unused[at + 1].bytes;
		memory.unused.remove_at(at + 1);
	}
	if (at > 0 && memory.unused[at - 1].offset + memory.unused[at - 1].bytes == memory.unused[at].offset) {
		memory.unused[at - 1].bytes += memory.unused[at].bytes;
		memory.unused.remove_at(at);
	}
	memory.used -= p_bytes;
#endif
}

/*****************/
/**** BUFFERS ****/
/*****************/

RDD::BufferID RenderingDeviceDriverAGC::buffer_create(uint64_t p_size, BitField<BufferUsageBits> p_usage, MemoryAllocationType p_allocation_type, uint64_t p_frames_drawn) {
	// (all of the memory is the program's as much as the GPU's, so where a
	// buffer is asked to be makes no difference.)
	BufferInfo *buffer = memnew(BufferInfo);
	if (p_usage.has_flag(BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT)) {
		buffer->frames = frame_count;
	}
	buffer->frame_bytes = align_up(MAX(p_size, (uint64_t)1), Memory::GRANULARITY);
	buffer->memory = _memory_allocate(buffer->frame_bytes * buffer->frames, Memory::GRANULARITY, &buffer->bytes);
	if (buffer->memory == nullptr) {
		memdelete(buffer);
		ERR_FAIL_V_MSG(BufferID(), "Out of the memory that the GPU reads.");
	}
	buffer->size = p_size;
	buffer->usage = p_usage;
	return BufferID(buffer);
}

bool RenderingDeviceDriverAGC::buffer_set_texel_format(BufferID p_buffer, DataFormat p_format) {
	BufferInfo *buffer = (BufferInfo *)p_buffer.id;
	buffer->texel_format = p_format;
	return true;
}

void RenderingDeviceDriverAGC::buffer_free(BufferID p_buffer) {
	BufferInfo *buffer = (BufferInfo *)p_buffer.id;
	_memory_free(buffer->memory, buffer->bytes);
	memdelete(buffer);
}

uint64_t RenderingDeviceDriverAGC::buffer_get_allocation_size(BufferID p_buffer) {
	const BufferInfo *buffer = (const BufferInfo *)p_buffer.id;
	return buffer->bytes;
}

uint8_t *RenderingDeviceDriverAGC::buffer_map(BufferID p_buffer) {
	const BufferInfo *buffer = (const BufferInfo *)p_buffer.id;
	return buffer->memory;
}

void RenderingDeviceDriverAGC::buffer_unmap(BufferID p_buffer) {
}

uint8_t *RenderingDeviceDriverAGC::buffer_persistent_map_advance(BufferID p_buffer, uint64_t p_frames_drawn) {
	// (the memory after the one that the frame before was given, which the
	// GPU may yet be reading.)
	BufferInfo *buffer = (BufferInfo *)p_buffer.id;
	buffer->frame = (buffer->frame + 1) % buffer->frames;
	return buffer->memory + buffer->frame * buffer->frame_bytes;
}

uint64_t RenderingDeviceDriverAGC::buffer_get_dynamic_offsets(Span<BufferID> p_buffers) {
	// Two bits for each of the buffers that are written every frame: which of
	// its frames' memory it is at (see command_render_bind_vertex_buffers).
	uint64_t mask = 0;
	uint64_t shift = 0;
	for (const BufferID &id : p_buffers) {
		const BufferInfo *buffer = (const BufferInfo *)id.id;
		if (buffer->frames <= 1) {
			continue;
		}
		mask |= (uint64_t)(buffer->frame & 3) << shift;
		shift += 2;
	}
	return mask;
}

uint64_t RenderingDeviceDriverAGC::buffer_get_device_address(BufferID p_buffer) {
	const BufferInfo *buffer = (const BufferInfo *)p_buffer.id;
	return (uint64_t)(uintptr_t)buffer->memory;
}

/*****************/
/**** TEXTURE ****/
/*****************/

void RenderingDeviceDriverAGC::_texture_layout(TextureInfo *p_texture) const {
	const TextureFormat &format = p_texture->format;
	uint32_t block_width = 1, block_height = 1;
	get_compressed_image_format_block_dimensions(format.format, block_width, block_height);
	bool compressed = block_width > 1 || block_height > 1;
	uint32_t unit_bytes = compressed ? get_compressed_image_format_block_byte_size(format.format) : get_image_format_pixel_size(format.format);
	// TODO(agc): A texture with more than one sample a texel has its samples
	// where the GPU looks for them; here it only has the room for them.
	uint32_t samples = 1u << (uint32_t)format.samples;

	// A texture that depth is tested against has its texels as the GPU's
	// depth target has them: in blocks of 64 KiB that the depth of a whole
	// number of fills (128 by 128 texels of four bytes, 256 by 128 of two),
	// the layers one after another, and after them all the stencil of each
	// layer in blocks of its own (256 by 256 texels). It has one level of
	// detail, and its texels are not in rows for the program to read.
	PM4DepthFormat depth_format = PM4_DEPTH_INVALID;
	uint32_t depth_bytes = 0;
	bool stencil = false;
	if ((format.usage_bits & TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) && depth_target_format(format.format, depth_format, depth_bytes, stencil)) {
		if (format.mipmaps > 1) {
			ERR_PRINT_ONCE("The AGC driver has one level of detail of a texture that depth is tested against.");
		}
		p_texture->tile_mode = PM4_TILE_DEPTH;
		p_texture->levels.resize(1);
		TextureLevel &level = p_texture->levels[0];
		level.width = MAX(format.width, 1u);
		level.height = MAX(format.height, 1u);
		level.depth = 1;
		level.rows = level.height;
		level.bytes = depth_bytes == 0 ? 0 : align_up(level.width, depth_bytes == 2 ? 256 : 128) * align_up(level.height, 128) * depth_bytes * samples;
		p_texture->layer_bytes = level.bytes;
		p_texture->stencil_layer_bytes = stencil ? align_up(level.width, 256) * align_up(level.height, 256) * samples : 0;
		return;
	}

	// The GPU's arrangement that has rows one after another (after Mesa's
	// Gfx10Lib::HwlComputeSurfaceInfoLinear): each row a multiple of
	// PITCH_BYTES, the smallest level of detail first and the largest last,
	// with nothing between them. A 3D texture is as many layers as it is deep,
	// and a smaller level of it uses the first of them.
	// The room that a level has is that of the largest level's texels (or
	// blocks of them) halved and rounded up, which is a row and a column more
	// than the level has where a size is odd (Mesa's GetMipSize): a texture
	// whose sizes are not powers of two had its levels elsewhere than the GPU
	// reads them without it.
	// TODO(agc): The GPU's arrangements in tiles, which it samples faster.
	uint32_t pitch_units = MAX(PITCH_BYTES / MAX(unit_bytes, 1u), 1u);
	uint32_t units = (MAX(format.width, 1u) + block_width - 1) / block_width;
	uint32_t unit_rows = (MAX(format.height, 1u) + block_height - 1) / block_height;
	p_texture->levels.resize(MAX(format.mipmaps, 1u));
	uint64_t offset = 0;
	for (uint32_t i = p_texture->levels.size(); i-- > 0;) {
		TextureLevel &level = p_texture->levels[i];
		level.width = MAX(format.width >> i, 1u);
		level.height = MAX(format.height >> i, 1u);
		level.depth = MAX(format.depth >> i, 1u);
		uint32_t round = (1u << i) - 1;
		level.row_pitch = (uint32_t)align_up((units + round) >> i, pitch_units) * unit_bytes * samples;
		level.rows = (level.height + block_height - 1) / block_height;
		level.offset = offset;
		level.bytes = (uint64_t)level.row_pitch * ((unit_rows + round) >> i);
		offset += level.bytes;
	}
	p_texture->layer_bytes = offset;
}

uint8_t *RenderingDeviceDriverAGC::_texture_rows(const TextureInfo *p_texture, uint32_t p_level, uint32_t p_layer, uint32_t p_slice) {
	return p_texture->memory + (uint64_t)(p_texture->base_layer + p_layer + p_slice) * p_texture->layer_bytes + p_texture->levels[p_level].offset;
}

// The eight words (after Mesa's ac_build_texture_descriptor, for a GPU of this
// generation, and ac_set_mutable_tex_desc_fields).
void RenderingDeviceDriverAGC::_texture_descriptor(const TextureInfo *p_texture, bool p_storage, uint32_t *r_words) const {
	memset(r_words, 0, 8 * sizeof(uint32_t));
	const TextureFormat &format = p_texture->format;
	DataFormat data_format = p_texture->view.format != DATA_FORMAT_MAX ? p_texture->view.format : format.format;
	uint32_t gpu_format = 0, components = 4;
	bool blue_first = false;
	if (!shader_format(data_format, gpu_format, components, blue_first)) {
		// (all zeros is no texture, which reads as zeros.)
		ERR_PRINT_ONCE(vformat("The AGC driver has no name for the texture format %d: a texture of it reads as nothing.", (int)data_format));
		return;
	}

	// What the shader gets of each component: the format's own order, and
	// over it what the view asks for.
	uint32_t in_format[4];
	format_selection(components, blue_first, in_format);
	const TextureSwizzle asked[4] = { p_texture->view.swizzle_r, p_texture->view.swizzle_g, p_texture->view.swizzle_b, p_texture->view.swizzle_a };
	uint32_t selection[4];
	for (uint32_t i = 0; i < 4; i++) {
		switch (asked[i]) {
			case TEXTURE_SWIZZLE_ZERO:
				selection[i] = SELECT_ZERO;
				break;
			case TEXTURE_SWIZZLE_ONE:
				selection[i] = SELECT_ONE;
				break;
			case TEXTURE_SWIZZLE_R:
				selection[i] = in_format[0];
				break;
			case TEXTURE_SWIZZLE_G:
				selection[i] = in_format[1];
				break;
			case TEXTURE_SWIZZLE_B:
				selection[i] = in_format[2];
				break;
			case TEXTURE_SWIZZLE_A:
				selection[i] = in_format[3];
				break;
			default:
				selection[i] = in_format[i];
				break;
		}
	}

	// The kinds of texture, as the GPU numbers them.
	uint32_t kind = 9; // 2D.
	uint32_t depth = 0;
	uint32_t first_layer = p_texture->base_layer;
	uint32_t last_layer = p_texture->base_layer + MAX(p_texture->layers, 1u) - 1;
	switch (format.texture_type) {
		case TEXTURE_TYPE_1D:
			kind = 8;
			break;
		case TEXTURE_TYPE_2D:
			kind = 9;
			break;
		case TEXTURE_TYPE_3D:
			kind = 10;
			break;
		case TEXTURE_TYPE_CUBE:
			kind = 11;
			break;
		case TEXTURE_TYPE_1D_ARRAY:
			kind = 12;
			break;
		case TEXTURE_TYPE_2D_ARRAY:
			kind = 13;
			break;
		case TEXTURE_TYPE_CUBE_ARRAY:
			// (a cube whose depth is how many cubes it has.)
			kind = 11;
			break;
		default:
			break;
	}
	if (p_storage && kind == 11) {
		// (a cube is written to as the layers it is.)
		kind = 13;
	}
	if (kind == 10) {
		depth = MAX(format.depth, 1u) - 1;
		first_layer = 0;
	} else if (kind == 11 && format.texture_type == TEXTURE_TYPE_CUBE_ARRAY) {
#ifdef PS5_EMULATOR_ENABLED
		// (an emulator makes a picture of as many layers as this says, where
		// the GPU is told how many cubes there are.)
		depth = last_layer;
#else
		depth = MAX(p_texture->layers / 6, 1u) - 1;
#endif
	} else {
		// (a part of a texture that has layers is layers of it, if only one.)
		if ((kind == 8 || kind == 9) && format.array_layers > 1) {
			kind = kind == 8 ? 12 : 13;
		}
		depth = last_layer;
	}

	uint32_t width = MAX(format.width, 1u) - 1;
	uint32_t height = MAX(format.height, 1u) - 1;
	uint32_t first_level = p_texture->base_mipmap;
	uint32_t last_level = p_texture->base_mipmap + MAX(p_texture->mipmaps, 1u) - 1;
	uint64_t address = (uint64_t)(uintptr_t)p_texture->memory;

	r_words[0] = (uint32_t)(address >> 8);
	r_words[1] = ((uint32_t)(address >> 40) & 0xFF) | (gpu_format << 20) | ((width & 3) << 30);
	r_words[2] = (width >> 2) | (height << 14) | (1u << 31);
#ifdef PS5_EMULATOR_ENABLED
	// (an emulator takes the last bit, which Mesa sets for this GPU, as one
	// that a texture of depth, or one that a shader writes, must not have.)
	if (p_texture->tile_mode == PM4_TILE_DEPTH || p_storage) {
		r_words[2] &= ~(1u << 31);
	}
#endif
	r_words[3] = selection[0] | (selection[1] << 3) | (selection[2] << 6) | (selection[3] << 9) | (first_level << 12) | (last_level << 16) | ((uint32_t)p_texture->tile_mode << 20) | (kind << 28);
	// (which of the format's components a border's colour is given in the
	// order of: blue first, or as they are.)
#ifdef PS5_EMULATOR_ENABLED
	// (an emulator has a texture that a shader writes say nothing of it.)
	if (blue_first && !p_storage) {
		r_words[3] |= 2u << 25;
	}
#else
	if (blue_first) {
		r_words[3] |= 2u << 25;
	}
#endif
	r_words[4] = depth | (first_layer << 16);
	r_words[5] = ((p_texture->levels.size() - 1) << 4) | (4u << 20);
}

RDD::TextureID RenderingDeviceDriverAGC::texture_create(const TextureFormat &p_format, const TextureView &p_view) {
	TextureInfo *texture = memnew(TextureInfo);
	texture->format = p_format;
	texture->view = p_view;
	texture->layers = MAX(p_format.array_layers, 1u);
	texture->mipmaps = MAX(p_format.mipmaps, 1u);
	_texture_layout(texture);
	uint64_t slices = (uint64_t)texture->layers * MAX(p_format.depth, 1u);
	// (the GPU's own arrangements start where a block of theirs does.)
	uint64_t alignment = texture->tile_mode == PM4_TILE_LINEAR ? Memory::GRANULARITY : (uint64_t)AGC_MEMORY_ALIGNMENT;
	texture->stencil_offset = texture->layer_bytes * slices;
	texture->memory = _memory_allocate((texture->layer_bytes + texture->stencil_layer_bytes) * slices, alignment, &texture->bytes);
	if (texture->memory == nullptr) {
		memdelete(texture);
		ERR_FAIL_V_MSG(TextureID(), "Out of the memory that the GPU reads.");
	}
	return TextureID(texture);
}

RDD::TextureSamples RenderingDeviceDriverAGC::texture_get_nearest_supported_samples(const TextureFormat &p_format) {
	// One sample a texel is all there is, so the renderers never make a
	// target of more (a viewport that asks for MSAA is drawn without).
	// TODO(agc): More samples. A target of them is not one whose rows are in
	// order (the GPU has none such, and an emulator stops at one), so it
	// needs the GPU's arrangement in tiles (_texture_layout has only the
	// screen's and the depth targets'), with the samples of a texel together.
	// Its samples are averaged into a texture of one sample either by the
	// GPU's own resolve (the colour control register's mode 3, drawing a
	// rectangle with the target as the first colour target and the texture as
	// the second: after Mesa's radv_meta_resolve_hardware_image), which is
	// only for a texture in tiles like the target's, of the same format, or
	// by a pixel shader that reads each sample (after Mesa's
	// radv_meta_resolve_fragment_image), which is code of the GPU's to have
	// from the shaders' compiler when the engine is built. The shaders are
	// compiled for one sample a pixel as well (see compiler/README.md).
	return TEXTURE_SAMPLES_1;
}

RDD::TextureID RenderingDeviceDriverAGC::texture_create_from_extension(uint64_t p_native_texture, TextureType p_type, DataFormat p_format, uint32_t p_array_layers, bool p_depth_stencil, uint32_t p_mipmaps) {
	// TODO(agc): There is no texture of the system's to be given: one of another library's would be its memory and its layout.
	ERR_FAIL_V_MSG(TextureID(), "Textures of other libraries are not supported by the AGC driver.");
}

RDD::TextureID RenderingDeviceDriverAGC::texture_create_shared(TextureID p_original_texture, const TextureView &p_view) {
	const TextureInfo *original = (const TextureInfo *)p_original_texture.id;
	TextureInfo *texture = memnew(TextureInfo);
	*texture = *original;
	// (the memory is the original's.)
	texture->bytes = 0;
	texture->view = p_view;
	return TextureID(texture);
}

RDD::TextureID RenderingDeviceDriverAGC::texture_create_shared_from_slice(TextureID p_original_texture, const TextureView &p_view, TextureSliceType p_slice_type, uint32_t p_layer, uint32_t p_layers, uint32_t p_mipmap, uint32_t p_mipmaps) {
	const TextureInfo *original = (const TextureInfo *)p_original_texture.id;
	TextureInfo *texture = memnew(TextureInfo);
	*texture = *original;
	texture->bytes = 0;
	texture->view = p_view;
	texture->base_layer = original->base_layer + p_layer;
	texture->layers = p_layers;
	texture->base_mipmap = original->base_mipmap + p_mipmap;
	texture->mipmaps = p_mipmaps;
	// (what kind of texture the part is to a shader.)
	switch (p_slice_type) {
		case TEXTURE_SLICE_2D:
			texture->format.texture_type = TEXTURE_TYPE_2D;
			break;
		case TEXTURE_SLICE_CUBEMAP:
			texture->format.texture_type = TEXTURE_TYPE_CUBE;
			break;
		case TEXTURE_SLICE_3D:
			texture->format.texture_type = TEXTURE_TYPE_3D;
			break;
		case TEXTURE_SLICE_2D_ARRAY:
			texture->format.texture_type = TEXTURE_TYPE_2D_ARRAY;
			break;
		default:
			break;
	}
	return TextureID(texture);
}

void RenderingDeviceDriverAGC::texture_free(TextureID p_texture) {
	TextureInfo *texture = (TextureInfo *)p_texture.id;
	_memory_free(texture->memory, texture->bytes);
	memdelete(texture);
}

uint64_t RenderingDeviceDriverAGC::texture_get_allocation_size(TextureID p_texture) {
	const TextureInfo *texture = (const TextureInfo *)p_texture.id;
	return texture->bytes;
}

void RenderingDeviceDriverAGC::texture_get_copyable_layout(TextureID p_texture, const TextureSubresource &p_subresource, TextureCopyableLayout *r_layout) {
	const TextureInfo *texture = (const TextureInfo *)p_texture.id;
	*r_layout = {};
	ERR_FAIL_UNSIGNED_INDEX(p_subresource.mipmap, texture->levels.size());
	// (a buffer that a level is copied to or from has the level's own rows,
	// and those of each slice of a 3D texture after the slice before.)
	const TextureLevel &level = texture->levels[p_subresource.mipmap];
	r_layout->size = (uint64_t)level.row_pitch * level.rows * level.depth;
	r_layout->row_pitch = level.row_pitch;
}

Vector<uint8_t> RenderingDeviceDriverAGC::texture_get_data(TextureID p_texture, uint32_t p_layer) {
	const TextureInfo *texture = (const TextureInfo *)p_texture.id;
	const TextureFormat &format = texture->format;
	ERR_FAIL_COND_V_MSG(texture->tile_mode != PM4_TILE_LINEAR, Vector<uint8_t>(), "Only a texture whose rows are in order can be read.");

	// The levels of detail of the layer, one after another, with nothing
	// between their rows.
	uint32_t width = 0, height = 0, depth = 0;
	uint32_t total = get_image_format_required_size(format.format, format.width, format.height, format.depth, texture->levels.size(), &width, &height, &depth);
	Vector<uint8_t> data;
	data.resize(total);
	uint8_t *write = data.ptrw();
	uint32_t written = 0;
	for (uint32_t i = 0; i < texture->levels.size(); i++) {
		const TextureLevel &level = texture->levels[i];
		uint32_t upto = get_image_format_required_size(format.format, format.width, format.height, format.depth, i + 1, &width, &height, &depth);
		uint32_t rows = level.rows * level.depth;
		uint32_t row_bytes = rows > 0 ? (upto - written) / rows : 0;
		for (uint32_t slice = 0; slice < level.depth; slice++) {
			const uint8_t *from = _texture_rows(texture, i, p_layer, slice);
			for (uint32_t row = 0; row < level.rows; row++) {
				memcpy(write + written + (slice * level.rows + row) * row_bytes, from + (uint64_t)row * level.row_pitch, MIN(row_bytes, level.row_pitch));
			}
		}
		written = upto;
	}
	return data;
}

#ifdef PS5_EMULATOR_ENABLED
// An emulator stops at a shader that reads single texels of a format of
// signed integers, or writes them to one of more than one component, which
// the GPU has: what computes with such a texture is not run there (the
// engine's is the signed distance field of a 2D viewport, which stays empty).
static bool emulator_lacks_storage_format(RDD::DataFormat p_format) {
	switch (p_format) {
		case RDD::DATA_FORMAT_R8_SINT:
		case RDD::DATA_FORMAT_R8G8_SINT:
		case RDD::DATA_FORMAT_R8G8B8A8_SINT:
		case RDD::DATA_FORMAT_A8B8G8R8_SINT_PACK32:
		case RDD::DATA_FORMAT_R16G16_SINT:
		case RDD::DATA_FORMAT_R16G16B16A16_SINT:
		case RDD::DATA_FORMAT_R32G32_SINT:
		case RDD::DATA_FORMAT_R32G32B32A32_SINT:
			return true;
		default:
			return false;
	}
}
#endif

// Whether a compute shader can read and write single texels of a format
// (after Mesa's radv_is_storage_image_format_supported, for the console's
// kind of GPU): the formats of 8, 16 and 32 bits a component and the packed
// ones, as anything but sRGB.
static bool storage_format(RDD::DataFormat p_format) {
	switch (p_format) {
		case RDD::DATA_FORMAT_R8_UNORM:
		case RDD::DATA_FORMAT_R8_SNORM:
		case RDD::DATA_FORMAT_R8_UINT:
		case RDD::DATA_FORMAT_R8_SINT:
		case RDD::DATA_FORMAT_R8G8_UNORM:
		case RDD::DATA_FORMAT_R8G8_SNORM:
		case RDD::DATA_FORMAT_R8G8_UINT:
		case RDD::DATA_FORMAT_R8G8_SINT:
		case RDD::DATA_FORMAT_R8G8B8A8_UNORM:
		case RDD::DATA_FORMAT_R8G8B8A8_SNORM:
		case RDD::DATA_FORMAT_R8G8B8A8_UINT:
		case RDD::DATA_FORMAT_R8G8B8A8_SINT:
		case RDD::DATA_FORMAT_B8G8R8A8_UNORM:
		case RDD::DATA_FORMAT_A8B8G8R8_UNORM_PACK32:
		case RDD::DATA_FORMAT_A8B8G8R8_SNORM_PACK32:
		case RDD::DATA_FORMAT_A8B8G8R8_UINT_PACK32:
		case RDD::DATA_FORMAT_A8B8G8R8_SINT_PACK32:
		case RDD::DATA_FORMAT_A2B10G10R10_UNORM_PACK32:
		case RDD::DATA_FORMAT_A2B10G10R10_UINT_PACK32:
		case RDD::DATA_FORMAT_R16_UNORM:
		case RDD::DATA_FORMAT_R16_SNORM:
		case RDD::DATA_FORMAT_R16_UINT:
		case RDD::DATA_FORMAT_R16_SINT:
		case RDD::DATA_FORMAT_R16_SFLOAT:
		case RDD::DATA_FORMAT_R16G16_UNORM:
		case RDD::DATA_FORMAT_R16G16_SNORM:
		case RDD::DATA_FORMAT_R16G16_UINT:
		case RDD::DATA_FORMAT_R16G16_SINT:
		case RDD::DATA_FORMAT_R16G16_SFLOAT:
		case RDD::DATA_FORMAT_R16G16B16A16_UNORM:
		case RDD::DATA_FORMAT_R16G16B16A16_SNORM:
		case RDD::DATA_FORMAT_R16G16B16A16_UINT:
		case RDD::DATA_FORMAT_R16G16B16A16_SINT:
		case RDD::DATA_FORMAT_R16G16B16A16_SFLOAT:
		case RDD::DATA_FORMAT_R32_UINT:
		case RDD::DATA_FORMAT_R32_SINT:
		case RDD::DATA_FORMAT_R32_SFLOAT:
		case RDD::DATA_FORMAT_R32G32_UINT:
		case RDD::DATA_FORMAT_R32G32_SINT:
		case RDD::DATA_FORMAT_R32G32_SFLOAT:
		case RDD::DATA_FORMAT_R32G32B32A32_UINT:
		case RDD::DATA_FORMAT_R32G32B32A32_SINT:
		case RDD::DATA_FORMAT_R32G32B32A32_SFLOAT:
		case RDD::DATA_FORMAT_B10G11R11_UFLOAT_PACK32:
		case RDD::DATA_FORMAT_E5B9G9R9_UFLOAT_PACK32:
			return true;
		default:
			return false;
	}
}

BitField<RDD::TextureUsageBits> RenderingDeviceDriverAGC::texture_get_usages_supported_by_format(DataFormat p_format, bool p_cpu_readable) {
	// What the GPU does with a format (as Mesa's radv_formats.c has it for the
	// console's kind of GPU), less what the driver has yet to name for it.
	BitField<TextureUsageBits> supported = {};
	if (format_has_depth(p_format) || format_has_stencil(p_format)) {
		PM4DepthFormat depth_format;
		uint32_t depth_bytes = 0;
		bool stencil = false;
		if (!depth_target_format(p_format, depth_format, depth_bytes, stencil)) {
			// (the GPU has no depth of 24 bits, and no stencil without depth.)
			return supported;
		}
		supported.set_flag(TEXTURE_USAGE_SAMPLING_BIT);
		supported.set_flag(TEXTURE_USAGE_CPU_READ_BIT);
		supported.set_flag(TEXTURE_USAGE_CAN_UPDATE_BIT);
		supported.set_flag(TEXTURE_USAGE_CAN_COPY_FROM_BIT);
		supported.set_flag(TEXTURE_USAGE_CAN_COPY_TO_BIT);
		supported.set_flag(TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
		return supported;
	}

	// A format that no shader reads is one that the GPU has no texture of:
	// those of three components (which it has for a vertex's attributes
	// only), and the compressed ones that are not its own (ETC and ASTC).
	uint32_t shader_name = 0, components = 0;
	bool blue_first = false;
	bool attribute_only = p_format == DATA_FORMAT_R32G32B32_UINT || p_format == DATA_FORMAT_R32G32B32_SINT || p_format == DATA_FORMAT_R32G32B32_SFLOAT;
	if (!shader_format(p_format, shader_name, components, blue_first) || attribute_only) {
		return supported;
	}
	supported.set_flag(TEXTURE_USAGE_SAMPLING_BIT);
	supported.set_flag(TEXTURE_USAGE_CPU_READ_BIT);
	supported.set_flag(TEXTURE_USAGE_CAN_UPDATE_BIT);
	supported.set_flag(TEXTURE_USAGE_CAN_COPY_FROM_BIT);
	supported.set_flag(TEXTURE_USAGE_CAN_COPY_TO_BIT);

	PM4ColorFormat color_format;
	PM4NumberType numbers;
	PM4ChannelOrder order;
	if (color_target_format(p_format, color_format, numbers, order)) {
		supported.set_flag(TEXTURE_USAGE_COLOR_ATTACHMENT_BIT);
		supported.set_flag(TEXTURE_USAGE_INPUT_ATTACHMENT_BIT);
	}
	if (storage_format(p_format)) {
		supported.set_flag(TEXTURE_USAGE_STORAGE_BIT);
		// (a shader's atomic operations are on whole words.)
		if (p_format == DATA_FORMAT_R32_UINT || p_format == DATA_FORMAT_R32_SINT) {
			supported.set_flag(TEXTURE_USAGE_STORAGE_ATOMIC_BIT);
		}
	}
	return supported;
}

bool RenderingDeviceDriverAGC::texture_can_make_shared_with_format(TextureID p_texture, DataFormat p_format, bool &r_raw_reinterpretation) {
	// (a view of a texture is its memory with another format's name.)
	r_raw_reinterpretation = false;
	return true;
}

/*****************/
/**** SAMPLER ****/
/*****************/

// How the GPU numbers what a sampler does with a coordinate outside of 0 to 1.
static uint32_t sampler_repeat(RDD::SamplerRepeatMode p_mode) {
	switch (p_mode) {
		case RDD::SAMPLER_REPEAT_MODE_REPEAT:
			return 0;
		case RDD::SAMPLER_REPEAT_MODE_MIRRORED_REPEAT:
			return 1;
		case RDD::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE:
			return 2;
		case RDD::SAMPLER_REPEAT_MODE_MIRROR_CLAMP_TO_EDGE:
			return 3;
		case RDD::SAMPLER_REPEAT_MODE_CLAMP_TO_BORDER:
			return 6;
		default:
			return 2;
	}
}

// A level of detail as the GPU has it in a sampler: in 256ths.
static uint32_t sampler_level(float p_level) {
	return (uint32_t)(CLAMP(p_level, 0.0f, 15.0f) * 256.0f);
}

RDD::SamplerID RenderingDeviceDriverAGC::sampler_create(const SamplerState &p_state) {
	SamplerInfo *sampler = memnew(SamplerInfo);
	sampler->state = p_state;

	// The four words that a shader is given for a sampler (after Mesa's
	// ac_build_sampler_descriptor, with what radv_sampler_init gives it).
	uint32_t anisotropy = 0;
	if (p_state.use_anisotropy && p_state.anisotropy_max > 1.0f) {
		// (as a power of two, of 16 at most.)
		uint32_t most = (uint32_t)MIN(p_state.anisotropy_max, 16.0f);
		while ((2u << anisotropy) <= most) {
			anisotropy++;
		}
	}
	// (nearest is 0 and linear 1, and 2 more with anisotropy.)
	uint32_t magnify = (p_state.mag_filter == SAMPLER_FILTER_LINEAR ? 1 : 0) | (anisotropy > 0 ? 2 : 0);
	uint32_t minify = (p_state.min_filter == SAMPLER_FILTER_LINEAR ? 1 : 0) | (anisotropy > 0 ? 2 : 0);
	// (between levels of detail: the nearest is 1 and a blend of two is 2.)
	uint32_t between = p_state.mip_filter == SAMPLER_FILTER_LINEAR ? 2 : 1;
	bool nearest = p_state.mag_filter == SAMPLER_FILTER_NEAREST && p_state.min_filter == SAMPLER_FILTER_NEAREST;
	uint32_t compare = p_state.enable_compare ? (uint32_t)p_state.compare_op : 0;
	int32_t bias = (int32_t)(CLAMP(p_state.lod_bias, -32.0f, 31.0f) * 256.0f);
	uint32_t border = 0;
	switch (p_state.border_color) {
		case SAMPLER_BORDER_COLOR_FLOAT_OPAQUE_BLACK:
		case SAMPLER_BORDER_COLOR_INT_OPAQUE_BLACK:
			border = 1;
			break;
		case SAMPLER_BORDER_COLOR_FLOAT_OPAQUE_WHITE:
		case SAMPLER_BORDER_COLOR_INT_OPAQUE_WHITE:
			border = 2;
			break;
		default:
			break;
	}
	sampler->words[0] = sampler_repeat(p_state.repeat_u) | (sampler_repeat(p_state.repeat_v) << 3) | (sampler_repeat(p_state.repeat_w) << 6) | (anisotropy << 9) | (compare << 12) | ((p_state.unnormalized_uvw ? 1u : 0u) << 15) | ((nearest ? 1u : 0u) << 27);
	sampler->words[1] = sampler_level(p_state.min_lod) | (sampler_level(p_state.max_lod) << 12);
	sampler->words[2] = ((uint32_t)bias & 0x3FFF) | (magnify << 20) | (minify << 22) | (between << 26);
	sampler->words[3] = border << 30;
	return SamplerID(sampler);
}

void RenderingDeviceDriverAGC::sampler_free(SamplerID p_sampler) {
	SamplerInfo *sampler = (SamplerInfo *)p_sampler.id;
	memdelete(sampler);
}

bool RenderingDeviceDriverAGC::sampler_is_format_supported_for_filter(DataFormat p_format, SamplerFilter p_filter) {
	return true;
}

/**********************/
/**** VERTEX ARRAY ****/
/**********************/

RDD::VertexFormatID RenderingDeviceDriverAGC::vertex_format_create(Span<VertexAttribute> p_vertex_attribs, const VertexAttributeBindingsMap &p_vertex_bindings) {
	// (a pipeline makes of these what the vertex shader is given: see render_pipeline_create.)
	VertexFormatInfo *vertex_format = memnew(VertexFormatInfo);
	vertex_format->attributes.resize(p_vertex_attribs.size());
	for (uint32_t i = 0; i < p_vertex_attribs.size(); i++) {
		vertex_format->attributes[i] = p_vertex_attribs[i];
	}
	vertex_format->bindings = p_vertex_bindings;
	return VertexFormatID(vertex_format);
}

void RenderingDeviceDriverAGC::vertex_format_free(VertexFormatID p_vertex_format) {
	VertexFormatInfo *vertex_format = (VertexFormatInfo *)p_vertex_format.id;
	memdelete(vertex_format);
}

/******************/
/**** BARRIERS ****/
/******************/

void RenderingDeviceDriverAGC::command_pipeline_barrier(
		CommandBufferID p_cmd_buffer,
		BitField<PipelineStageBits> p_src_stages,
		BitField<PipelineStageBits> p_dst_stages,
		VectorView<MemoryAccessBarrier> p_memory_barriers,
		VectorView<BufferBarrier> p_buffer_barriers,
		VectorView<TextureBarrier> p_texture_barriers,
		VectorView<AccelerationStructureBarrier> p_acceleration_structure_barriers) {
	// (the driver keeps what the GPU has yet to do before a command reads
	// what another wrote, and does not need to be told: see _write_sync.)
}

/**************/
/**** SYNC ****/
/**************/

// The GPU runs its commands in order, but not each to its end before the
// next: a compute shader may be running, and some of what was drawn be held
// back from memory, when the next command starts, and a shader reads memory
// through caches that do not know of what was written past them. So a
// command that writes leaves bits of what the GPU has yet to do
// (CommandBufferInfo::sync), and one that may read what was written (a render
// pass, a dispatch, a copy, the end of the command buffer) has it done first,
// with the packets that Mesa's gfx10_cs_emit_cache_flush writes for the
// console's kind of GPU. That is more waiting than barriers that name what is
// read would ask for (the engine gives none: API_TRAIT_HONORS_PIPELINE_BARRIERS),
// and no less.
void RenderingDeviceDriverAGC::_write_sync(CommandBufferInfo *p_command_buffer) {
	uint32_t sync = p_command_buffer->sync;
	if (sync == 0) {
		return;
	}
	p_command_buffer->sync = 0;
	PM4Stream &stream = p_command_buffer->stream;

	// What the shaders' caches hold is forgotten, and the cache behind them
	// written out and forgotten when the GPU wrote through it.
	uint32_t caches = PM4_CACHE_FIRST_FORGET | PM4_CACHE_VECTOR_FORGET | PM4_CACHE_SCALAR_FORGET;
	if (sync & (SYNC_COLOR | SYNC_DEPTH | SYNC_COMPUTE | SYNC_MEMORY)) {
		caches |= PM4_CACHE_SECOND_WRITE | PM4_CACHE_SECOND_FORGET | PM4_CACHE_METADATA_WRITE | PM4_CACHE_METADATA_FORGET;
	}

	PM4Event targets = PM4Event(0);
	if (sync & (SYNC_COLOR | SYNC_DEPTH)) {
		if (sync & SYNC_COLOR) {
			stream.event(PM4_EVENT_FLUSH_AND_INV_CB_META);
		}
		if (sync & SYNC_DEPTH) {
			stream.event(PM4_EVENT_FLUSH_AND_INV_DB_META);
		}
		if ((sync & SYNC_COLOR) && (sync & SYNC_DEPTH)) {
			targets = PM4_EVENT_CACHE_FLUSH_AND_INV_TS;
		} else {
			targets = (sync & SYNC_COLOR) ? PM4_EVENT_FLUSH_AND_INV_CB_DATA_TS : PM4_EVENT_FLUSH_AND_INV_DB_DATA_TS;
		}
		caches |= PM4_CACHE_IN_ORDER;
	}
	if (sync & SYNC_COMPUTE) {
		stream.event(PM4_EVENT_CS_PARTIAL_FLUSH);
	}
	if (targets != 0) {
		// The targets are written out with an event that the GPU marks the
		// end of by writing a number to memory, which it then waits for. The
		// caches that the event's packet can name are done with it (they have
		// other bits there than in PM4CacheControl).
		uint32_t with_event = 0;
		with_event |= (caches & PM4_CACHE_METADATA_WRITE) ? 1u << 12 : 0u;
		with_event |= (caches & PM4_CACHE_METADATA_FORGET) ? 1u << 13 : 0u;
		with_event |= (caches & PM4_CACHE_VECTOR_FORGET) ? 1u << 14 : 0u;
		with_event |= (caches & PM4_CACHE_FIRST_FORGET) ? 1u << 15 : 0u;
		with_event |= (caches & PM4_CACHE_SECOND_FORGET) ? 1u << 20 : 0u;
		with_event |= (caches & PM4_CACHE_SECOND_WRITE) ? 1u << 21 : 0u;
		with_event |= 1u << 22;
		caches &= ~(uint32_t)(PM4_CACHE_METADATA_WRITE | PM4_CACHE_METADATA_FORGET | PM4_CACHE_VECTOR_FORGET | PM4_CACHE_FIRST_FORGET | PM4_CACHE_SECOND_FORGET | PM4_CACHE_SECOND_WRITE);
		uint32_t number = flushes.increment();
		uint64_t address = (uint64_t)(uintptr_t)&labels[LABEL_FLUSHED];
		stream.release_memory(targets, with_event, address, number);
		stream.wait_memory(address, number);
	}
	if (caches & ~(uint32_t)PM4_CACHE_IN_ORDER) {
		stream.acquire_memory(caches);
	} else {
		stream.sync_readers();
	}
}

/****************/
/**** FENCES ****/
/****************/

// A fence is the number of the submission it was given with. The last
// command of a submission has the GPU write the submission's number to a word
// of memory once everything before it has left the pipeline, so the fence's
// commands have been run when the word is the fence's number or a later one.

RDD::FenceID RenderingDeviceDriverAGC::fence_create() {
	return FenceID(memnew(FenceInfo));
}

Error RenderingDeviceDriverAGC::fence_wait(FenceID p_fence) {
	const FenceInfo *fence = (const FenceInfo *)p_fence.id;
	const volatile uint32_t *reached = &labels[LABEL_SUBMITTED];
	// (for up to ten seconds: a GPU that has stopped is not waited for
	// forever. The numbers wrap around, so they are compared by how far apart
	// they are.)
	for (int waited = 0; waited < 100000; waited++) {
		if ((int32_t)(*reached - fence->submission) >= 0) {
			return OK;
		}
		agc_sleep(100);
	}
	ERR_FAIL_V_MSG(ERR_TIMEOUT, "The GPU did not get to the end of the commands it was given.");
}

void RenderingDeviceDriverAGC::fence_free(FenceID p_fence) {
	memdelete((FenceInfo *)p_fence.id);
}

/********************/
/**** SEMAPHORES ****/
/********************/

RDD::SemaphoreID RenderingDeviceDriverAGC::semaphore_create() {
	// (the GPU runs what it is given in the order it was given, so there is nothing for one to order.)
	return SemaphoreID(memnew(Placeholder));
}

void RenderingDeviceDriverAGC::semaphore_free(SemaphoreID p_semaphore) {
	memdelete((Placeholder *)p_semaphore.id);
}

/*************************/
/**** COMMAND BUFFERS ****/
/*************************/

// ----- QUEUE FAMILY -----

RDD::CommandQueueFamilyID RenderingDeviceDriverAGC::command_queue_family_get(BitField<CommandQueueFamilyBits> p_cmd_queue_family_bits, RenderingContextDriver::SurfaceID p_surface) {
	// (the one queue, which draws, computes and shows.)
	return CommandQueueFamilyID(1);
}

// ----- QUEUE -----

RDD::CommandQueueID RenderingDeviceDriverAGC::command_queue_create(CommandQueueFamilyID p_cmd_queue_family, bool p_identify_as_main_queue) {
	return CommandQueueID(1);
}

void RenderingDeviceDriverAGC::_write_flip(PM4Stream &p_stream, SwapChainInfo *p_swap_chain) {
	uint32_t *words = p_stream.reserve(AGC_FLIP_WORDS);
	uint32_t written = agc_flip(words, video, (int)p_swap_chain->picture, (int64_t)p_swap_chain->flips);
	ERR_FAIL_COND_MSG(written == 0, "The console did not take a flip of its screen.");
	p_stream.commit(written);
	p_swap_chain->flip_given = !p_stream.failed;
}

Error RenderingDeviceDriverAGC::command_queue_execute_and_present(CommandQueueID p_cmd_queue, VectorView<SemaphoreID> p_wait_semaphores, VectorView<CommandBufferID> p_cmd_buffers, VectorView<SemaphoreID> p_cmd_semaphores, FenceID p_cmd_fence, VectorView<SwapChainID> p_swap_chains) {
	Error result = OK;
	MutexLock lock(submit_mutex);

	// The last command buffer that has commands to run ends by writing the
	// submission's number, for the fence and for whatever waits for the GPU
	// to have read a stream (see fence_create and begin_segment).
	int32_t last = -1;
	for (uint32_t i = 0; i < p_cmd_buffers.size(); i++) {
		CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffers[i].id;
		if (!command_buffer->stream.failed) {
			// (what the program may read next is to be in memory.)
			if (command_buffer->sync != 0) {
				command_buffer->sync |= SYNC_MEMORY;
				_write_sync(command_buffer);
			}
			if (!command_buffer->stream.failed && command_buffer->stream.count > 0) {
				last = (int32_t)i;
			}
		}
	}
	if (last >= 0) {
		CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffers[last].id;
		command_buffer->stream.release_memory(PM4_EVENT_BOTTOM_OF_PIPE_TS, 0, (uint64_t)(uintptr_t)&labels[LABEL_SUBMITTED], submissions + 1);
		if (!command_buffer->stream.failed) {
			submissions++;
		}
	}
	if (p_cmd_fence) {
		((FenceInfo *)p_cmd_fence.id)->submission = submissions;
	}

	// Each command buffer's stream, in order, with the flip of the screen
	// after the last of them.
	uint32_t flips_written = 0;
	for (uint32_t i = 0; i < p_cmd_buffers.size(); i++) {
		CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffers[i].id;
		PM4Stream &stream = command_buffer->stream;
		if (i + 1 == p_cmd_buffers.size() && p_swap_chains.size() > 0) {
			_write_flip(stream, (SwapChainInfo *)p_swap_chains[0].id);
			flips_written = 1;
		}
		if (stream.failed) {
			ERR_PRINT("Out of the memory that the GPU reads: a command buffer was not run.");
			result = ERR_OUT_OF_MEMORY;
			continue;
		}
		if (stream.count == 0) {
			continue;
		}
		if (!agc_submit(stream.words, stream.count)) {
			ERR_PRINT("The console did not take a command buffer.");
			result = FAILED;
		}
		command_buffer->submitted = true;
	}

	// (a flip with no commands to follow has a stream of its own.)
	for (uint32_t i = flips_written; i < p_swap_chains.size(); i++) {
		SwapChainInfo *swap_chain = (SwapChainInfo *)p_swap_chains[i].id;
		swap_chain->flip_stream.clear();
		_write_flip(swap_chain->flip_stream, swap_chain);
		if (swap_chain->flip_given && !agc_submit(swap_chain->flip_stream.words, swap_chain->flip_stream.count)) {
			swap_chain->flip_given = false;
			result = FAILED;
		}
	}

#ifdef AGC_NO_GPU
	// Nothing is drawn or computed, but what is copied is: an editor that
	// exports a project has the meshes and the images of its scenes from the
	// renderer, as it writes them, which are to be what was uploaded.
	for (uint32_t i = 0; i < p_cmd_buffers.size(); i++) {
		CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffers[i].id;
		for (const MemoryWrite &write : command_buffer->writes) {
			if (write.fill) {
				uint32_t word = (uint32_t)write.source;
				for (uint64_t at = 0; at + 4 <= write.bytes; at += 4) {
					memcpy((uint8_t *)(uintptr_t)write.destination + at, &word, 4);
				}
			} else {
				memmove((void *)(uintptr_t)write.destination, (const void *)(uintptr_t)write.source, write.bytes);
			}
		}
		command_buffer->writes.clear();
	}
	// (all that was submitted is as good as done.)
	labels[LABEL_SUBMITTED] = submissions;
#endif

	// Wait for the screen to show what was drawn (for up to two seconds), so
	// that the picture that is drawn next is not the one being shown.
	// TODO(agc): Not to wait when the surface's vsync mode is VSYNC_DISABLED, with more pictures than two.
	for (uint32_t i = 0; i < p_swap_chains.size(); i++) {
		SwapChainInfo *swap_chain = (SwapChainInfo *)p_swap_chains[i].id;
		if (!swap_chain->flip_given) {
			continue;
		}
		for (int waited = 0; waited < 2000; waited++) {
			agc_sleep(1000);
			uint64_t count = 0;
			int32_t pending = 0;
			if (agc_flip_status(video, &count, &pending) && pending == 0 && count > swap_chain->flips) {
				break;
			}
		}
		swap_chain->flips++;
		swap_chain->flip_given = false;
	}

	return result;
}

void RenderingDeviceDriverAGC::command_queue_free(CommandQueueID p_cmd_queue) {
}

// ----- POOL -----

uint32_t *RenderingDeviceDriverAGC::_stream_allocate(void *p_user, uint32_t p_words, uint32_t *r_words) {
	RenderingDeviceDriverAGC *driver = (RenderingDeviceDriverAGC *)p_user;
	uint64_t bytes = 0;
	uint8_t *words = driver->_memory_allocate((uint64_t)MAX(p_words, STREAM_WORDS) * sizeof(uint32_t), Memory::GRANULARITY, &bytes);
	*r_words = (uint32_t)(bytes / sizeof(uint32_t));
	return (uint32_t *)words;
}

void RenderingDeviceDriverAGC::_stream_free(void *p_user, uint32_t *p_memory, uint32_t p_words) {
	RenderingDeviceDriverAGC *driver = (RenderingDeviceDriverAGC *)p_user;
	driver->_memory_free((uint8_t *)p_memory, (uint64_t)p_words * sizeof(uint32_t));
}

void RenderingDeviceDriverAGC::_stream_retire(PM4Stream &p_stream) {
	// (kept until the GPU has got to the end of every submission there has
	// been, and for some frames: see begin_segment.)
	if (p_stream.words != nullptr) {
		MutexLock lock(retired_mutex);
		retired_streams.push_back({ (uint8_t *)p_stream.words, (uint64_t)p_stream.capacity * sizeof(uint32_t), segment, submissions });
	}
	p_stream.words = nullptr;
	p_stream.capacity = 0;
	p_stream.clear();
}

void RenderingDeviceDriverAGC::_command_buffer_reset(CommandBufferInfo *p_command_buffer) {
	if (p_command_buffer->submitted) {
		_stream_retire(p_command_buffer->stream);
		p_command_buffer->submitted = false;
	}
	p_command_buffer->stream.clear();
	p_command_buffer->writes.clear();
	p_command_buffer->render_pass = nullptr;
	p_command_buffer->framebuffer = nullptr;
	p_command_buffer->subpass = 0;
	p_command_buffer->sync = 0;

	// What its commands pointed to is kept as long as a stream is (the
	// commands of one that was not given to the GPU may have been made those
	// of another that was).
	Transient &transient = p_command_buffer->transient;
	if (!transient.pages.is_empty()) {
		MutexLock lock(retired_mutex);
		for (const Transient::Page &page : transient.pages) {
			retired_streams.push_back({ page.memory, page.bytes, segment, submissions });
		}
	}
	transient.pages.clear();
	transient.used = 0;

	p_command_buffer->pipeline = nullptr;
	p_command_buffer->pipeline_changed = false;
	for (uint32_t i = 0; i < AGC_SHADER_MAX_SETS; i++) {
		p_command_buffer->sets[i] = CommandBufferInfo::BoundSet();
	}
	p_command_buffer->sets_changed = false;
	p_command_buffer->push_constants_changed = false;
	p_command_buffer->compute_pipeline = nullptr;
	p_command_buffer->compute_pipeline_changed = false;
	for (uint32_t i = 0; i < AGC_SHADER_MAX_SETS; i++) {
		p_command_buffer->compute_sets[i] = CommandBufferInfo::BoundSet();
	}
	p_command_buffer->compute_sets_changed = false;
	p_command_buffer->compute_push_constants_changed = false;
	p_command_buffer->vertex_buffer_count = 0;
	p_command_buffer->vertex_buffers_changed = false;
	p_command_buffer->index_buffer = nullptr;
	p_command_buffer->viewport_set = false;
	p_command_buffer->scissor_set = false;
}

uint8_t *RenderingDeviceDriverAGC::_transient_allocate(CommandBufferInfo *p_command_buffer, uint64_t p_bytes, uint64_t p_alignment) {
	Transient &transient = p_command_buffer->transient;
	uint64_t at = align_up(transient.used, p_alignment);
	if (transient.pages.is_empty() || at + p_bytes > transient.pages[transient.pages.size() - 1].bytes) {
		Transient::Page page;
		page.memory = _memory_allocate(MAX(p_bytes, Transient::PAGE_BYTES), Memory::GRANULARITY, &page.bytes);
		if (page.memory == nullptr) {
			// (the command buffer is not run: see command_queue_execute_and_present.)
			p_command_buffer->stream.failed = true;
			return nullptr;
		}
		transient.pages.push_back(page);
		at = 0;
	}
	transient.used = at + p_bytes;
	return transient.pages[transient.pages.size() - 1].memory + at;
}

RDD::CommandPoolID RenderingDeviceDriverAGC::command_pool_create(CommandQueueFamilyID p_cmd_queue_family, CommandBufferType p_cmd_buffer_type) {
	CommandPoolInfo *pool = memnew(CommandPoolInfo);
	pool->type = p_cmd_buffer_type;
	return CommandPoolID(pool);
}

bool RenderingDeviceDriverAGC::command_pool_reset(CommandPoolID p_cmd_pool) {
	CommandPoolInfo *pool = (CommandPoolInfo *)p_cmd_pool.id;
	for (CommandBufferInfo *command_buffer : pool->buffers) {
		_command_buffer_reset(command_buffer);
	}
	return true;
}

void RenderingDeviceDriverAGC::command_pool_free(CommandPoolID p_cmd_pool) {
	CommandPoolInfo *pool = (CommandPoolInfo *)p_cmd_pool.id;
	for (CommandBufferInfo *command_buffer : pool->buffers) {
		_command_buffer_reset(command_buffer);
		command_buffer->stream.release();
		memdelete(command_buffer);
	}
	memdelete(pool);
}

// ----- BUFFER -----

RDD::CommandBufferID RenderingDeviceDriverAGC::command_buffer_create(CommandPoolID p_cmd_pool) {
	CommandPoolInfo *pool = (CommandPoolInfo *)p_cmd_pool.id;
	CommandBufferInfo *command_buffer = memnew(CommandBufferInfo);
	command_buffer->driver = this;
	command_buffer->pool = pool;
	command_buffer->stream.allocate = _stream_allocate;
	command_buffer->stream.free = _stream_free;
	command_buffer->stream.user = this;
	pool->buffers.push_back(command_buffer);
	return CommandBufferID(command_buffer);
}

bool RenderingDeviceDriverAGC::command_buffer_begin(CommandBufferID p_cmd_buffer) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	_command_buffer_reset(command_buffer);
	return true;
}

bool RenderingDeviceDriverAGC::command_buffer_begin_secondary(CommandBufferID p_cmd_buffer, RenderPassID p_render_pass, uint32_t p_subpass, FramebufferID p_framebuffer) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	_command_buffer_reset(command_buffer);
	command_buffer->render_pass = (const RenderPassInfo *)p_render_pass.id;
	command_buffer->framebuffer = (const FramebufferInfo *)p_framebuffer.id;
	command_buffer->subpass = p_subpass;
	return true;
}

void RenderingDeviceDriverAGC::command_buffer_end(CommandBufferID p_cmd_buffer) {
}

void RenderingDeviceDriverAGC::command_buffer_execute_secondary(CommandBufferID p_cmd_buffer, VectorView<CommandBufferID> p_secondary_cmd_buffers) {
	// (the commands of the others become commands of this one.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	for (uint32_t i = 0; i < p_secondary_cmd_buffers.size(); i++) {
		const CommandBufferInfo *secondary = (const CommandBufferInfo *)p_secondary_cmd_buffers[i].id;
		if (secondary->stream.failed) {
			command_buffer->stream.failed = true;
			continue;
		}
		command_buffer->stream.append(secondary->stream.words, secondary->stream.count);
		command_buffer->sync |= secondary->sync;
	}
	// (the registers are what the others left them.)
	command_buffer->pipeline_changed = true;
}

/********************/
/**** SWAP CHAIN ****/
/********************/

RDD::SwapChainID RenderingDeviceDriverAGC::swap_chain_create(RenderingContextDriver::SurfaceID p_surface) {
	SwapChainInfo *swap_chain = memnew(SwapChainInfo);
	swap_chain->surface = p_surface;
	swap_chain->flip_stream.allocate = _stream_allocate;
	swap_chain->flip_stream.free = _stream_free;
	swap_chain->flip_stream.user = this;

	// What is drawn to the screen is drawn in one pass, over a clear.
	Attachment attachment;
	attachment.format = DATA_FORMAT_R8G8B8A8_SRGB;
	attachment.samples = TEXTURE_SAMPLES_1;
	attachment.load_op = ATTACHMENT_LOAD_OP_CLEAR;
	attachment.store_op = ATTACHMENT_STORE_OP_STORE;
	swap_chain->render_pass.attachments.push_back(attachment);
	Subpass subpass;
	AttachmentReference reference;
	reference.attachment = 0;
	reference.layout = TEXTURE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	reference.aspect.set_flag(TEXTURE_ASPECT_COLOR_BIT);
	subpass.color_references.push_back(reference);
	swap_chain->render_pass.subpasses.push_back(subpass);
	return SwapChainID(swap_chain);
}

Error RenderingDeviceDriverAGC::swap_chain_resize(CommandQueueID p_cmd_queue, SwapChainID p_swap_chain, uint32_t p_desired_framebuffer_count) {
	SwapChainInfo *swap_chain = (SwapChainInfo *)p_swap_chain.id;
	uint32_t width = context_driver->surface_get_width(swap_chain->surface);
	uint32_t height = context_driver->surface_get_height(swap_chain->surface);
	if (width == 0 || height == 0) {
		return ERR_SKIP;
	}

	if (screen.memory == nullptr) {
		video = agc_video_open();
		ERR_FAIL_COND_V_MSG(video < 0, ERR_CANT_CREATE, "The console's screen did not open.");

		// The screen's pictures have their texels in tiles, so each is a whole
		// number of tiles, and starts where the system's unit of memory does.
		uint64_t pitch = align_up(width, AGC_DISPLAY_TILE_TEXELS);
		uint64_t rows = align_up(height, AGC_DISPLAY_TILE_TEXELS);
		uint64_t picture_bytes = align_up(pitch * rows * 4, AGC_MEMORY_ALIGNMENT);
		uint64_t bytes = 0;
		uint8_t *pictures = _memory_allocate(picture_bytes * Screen::PICTURES, AGC_MEMORY_ALIGNMENT, &bytes);
		ERR_FAIL_NULL_V_MSG(pictures, ERR_OUT_OF_MEMORY, "Out of the memory that the GPU reads.");
		memset(pictures, 0, picture_bytes * Screen::PICTURES);

		void *buffers[Screen::PICTURES];
		for (uint32_t i = 0; i < Screen::PICTURES; i++) {
			buffers[i] = pictures + picture_bytes * i;
		}
		if (!agc_video_register(video, buffers, Screen::PICTURES, width, height)) {
			_memory_free(pictures, bytes);
			ERR_FAIL_V_MSG(ERR_CANT_CREATE, "The console's screen did not take its pictures.");
		}
		screen.memory = pictures;
		screen.bytes = bytes;
		screen.picture_bytes = picture_bytes;
		screen.width = width;
		screen.height = height;
	}
	// TODO(agc): A screen of another size (which is to take its pictures back
	// from the system and give it new ones).
	ERR_FAIL_COND_V_MSG(screen.width != width || screen.height != height, ERR_UNAVAILABLE, "The console's screen has its pictures, of another size.");

	for (uint32_t i = 0; i < Screen::PICTURES; i++) {
		TextureInfo &texture = swap_chain->textures[i];
		texture = TextureInfo();
		texture.format.format = DATA_FORMAT_R8G8B8A8_SRGB;
		texture.format.width = width;
		texture.format.height = height;
		texture.format.usage_bits = TEXTURE_USAGE_COLOR_ATTACHMENT_BIT;
		texture.view.format = DATA_FORMAT_R8G8B8A8_SRGB;
		texture.memory = screen.memory + screen.picture_bytes * i;
		texture.layer_bytes = screen.picture_bytes;
		texture.tile_mode = PM4_TILE_RENDER_TARGET;
		// (its rows are not one after another, so it has no pitch.)
		TextureLevel level;
		level.bytes = screen.picture_bytes;
		level.rows = height;
		level.width = width;
		level.height = height;
		level.depth = 1;
		texture.levels.push_back(level);

		FramebufferInfo &framebuffer = swap_chain->framebuffers[i];
		framebuffer.attachments.clear();
		framebuffer.attachments.push_back(&texture);
		framebuffer.width = width;
		framebuffer.height = height;
	}
	swap_chain->ready = true;
	context_driver->surface_set_needs_resize(swap_chain->surface, false);
	return OK;
}

RDD::FramebufferID RenderingDeviceDriverAGC::swap_chain_acquire_framebuffer(CommandQueueID p_cmd_queue, SwapChainID p_swap_chain, bool &r_resize_required) {
	SwapChainInfo *swap_chain = (SwapChainInfo *)p_swap_chain.id;
	if (!swap_chain->ready || context_driver->surface_get_needs_resize(swap_chain->surface)) {
		r_resize_required = true;
		return FramebufferID();
	}
	// The picture that is not the one last given to the screen.
	swap_chain->picture = (swap_chain->picture + 1) % Screen::PICTURES;
	return FramebufferID(&swap_chain->framebuffers[swap_chain->picture]);
}

RDD::RenderPassID RenderingDeviceDriverAGC::swap_chain_get_render_pass(SwapChainID p_swap_chain) {
	SwapChainInfo *swap_chain = (SwapChainInfo *)p_swap_chain.id;
	return RenderPassID(&swap_chain->render_pass);
}

RDD::DataFormat RenderingDeviceDriverAGC::swap_chain_get_format(SwapChainID p_swap_chain) {
	return DATA_FORMAT_R8G8B8A8_SRGB;
}

RDD::ColorSpace RenderingDeviceDriverAGC::swap_chain_get_color_space(SwapChainID p_swap_chain) {
	// (the GPU encodes what is written to the screen's pictures, so what is
	// written is linear: see RenderingContextDriverAGC for its scale.)
	return COLOR_SPACE_REC709_LINEAR;
}

bool RenderingDeviceDriverAGC::swap_chain_get_hdr_output_supported(SwapChainID p_swap_chain) {
	// TODO(agc): The screen's formats of 10 bits a channel.
	return false;
}

void RenderingDeviceDriverAGC::swap_chain_free(SwapChainID p_swap_chain) {
	SwapChainInfo *swap_chain = (SwapChainInfo *)p_swap_chain.id;
	// (the pictures stay the screen's; a flip has been waited for, so its commands have been read.)
	swap_chain->flip_stream.release();
	memdelete(swap_chain);
}

/*********************/
/**** FRAMEBUFFER ****/
/*********************/

RDD::FramebufferID RenderingDeviceDriverAGC::framebuffer_create(RenderPassID p_render_pass, VectorView<TextureID> p_attachments, uint32_t p_width, uint32_t p_height) {
	FramebufferInfo *framebuffer = memnew(FramebufferInfo);
	framebuffer->attachments.resize(p_attachments.size());
	for (uint32_t i = 0; i < p_attachments.size(); i++) {
		framebuffer->attachments[i] = (TextureInfo *)p_attachments[i].id;
	}
	framebuffer->width = p_width;
	framebuffer->height = p_height;
	return FramebufferID(framebuffer);
}

void RenderingDeviceDriverAGC::framebuffer_free(FramebufferID p_framebuffer) {
	FramebufferInfo *framebuffer = (FramebufferInfo *)p_framebuffer.id;
	memdelete(framebuffer);
}

/****************/
/**** SHADER ****/
/****************/

bool RenderingDeviceDriverAGC::_stage_registers(const StageInfo &p_stage, uint32_t &r_register) const {
	if (!p_stage.present) {
		return false;
	}
	if (p_stage.record.kind == AGC_SHADER_KIND_COMPUTE) {
		r_register = PM4_COMPUTE_USER_DATA_0;
		return true;
	}
	// (the registers that a stage's code is given follow the second of those
	// that say what the stage uses of the GPU, whose address the stage has.)
	if (p_stage.record.rsrc2_register < 0xB000) {
		return false;
	}
	r_register = ((p_stage.record.rsrc2_register - 0xB000) >> 2) + 1;
	return true;
}

bool RenderingDeviceDriverAGC::_stage_create(StageInfo &r_stage, const PackedByteArray &p_record) {
	const AGCShaderStage *record = agc_shader_stage_read(p_record.ptr(), p_record.size());
	ERR_FAIL_NULL_V_MSG(record, false, "A stage of a shader is not one that the AGC driver reads.");
	r_stage.record = *record;
	r_stage.code = _memory_allocate(record->code_size, 256, &r_stage.code_allocated);
	ERR_FAIL_NULL_V_MSG(r_stage.code, false, "Out of the memory that the GPU reads.");
	r_stage.code_bytes = record->code_size;
	memcpy(r_stage.code, agc_shader_stage_code(record), record->code_size);
	r_stage.present = true;

	// A vertex stage that is given a vertex's attributes is run after code
	// that fetches them, which a pipeline has made for its vertex format.
	bool vertex = record->kind == AGC_SHADER_KIND_VERTEX;
	if (vertex && agc_shader_stage_user_data(record, AGC_SHADER_UD_VS_VERTEX_BUFFERS) >= 0) {
		return true;
	}
	uint8_t type = vertex ? AGC_SHADER_VERTEX : (record->kind == AGC_SHADER_KIND_COMPUTE ? AGC_SHADER_COMPUTE : AGC_SHADER_PIXEL);
	// (the system keeps the address of what it is told of a shader.)
	r_stage.system = (agc_shader *)::Memory::alloc_static(sizeof(agc_shader));
	MutexLock lock(system_shaders_mutex);
	if (!agc_shader_create(r_stage.system, type, (const uint32_t *)r_stage.code, record->code_size)) {
		r_stage.present = false;
		ERR_FAIL_V_MSG(false, "The console did not take a shader.");
	}
	return true;
}

// The code that is run before a vertex stage's own, which leaves each of the
// vertex's attributes in the four vector registers where the stage's code
// expects it (the first attribute's from v9 on). It does what the code that
// Mesa's driver puts before a vertex stage does to fetch attributes (see its
// select_vs_prolog), and is given what that is given: the address of a table
// with a descriptor of 16 bytes for each attribute, the first vertex and the
// first instance. The attributes' formats are in their descriptors.
RenderingDeviceDriverAGC::VertexProgram *RenderingDeviceDriverAGC::_vertex_program(ShaderInfo *p_shader, uint32_t p_fetched, uint32_t p_instanced) {
	const AGCShaderStage &record = p_shader->vertex.record;
	uint64_t key = (uint64_t)p_fetched | ((uint64_t)p_instanced << 32);

	MutexLock lock(p_shader->mutex);
	VertexProgram **found = p_shader->vertex_programs.getptr(key);
	if (found != nullptr) {
		return *found;
	}

	// The registers of the stage's that the code reads: a scalar register sN
	// of a vertex stage is the (N - 8)th of those it is given.
	int table = agc_shader_stage_user_data(&record, AGC_SHADER_UD_VS_VERTEX_BUFFERS);
	int first_vertex = agc_shader_stage_user_data(&record, AGC_SHADER_UD_VS_BASE_VERTEX_START_INSTANCE);
	int first_instance = -1;
	if (first_vertex >= 0 && (record.flags & AGC_SHADER_STAGE_FLAG_VS_NEEDS_BASE_INSTANCE)) {
		first_instance = first_vertex + 1 + ((record.flags & AGC_SHADER_STAGE_FLAG_VS_NEEDS_DRAW_ID) ? 1 : 0);
	}
	uint32_t slots = MIN(record.vs_attribute_count, 32u);
	uint32_t fetched = p_fetched & (slots >= 32 ? 0xFFFFFFFFu : ((1u << slots) - 1));

	// The registers that the code uses for itself are past those that the
	// stage's code is given anything in: two scalar ones for the address of
	// the table, four for each descriptor that is being read, and two vector
	// ones for the number of the vertex and of the instance.
	const uint32_t GROUP = 8;
	uint32_t address = (8 + record.user_sgpr_count + 1) & ~1u;
	uint32_t descriptors = (address + 2 + 3) & ~3u;
	uint32_t vertex_index = 9 + 4 * slots;
	uint32_t instance_index = vertex_index + 1;

	LocalVector<uint32_t> code;
	code.push_back(0xBE800300 | (address << 16) | (8 + table)); // s_mov_b32 address, table
	code.push_back(0xBE800300 | ((address + 1) << 16) | (0x80 + AGC_SHADER_ADDRESS_HIGH)); // s_mov_b32 address + 1, (the rest of an address)
	// (v5 is the number of the vertex and v8 that of the instance.)
	if (first_vertex >= 0) {
		code.push_back(0x4A000000 | (vertex_index << 17) | (5 << 9) | (8 + first_vertex)); // v_add_nc_u32 vertex_index, first_vertex, v5
	} else {
		code.push_back(0x7E000200 | (vertex_index << 17) | (0x100 + 5)); // v_mov_b32 vertex_index, v5
	}
	if (fetched & p_instanced) {
		if (first_instance >= 0) {
			code.push_back(0x4A000000 | (instance_index << 17) | (8 << 9) | (8 + first_instance)); // v_add_nc_u32 instance_index, first_instance, v8
		} else {
			code.push_back(0x7E000200 | (instance_index << 17) | (0x100 + 8)); // v_mov_b32 instance_index, v8
		}
	}
	// A group of attributes at a time: their descriptors are read from the
	// table, and then each attribute from its buffer.
	uint32_t left = fetched;
	while (left != 0) {
		uint32_t group[GROUP];
		uint32_t count = 0;
		for (uint32_t location = 0; location < slots && count < GROUP; location++) {
			if (left & (1u << location)) {
				group[count++] = location;
				left &= ~(1u << location);
			}
		}
		for (uint32_t i = 0; i < count; i++) {
			code.push_back(0xF4080000 | ((descriptors + 4 * i) << 6) | (address >> 1)); // s_load_dwordx4 descriptor, address, location * 16
			code.push_back(0xFA000000 | (group[i] * 16));
		}
		code.push_back(0xBF8CC07F); // s_waitcnt lgkmcnt(0)
		for (uint32_t i = 0; i < count; i++) {
			uint32_t index = (p_instanced & (1u << group[i])) ? instance_index : vertex_index;
			code.push_back(0xE00C2000); // buffer_load_format_xyzw attribute, index, descriptor
			code.push_back(0x80000000 | (((descriptors + 4 * i) / 4) << 16) | ((9 + 4 * group[i]) << 8) | index);
		}
		code.push_back(0xBF8C0000); // s_waitcnt (all)
	}
	// An attribute that the stage reads and the vertices have none of is zeros.
	uint32_t missing = record.vs_input_mask & ~fetched & (slots >= 32 ? 0xFFFFFFFFu : ((1u << slots) - 1));
	for (uint32_t location = 0; location < slots; location++) {
		if (missing & (1u << location)) {
			for (uint32_t i = 0; i < 4; i++) {
				code.push_back(0x7E000280 | ((9 + 4 * location + i) << 17)); // v_mov_b32 attribute, 0
			}
		}
	}

	// The stage's own code follows, as it is.
	VertexProgram *program = memnew(VertexProgram);
	uint64_t before = code.size() * sizeof(uint32_t);
	uint64_t allocated = 0;
	program->code_bytes = before + p_shader->vertex.code_bytes;
	program->code = _memory_allocate(program->code_bytes, 256, &allocated);
	if (program->code == nullptr) {
		memdelete(program);
		ERR_FAIL_V_MSG(nullptr, "Out of the memory that the GPU reads.");
	}
	memcpy(program->code, code.ptr(), before);
	memcpy(program->code + before, p_shader->vertex.code, p_shader->vertex.code_bytes);
	program->vector_registers = MAX(record.num_vgprs, instance_index + 1);
	program->scalar_registers = MAX(record.num_sgprs, descriptors + 4 * GROUP);
	{
		MutexLock system_lock(system_shaders_mutex);
		if (!agc_shader_create(&program->system, AGC_SHADER_VERTEX, (const uint32_t *)program->code, program->code_bytes)) {
			// (the system may have kept the address of what it was told: neither is freed.)
			ERR_FAIL_V_MSG(nullptr, "The console did not take a vertex shader.");
		}
	}
	p_shader->vertex_programs.insert(key, program);
	return program;
}

RDD::ShaderID RenderingDeviceDriverAGC::shader_create_from_container(const Ref<RenderingShaderContainer> &p_shader_container, const Vector<ImmutableSampler> &p_immutable_samplers) {
	const RenderingShaderContainerAGC *container = Object::cast_to<RenderingShaderContainerAGC>(p_shader_container.ptr());
	ERR_FAIL_NULL_V_MSG(container, ShaderID(), "The shader is not one that was made for the AGC driver.");

	// (a sampler that every uniform set of the shader has the same of is
	// written to each set's table like any other: see uniform_set_create.)
	ShaderInfo *shader = memnew(ShaderInfo);
	shader->name = String::utf8(container->shader_name.get_data());
	for (const Pair<uint32_t, uint32_t> &constant : container->get_specialization_defaults()) {
		shader->specialization.push_back(constant);
	}
	shader->layout_bytes = container->layout;
	shader->layout = agc_shader_layout_read(shader->layout_bytes.ptr(), shader->layout_bytes.size());
	bool created = shader->layout != nullptr;
	if (created && (shader->layout->flags & AGC_SHADER_LAYOUT_FLAG_CONSTANTS) && shader->layout->set_count > 0) {
		shader->constants_set = shader->layout->set_count - 1;
	}
	if (!created) {
		ERR_PRINT(vformat("The shader '%s' is not one that the AGC driver reads: what uses it is not drawn.", shader->name));
	}
	for (int i = 0; created && i < container->shaders.size(); i++) {
		PackedByteArray record = container->get_stage_bytes(i);
		const AGCShaderStage *stage = agc_shader_stage_read(record.ptr(), record.size());
		if (stage == nullptr) {
			ERR_PRINT("A stage of a shader is not one that the AGC driver reads.");
			created = false;
		} else if (stage->kind == AGC_SHADER_KIND_VERTEX) {
			created = _stage_create(shader->vertex, record);
		} else if (stage->kind == AGC_SHADER_KIND_PIXEL) {
			created = _stage_create(shader->pixel, record);
		} else if (stage->kind == AGC_SHADER_KIND_COMPUTE) {
			created = _stage_create(shader->compute, record);
		}
	}
	if (!created) {
		shader_free(ShaderID(shader));
		return ShaderID();
	}
	return ShaderID(shader);
}

void RenderingDeviceDriverAGC::shader_free(ShaderID p_shader) {
	// TODO(agc): The system has no call that forgets a shader it was told of,
	// and has the address of its code: the code and what the system was told
	// stay, so that no other shader is ever where one was.
	ShaderInfo *shader = (ShaderInfo *)p_shader.id;
	memdelete(shader);
}

void RenderingDeviceDriverAGC::shader_destroy_modules(ShaderID p_shader) {
	// (a shader's code is what its pipelines run, so there is nothing to let go of before the shader is freed.)
}

/*********************/
/**** UNIFORM SET ****/
/*********************/

RDD::UniformSetID RenderingDeviceDriverAGC::uniform_set_create(VectorView<BoundUniform> p_uniforms, ShaderID p_shader, uint32_t p_set_index, int p_linear_pool_index) {
	const ShaderInfo *shader = (const ShaderInfo *)p_shader.id;
	const AGCShaderSet *set = agc_shader_layout_set(shader->layout, p_set_index);
	ERR_FAIL_NULL_V_MSG(set, UniformSetID(), "A uniform set is of a set that its shader has none of.");

	// The set's table has the descriptor of each uniform where the shader's
	// code looks for it: the tables are laid out as Mesa's driver lays them out
	// (see AGCShaderBinding), with what it writes for each kind of uniform (its
	// radv_descriptor_set.c).
	UniformSetInfo *uniform_set = memnew(UniformSetInfo);
	uniform_set->set = p_set_index;
	uniform_set->table = _memory_allocate(MAX(set->table_size, 16u), Memory::GRANULARITY, &uniform_set->table_bytes);
	if (uniform_set->table == nullptr) {
		memdelete(uniform_set);
		ERR_FAIL_V_MSG(UniformSetID(), "Out of the memory that the GPU reads.");
	}
	memset(uniform_set->table, 0, uniform_set->table_bytes);

	for (uint32_t i = 0; i < p_uniforms.size(); i++) {
		const BoundUniform &uniform = p_uniforms[i];
		const AGCShaderBinding *binding = agc_shader_layout_find(shader->layout, p_set_index, uniform.binding);
		if (binding == nullptr) {
			// (the shader's code reads nothing of it.)
			continue;
		}
		switch (uniform.type) {
			case UNIFORM_TYPE_SAMPLER: {
				for (uint32_t j = 0; j < uniform.ids.size() && j < binding->count; j++) {
					uint64_t at = binding->offset + (uint64_t)j * binding->stride;
					if (at + 16 > set->table_size) {
						break;
					}
					const SamplerInfo *sampler = (const SamplerInfo *)uniform.ids[j].id;
					memcpy(uniform_set->table + at, sampler->words, 16);
				}
			} break;
			case UNIFORM_TYPE_SAMPLER_WITH_TEXTURE: {
				// (the texture's 64 bytes, and the sampler's 16 from byte 80.)
				for (uint32_t j = 0; j + 1 < uniform.ids.size() && j / 2 < binding->count; j += 2) {
					uint64_t at = binding->offset + (uint64_t)(j / 2) * binding->stride;
					if (at + 96 > set->table_size) {
						break;
					}
					const SamplerInfo *sampler = (const SamplerInfo *)uniform.ids[j].id;
					const TextureInfo *texture = (const TextureInfo *)uniform.ids[j + 1].id;
					_texture_descriptor(texture, false, (uint32_t *)(uniform_set->table + at));
					memcpy(uniform_set->table + at + 80, sampler->words, 16);
				}
			} break;
			case UNIFORM_TYPE_TEXTURE:
			case UNIFORM_TYPE_INPUT_ATTACHMENT:
			case UNIFORM_TYPE_IMAGE: {
				for (uint32_t j = 0; j < uniform.ids.size() && j < binding->count; j++) {
					uint64_t at = binding->offset + (uint64_t)j * binding->stride;
					if (at + 32 > set->table_size) {
						break;
					}
					const TextureInfo *texture = (const TextureInfo *)uniform.ids[j].id;
					_texture_descriptor(texture, uniform.type == UNIFORM_TYPE_IMAGE, (uint32_t *)(uniform_set->table + at));
#ifdef PS5_EMULATOR_ENABLED
					if (uniform.type == UNIFORM_TYPE_IMAGE && emulator_lacks_storage_format(texture->format.format)) {
						uniform_set->emulator_lacks = true;
					}
#endif
				}
			} break;
			case UNIFORM_TYPE_UNIFORM_BUFFER:
			case UNIFORM_TYPE_STORAGE_BUFFER:
			case UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC:
			case UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC: {
				if (uniform.ids.is_empty()) {
					break;
				}
				const BufferInfo *buffer = (const BufferInfo *)uniform.ids[0].id;
				if (binding->dynamic_index != AGC_SHADER_NOT_DYNAMIC) {
					// (it has no place in the table: see command_bind_render_uniform_sets.)
					uniform_set->dynamics.push_back({ buffer, binding->dynamic_index });
				} else if (binding->offset + 16 <= set->table_size) {
					buffer_descriptor(buffer->memory, buffer->size, (uint32_t *)(uniform_set->table + binding->offset));
				}
			} break;
			default:
				// TODO(agc): Buffers that are read as textures are (UNIFORM_TYPE_TEXTURE_BUFFER and
				// the like): the descriptor of a buffer, with the format of its texels.
				ERR_PRINT_ONCE("The AGC driver has no descriptor for a kind of uniform: a shader reads nothing of it.");
				break;
		}
	}
	return UniformSetID(uniform_set);
}

void RenderingDeviceDriverAGC::uniform_set_free(UniformSetID p_uniform_set) {
	UniformSetInfo *uniform_set = (UniformSetInfo *)p_uniform_set.id;
	_memory_free(uniform_set->table, uniform_set->table_bytes);
	memdelete(uniform_set);
}

uint32_t RenderingDeviceDriverAGC::uniform_sets_get_dynamic_offsets(VectorView<UniformSetID> p_uniform_sets, ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count) const {
	// Four bits for each of the sets' buffers that are written every frame:
	// which of its frames' memory it is at (see command_bind_render_uniform_sets).
	uint32_t mask = 0;
	uint32_t shift = 0;
	for (uint32_t i = 0; i < p_set_count; i++) {
		const UniformSetInfo *uniform_set = (const UniformSetInfo *)p_uniform_sets[i].id;
		for (const UniformSetInfo::Dynamic &dynamic : uniform_set->dynamics) {
			mask |= (dynamic.buffer->frame & 0xF) << shift;
			shift += 4;
		}
	}
	return mask;
}

void RenderingDeviceDriverAGC::command_uniform_set_prepare_for_use(CommandBufferID p_cmd_buffer, UniformSetID p_uniform_set, ShaderID p_shader, uint32_t p_set_index) {
	// (a uniform set's table is whole when it is created.)
}

/******************/
/**** TRANSFER ****/
/******************/

// A copy or a fill is done by the GPU when it gets to the command, with its
// packet that copies memory to memory (after Mesa's radv_cp_dma_copy_memory
// and radv_cs_emit_cp_dma, which do a buffer's small copies so). The program
// could copy the same bytes itself, as all of the GPU's memory is its own
// too, but only when the command is recorded: what an earlier command of the
// stream draws or computes would not be in what it copied from, and what it
// wrote would be there for earlier commands to read. The other ways for the
// GPU to do it are a draw or a dispatch for each copy, which need shaders in
// the GPU's code for every kind of format, or stopping the stream at each
// copy for the program to do it once the GPU has caught up, which has the
// program wait for the GPU in the middle of every frame. The packet needs
// neither, and is all there is to do for textures whose rows are in memory
// one after another, which every texture here is but the depth targets and
// the screen's pictures. An emulator runs the packet in order as well.
//
// What the GPU had yet to do is done before the first copy (_write_sync), and
// the copies are done before anything that follows.

void RenderingDeviceDriverAGC::_write_memory(CommandBufferInfo *p_command_buffer, const LocalVector<MemoryWrite> &p_writes) {
	if (p_writes.is_empty()) {
		return;
	}
#ifdef AGC_NO_GPU
	for (const MemoryWrite &write : p_writes) {
		p_command_buffer->writes.push_back(write);
	}
#endif
	// (a copy reads and writes through the cache behind the shaders', so what
	// was drawn and computed is to be there, and no further.)
	_write_sync(p_command_buffer);
	PM4Stream &stream = p_command_buffer->stream;
	bool first = true;
	for (uint32_t i = 0; i < p_writes.size(); i++) {
		const MemoryWrite &write = p_writes[i];
		uint64_t done = 0;
		while (done < write.bytes) {
			uint32_t bytes = (uint32_t)MIN(write.bytes - done, (uint64_t)PM4_DMA_MAX_BYTES);
			bool last = i + 1 == p_writes.size() && done + bytes == write.bytes;
			// (the first waits for the copies before it, the others for
			// what they read to have been written, and what follows the
			// last waits for it.)
			if (write.fill) {
				stream.fill_memory(write.destination + done, (uint32_t)write.source, bytes, first || last);
			} else {
				stream.copy_memory(write.destination + done, write.source + done, bytes, !first, first || last);
			}
			first = false;
			done += bytes;
		}
	}
	// (the part of the GPU that reads indices and the arguments of draws
	// ahead is to wait for the copies too.)
	stream.sync_readers();
	p_command_buffer->sync |= SYNC_READERS;
}

void RenderingDeviceDriverAGC::_copy_rows(LocalVector<MemoryWrite> &r_writes, const uint8_t *p_destination, uint64_t p_destination_pitch, const uint8_t *p_source, uint64_t p_source_pitch, uint64_t p_row_bytes, uint32_t p_rows, bool p_whole) {
	if (p_rows == 0 || p_row_bytes == 0) {
		return;
	}
	MemoryWrite write;
	if (p_rows == 1 || (p_whole && p_destination_pitch == p_source_pitch)) {
		// (one copy, over what is between the rows as well.)
		write.destination = (uint64_t)(uintptr_t)p_destination;
		write.source = (uint64_t)(uintptr_t)p_source;
		write.bytes = p_destination_pitch * (p_rows - 1) + p_row_bytes;
		r_writes.push_back(write);
		return;
	}
	for (uint32_t row = 0; row < p_rows; row++) {
		write.destination = (uint64_t)(uintptr_t)(p_destination + p_destination_pitch * row);
		write.source = (uint64_t)(uintptr_t)(p_source + p_source_pitch * row);
		write.bytes = p_row_bytes;
		r_writes.push_back(write);
	}
}

void RenderingDeviceDriverAGC::command_clear_buffer(CommandBufferID p_cmd_buffer, BufferID p_buffer, uint64_t p_offset, uint64_t p_size) {
	const BufferInfo *buffer = (const BufferInfo *)p_buffer.id;
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	ERR_FAIL_COND(p_offset + p_size > buffer->bytes);
	// The GPU fills with words, at a multiple of four bytes: the bytes before
	// and after those are copied from zeros.
	LocalVector<MemoryWrite> writes;
	uint64_t start = (uint64_t)(uintptr_t)buffer->memory + p_offset;
	uint64_t end = start + p_size;
	uint64_t words_start = MIN(align_up(start, (uint64_t)4), end);
	uint64_t words_end = MAX(end & ~(uint64_t)3, words_start);
	const uint8_t *zeros = nullptr;
	if (words_start > start || end > words_end) {
		zeros = _transient_allocate(command_buffer, 4, 4);
		if (zeros == nullptr) {
			return;
		}
		memset((void *)zeros, 0, 4);
	}
	MemoryWrite write;
	if (words_start > start) {
		write.destination = start;
		write.source = (uint64_t)(uintptr_t)zeros;
		write.bytes = words_start - start;
		writes.push_back(write);
	}
	if (words_end > words_start) {
		write.destination = words_start;
		write.source = 0;
		write.bytes = words_end - words_start;
		write.fill = true;
		writes.push_back(write);
		write.fill = false;
	}
	if (end > words_end) {
		write.destination = words_end;
		write.source = (uint64_t)(uintptr_t)zeros;
		write.bytes = end - words_end;
		writes.push_back(write);
	}
	_write_memory(command_buffer, writes);
}

void RenderingDeviceDriverAGC::command_copy_buffer(CommandBufferID p_cmd_buffer, BufferID p_src_buffer, BufferID p_dst_buffer, VectorView<BufferCopyRegion> p_regions) {
	const BufferInfo *source = (const BufferInfo *)p_src_buffer.id;
	const BufferInfo *destination = (const BufferInfo *)p_dst_buffer.id;
	LocalVector<MemoryWrite> writes;
	for (uint32_t i = 0; i < p_regions.size(); i++) {
		const BufferCopyRegion &region = p_regions[i];
		ERR_CONTINUE(region.src_offset + region.size > source->bytes || region.dst_offset + region.size > destination->bytes);
		MemoryWrite write;
		write.destination = (uint64_t)(uintptr_t)destination->memory + region.dst_offset;
		write.source = (uint64_t)(uintptr_t)source->memory + region.src_offset;
		write.bytes = region.size;
		writes.push_back(write);
	}
	_write_memory((CommandBufferInfo *)p_cmd_buffer.id, writes);
}

RenderingDeviceDriverAGC::FormatUnits RenderingDeviceDriverAGC::_format_units(DataFormat p_format) const {
	FormatUnits units;
	get_compressed_image_format_block_dimensions(p_format, units.width, units.height);
	bool compressed = units.width > 1 || units.height > 1;
	units.bytes = compressed ? get_compressed_image_format_block_byte_size(p_format) : get_image_format_pixel_size(p_format);
	return units;
}

void RenderingDeviceDriverAGC::command_copy_texture(CommandBufferID p_cmd_buffer, TextureID p_src_texture, TextureLayout p_src_texture_layout, TextureID p_dst_texture, TextureLayout p_dst_texture_layout, VectorView<TextureCopyRegion> p_regions) {
	const TextureInfo *source = (const TextureInfo *)p_src_texture.id;
	const TextureInfo *destination = (const TextureInfo *)p_dst_texture.id;
	// TODO(agc): The screen's pictures, whose rows are not one after another (by drawing one texture to the other).
	ERR_FAIL_COND_MSG(source->tile_mode != PM4_TILE_LINEAR || destination->tile_mode != PM4_TILE_LINEAR, "Only textures whose rows are in order can be copied.");
	FormatUnits units = _format_units(source->format.format);
	LocalVector<MemoryWrite> writes;
	for (uint32_t i = 0; i < p_regions.size(); i++) {
		const TextureCopyRegion &region = p_regions[i];
		uint32_t source_level = source->base_mipmap + region.src_subresources.mipmap;
		uint32_t destination_level = destination->base_mipmap + region.dst_subresources.mipmap;
		ERR_CONTINUE(source_level >= source->levels.size() || destination_level >= destination->levels.size());
		const TextureLevel &from_level = source->levels[source_level];
		const TextureLevel &to_level = destination->levels[destination_level];
		uint32_t rows = (region.size.y + units.height - 1) / units.height;
		uint64_t row_bytes = (uint64_t)((region.size.x + units.width - 1) / units.width) * units.bytes;
		uint64_t from_x = (uint64_t)(region.src_offset.x / units.width) * units.bytes;
		uint64_t to_x = (uint64_t)(region.dst_offset.x / units.width) * units.bytes;
		uint32_t from_y = region.src_offset.y / units.height;
		uint32_t to_y = region.dst_offset.y / units.height;
		ERR_CONTINUE(from_x + row_bytes > from_level.row_pitch || to_x + row_bytes > to_level.row_pitch || from_y + rows > from_level.rows || to_y + rows > to_level.rows);
		// (the layers of the region, or the slices of a 3D texture.)
		uint32_t layers = MAX(region.src_subresources.layer_count, 1u);
		uint32_t slices = MAX(region.size.z, 1);
		// (rows that are all of a level's are copied with what is between them.)
		bool whole = from_x == 0 && to_x == 0 && region.size.x == (int32_t)from_level.width && from_level.width == to_level.width;
		for (uint32_t layer = 0; layer < layers; layer++) {
			for (uint32_t slice = 0; slice < slices; slice++) {
				const uint8_t *from = _texture_rows(source, source_level, region.src_subresources.base_layer + layer, region.src_offset.z + slice);
				uint8_t *to = _texture_rows(destination, destination_level, region.dst_subresources.base_layer + layer, region.dst_offset.z + slice);
				_copy_rows(writes, to + (uint64_t)to_y * to_level.row_pitch + to_x, to_level.row_pitch, from + (uint64_t)from_y * from_level.row_pitch + from_x, from_level.row_pitch, row_bytes, rows, whole);
			}
		}
	}
	_write_memory((CommandBufferInfo *)p_cmd_buffer.id, writes);
}

void RenderingDeviceDriverAGC::command_resolve_texture(CommandBufferID p_cmd_buffer, TextureID p_src_texture, TextureLayout p_src_texture_layout, uint32_t p_src_layer, uint32_t p_src_mipmap, TextureID p_dst_texture, TextureLayout p_dst_texture_layout, uint32_t p_dst_layer, uint32_t p_dst_mipmap) {
	// TODO(agc): Never asked for, as no texture has more than one sample: see texture_get_nearest_supported_samples.
}

void RenderingDeviceDriverAGC::command_clear_color_texture(CommandBufferID p_cmd_buffer, TextureID p_texture, TextureLayout p_texture_layout, const Color &p_color, const TextureSubresourceRange &p_subresources) {
	const TextureInfo *texture = (const TextureInfo *)p_texture.id;
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	uint32_t layers = MAX(p_subresources.layer_count, 1u);
	uint32_t levels = MAX(p_subresources.mipmap_count, 1u);

	if (!(texture->format.usage_bits & TEXTURE_USAGE_COLOR_ATTACHMENT_BIT)) {
		// A texture that is not drawn to is filled, with a word that is its
		// texel (once, twice or four times over).
		// TODO(agc): Colours other than zeros in the formats that are not 8 bits a component.
		uint32_t word = 0;
		DataFormat data_format = texture->format.format;
		bool zeros = p_color.r == 0 && p_color.g == 0 && p_color.b == 0 && p_color.a == 0;
		if (!zeros) {
			Color color = p_color;
			if (data_format == DATA_FORMAT_R8G8B8A8_SRGB) {
				color = p_color.linear_to_srgb();
			}
			uint32_t r = (uint32_t)CLAMP(color.r * 255.0f + 0.5f, 0.0f, 255.0f);
			uint32_t g = (uint32_t)CLAMP(color.g * 255.0f + 0.5f, 0.0f, 255.0f);
			uint32_t b = (uint32_t)CLAMP(color.b * 255.0f + 0.5f, 0.0f, 255.0f);
			uint32_t a = (uint32_t)CLAMP(color.a * 255.0f + 0.5f, 0.0f, 255.0f);
			switch (data_format) {
				case DATA_FORMAT_R8G8B8A8_UNORM:
				case DATA_FORMAT_R8G8B8A8_SRGB:
					word = r | (g << 8) | (b << 16) | (a << 24);
					break;
				case DATA_FORMAT_R8G8_UNORM:
					word = r | (g << 8) | (r << 16) | (g << 24);
					break;
				case DATA_FORMAT_R8_UNORM:
					word = r * 0x01010101u;
					break;
				default:
					ERR_PRINT_ONCE("The AGC driver does not clear a texture of this format to a colour: it is cleared to zeros.");
					break;
			}
		}
		LocalVector<MemoryWrite> writes;
		for (uint32_t layer = 0; layer < layers; layer++) {
			for (uint32_t i = 0; i < levels; i++) {
				uint32_t level_index = texture->base_mipmap + p_subresources.base_mipmap + i;
				if (level_index >= texture->levels.size()) {
					continue;
				}
				const TextureLevel &level = texture->levels[level_index];
				for (uint32_t slice = 0; slice < level.depth; slice++) {
					MemoryWrite write;
					write.destination = (uint64_t)(uintptr_t)_texture_rows(texture, level_index, p_subresources.base_layer + layer, slice);
					write.source = word;
					write.bytes = level.bytes & ~(uint64_t)3;
					write.fill = true;
					writes.push_back(write);
				}
			}
		}
		_write_memory(command_buffer, writes);
		return;
	}

	_write_sync(command_buffer);
	command_buffer->sync |= SYNC_COLOR;
	// Each level of each layer in the range is drawn over, as an attachment
	// that starts cleared is.
	// TODO(agc): 3D textures past their first slice.
	TextureInfo part = *texture;
	part.bytes = 0;
	part.layers = 1;
	part.mipmaps = 1;
	for (uint32_t layer = 0; layer < layers; layer++) {
		for (uint32_t level = 0; level < levels; level++) {
			part.base_layer = texture->base_layer + p_subresources.base_layer + layer;
			part.base_mipmap = texture->base_mipmap + p_subresources.base_mipmap + level;
			if (part.base_mipmap >= part.levels.size()) {
				continue;
			}
			const TextureLevel &texels = part.levels[part.base_mipmap];
			_write_default_state(command_buffer->stream);
			_write_clear(command_buffer->stream, &part, p_color, Rect2i(0, 0, texels.width, texels.height));
		}
	}
	command_buffer->pipeline_changed = true;
}

void RenderingDeviceDriverAGC::command_clear_depth_stencil_texture(CommandBufferID p_cmd_buffer, TextureID p_texture, TextureLayout p_texture_layout, float p_depth, uint8_t p_stencil, const TextureSubresourceRange &p_subresources) {
	const TextureInfo *texture = (const TextureInfo *)p_texture.id;
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	if (texture->tile_mode != PM4_TILE_DEPTH) {
		// TODO(agc): A depth texture that is not drawn to, which the program writes.
		return;
	}
	_write_sync(command_buffer);
	command_buffer->sync |= SYNC_DEPTH;
	// Each layer in the range is drawn over (see _write_depth_clear).
	TextureInfo part = *texture;
	part.bytes = 0;
	part.layers = 1;
	uint32_t layers = MAX(p_subresources.layer_count, 1u);
	for (uint32_t layer = 0; layer < layers; layer++) {
		part.base_layer = texture->base_layer + p_subresources.base_layer + layer;
		_write_default_state(command_buffer->stream);
		_write_depth_clear(command_buffer->stream, &part, p_subresources.aspect.has_flag(TEXTURE_ASPECT_DEPTH_BIT), p_depth, p_subresources.aspect.has_flag(TEXTURE_ASPECT_STENCIL_BIT), p_stencil, Rect2i(0, 0, part.levels[0].width, part.levels[0].height));
	}
	_write_depth_target(command_buffer->stream, nullptr);
	command_buffer->pipeline_changed = true;
}

void RenderingDeviceDriverAGC::command_copy_buffer_to_texture(CommandBufferID p_cmd_buffer, BufferID p_src_buffer, TextureID p_dst_texture, TextureLayout p_dst_texture_layout, VectorView<BufferTextureCopyRegion> p_regions) {
	const BufferInfo *buffer = (const BufferInfo *)p_src_buffer.id;
	const TextureInfo *texture = (const TextureInfo *)p_dst_texture.id;
	if (texture->tile_mode == PM4_TILE_DEPTH) {
		// A texture that depth is tested against is written by drawing to it,
		// which is done for texels that are all the same depth (as those of the
		// textures that the engine has for where there is no depth are).
		// TODO(agc): Other depths (a pixel shader that writes the depth it reads from the buffer).
		// (the depth is read from the buffer when the command is recorded, so
		// it is to be what the program wrote there, and not a copy's.)
		CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
		_write_sync(command_buffer);
		command_buffer->sync |= SYNC_DEPTH;
		bool depth_16 = texture->format.format == DATA_FORMAT_D16_UNORM || texture->format.format == DATA_FORMAT_D16_UNORM_S8_UINT;
		uint32_t texel_bytes = depth_16 ? 2 : 4;
		for (uint32_t i = 0; i < p_regions.size(); i++) {
			const BufferTextureCopyRegion &region = p_regions[i];
			if (region.texture_subresource.aspect != TEXTURE_ASPECT_DEPTH || region.texture_subresource.mipmap != 0) {
				continue;
			}
			uint32_t columns = region.texture_region_size.x;
			uint32_t rows = region.texture_region_size.y;
			uint64_t pitch = region.row_pitch != 0 ? region.row_pitch : (uint64_t)columns * texel_bytes;
			ERR_CONTINUE(columns == 0 || rows == 0 || region.buffer_offset + pitch * (rows - 1) + (uint64_t)columns * texel_bytes > buffer->bytes);
			const uint8_t *from = buffer->memory + region.buffer_offset;
			bool same = true;
			for (uint32_t row = 0; same && row < rows; row++) {
				for (uint32_t column = 0; same && column < columns; column++) {
					same = memcmp(from, from + pitch * row + (uint64_t)column * texel_bytes, texel_bytes) == 0;
				}
			}
			if (!same) {
				ERR_PRINT_ONCE("The AGC driver writes a texture that depth is tested against with one depth only: a copy to one of several depths is not done.");
				continue;
			}
			float depth = 0.0f;
			if (depth_16) {
				uint16_t value;
				memcpy(&value, from, 2);
				depth = value / 65535.0f;
			} else {
				memcpy(&depth, from, 4);
			}
			TextureInfo part = *texture;
			part.bytes = 0;
			part.layers = 1;
			part.base_layer = texture->base_layer + region.texture_subresource.layer;
			_write_default_state(command_buffer->stream);
			_write_depth_clear(command_buffer->stream, &part, true, depth, false, 0, Rect2i(region.texture_offset.x, region.texture_offset.y, region.texture_region_size.x, region.texture_region_size.y));
			_write_depth_target(command_buffer->stream, nullptr);
			command_buffer->pipeline_changed = true;
		}
		return;
	}
	ERR_FAIL_COND_MSG(texture->tile_mode != PM4_TILE_LINEAR, "Only a texture whose rows are in order can be copied to.");
	FormatUnits units = _format_units(texture->format.format);
	LocalVector<MemoryWrite> writes;
	for (uint32_t i = 0; i < p_regions.size(); i++) {
		const BufferTextureCopyRegion &region = p_regions[i];
		uint32_t level_index = texture->base_mipmap + region.texture_subresource.mipmap;
		ERR_CONTINUE(level_index >= texture->levels.size());
		const TextureLevel &level = texture->levels[level_index];
		uint32_t rows = (region.texture_region_size.y + units.height - 1) / units.height;
		uint64_t row_bytes = (uint64_t)((region.texture_region_size.x + units.width - 1) / units.width) * units.bytes;
		uint64_t x = (uint64_t)(region.texture_offset.x / units.width) * units.bytes;
		uint32_t y = region.texture_offset.y / units.height;
		// (the buffer's rows are as far apart as the region says, or have nothing between them.)
		uint64_t pitch = region.row_pitch != 0 ? region.row_pitch : row_bytes;
		uint32_t slices = MAX(region.texture_region_size.z, 1);
		ERR_CONTINUE(x + row_bytes > level.row_pitch || y + rows > level.rows);
		ERR_CONTINUE(rows > 0 && region.buffer_offset + pitch * ((uint64_t)rows * slices - 1) + row_bytes > buffer->bytes);
		bool whole = x == 0 && region.texture_region_size.x == (int32_t)level.width;
		for (uint32_t slice = 0; slice < slices; slice++) {
			uint8_t *to = _texture_rows(texture, level_index, region.texture_subresource.layer, region.texture_offset.z + slice);
			const uint8_t *from = buffer->memory + region.buffer_offset + pitch * rows * slice;
			_copy_rows(writes, to + (uint64_t)y * level.row_pitch + x, level.row_pitch, from, pitch, row_bytes, rows, whole);
		}
	}
	_write_memory((CommandBufferInfo *)p_cmd_buffer.id, writes);
}

void RenderingDeviceDriverAGC::command_copy_texture_to_buffer(CommandBufferID p_cmd_buffer, TextureID p_src_texture, TextureLayout p_src_texture_layout, BufferID p_dst_buffer, VectorView<BufferTextureCopyRegion> p_regions) {
	const TextureInfo *texture = (const TextureInfo *)p_src_texture.id;
	const BufferInfo *buffer = (const BufferInfo *)p_dst_buffer.id;
	ERR_FAIL_COND_MSG(texture->tile_mode != PM4_TILE_LINEAR, "Only a texture whose rows are in order can be copied from.");
	FormatUnits units = _format_units(texture->format.format);
	LocalVector<MemoryWrite> writes;
	for (uint32_t i = 0; i < p_regions.size(); i++) {
		const BufferTextureCopyRegion &region = p_regions[i];
		uint32_t level_index = texture->base_mipmap + region.texture_subresource.mipmap;
		ERR_CONTINUE(level_index >= texture->levels.size());
		const TextureLevel &level = texture->levels[level_index];
		uint32_t rows = (region.texture_region_size.y + units.height - 1) / units.height;
		uint64_t row_bytes = (uint64_t)((region.texture_region_size.x + units.width - 1) / units.width) * units.bytes;
		uint64_t x = (uint64_t)(region.texture_offset.x / units.width) * units.bytes;
		uint32_t y = region.texture_offset.y / units.height;
		uint64_t pitch = region.row_pitch != 0 ? region.row_pitch : row_bytes;
		uint32_t slices = MAX(region.texture_region_size.z, 1);
		ERR_CONTINUE(x + row_bytes > level.row_pitch || y + rows > level.rows);
		ERR_CONTINUE(rows > 0 && region.buffer_offset + pitch * ((uint64_t)rows * slices - 1) + row_bytes > buffer->bytes);
		// (a whole level whose rows are as far apart in the buffer is one
		// copy, which starts where the level does.)
		bool whole = x == 0 && region.texture_region_size.x == (int32_t)level.width;
		for (uint32_t slice = 0; slice < slices; slice++) {
			const uint8_t *from = _texture_rows(texture, level_index, region.texture_subresource.layer, region.texture_offset.z + slice);
			uint8_t *to = buffer->memory + region.buffer_offset + pitch * rows * slice;
			_copy_rows(writes, to, pitch, from + (uint64_t)y * level.row_pitch + x, level.row_pitch, row_bytes, rows, whole);
		}
	}
	_write_memory((CommandBufferInfo *)p_cmd_buffer.id, writes);
}

/******************/
/**** PIPELINE ****/
/******************/

void RenderingDeviceDriverAGC::pipeline_free(PipelineID p_pipeline) {
	// (the code that fetches its vertices is its shader's, for other pipelines of the shader to use.)
	PipelineInfo *pipeline = (PipelineInfo *)p_pipeline.id;
	if (pipeline->constants != nullptr) {
		_memory_free(pipeline->constants, pipeline->constants_bytes);
	}
	memdelete(pipeline);
}

bool RenderingDeviceDriverAGC::_pipeline_constants(PipelineInfo *p_pipeline, VectorView<PipelineSpecializationConstant> p_specialization_constants) {
	const ShaderInfo *shader = p_pipeline->shader;
	if (shader == nullptr || shader->constants_set >= AGC_SHADER_MAX_SETS) {
		// (code that was compiled with the values that the constants have in
		// the shader's source, or a shader with no constants.)
		return true;
	}
	const AGCShaderSet *set = agc_shader_layout_set(shader->layout, shader->constants_set);
	const AGCShaderBinding *binding = agc_shader_layout_find(shader->layout, shader->constants_set, 0);
	ERR_FAIL_COND_V(set == nullptr || binding == nullptr || binding->offset + 16 > set->table_size, false);

	// A word for each constant up to the one with the highest id, after the
	// table whose only descriptor is of them.
	uint32_t words = 0;
	for (const Pair<uint32_t, uint32_t> &constant : shader->specialization) {
		words = MAX(words, constant.first + 1);
	}
	for (uint32_t i = 0; i < p_specialization_constants.size(); i++) {
		words = MAX(words, p_specialization_constants[i].constant_id + 1);
	}
	ERR_FAIL_COND_V(words > 4096, false);
	const uint64_t values_at = align_up(set->table_size, 16);
	p_pipeline->constants = _memory_allocate(values_at + MAX(words, 4u) * 4, Memory::GRANULARITY, &p_pipeline->constants_bytes);
	if (p_pipeline->constants == nullptr) {
		return false;
	}
	memset(p_pipeline->constants, 0, p_pipeline->constants_bytes);
	uint32_t *values = (uint32_t *)(p_pipeline->constants + values_at);
	for (const Pair<uint32_t, uint32_t> &constant : shader->specialization) {
		values[constant.first] = constant.second;
	}
	for (uint32_t i = 0; i < p_specialization_constants.size(); i++) {
		values[p_specialization_constants[i].constant_id] = p_specialization_constants[i].int_value;
	}
	buffer_descriptor((const uint8_t *)values, MAX(words, 4u) * 4, (uint32_t *)(p_pipeline->constants + binding->offset));
	return true;
}

// ----- BINDING -----

void RenderingDeviceDriverAGC::command_bind_push_constants(CommandBufferID p_cmd_buffer, ShaderID p_shader, uint32_t p_first_index, VectorView<uint32_t> p_data) {
	// (a draw gives each stage what it reads of them: see _write_bindings.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	for (uint32_t i = 0; i < p_data.size(); i++) {
		if (p_first_index + i < CommandBufferInfo::MAX_PUSH_CONSTANT_WORDS) {
			command_buffer->push_constants[p_first_index + i] = p_data[i];
		}
	}
	command_buffer->push_constants_changed = true;
	command_buffer->compute_push_constants_changed = true;
}

// ----- CACHE -----

bool RenderingDeviceDriverAGC::pipeline_cache_create(const Vector<uint8_t> &p_data) {
	// (shaders are machine code already, so a pipeline is not compiled and there is nothing to keep of one.)
	return false;
}

void RenderingDeviceDriverAGC::pipeline_cache_free() {
}

size_t RenderingDeviceDriverAGC::pipeline_cache_query_size() {
	return 0;
}

Vector<uint8_t> RenderingDeviceDriverAGC::pipeline_cache_serialize() {
	return Vector<uint8_t>();
}

/*******************/
/**** RENDERING ****/
/*******************/

// ----- SUBPASS -----

RDD::RenderPassID RenderingDeviceDriverAGC::render_pass_create(VectorView<Attachment> p_attachments, VectorView<Subpass> p_subpasses, VectorView<SubpassDependency> p_subpass_dependencies, uint32_t p_view_count, AttachmentReference p_fragment_density_map_attachment) {
	RenderPassInfo *render_pass = memnew(RenderPassInfo);
	render_pass->attachments.resize(p_attachments.size());
	for (uint32_t i = 0; i < p_attachments.size(); i++) {
		render_pass->attachments[i] = p_attachments[i];
	}
	render_pass->subpasses.resize(p_subpasses.size());
	for (uint32_t i = 0; i < p_subpasses.size(); i++) {
		render_pass->subpasses[i] = p_subpasses[i];
	}
	render_pass->view_count = p_view_count;
	return RenderPassID(render_pass);
}

void RenderingDeviceDriverAGC::render_pass_free(RenderPassID p_render_pass) {
	RenderPassInfo *render_pass = (RenderPassInfo *)p_render_pass.id;
	memdelete(render_pass);
}

// ----- COMMANDS -----

const agc_shader *RenderingDeviceDriverAGC::_clear_pixel_shader(const Color &p_color) {
	ClearColor color;
	color.bits[0] = pm4_float(p_color.r);
	color.bits[1] = pm4_float(p_color.g);
	color.bits[2] = pm4_float(p_color.b);
	color.bits[3] = pm4_float(p_color.a);

	MutexLock lock(clear_mutex);
	ClearShader **found = clear_pixel_shaders.getptr(color);
	if (found != nullptr) {
		return &(*found)->shader;
	}

	// TODO(agc): One pixel shader that is given the colour in a word of its
	// own, instead of one for each colour: a colour that changes every frame
	// makes a shader every frame, and the system has no call that forgets one.
	ClearShader *shader = memnew(ClearShader);
	shader->code = _memory_allocate(CLEAR_PIXEL_WORDS * sizeof(uint32_t), 256, &shader->code_bytes);
	if (shader->code == nullptr) {
		memdelete(shader);
		ERR_FAIL_V_MSG(nullptr, "Out of the memory that the GPU reads.");
	}
	clear_pixel_code((uint32_t *)shader->code, color.bits);
	if (!agc_shader_create(&shader->shader, AGC_SHADER_PIXEL, (const uint32_t *)shader->code, CLEAR_PIXEL_WORDS * sizeof(uint32_t))) {
		_memory_free(shader->code, shader->code_bytes);
		memdelete(shader);
		ERR_FAIL_V_MSG(nullptr, "The console did not take the shader that a render target is cleared with.");
	}
	clear_pixel_shaders.insert(color, shader);
	return &shader->shader;
}

bool RenderingDeviceDriverAGC::_write_color_target(PM4Stream &p_stream, uint32_t p_slot, const TextureInfo *p_texture) const {
	PM4ColorFormat format;
	PM4NumberType numbers;
	PM4ChannelOrder order;
	DataFormat data_format = p_texture->view.format != DATA_FORMAT_MAX ? p_texture->view.format : p_texture->format.format;
	if (!color_target_format(data_format, format, numbers, order)) {
		return false;
	}
	// TODO(agc): A target with more than one sample a texel (PM4_CB_COLOR0_ATTRIB), and
	// one of more than one layer (PM4_CB_COLOR0_VIEW), which a draw to several views has.
	if (p_texture->format.samples != TEXTURE_SAMPLES_1 || p_texture->base_mipmap >= p_texture->levels.size()) {
		return false;
	}

	uint64_t address = (uint64_t)(uintptr_t)p_texture->memory;
	uint32_t view = 0;
	uint32_t width = 0, height = 0, last_level = 0;
	if (p_texture->levels.size() > 1 && p_texture->format.depth <= 1 && p_texture->tile_mode == PM4_TILE_LINEAR) {
		// The texture is the target, and which level and layer of it are drawn
		// to is said beside it (after Mesa's ac_init_cb_surface), as they are
		// to a shader that reads it: an emulator that is given the level as a
		// picture of its own does not find what was drawn to it in the texture.
		view = p_texture->base_layer | (p_texture->base_layer << 13) | (p_texture->base_mipmap << 26);
		width = p_texture->levels[0].width;
		height = p_texture->levels[0].height;
		last_level = p_texture->levels.size() - 1;
	} else {
		// The level of the layer that is drawn to is given as a picture of its own.
		const TextureLevel &level = p_texture->levels[p_texture->base_mipmap];
		address += (uint64_t)p_texture->base_layer * p_texture->layer_bytes + level.offset;
		width = level.width;
		height = level.height;
	}
	uint32_t beside = p_slot * PM4_CB_COLOR_STRIDE;
	uint32_t later = p_slot * PM4_CB_COLOR_EXT_STRIDE;
	p_stream.set_context(PM4_CB_COLOR0_BASE + beside, (uint32_t)(address >> 8));
	p_stream.set_context(PM4_CB_COLOR0_BASE_EXT + later, (uint32_t)(address >> 40) & 0xFF);
	p_stream.set_context(PM4_CB_COLOR0_VIEW + beside, view);
	p_stream.set_context(PM4_CB_COLOR0_INFO + beside, pm4_color_info(format, numbers, order));
	p_stream.set_context(PM4_CB_COLOR0_ATTRIB + beside, 0);
	p_stream.set_context(PM4_CB_COLOR0_ATTRIB2 + later, (height - 1) | ((width - 1) << 14) | (last_level << 28));
	p_stream.set_context(PM4_CB_COLOR0_ATTRIB3 + later, (PM4_RESOURCE_2D << 24) | ((uint32_t)p_texture->tile_mode << 14));
	return true;
}

// The registers of the depth target (after Mesa's radv_gfx6_emit_fb_ds_state
// and ac_init_ds_surface, for a GPU of this generation and a target that has
// no summary of itself), or of there being none (its radv_gfx6_emit_null_ds_state).
bool RenderingDeviceDriverAGC::_write_depth_target(PM4Stream &p_stream, const TextureInfo *p_texture) const {
	PM4DepthFormat format = PM4_DEPTH_INVALID;
	uint32_t depth_bytes = 0;
	bool stencil = false;
	bool bound = p_texture != nullptr && p_texture->tile_mode == PM4_TILE_DEPTH && p_texture->format.samples == TEXTURE_SAMPLES_1 && depth_target_format(p_texture->format.format, format, depth_bytes, stencil);
	// (the middle of a pixel is where its depth is taken.)
	p_stream.set_context(PM4_DB_RENDER_OVERRIDE2, 1u << 27);
	if (!bound) {
		uint32_t none[2] = { PM4_DEPTH_INVALID, 0 };
		p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_DB_Z_INFO, none, 2);
		p_stream.set_context(PM4_DB_RENDER_CONTROL, 0);
		return p_texture == nullptr;
	}

	const TextureLevel &level = p_texture->levels[0];
	uint32_t first_layer = p_texture->base_layer;
	uint32_t last_layer = p_texture->base_layer + MAX(p_texture->layers, 1u) - 1;
	uint64_t depth_address = (uint64_t)(uintptr_t)p_texture->memory;
	uint64_t stencil_address = stencil ? depth_address + p_texture->stencil_offset : depth_address;
	// (bits 5 and 6: neither is kept in a compressed form.)
	p_stream.set_context(PM4_DB_RENDER_CONTROL, (1u << 5) | (1u << 6));
	p_stream.set_context(PM4_DB_DEPTH_VIEW, (first_layer & 0x7FF) | ((last_layer & 0x7FF) << 13));
	p_stream.set_context(PM4_DB_HTILE_DATA_BASE, 0);
	p_stream.set_context(PM4_DB_DEPTH_SIZE_XY, (level.width - 1) | ((level.height - 1) << 16));
	uint32_t target[6] = {
		(uint32_t)format | ((uint32_t)PM4_TILE_DEPTH << 4),
		stencil ? (1u | ((uint32_t)PM4_TILE_DEPTH << 4) | (1u << 29)) : 0u,
		(uint32_t)(depth_address >> 8),
		(uint32_t)(stencil_address >> 8),
		(uint32_t)(depth_address >> 8),
		(uint32_t)(stencil_address >> 8),
	};
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_DB_Z_INFO, target, 6);
	uint32_t high[5] = {
		(uint32_t)(depth_address >> 40) & 0xFF,
		(uint32_t)(stencil_address >> 40) & 0xFF,
		(uint32_t)(depth_address >> 40) & 0xFF,
		(uint32_t)(stencil_address >> 40) & 0xFF,
		0,
	};
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_DB_Z_READ_BASE_HI, high, 5);
	return true;
}

// A depth target is cleared as Mesa's driver clears one that has no summary
// of itself (its meta clear): a triangle over it is drawn with a depth test
// that always passes and writes, at the depth it is cleared to, and with a
// stencil test that always passes and replaces the stencil with the value.
void RenderingDeviceDriverAGC::_write_depth_clear(PM4Stream &p_stream, const TextureInfo *p_texture, bool p_clear_depth, float p_depth, bool p_clear_stencil, uint32_t p_stencil, const Rect2i &p_rect) {
	if (!clear_vertex_shader_created) {
		return;
	}
	PM4DepthFormat format = PM4_DEPTH_INVALID;
	uint32_t depth_bytes = 0;
	bool stencil = false;
	if (p_texture->tile_mode != PM4_TILE_DEPTH || !depth_target_format(p_texture->format.format, format, depth_bytes, stencil)) {
		return;
	}
	p_clear_depth = p_clear_depth && format != PM4_DEPTH_INVALID;
	p_clear_stencil = p_clear_stencil && stencil;
	if (!p_clear_depth && !p_clear_stencil) {
		return;
	}
	// (a pixel shader that no colour of is written: the GPU is to have one.)
	const agc_shader *pixel_shader = _clear_pixel_shader(Color(0, 0, 0, 0));
	if (pixel_shader == nullptr || !_write_depth_target(p_stream, p_texture)) {
		return;
	}
	p_stream.set_context(PM4_CB_TARGET_MASK, 0);
	p_stream.set_context(PM4_CB_SHADER_MASK, 0);
	p_stream.set_context(PM4_SPI_SHADER_COL_FORMAT, 0);

	uint32_t control = 0;
	if (p_clear_depth) {
		control |= (1u << 1) | (1u << 2) | ((uint32_t)COMPARE_OP_ALWAYS << 4);
	}
	if (p_clear_stencil) {
		control |= (1u << 0) | ((uint32_t)COMPARE_OP_ALWAYS << 8);
		uint32_t replace = stencil_operation(STENCIL_OP_REPLACE);
		p_stream.set_context(PM4_DB_STENCIL_CONTROL, replace | (replace << 4) | (replace << 8));
		p_stream.set_context(PM4_DB_STENCILREFMASK, (p_stencil & 0xFF) | (0xFFu << 8) | (0xFFu << 16) | (1u << 24));
	}
	p_stream.set_context(PM4_DB_DEPTH_CONTROL, control);

	// The triangle of _write_clear, with the viewport's depth all the one depth
	// (the vertex shader's is 0, which the viewport adds its offset to).
	const TextureLevel &level = p_texture->levels[0];
	uint32_t viewport[6] = {
		pm4_float(level.width * 2.0f),
		pm4_float(level.width / 2.0f),
		pm4_float(level.height * 2.0f),
		pm4_float((float)level.height),
		pm4_float(0.0f),
		pm4_float(CLAMP(p_depth, 0.0f, 1.0f)),
	};
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_PA_CL_VPORT_XSCALE, viewport, 6);
	_write_scissor(p_stream, p_rect);

	p_stream.set_uconfig(PM4_VGT_PRIMITIVE_TYPE, PM4_PRIMITIVE_TRIANGLE_LIST);
	p_stream.set_shader(clear_vertex_shader.program[0].offset, clear_vertex_shader.program[0].value);
	p_stream.set_shader(clear_vertex_shader.program[1].offset, clear_vertex_shader.program[1].value);
	p_stream.set_shader(pixel_shader->program[0].offset, pixel_shader->program[0].value);
	p_stream.set_shader(pixel_shader->program[1].offset, pixel_shader->program[1].value);
	p_stream.draw_auto(3);
	p_stream.set_context(PM4_DB_DEPTH_CONTROL, 0);
}

void RenderingDeviceDriverAGC::_write_viewport(PM4Stream &p_stream, const Rect2i &p_rect) const {
	// The shader's x of -1 to 1 is the rectangle's left to its right, its y of
	// -1 to 1 the rectangle's top to its bottom, and its depth of 0 to 1 is
	// the depth (with the bit of PM4_PA_CL_CLIP_CNTL that says it is 0 to 1).
	uint32_t values[6] = {
		pm4_float(p_rect.size.x / 2.0f),
		pm4_float(p_rect.position.x + p_rect.size.x / 2.0f),
		pm4_float(p_rect.size.y / 2.0f),
		pm4_float(p_rect.position.y + p_rect.size.y / 2.0f),
		pm4_float(1.0f),
		pm4_float(0.0f),
	};
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_PA_CL_VPORT_XSCALE, values, 6);
	uint32_t depths[2] = { pm4_float(0.0f), pm4_float(1.0f) };
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_PA_SC_VPORT_ZMIN_0, depths, 2);
}

void RenderingDeviceDriverAGC::_write_scissor(PM4Stream &p_stream, const Rect2i &p_rect) const {
	// (the registers have 15 bits for each coordinate, and 16384 is the most a target is.)
	uint32_t left = CLAMP(p_rect.position.x, 0, 16384);
	uint32_t top = CLAMP(p_rect.position.y, 0, 16384);
	uint32_t right = CLAMP(p_rect.position.x + p_rect.size.x, 0, 16384);
	uint32_t bottom = CLAMP(p_rect.position.y + p_rect.size.y, 0, 16384);
	uint32_t values[2] = { left | (top << 16), right | (bottom << 16) };
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_PA_SC_VPORT_SCISSOR_0_TL, values, 2);
}

void RenderingDeviceDriverAGC::_write_clear(PM4Stream &p_stream, const TextureInfo *p_texture, const Color &p_color, const Rect2i &p_rect) {
	if (!clear_vertex_shader_created) {
		return;
	}
	PM4ColorFormat format;
	PM4NumberType numbers;
	PM4ChannelOrder order;
	DataFormat data_format = p_texture->view.format != DATA_FORMAT_MAX ? p_texture->view.format : p_texture->format.format;
	if (!color_target_format(data_format, format, numbers, order) || numbers == PM4_NUMBER_UINT || numbers == PM4_NUMBER_SINT) {
		return;
	}
	const agc_shader *pixel_shader = _clear_pixel_shader(p_color);
	if (pixel_shader == nullptr) {
		return;
	}

	// The target alone, as the first.
	if (!_write_color_target(p_stream, 0, p_texture)) {
		return;
	}
	p_stream.set_context(PM4_CB_TARGET_MASK, 0xF);
	p_stream.set_context(PM4_CB_SHADER_MASK, 0xF);
	p_stream.set_context(PM4_SPI_SHADER_COL_FORMAT, PM4_SHADER_COL_FORMAT_32_ABGR);

	// One triangle that covers the target. The vertex shader's triangle is
	// (-0.5, -0.5), (0.5, -0.5), (0, 0.5), and the rectangle of -0.25 to 0.25
	// by -0.5 to 0 is inside it, so the viewport is the one that has that
	// rectangle where the target is: four times its width and its height.
	// TODO(agc): A vertex shader whose triangle is (-1, -1), (3, -1), (-1, 3)
	// covers the target with a viewport of the target's own size, which a
	// target of more than a quarter of the largest viewport needs.
	const TextureLevel &level = p_texture->levels[p_texture->base_mipmap];
	uint32_t viewport[6] = {
		pm4_float(level.width * 2.0f),
		pm4_float(level.width / 2.0f),
		pm4_float(level.height * 2.0f),
		pm4_float((float)level.height),
		pm4_float(1.0f),
		pm4_float(0.0f),
	};
	p_stream.set_registers(PM4_SET_CONTEXT_REG, PM4_PA_CL_VPORT_XSCALE, viewport, 6);
	_write_scissor(p_stream, p_rect);

	// (it is drawn with the blend, depth, stencil and culling that the
	// registers have: see _write_default_state.)
	p_stream.set_uconfig(PM4_VGT_PRIMITIVE_TYPE, PM4_PRIMITIVE_TRIANGLE_LIST);
	p_stream.set_shader(clear_vertex_shader.program[0].offset, clear_vertex_shader.program[0].value);
	p_stream.set_shader(clear_vertex_shader.program[1].offset, clear_vertex_shader.program[1].value);
	p_stream.set_shader(pixel_shader->program[0].offset, pixel_shader->program[0].value);
	p_stream.set_shader(pixel_shader->program[1].offset, pixel_shader->program[1].value);
	p_stream.draw_auto(3);
}

void RenderingDeviceDriverAGC::_write_default_state(PM4Stream &p_stream) const {
	// No blend, test or culling, every component written, and a pixel shader
	// that is given nothing by the vertex shader.
	p_stream.set_context(PM4_CB_COLOR_CONTROL, PM4_COLOR_CONTROL_NORMAL);
	p_stream.set_context(PM4_CB_BLEND0_CONTROL, 0);
	p_stream.set_context(PM4_DB_DEPTH_CONTROL, 0);
	p_stream.set_context(PM4_DB_SHADER_CONTROL, 0);
	p_stream.set_context(PM4_PA_SU_SC_MODE_CNTL, 0);
	p_stream.set_context(PM4_PA_CL_CLIP_CNTL, CLIP_CONTROL);
	p_stream.set_context(PM4_PA_CL_VTE_CNTL, PM4_VTE_CNTL_VIEWPORT);
	p_stream.set_context(PM4_PA_CL_VS_OUT_CNTL, 0);
	p_stream.set_context(PM4_SPI_VS_OUT_CONFIG, 0);
	p_stream.set_context(PM4_SPI_PS_INPUT_ENA, 0);
	p_stream.set_context(PM4_SPI_PS_INPUT_ADDR, 0);
	p_stream.set_context(PM4_SPI_PS_IN_CONTROL, 0);
	p_stream.num_instances(1);
}

void RenderingDeviceDriverAGC::_write_subpass(CommandBufferInfo *p_command_buffer) {
	const RenderPassInfo *render_pass = p_command_buffer->render_pass;
	const FramebufferInfo *framebuffer = p_command_buffer->framebuffer;
	PM4Stream &stream = p_command_buffer->stream;
	if (render_pass == nullptr || framebuffer == nullptr || p_command_buffer->subpass >= render_pass->subpasses.size()) {
		return;
	}
	const Subpass &subpass = render_pass->subpasses[p_command_buffer->subpass];

	// The subpass's colour attachments are the colour targets, in their order.
	uint32_t mask = 0;
	uint32_t formats = 0;
	for (uint32_t i = 0; i < subpass.color_references.size() && i < 8; i++) {
		uint32_t attachment = subpass.color_references[i].attachment;
		if (attachment == AttachmentReference::UNUSED || attachment >= framebuffer->attachments.size()) {
			continue;
		}
		if (_write_color_target(stream, i, framebuffer->attachments[attachment])) {
			mask |= 0xFu << (i * 4);
			formats |= (uint32_t)PM4_SHADER_COL_FORMAT_32_ABGR << (i * 4);
		}
	}
	stream.set_context(PM4_CB_TARGET_MASK, mask);
	stream.set_context(PM4_CB_SHADER_MASK, mask);
	stream.set_context(PM4_SPI_SHADER_COL_FORMAT, formats);
	// Its depth and stencil attachment is the depth target.
	// TODO(agc): The subpass's resolve attachments, which are drawn to when the subpass ends (there are none, as no texture has more than one sample: see texture_get_nearest_supported_samples).
	const TextureInfo *depth = nullptr;
	uint32_t depth_attachment = subpass.depth_stencil_reference.attachment;
	if (depth_attachment != AttachmentReference::UNUSED && depth_attachment < framebuffer->attachments.size()) {
		depth = framebuffer->attachments[depth_attachment];
	}
	if (!_write_depth_target(stream, depth)) {
		ERR_PRINT_ONCE("The AGC driver cannot test depth against a texture of this kind: what is drawn is not tested.");
	}

	_write_viewport(stream, Rect2i(0, 0, framebuffer->width, framebuffer->height));
	_write_scissor(stream, p_command_buffer->render_area);
	// (the masks of the targets are the pipeline's to say.)
	p_command_buffer->pipeline_changed = true;
}

void RenderingDeviceDriverAGC::command_begin_render_pass(CommandBufferID p_cmd_buffer, RenderPassID p_render_pass, FramebufferID p_framebuffer, CommandBufferType p_cmd_buffer_type, const Rect2i &p_rect, VectorView<RenderPassClearValue> p_clear_values) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	const RenderPassInfo *render_pass = (const RenderPassInfo *)p_render_pass.id;
	const FramebufferInfo *framebuffer = (const FramebufferInfo *)p_framebuffer.id;
	command_buffer->render_pass = render_pass;
	command_buffer->framebuffer = framebuffer;
	command_buffer->subpass = 0;
	command_buffer->render_area = p_rect;
	_write_sync(command_buffer);

	// The attachments that start cleared are drawn over with their colour.
	for (uint32_t i = 0; i < render_pass->attachments.size(); i++) {
		const Attachment &attachment = render_pass->attachments[i];
		if (i >= framebuffer->attachments.size() || i >= p_clear_values.size()) {
			break;
		}
		if (format_has_depth(attachment.format) || format_has_stencil(attachment.format)) {
			bool clear_depth = attachment.load_op == ATTACHMENT_LOAD_OP_CLEAR;
			bool clear_stencil = attachment.stencil_load_op == ATTACHMENT_LOAD_OP_CLEAR;
			if (clear_depth || clear_stencil) {
				_write_default_state(command_buffer->stream);
				_write_depth_clear(command_buffer->stream, framebuffer->attachments[i], clear_depth, p_clear_values[i].depth, clear_stencil, p_clear_values[i].stencil, p_rect);
			}
			continue;
		}
		if (attachment.load_op == ATTACHMENT_LOAD_OP_CLEAR) {
			_write_default_state(command_buffer->stream);
			_write_clear(command_buffer->stream, framebuffer->attachments[i], p_clear_values[i].color, p_rect);
		}
	}
	command_buffer->viewport_set = false;
	command_buffer->scissor_set = false;

	_write_subpass(command_buffer);
}

void RenderingDeviceDriverAGC::command_end_render_pass(CommandBufferID p_cmd_buffer) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	// (what was drawn is not all in memory yet: see _write_sync.)
	if (command_buffer->framebuffer != nullptr) {
		for (const TextureInfo *attachment : command_buffer->framebuffer->attachments) {
			command_buffer->sync |= attachment->tile_mode == PM4_TILE_DEPTH ? SYNC_DEPTH : SYNC_COLOR;
		}
	}
	command_buffer->render_pass = nullptr;
	command_buffer->framebuffer = nullptr;
}

void RenderingDeviceDriverAGC::command_next_render_subpass(CommandBufferID p_cmd_buffer, CommandBufferType p_cmd_buffer_type) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	command_buffer->subpass++;
	_write_subpass(command_buffer);
}

void RenderingDeviceDriverAGC::command_render_set_viewport(CommandBufferID p_cmd_buffer, VectorView<Rect2i> p_viewports) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	// TODO(agc): The viewports after the first, which have the registers that follow the first's.
	if (p_viewports.size() > 0) {
		_write_viewport(command_buffer->stream, p_viewports[0]);
		command_buffer->viewport = p_viewports[0];
		command_buffer->viewport_set = true;
	}
}

void RenderingDeviceDriverAGC::command_render_set_scissor(CommandBufferID p_cmd_buffer, VectorView<Rect2i> p_scissors) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	// TODO(agc): The scissors after the first, as with the viewports.
	if (p_scissors.size() > 0) {
		_write_scissor(command_buffer->stream, p_scissors[0]);
		command_buffer->scissor = p_scissors[0];
		command_buffer->scissor_set = true;
	}
}

void RenderingDeviceDriverAGC::command_render_clear_attachments(CommandBufferID p_cmd_buffer, VectorView<AttachmentClear> p_attachment_clears, VectorView<Rect2i> p_rects) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	const RenderPassInfo *render_pass = command_buffer->render_pass;
	const FramebufferInfo *framebuffer = command_buffer->framebuffer;
	if (render_pass == nullptr || framebuffer == nullptr || command_buffer->subpass >= render_pass->subpasses.size()) {
		return;
	}
	const Subpass &subpass = render_pass->subpasses[command_buffer->subpass];

	// Each colour is drawn over each rectangle of its attachment, and then the
	// registers are what the pass had made them.
	for (uint32_t i = 0; i < p_attachment_clears.size(); i++) {
		const AttachmentClear &clear = p_attachment_clears[i];
		if (clear.aspect.has_flag(TEXTURE_ASPECT_DEPTH_BIT) || clear.aspect.has_flag(TEXTURE_ASPECT_STENCIL_BIT)) {
			uint32_t depth_attachment = subpass.depth_stencil_reference.attachment;
			if (depth_attachment == AttachmentReference::UNUSED || depth_attachment >= framebuffer->attachments.size()) {
				continue;
			}
			for (uint32_t j = 0; j < p_rects.size(); j++) {
				_write_default_state(command_buffer->stream);
				_write_depth_clear(command_buffer->stream, framebuffer->attachments[depth_attachment], clear.aspect.has_flag(TEXTURE_ASPECT_DEPTH_BIT), clear.value.depth, clear.aspect.has_flag(TEXTURE_ASPECT_STENCIL_BIT), clear.value.stencil, p_rects[j]);
			}
			continue;
		}
		if (!clear.aspect.has_flag(TEXTURE_ASPECT_COLOR_BIT) || clear.color_attachment >= subpass.color_references.size()) {
			continue;
		}
		uint32_t attachment = subpass.color_references[clear.color_attachment].attachment;
		if (attachment == AttachmentReference::UNUSED || attachment >= framebuffer->attachments.size()) {
			continue;
		}
		for (uint32_t j = 0; j < p_rects.size(); j++) {
			_write_default_state(command_buffer->stream);
			_write_clear(command_buffer->stream, framebuffer->attachments[attachment], clear.value.color, p_rects[j]);
		}
	}
	_write_subpass(command_buffer);
	if (command_buffer->viewport_set) {
		_write_viewport(command_buffer->stream, command_buffer->viewport);
	}
	if (command_buffer->scissor_set) {
		_write_scissor(command_buffer->stream, command_buffer->scissor);
	}
}

// Binding.

void RenderingDeviceDriverAGC::command_bind_render_pipeline(CommandBufferID p_cmd_buffer, PipelineID p_pipeline) {
	// (a draw writes its registers: see _write_bindings.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	command_buffer->pipeline = (const PipelineInfo *)p_pipeline.id;
	command_buffer->pipeline_changed = true;
}

void RenderingDeviceDriverAGC::command_bind_render_uniform_sets(CommandBufferID p_cmd_buffer, VectorView<UniformSetID> p_uniform_sets, ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) {
	// (a draw gives each stage the tables it reads: see _write_bindings.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	uint32_t shift = 0;
	for (uint32_t i = 0; i < p_set_count; i++) {
		const UniformSetInfo *uniform_set = (const UniformSetInfo *)p_uniform_sets[i].id;
		uint32_t index = p_first_set_index + i;
		if (index >= AGC_SHADER_MAX_SETS) {
			break;
		}
		CommandBufferInfo::BoundSet &bound = command_buffer->sets[index];
		bound.set = uniform_set;
		// (which of its frames' memory each of its buffers that are written
		// every frame is at: see uniform_sets_get_dynamic_offsets.)
		for (uint32_t j = 0; j < uniform_set->dynamics.size(); j++) {
			if (j < CommandBufferInfo::MAX_DYNAMIC_BUFFERS) {
				bound.dynamic_frames[j] = (p_dynamic_offsets >> shift) & 0xF;
			}
			shift += 4;
		}
	}
	command_buffer->sets_changed = true;
}

// Drawing.

bool RenderingDeviceDriverAGC::_write_sets(CommandBufferInfo *p_command_buffer, const PipelineInfo *p_pipeline, const StageInfo *const *p_stages, const uint32_t *p_registers, uint32_t p_count, const CommandBufferInfo::BoundSet *p_sets) {
	const PipelineInfo *pipeline = p_pipeline;
	const ShaderInfo *shader = pipeline->shader;
	PM4Stream &stream = p_command_buffer->stream;

	// The buffers whose place changes with the frame have a table of their
	// own, which is made for the draw.
	uint32_t dynamic_table = 0;
	uint32_t dynamic_count = shader->layout->dynamic_count;
	bool dynamic_read = false;
	for (uint32_t i = 0; i < p_count; i++) {
		dynamic_read = dynamic_read || (p_stages[i] != nullptr && agc_shader_stage_user_data(&p_stages[i]->record, AGC_SHADER_UD_DYNAMIC_DESCRIPTORS) >= 0);
	}
	if (dynamic_read && dynamic_count > 0) {
		uint32_t *table = (uint32_t *)_transient_allocate(p_command_buffer, dynamic_count * 16, 16);
		if (table == nullptr) {
			return false;
		}
		memset(table, 0, dynamic_count * 16);
		for (uint32_t set = 0; set < shader->layout->set_count; set++) {
			const CommandBufferInfo::BoundSet &bound = p_sets[set];
			if (bound.set == nullptr) {
				continue;
			}
			for (uint32_t j = 0; j < bound.set->dynamics.size() && j < CommandBufferInfo::MAX_DYNAMIC_BUFFERS; j++) {
				const UniformSetInfo::Dynamic &dynamic = bound.set->dynamics[j];
				if (dynamic.index >= dynamic_count) {
					continue;
				}
				uint32_t frame = MIN((uint32_t)bound.dynamic_frames[j], dynamic.buffer->frames - 1);
				buffer_descriptor(dynamic.buffer->memory + frame * dynamic.buffer->frame_bytes, dynamic.buffer->size, table + dynamic.index * 4);
			}
		}
		dynamic_table = low_address(table);
	}

	for (uint32_t i = 0; i < p_count; i++) {
		if (p_stages[i] == nullptr) {
			continue;
		}
		const AGCShaderStage &record = p_stages[i]->record;
		for (uint32_t set = 0; set < AGC_SHADER_MAX_SETS; set++) {
			int at = agc_shader_stage_set_register(&record, set);
			const UniformSetInfo *bound = p_sets[set].set;
			if (at >= 0 && set == shader->constants_set) {
				// (the pipeline's own: the values of the shader's specialization constants.)
				stream.set_shader(p_registers[i] + at, low_address(pipeline->constants));
			} else if (at >= 0 && bound != nullptr) {
				stream.set_shader(p_registers[i] + at, low_address(bound->table));
			}
		}
		int at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_DYNAMIC_DESCRIPTORS);
		if (at >= 0) {
			stream.set_shader(p_registers[i] + at, dynamic_table);
		}
		// A stage with more sets than registers for them reads the address
		// of each from a table.
		at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_INDIRECT_DESCRIPTORS);
		if (at >= 0) {
			uint32_t *addresses = (uint32_t *)_transient_allocate(p_command_buffer, AGC_SHADER_MAX_SETS * 4, 4);
			if (addresses == nullptr) {
				return false;
			}
			for (uint32_t set = 0; set < AGC_SHADER_MAX_SETS; set++) {
				const UniformSetInfo *bound = p_sets[set].set;
				addresses[set] = bound != nullptr ? low_address(bound->table) : 0;
				if (set == shader->constants_set) {
					addresses[set] = low_address(pipeline->constants);
				}
			}
			stream.set_shader(p_registers[i] + at, low_address(addresses));
		}
	}
	return true;
}

bool RenderingDeviceDriverAGC::_write_push_constants(CommandBufferInfo *p_command_buffer, const PipelineInfo *p_pipeline, const StageInfo *const *p_stages, const uint32_t *p_registers, uint32_t p_count) {
	const ShaderInfo *shader = p_pipeline->shader;
	PM4Stream &stream = p_command_buffer->stream;

	uint32_t words = MIN((shader->layout->push_constant_size + 3) / 4, CommandBufferInfo::MAX_PUSH_CONSTANT_WORDS);
	uint32_t copy = 0;
	for (uint32_t i = 0; i < p_count; i++) {
		if (p_stages[i] == nullptr) {
			continue;
		}
		const AGCShaderStage &record = p_stages[i]->record;
		// The words that the stage has registers for, the lowest first.
		uint32_t count = 0;
		int at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_INLINE_PUSH_CONSTANTS, &count);
		if (at >= 0) {
			uint32_t values[CommandBufferInfo::MAX_PUSH_CONSTANT_WORDS];
			uint32_t given = 0;
			for (uint32_t word = 0; word < CommandBufferInfo::MAX_PUSH_CONSTANT_WORDS && given < count; word++) {
				if (record.inline_push_constant_mask[word / 32] & (1u << (word % 32))) {
					values[given++] = p_command_buffer->push_constants[word];
				}
			}
			if (given > 0) {
				stream.set_registers(PM4_SET_SH_REG, p_registers[i] + at, values, given);
			}
		}
		// All of them, for a stage that reads them from memory.
		at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_PUSH_CONSTANTS);
		if (at >= 0) {
			if (copy == 0 && words > 0) {
				uint32_t *memory = (uint32_t *)_transient_allocate(p_command_buffer, words * 4, 16);
				if (memory == nullptr) {
					return false;
				}
				memcpy(memory, p_command_buffer->push_constants, words * 4);
				copy = low_address(memory);
			}
			stream.set_shader(p_registers[i] + at, copy);
		}
	}
	return true;
}

bool RenderingDeviceDriverAGC::_write_bindings(CommandBufferInfo *p_command_buffer, uint32_t p_base_vertex, uint32_t p_first_instance) {
	const PipelineInfo *pipeline = p_command_buffer->pipeline;
	if (pipeline == nullptr || pipeline->shader == nullptr) {
		return false;
	}
	const ShaderInfo *shader = pipeline->shader;
	PM4Stream &stream = p_command_buffer->stream;

	// Each stage is given what it reads in registers of its own, which its
	// record says the numbers of (see agc_shader.h): another pipeline has
	// everything given again, as its stages look in other registers.
	uint32_t vertex_registers = 0, pixel_registers = 0;
	bool vertex = _stage_registers(shader->vertex, vertex_registers);
	bool pixel = _stage_registers(shader->pixel, pixel_registers);
	const StageInfo *stages[2] = { vertex ? &shader->vertex : nullptr, pixel ? &shader->pixel : nullptr };
	const uint32_t registers[2] = { vertex_registers, pixel_registers };

	if (p_command_buffer->pipeline_changed) {
		stream.append(pipeline->commands.ptr(), pipeline->commands.size());
		for (uint32_t i = 0; i < 2; i++) {
			if (stages[i] == nullptr) {
				continue;
			}
			const AGCShaderStage &record = stages[i]->record;
			// (the stage's local memory has nothing but what its hardware stage puts there.)
			int at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_NGG_LDS_LAYOUT);
			if (at >= 0) {
				stream.set_shader(registers[i] + at, record.esgs_ring_size & 0xFFFF);
			}
			// TODO(agc): Draw once for each view of a shader that draws several.
			at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_VIEW_INDEX);
			if (at >= 0) {
				stream.set_shader(registers[i] + at, 0);
			}
			// (these are for Mesa's code before a vertex stage; the stage's own reads neither.)
			uint32_t count = 0;
			at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_VS_PROLOG_INPUTS, &count);
			if (at >= 0 && record.kind == AGC_SHADER_KIND_VERTEX) {
				uint32_t zeros[2] = { 0, 0 };
				stream.set_registers(PM4_SET_SH_REG, registers[i] + at, zeros, MIN(count, 2u));
			}
		}
		p_command_buffer->pipeline_changed = false;
		p_command_buffer->sets_changed = true;
		p_command_buffer->push_constants_changed = true;
		p_command_buffer->vertex_buffers_changed = true;
	}

	if (p_command_buffer->sets_changed) {
		if (!_write_sets(p_command_buffer, pipeline, stages, registers, 2, p_command_buffer->sets)) {
			return false;
		}
		p_command_buffer->sets_changed = false;
	}

	if (p_command_buffer->push_constants_changed) {
		if (!_write_push_constants(p_command_buffer, pipeline, stages, registers, 2)) {
			return false;
		}
		p_command_buffer->push_constants_changed = false;
	}

	if (vertex) {
		const AGCShaderStage &record = shader->vertex.record;
		int at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_VS_VERTEX_BUFFERS);
		if (at >= 0 && p_command_buffer->vertex_buffers_changed && pipeline->attribute_slots > 0) {
			// The table of the attributes' descriptors, which the code before
			// the vertex stage's reads (after Mesa's radv_write_vertex_descriptor):
			// where each attribute of the first vertex is, how far apart those of
			// the next ones are and how many there are, and what it is made of.
			uint32_t *table = (uint32_t *)_transient_allocate(p_command_buffer, pipeline->attribute_slots * 16, 16);
			if (table == nullptr) {
				return false;
			}
			memset(table, 0, pipeline->attribute_slots * 16);
			for (const PipelineInfo::Attribute &attribute : pipeline->attributes) {
				if (attribute.binding >= p_command_buffer->vertex_buffer_count) {
					continue;
				}
				const CommandBufferInfo::BoundVertexBuffer &bound = p_command_buffer->vertex_buffers[attribute.binding];
				if (bound.buffer == nullptr) {
					continue;
				}
				uint64_t start = bound.offset + attribute.offset;
				uint64_t left = bound.buffer->size > start ? bound.buffer->size - start : 0;
				uint32_t records = 0;
				if (attribute.stride == 0) {
					// (the same for every vertex: how many bytes there are.)
					records = (uint32_t)left;
				} else if (left >= attribute.bytes) {
					records = (uint32_t)((left - attribute.bytes) / attribute.stride) + 1;
				}
				uint64_t address = (uint64_t)(uintptr_t)bound.buffer->memory + bound.frame_offset + start;
				uint32_t *words = table + attribute.location * 4;
				words[0] = (uint32_t)address;
				words[1] = ((uint32_t)(address >> 32) & 0xFFFF) | (attribute.stride << 16);
				words[2] = records;
				// (past the last of them reads as nothing: counted in vertices, or in bytes.)
				words[3] = attribute.format_word | (1u << 24) | ((attribute.stride != 0 ? 1u : 3u) << 28);
			}
			stream.set_shader(vertex_registers + at, low_address(table));
			p_command_buffer->vertex_buffers_changed = false;
		}

		// The first vertex, the number of the draw and the first instance.
		uint32_t count = 0;
		at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_VS_BASE_VERTEX_START_INSTANCE, &count);
		if (at >= 0) {
			uint32_t values[3];
			uint32_t given = 0;
			values[given++] = p_base_vertex;
			if (record.flags & AGC_SHADER_STAGE_FLAG_VS_NEEDS_DRAW_ID) {
				values[given++] = 0;
			}
			if (record.flags & AGC_SHADER_STAGE_FLAG_VS_NEEDS_BASE_INSTANCE) {
				values[given++] = p_first_instance;
			}
			stream.set_registers(PM4_SET_SH_REG, vertex_registers + at, values, MIN(given, count));
		}
	}
	return !stream.failed;
}

void RenderingDeviceDriverAGC::command_render_draw(CommandBufferID p_cmd_buffer, uint32_t p_vertex_count, uint32_t p_instance_count, uint32_t p_base_vertex, uint32_t p_first_instance) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	if (!_write_bindings(command_buffer, p_base_vertex, p_first_instance)) {
		return;
	}
	command_buffer->stream.num_instances(p_instance_count);
	command_buffer->stream.draw_auto(p_vertex_count);
}

void RenderingDeviceDriverAGC::command_render_draw_indexed(CommandBufferID p_cmd_buffer, uint32_t p_index_count, uint32_t p_instance_count, uint32_t p_first_index, int32_t p_vertex_offset, uint32_t p_first_instance) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	const BufferInfo *buffer = command_buffer->index_buffer;
	if (buffer == nullptr) {
		return;
	}
	// The indices from the first of the draw's to the end of their buffer (as
	// Mesa's driver gives them: its radv_cs_emit_draw_indexed_packet).
	uint32_t index_bytes = command_buffer->index_format == INDEX_BUFFER_FORMAT_UINT16 ? 2 : 4;
	uint64_t start = command_buffer->index_offset + (uint64_t)p_first_index * index_bytes;
	if (start + (uint64_t)p_index_count * index_bytes > buffer->bytes) {
		return;
	}
	uint32_t most = (uint32_t)MIN((buffer->bytes - start) / index_bytes, (uint64_t)UINT32_MAX);
	// (the offset that is added to each index is the first vertex.)
	if (!_write_bindings(command_buffer, (uint32_t)p_vertex_offset, p_first_instance)) {
		return;
	}
	command_buffer->stream.num_instances(p_instance_count);
	command_buffer->stream.index_type(index_bytes == 2 ? PM4_INDEX_16 : PM4_INDEX_32);
	command_buffer->stream.draw_indexed((uint64_t)(uintptr_t)buffer->memory + start, most, p_index_count);
}

void RenderingDeviceDriverAGC::command_render_draw_indexed_indirect(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) {
	// TODO(agc): The packets that draw with what is in a buffer, for each of the draws.
	ERR_PRINT_ONCE("The AGC driver does not draw what is drawn with the counts in a buffer (an indirect draw): it is left out.");
}

void RenderingDeviceDriverAGC::command_render_draw_indexed_indirect_count(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) {
	// TODO(agc): As command_render_draw_indexed_indirect, for as many draws as the count buffer has.
	ERR_PRINT_ONCE("The AGC driver does not draw what is drawn with the counts in a buffer (an indirect draw): it is left out.");
}

void RenderingDeviceDriverAGC::command_render_draw_indirect(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) {
	// TODO(agc): The packets that draw with what is in a buffer, for each of the draws.
	ERR_PRINT_ONCE("The AGC driver does not draw what is drawn with the counts in a buffer (an indirect draw): it is left out.");
}

void RenderingDeviceDriverAGC::command_render_draw_indirect_count(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) {
	// TODO(agc): As command_render_draw_indirect, for as many draws as the count buffer has.
	ERR_PRINT_ONCE("The AGC driver does not draw what is drawn with the counts in a buffer (an indirect draw): it is left out.");
}

// Buffer binding.

void RenderingDeviceDriverAGC::command_render_bind_vertex_buffers(CommandBufferID p_cmd_buffer, uint32_t p_binding_count, const BufferID *p_buffers, const uint64_t *p_offsets, uint64_t p_dynamic_offsets) {
	// (a draw makes the table that the vertex shader is given of them: see _write_bindings.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	uint32_t count = MIN(p_binding_count, CommandBufferInfo::MAX_VERTEX_BUFFERS);
	uint64_t shift = 0;
	for (uint32_t i = 0; i < count; i++) {
		const BufferInfo *buffer = (const BufferInfo *)p_buffers[i].id;
		uint64_t frame_offset = 0;
		if (buffer != nullptr && buffer->frames > 1) {
			// (which of its frames' memory it is at: see buffer_get_dynamic_offsets.)
			uint64_t frame = (p_dynamic_offsets >> shift) & 3;
			shift += 2;
			frame_offset = MIN(frame, (uint64_t)buffer->frames - 1) * buffer->frame_bytes;
		}
		command_buffer->vertex_buffers[i] = { buffer, p_offsets[i], frame_offset };
	}
	command_buffer->vertex_buffer_count = count;
	command_buffer->vertex_buffers_changed = true;
}

void RenderingDeviceDriverAGC::command_render_bind_index_buffer(CommandBufferID p_cmd_buffer, BufferID p_buffer, IndexBufferFormat p_format, uint64_t p_offset) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	command_buffer->index_buffer = (const BufferInfo *)p_buffer.id;
	command_buffer->index_format = p_format;
	command_buffer->index_offset = p_offset;
}

// Dynamic state.

void RenderingDeviceDriverAGC::command_render_set_blend_constants(CommandBufferID p_cmd_buffer, const Color &p_constants) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	uint32_t values[4] = { pm4_float(p_constants.r), pm4_float(p_constants.g), pm4_float(p_constants.b), pm4_float(p_constants.a) };
	command_buffer->stream.set_registers(PM4_SET_CONTEXT_REG, PM4_CB_BLEND_RED, values, 4);
}

void RenderingDeviceDriverAGC::command_render_set_line_width(CommandBufferID p_cmd_buffer, float p_width) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	command_buffer->stream.set_context(PM4_PA_SU_LINE_CNTL, (uint32_t)CLAMP(p_width * 8.0f, 0.0f, 65535.0f));
}

// ----- PIPELINE -----

RDD::PipelineID RenderingDeviceDriverAGC::render_pipeline_create(
		ShaderID p_shader,
		VertexFormatID p_vertex_format,
		RenderPrimitive p_render_primitive,
		PipelineRasterizationState p_rasterization_state,
		PipelineMultisampleState p_multisample_state,
		PipelineDepthStencilState p_depth_stencil_state,
		PipelineColorBlendState p_blend_state,
		VectorView<int32_t> p_color_attachments,
		BitField<PipelineDynamicStateFlags> p_dynamic_state,
		RenderPassID p_render_pass,
		uint32_t p_render_subpass,
		VectorView<PipelineSpecializationConstant> p_specialization_constants) {
	ShaderInfo *shader = (ShaderInfo *)p_shader.id;
	const VertexFormatInfo *vertex_format = (const VertexFormatInfo *)p_vertex_format.id;
	ERR_FAIL_COND_V_MSG(!shader->vertex.present || !shader->pixel.present, PipelineID(), "A pipeline's shader is to have a vertex stage and a pixel stage.");
	const AGCShaderStage &vertex = shader->vertex.record;
	const AGCShaderStage &pixel = shader->pixel.record;
	// TODO(agc): Vertex stages that are not run as the hardware's stage that
	// makes primitives, passing them on as they are (every one that the
	// compiler has made is), and tessellation.
	ERR_FAIL_COND_V_MSG(!(vertex.flags & AGC_SHADER_STAGE_FLAG_NGG) || !(vertex.flags & AGC_SHADER_STAGE_FLAG_NGG_PASSTHROUGH), PipelineID(), "The AGC driver does not run a vertex stage of this kind.");

	PipelineInfo *pipeline = memnew(PipelineInfo);
	pipeline->shader = shader;
	if (!_pipeline_constants(pipeline, p_specialization_constants)) {
		memdelete(pipeline);
		ERR_FAIL_V_MSG(PipelineID(), "Out of the memory that the GPU reads.");
	}

	// The vertex's attributes, and the code that fetches them (which is made
	// once for the vertex formats that it is the same for).
	uint32_t rsrc1 = vertex.rsrc1;
	const agc_shader *vertex_system = shader->vertex.system;
	if (agc_shader_stage_user_data(&vertex, AGC_SHADER_UD_VS_VERTEX_BUFFERS) >= 0) {
		pipeline->attribute_slots = MIN(vertex.vs_attribute_count, 32u);
		uint32_t fetched = 0, instanced = 0;
		for (uint32_t i = 0; vertex_format != nullptr && i < vertex_format->attributes.size(); i++) {
			const VertexAttribute &from = vertex_format->attributes[i];
			if (from.location >= pipeline->attribute_slots) {
				// (the stage reads nothing of it.)
				continue;
			}
			PipelineInfo::Attribute attribute;
			attribute.location = from.location;
			attribute.binding = from.binding == UINT32_MAX ? i : from.binding;
			attribute.offset = from.offset;
			attribute.stride = from.stride;
			VertexFrequency frequency = from.frequency;
			const VertexAttributeBinding *binding = vertex_format->bindings.getptr(attribute.binding);
			if (binding != nullptr) {
				attribute.stride = binding->stride;
				frequency = binding->frequency;
			}
			uint32_t gpu_format = 0, components = 0;
			bool blue_first = false;
			if (!shader_format(from.format, gpu_format, components, blue_first)) {
				ERR_PRINT_ONCE(vformat("The AGC driver has no name for the vertex format %d: an attribute of it reads as zeros.", (int)from.format));
				continue;
			}
			attribute.bytes = get_image_format_pixel_size(from.format);
			// The components that a format has none of are asked for as 0, 0
			// and 1 (the descriptor has a selection for those): the engine's
			// shaders tell a mesh whose normals are packed by the 0 and 1 after
			// the two components that it has, and an emulator gives the first
			// components again for ones that are not there, so such a mesh
			// (an imported model's) was lit by other normals than its own.
			uint32_t selection[4];
			format_selection(components, blue_first, selection);
			attribute.format_word = selection[0] | (selection[1] << 3) | (selection[2] << 6) | (selection[3] << 9) | (gpu_format << 12);
			pipeline->attributes.push_back(attribute);
			fetched |= 1u << attribute.location;
			if (frequency == VERTEX_FREQUENCY_INSTANCE) {
				instanced |= 1u << attribute.location;
			}
		}
		pipeline->vertex_program = _vertex_program(shader, fetched, instanced);
		if (pipeline->vertex_program == nullptr) {
			memdelete(pipeline);
			return PipelineID();
		}
		vertex_system = &pipeline->vertex_program->system;
		// (the first of these registers says how many registers the code uses:
		// vector ones in fours, or eights for waves of 32 lanes, and scalar
		// ones in eights.)
		uint32_t vectors = (pipeline->vertex_program->vector_registers - 1) / (vertex.wave_size == 32 ? 8 : 4);
		uint32_t scalars = MIN((pipeline->vertex_program->scalar_registers - 1) / 8, 15u);
		rsrc1 = (rsrc1 & ~0x3FFu) | MAX(rsrc1 & 0x3F, vectors & 0x3F) | (MAX((rsrc1 >> 6) & 0xF, scalars) << 6);
	}
	if (vertex_system == nullptr || shader->pixel.system == nullptr) {
		memdelete(pipeline);
		ERR_FAIL_V_MSG(PipelineID(), "A pipeline's shader has a stage that the console did not take.");
	}

	// The commands that set the registers, as Mesa's driver sets them for a
	// pipeline of these stages and this state (its radv_cmd_buffer.c).
	LocalVector<uint32_t> &commands = pipeline->commands;
	auto set = [&commands](PM4Operation p_operation, uint32_t p_register, uint32_t p_value) {
		commands.push_back(pm4_header(3, p_operation));
		commands.push_back(p_register);
		commands.push_back(p_value);
	};
	auto shader_register = [&set](uint32_t p_address, uint32_t p_value) {
		if (p_address >= 0xB000) {
			set(PM4_SET_SH_REG, (p_address - 0xB000) >> 2, p_value);
		}
	};

	// The vertex stage: where its code is, what it uses of the GPU, and what
	// it gives the rasteriser and the pixel stage.
	set(PM4_SET_SH_REG, vertex_system->program[0].offset, vertex_system->program[0].value);
	set(PM4_SET_SH_REG, vertex_system->program[1].offset, vertex_system->program[1].value);
	shader_register(vertex.rsrc1_register, rsrc1);
	shader_register(vertex.rsrc2_register, vertex.rsrc2);
	set(PM4_SET_SH_REG, PM4_SPI_SHADER_PGM_RSRC3_GS, vertex.spi_shader_pgm_rsrc3_gs);
	set(PM4_SET_SH_REG, PM4_SPI_SHADER_PGM_RSRC4_GS, vertex.spi_shader_pgm_rsrc4_gs);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_VS_OUT_CONFIG, vertex.spi_vs_out_config);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_SHADER_POS_FORMAT, vertex.spi_shader_pos_format);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_SHADER_IDX_FORMAT, vertex.spi_shader_idx_format);
	set(PM4_SET_CONTEXT_REG, PM4_PA_CL_VS_OUT_CNTL, vertex.pa_cl_vs_out_cntl);
	set(PM4_SET_CONTEXT_REG, PM4_VGT_PRIMITIVEID_EN, vertex.vgt_primitiveid_en);
	set(PM4_SET_CONTEXT_REG, PM4_VGT_GS_MAX_VERT_OUT, vertex.vgt_gs_max_vert_out);
	set(PM4_SET_CONTEXT_REG, PM4_VGT_GS_INSTANCE_CNT, vertex.vgt_gs_instance_cnt);
	set(PM4_SET_CONTEXT_REG, PM4_VGT_GS_ONCHIP_CNTL, vertex.vgt_gs_onchip_cntl);
	set(PM4_SET_CONTEXT_REG, PM4_GE_MAX_OUTPUT_PER_SUBGROUP, vertex.ge_max_output_per_subgroup);
	set(PM4_SET_CONTEXT_REG, PM4_GE_NGG_SUBGRP_CNTL, vertex.ge_ngg_subgrp_cntl);
	set(PM4_SET_UCONFIG_REG, PM4_GE_CNTL, vertex.ge_cntl);
	set(PM4_SET_UCONFIG_REG, PM4_GE_PC_ALLOC, vertex.ge_pc_alloc);
	uint32_t stages = PM4_STAGES_PRIMITIVE_SHADER | PM4_STAGES_PASSTHROUGH;
	if (vertex.wave_size == 32) {
		stages |= PM4_STAGES_WAVE32;
	}
	set(PM4_SET_CONTEXT_REG, PM4_VGT_SHADER_STAGES_EN, stages);

	// The pixel stage, and how it is given what the vertex stage passes it.
	set(PM4_SET_SH_REG, shader->pixel.system->program[0].offset, shader->pixel.system->program[0].value);
	set(PM4_SET_SH_REG, shader->pixel.system->program[1].offset, shader->pixel.system->program[1].value);
	shader_register(pixel.rsrc1_register, pixel.rsrc1);
	shader_register(pixel.rsrc2_register, pixel.rsrc2);
	set(PM4_SET_CONTEXT_REG, PM4_DB_SHADER_CONTROL, pixel.db_shader_control);
	set(PM4_SET_CONTEXT_REG, PM4_PA_SC_SHADER_CONTROL, pixel.pa_sc_shader_control);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_PS_INPUT_ENA, pixel.spi_ps_input_ena);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_PS_INPUT_ADDR, pixel.spi_ps_input_addr);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_PS_IN_CONTROL, pixel.spi_ps_in_control);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_SHADER_Z_FORMAT, pixel.spi_shader_z_format);
	if (pixel.ps_input_count > 0) {
		commands.push_back(pm4_header(2 + pixel.ps_input_count, PM4_SET_CONTEXT_REG));
		commands.push_back(PM4_SPI_PS_INPUT_CNTL_0);
		for (uint32_t i = 0; i < pixel.ps_input_count; i++) {
			commands.push_back(pixel.ps_input_cntl[i]);
		}
	}

	// The primitive, and what the vertex stage's hardware stage makes of it.
	PM4PrimitiveType primitive = PM4_PRIMITIVE_TRIANGLE_LIST;
	PM4OutputPrimitive output = PM4_OUTPUT_TRIANGLES;
	bool restart = false;
	switch (p_render_primitive) {
		case RENDER_PRIMITIVE_POINTS:
			primitive = PM4_PRIMITIVE_POINT_LIST;
			output = PM4_OUTPUT_POINTS;
			break;
		case RENDER_PRIMITIVE_LINES:
			primitive = PM4_PRIMITIVE_LINE_LIST;
			output = PM4_OUTPUT_LINES;
			break;
		case RENDER_PRIMITIVE_LINESTRIPS:
			primitive = PM4_PRIMITIVE_LINE_STRIP;
			output = PM4_OUTPUT_LINES;
			break;
		case RENDER_PRIMITIVE_TRIANGLES:
			break;
		case RENDER_PRIMITIVE_TRIANGLE_STRIPS:
			primitive = PM4_PRIMITIVE_TRIANGLE_STRIP;
			break;
		case RENDER_PRIMITIVE_TRIANGLE_STRIPS_WITH_RESTART_INDEX:
			primitive = PM4_PRIMITIVE_TRIANGLE_STRIP;
			restart = true;
			break;
		default:
			// TODO(agc): Primitives with their neighbours, and patches.
			ERR_PRINT_ONCE("The AGC driver does not draw a kind of primitive: it is drawn as triangles.");
			break;
	}
	set(PM4_SET_UCONFIG_REG, PM4_VGT_PRIMITIVE_TYPE, primitive);
	set(PM4_SET_UCONFIG_REG, PM4_VGT_MULTI_PRIM_IB_RESET_EN, restart ? 1 : 0);
	set(PM4_SET_CONTEXT_REG, PM4_VGT_GS_OUT_PRIM_TYPE, output);

	// Culling, and how primitives are clipped.
	uint32_t mode = 0;
	if (p_rasterization_state.cull_mode == POLYGON_CULL_FRONT) {
		mode |= 1u << 0;
	} else if (p_rasterization_state.cull_mode == POLYGON_CULL_BACK) {
		mode |= 1u << 1;
	}
	if (p_rasterization_state.front_face == POLYGON_FRONT_FACE_CLOCKWISE) {
		mode |= 1u << 2;
	}
	if (p_rasterization_state.wireframe) {
		// (triangles as their edges, on both of their faces.)
		mode |= (1u << 3) | (1u << 5) | (1u << 8);
	}
	if (p_rasterization_state.depth_bias_enabled) {
		// What is added to the depth of the faces towards the viewer and away
		// (after Mesa's radv_emit_depth_bias): it is in the units of the
		// depth target's format.
		mode |= (1u << 11) | (1u << 12) | (1u << 13);
		const RenderPassInfo *render_pass = (const RenderPassInfo *)p_render_pass.id;
		DataFormat depth_format = DATA_FORMAT_D32_SFLOAT;
		if (render_pass != nullptr && p_render_subpass < render_pass->subpasses.size()) {
			uint32_t attachment = render_pass->subpasses[p_render_subpass].depth_stencil_reference.attachment;
			if (attachment != AttachmentReference::UNUSED && attachment < render_pass->attachments.size()) {
				depth_format = render_pass->attachments[attachment].format;
			}
		}
		bool depth_16 = depth_format == DATA_FORMAT_D16_UNORM || depth_format == DATA_FORMAT_D16_UNORM_S8_UINT;
		set(PM4_SET_CONTEXT_REG, PM4_PA_SU_POLY_OFFSET_DB_FMT_CNTL, depth_16 ? ((uint32_t)-16 & 0xFF) : (((uint32_t)-23 & 0xFF) | (1u << 8)));
		uint32_t slope = pm4_float(p_rasterization_state.depth_bias_slope_factor * 16.0f);
		uint32_t constant = pm4_float(p_rasterization_state.depth_bias_constant_factor);
		set(PM4_SET_CONTEXT_REG, PM4_PA_SU_POLY_OFFSET_CLAMP, pm4_float(p_rasterization_state.depth_bias_clamp));
		set(PM4_SET_CONTEXT_REG, PM4_PA_SU_POLY_OFFSET_FRONT_SCALE, slope);
		set(PM4_SET_CONTEXT_REG, PM4_PA_SU_POLY_OFFSET_FRONT_OFFSET, constant);
		set(PM4_SET_CONTEXT_REG, PM4_PA_SU_POLY_OFFSET_BACK_SCALE, slope);
		set(PM4_SET_CONTEXT_REG, PM4_PA_SU_POLY_OFFSET_BACK_OFFSET, constant);
	}
	set(PM4_SET_CONTEXT_REG, PM4_PA_SU_SC_MODE_CNTL, mode);
	uint32_t clip = CLIP_CONTROL;
	if (p_rasterization_state.enable_depth_clamp) {
		clip |= (1u << 26) | (1u << 27);
	}
	if (p_rasterization_state.discard_primitives) {
		clip |= 1u << 22;
	}
	set(PM4_SET_CONTEXT_REG, PM4_PA_CL_CLIP_CNTL, clip);
	set(PM4_SET_CONTEXT_REG, PM4_PA_CL_VTE_CNTL, PM4_VTE_CNTL_VIEWPORT);
	set(PM4_SET_CONTEXT_REG, PM4_PA_SU_LINE_CNTL, (uint32_t)CLAMP(p_rasterization_state.line_width * 8.0f, 0.0f, 65535.0f));

	// The depth and stencil tests.
	// TODO(agc): The bounds of depth.
	uint32_t depth = 0;
	if (p_depth_stencil_state.enable_depth_test) {
		depth |= (1u << 1) | ((uint32_t)p_depth_stencil_state.depth_compare_operator << 4);
		if (p_depth_stencil_state.enable_depth_write) {
			depth |= 1u << 2;
		}
	}
	if (p_depth_stencil_state.enable_stencil) {
		const PipelineDepthStencilState::StencilOperationState &front = p_depth_stencil_state.front_op;
		const PipelineDepthStencilState::StencilOperationState &back = p_depth_stencil_state.back_op;
		depth |= (1u << 0) | (1u << 7) | ((uint32_t)front.compare << 8) | ((uint32_t)back.compare << 20);
		set(PM4_SET_CONTEXT_REG, PM4_DB_STENCIL_CONTROL, stencil_operation(front.fail) | (stencil_operation(front.pass) << 4) | (stencil_operation(front.depth_fail) << 8) | (stencil_operation(back.fail) << 12) | (stencil_operation(back.pass) << 16) | (stencil_operation(back.depth_fail) << 20));
		// (the last byte is what an operation adds or subtracts.)
		set(PM4_SET_CONTEXT_REG, PM4_DB_STENCILREFMASK, (front.reference & 0xFF) | ((front.compare_mask & 0xFF) << 8) | ((front.write_mask & 0xFF) << 16) | (1u << 24));
		set(PM4_SET_CONTEXT_REG, PM4_DB_STENCILREFMASK_BF, (back.reference & 0xFF) | ((back.compare_mask & 0xFF) << 8) | ((back.write_mask & 0xFF) << 16) | (1u << 24));
	}
	set(PM4_SET_CONTEXT_REG, PM4_DB_DEPTH_CONTROL, depth);

	// The targets: which components of each the pixel stage gives (four
	// floats for each colour it writes, whatever the target's format) and
	// which of them are written, and how each is blended.
	uint32_t written = pixel.colors_written;
	uint32_t shader_mask = 0, target_mask = 0, formats = 0;
	for (uint32_t i = 0; i < 8; i++) {
		uint32_t blend = 0;
		if (i < p_blend_state.attachments.size() && i < p_color_attachments.size() && p_color_attachments[i] != ATTACHMENT_UNUSED) {
			const PipelineColorBlendState::Attachment &attachment = p_blend_state.attachments[i];
			if ((written >> (i * 4)) & 0xF) {
				shader_mask |= 0xFu << (i * 4);
				formats |= (uint32_t)PM4_SHADER_COL_FORMAT_32_ABGR << (i * 4);
				uint32_t components = (attachment.write_r ? 1 : 0) | (attachment.write_g ? 2 : 0) | (attachment.write_b ? 4 : 0) | (attachment.write_a ? 8 : 0);
				target_mask |= components << (i * 4);
			}
			if (attachment.enable_blend) {
				PM4BlendFunction color = blend_function(attachment.color_blend_op);
				PM4BlendFunction alpha = blend_function(attachment.alpha_blend_op);
				// (the least and the most of two colours are of the colours as they are.)
				bool color_whole = color == PM4_COMBINE_MIN_DST_SRC || color == PM4_COMBINE_MAX_DST_SRC;
				bool alpha_whole = alpha == PM4_COMBINE_MIN_DST_SRC || alpha == PM4_COMBINE_MAX_DST_SRC;
				blend = pm4_blend_control(
						color_whole ? PM4_BLEND_ONE : blend_factor(attachment.src_color_blend_factor), color, color_whole ? PM4_BLEND_ONE : blend_factor(attachment.dst_color_blend_factor),
						alpha_whole ? PM4_BLEND_ONE : blend_factor(attachment.src_alpha_blend_factor), alpha, alpha_whole ? PM4_BLEND_ONE : blend_factor(attachment.dst_alpha_blend_factor));
			}
		}
		set(PM4_SET_CONTEXT_REG, PM4_CB_BLEND0_CONTROL + i, blend);
	}
	// TODO(agc): The bitwise operations on a target (p_blend_state.enable_logic_op), and
	// the registers that let the GPU skip a blend that changes nothing.
	set(PM4_SET_CONTEXT_REG, PM4_CB_COLOR_CONTROL, target_mask != 0 ? PM4_COLOR_CONTROL_NORMAL : PM4_COLOR_CONTROL_DISABLED);
	set(PM4_SET_CONTEXT_REG, PM4_CB_SHADER_MASK, shader_mask);
	set(PM4_SET_CONTEXT_REG, PM4_CB_TARGET_MASK, target_mask);
	set(PM4_SET_CONTEXT_REG, PM4_SPI_SHADER_COL_FORMAT, formats);

	return PipelineID(pipeline);
}

/*****************/
/**** COMPUTE ****/
/*****************/

// Binding.

void RenderingDeviceDriverAGC::command_bind_compute_pipeline(CommandBufferID p_cmd_buffer, PipelineID p_pipeline) {
	// (a dispatch writes its registers: see _write_compute_bindings.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	command_buffer->compute_pipeline = (const PipelineInfo *)p_pipeline.id;
	command_buffer->compute_pipeline_changed = true;
}

void RenderingDeviceDriverAGC::command_bind_compute_uniform_sets(CommandBufferID p_cmd_buffer, VectorView<UniformSetID> p_uniform_sets, ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) {
	// (as command_bind_render_uniform_sets, for what computes.)
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	uint32_t shift = 0;
	for (uint32_t i = 0; i < p_set_count; i++) {
		const UniformSetInfo *uniform_set = (const UniformSetInfo *)p_uniform_sets[i].id;
		uint32_t index = p_first_set_index + i;
		if (index >= AGC_SHADER_MAX_SETS) {
			break;
		}
		CommandBufferInfo::BoundSet &bound = command_buffer->compute_sets[index];
		bound.set = uniform_set;
		for (uint32_t j = 0; j < uniform_set->dynamics.size(); j++) {
			if (j < CommandBufferInfo::MAX_DYNAMIC_BUFFERS) {
				bound.dynamic_frames[j] = (p_dynamic_offsets >> shift) & 0xF;
			}
			shift += 4;
		}
	}
	command_buffer->compute_sets_changed = true;
}

// Dispatching.

bool RenderingDeviceDriverAGC::_write_compute_bindings(CommandBufferInfo *p_command_buffer, uint32_t &r_initiator) {
	const PipelineInfo *pipeline = p_command_buffer->compute_pipeline;
	if (pipeline == nullptr || pipeline->shader == nullptr || !pipeline->shader->compute.present) {
		return false;
	}
#ifdef PS5_EMULATOR_ENABLED
	for (uint32_t i = 0; i < AGC_SHADER_MAX_SETS; i++) {
		const UniformSetInfo *uniform_set = p_command_buffer->compute_sets[i].set;
		if (uniform_set != nullptr && uniform_set->emulator_lacks && agc_shader_layout_set(pipeline->shader->layout, i) != nullptr) {
			WARN_PRINT_ONCE("A compute shader is not run in an emulator that has no textures of signed integers for it to read and write: the signed distance field of a 2D viewport is empty there.");
			return false;
		}
	}
#endif
	const StageInfo *stage = &pipeline->shader->compute;
	uint32_t registers = PM4_COMPUTE_USER_DATA_0;
	PM4Stream &stream = p_command_buffer->stream;

	if (p_command_buffer->compute_pipeline_changed) {
		stream.append(pipeline->commands.ptr(), pipeline->commands.size());
		p_command_buffer->compute_pipeline_changed = false;
		p_command_buffer->compute_sets_changed = true;
		p_command_buffer->compute_push_constants_changed = true;
	}
	if (p_command_buffer->compute_sets_changed) {
		if (!_write_sets(p_command_buffer, pipeline, &stage, &registers, 1, p_command_buffer->compute_sets)) {
			return false;
		}
		p_command_buffer->compute_sets_changed = false;
	}
	if (p_command_buffer->compute_push_constants_changed) {
		if (!_write_push_constants(p_command_buffer, pipeline, &stage, &registers, 1)) {
			return false;
		}
		p_command_buffer->compute_push_constants_changed = false;
	}

	// (after Mesa's radv_emit_dispatch_packets, for its queue that draws.)
	r_initiator = PM4_DISPATCH_COMPUTE_SHADER | PM4_DISPATCH_ANY_ORDER;
#ifndef PS5_EMULATOR_ENABLED
	// (an emulator says that it does not know the bit, and starts at zero.)
	r_initiator |= PM4_DISPATCH_START_AT_ZERO;
#endif
	if (stage->record.wave_size == 32) {
		r_initiator |= PM4_DISPATCH_WAVE32;
	}
	return !stream.failed;
}

void RenderingDeviceDriverAGC::command_compute_dispatch(CommandBufferID p_cmd_buffer, uint32_t p_x_groups, uint32_t p_y_groups, uint32_t p_z_groups) {
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	uint32_t initiator = 0;
	_write_sync(command_buffer);
	if (!_write_compute_bindings(command_buffer, initiator)) {
		return;
	}
	// A stage that asks how many groups there are is given the numbers.
	const AGCShaderStage &record = command_buffer->compute_pipeline->shader->compute.record;
	uint32_t count = 0;
	int at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_CS_GRID_SIZE, &count);
	if (at >= 0 && count == 3) {
		uint32_t groups[3] = { p_x_groups, p_y_groups, p_z_groups };
		command_buffer->stream.set_registers(PM4_SET_SH_REG, PM4_COMPUTE_USER_DATA_0 + at, groups, 3);
	}
	command_buffer->stream.dispatch(p_x_groups, p_y_groups, p_z_groups, initiator);
	// (what is drawn or computed next may be with what was computed.)
	command_buffer->sync |= SYNC_COMPUTE;
}

void RenderingDeviceDriverAGC::command_compute_dispatch_indirect(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset) {
	// Never run: the engine's renderers for the console do not ask for it.
	CommandBufferInfo *command_buffer = (CommandBufferInfo *)p_cmd_buffer.id;
	const BufferInfo *buffer = (const BufferInfo *)p_indirect_buffer.id;
	uint32_t initiator = 0;
	_write_sync(command_buffer);
	if (buffer == nullptr || p_offset + 12 > buffer->bytes || !_write_compute_bindings(command_buffer, initiator)) {
		return;
	}
	PM4Stream &stream = command_buffer->stream;
	uint64_t address = (uint64_t)(uintptr_t)buffer->memory + p_offset;
	const AGCShaderStage &record = command_buffer->compute_pipeline->shader->compute.record;
	// A stage that asks how many groups there are has its registers loaded
	// with the three numbers in the buffer (the GPU's LOAD_SH_REG_INDEX).
	uint32_t count = 0;
	int at = agc_shader_stage_user_data(&record, AGC_SHADER_UD_CS_GRID_SIZE, &count);
	if (at >= 0 && count == 3) {
		uint32_t *w = stream.reserve(5);
		w[0] = pm4_header(5, PM4_LOAD_SH_REG_INDEX);
		w[1] = (uint32_t)address;
		w[2] = (uint32_t)(address >> 32);
		w[3] = PM4_COMPUTE_USER_DATA_0 + at;
		w[4] = 3;
		stream.commit(5);
	}
	// Where the buffer is, and then the packet with the place in it (after
	// Mesa's radv_emit_indirect_buffer and radv_emit_dispatch_packets).
	uint32_t *w = stream.reserve(7);
	w[0] = pm4_header(4, PM4_SET_BASE) | PM4_HEADER_COMPUTE;
	w[1] = 1;
	w[2] = (uint32_t)address;
	w[3] = (uint32_t)(address >> 32);
#ifdef PS5_EMULATOR_ENABLED
	// (an emulator knows the packet only without what says it is compute's.)
	w[4] = pm4_header(3, PM4_DISPATCH_INDIRECT);
#else
	w[4] = pm4_header(3, PM4_DISPATCH_INDIRECT) | PM4_HEADER_COMPUTE;
#endif
	w[5] = 0;
	w[6] = initiator;
	stream.commit(7);
	command_buffer->sync |= SYNC_COMPUTE;
}

// ----- PIPELINE -----

RDD::PipelineID RenderingDeviceDriverAGC::compute_pipeline_create(ShaderID p_shader, VectorView<PipelineSpecializationConstant> p_specialization_constants) {
	ShaderInfo *shader = (ShaderInfo *)p_shader.id;
	ERR_FAIL_COND_V_MSG(!shader->compute.present || shader->compute.system == nullptr, PipelineID(), "A compute pipeline's shader is to have a compute stage.");
	const AGCShaderStage &compute = shader->compute.record;
	// (the GPU has this many registers for what a compute stage is given.)
	ERR_FAIL_COND_V_MSG(compute.user_sgpr_count > 16, PipelineID(), "A compute stage expects more registers than the GPU has for one.");

	PipelineInfo *pipeline = memnew(PipelineInfo);
	pipeline->shader = shader;
	if (!_pipeline_constants(pipeline, p_specialization_constants)) {
		memdelete(pipeline);
		ERR_FAIL_V_MSG(PipelineID(), "Out of the memory that the GPU reads.");
	}

	// The registers of the stage: where its code is, what it uses of the GPU
	// and how many threads a group of it has (after Mesa's
	// radv_emit_compute_shader).
	LocalVector<uint32_t> &commands = pipeline->commands;
	auto set = [&commands](uint32_t p_register, uint32_t p_value) {
		commands.push_back(pm4_header(3, PM4_SET_SH_REG));
		commands.push_back(p_register);
		commands.push_back(p_value);
	};
	const agc_shader *system = shader->compute.system;
	set(system->program[0].offset, system->program[0].value);
	set(system->program[1].offset, system->program[1].value);
	set(PM4_COMPUTE_PGM_RSRC1, compute.rsrc1);
	set(PM4_COMPUTE_PGM_RSRC2, compute.rsrc2);
	set(PM4_COMPUTE_PGM_RSRC3, compute.rsrc3);
	set(PM4_COMPUTE_RESOURCE_LIMITS, compute.compute_resource_limits);
	commands.push_back(pm4_header(5, PM4_SET_SH_REG));
	commands.push_back(PM4_COMPUTE_NUM_THREAD_X);
	commands.push_back(compute.compute_num_thread[0]);
	commands.push_back(compute.compute_num_thread[1]);
	commands.push_back(compute.compute_num_thread[2]);
	// (the stage's first two registers are for its scratch memory, which no
	// shader of the engine's has: see AGC_SHADER_UD_SCRATCH_RING_OFFSETS.)
	uint32_t count = 0;
	int at = agc_shader_stage_user_data(&compute, AGC_SHADER_UD_SCRATCH_RING_OFFSETS, &count);
	if (at >= 0 && count == 2) {
		commands.push_back(pm4_header(4, PM4_SET_SH_REG));
		commands.push_back(PM4_COMPUTE_USER_DATA_0 + at);
		commands.push_back(0);
		commands.push_back(0);
	}
	return PipelineID(pipeline);
}

/********************/
/**** RAYTRACING ****/
/********************/

// TODO(agc): Ray tracing. The driver says that it has none (has_feature), so none of these is called.

RDD::AccelerationStructureID RenderingDeviceDriverAGC::blas_create(VectorView<AccelerationStructureGeometry> p_geometries, BitField<AccelerationStructureFlagBits> p_flags) {
	return AccelerationStructureID();
}

RDD::AccelerationStructureID RenderingDeviceDriverAGC::tlas_create(uint32_t p_max_instance_count, BitField<AccelerationStructureFlagBits> p_flags) {
	return AccelerationStructureID();
}

void RenderingDeviceDriverAGC::acceleration_structure_instance_write(uint8_t *r_driver_instance, const AccelerationStructureInstance &p_instance) {
}

void RenderingDeviceDriverAGC::acceleration_structure_free(AccelerationStructureID p_acceleration_structure) {
}

uint32_t RenderingDeviceDriverAGC::acceleration_structure_get_scratch_size_bytes(AccelerationStructureID p_acceleration_structure) {
	return 0;
}

RDD::RaytracingPipelineID RenderingDeviceDriverAGC::raytracing_pipeline_create(VectorView<PipelineShader> p_shaders, VectorView<uint32_t> p_raygen_shader_indices, VectorView<uint32_t> p_miss_shader_indices, VectorView<HitGroup> p_hit_groups, uint32_t p_max_trace_recursion_depth, ShaderID p_layout_defining_shader) {
	return RaytracingPipelineID();
}

void RenderingDeviceDriverAGC::raytracing_pipeline_free(RaytracingPipelineID p_pipeline) {
}

bool RenderingDeviceDriverAGC::raytracing_pipeline_get_shader_group_handles(RaytracingPipelineID p_pipeline, uint32_t p_group_index_offset, VectorView<uint32_t> p_group_indices, uint8_t *r_data, uint32_t p_data_stride_bytes) {
	return false;
}

void RenderingDeviceDriverAGC::command_build_blas(CommandBufferID p_cmd_buffer, AccelerationStructureID p_acceleration_structure, BufferID p_scratch_buffer) {
}

void RenderingDeviceDriverAGC::command_build_tlas(CommandBufferID p_cmd_buffer, AccelerationStructureID p_acceleration_structure, BufferID p_scratch_buffer, BufferID p_instance_buffer, uint32_t p_instance_offset, uint32_t p_instance_count) {
}

void RenderingDeviceDriverAGC::command_bind_raytracing_pipeline(CommandBufferID p_cmd_buffer, RaytracingPipelineID p_pipeline) {
}

void RenderingDeviceDriverAGC::command_bind_raytracing_uniform_set(CommandBufferID p_cmd_buffer, UniformSetID p_uniform_set, ShaderID p_shader, uint32_t p_set_index) {
}

void RenderingDeviceDriverAGC::command_trace_rays(CommandBufferID p_cmd_buffer, const ShaderBindingTable &p_raygen_sbt, const ShaderBindingTable &p_miss_sbt, const ShaderBindingTable &p_hit_sbt, uint32_t p_width, uint32_t p_height, uint32_t p_depth) {
}

/*****************/
/**** QUERIES ****/
/*****************/

// ----- TIMESTAMP -----

RDD::QueryPoolID RenderingDeviceDriverAGC::timestamp_query_pool_create(uint32_t p_query_count) {
	// TODO(agc): Memory for this many times, which the GPU writes (see command_timestamp_write).
	return QueryPoolID(memnew(Placeholder));
}

void RenderingDeviceDriverAGC::timestamp_query_pool_free(QueryPoolID p_pool_id) {
	memdelete((Placeholder *)p_pool_id.id);
}

void RenderingDeviceDriverAGC::timestamp_query_pool_get_results(QueryPoolID p_pool_id, uint32_t p_query_count, uint64_t *r_results) {
	// TODO(agc): The times that the GPU wrote.
	for (uint32_t i = 0; i < p_query_count; i++) {
		r_results[i] = 0;
	}
}

uint64_t RenderingDeviceDriverAGC::timestamp_query_result_to_time(uint64_t p_result) {
	// TODO(agc): The GPU's count of time as nanoseconds.
	return p_result;
}

void RenderingDeviceDriverAGC::command_timestamp_query_pool_reset(CommandBufferID p_cmd_buffer, QueryPoolID p_pool_id, uint32_t p_query_count) {
}

void RenderingDeviceDriverAGC::command_timestamp_write(CommandBufferID p_cmd_buffer, QueryPoolID p_pool_id, uint32_t p_index) {
	// TODO(agc): The packet that has the GPU write its count of time to memory when it gets here.
}

/****************/
/**** LABELS ****/
/****************/

void RenderingDeviceDriverAGC::command_begin_label(CommandBufferID p_cmd_buffer, const char *p_label_name, const Color &p_color) {
	// TODO(agc): A PM4_NOP with the code that marks the start of a group and the name in its words, for the tools that read a stream.
}

void RenderingDeviceDriverAGC::command_end_label(CommandBufferID p_cmd_buffer) {
	// TODO(agc): A PM4_NOP with the code that marks the end of a group.
}

/****************/
/**** DEBUG *****/
/****************/

void RenderingDeviceDriverAGC::command_insert_breadcrumb(CommandBufferID p_cmd_buffer, uint32_t p_data) {
	// TODO(agc): A PM4_NOP with the number in its words, to find in a stream that the GPU stopped in.
}

/********************/
/**** SUBMISSION ****/
/********************/

void RenderingDeviceDriverAGC::begin_segment(uint32_t p_frame_index, uint32_t p_frames_drawn) {
	// The streams that the GPU was given long enough ago have been read.
	MutexLock lock(retired_mutex);
	uint32_t reached = *(const volatile uint32_t *)&labels[LABEL_SUBMITTED];
	segment++;
	for (uint32_t i = 0; i < retired_streams.size();) {
		if (retired_streams[i].segment + retired_segments <= segment && (int32_t)(reached - retired_streams[i].submission) >= 0) {
			_memory_free(retired_streams[i].memory, retired_streams[i].bytes);
			retired_streams.remove_at_unordered(i);
		} else {
			i++;
		}
	}
}

void RenderingDeviceDriverAGC::end_segment() {
}

/**************/
/**** MISC ****/
/**************/

void RenderingDeviceDriverAGC::set_object_name(ObjectType p_type, ID p_driver_id, const String &p_name) {
	// (nothing of the system's is behind an object, so there is nothing to name.)
}

uint64_t RenderingDeviceDriverAGC::get_resource_native_handle(DriverResource p_type, ID p_driver_id) {
	// (what a buffer or a texture has of the system is its memory.)
	switch (p_type) {
		case DRIVER_RESOURCE_TEXTURE: {
			const TextureInfo *texture = (const TextureInfo *)p_driver_id.id;
			return (uint64_t)(uintptr_t)texture->memory;
		}
		case DRIVER_RESOURCE_BUFFER: {
			const BufferInfo *buffer = (const BufferInfo *)p_driver_id.id;
			return (uint64_t)(uintptr_t)buffer->memory;
		}
		default:
			return 0;
	}
}

uint64_t RenderingDeviceDriverAGC::get_total_memory_used() {
	return memory.used;
}

uint64_t RenderingDeviceDriverAGC::get_lazily_memory_used() {
	return 0;
}

uint64_t RenderingDeviceDriverAGC::limit_get(Limit p_limit) {
	// What a GPU of this kind does with AMD's drivers for the kind elsewhere.
	// TODO(agc): What the console's GPU and the shaders' compiler do, once there are shaders.
	uint64_t safe_unbounded = ((uint64_t)1 << 30);
	switch (p_limit) {
		case LIMIT_MAX_BOUND_UNIFORM_SETS:
			return 32;
		case LIMIT_MAX_FRAMEBUFFER_COLOR_ATTACHMENTS:
			return 8;
		case LIMIT_MAX_DRAW_INDEXED_INDEX:
			return UINT32_MAX;
		case LIMIT_MAX_FRAMEBUFFER_HEIGHT:
		case LIMIT_MAX_FRAMEBUFFER_WIDTH:
		case LIMIT_MAX_TEXTURE_SIZE_1D:
		case LIMIT_MAX_TEXTURE_SIZE_2D:
		case LIMIT_MAX_TEXTURE_SIZE_CUBE:
		case LIMIT_MAX_VIEWPORT_DIMENSIONS_X:
		case LIMIT_MAX_VIEWPORT_DIMENSIONS_Y:
			return 16384;
		case LIMIT_MAX_TEXTURE_ARRAY_LAYERS:
		case LIMIT_MAX_TEXTURE_SIZE_3D:
			return 2048;
		case LIMIT_MAX_PUSH_CONSTANT_SIZE:
			return 256;
		case LIMIT_MAX_VERTEX_INPUT_ATTRIBUTES:
		case LIMIT_MAX_VERTEX_INPUT_BINDINGS:
			return 32;
		case LIMIT_MAX_VERTEX_INPUT_ATTRIBUTE_OFFSET:
			return 2047;
		case LIMIT_MAX_VERTEX_INPUT_BINDING_STRIDE:
			return 2048;
		case LIMIT_MIN_UNIFORM_BUFFER_OFFSET_ALIGNMENT:
			return 64;
		case LIMIT_MAX_COMPUTE_SHARED_MEMORY_SIZE:
			return 65536;
		case LIMIT_MAX_COMPUTE_WORKGROUP_COUNT_X:
		case LIMIT_MAX_COMPUTE_WORKGROUP_COUNT_Y:
		case LIMIT_MAX_COMPUTE_WORKGROUP_COUNT_Z:
			return 65535;
		case LIMIT_MAX_COMPUTE_WORKGROUP_INVOCATIONS:
		case LIMIT_MAX_COMPUTE_WORKGROUP_SIZE_X:
		case LIMIT_MAX_COMPUTE_WORKGROUP_SIZE_Y:
		case LIMIT_MAX_COMPUTE_WORKGROUP_SIZE_Z:
			return 1024;
		case LIMIT_SUBGROUP_SIZE:
		case LIMIT_SUBGROUP_MAX_SIZE:
			return 64;
		case LIMIT_SUBGROUP_MIN_SIZE:
			return 32;
		case LIMIT_SUBGROUP_IN_SHADERS:
		case LIMIT_SUBGROUP_OPERATIONS:
			// (none, until the shaders' compiler has them.)
			return 0;
		case LIMIT_METALFX_TEMPORAL_SCALER_MIN_SCALE:
		case LIMIT_METALFX_TEMPORAL_SCALER_MAX_SCALE:
			return 0;
		case LIMIT_MAX_SHADER_VARYINGS:
			return 32;
		default:
			return safe_unbounded;
	}
}

uint64_t RenderingDeviceDriverAGC::api_trait_get(ApiTrait p_trait) {
	switch (p_trait) {
		case API_TRAIT_TEXTURE_DATA_ROW_PITCH_STEP:
			// (the rows of what is copied to a texture are as far apart as
			// the texture's own, so that a level is one copy.)
			return 256;
		case API_TRAIT_HONORS_PIPELINE_BARRIERS:
			// (see command_pipeline_barrier.)
			return false;
		case API_TRAIT_TEXTURE_CLEARS_WITH_COPY_ENGINE:
			// (a texture is cleared by drawing to it.)
			return false;
		case API_TRAIT_TEXTURES_REQUIRE_LAYOUT_TRANSITIONS:
			return false;
		default:
			return RenderingDeviceDriver::api_trait_get(p_trait);
	}
}

bool RenderingDeviceDriverAGC::has_feature(Features p_feature) {
#ifdef D3D12_SHADER_CONTAINER_ENABLED
	if (context_driver->bakes_for_xbox) {
		return RenderingShaderContainerFormatD3D12::xbox_has_feature(p_feature);
	}
#endif
	switch (p_feature) {
		case SUPPORTS_HALF_FLOAT:
#ifdef PS5_EMULATOR_ENABLED
			// The GPU has arithmetic of 16 bits, and the shaders that use it
			// are code that an emulator may not run (it clamps or negates in
			// the same instruction), so the shaders of 32 bits are used there.
			return false;
#else
			return true;
#endif
		case SUPPORTS_FRAGMENT_SHADER_WITH_ONLY_SIDE_EFFECTS:
			return true;
		default:
			// (no multiview, no shading rate attachments, no ray tracing.)
			return false;
	}
}

const RDD::MultiviewCapabilities &RenderingDeviceDriverAGC::get_multiview_capabilities() {
	return multiview_capabilities;
}

const RDD::FragmentShadingRateCapabilities &RenderingDeviceDriverAGC::get_fragment_shading_rate_capabilities() {
	return fragment_shading_rate_capabilities;
}

const RDD::FragmentDensityMapCapabilities &RenderingDeviceDriverAGC::get_fragment_density_map_capabilities() {
	return fragment_density_map_capabilities;
}

String RenderingDeviceDriverAGC::get_api_name() const {
	return "AGC";
}

String RenderingDeviceDriverAGC::get_api_version() const {
	return "1.0";
}

String RenderingDeviceDriverAGC::get_pipeline_cache_uuid() const {
	return "agc";
}

const RDD::Capabilities &RenderingDeviceDriverAGC::get_capabilities() const {
	return capabilities;
}

const RenderingShaderContainerFormat &RenderingDeviceDriverAGC::get_shader_container_format() const {
	return shader_container_format;
}

/******************/

RenderingDeviceDriverAGC::RenderingDeviceDriverAGC(RenderingContextDriverAGC *p_context_driver) {
	context_driver = p_context_driver;
	memset(&clear_vertex_shader, 0, sizeof(clear_vertex_shader));
}

RenderingDeviceDriverAGC::~RenderingDeviceDriverAGC() {
	// (the memory is the system's to take back when the program ends: it has
	// the screen's pictures in it, which the screen may yet be showing.)
	for (KeyValue<ClearColor, ClearShader *> &E : clear_pixel_shaders) {
		memdelete(E.value);
	}
}
