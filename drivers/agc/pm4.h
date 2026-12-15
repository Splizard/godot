/**************************************************************************/
/*  pm4.h                                                                 */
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

// The commands of the console's GPU ("PM4" packets, as those of AMD's other
// GPUs are): what the words of the ones the driver writes are, the registers
// it sets with them, and a stream of them that grows.

#include <cstdint>
#include <cstring>

// A packet is a header and the words that the header counts. p_words is how
// many words the packet is with its header, and p_code is a number that some
// packets have a use for (0 otherwise).
static inline uint32_t pm4_header(uint32_t p_words, uint32_t p_operation, uint32_t p_code = 0) {
	return 0xC0000000u | (((p_words - 2) & 0x3FFF) << 16) | ((p_operation & 0xFF) << 8) | ((p_code & 0x3F) << 2);
}

// What a packet does.
enum PM4Operation {
	PM4_NOP = 0x10, // Nothing: its words are skipped.
	PM4_DRAW_INDEX_2 = 0x27, // Draws the vertices that indices in memory name.
	PM4_INDEX_TYPE = 0x2A, // How wide the indices of the draws that follow are (PM4IndexType).
	PM4_DRAW_INDEX_AUTO = 0x2D, // Draws vertices that are numbered from 0, with no indices.
	PM4_NUM_INSTANCES = 0x2F, // How many times the draws that follow draw.
	PM4_SET_CONTEXT_REG = 0x69, // Sets registers of what is drawn to and how (PM4ContextRegister).
	PM4_SET_SH_REG = 0x76, // Sets registers of the shaders (PM4ShaderRegister).
	PM4_SET_UCONFIG_REG = 0x79, // Sets registers that are neither (PM4UconfigRegister).
};

