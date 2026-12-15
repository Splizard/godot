/**************************************************************************/
/*  agc_shader.h                                                          */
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

// A shader as it is compiled for the PlayStation 5's GPU when a project is
// exported, and as the AGC driver reads it on the console: plain numbers of
// 32 bits or fewer, least significant byte first, with no pointers, so that
// what is written on one machine is read on another by looking at the bytes.
//
// There are two kinds of record:
//
//  - one for each stage of the shader (AGCShaderStage, with the stage's code
//    after it), which RenderingShaderContainerAGC keeps as that stage's code
//    (RenderingShaderContainer::shaders, compressed as the container says);
//  - one for the whole shader (AGCShaderLayout, with its sets and bindings
//    after it): where each uniform is in the tables of descriptors that the
//    stages read. The container keeps it in RenderingShaderContainerAGC::layout.
//
// The code is the GPU's own machine code, from Mesa's RADV driver and its ACO
// compiler (see compiler/README.md), and it expects of the driver what it
// would of RADV: values in the registers that the driver loads for a stage
// (its "user data": SPI_SHADER_USER_DATA_*, COMPUTE_USER_DATA_*) and tables of
// descriptors laid out as RADV lays them out. The numbers that follow are
// RADV's; where a comment names a register it is one of the GPU's.
//
// When the editor that exports has no compiler, a stage's record has
// AGC_SHADER_STAGE_FLAG_NOT_COMPILED and its code is the stage's SPIR-V, the
// layout has AGC_SHADER_LAYOUT_FLAG_NOT_COMPILED and no sets, and the driver
// cannot draw with the shader.

#include <stdint.h>
#include <string.h>

// ("AGCT" and "AGCL", as the bytes of a file.)
#define AGC_SHADER_STAGE_MAGIC 0x54434741u
#define AGC_SHADER_LAYOUT_MAGIC 0x4C434741u

// To be raised with any change to what follows.
#define AGC_SHADER_VERSION 1u

// The kinds of stage, numbered as RenderingDeviceCommons::ShaderStage is.
enum AGCShaderKind {
	AGC_SHADER_KIND_VERTEX = 0,
	AGC_SHADER_KIND_PIXEL = 1,
	AGC_SHADER_KIND_COMPUTE = 4,
};

// What a stage may be given in its user data registers, beside the addresses
// of the sets. A stage has an entry for each (AGCShaderStage::user_data) that
// says in which registers it expects it, if it does.
enum AGCShaderUserDataID {
	// Address (64 bits) of the table of scratch buffers; no shader of the
	// engine's has needed one. In a merged stage (AGC_SHADER_STAGE_FLAG_MERGED)
	// this entry does not name user data registers but the stage's first two
	// registers, which the GPU fills.
	AGC_SHADER_UD_SCRATCH_RING_OFFSETS = 0,
	// Address (32 bits, see AGC_SHADER_ADDRESS_HIGH) of the push constants,
	// all of them, for a stage that does not have them all in registers.
	AGC_SHADER_UD_PUSH_CONSTANTS = 1,
	// Words of the push constants, a register each: the lowest set bits of
	// AGCShaderStage::inline_push_constant_mask say which words, lowest first.
	AGC_SHADER_UD_INLINE_PUSH_CONSTANTS = 2,
	// Address (32 bits) of a table of the 32-bit addresses of all the sets,
	// by set number, for a stage with too few registers for the sets it uses
	// (AGC_SHADER_STAGE_FLAG_INDIRECT_SETS).
	AGC_SHADER_UD_INDIRECT_DESCRIPTORS = 3,
	// Which view is being drawn, of a shader that draws to several.
	AGC_SHADER_UD_VIEW_INDEX = 4,
	AGC_SHADER_UD_STREAMOUT_BUFFERS = 5,
	AGC_SHADER_UD_STREAMOUT_STATE = 6,
	AGC_SHADER_UD_TASK_STATE = 7,
	AGC_SHADER_UD_NGGC_SETTINGS = 8,
	AGC_SHADER_UD_NGGC_VIEWPORT = 9,
	// Where in the stage's local memory its parts are: bits 0 to 15 are
	// AGCShaderStage::esgs_ring_size, the rest zero.
	AGC_SHADER_UD_NGG_LDS_LAYOUT = 10,
	// Facts of the draw for a vertex stage that makes its own primitives; see
	// RADV's NGG_STATE fields.
	AGC_SHADER_UD_NGG_STATE = 11,
	AGC_SHADER_UD_NGG_QUERY_BUF_VA = 12,
	AGC_SHADER_UD_VGT_ESGS_RING_ITEMSIZE = 13,
	AGC_SHADER_UD_FORCE_VRS_RATES = 14,
	AGC_SHADER_UD_TASK_RING_ENTRY = 15,
	AGC_SHADER_UD_NEXT_STAGE_PC = 16,
	AGC_SHADER_UD_EPILOG_PC = 17,
	// Address (32 bits) of the descriptors of the buffers that are bound with
	// a dynamic offset, 16 bytes each, AGCShaderBinding::dynamic_index says
	// which is whose.
	AGC_SHADER_UD_DYNAMIC_DESCRIPTORS = 18,

