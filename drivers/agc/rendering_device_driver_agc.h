/**************************************************************************/
/*  rendering_device_driver_agc.h                                         */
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

#include "agc.h"
#include "pm4.h"
#include "rendering_shader_container_agc.h"

#include "core/os/mutex.h"
#include "core/templates/safe_refcount.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "servers/rendering/rendering_device_driver.h"

class RenderingContextDriverAGC;

// The RenderingDevice's driver for the PlayStation 5's own graphics library
// ("AGC"). The GPU is one of AMD's and is given its commands as words that the
// driver writes itself (pm4.h), into memory that the program and the GPU
// share: there are no objects of the system's behind a buffer or a texture,
// only memory and what the driver remembers of it.
//
// Shaders are the GPU's machine code, compiled when a project is exported
// (agc_shader.h), and expect what Mesa's driver for AMD's GPUs gives a shader:
// the tables of descriptors, the registers and the commands of a draw are
// made here as that driver makes them.
//
// It draws to colour and depth targets of one sample, runs compute shaders,
// and has the GPU copy and fill memory in the order of its other commands.
// More samples than one and queries are not there yet: each says what it is
// to do beside "TODO(agc)".
class RenderingDeviceDriverAGC : public RenderingDeviceDriver {
	GDSOFTCLASS(RenderingDeviceDriverAGC, RenderingDeviceDriver);

	RenderingContextDriverAGC *context_driver = nullptr;
#ifdef PS5_EMULATOR_ENABLED
	RenderingShaderContainerFormatAGC shader_container_format = RenderingShaderContainerFormatAGC(true);
#else
	RenderingShaderContainerFormatAGC shader_container_format;
#endif
	Capabilities capabilities;
	MultiviewCapabilities multiview_capabilities;
	FragmentShadingRateCapabilities fragment_shading_rate_capabilities;
	FragmentDensityMapCapabilities fragment_density_map_capabilities;

	// The screen, once it has been opened.
	int video = -1;
	// (how many frames the engine has in flight: a buffer that is written
	// every frame has memory for each.)
	uint32_t frame_count = 1;

	/****************/
	/**** MEMORY ****/
	/****************/

	// The memory that the GPU reads: one region, mapped when the driver starts,
	// that everything the GPU is to see is given a part of.
	struct Memory {
		// (parts are a multiple of this many bytes and start on one, which is
		// what the GPU wants of a shader's code and of a picture.)
		static constexpr uint64_t GRANULARITY = 256;

		struct Range {
			uint64_t offset = 0;
			uint64_t bytes = 0;
		};

		uint8_t *base = nullptr;
		uint64_t bytes = 0;
		uint64_t used = 0;
		// What is not in use, in order of where it is, with no two beside each other.
		LocalVector<Range> unused;
		Mutex mutex;
	};
	Memory memory;

	// _memory_allocate is memory of at least p_bytes that starts on a multiple
	// of p_alignment (a power of two), or nullptr; r_bytes is how much it is,
	// which is what _memory_free is given back with it.
	uint8_t *_memory_allocate(uint64_t p_bytes, uint64_t p_alignment, uint64_t *r_bytes);
	void _memory_free(uint8_t *p_memory, uint64_t p_bytes);

	struct BufferInfo {
		uint8_t *memory = nullptr;
		uint64_t bytes = 0; // Of the memory.
		uint64_t size = 0; // As asked for.
		BitField<BufferUsageBits> usage = {};
		DataFormat texel_format = DATA_FORMAT_MAX;
		// A buffer that is written every frame (BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT)
		// is this many buffers one after another, frame_bytes apart, and frame is
		// the one that was last given out to be written.
		uint32_t frames = 1;
		uint32_t frame = 0;
		uint64_t frame_bytes = 0;
	};

	// Memory for what a command buffer's commands point to (tables of
	// descriptors, push constants), which lasts as long as its stream does: it
	// is given out from pages, one piece after another.
	struct Transient {
		static constexpr uint64_t PAGE_BYTES = 65536;

		struct Page {
			uint8_t *memory = nullptr;
			uint64_t bytes = 0;
		};
		LocalVector<Page> pages;
		uint64_t used = 0; // Of the last page.
	};

	/*****************/
	/**** TEXTURE ****/
	/*****************/

	// One level of detail of one layer of a texture.
	struct TextureLevel {
		uint64_t offset = 0; // From the start of its layer.
		uint64_t bytes = 0;
		uint32_t row_pitch = 0; // Bytes from a row (of texels, or of blocks of them) to the next.
		uint32_t rows = 0;
		uint32_t width = 0;
		uint32_t height = 0;
		uint32_t depth = 0;
	};

	struct TextureInfo {
		// What it was created with (its size and layers are those of the whole
		// texture, also for a part of one).
		TextureFormat format;
		TextureView view;
		// Where its texels are, and how much memory was allocated for them: 0
		// for a texture whose memory is another's (a view of a texture, or one
		// of the screen's pictures).
		uint8_t *memory = nullptr;
		uint64_t bytes = 0;
		// Layers (and the slices of a 3D texture, which is laid out as that many
		// layers) are one after another, layer_bytes apart, each with its levels.
		uint64_t layer_bytes = 0;
		LocalVector<TextureLevel> levels;
		PM4TileMode tile_mode = PM4_TILE_LINEAR;
		// A texture that depth is tested against may have a stencil, which is
		// in memory of its own after the depth of all the layers: where that
		// starts, and how far the stencil of a layer is from the next one's.
		uint64_t stencil_offset = 0;
		uint64_t stencil_layer_bytes = 0;
		// The part of the texture that this is.
		uint32_t base_layer = 0;
		uint32_t layers = 1;
		uint32_t base_mipmap = 0;
		uint32_t mipmaps = 1;
	};