// The context registers, with AMD's names for them. Each colour target has
// the registers that are named for the first here.
enum PM4ContextRegister {
	// How the depth target is drawn to (0: as the tests and the pipeline say).
	PM4_DB_RENDER_CONTROL = 0x0,
	// Which layers of the depth target are drawn to (the first in bits 0 to
	// 10, the last in bits 13 to 23), whether its depth and its stencil are
	// only read (bits 24 and 25), and which level of detail (bits 26 to 29).
	PM4_DB_DEPTH_VIEW = 0x2,
	PM4_DB_RENDER_OVERRIDE = 0x3,
	PM4_DB_RENDER_OVERRIDE2 = 0x4,
	// Where the depth target's summary of itself is (it has none: 0).
	PM4_DB_HTILE_DATA_BASE = 0x5,
	// The depth target's width less one (bits 0 to 13) and its height less
	// one (bits 16 to 29).
	PM4_DB_DEPTH_SIZE_XY = 0x7,
	// The depth target: the format of its depth (bits 0 and 1, PM4DepthFormat),
	// how its texels are arranged (bits 4 to 8) and how many levels of detail
	// it has, less one (bits 16 to 19); then the same of its stencil (a format
	// of 1 in bit 0 for 8 bits, with bit 29: no summary of it), and bits 8 to
	// 39 of where the depth and the stencil are read from and written to.
	PM4_DB_Z_INFO = 0x10,
	PM4_DB_STENCIL_INFO = 0x11,
	PM4_DB_Z_READ_BASE = 0x12,
	PM4_DB_STENCIL_READ_BASE = 0x13,
	PM4_DB_Z_WRITE_BASE = 0x14,
	PM4_DB_STENCIL_WRITE_BASE = 0x15,
	// (bits 40 to 47 of those four, and of the summary's.)
	PM4_DB_Z_READ_BASE_HI = 0x1A,
	// Which of the four channels of each of the eight targets are written (4
	// bits a target), and which of them the pixel shader gives.
	PM4_CB_TARGET_MASK = 0x8E,
	PM4_CB_SHADER_MASK = 0x8F,
	// What is outside this rectangle is not drawn: its top left (x in bits 0
	// to 14, y in bits 16 to 30) and the texel past its bottom right.
	PM4_PA_SC_VPORT_SCISSOR_0_TL = 0x94,
	PM4_PA_SC_VPORT_SCISSOR_0_BR = 0x95,
	// The least and the most depth that is written, as two floats.
	PM4_PA_SC_VPORT_ZMIN_0 = 0xB4,
	PM4_PA_SC_VPORT_ZMAX_0 = 0xB5,
	// The constant that a blend can use, as four floats: red, green, blue, alpha.
	PM4_CB_BLEND_RED = 0x105,
	// What the stencil test does to the stencil when it fails, passes, and
	// passes while the depth test fails (4 bits each), of faces towards the
	// viewer and then of faces away from it.
	PM4_DB_STENCIL_CONTROL = 0x10B,
	// The stencil test's reference (bits 0 to 7), the bits it compares (8 to
	// 15) and the bits it writes (16 to 23), of faces towards the viewer, and
	// the same of faces away from it.
	PM4_DB_STENCILREFMASK = 0x10C,
	PM4_DB_STENCILREFMASK_BF = 0x10D,
	// Where the shader's -1 to 1 (0 to 1 of depth) is of the target, as six
	// floats in this order: a position is its coordinate times the scale, plus
	// the offset.
	PM4_PA_CL_VPORT_XSCALE = 0x10F,
	PM4_PA_CL_VPORT_XOFFSET = 0x110,
	PM4_PA_CL_VPORT_YSCALE = 0x111,
	PM4_PA_CL_VPORT_YOFFSET = 0x112,
	PM4_PA_CL_VPORT_ZSCALE = 0x113,
	PM4_PA_CL_VPORT_ZOFFSET = 0x114,
	// How the pixel shader is given what the vertex shader passes it: one
	// register for each thing passed.
	PM4_SPI_PS_INPUT_CNTL_0 = 0x191,
	// How many things the vertex shader passes on, less one.
	PM4_SPI_VS_OUT_CONFIG = 0x1B1,
	// What the pixel shader is given by the GPU itself (where in the triangle
	// a pixel is, and so on), as bits, which are in both registers.
	PM4_SPI_PS_INPUT_ENA = 0x1B3,
	PM4_SPI_PS_INPUT_ADDR = 0x1B4,
	// How many things the pixel shader is passed.
	PM4_SPI_PS_IN_CONTROL = 0x1B6,
	// The kinds of value the vertex shader gives for a primitive and for a
	// position, and the pixel shader for a depth.
	PM4_SPI_SHADER_IDX_FORMAT = 0x1C2,
	PM4_SPI_SHADER_POS_FORMAT = 0x1C3,
	PM4_SPI_SHADER_Z_FORMAT = 0x1C4,
	// The kind of value the pixel shader gives each target (4 bits a target):
	// 0 for none.
	PM4_SPI_SHADER_COL_FORMAT = 0x1C5,
	// How each target is blended with what is drawn to it (pm4_blend_control):
	// a register for each of the eight targets.
	PM4_CB_BLEND0_CONTROL = 0x1E0,
	// How many vertices a group of the vertex shader's waves makes at most.
	PM4_GE_MAX_OUTPUT_PER_SUBGROUP = 0x1FF,
	// The depth and stencil tests: stencil test on (bit 0), depth test on (bit
	// 1), depth written (bit 2), the depth comparison (bits 4 to 6), stencil of
	// faces away on (bit 7), and the stencil comparisons (bits 8 to 10 towards,
	// 20 to 22 away).
	PM4_DB_DEPTH_CONTROL = 0x200,
	// What is done with a colour: 1 in bits 4 to 6 to draw it (0 not to), and
	// in bits 16 to 23 how it is combined bitwise with the target (0xCC: it
	// replaces it).
	PM4_CB_COLOR_CONTROL = 0x202,
	// What the pixel shader does that the depth test is to know of.
	PM4_DB_SHADER_CONTROL = 0x203,
	// How primitives are clipped: bit 19 for a depth of 0 to 1 (not -1 to 1),
	// bit 22 to draw nothing, bit 24 for attributes clipped in straight lines,
	// bits 26 and 27 not to clip at the near and the far plane.
	PM4_PA_CL_CLIP_CNTL = 0x204,
	// Which faces are left out (bit 0 those towards the viewer, bit 1 those
	// away), which way a face towards the viewer winds (bit 2: clockwise), and
	// whether triangles are drawn as their edges (bits 3 to 10).
	PM4_PA_SU_SC_MODE_CNTL = 0x205,
	// What of a position the viewport is applied to.
	PM4_PA_CL_VTE_CNTL = 0x206,
	// What the vertex shader gives beside a position (clip distances and so on).
	PM4_PA_CL_VS_OUT_CNTL = 0x207,
	// Half the width of lines, in sixteenths of a pixel.
	PM4_PA_SU_LINE_CNTL = 0x282,
	// How the vertex shader's waves are filled.
	PM4_VGT_GS_ONCHIP_CNTL = 0x291,
	// What is added to the depth of a triangle (when bits 11 and 12 of
	// PM4_PA_SU_SC_MODE_CNTL say so, for the faces towards the viewer and
	// away): how many bits the depth target has, negated (bits 0 to 7) or that
	// it is of floats (bit 8); then as floats the most that is added, and for
	// the faces towards the viewer and then away what the triangle's slope is
	// multiplied by (in sixteenths) and what is added whatever its slope.
	PM4_PA_SU_POLY_OFFSET_DB_FMT_CNTL = 0x2DE,
	PM4_PA_SU_POLY_OFFSET_CLAMP = 0x2DF,
	PM4_PA_SU_POLY_OFFSET_FRONT_SCALE = 0x2E0,
	PM4_PA_SU_POLY_OFFSET_FRONT_OFFSET = 0x2E1,
	PM4_PA_SU_POLY_OFFSET_BACK_SCALE = 0x2E2,
	PM4_PA_SU_POLY_OFFSET_BACK_OFFSET = 0x2E3,
	// What the vertex shader's stage gives the rasteriser (PM4OutputPrimitive).
	PM4_VGT_GS_OUT_PRIM_TYPE = 0x29B,
	PM4_VGT_PRIMITIVEID_EN = 0x2A1,
	PM4_VGT_GS_MAX_VERT_OUT = 0x2CE,
	PM4_GE_NGG_SUBGRP_CNTL = 0x2D3,
	// Which of the hardware's stages run, and how.
	PM4_VGT_SHADER_STAGES_EN = 0x2D5,
	PM4_VGT_GS_INSTANCE_CNT = 0x2E4,
	PM4_PA_SC_SHADER_CONTROL = 0x310,
	// Where the first colour target's memory is: bits 8 to 39 of its address.
	PM4_CB_COLOR0_BASE = 0x318,
	// Which of its layers and levels of detail is drawn to.
	PM4_CB_COLOR0_VIEW = 0x31B,
	// Its format (bits 2 to 6), what its numbers are (bits 8 to 10) and the
	// order of its channels (bits 11 and 12).
	PM4_CB_COLOR0_INFO = 0x31C,
	// How many samples a texel of it has.
	PM4_CB_COLOR0_ATTRIB = 0x31D,
	// (bits 40 to 47 of its address.)
	PM4_CB_COLOR0_BASE_EXT = 0x390,
	// Its height less one (bits 0 to 13), its width less one (bits 14 to 27)
	// and how many levels of detail it has, less one (bits 28 to 31).
	PM4_CB_COLOR0_ATTRIB2 = 0x3B0,
	// Its depth less one (bits 0 to 12), how its texels are arranged in memory
	// (bits 14 to 18) and its dimensions (bits 24 and 25).
	PM4_CB_COLOR0_ATTRIB3 = 0x3B8,
};