	// From here on a number means something else in each kind of stage.

	// Vertex: address (32 bits) of the table of the vertex buffers'
	// descriptors, 16 bytes for each attribute, which the driver's own code
	// before the stage's reads.
	AGC_SHADER_UD_VS_VERTEX_BUFFERS = 19,
	// Vertex: the first vertex, then the number of the draw (with
	// AGC_SHADER_STAGE_FLAG_VS_NEEDS_DRAW_ID), then the first instance (with
	// AGC_SHADER_STAGE_FLAG_VS_NEEDS_BASE_INSTANCE), a register each.
	AGC_SHADER_UD_VS_BASE_VERTEX_START_INSTANCE = 20,
	// Vertex: two registers that belong to the code that runs before the
	// stage's to fetch the vertex.
	AGC_SHADER_UD_VS_PROLOG_INPUTS = 21,
	// Pixel: the number of samples and what is being drawn, see RADV's
	// PS_STATE fields.
	AGC_SHADER_UD_PS_STATE = 23,
	// Compute: the number of groups along x, y and z, a register each.
	AGC_SHADER_UD_CS_GRID_SIZE = 19,

	AGC_SHADER_UD_MAX = 32,
};

// The high 32 bits of every address that a shader is given as 32 bits: the
// code was compiled to put this above them.
#define AGC_SHADER_ADDRESS_HIGH 2u

#define AGC_SHADER_MAX_SETS 32u
#define AGC_SHADER_MAX_OUT_PARAMS 64u
#define AGC_SHADER_MAX_PS_INPUTS 32u

// In AGCShaderStage::set_sgpr and AGCShaderUserData::sgpr: not given.
#define AGC_SHADER_NO_SGPR 0xFFu

// AGCShaderStage::flags.
enum AGCShaderStageFlags {
	// The code is not the GPU's but the stage's SPIR-V, and nothing else of
	// the record but its sizes and its kind means anything.
	AGC_SHADER_STAGE_FLAG_NOT_COMPILED = 1u << 0,
	// The stage makes its own primitives (it runs as the hardware's geometry
	// stage, "NGG"), as every vertex stage of this GPU's does.
	AGC_SHADER_STAGE_FLAG_NGG = 1u << 1,
	// ... and does nothing to them but pass them on.
	AGC_SHADER_STAGE_FLAG_NGG_PASSTHROUGH = 1u << 2,
	// ... or leaves out those that cannot be seen (not compiled in for now).
	AGC_SHADER_STAGE_FLAG_NGG_CULLING = 1u << 3,
	// The stage is the second half of a hardware stage: its user data
	// registers are SPI_SHADER_USER_DATA_GS_*, which the code sees from its
	// ninth register on.
	AGC_SHADER_STAGE_FLAG_MERGED = 1u << 4,
	// The stage reads push constants (through AGC_SHADER_UD_PUSH_CONSTANTS,
	// AGC_SHADER_UD_INLINE_PUSH_CONSTANTS or both).
	AGC_SHADER_STAGE_FLAG_PUSH_CONSTANTS = 1u << 5,
	// The stage reads buffers that are bound with a dynamic offset.
	AGC_SHADER_STAGE_FLAG_DYNAMIC_DESCRIPTORS = 1u << 6,
	// The stage has no register for each set, but one for a table of them.
	AGC_SHADER_STAGE_FLAG_INDIRECT_SETS = 1u << 7,
	// The stage asks which view is drawn.
	AGC_SHADER_STAGE_FLAG_VIEW_INDEX = 1u << 8,
	// The stage exports its primitives before its vertices.
	AGC_SHADER_STAGE_FLAG_NGG_EARLY_PRIM_EXPORT = 1u << 9,

