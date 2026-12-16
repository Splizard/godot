/**************************************************************************/
/*  rendering_shader_container_agc.cpp                                    */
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

#include "rendering_shader_container_agc.h"

#ifdef TOOLS_ENABLED
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "core/os/thread.h"
#include "core/templates/hash_map.h"
#endif

// RenderingShaderContainerAGC

const uint32_t RenderingShaderContainerAGC::FORMAT_VERSION = 4;

uint32_t RenderingShaderContainerAGC::_format() const {
	// ("AGCS", as the bytes of a file.)
	return 0x53434741;
}

uint32_t RenderingShaderContainerAGC::_format_version() const {
	return FORMAT_VERSION;
}

PackedByteArray RenderingShaderContainerAGC::get_stage_bytes(uint32_t p_index) const {
	PackedByteArray bytes;
	ERR_FAIL_COND_V(p_index >= (uint32_t)shaders.size(), bytes);
	const RenderingShaderContainer::Shader &shader = shaders[p_index];
	if (shader.code_decompressed_size == 0) {
		return shader.code_compressed_bytes;
	}
	bytes.resize(shader.code_decompressed_size);
	if (!decompress_code(shader.code_compressed_bytes.ptr(), shader.code_compressed_bytes.size(), shader.code_compression_flags, bytes.ptrw(), bytes.size())) {
		bytes.clear();
	}
	return bytes;
}

bool RenderingShaderContainerAGC::_set_stage(uint32_t p_index, RDC::ShaderStage p_stage, const PackedByteArray &p_record) {
	RenderingShaderContainer::Shader &shader = shaders.ptrw()[p_index];
	uint32_t compressed_size = 0;
	shader.shader_stage = p_stage;
	shader.code_decompressed_size = p_record.size();
	shader.code_compressed_bytes.resize(p_record.size());
	bool compressed = compress_code(p_record.ptr(), p_record.size(), shader.code_compressed_bytes.ptrw(), &compressed_size, &shader.code_compression_flags);
	ERR_FAIL_COND_V_MSG(!compressed, false, vformat("Failed to compress the code of stage #%d.", p_index));
	shader.code_compressed_bytes.resize(compressed_size);
	return true;
}

bool RenderingShaderContainerAGC::_set_code_not_compiled(const ReflectShader &p_shader) {
	const LocalVector<ReflectShaderStage> &p_spirv = p_shader.shader_stages;

	AGCShaderLayout header = {};
	header.magic = AGC_SHADER_LAYOUT_MAGIC;
	header.version = AGC_SHADER_VERSION;
	header.size = sizeof(AGCShaderLayout);
	header.flags = AGC_SHADER_LAYOUT_FLAG_NOT_COMPILED;
	layout.resize(sizeof(AGCShaderLayout));
	memcpy(layout.ptrw(), &header, sizeof(AGCShaderLayout));

	shaders.resize(p_spirv.size());
	for (uint32_t i = 0; i < p_spirv.size(); i++) {
		PackedByteArray spirv = p_spirv[i].spirv_data();

		AGCShaderStage stage = {};
		stage.magic = AGC_SHADER_STAGE_MAGIC;
		stage.version = AGC_SHADER_VERSION;
		stage.kind = p_spirv[i].shader_stage;
		stage.flags = AGC_SHADER_STAGE_FLAG_NOT_COMPILED;
		stage.code_offset = sizeof(AGCShaderStage);
		stage.code_size = spirv.size();
		stage.size = stage.code_offset + stage.code_size;

		PackedByteArray record;
		record.resize(stage.size);
		memcpy(record.ptrw(), &stage, sizeof(AGCShaderStage));
		memcpy(record.ptrw() + stage.code_offset, spirv.ptr(), spirv.size());
		if (!_set_stage(i, p_spirv[i].shader_stage, record)) {
			return false;
		}
	}

	return true;
}

#ifdef TOOLS_ENABLED

typedef RenderingDeviceCommons RDC;

// What the compiler says of a stage (see the patch to Mesa beside the
// compiler: it is where the lines are written), by the names it says it under.
struct AGCStageFacts {
	HashMap<String, Vector<uint64_t>> values;
	AGCShaderUserData user_data[AGC_SHADER_UD_MAX];
	uint8_t set_sgpr[AGC_SHADER_MAX_SETS];
	uint8_t out_param[AGC_SHADER_MAX_OUT_PARAMS];
	uint32_t user_sgpr_count = 0;

	AGCStageFacts() {
		for (uint32_t i = 0; i < AGC_SHADER_UD_MAX; i++) {
			user_data[i].sgpr = AGC_SHADER_NO_SGPR;
			user_data[i].count = 0;
		}
		memset(set_sgpr, AGC_SHADER_NO_SGPR, sizeof(set_sgpr));
		memset(out_param, 0xFF, sizeof(out_param));
	}

	static bool is_number(const String &p_token) {
		return !p_token.is_empty() && p_token[0] >= '0' && p_token[0] <= '9';
	}

	static uint64_t number(const String &p_token) {
		return p_token.begins_with("0x") ? (uint64_t)p_token.hex_to_int() : (uint64_t)p_token.to_int();
	}

	bool has(const String &p_name) const {
		return values.has(p_name) && !values[p_name].is_empty();
	}