// How far the registers of one colour target are from those of the one
// before it, of the registers that are beside each other (base, view, info
// and attrib) and of the ones that were added later (the rest).
#define PM4_CB_COLOR_STRIDE 0xF
#define PM4_CB_COLOR_EXT_STRIDE 0x1

// Of PM4_CB_COLOR0_INFO.
enum PM4ColorFormat {
	PM4_COLOR_INVALID = 0,
	PM4_COLOR_8 = 1,
	PM4_COLOR_16 = 2,
	PM4_COLOR_8_8 = 3,
	PM4_COLOR_32 = 4,
	PM4_COLOR_16_16 = 5,
	PM4_COLOR_10_11_11 = 6,
	PM4_COLOR_2_10_10_10 = 9,
	PM4_COLOR_8_8_8_8 = 10,
	PM4_COLOR_32_32 = 11,
	PM4_COLOR_16_16_16_16 = 12,
	PM4_COLOR_32_32_32_32 = 14,
};

enum PM4NumberType {
	PM4_NUMBER_UNORM = 0,
	PM4_NUMBER_SNORM = 1,
	PM4_NUMBER_UINT = 4,
	PM4_NUMBER_SINT = 5,
	PM4_NUMBER_SRGB = 6,
	PM4_NUMBER_FLOAT = 7,
};