	// Vertex.
	AGC_SHADER_STAGE_FLAG_VS_NEEDS_DRAW_ID = 1u << 12,
	AGC_SHADER_STAGE_FLAG_VS_NEEDS_INSTANCE_ID = 1u << 13,
	AGC_SHADER_STAGE_FLAG_VS_NEEDS_BASE_INSTANCE = 1u << 14,
	// The stage's code does not fetch its vertex: code of the driver's that
	// runs before it leaves the attribute at location n in the vector
	// registers from 9 + 4n on. A stage that takes nothing of a vertex (it
	// makes its output of the vertex's number alone) has no such code before
	// it, and not this flag.
	AGC_SHADER_STAGE_FLAG_VS_PROLOG = 1u << 15,
	AGC_SHADER_STAGE_FLAG_VS_WRITES_POINT_SIZE = 1u << 16,
	AGC_SHADER_STAGE_FLAG_VS_WRITES_LAYER = 1u << 17,
	AGC_SHADER_STAGE_FLAG_VS_WRITES_VIEWPORT_INDEX = 1u << 18,

	// Pixel.
	AGC_SHADER_STAGE_FLAG_PS_WRITES_Z = 1u << 12,
	AGC_SHADER_STAGE_FLAG_PS_WRITES_STENCIL = 1u << 13,
	AGC_SHADER_STAGE_FLAG_PS_WRITES_SAMPLE_MASK = 1u << 14,
	// The stage writes to pictures or buffers.
	AGC_SHADER_STAGE_FLAG_PS_WRITES_MEMORY = 1u << 15,
	AGC_SHADER_STAGE_FLAG_PS_CAN_DISCARD = 1u << 16,
	AGC_SHADER_STAGE_FLAG_PS_EARLY_FRAGMENT_TEST = 1u << 17,
	// The stage is to run for every sample.
	AGC_SHADER_STAGE_FLAG_PS_SAMPLE_SHADING = 1u << 18,
	// The stage asks where the samples of a pixel are: the driver is to have
	// set them for the number of samples drawn.
	AGC_SHADER_STAGE_FLAG_PS_NEEDS_SAMPLE_POSITIONS = 1u << 19,
	AGC_SHADER_STAGE_FLAG_PS_READS_SAMPLE_MASK_IN = 1u << 20,
	AGC_SHADER_STAGE_FLAG_PS_READS_FRONT_FACE = 1u << 21,
	AGC_SHADER_STAGE_FLAG_PS_READS_LAYER = 1u << 22,

	// Compute.
	AGC_SHADER_STAGE_FLAG_CS_USES_GRID_SIZE = 1u << 12,
	// The stage asks which group it is of along x, y, z: after its user data
	// the GPU gives it a register for each (COMPUTE_PGM_RSRC2 says so).
	AGC_SHADER_STAGE_FLAG_CS_USES_BLOCK_ID_X = 1u << 13,
	AGC_SHADER_STAGE_FLAG_CS_USES_BLOCK_ID_Y = 1u << 14,
	AGC_SHADER_STAGE_FLAG_CS_USES_BLOCK_ID_Z = 1u << 15,
	AGC_SHADER_STAGE_FLAG_CS_USES_LOCAL_INVOCATION_INDEX = 1u << 16,
};

// Where a stage expects one of AGCShaderUserDataID.
struct AGCShaderUserData {
	// The first user data register it is in (0 is the stage's
	// SPI_SHADER_USER_DATA_*_0 or COMPUTE_USER_DATA_0), or AGC_SHADER_NO_SGPR.
	uint8_t sgpr;
	// How many registers it takes.
	uint8_t count;
};