	// Where the rows of a level of a layer (or of a slice of a 3D texture) are.
	static uint8_t *_texture_rows(const TextureInfo *p_texture, uint32_t p_level, uint32_t p_layer, uint32_t p_slice);
	// What a format's rows are made of: texels, or blocks of them.
	struct FormatUnits {
		uint32_t width = 1;
		uint32_t height = 1;
		uint32_t bytes = 1;
	};
	FormatUnits _format_units(DataFormat p_format) const;
	// Works out where the levels of a texture are from its format.
	void _texture_layout(TextureInfo *p_texture) const;

	// The eight words that a shader is given for the part of a texture that
	// p_texture is: its descriptor, as a shader samples it or (p_storage) writes
	// to it.
	void _texture_descriptor(const TextureInfo *p_texture, bool p_storage, uint32_t *r_words) const;

	struct SamplerInfo {
		SamplerState state;
		// (what a shader is given for it.)
		uint32_t words[4] = {};
	};

	struct VertexFormatInfo {
		LocalVector<VertexAttribute> attributes;
		VertexAttributeBindingsMap bindings;
	};

	/****************/
	/**** SHADER ****/
	/****************/

	// A stage of a shader: what was compiled of it (agc_shader.h), and its code
	// where the GPU reads it.
	struct StageInfo {
		bool present = false;
		AGCShaderStage record = {};
		uint8_t *code = nullptr;
		uint64_t code_bytes = 0;
		uint64_t code_allocated = 0;
		// What the system was told of the code, for a stage that is run as it
		// is (a vertex stage that takes a vertex is not: see VertexProgram).
		agc_shader *system = nullptr;
	};

	// A vertex stage with the code before it that fetches a vertex's
	// attributes, for vertex formats that have the same attributes at the same
	// rates.
	struct VertexProgram {
		uint8_t *code = nullptr;
		uint64_t code_bytes = 0;
		agc_shader system;
		// (how many vector and scalar registers the whole of it uses.)
		uint32_t vector_registers = 0;
		uint32_t scalar_registers = 0;
	};

	struct ShaderInfo {
		String name;
		// The shader's specialization constants: the number of each and the
		// value it has unless a pipeline asks for another.
		LocalVector<Pair<uint32_t, uint32_t>> specialization;
		// The set that the code reads their values from as it runs (see
		// AGC_SHADER_LAYOUT_FLAG_CONSTANTS), or AGC_SHADER_MAX_SETS.
		uint32_t constants_set = AGC_SHADER_MAX_SETS;
		Vector<uint8_t> layout_bytes;
		const AGCShaderLayout *layout = nullptr;
		StageInfo vertex;
		StageInfo pixel;
		StageInfo compute;
		// By which attributes are fetched (a bit each) and which of them once
		// for an instance (a bit each, 32 further up).
		HashMap<uint64_t, VertexProgram *> vertex_programs;
		Mutex mutex;
	};

	// The registers that a stage's code is given what the driver has for it in
	// (its "user data"): r_register is the first of them.
	bool _stage_registers(const StageInfo &p_stage, uint32_t &r_register) const;
	// Copies a stage's code to where the GPU reads it and tells the system of it.
	bool _stage_create(StageInfo &r_stage, const PackedByteArray &p_record);
	// The vertex stage of p_shader for vertices with the attributes of
	// p_fetched, of which those of p_instanced are fetched once for an instance.
	VertexProgram *_vertex_program(ShaderInfo *p_shader, uint32_t p_fetched, uint32_t p_instanced);

	// A uniform set: its table of descriptors, where the GPU reads it, and the
	// buffers of it that are not in the table because where they are changes
	// with the frame.
	struct UniformSetInfo {
		uint8_t *table = nullptr;
		uint64_t table_bytes = 0;
		uint32_t set = 0;

		struct Dynamic {
			const BufferInfo *buffer = nullptr;
			// (its place among those of all the shader's sets.)
			uint32_t index = 0;
		};
		LocalVector<Dynamic> dynamics;
#ifdef PS5_EMULATOR_ENABLED
		// (one with a texture that an emulator cannot give a compute shader:
		// see emulator_lacks_storage_format.)
		bool emulator_lacks = false;
#endif
	};

	/******************/
	/**** PIPELINE ****/
	/******************/

	struct PipelineInfo {
		ShaderInfo *shader = nullptr;
		VertexProgram *vertex_program = nullptr;
		// The commands that make the pipeline what draws: its shaders and its
		// registers.
		LocalVector<uint32_t> commands;

		// An attribute that the vertex stage is given: where it is in which of
		// the vertex buffers, and what the GPU is to make of it.
		struct Attribute {
			uint32_t location = 0;
			uint32_t binding = 0;
			uint32_t offset = 0;
			uint32_t stride = 0;
			uint32_t bytes = 0;
			// (the fourth word of its descriptor, less what depends on the buffer.)
			uint32_t format_word = 0;
		};
		LocalVector<Attribute> attributes;
		// (the table of the attributes' descriptors has this many.)
		uint32_t attribute_slots = 0;