enum PM4ChannelOrder {
	PM4_CHANNELS_STANDARD = 0, // Red first.
	PM4_CHANNELS_ALTERNATE = 1, // Blue first.
};

static inline uint32_t pm4_color_info(PM4ColorFormat p_format, PM4NumberType p_numbers, PM4ChannelOrder p_order) {
	return ((uint32_t)p_format << 2) | ((uint32_t)p_numbers << 8) | ((uint32_t)p_order << 11);
}

// Of PM4_CB_COLOR0_ATTRIB3: how the texels of a picture are arranged.
enum PM4TileMode {
	PM4_TILE_LINEAR = 0, // In rows, one after another.
	PM4_TILE_DEPTH = 0x18, // As what depth is tested against is.
	PM4_TILE_RENDER_TARGET = 0x1B, // As what the screen shows is.
};

// Of PM4_DB_Z_INFO.
enum PM4DepthFormat {
	PM4_DEPTH_INVALID = 0, // No depth target.
	PM4_DEPTH_16 = 1,
	PM4_DEPTH_32_FLOAT = 3,
};

// (a picture with a width and a height, of PM4_CB_COLOR0_ATTRIB3.)
#define PM4_RESOURCE_2D 1

// Of PM4_SPI_SHADER_COL_FORMAT: four 32-bit floats.
#define PM4_SHADER_COL_FORMAT_32_ABGR 9

// Of PM4_CB_COLOR_CONTROL: colours are drawn, and replace what they are
// combined with bitwise.
#define PM4_COLOR_CONTROL_NORMAL 0x00CC0010
#define PM4_COLOR_CONTROL_DISABLED 0x00CC0000

// Of PM4_PA_CL_VTE_CNTL: the viewport's scale and offset are applied to x, y
// and z, and positions are given with their w.
#define PM4_VTE_CNTL_VIEWPORT 0x43F