// A stage of a shader. Its code is the bytes from code_offset on.
struct AGCShaderStage {
	// AGC_SHADER_STAGE_MAGIC and AGC_SHADER_VERSION.
	uint32_t magic;
	uint32_t version;
	// Bytes of the record with its code.
	uint32_t size;
	// AGCShaderKind.
	uint32_t kind;
	// AGCShaderStageFlags.
	uint32_t flags;
	// Where the code is, from the start of the record, and its bytes: those
	// the GPU runs (exec_size) and the constants the code reads after them.
	uint32_t code_offset;
	uint32_t code_size;
	uint32_t exec_size;
	// Lanes of a wave of the stage: 64, or 32.
	uint32_t wave_size;

	// The user data registers the stage expects something in: one past the
	// highest that any entry or set names.
	uint32_t user_sgpr_count;
	// By AGCShaderUserDataID.
	AGCShaderUserData user_data[AGC_SHADER_UD_MAX];
	// By set number: the user data register for the address (32 bits) of the
	// set's table of descriptors, or AGC_SHADER_NO_SGPR for a set that the
	// stage does not read or reads through AGC_SHADER_UD_INDIRECT_DESCRIPTORS.
	uint8_t set_sgpr[AGC_SHADER_MAX_SETS];
	// A bit for each set the stage reads.
	uint32_t sets_used_mask;
	// A bit for each 32-bit word of the push constants that the stage reads
	// (64 words: low and high half), see AGC_SHADER_UD_INLINE_PUSH_CONSTANTS.
	uint32_t inline_push_constant_mask[2];

	// The values of SPI_SHADER_PGM_RSRC1_* and _RSRC2_* (COMPUTE_PGM_RSRC1 and
	// _RSRC2 for compute), complete, and of _RSRC3_* but for what is the
	// driver's to choose.
	uint32_t rsrc1;
	uint32_t rsrc2;
	uint32_t rsrc3;
	// The registers those are, and the one for the low half of the code's
	// address, as offsets from the first of the GPU's registers (0xB228 is
	// SPI_SHADER_PGM_RSRC1_GS).
	uint32_t rsrc1_register;
	uint32_t rsrc2_register;
	uint32_t rsrc3_register;
	uint32_t pgm_lo_register;
	// What the code uses: scalar and vector registers, bytes of local memory,
	// and bytes of scratch memory for each wave (no shader of the engine's
	// has needed scratch memory).
	uint32_t num_sgprs;
	uint32_t num_vgprs;
	uint32_t lds_size;
	uint32_t scratch_bytes_per_wave;

	// For a vertex stage, the values of the registers that go with it:
	// SPI_VS_OUT_CONFIG, SPI_SHADER_POS_FORMAT, PA_CL_VS_OUT_CNTL (to which
	// the driver adds the clip planes it enables), VGT_GS_ONCHIP_CNTL,
	// VGT_GS_MAX_VERT_OUT, VGT_GS_INSTANCE_CNT, SPI_SHADER_PGM_RSRC3_GS,
	// SPI_SHADER_PGM_RSRC4_GS, GE_PC_ALLOC, GE_CNTL (to which the driver adds
	// whether a wave is to end with the draw), GE_MAX_OUTPUT_PER_SUBGROUP,
	// GE_NGG_SUBGRP_CNTL, SPI_SHADER_IDX_FORMAT and VGT_PRIMITIVEID_EN.
	uint32_t spi_vs_out_config;
	uint32_t spi_shader_pos_format;
	uint32_t pa_cl_vs_out_cntl;
	uint32_t vgt_gs_onchip_cntl;
	uint32_t vgt_gs_max_vert_out;
	uint32_t vgt_gs_instance_cnt;
	uint32_t spi_shader_pgm_rsrc3_gs;
	uint32_t spi_shader_pgm_rsrc4_gs;
	uint32_t ge_pc_alloc;
	uint32_t ge_cntl;
	uint32_t ge_max_output_per_subgroup;
	uint32_t ge_ngg_subgrp_cntl;
	uint32_t spi_shader_idx_format;
	uint32_t vgt_primitiveid_en;
	// What AGC_SHADER_UD_NGG_LDS_LAYOUT is to be given.
	uint32_t esgs_ring_size;
	// A bit for each location the stage takes a vertex attribute at, the
	// same for each it needs a vertex buffer's descriptor for, and one past
	// the highest location.
	uint32_t vs_input_mask;
	uint32_t vs_vertex_buffer_mask;
	uint32_t vs_attribute_count;
	// The clip and cull distances the stage writes, a bit each.
	uint32_t clip_distance_mask;
	uint32_t cull_distance_mask;
	// How many parameters the stage gives the pixel stage, and where each is
	// among them by what it is (32 + n is the output at location n, the
	// numbers below 32 are Mesa's VARYING_SLOT_*): 0 to 31 is a place, 64 to
	// 67 says it is always (0,0,0,0), (0,0,0,1), (1,1,1,0) or (1,1,1,1), and
	// 255 that it is not written. The pixel stage's ps_input_cntl has been
	// worked out from this, so a driver need not look at it.
	uint32_t param_export_count;
	uint8_t out_param[AGC_SHADER_MAX_OUT_PARAMS];