	uint64_t get(const String &p_name, int p_index = 0) const {
		const Vector<uint64_t> *found = values.getptr(p_name);
		return (found != nullptr && p_index < found->size()) ? (*found)[p_index] : 0;
	}

	// A line is names, each with the numbers after it; a first name with no
	// number is said before the others of its line ("ps writes_z 1" is
	// "ps.writes_z").
	bool parse(const String &p_text) {
		for (const String &line : p_text.split("\n", false)) {
			if (line == "ir:") {
				break;
			}
			Vector<String> tokens = line.split(" ", false);
			if (tokens.size() < 2) {
				continue;
			}
			if (tokens[0] == "userdata" && tokens.size() >= 6) {
				uint64_t id = number(tokens[1]), sgpr = number(tokens[3]), count = number(tokens[5]);
				ERR_FAIL_COND_V(id >= AGC_SHADER_UD_MAX || sgpr + count > 0xFF, false);
				user_data[id].sgpr = sgpr;
				user_data[id].count = count;
				// (The first of these is not a user data register of a stage
				// that is merged: see AGC_SHADER_UD_SCRATCH_RING_OFFSETS.)
				if (id != AGC_SHADER_UD_SCRATCH_RING_OFFSETS) {
					user_sgpr_count = MAX(user_sgpr_count, uint32_t(sgpr + count));
				}
				continue;
			}
			if (tokens[0] == "descriptor_set" && tokens.size() >= 4) {
				uint64_t set = number(tokens[1]), sgpr = number(tokens[3]);
				ERR_FAIL_COND_V(set >= AGC_SHADER_MAX_SETS || sgpr >= 0xFF, false);
				set_sgpr[set] = sgpr;
				user_sgpr_count = MAX(user_sgpr_count, uint32_t(sgpr + 1));
				continue;
			}
			if (tokens[0] == "out_param" && tokens.size() >= 3) {
				uint64_t slot = number(tokens[1]);
				ERR_FAIL_COND_V(slot >= AGC_SHADER_MAX_OUT_PARAMS, false);
				out_param[slot] = number(tokens[2]);
				continue;
			}
			String prefix;
			int i = 0;
			if (!is_number(tokens[1])) {
				prefix = tokens[0] + ".";
				i = 1;
			}
			while (i < tokens.size()) {
				Vector<uint64_t> &numbers = values[prefix + tokens[i]];
				for (i++; i < tokens.size() && is_number(tokens[i]); i++) {
					numbers.push_back(number(tokens[i]));
				}
			}
		}
		// (A driver without this engine's patch does not say this.)
		return has("code_size") && has("stage.merged");
	}
};

// The value of SPI_PS_INPUT_CNTL_n for an input of the pixel stage that the
// vertex stage leaves at p_offset among its parameters (see
// AGCShaderStage::out_param), as RADV works it out when it draws.
static uint32_t _ps_input_cntl(uint32_t p_offset, bool p_flat, bool p_explicit, bool p_explicit_strict, bool p_float16, bool p_float16_hi) {
	if (p_offset == 255) {
		// Not written: zero.
		return 0x20;
	}
	if (p_offset >= 64 && p_offset <= 67) {
		// A constant: OFFSET says there is no parameter, DEFAULT_VAL which.
		return 0x20 | ((p_offset - 64) << 8);
	}
	uint32_t cntl = p_offset & 0x3F;
	if (p_explicit || p_explicit_strict) {
		// Not interpolated: read as it was written (ROTATE_PC_PTR, in the
		// order of the primitive's vertices), and FLAT_SHADE.
		cntl |= (p_explicit_strict ? (1u << 11) : 0) | (1u << 5) | (1u << 10);
	} else if (p_float16 || p_float16_hi) {
		// FP16_INTERP_MODE with ATTR0_VALID, and ATTR1_VALID for the high half.
		cntl |= (1u << 19) | (1u << 24) | (p_float16_hi ? (1u << 25) : 0);
	} else if (p_flat) {
		cntl |= 1u << 10;
	}
	return cntl;
}

// The VkDescriptorType of a uniform and how many descriptors it is, as the
// Vulkan driver says it of the same uniform.
static bool _uniform_to_vk(RDC::UniformType p_type, uint32_t p_length, uint32_t &r_type, uint32_t &r_count) {
	r_count = 1;
	switch (p_type) {
		case RDC::UNIFORM_TYPE_SAMPLER: {
			r_type = 0; // VK_DESCRIPTOR_TYPE_SAMPLER
			r_count = p_length;
		} break;
		case RDC::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE: {
			r_type = 1; // VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
			r_count = p_length;
		} break;
		case RDC::UNIFORM_TYPE_TEXTURE: {
			r_type = 2; // VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
			r_count = p_length;
		} break;
		case RDC::UNIFORM_TYPE_IMAGE: {
			r_type = 3; // VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
			r_count = p_length;
		} break;
		case RDC::UNIFORM_TYPE_TEXTURE_BUFFER: {
			r_type = 4; // VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER
			r_count = p_length;
		} break;
		case RDC::UNIFORM_TYPE_IMAGE_BUFFER: {
			r_type = 5; // VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER
		} break;
		case RDC::UNIFORM_TYPE_UNIFORM_BUFFER: {
			r_type = 6; // VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
		} break;
		case RDC::UNIFORM_TYPE_STORAGE_BUFFER: {
			r_type = 7; // VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
		} break;
		case RDC::UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC: {
			r_type = 8; // VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
		} break;
		case RDC::UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC: {
			r_type = 9; // VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
		} break;
		case RDC::UNIFORM_TYPE_INPUT_ATTACHMENT: {
			r_type = 10; // VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT
		} break;
		default: {
			return false;
		}
	}
	return true;
}