// Of PM4_CB_BLEND0_CONTROL.
enum PM4BlendFactor {
	PM4_BLEND_ZERO = 0,
	PM4_BLEND_ONE = 1,
	PM4_BLEND_SRC_COLOR = 2,
	PM4_BLEND_ONE_MINUS_SRC_COLOR = 3,
	PM4_BLEND_SRC_ALPHA = 4,
	PM4_BLEND_ONE_MINUS_SRC_ALPHA = 5,
	PM4_BLEND_DST_ALPHA = 6,
	PM4_BLEND_ONE_MINUS_DST_ALPHA = 7,
	PM4_BLEND_DST_COLOR = 8,
	PM4_BLEND_ONE_MINUS_DST_COLOR = 9,
	PM4_BLEND_SRC_ALPHA_SATURATE = 10,
	PM4_BLEND_CONSTANT_COLOR = 13,
	PM4_BLEND_ONE_MINUS_CONSTANT_COLOR = 14,
	PM4_BLEND_SRC1_COLOR = 15,
	PM4_BLEND_ONE_MINUS_SRC1_COLOR = 16,
	PM4_BLEND_SRC1_ALPHA = 17,
	PM4_BLEND_ONE_MINUS_SRC1_ALPHA = 18,
	PM4_BLEND_CONSTANT_ALPHA = 19,
	PM4_BLEND_ONE_MINUS_CONSTANT_ALPHA = 20,
};

enum PM4BlendFunction {
	PM4_COMBINE_DST_PLUS_SRC = 0,
	PM4_COMBINE_SRC_MINUS_DST = 1,
	PM4_COMBINE_MIN_DST_SRC = 2,
	PM4_COMBINE_MAX_DST_SRC = 3,
	PM4_COMBINE_DST_MINUS_SRC = 4,
};

// A target's blend: what the colour drawn and the colour there are each
// multiplied by and how the two are then combined, and the same of alpha.
static inline uint32_t pm4_blend_control(PM4BlendFactor p_src_color, PM4BlendFunction p_color, PM4BlendFactor p_dst_color, PM4BlendFactor p_src_alpha, PM4BlendFunction p_alpha, PM4BlendFactor p_dst_alpha) {
	return (uint32_t)p_src_color | ((uint32_t)p_color << 5) | ((uint32_t)p_dst_color << 8) | ((uint32_t)p_src_alpha << 16) | ((uint32_t)p_alpha << 21) | ((uint32_t)p_dst_alpha << 24) | (1u << 29) | (1u << 30);
}

// Of PM4_VGT_GS_OUT_PRIM_TYPE.
enum PM4OutputPrimitive {
	PM4_OUTPUT_POINTS = 0,
	PM4_OUTPUT_LINES = 1,
	PM4_OUTPUT_TRIANGLES = 2,
};

// Of PM4_VGT_SHADER_STAGES_EN, for a vertex shader that runs as the hardware's
// stage that makes primitives: that the stage is on (2 in bits 3 and 4, bit
// 13), that it passes its primitives on as they are (bit 25), that its waves
// are of 32 lanes (bit 22), and how many groups of primitives a wave takes
// (bits 15 to 18).
#define PM4_STAGES_PRIMITIVE_SHADER ((2u << 3) | (1u << 13) | (2u << 15))
#define PM4_STAGES_PASSTHROUGH (1u << 25)
#define PM4_STAGES_WAVE32 (1u << 22)

// The registers of the shaders.
enum PM4ShaderRegister {
	// Where the pixel shader's code is: bits 8 to 39 of its address, then bits
	// 40 to 47.
	PM4_SPI_SHADER_PGM_LO_PS = 0x8,
	PM4_SPI_SHADER_PGM_HI_PS = 0x9,
	// What the pixel shader uses of the GPU (how many registers, and so on).
	PM4_SPI_SHADER_PGM_RSRC1_PS = 0xA,
	// How many words of its own the pixel shader is given (in bits 1 to 5),
	// and the first of those words: the rest follow it.
	PM4_SPI_SHADER_PGM_RSRC2_PS = 0xB,
	PM4_SPI_SHADER_USER_DATA_PS_0 = 0xC,
	// The same of the vertex shader, which has the registers of AMD's
	// "geometry" stage for its words and of its "export" stage for its code.
	PM4_SPI_SHADER_PGM_RSRC4_GS = 0x81,
	PM4_SPI_SHADER_PGM_RSRC3_GS = 0x87,
	PM4_SPI_SHADER_PGM_RSRC1_GS = 0x8A,
	PM4_SPI_SHADER_PGM_RSRC2_GS = 0x8B,
	PM4_SPI_SHADER_USER_DATA_GS_0 = 0x8C,
	PM4_SPI_SHADER_PGM_LO_ES = 0xC8,
	PM4_SPI_SHADER_PGM_HI_ES = 0xC9,
};

