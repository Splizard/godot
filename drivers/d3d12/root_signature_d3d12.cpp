/**************************************************************************/
/*  root_signature_d3d12.cpp                                              */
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

#include "root_signature_d3d12.h"

#include "drivers/d3d12/dxil_hash.h"

#include "core/io/marshalls.h"
#include "core/templates/local_vector.h"

Vector<uint8_t> RootSignatureD3D12::serialize(const D3D12_ROOT_PARAMETER1 *p_params, uint32_t p_num_params, D3D12_ROOT_SIGNATURE_FLAGS p_flags) {
	// The signature: words, and offsets in bytes from its first.
	LocalVector<uint32_t> words;
	const uint32_t header_words = 6;
	const uint32_t params_end = (header_words + p_num_params * 3) * sizeof(uint32_t);
	words.push_back(2); // D3D_ROOT_SIGNATURE_VERSION_1_1
	words.push_back(p_num_params);
	words.push_back(header_words * sizeof(uint32_t));
	words.push_back(0); // (no static samplers.)
	words.push_back(0); // (where those are: known at the end.)
	words.push_back(p_flags);

	words.resize(params_end / sizeof(uint32_t));
	for (uint32_t i = 0; i < p_num_params; i++) {
		const D3D12_ROOT_PARAMETER1 &param = p_params[i];
		uint32_t *entry = &words[header_words + i * 3];
		entry[0] = param.type;
		entry[1] = param.visibility;
		entry[2] = words.size() * sizeof(uint32_t);

		switch (param.type) {
			case D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE: {
				words.push_back(param.num_ranges);
				words.push_back((words.size() + 1) * sizeof(uint32_t));
				for (uint32_t j = 0; j < param.num_ranges; j++) {
					const D3D12_DESCRIPTOR_RANGE1 &range = param.ranges[j];
					words.push_back(range.type);
					words.push_back(range.num_descriptors);
					words.push_back(range.shader_register);
					words.push_back(range.register_space);
					words.push_back(range.flags);
					words.push_back(range.offset);
				}
			} break;
			case D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS: {
				words.push_back(param.shader_register);
				words.push_back(param.register_space);
				words.push_back(param.num_constants);
			} break;
			default: {
				words.push_back(param.shader_register);
				words.push_back(param.register_space);
				words.push_back(param.flags);
			} break;
		}
	}
	words[4] = words.size() * sizeof(uint32_t);

	// The container around it: a header with the container's hash, and the one part.
	const uint32_t part_offset = 36;
	const uint32_t bytes = words.size() * sizeof(uint32_t);
	Vector<uint8_t> container;
	container.resize(part_offset + 8 + bytes);
	uint8_t *w = container.ptrw();
	memcpy(w, "DXBC", 4);
	memset(w + 4, 0, 16);
	encode_uint32(1, w + 20);
	encode_uint32(container.size(), w + 24);
	encode_uint32(1, w + 28);
	encode_uint32(part_offset, w + 32);
	memcpy(w + part_offset, "RTS0", 4);
	encode_uint32(bytes, w + part_offset + 4);
	for (uint32_t i = 0; i < words.size(); i++) {
		encode_uint32(words[i], w + part_offset + 8 + i * sizeof(uint32_t));
	}
	compute_dxil_hash(w + 20, container.size() - 20, w + 4);
	return container;
}
