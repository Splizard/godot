/**************************************************************************/
/*  root_signature_d3d12.h                                                */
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

// What a root signature is made of, by the names that Direct3D 12 has for it,
// and what puts one in the form that Direct3D 12 reads: for where there is no
// library of Microsoft's to do it, which is an editor on any system (it bakes
// shaders), and the console's engine, which then has the same of both.

#include "core/templates/vector.h"

#include <cstdint>

namespace RootSignatureD3D12 {

typedef unsigned int UINT;

enum D3D12_SHADER_VISIBILITY {
	D3D12_SHADER_VISIBILITY_ALL = 0,
	D3D12_SHADER_VISIBILITY_VERTEX = 1,
	D3D12_SHADER_VISIBILITY_PIXEL = 5,
};

enum D3D12_DESCRIPTOR_RANGE_TYPE {
	D3D12_DESCRIPTOR_RANGE_TYPE_SRV = 0,
	D3D12_DESCRIPTOR_RANGE_TYPE_UAV = 1,
	D3D12_DESCRIPTOR_RANGE_TYPE_CBV = 2,
	D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER = 3,
	D3D12_DESCRIPTOR_RANGE_TYPE_UNKNOWN = -1,
};

enum D3D12_DESCRIPTOR_RANGE_FLAGS {
	D3D12_DESCRIPTOR_RANGE_FLAG_NONE = 0,
	D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE = 0x2,
	D3D12_DESCRIPTOR_RANGE_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE = 0x4,
};

enum D3D12_ROOT_DESCRIPTOR_FLAGS {
	D3D12_ROOT_DESCRIPTOR_FLAG_NONE = 0,
	D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE = 0x2,
	D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC_WHILE_SET_AT_EXECUTE = 0x4,
};

enum D3D12_ROOT_PARAMETER_TYPE {
	D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE = 0,
	D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS = 1,
	D3D12_ROOT_PARAMETER_TYPE_CBV = 2,
	D3D12_ROOT_PARAMETER_TYPE_SRV = 3,
	D3D12_ROOT_PARAMETER_TYPE_UAV = 4,
};

typedef uint32_t D3D12_ROOT_SIGNATURE_FLAGS;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT = 0x1;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS = 0x2;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS = 0x4;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS = 0x8;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS = 0x10;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS = 0x20;
static constexpr uint32_t D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED = 0x400;

struct D3D12_DESCRIPTOR_RANGE1 {
	D3D12_DESCRIPTOR_RANGE_TYPE type = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	uint32_t num_descriptors = 0;
	uint32_t shader_register = 0;
	uint32_t register_space = 0;
	D3D12_DESCRIPTOR_RANGE_FLAGS flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
	uint32_t offset = 0;

	void Init(D3D12_DESCRIPTOR_RANGE_TYPE p_type, uint32_t p_num_descriptors, uint32_t p_register, uint32_t p_space, D3D12_DESCRIPTOR_RANGE_FLAGS p_flags, uint32_t p_offset) {
		type = p_type;
		num_descriptors = p_num_descriptors;
		shader_register = p_register;
		register_space = p_space;
		flags = p_flags;
		offset = p_offset;
	}
};
typedef D3D12_DESCRIPTOR_RANGE1 CD3DX12_DESCRIPTOR_RANGE1;

struct D3D12_ROOT_PARAMETER1 {
	D3D12_ROOT_PARAMETER_TYPE type = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
	D3D12_SHADER_VISIBILITY visibility = D3D12_SHADER_VISIBILITY_ALL;

	// Of a table.
	const D3D12_DESCRIPTOR_RANGE1 *ranges = nullptr;
	uint32_t num_ranges = 0;

	// Of constants and descriptors.
	uint32_t shader_register = 0;
	uint32_t register_space = 0;
	uint32_t num_constants = 0;
	uint32_t flags = 0;

	void InitAsConstants(uint32_t p_num_constants, uint32_t p_register, uint32_t p_space, D3D12_SHADER_VISIBILITY p_visibility) {
		type = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		visibility = p_visibility;
		num_constants = p_num_constants;
		shader_register = p_register;
		register_space = p_space;
	}

	void InitAsDescriptorTable(uint32_t p_num_ranges, const D3D12_DESCRIPTOR_RANGE1 *p_ranges, D3D12_SHADER_VISIBILITY p_visibility) {
		type = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		visibility = p_visibility;
		num_ranges = p_num_ranges;
		ranges = p_ranges;
	}

	void InitAsConstantBufferView(uint32_t p_register, uint32_t p_space, D3D12_ROOT_DESCRIPTOR_FLAGS p_flags, D3D12_SHADER_VISIBILITY p_visibility) {
		_init_as_descriptor(D3D12_ROOT_PARAMETER_TYPE_CBV, p_register, p_space, p_flags, p_visibility);
	}

	void InitAsShaderResourceView(uint32_t p_register, uint32_t p_space, D3D12_ROOT_DESCRIPTOR_FLAGS p_flags, D3D12_SHADER_VISIBILITY p_visibility) {
		_init_as_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, p_register, p_space, p_flags, p_visibility);
	}

	void InitAsUnorderedAccessView(uint32_t p_register, uint32_t p_space, D3D12_ROOT_DESCRIPTOR_FLAGS p_flags, D3D12_SHADER_VISIBILITY p_visibility) {
		_init_as_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, p_register, p_space, p_flags, p_visibility);
	}

private:
	void _init_as_descriptor(D3D12_ROOT_PARAMETER_TYPE p_type, uint32_t p_register, uint32_t p_space, D3D12_ROOT_DESCRIPTOR_FLAGS p_flags, D3D12_SHADER_VISIBILITY p_visibility) {
		type = p_type;
		visibility = p_visibility;
		shader_register = p_register;
		register_space = p_space;
		flags = p_flags;
	}
};
typedef D3D12_ROOT_PARAMETER1 CD3DX12_ROOT_PARAMETER1;

// A root signature of version 1.1 without static samplers, as
// D3D12SerializeVersionedRootSignature makes it.
Vector<uint8_t> serialize(const D3D12_ROOT_PARAMETER1 *p_params, uint32_t p_num_params, D3D12_ROOT_SIGNATURE_FLAGS p_flags);

} // namespace RootSignatureD3D12