// The other registers.
enum PM4UconfigRegister {
	// What the vertices make (PM4PrimitiveType).
	PM4_VGT_PRIMITIVE_TYPE = 0x242,
	// Whether an index of all ones ends a strip and starts another.
	PM4_VGT_MULTI_PRIM_IB_RESET_EN = 0x24B,
	// How many vertices and primitives a wave of the vertex shader takes.
	PM4_GE_CNTL = 0x25B,
	// How much room the vertex shader's outputs are given.
	PM4_GE_PC_ALLOC = 0x260,
};

// Of PM4_INDEX_TYPE.
enum PM4IndexType {
	PM4_INDEX_16 = 0,
	PM4_INDEX_32 = 1,
};

enum PM4PrimitiveType {
	PM4_PRIMITIVE_NONE = 0,
	PM4_PRIMITIVE_POINT_LIST = 1,
	PM4_PRIMITIVE_LINE_LIST = 2,
	PM4_PRIMITIVE_LINE_STRIP = 3,
	PM4_PRIMITIVE_TRIANGLE_LIST = 4,
	PM4_PRIMITIVE_TRIANGLE_FAN = 5,
	PM4_PRIMITIVE_TRIANGLE_STRIP = 6,
	PM4_PRIMITIVE_RECT_LIST = 7,
};

// (of a draw with no indices: that the GPU numbers the vertices itself.)
#define PM4_DRAW_AUTO_INDEX 2

static inline uint32_t pm4_float(float p_value) {
	uint32_t bits;
	memcpy(&bits, &p_value, sizeof(bits));
	return bits;
}

// A stream of commands, which grows as they are written to it. The GPU reads
// the words from where they are, some time after they are given to it, so
// their memory is memory that the GPU can read, from whoever owns the stream:
// allocate is room for at least p_words words (r_words is how many it is
// room for), or nullptr when there is none, and free gives that back.
struct PM4Stream {
	typedef uint32_t *(*Allocate)(void *p_user, uint32_t p_words, uint32_t *r_words);
	typedef void (*Free)(void *p_user, uint32_t *p_memory, uint32_t p_words);

	uint32_t *words = nullptr;
	uint32_t count = 0;
	uint32_t capacity = 0;
	Allocate allocate = nullptr;
	Free free = nullptr;
	void *user = nullptr;
	// A stream that could not grow has lost commands, and is not to be run.
	bool failed = false;

	// (what is written to a stream that has no room goes here.)
	static constexpr uint32_t LARGEST_PACKET = 64;
	uint32_t spilled[LARGEST_PACKET] = {};

	// reserve is where the next p_words (up to LARGEST_PACKET of them) are to
	// be written: they are part of the stream once commit is called for them.
	uint32_t *reserve(uint32_t p_words) {
		if (failed) {
			return spilled;
		}
		if (count + p_words > capacity) {
			// (twice the room each time, so that growing is seldom.)
			uint32_t wanted = count + p_words > capacity * 2 ? count + p_words : capacity * 2;
			uint32_t got = 0;
			uint32_t *grown = allocate ? allocate(user, wanted, &got) : nullptr;
			if (grown == nullptr) {
				failed = true;
				return spilled;
			}
			if (words != nullptr) {
				memcpy(grown, words, count * sizeof(uint32_t));
				free(user, words, capacity);
			}
			words = grown;
			capacity = got;
		}
		return words + count;
	}

	void commit(uint32_t p_words) {
		if (!failed) {
			count += p_words;
		}
	}