		// The table of the set that the code reads the values of the shader's
		// specialization constants from, with the values after it.
		uint8_t *constants = nullptr;
		uint64_t constants_bytes = 0;
	};

	// Makes what a pipeline's code reads the values of its shader's
	// specialization constants from, with the values that the pipeline asks for.
	bool _pipeline_constants(PipelineInfo *p_pipeline, VectorView<PipelineSpecializationConstant> p_specialization_constants);

	/*************************/
	/**** COMMAND BUFFERS ****/
	/*************************/

	struct RenderPassInfo {
		LocalVector<Attachment> attachments;
		LocalVector<Subpass> subpasses;
		uint32_t view_count = 1;
	};

	struct FramebufferInfo {
		LocalVector<TextureInfo *> attachments;
		uint32_t width = 0;
		uint32_t height = 0;
	};

	struct CommandBufferInfo;

	struct CommandPoolInfo {
		CommandBufferType type = COMMAND_BUFFER_TYPE_PRIMARY;
		LocalVector<CommandBufferInfo *> buffers;
	};

	// A piece of memory that the GPU is to copy to or fill, when it gets to
	// the command.
	struct MemoryWrite {
		uint64_t destination = 0;
		// Where it is copied from, or (p_fill) the word it is filled with.
		uint64_t source = 0;
		uint64_t bytes = 0;
		bool fill = false;
	};

	struct CommandBufferInfo {
		static constexpr uint32_t MAX_VERTEX_BUFFERS = 32;
		static constexpr uint32_t MAX_PUSH_CONSTANT_WORDS = 64;
		static constexpr uint32_t MAX_DYNAMIC_BUFFERS = 16;

		RenderingDeviceDriverAGC *driver = nullptr;
		CommandPoolInfo *pool = nullptr;
		PM4Stream stream;
		Transient transient;
		// (where there is no GPU, the copies and fills of the stream: see
		// command_queue_execute_and_present.)
		LocalVector<MemoryWrite> writes;

		// What is bound, which a draw gives the GPU what has changed of (the
		// registers a stage looks in are its own, so another pipeline has all of
		// it given again).
		const PipelineInfo *pipeline = nullptr;
		bool pipeline_changed = false;

		struct BoundSet {
			const UniformSetInfo *set = nullptr;
			// (which of its frames' memory each of its dynamic buffers is at.)
			uint8_t dynamic_frames[MAX_DYNAMIC_BUFFERS] = {};
		};
		BoundSet sets[AGC_SHADER_MAX_SETS];
		bool sets_changed = false;

		uint32_t push_constants[MAX_PUSH_CONSTANT_WORDS] = {};
		bool push_constants_changed = false;

		// The same of what computes, which has registers of its own.
		const PipelineInfo *compute_pipeline = nullptr;
		bool compute_pipeline_changed = false;
		BoundSet compute_sets[AGC_SHADER_MAX_SETS];
		bool compute_sets_changed = false;
		bool compute_push_constants_changed = false;

		struct BoundVertexBuffer {
			const BufferInfo *buffer = nullptr;
			uint64_t offset = 0;
			// (where the memory of the frame that it is bound for starts.)
			uint64_t frame_offset = 0;
		};
		BoundVertexBuffer vertex_buffers[MAX_VERTEX_BUFFERS];
		uint32_t vertex_buffer_count = 0;
		bool vertex_buffers_changed = false;

		const BufferInfo *index_buffer = nullptr;
		uint64_t index_offset = 0;
		IndexBufferFormat index_format = INDEX_BUFFER_FORMAT_UINT16;

		// (what the pass was last given, which a clear in the pass puts back.)
		Rect2i viewport;
		Rect2i scissor;
		bool viewport_set = false;
		bool scissor_set = false;
		// Whether the GPU was given the stream's words, which it may yet read.
		bool submitted = false;
		// What the GPU is to be done with before a command that follows may
		// read what earlier commands wrote (of SyncBits): see _write_sync.
		uint32_t sync = 0;
		// The render pass that is being recorded.
		const RenderPassInfo *render_pass = nullptr;
		const FramebufferInfo *framebuffer = nullptr;
		uint32_t subpass = 0;
		Rect2i render_area;
	};

	// What a command leaves the GPU yet to do, which is to be done before
	// another command (or the program) reads what it wrote.
	enum SyncBits {
		// Colour and depth targets were drawn to: the GPU holds back some of
		// what it draws.
		SYNC_COLOR = 1 << 0,
		SYNC_DEPTH = 1 << 1,
		// Compute shaders were started.
		SYNC_COMPUTE = 1 << 2,
		// Memory that shaders read was written: what their caches have of it
		// is old.
		SYNC_READERS = 1 << 3,
		// The program is to read what the GPU wrote: it is to be in memory.
		SYNC_MEMORY = 1 << 4,
	};

	// Words that the GPU writes to as it gets through its commands: how many
	// submissions it has got to the end of (see fence_wait), and the number
	// of the last flush of its targets that is done (see _write_sync).
	enum {
		LABEL_SUBMITTED,
		LABEL_FLUSHED,
		LABEL_MAX,
	};
	uint32_t *labels = nullptr;
	uint64_t labels_bytes = 0;
	// (the numbers that were last given out for each.)
	uint32_t submissions = 0;
	SafeNumeric<uint32_t> flushes;
	Mutex submit_mutex;

	struct FenceInfo {
		// The submission that the fence was given with: it has been run when
		// the GPU has written this number or a later one to its label.
		uint32_t submission = 0;
	};