// The VkShaderStageFlags of the engine's stages, a bit for a bit.
static uint32_t _stages_to_vk(BitField<RDC::ShaderStage> p_stages) {
	static const uint32_t VK_BITS[RDC::SHADER_STAGE_MAX] = { 0x1, 0x10, 0x2, 0x4, 0x20, 0x100, 0x200, 0x400, 0x800, 0x1000 };
	uint32_t bits = 0;
	for (uint32_t i = 0; i < RDC::SHADER_STAGE_MAX; i++) {
		if (p_stages.has_flag(RDC::ShaderStage(1U << i))) {
			bits |= VK_BITS[i];
		}
	}
	return bits;
}

bool RenderingShaderContainerAGC::_set_code_compiled(const ReflectShader &p_shader, const String &p_compiler) {
	const LocalVector<ReflectShaderStage> &p_spirv = p_shader.shader_stages;
	const String name = String::utf8(shader_name.get_data());
	static const char *STAGE_NAMES[RDC::SHADER_STAGE_MAX] = { "vertex", "fragment", "tesscontrol", "tesseval", "compute", "raygen", "anyhit", "closesthit", "miss", "intersection" };
	// (What the compiler's driver calls the files of each.)
	static const char *STAGE_FILES[RDC::SHADER_STAGE_MAX] = { "VS", "FS", "TCS", "TES", "CS", "", "", "", "", "" };

	// The compiler is given the SPIR-V of the stages and what the shader
	// binds as files, and leaves files, in a directory that is this shader's.
	// (shaders are compiled by several threads at once, and a temporary
	// directory's name is the time alone: two that asked in the same
	// microsecond were given one name, and the second could not make it.)
	Error err = OK;
	Ref<DirAccess> directory = DirAccess::create_temp(vformat("agc_shader-%d", (uint64_t)Thread::get_caller_id()), false, &err);
	ERR_FAIL_COND_V_MSG(directory.is_null() || err != OK, false, vformat("Cannot make a temporary directory to compile the shader '%s' in.", name));
	const String path = directory->get_current_dir();

	String request;
	for (uint32_t i = 0; i < p_spirv.size(); i++) {
		const String spirv_path = path.path_join(vformat("%d.spv", i));
		PackedByteArray spirv = p_spirv[i].spirv_data();
		Ref<FileAccess> file = FileAccess::open(spirv_path, FileAccess::WRITE);
		ERR_FAIL_COND_V_MSG(file.is_null(), false, vformat("Cannot write '%s' to compile the shader '%s'.", spirv_path, name));
		file->store_buffer(spirv.ptr(), spirv.size());
		file->close();
		request += vformat("stage %s %s\n", STAGE_NAMES[p_spirv[i].shader_stage], spirv_path);
	}
	// (The compiler takes a line's last word for a file's whole name.)
	ERR_FAIL_COND_V_MSG(path.contains_char(' '), false, vformat("The temporary directory '%s' has a space in its name, which the shader compiler cannot be told.", path));

	uint32_t binding_total = 0;
	for (uint32_t i = 0; i < p_shader.uniform_sets.size(); i++) {
		for (uint32_t j = 0; j < p_shader.uniform_sets[i].size(); j++) {
			const ReflectUniform &uniform = p_shader.uniform_sets[i][j];
			uint32_t type = 0, count = 0;
			ERR_FAIL_COND_V_MSG(!_uniform_to_vk(uniform.type, uniform.length, type, count), false, vformat("The shader '%s' has a uniform (set %d, binding %d) of a type that is not compiled for the AGC driver.", name, i, uniform.binding));
			request += vformat("bind %d %d %d %d %d\n", i, uniform.binding, type, count, _stages_to_vk(uniform.stages));
			binding_total++;
		}
	}
	if (p_shader.push_constant_size > 0) {
		request += vformat("push %d %d\n", p_shader.push_constant_size, _stages_to_vk(p_shader.push_constant_stages));
	}
	// A colour for each location up to the highest the fragment stage writes.
	uint32_t color_count = 0;
	for (uint32_t mask = p_shader.fragment_output_mask; mask != 0; mask >>= 1) {
		color_count++;
	}
	ERR_FAIL_COND_V_MSG(color_count > 8, false, vformat("The shader '%s' writes more than eight colours.", name));
	request += vformat("colors %d\n", color_count);
	if (p_shader.has_multiview) {
		request += "views 2\n";
	}
	// The code reads the shader's specialization constants as it runs, from a
	// set after the shader's own (see AGC_SHADER_LAYOUT_FLAG_CONSTANTS).
	const bool has_constants = !p_shader.specialization_constants.is_empty();
	const uint32_t constants_set = p_shader.uniform_sets.size();
	if (has_constants) {
		ERR_FAIL_COND_V_MSG(constants_set >= AGC_SHADER_MAX_SETS, false, vformat("The shader '%s' has no set left for its specialization constants.", name));
		request += vformat("constants %d\n", constants_set);
		binding_total++;
	}

	const String request_path = path.path_join("request.txt");
	{
		Ref<FileAccess> file = FileAccess::open(request_path, FileAccess::WRITE);
		ERR_FAIL_COND_V_MSG(file.is_null(), false, vformat("Cannot write '%s' to compile the shader '%s'.", request_path, name));
		file->store_string(request);
		file->close();
	}

	const String output_path = path.path_join("out");
	ERR_FAIL_COND_V(directory->make_dir(output_path) != OK, false);

	List<String> arguments;
	arguments.push_back(request_path);
	arguments.push_back(output_path);
	String output;
	int exit_code = -1;
	// (shaders are compiled by many threads at once, and the system may have
	// no room to start a program for a moment: it is asked again.)
	for (int tries = 0; tries < 8; tries++) {
		output = String();
		exit_code = -1;
		err = OS::get_singleton()->execute(p_compiler, arguments, &output, &exit_code, true);
		if (err == OK) {
			break;
		}
		OS::get_singleton()->delay_usec(50000 << MIN(tries, 4));
	}
	const bool failed = err != OK || exit_code != 0;
	{
		// Whoever looks into what the compiler does can have its files kept:
		// those of every shader, or of those it failed to compile.
		String kept = OS::get_singleton()->get_environment("GODOT_AGC_SHADER_KEEP");
		if (kept.is_empty() && failed) {
			kept = OS::get_singleton()->get_environment("GODOT_AGC_SHADER_KEEP_FAILED");
		}
		if (!kept.is_empty()) {
			const String kept_path = kept.path_join(name.validate_filename() + "_" + String::num_uint64(OS::get_singleton()->get_ticks_usec()));
			DirAccess::make_dir_recursive_absolute(kept_path);
			for (const String &file : directory->get_files()) {
				directory->copy(path.path_join(file), kept_path.path_join(file));
			}
			for (const String &file : DirAccess::get_files_at(output_path)) {
				directory->copy(output_path.path_join(file), kept_path.path_join(file));
			}
			Ref<FileAccess> log = FileAccess::open(kept_path.path_join("output.txt"), FileAccess::WRITE);
			if (log.is_valid()) {
				log->store_string(output);
			}
		}
	}
	if (failed) {
		// (Of what the compiler said, the lines that are its own.)
		String said;
		for (const String &line : output.split("\n", false)) {
			if (line.begins_with("agcsc:") || line.contains("rror") || line.contains("ssert") || line.contains("SPIR-V")) {
				said += "\n  " + line;
			}
		}
		if (err != OK || (exit_code == 127 && said.is_empty())) {
			ERR_FAIL_V_MSG(false, vformat("The AGC shader compiler '%s' (GODOT_AGC_SHADER_COMPILER) could not be run to compile the shader '%s'.", p_compiler, name));
		}
		ERR_FAIL_V_MSG(false, vformat("The AGC shader compiler failed (%d) to compile the shader '%s':%s", exit_code, name, said.is_empty() ? String(" it did not say why.") : said));
	}

	// The layout.

	Vector<AGCShaderSet> sets;
	Vector<AGCShaderBinding> bindings;
	sets.resize_initialized(p_shader.uniform_sets.size() + (has_constants ? 1 : 0));
	uint32_t dynamic_count = 0;
	{
		// (The compiler's lines are by set and in each set by binding; the
		// sets it says nothing of have no bindings.)
		const String text = FileAccess::get_file_as_string(output_path.path_join("layout.txt"), &err);
		ERR_FAIL_COND_V_MSG(err != OK, false, vformat("The AGC shader compiler left no layout for the shader '%s'.", name));
		for (const String &line : text.split("\n", false)) {
			Vector<String> tokens = line.split(" ", false);
			if (tokens.size() >= 4 && tokens[0] == "set") {
				uint32_t set = tokens[1].to_int();
				ERR_FAIL_COND_V(set >= (uint32_t)sets.size(), false);
				sets.write[set].table_size = tokens[3].to_int();
			} else if (tokens.size() >= 13 && tokens[0] == "binding") {
				uint32_t set = tokens[1].to_int();
				ERR_FAIL_COND_V(set >= (uint32_t)sets.size(), false);
				AGCShaderBinding binding = {};
				binding.binding = tokens[2].to_int();
				binding.offset = tokens[4].to_int();
				binding.type = tokens[6].to_int();
				binding.count = tokens[8].to_int();
				binding.stride = tokens[10].to_int();
				int64_t dynamic = tokens[12].to_int();
				binding.dynamic_index = dynamic < 0 ? AGC_SHADER_NOT_DYNAMIC : uint32_t(dynamic);
				if (dynamic >= 0) {
					dynamic_count += binding.count;
				}
				for (uint32_t j = 0; set < p_shader.uniform_sets.size() && j < p_shader.uniform_sets[set].size(); j++) {
					if (p_shader.uniform_sets[set][j].binding == binding.binding) {
						binding.stages = uint32_t(p_shader.uniform_sets[set][j].stages);
					}
				}
				if (sets[set].binding_count == 0) {
					sets.write[set].first_binding = bindings.size();
				}
				ERR_FAIL_COND_V(sets[set].first_binding + sets[set].binding_count != (uint32_t)bindings.size(), false);
				sets.write[set].binding_count++;
				bindings.push_back(binding);
			}
		}
		ERR_FAIL_COND_V_MSG((uint32_t)bindings.size() != binding_total, false, vformat("The AGC shader compiler laid out %d of the %d uniforms of the shader '%s'.", bindings.size(), binding_total, name));
	}

	AGCShaderLayout header = {};
	header.magic = AGC_SHADER_LAYOUT_MAGIC;
	header.version = AGC_SHADER_VERSION;
	header.size = sizeof(AGCShaderLayout) + sets.size() * sizeof(AGCShaderSet) + bindings.size() * sizeof(AGCShaderBinding);
	header.flags = p_shader.has_multiview ? AGC_SHADER_LAYOUT_FLAG_MULTIVIEW : 0;
	header.flags |= has_constants ? AGC_SHADER_LAYOUT_FLAG_CONSTANTS : 0;
	header.set_count = sets.size();
	header.binding_count = bindings.size();
	header.push_constant_size = p_shader.push_constant_size;
	header.push_constant_stages = uint32_t(p_shader.push_constant_stages);
	header.dynamic_count = dynamic_count;
	header.color_count = color_count;
	layout.resize(header.size);
	{
		uint8_t *bytes = layout.ptrw();
		memcpy(bytes, &header, sizeof(AGCShaderLayout));
		bytes += sizeof(AGCShaderLayout);
		if (!sets.is_empty()) {
			memcpy(bytes, sets.ptr(), sets.size() * sizeof(AGCShaderSet));
			bytes += sets.size() * sizeof(AGCShaderSet);
		}
		if (!bindings.is_empty()) {
			memcpy(bytes, bindings.ptr(), bindings.size() * sizeof(AGCShaderBinding));
		}
	}
	ERR_FAIL_NULL_V(agc_shader_layout_read(layout.ptr(), layout.size()), false);

	// The stages: the compiler's driver numbers its files in the order it
	// compiled them in, which is not the order of the stages.

	LocalVector<AGCStageFacts> facts;
	LocalVector<PackedByteArray> codes;
	facts.resize(p_spirv.size());
	codes.resize(p_spirv.size());
	PackedStringArray files = DirAccess::get_files_at(output_path);
	for (uint32_t i = 0; i < p_spirv.size(); i++) {
		const String suffix = String("_") + STAGE_FILES[p_spirv[i].shader_stage];
		String found;
		for (const String &file : files) {
			if (file.get_basename().ends_with(suffix) && file.get_extension() == "txt") {
				ERR_FAIL_COND_V_MSG(!found.is_empty(), false, vformat("The AGC shader compiler left more than one %s stage for the shader '%s'.", STAGE_NAMES[p_spirv[i].shader_stage], name));
				found = file.get_basename();
			}
		}
		ERR_FAIL_COND_V_MSG(found.is_empty(), false, vformat("The AGC shader compiler left no %s stage for the shader '%s'.", STAGE_NAMES[p_spirv[i].shader_stage], name));
		const String text = FileAccess::get_file_as_string(output_path.path_join(found + ".txt"), &err);
		ERR_FAIL_COND_V_MSG(err != OK || !facts[i].parse(text), false, vformat("What the AGC shader compiler says of the %s stage of the shader '%s' is not understood: is its driver the one this engine's patch was made for?", STAGE_NAMES[p_spirv[i].shader_stage], name));
		codes[i] = FileAccess::get_file_as_bytes(output_path.path_join(found + ".bin"), &err);
		ERR_FAIL_COND_V_MSG(err != OK || (uint64_t)codes[i].size() != facts[i].get("code_size"), false, vformat("The AGC shader compiler left no code for the %s stage of the shader '%s'.", STAGE_NAMES[p_spirv[i].shader_stage], name));
	}

	const AGCStageFacts *vertex_facts = nullptr;
	for (uint32_t i = 0; i < p_spirv.size(); i++) {
		if (p_spirv[i].shader_stage == RDC::SHADER_STAGE_VERTEX) {
			vertex_facts = &facts[i];
		}
	}

	shaders.resize(p_spirv.size());
	for (uint32_t i = 0; i < p_spirv.size(); i++) {
		const AGCStageFacts &f = facts[i];
		AGCShaderStage stage = {};
		stage.magic = AGC_SHADER_STAGE_MAGIC;
		stage.version = AGC_SHADER_VERSION;
		stage.kind = p_spirv[i].shader_stage;
		// (The code starts where a vector of four floats would.)
		stage.code_offset = (sizeof(AGCShaderStage) + 15) & ~15u;
		stage.code_size = codes[i].size();
		stage.exec_size = f.get("exec_size");
		stage.size = stage.code_offset + ((stage.code_size + 3) & ~3u);
		stage.wave_size = f.get("stage.wave_size");
		stage.flags |= f.get("is_ngg") ? AGC_SHADER_STAGE_FLAG_NGG : 0;
		stage.flags |= f.get("passthrough") ? AGC_SHADER_STAGE_FLAG_NGG_PASSTHROUGH : 0;
		stage.flags |= f.get("culling") ? AGC_SHADER_STAGE_FLAG_NGG_CULLING : 0;
		stage.flags |= f.get("stage.merged") ? AGC_SHADER_STAGE_FLAG_MERGED : 0;
		stage.flags |= f.get("stage.early_prim_export") ? AGC_SHADER_STAGE_FLAG_NGG_EARLY_PRIM_EXPORT : 0;
		stage.flags |= f.get("push_constants.loads") ? AGC_SHADER_STAGE_FLAG_PUSH_CONSTANTS : 0;
		stage.flags |= f.get("descriptors.loads_dynamic") ? AGC_SHADER_STAGE_FLAG_DYNAMIC_DESCRIPTORS : 0;
		stage.flags |= f.get("uses.view_index") ? AGC_SHADER_STAGE_FLAG_VIEW_INDEX : 0;
		stage.flags |= f.user_data[AGC_SHADER_UD_INDIRECT_DESCRIPTORS].count ? AGC_SHADER_STAGE_FLAG_INDIRECT_SETS : 0;

		stage.user_sgpr_count = f.user_sgpr_count;
		memcpy(stage.user_data, f.user_data, sizeof(stage.user_data));
		memcpy(stage.set_sgpr, f.set_sgpr, sizeof(stage.set_sgpr));
		stage.sets_used_mask = f.get("descriptors.used_mask");
		{
			// Of the words the stage reads, those that have a register.
			uint64_t read = f.get("push_constants.inline_mask"), inlined = 0;
			for (uint32_t n = f.user_data[AGC_SHADER_UD_INLINE_PUSH_CONSTANTS].count, bit = 0; n > 0 && bit < 64; bit++) {
				if (read & (uint64_t(1) << bit)) {
					inlined |= uint64_t(1) << bit;
					n--;
				}
			}
			stage.inline_push_constant_mask[0] = uint32_t(inlined);
			stage.inline_push_constant_mask[1] = uint32_t(inlined >> 32);
		}

		stage.rsrc1 = f.get("config.rsrc1");
		stage.rsrc2 = f.get("config.rsrc2");
		stage.rsrc3 = f.get("config2.rsrc3");
		stage.rsrc1_register = f.get("pgm_rsrc1");
		stage.rsrc2_register = f.get("pgm_rsrc2");
		stage.rsrc3_register = f.get("pgm_rsrc3");
		stage.pgm_lo_register = f.get("pgm_lo");
		stage.num_sgprs = f.get("config2.num_sgprs");
		stage.num_vgprs = f.get("config2.num_vgprs");
		stage.lds_size = f.get("config2.lds_size");
		stage.scratch_bytes_per_wave = f.get("config2.scratch_bytes_per_wave");

		switch (p_spirv[i].shader_stage) {
			case RDC::SHADER_STAGE_VERTEX: {
				stage.flags |= f.get("vs.needs_draw_id") ? AGC_SHADER_STAGE_FLAG_VS_NEEDS_DRAW_ID : 0;
				stage.flags |= f.get("vs.needs_instance_id") ? AGC_SHADER_STAGE_FLAG_VS_NEEDS_INSTANCE_ID : 0;
				stage.flags |= f.get("vs.needs_base_instance") ? AGC_SHADER_STAGE_FLAG_VS_NEEDS_BASE_INSTANCE : 0;
				stage.flags |= f.get("vs.has_prolog") ? AGC_SHADER_STAGE_FLAG_VS_PROLOG : 0;
				stage.flags |= f.get("out.writes_pointsize") ? AGC_SHADER_STAGE_FLAG_VS_WRITES_POINT_SIZE : 0;
				stage.flags |= f.get("out.writes_layer") ? AGC_SHADER_STAGE_FLAG_VS_WRITES_LAYER : 0;
				stage.flags |= f.get("out.writes_viewport_index") ? AGC_SHADER_STAGE_FLAG_VS_WRITES_VIEWPORT_INDEX : 0;
				stage.spi_vs_out_config = f.get("spi_vs_out_config");
				stage.spi_shader_pos_format = f.get("spi_shader_pos_format");
				stage.pa_cl_vs_out_cntl = f.get("pa_cl_vs_out_cntl");
				stage.vgt_gs_onchip_cntl = f.get("vgt_gs_onchip_cntl");
				stage.vgt_gs_max_vert_out = f.get("vgt_gs_max_vert_out");
				stage.vgt_gs_instance_cnt = f.get("vgt_gs_instance_cnt");
				stage.spi_shader_pgm_rsrc3_gs = f.get("rsrc3_gs");
				stage.spi_shader_pgm_rsrc4_gs = f.get("rsrc4_gs");
				stage.ge_pc_alloc = f.get("ge_pc_alloc");
				stage.ge_cntl = f.get("ngg_ge_cntl");
				stage.ge_max_output_per_subgroup = f.get("ngg_ge_max_output_per_subgroup");
				stage.ge_ngg_subgrp_cntl = f.get("ngg_ge_ngg_subgrp_cntl");
				stage.spi_shader_idx_format = f.get("ngg_spi_shader_idx_format");
				stage.vgt_primitiveid_en = f.get("ngg_vgt_primitiveid_en");
				stage.esgs_ring_size = f.get("ngg_info.esgs_ring_size");
				stage.vs_input_mask = f.get("vs.input_slot_usage_mask");
				stage.vs_vertex_buffer_mask = f.get("vs.vb_desc_usage_mask");
				stage.vs_attribute_count = f.get("vs.num_attributes");
				stage.clip_distance_mask = f.get("out.clip_dist_mask");
				stage.cull_distance_mask = f.get("out.cull_dist_mask");
				stage.param_export_count = f.get("out.param_exports");
				memcpy(stage.out_param, f.out_param, sizeof(stage.out_param));
				// The driver's fetch of the vertex is what the code was
				// compiled for, unless it takes nothing of a vertex.
				ERR_FAIL_COND_V_MSG(stage.vs_input_mask != 0 && (!f.get("vs.has_prolog") || !f.get("vs.dynamic_inputs")), false, vformat("The vertex stage of the shader '%s' was compiled to fetch its own vertex.", name));
			} break;
			case RDC::SHADER_STAGE_FRAGMENT: {
				stage.flags |= f.get("ps.writes_z") ? AGC_SHADER_STAGE_FLAG_PS_WRITES_Z : 0;
				stage.flags |= f.get("ps.writes_stencil") ? AGC_SHADER_STAGE_FLAG_PS_WRITES_STENCIL : 0;
				stage.flags |= f.get("ps.writes_sample_mask") ? AGC_SHADER_STAGE_FLAG_PS_WRITES_SAMPLE_MASK : 0;
				stage.flags |= f.get("ps.writes_memory") ? AGC_SHADER_STAGE_FLAG_PS_WRITES_MEMORY : 0;
				stage.flags |= f.get("ps.can_discard") ? AGC_SHADER_STAGE_FLAG_PS_CAN_DISCARD : 0;
				stage.flags |= f.get("ps.early_fragment_test") ? AGC_SHADER_STAGE_FLAG_PS_EARLY_FRAGMENT_TEST : 0;
				stage.flags |= f.get("ps.sample_shading") ? AGC_SHADER_STAGE_FLAG_PS_SAMPLE_SHADING : 0;
				stage.flags |= f.get("ps.needs_sample_positions") ? AGC_SHADER_STAGE_FLAG_PS_NEEDS_SAMPLE_POSITIONS : 0;
				stage.flags |= f.get("ps.reads_sample_mask_in") ? AGC_SHADER_STAGE_FLAG_PS_READS_SAMPLE_MASK_IN : 0;
				stage.flags |= f.get("ps.reads_front_face") ? AGC_SHADER_STAGE_FLAG_PS_READS_FRONT_FACE : 0;
				stage.flags |= f.get("ps_inputs.reads_layer") ? AGC_SHADER_STAGE_FLAG_PS_READS_LAYER : 0;
				stage.db_shader_control = f.get("ps_db_shader_control");
				stage.pa_sc_shader_control = f.get("ps_pa_sc_shader_control");
				stage.spi_shader_z_format = f.get("ps_spi_shader_z_format");
				stage.spi_ps_input_ena = f.get("ps_spi_ps_input_ena");
				stage.spi_ps_input_addr = f.get("ps_spi_ps_input_addr");
				stage.spi_shader_col_format = f.get("ps_regs.spi_shader_col_format");
				stage.cb_shader_mask = f.get("ps_regs.cb_shader_mask");
				stage.colors_written = f.get("ps_regs.colors_written");
				ERR_FAIL_COND_V_MSG(f.get("ps.has_epilog"), false, vformat("The fragment stage of the shader '%s' was compiled to have its colours written by other code.", name));
				ERR_FAIL_NULL_V_MSG(vertex_facts, false, vformat("The shader '%s' has a fragment stage and no vertex stage.", name));

				// Where each of the stage's inputs comes from, in the order
				// the stage takes them in, as RADV works it out when it draws.
				const uint8_t *out_param = vertex_facts->out_param;
				uint32_t count = 0, per_primitive = 0;
				uint32_t *cntl = stage.ps_input_cntl;
				if (f.get("ps_inputs.has_pcoord")) {
					// (PT_SPRITE_TEX: the coordinate within a point.)
					cntl[count++] = (1u << 17) | 0x20;
				}
				if (f.get("ps_inputs.clips_culls_mask") & 0x0F) {
					cntl[count++] = _ps_input_cntl(out_param[17], false, false, false, false, false);
				}
				if (f.get("ps_inputs.clips_culls_mask") & 0xF0) {
					cntl[count++] = _ps_input_cntl(out_param[18], false, false, false, false, false);
				}
				for (uint32_t pass = 0; pass < 2; pass++) {
					const uint32_t mask = pass == 0 ? f.get("ps_input_mask") : f.get("ps_inputs.per_primitive_mask");
					for (uint32_t location = 0; location < 32; location++) {
						if (!(mask & (1u << location))) {
							continue;
						}
						ERR_FAIL_COND_V(count >= AGC_SHADER_MAX_PS_INPUTS, false);
						const uint32_t bit = 1u << count;
						const bool interpolated = (f.get("ps_inputs.float32_mask") & bit) || pass == 1;
						cntl[count] = _ps_input_cntl(out_param[32 + location], !interpolated, f.get("ps_inputs.explicit_mask") & bit, f.get("ps_inputs.explicit_strict_mask") & bit, f.get("ps_inputs.float16_mask") & bit, f.get("ps_inputs.float16_hi_mask") & bit);
						count++;
						per_primitive += pass;
					}
					if (pass == 0) {
						ERR_FAIL_COND_V(count + 2 > AGC_SHADER_MAX_PS_INPUTS, false);
						if (f.get("ps_inputs.viewport_index")) {
							cntl[count++] = _ps_input_cntl(out_param[23], true, false, false, false, false);
						}
						if (f.get("ps_inputs.prim_id")) {
							cntl[count++] = _ps_input_cntl(out_param[21], true, false, false, false, false);
						}
					}
				}
				stage.ps_input_count = count;
				// (NUM_INTERP and NUM_PRIM_INTERP.)
				const uint32_t input_count = f.get("ps_num_inputs");
				ERR_FAIL_COND_V(input_count < per_primitive, false);
				stage.spi_ps_in_control = uint32_t(f.get("ps_spi_ps_in_control")) | ((input_count - per_primitive) & 0x3F) | ((per_primitive & 0x1F) << 9);
			} break;
			case RDC::SHADER_STAGE_COMPUTE: {
				stage.flags |= f.get("cs.uses_grid_size") ? AGC_SHADER_STAGE_FLAG_CS_USES_GRID_SIZE : 0;
				stage.flags |= f.get("cs.uses_block_id", 0) ? AGC_SHADER_STAGE_FLAG_CS_USES_BLOCK_ID_X : 0;
				stage.flags |= f.get("cs.uses_block_id", 1) ? AGC_SHADER_STAGE_FLAG_CS_USES_BLOCK_ID_Y : 0;
				stage.flags |= f.get("cs.uses_block_id", 2) ? AGC_SHADER_STAGE_FLAG_CS_USES_BLOCK_ID_Z : 0;
				stage.flags |= f.get("cs.uses_local_invocation_idx") ? AGC_SHADER_STAGE_FLAG_CS_USES_LOCAL_INVOCATION_INDEX : 0;
				for (int j = 0; j < 3; j++) {
					stage.cs_block_size[j] = f.get("cs.block_size", j);
				}
				stage.compute_num_thread[0] = f.get("cs_regs.num_thread_x");
				stage.compute_num_thread[1] = f.get("cs_regs.num_thread_y");
				stage.compute_num_thread[2] = f.get("cs_regs.num_thread_z");
				stage.compute_resource_limits = f.get("cs_regs.resource_limits");
				// (Three registers hold the numbers; two would hold the
				// address of them, which is for another GPU.)
				ERR_FAIL_COND_V(f.user_data[AGC_SHADER_UD_CS_GRID_SIZE].count != 0 && f.user_data[AGC_SHADER_UD_CS_GRID_SIZE].count != 3, false);
			} break;
			default: {
				ERR_FAIL_V_MSG(false, vformat("The shader '%s' has a %s stage, which is not compiled for the AGC driver.", name, STAGE_NAMES[p_spirv[i].shader_stage]));
			}
		}

		PackedByteArray record;
		record.resize_initialized(stage.size);
		memcpy(record.ptrw(), &stage, sizeof(AGCShaderStage));
		memcpy(record.ptrw() + stage.code_offset, codes[i].ptr(), codes[i].size());
		ERR_FAIL_NULL_V(agc_shader_stage_read(record.ptr(), record.size()), false);
		if (!_set_stage(i, p_spirv[i].shader_stage, record)) {
			return false;
		}
	}

	return true;
}