	// Sets p_count registers, from p_register on, to p_values. p_operation is
	// the PM4_SET_*_REG that p_register is one of.
	void set_registers(PM4Operation p_operation, uint32_t p_register, const uint32_t *p_values, uint32_t p_count) {
		uint32_t *w = reserve(2 + p_count);
		w[0] = pm4_header(2 + p_count, p_operation);
		w[1] = p_register;
		memcpy(w + 2, p_values, p_count * sizeof(uint32_t));
		commit(2 + p_count);
	}

	void set_context(uint32_t p_register, uint32_t p_value) {
		set_registers(PM4_SET_CONTEXT_REG, p_register, &p_value, 1);
	}

	void set_shader(uint32_t p_register, uint32_t p_value) {
		set_registers(PM4_SET_SH_REG, p_register, &p_value, 1);
	}

	void set_uconfig(uint32_t p_register, uint32_t p_value) {
		set_registers(PM4_SET_UCONFIG_REG, p_register, &p_value, 1);
	}

	// Draws p_vertices vertices, numbered from 0, as what
	// PM4_VGT_PRIMITIVE_TYPE says they make.
	void draw_auto(uint32_t p_vertices) {
		uint32_t *w = reserve(3);
		w[0] = pm4_header(3, PM4_DRAW_INDEX_AUTO);
		w[1] = p_vertices;
		w[2] = PM4_DRAW_AUTO_INDEX;
		commit(3);
	}

	// Draws p_indices vertices that the indices at p_address name (of the width
	// that index_type gave): p_most is how many indices there are from there to
	// the end of their memory.
	void draw_indexed(uint64_t p_address, uint32_t p_most, uint32_t p_indices) {
		uint32_t *w = reserve(6);
		w[0] = pm4_header(6, PM4_DRAW_INDEX_2);
		w[1] = p_most;
		w[2] = (uint32_t)p_address;
		w[3] = (uint32_t)(p_address >> 32);
		w[4] = p_indices;
		w[5] = 0;
		commit(6);
	}

	void index_type(PM4IndexType p_type) {
		uint32_t *w = reserve(2);
		w[0] = pm4_header(2, PM4_INDEX_TYPE);
		w[1] = (uint32_t)p_type;
		commit(2);
	}

	// How many times each of the draws that follow draws.
	void num_instances(uint32_t p_instances) {
		uint32_t *w = reserve(2);
		w[0] = pm4_header(2, PM4_NUM_INSTANCES);
		w[1] = p_instances;
		commit(2);
	}

	// Writes p_count words that are packets already, as those of another
	// stream are.
	void append(const uint32_t *p_words, uint32_t p_count) {
		while (p_count > 0) {
			uint32_t some = p_count > LARGEST_PACKET ? LARGEST_PACKET : p_count;
			memcpy(reserve(some), p_words, some * sizeof(uint32_t));
			commit(some);
			p_words += some;
			p_count -= some;
		}
	}

	// p_words words (one or more) that do nothing.
	void nop(uint32_t p_words) {
		while (p_words > 0) {
			uint32_t packet = p_words > LARGEST_PACKET ? LARGEST_PACKET : p_words;
			// (a packet is two words or more: a word alone is this one.)
			if (packet == 1) {
				uint32_t *w = reserve(1);
				w[0] = 0x80000000u;
				commit(1);
				return;
			}
			if (p_words - packet == 1) {
				packet--;
			}
			uint32_t *w = reserve(packet);
			w[0] = pm4_header(packet, PM4_NOP);
			memset(w + 1, 0, (packet - 1) * sizeof(uint32_t));
			commit(packet);
			p_words -= packet;
		}
	}

	// Forgets the commands, and keeps the memory for the next ones.
	void clear() {
		count = 0;
		failed = false;
	}

	// Gives the memory back.
	void release() {
		if (words != nullptr && free != nullptr) {
			free(user, words, capacity);
		}
		words = nullptr;
		count = 0;
		capacity = 0;
		failed = false;
	}
};