	// Writes the commands that have the GPU done with what the command
	// buffer's earlier commands left it to do (CommandBufferInfo::sync).
	void _write_sync(CommandBufferInfo *p_command_buffer);

	// Writes the commands that do p_writes, in their order, after what the
	// GPU had yet to do and before anything that follows.
	void _write_memory(CommandBufferInfo *p_command_buffer, const LocalVector<MemoryWrite> &p_writes);
	// Adds to r_writes the copy of p_rows rows of p_row_bytes from p_source
	// to p_destination, which have their rows this far apart. p_whole says
	// that nothing is between the rows but what is no texel's, in both.
	static void _copy_rows(LocalVector<MemoryWrite> &r_writes, const uint8_t *p_destination, uint64_t p_destination_pitch, const uint8_t *p_source, uint64_t p_source_pitch, uint64_t p_row_bytes, uint32_t p_rows, bool p_whole);

	// The memory of a stream that the GPU was given, which is kept until the
	// GPU has surely read it.
	struct RetiredStream {
		uint8_t *memory = nullptr;
		uint64_t bytes = 0;
		// (the segment it was last given in, and the last submission that
		// there had been then: the GPU has read it when it has got past both.)
		uint64_t segment = 0;
		uint32_t submission = 0;
	};
	LocalVector<RetiredStream> retired_streams;
	Mutex retired_mutex;
	// (segments are the engine's frames: a stream is kept for this many.)
	uint64_t segment = 0;
	uint64_t retired_segments = 4;

	// (a stream's words are of the GPU's memory: these are how a PM4Stream
	// has its memory, of the driver that is its user.)
	static uint32_t *_stream_allocate(void *p_user, uint32_t p_words, uint32_t *r_words);
	static void _stream_free(void *p_user, uint32_t *p_memory, uint32_t p_words);
	// Keeps the memory of a stream that the GPU was given until it has been read.
	void _stream_retire(PM4Stream &p_stream);
	// Readies a command buffer for new commands.
	void _command_buffer_reset(CommandBufferInfo *p_command_buffer);
	// p_bytes of memory that the GPU reads, on a multiple of p_alignment (a
	// power of two, 256 at most), that lasts until the command buffer is reset
	// and its commands have been read: nullptr when there is none.
	uint8_t *_transient_allocate(CommandBufferInfo *p_command_buffer, uint64_t p_bytes, uint64_t p_alignment);
	// Gives each of p_count stages (nullptr for one that is not there) the
	// tables of the sets in p_sets that it reads, in the registers that start
	// at p_registers for it, and its words of the push constants: false when
	// there was no memory for what they are given.
	bool _write_sets(CommandBufferInfo *p_command_buffer, const PipelineInfo *p_pipeline, const StageInfo *const *p_stages, const uint32_t *p_registers, uint32_t p_count, const CommandBufferInfo::BoundSet *p_sets);
	bool _write_push_constants(CommandBufferInfo *p_command_buffer, const PipelineInfo *p_pipeline, const StageInfo *const *p_stages, const uint32_t *p_registers, uint32_t p_count);
	// Gives the GPU what has changed of what is bound, before a draw: false
	// when there is nothing to draw with.
	bool _write_bindings(CommandBufferInfo *p_command_buffer, uint32_t p_base_vertex, uint32_t p_first_instance);
	// The same before the compute shader is run, and r_initiator is what the
	// packet that runs it ends with.
	bool _write_compute_bindings(CommandBufferInfo *p_command_buffer, uint32_t &r_initiator);

	/********************/
	/**** SWAP CHAIN ****/
	/********************/

	// What the screen shows: its pictures, which it is told of once, so they
	// are the driver's and outlive a swap chain.
	struct Screen {
		// (the screen shows one picture while the next is drawn.)
		static constexpr uint32_t PICTURES = 2;

		uint32_t width = 0;
		uint32_t height = 0;
		// The memory of all the pictures, which are one after another in it.
		uint8_t *memory = nullptr;
		uint64_t bytes = 0;
		uint64_t picture_bytes = 0;
	};
	Screen screen;

	struct SwapChainInfo {
		RenderingContextDriver::SurfaceID surface = 0;
		// The screen's pictures as what is drawn to (once it has been resized).
		bool ready = false;
		TextureInfo textures[Screen::PICTURES];
		FramebufferInfo framebuffers[Screen::PICTURES];
		RenderPassInfo render_pass;
		// The picture that is being drawn, and how many have been shown.
		uint32_t picture = 0;
		uint64_t flips = 0;
		// Whether the GPU was given a flip that has not been waited for.
		bool flip_given = false;
		// (the commands of a flip, when there are no others to put it after.)
		PM4Stream flip_stream;
	};

	// Writes the commands that show the picture that was drawn.
	void _write_flip(PM4Stream &p_stream, SwapChainInfo *p_swap_chain);

	/*******************/
	/**** RENDERING ****/
	/*******************/

	// The shaders that a clear is drawn with: one vertex shader that makes a
	// triangle of the numbers of its three vertices, and a pixel shader for
	// each colour, which has the colour in its code.
	struct ClearColor {
		uint32_t bits[4] = {};

		bool operator==(const ClearColor &p_other) const {
			return memcmp(bits, p_other.bits, sizeof(bits)) == 0;
		}
	};

	struct ClearColorHasher {
		static uint32_t hash(const ClearColor &p_color) {
			return hash_murmur3_buffer(p_color.bits, sizeof(p_color.bits));
		}
	};