	// For a pixel stage, the values of DB_SHADER_CONTROL (to which the driver
	// adds what depends on the depth test and the samples), PA_SC_SHADER_CONTROL,
	// SPI_PS_IN_CONTROL (complete: with the number of inputs),
	// SPI_SHADER_Z_FORMAT, SPI_PS_INPUT_ENA, SPI_PS_INPUT_ADDR,
	// SPI_SHADER_COL_FORMAT and CB_SHADER_MASK (for the colours the stage
	// writes, every one as four floats of 32 bits: the driver takes away what
	// the pass has no target for).
	uint32_t db_shader_control;
	uint32_t pa_sc_shader_control;
	uint32_t spi_ps_in_control;
	uint32_t spi_shader_z_format;
	uint32_t spi_ps_input_ena;
	uint32_t spi_ps_input_addr;
	uint32_t spi_shader_col_format;
	uint32_t cb_shader_mask;
	// Four bits for each colour output: the components the stage writes.
	uint32_t colors_written;
	// The values of SPI_PS_INPUT_CNTL_0 and those after it, for this stage
	// drawn with the vertex stage it was compiled with, and how many.
	uint32_t ps_input_count;
	uint32_t ps_input_cntl[AGC_SHADER_MAX_PS_INPUTS];

	// For a compute stage, the size of a group (x, y, z) and the values of
	// COMPUTE_NUM_THREAD_X, _Y, _Z and COMPUTE_RESOURCE_LIMITS.
	uint32_t cs_block_size[3];
	uint32_t compute_num_thread[3];
	uint32_t compute_resource_limits;
};

// AGCShaderLayout::flags.
enum AGCShaderLayoutFlags {
	// The shader was not compiled, see AGC_SHADER_STAGE_FLAG_NOT_COMPILED.
	AGC_SHADER_LAYOUT_FLAG_NOT_COMPILED = 1u << 0,
	// The shader was compiled to draw several views at once: the driver
	// draws once for each with AGC_SHADER_UD_VIEW_INDEX set.
	AGC_SHADER_LAYOUT_FLAG_MULTIVIEW = 1u << 1,
	// The shader has specialization constants, and its code reads them as it
	// runs: the last of the layout's sets is not one of the shader's own. Its
	// only binding is a uniform buffer with a 32-bit word for each constant,
	// that of a constant at four times its id, which the driver gives every
	// pipeline of the shader its own of (a boolean is a word that is not 0).
	// What has to be known when code is compiled (the size of an array) is
	// what the constant is in the shader's source, whatever a pipeline asks.
	AGC_SHADER_LAYOUT_FLAG_CONSTANTS = 1u << 2,
};