#endif // TOOLS_ENABLED

bool RenderingShaderContainerAGC::_set_code_from_spirv(const ReflectShader &p_shader) {
#ifdef TOOLS_ENABLED
	// The program that compiles for the console's GPU, if this machine has it.
	const String compiler = OS::get_singleton()->get_environment("GODOT_AGC_SHADER_COMPILER");
	if (!compiler.is_empty()) {
		return _set_code_compiled(p_shader, compiler);
	}
#endif
	return _set_code_not_compiled(p_shader);
}

uint32_t RenderingShaderContainerAGC::_from_bytes_footer_extra_data(const uint8_t *p_bytes) {
	// (The size of the layout is the third of its numbers; the bytes may be
	// anywhere, so they are copied to where the numbers can be read.)
	uint32_t size = 0;
	memcpy(&size, p_bytes + 2 * sizeof(uint32_t), sizeof(uint32_t));
	layout.resize(size);
	memcpy(layout.ptrw(), p_bytes, size);
	return size;
}

uint32_t RenderingShaderContainerAGC::_to_bytes_footer_extra_data(uint8_t *p_bytes) const {
	if (p_bytes != nullptr) {
		memcpy(p_bytes, layout.ptr(), layout.size());
	}
	return layout.size();
}

// RenderingShaderContainerFormatAGC
Ref<RenderingShaderContainer> RenderingShaderContainerFormatAGC::create_container() const {
	return memnew(RenderingShaderContainerAGC);
}

RenderingDeviceCommons::ShaderLanguageVersion RenderingShaderContainerFormatAGC::get_shader_language_version() const {
	return SHADER_LANGUAGE_VULKAN_VERSION_1_1;
}

RenderingDeviceCommons::ShaderSpirvVersion RenderingShaderContainerFormatAGC::get_shader_spirv_version(ShaderStage p_stage) const {
	return SHADER_SPIRV_VERSION_1_3;
}

RenderingShaderContainerFormatAGC::RenderingShaderContainerFormatAGC() {}

RenderingShaderContainerFormatAGC::~RenderingShaderContainerFormatAGC() {}