	struct ClearShader {
		agc_shader shader;
		uint8_t *code = nullptr;
		uint64_t code_bytes = 0;
	};

	agc_shader clear_vertex_shader;
	bool clear_vertex_shader_created = false;
	// (the system is told of one shader at a time.)
	Mutex system_shaders_mutex;
	HashMap<ClearColor, ClearShader *, ClearColorHasher> clear_pixel_shaders;
	Mutex clear_mutex;

	const agc_shader *_clear_pixel_shader(const Color &p_color);

	// Writes the registers of colour target p_slot for a level of a layer of
	// p_texture, and is false when the GPU cannot draw to its format.
	bool _write_color_target(PM4Stream &p_stream, uint32_t p_slot, const TextureInfo *p_texture) const;
	// Writes the registers of the depth target for the layers of p_texture, or
	// for there being none (nullptr), and is false when the GPU cannot test
	// depth against the texture.
	bool _write_depth_target(PM4Stream &p_stream, const TextureInfo *p_texture) const;
	// Draws a depth, a stencil or both over p_rect of a depth target.
	void _write_depth_clear(PM4Stream &p_stream, const TextureInfo *p_texture, bool p_clear_depth, float p_depth, bool p_clear_stencil, uint32_t p_stencil, const Rect2i &p_rect);
	void _write_viewport(PM4Stream &p_stream, const Rect2i &p_rect) const;
	void _write_scissor(PM4Stream &p_stream, const Rect2i &p_rect) const;
	// Draws p_color over p_rect of a colour target.
	void _write_clear(PM4Stream &p_stream, const TextureInfo *p_texture, const Color &p_color, const Rect2i &p_rect);
	// The registers that a pipeline sets as they are when none has: what a
	// clear is drawn with.
	void _write_default_state(PM4Stream &p_stream) const;
	// Makes the colour targets of the command buffer's subpass what is drawn to.
	void _write_subpass(CommandBufferInfo *p_command_buffer);