// What the stages of a shader share. After it come set_count of AGCShaderSet,
// then binding_count of AGCShaderBinding, those of the first set first.
struct AGCShaderLayout {
	// AGC_SHADER_LAYOUT_MAGIC and AGC_SHADER_VERSION.
	uint32_t magic;
	uint32_t version;
	// Bytes of the record with its sets and bindings.
	uint32_t size;
	// AGCShaderLayoutFlags.
	uint32_t flags;
	uint32_t set_count;
	uint32_t binding_count;
	// Bytes of the push constants, and a bit for each stage that reads them
	// (1 << AGCShaderKind).
	uint32_t push_constant_size;
	uint32_t push_constant_stages;
	// How many buffers are bound with a dynamic offset, in all the sets.
	uint32_t dynamic_count;
	// How many colours the pixel stage was compiled to write.
	uint32_t color_count;
};

// A set of uniforms: a table of descriptors that a stage is given the
// address of.
struct AGCShaderSet {
	// Bytes of the table.
	uint32_t table_size;
	// The set's bindings: the index of its first among the layout's, and how
	// many.
	uint32_t first_binding;
	uint32_t binding_count;
};

// In AGCShaderBinding::dynamic_index: not a buffer with a dynamic offset.
#define AGC_SHADER_NOT_DYNAMIC 0xFFFFFFFFu

// A uniform (or an array of them).
struct AGCShaderBinding {
	// Its number in the set.
	uint32_t binding;
	// What it is, as a VkDescriptorType: 0 sampler, 1 texture with its
	// sampler, 2 texture, 3 storage image, 4 uniform texel buffer, 5 storage
	// texel buffer, 6 uniform buffer, 7 storage buffer, 8 and 9 those with a
	// dynamic offset, 10 input attachment.
	uint32_t type;
	// How many there are (the elements of an array), where in the table the
	// first one's descriptor is and how many bytes further each next one's.
	// RADV's descriptors are the GPU's own: 16 bytes for a buffer, 32 for a
	// storage image, 64 for a texture (its 32, then 32 for what a compressed
	// multisampled one needs), 16 for a sampler, and for a texture with its
	// sampler 96: the texture's 64, and the sampler's 16 from byte 80.
	uint32_t count;
	uint32_t offset;
	uint32_t stride;
	// A bit for each stage that reads it (1 << AGCShaderKind).
	uint32_t stages;
	// For a buffer with a dynamic offset, which has no place in the table:
	// its place among those of the shader (AGC_SHADER_UD_DYNAMIC_DESCRIPTORS),
	// else AGC_SHADER_NOT_DYNAMIC.
	uint32_t dynamic_index;
};

// (No compiler is to lay these out otherwise.)
static_assert(sizeof(AGCShaderUserData) == 2 && sizeof(AGCShaderStage) == 536, "AGCShaderStage is not laid out as it is written");
static_assert(sizeof(AGCShaderLayout) == 40 && sizeof(AGCShaderSet) == 12 && sizeof(AGCShaderBinding) == 28, "AGCShaderLayout is not laid out as it is written");

// The stage in p_size bytes at p_bytes (which are to be aligned as a uint32_t
// is), or nullptr if they are not a stage of this version that is all there.
static inline const AGCShaderStage *agc_shader_stage_read(const uint8_t *p_bytes, uint64_t p_size) {
	if (p_bytes == nullptr || p_size < sizeof(AGCShaderStage)) {
		return nullptr;
	}
	const AGCShaderStage *stage = (const AGCShaderStage *)p_bytes;
	if (stage->magic != AGC_SHADER_STAGE_MAGIC || stage->version != AGC_SHADER_VERSION || stage->size > p_size) {
		return nullptr;
	}
	if (stage->code_offset < sizeof(AGCShaderStage) || stage->code_offset > stage->size || stage->code_size > stage->size - stage->code_offset || stage->exec_size > stage->code_size) {
		return nullptr;
	}
	if (stage->kind != AGC_SHADER_KIND_VERTEX && stage->kind != AGC_SHADER_KIND_PIXEL && stage->kind != AGC_SHADER_KIND_COMPUTE) {
		return nullptr;
	}
	if (stage->ps_input_count > AGC_SHADER_MAX_PS_INPUTS) {
		return nullptr;
	}
	return stage;
}

// Whether a stage holds code that the GPU can run.
static inline bool agc_shader_stage_is_compiled(const AGCShaderStage *p_stage) {
	return (p_stage->flags & AGC_SHADER_STAGE_FLAG_NOT_COMPILED) == 0;
}

// The code of a stage (AGCShaderStage::code_size bytes).
static inline const uint8_t *agc_shader_stage_code(const AGCShaderStage *p_stage) {
	return (const uint8_t *)p_stage + p_stage->code_offset;
}

// The user data register a stage expects p_id in (and in r_count how many it
// takes), or -1 if it does not expect it.
static inline int agc_shader_stage_user_data(const AGCShaderStage *p_stage, uint32_t p_id, uint32_t *r_count = nullptr) {
	if (p_id >= AGC_SHADER_UD_MAX || p_stage->user_data[p_id].sgpr == AGC_SHADER_NO_SGPR || p_stage->user_data[p_id].count == 0) {
		return -1;
	}
	if (r_count != nullptr) {
		*r_count = p_stage->user_data[p_id].count;
	}
	return p_stage->user_data[p_id].sgpr;
}

// The user data register a stage expects the address of a set in, or -1.
static inline int agc_shader_stage_set_register(const AGCShaderStage *p_stage, uint32_t p_set) {
	if (p_set >= AGC_SHADER_MAX_SETS || p_stage->set_sgpr[p_set] == AGC_SHADER_NO_SGPR) {
		return -1;
	}
	return p_stage->set_sgpr[p_set];
}

// The layout in p_size bytes at p_bytes (aligned as a uint32_t is), or
// nullptr if they are not a layout of this version that is all there.
static inline const AGCShaderLayout *agc_shader_layout_read(const uint8_t *p_bytes, uint64_t p_size) {
	if (p_bytes == nullptr || p_size < sizeof(AGCShaderLayout)) {
		return nullptr;
	}
	const AGCShaderLayout *layout = (const AGCShaderLayout *)p_bytes;
	if (layout->magic != AGC_SHADER_LAYOUT_MAGIC || layout->version != AGC_SHADER_VERSION || layout->size > p_size) {
		return nullptr;
	}
	if (layout->set_count > AGC_SHADER_MAX_SETS || layout->binding_count > 0xFFFFu) {
		return nullptr;
	}
	if (layout->size < sizeof(AGCShaderLayout) + layout->set_count * sizeof(AGCShaderSet) + layout->binding_count * sizeof(AGCShaderBinding)) {
		return nullptr;
	}
	const AGCShaderSet *sets = (const AGCShaderSet *)(layout + 1);
	for (uint32_t i = 0; i < layout->set_count; i++) {
		if (sets[i].first_binding > layout->binding_count || sets[i].binding_count > layout->binding_count - sets[i].first_binding) {
			return nullptr;
		}
	}
	return layout;
}

static inline bool agc_shader_layout_is_compiled(const AGCShaderLayout *p_layout) {
	return (p_layout->flags & AGC_SHADER_LAYOUT_FLAG_NOT_COMPILED) == 0;
}

// A set of a layout, or nullptr if it has no such set.
static inline const AGCShaderSet *agc_shader_layout_set(const AGCShaderLayout *p_layout, uint32_t p_set) {
	if (p_set >= p_layout->set_count) {
		return nullptr;
	}
	return (const AGCShaderSet *)(p_layout + 1) + p_set;
}

// The bindings of a set of a layout (AGCShaderSet::binding_count of them).
static inline const AGCShaderBinding *agc_shader_layout_bindings(const AGCShaderLayout *p_layout, const AGCShaderSet *p_set) {
	const AGCShaderBinding *bindings = (const AGCShaderBinding *)((const AGCShaderSet *)(p_layout + 1) + p_layout->set_count);
	return bindings + p_set->first_binding;
}

// The binding with a number in a set of a layout, or nullptr.
static inline const AGCShaderBinding *agc_shader_layout_find(const AGCShaderLayout *p_layout, uint32_t p_set, uint32_t p_binding) {
	const AGCShaderSet *set = agc_shader_layout_set(p_layout, p_set);
	if (set == nullptr) {
		return nullptr;
	}
	const AGCShaderBinding *bindings = agc_shader_layout_bindings(p_layout, set);
	for (uint32_t i = 0; i < set->binding_count; i++) {
		if (bindings[i].binding == p_binding) {
			return &bindings[i];
		}
	}
	return nullptr;
}