	// (ids of what there is nothing behind yet are of these.)
	struct Placeholder {
		uint32_t unused = 0;
	};

public:
	virtual Error initialize(uint32_t p_device_index, uint32_t p_frame_count) override final;
	virtual BufferID buffer_create(uint64_t p_size, BitField<BufferUsageBits> p_usage, MemoryAllocationType p_allocation_type, uint64_t p_frames_drawn) override final;
	virtual bool buffer_set_texel_format(BufferID p_buffer, DataFormat p_format) override final;
	virtual void buffer_free(BufferID p_buffer) override final;
	virtual uint64_t buffer_get_allocation_size(BufferID p_buffer) override final;
	virtual uint8_t *buffer_map(BufferID p_buffer) override final;
	virtual void buffer_unmap(BufferID p_buffer) override final;
	virtual uint8_t *buffer_persistent_map_advance(BufferID p_buffer, uint64_t p_frames_drawn) override final;
	virtual uint64_t buffer_get_dynamic_offsets(Span<BufferID> p_buffers) override final;
	virtual uint64_t buffer_get_device_address(BufferID p_buffer) override final;
	virtual TextureID texture_create(const TextureFormat &p_format, const TextureView &p_view) override final;
	virtual TextureSamples texture_get_nearest_supported_samples(const TextureFormat &p_format) override final;
	virtual TextureID texture_create_from_extension(uint64_t p_native_texture, TextureType p_type, DataFormat p_format, uint32_t p_array_layers, bool p_depth_stencil, uint32_t p_mipmaps) override final;
	virtual TextureID texture_create_shared(TextureID p_original_texture, const TextureView &p_view) override final;
	virtual TextureID texture_create_shared_from_slice(TextureID p_original_texture, const TextureView &p_view, TextureSliceType p_slice_type, uint32_t p_layer, uint32_t p_layers, uint32_t p_mipmap, uint32_t p_mipmaps) override final;
	virtual void texture_free(TextureID p_texture) override final;
	virtual uint64_t texture_get_allocation_size(TextureID p_texture) override final;
	virtual void texture_get_copyable_layout(TextureID p_texture, const TextureSubresource &p_subresource, TextureCopyableLayout *r_layout) override final;
	virtual Vector<uint8_t> texture_get_data(TextureID p_texture, uint32_t p_layer) override final;
	virtual BitField<TextureUsageBits> texture_get_usages_supported_by_format(DataFormat p_format, bool p_cpu_readable) override final;
	virtual bool texture_can_make_shared_with_format(TextureID p_texture, DataFormat p_format, bool &r_raw_reinterpretation) override final;
	virtual SamplerID sampler_create(const SamplerState &p_state) override final;
	virtual void sampler_free(SamplerID p_sampler) override final;
	virtual bool sampler_is_format_supported_for_filter(DataFormat p_format, SamplerFilter p_filter) override final;
	virtual VertexFormatID vertex_format_create(Span<VertexAttribute> p_vertex_attribs, const VertexAttributeBindingsMap &p_vertex_bindings) override final;
	virtual void vertex_format_free(VertexFormatID p_vertex_format) override final;
	virtual void command_pipeline_barrier(CommandBufferID p_cmd_buffer, BitField<PipelineStageBits> p_src_stages, BitField<PipelineStageBits> p_dst_stages, VectorView<MemoryAccessBarrier> p_memory_barriers, VectorView<BufferBarrier> p_buffer_barriers, VectorView<TextureBarrier> p_texture_barriers, VectorView<AccelerationStructureBarrier> p_acceleration_structure_barriers) override final;
	virtual FenceID fence_create() override final;
	virtual Error fence_wait(FenceID p_fence) override final;
	virtual void fence_free(FenceID p_fence) override final;
	virtual SemaphoreID semaphore_create() override final;
	virtual void semaphore_free(SemaphoreID p_semaphore) override final;
	virtual CommandQueueFamilyID command_queue_family_get(BitField<CommandQueueFamilyBits> p_cmd_queue_family_bits, RenderingContextDriver::SurfaceID p_surface = 0) override final;
	virtual CommandQueueID command_queue_create(CommandQueueFamilyID p_cmd_queue_family, bool p_identify_as_main_queue = false) override final;
	virtual Error command_queue_execute_and_present(CommandQueueID p_cmd_queue, VectorView<SemaphoreID> p_wait_semaphores, VectorView<CommandBufferID> p_cmd_buffers, VectorView<SemaphoreID> p_cmd_semaphores, FenceID p_cmd_fence, VectorView<SwapChainID> p_swap_chains) override final;
	virtual void command_queue_free(CommandQueueID p_cmd_queue) override final;
	virtual CommandPoolID command_pool_create(CommandQueueFamilyID p_cmd_queue_family, CommandBufferType p_cmd_buffer_type) override final;
	virtual bool command_pool_reset(CommandPoolID p_cmd_pool) override final;
	virtual void command_pool_free(CommandPoolID p_cmd_pool) override final;
	virtual CommandBufferID command_buffer_create(CommandPoolID p_cmd_pool) override final;
	virtual bool command_buffer_begin(CommandBufferID p_cmd_buffer) override final;
	virtual bool command_buffer_begin_secondary(CommandBufferID p_cmd_buffer, RenderPassID p_render_pass, uint32_t p_subpass, FramebufferID p_framebuffer) override final;
	virtual void command_buffer_end(CommandBufferID p_cmd_buffer) override final;
	virtual void command_buffer_execute_secondary(CommandBufferID p_cmd_buffer, VectorView<CommandBufferID> p_secondary_cmd_buffers) override final;
	virtual SwapChainID swap_chain_create(RenderingContextDriver::SurfaceID p_surface) override final;
	virtual Error swap_chain_resize(CommandQueueID p_cmd_queue, SwapChainID p_swap_chain, uint32_t p_desired_framebuffer_count) override final;
	virtual FramebufferID swap_chain_acquire_framebuffer(CommandQueueID p_cmd_queue, SwapChainID p_swap_chain, bool &r_resize_required) override final;
	virtual RenderPassID swap_chain_get_render_pass(SwapChainID p_swap_chain) override final;
	virtual DataFormat swap_chain_get_format(SwapChainID p_swap_chain) override final;
	virtual ColorSpace swap_chain_get_color_space(SwapChainID p_swap_chain) override final;
	virtual bool swap_chain_get_hdr_output_supported(SwapChainID p_swap_chain) override final;
	virtual void swap_chain_free(SwapChainID p_swap_chain) override final;
	virtual FramebufferID framebuffer_create(RenderPassID p_render_pass, VectorView<TextureID> p_attachments, uint32_t p_width, uint32_t p_height) override final;
	virtual void framebuffer_free(FramebufferID p_framebuffer) override final;
	virtual ShaderID shader_create_from_container(const Ref<RenderingShaderContainer> &p_shader_container, const Vector<ImmutableSampler> &p_immutable_samplers) override final;
	virtual void shader_free(ShaderID p_shader) override final;
	virtual void shader_destroy_modules(ShaderID p_shader) override final;
	virtual UniformSetID uniform_set_create(VectorView<BoundUniform> p_uniforms, ShaderID p_shader, uint32_t p_set_index, int p_linear_pool_index) override final;
	virtual void uniform_set_free(UniformSetID p_uniform_set) override final;
	virtual uint32_t uniform_sets_get_dynamic_offsets(VectorView<UniformSetID> p_uniform_sets, ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count) const override final;
	virtual void command_uniform_set_prepare_for_use(CommandBufferID p_cmd_buffer, UniformSetID p_uniform_set, ShaderID p_shader, uint32_t p_set_index) override final;
	virtual void command_clear_buffer(CommandBufferID p_cmd_buffer, BufferID p_buffer, uint64_t p_offset, uint64_t p_size) override final;
	virtual void command_copy_buffer(CommandBufferID p_cmd_buffer, BufferID p_src_buffer, BufferID p_dst_buffer, VectorView<BufferCopyRegion> p_regions) override final;
	virtual void command_copy_texture(CommandBufferID p_cmd_buffer, TextureID p_src_texture, TextureLayout p_src_texture_layout, TextureID p_dst_texture, TextureLayout p_dst_texture_layout, VectorView<TextureCopyRegion> p_regions) override final;
	virtual void command_resolve_texture(CommandBufferID p_cmd_buffer, TextureID p_src_texture, TextureLayout p_src_texture_layout, uint32_t p_src_layer, uint32_t p_src_mipmap, TextureID p_dst_texture, TextureLayout p_dst_texture_layout, uint32_t p_dst_layer, uint32_t p_dst_mipmap) override final;
	virtual void command_clear_color_texture(CommandBufferID p_cmd_buffer, TextureID p_texture, TextureLayout p_texture_layout, const Color &p_color, const TextureSubresourceRange &p_subresources) override final;
	virtual void command_clear_depth_stencil_texture(CommandBufferID p_cmd_buffer, TextureID p_texture, TextureLayout p_texture_layout, float p_depth, uint8_t p_stencil, const TextureSubresourceRange &p_subresources) override final;
	virtual void command_copy_buffer_to_texture(CommandBufferID p_cmd_buffer, BufferID p_src_buffer, TextureID p_dst_texture, TextureLayout p_dst_texture_layout, VectorView<BufferTextureCopyRegion> p_regions) override final;
	virtual void command_copy_texture_to_buffer(CommandBufferID p_cmd_buffer, TextureID p_src_texture, TextureLayout p_src_texture_layout, BufferID p_dst_buffer, VectorView<BufferTextureCopyRegion> p_regions) override final;
	virtual void pipeline_free(PipelineID p_pipeline) override final;
	virtual void command_bind_push_constants(CommandBufferID p_cmd_buffer, ShaderID p_shader, uint32_t p_first_index, VectorView<uint32_t> p_data) override final;
	virtual bool pipeline_cache_create(const Vector<uint8_t> &p_data) override final;
	virtual void pipeline_cache_free() override final;
	virtual size_t pipeline_cache_query_size() override final;
	virtual Vector<uint8_t> pipeline_cache_serialize() override final;
	virtual RenderPassID render_pass_create(VectorView<Attachment> p_attachments, VectorView<Subpass> p_subpasses, VectorView<SubpassDependency> p_subpass_dependencies, uint32_t p_view_count, AttachmentReference p_fragment_density_map_attachment) override final;
	virtual void render_pass_free(RenderPassID p_render_pass) override final;
	virtual void command_begin_render_pass(CommandBufferID p_cmd_buffer, RenderPassID p_render_pass, FramebufferID p_framebuffer, CommandBufferType p_cmd_buffer_type, const Rect2i &p_rect, VectorView<RenderPassClearValue> p_clear_values) override final;
	virtual void command_end_render_pass(CommandBufferID p_cmd_buffer) override final;
	virtual void command_next_render_subpass(CommandBufferID p_cmd_buffer, CommandBufferType p_cmd_buffer_type) override final;
	virtual void command_render_set_viewport(CommandBufferID p_cmd_buffer, VectorView<Rect2i> p_viewports) override final;
	virtual void command_render_set_scissor(CommandBufferID p_cmd_buffer, VectorView<Rect2i> p_scissors) override final;
	virtual void command_render_clear_attachments(CommandBufferID p_cmd_buffer, VectorView<AttachmentClear> p_attachment_clears, VectorView<Rect2i> p_rects) override final;
	virtual void command_bind_render_pipeline(CommandBufferID p_cmd_buffer, PipelineID p_pipeline) override final;
	virtual void command_bind_render_uniform_sets(CommandBufferID p_cmd_buffer, VectorView<UniformSetID> p_uniform_sets, ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) override final;
	virtual void command_render_draw(CommandBufferID p_cmd_buffer, uint32_t p_vertex_count, uint32_t p_instance_count, uint32_t p_base_vertex, uint32_t p_first_instance) override final;
	virtual void command_render_draw_indexed(CommandBufferID p_cmd_buffer, uint32_t p_index_count, uint32_t p_instance_count, uint32_t p_first_index, int32_t p_vertex_offset, uint32_t p_first_instance) override final;
	virtual void command_render_draw_indexed_indirect(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) override final;
	virtual void command_render_draw_indexed_indirect_count(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) override final;
	virtual void command_render_draw_indirect(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, uint32_t p_draw_count, uint32_t p_stride) override final;
	virtual void command_render_draw_indirect_count(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset, BufferID p_count_buffer, uint64_t p_count_buffer_offset, uint32_t p_max_draw_count, uint32_t p_stride) override final;
	virtual void command_render_bind_vertex_buffers(CommandBufferID p_cmd_buffer, uint32_t p_binding_count, const BufferID *p_buffers, const uint64_t *p_offsets, uint64_t p_dynamic_offsets) override final;
	virtual void command_render_bind_index_buffer(CommandBufferID p_cmd_buffer, BufferID p_buffer, IndexBufferFormat p_format, uint64_t p_offset) override final;
	virtual void command_render_set_blend_constants(CommandBufferID p_cmd_buffer, const Color &p_constants) override final;
	virtual void command_render_set_line_width(CommandBufferID p_cmd_buffer, float p_width) override final;
	virtual PipelineID render_pipeline_create(ShaderID p_shader, VertexFormatID p_vertex_format, RenderPrimitive p_render_primitive, PipelineRasterizationState p_rasterization_state, PipelineMultisampleState p_multisample_state, PipelineDepthStencilState p_depth_stencil_state, PipelineColorBlendState p_blend_state, VectorView<int32_t> p_color_attachments, BitField<PipelineDynamicStateFlags> p_dynamic_state, RenderPassID p_render_pass, uint32_t p_render_subpass, VectorView<PipelineSpecializationConstant> p_specialization_constants) override final;
	virtual void command_bind_compute_pipeline(CommandBufferID p_cmd_buffer, PipelineID p_pipeline) override final;
	virtual void command_bind_compute_uniform_sets(CommandBufferID p_cmd_buffer, VectorView<UniformSetID> p_uniform_sets, ShaderID p_shader, uint32_t p_first_set_index, uint32_t p_set_count, uint32_t p_dynamic_offsets) override final;
	virtual void command_compute_dispatch(CommandBufferID p_cmd_buffer, uint32_t p_x_groups, uint32_t p_y_groups, uint32_t p_z_groups) override final;
	virtual void command_compute_dispatch_indirect(CommandBufferID p_cmd_buffer, BufferID p_indirect_buffer, uint64_t p_offset) override final;
	virtual PipelineID compute_pipeline_create(ShaderID p_shader, VectorView<PipelineSpecializationConstant> p_specialization_constants) override final;
	virtual AccelerationStructureID blas_create(VectorView<AccelerationStructureGeometry> p_geometries, BitField<AccelerationStructureFlagBits> p_flags) override final;
	virtual AccelerationStructureID tlas_create(uint32_t p_max_instance_count, BitField<AccelerationStructureFlagBits> p_flags) override final;
	virtual void acceleration_structure_instance_write(uint8_t *r_driver_instance, const AccelerationStructureInstance &p_instance) override final;
	virtual void acceleration_structure_free(AccelerationStructureID p_acceleration_structure) override final;
	virtual uint32_t acceleration_structure_get_scratch_size_bytes(AccelerationStructureID p_acceleration_structure) override final;
	virtual RaytracingPipelineID raytracing_pipeline_create(VectorView<PipelineShader> p_shaders, VectorView<uint32_t> p_raygen_shader_indices, VectorView<uint32_t> p_miss_shader_indices, VectorView<HitGroup> p_hit_groups, uint32_t p_max_trace_recursion_depth, ShaderID p_layout_defining_shader) override final;
	virtual void raytracing_pipeline_free(RaytracingPipelineID p_pipeline) override final;
	virtual bool raytracing_pipeline_get_shader_group_handles(RaytracingPipelineID p_pipeline, uint32_t p_group_index_offset, VectorView<uint32_t> p_group_indices, uint8_t *r_data, uint32_t p_data_stride_bytes) override final;
	virtual void command_build_blas(CommandBufferID p_cmd_buffer, AccelerationStructureID p_acceleration_structure, BufferID p_scratch_buffer) override final;
	virtual void command_build_tlas(CommandBufferID p_cmd_buffer, AccelerationStructureID p_acceleration_structure, BufferID p_scratch_buffer, BufferID p_instance_buffer, uint32_t p_instance_offset, uint32_t p_instance_count) override final;
	virtual void command_bind_raytracing_pipeline(CommandBufferID p_cmd_buffer, RaytracingPipelineID p_pipeline) override final;
	virtual void command_bind_raytracing_uniform_set(CommandBufferID p_cmd_buffer, UniformSetID p_uniform_set, ShaderID p_shader, uint32_t p_set_index) override final;
	virtual void command_trace_rays(CommandBufferID p_cmd_buffer, const ShaderBindingTable &p_raygen_sbt, const ShaderBindingTable &p_miss_sbt, const ShaderBindingTable &p_hit_sbt, uint32_t p_width, uint32_t p_height, uint32_t p_depth) override final;
	virtual QueryPoolID timestamp_query_pool_create(uint32_t p_query_count) override final;
	virtual void timestamp_query_pool_free(QueryPoolID p_pool_id) override final;
	virtual void timestamp_query_pool_get_results(QueryPoolID p_pool_id, uint32_t p_query_count, uint64_t *r_results) override final;
	virtual uint64_t timestamp_query_result_to_time(uint64_t p_result) override final;
	virtual void command_timestamp_query_pool_reset(CommandBufferID p_cmd_buffer, QueryPoolID p_pool_id, uint32_t p_query_count) override final;
	virtual void command_timestamp_write(CommandBufferID p_cmd_buffer, QueryPoolID p_pool_id, uint32_t p_index) override final;
	virtual void command_begin_label(CommandBufferID p_cmd_buffer, const char *p_label_name, const Color &p_color) override final;
	virtual void command_end_label(CommandBufferID p_cmd_buffer) override final;
	virtual void command_insert_breadcrumb(CommandBufferID p_cmd_buffer, uint32_t p_data) override final;
	virtual void begin_segment(uint32_t p_frame_index, uint32_t p_frames_drawn) override final;
	virtual void end_segment() override final;
	virtual void set_object_name(ObjectType p_type, ID p_driver_id, const String &p_name) override final;
	virtual uint64_t get_resource_native_handle(DriverResource p_type, ID p_driver_id) override final;
	virtual uint64_t get_total_memory_used() override final;
	virtual uint64_t get_lazily_memory_used() override final;
	virtual uint64_t limit_get(Limit p_limit) override final;
	virtual bool has_feature(Features p_feature) override final;
	virtual const MultiviewCapabilities &get_multiview_capabilities() override final;
	virtual const FragmentShadingRateCapabilities &get_fragment_shading_rate_capabilities() override final;
	virtual const FragmentDensityMapCapabilities &get_fragment_density_map_capabilities() override final;
	virtual String get_api_name() const override final;
	virtual String get_api_version() const override final;
	virtual String get_pipeline_cache_uuid() const override final;
	virtual const Capabilities &get_capabilities() const override final;
	virtual const RenderingShaderContainerFormat &get_shader_container_format() const override final;
	virtual uint64_t api_trait_get(ApiTrait p_trait) override final;

	RenderingDeviceDriverAGC(RenderingContextDriverAGC *p_context_driver);
	virtual ~RenderingDeviceDriverAGC();
};
