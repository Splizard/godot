/**************************************************************************/
/*  rendering_shader_container_agc.h                                      */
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

#include "agc_shader.h"

#include "servers/rendering/rendering_shader_container.h"

// A shader as it is kept for the PlayStation 5: what the engine knows of it
// (its uniforms and so on) with, for each of its stages, the GPU's machine
// code and what the code expects of the driver (an AGCShaderStage, see
// agc_shader.h), and where the uniforms are for all the stages (an
// AGCShaderLayout).
//
// The code is compiled from SPIR-V in this process (compiler/agc_compiler.h):
// by the editor, for the shaders that an export bakes, and by the console, for
// those that a project makes as it runs.
class RenderingShaderContainerAGC : public RenderingShaderContainer {
	GDSOFTCLASS(RenderingShaderContainerAGC, RenderingShaderContainer);

public:
	static const uint32_t FORMAT_VERSION;

	RenderingShaderContainerAGC(bool p_emulated_gpu = false) :
			emulated_gpu(p_emulated_gpu) {}

	// The shader's AGCShaderLayout, to be read with agc_shader_layout_read.
	// It is kept after the stages in the container's bytes.
	PackedByteArray layout;

	// The record of a stage (an AGCShaderStage with its code), as it was
	// before the container compressed it: empty if it cannot be had.
	PackedByteArray get_stage_bytes(uint32_t p_index) const;

	// The shader's specialization constants with the values that they have
	// unless a pipeline asks for others.
	// (the number of each, and its value.)
	Vector<Pair<uint32_t, uint32_t>> get_specialization_defaults() const {
		Vector<Pair<uint32_t, uint32_t>> defaults;
		for (const ReflectionSpecializationData &constant : reflection_specialization_data) {
			defaults.push_back(Pair<uint32_t, uint32_t>(constant.constant_id, constant.int_value));
		}
		return defaults;
	}

protected:
	virtual uint32_t _format() const override;
	virtual uint32_t _format_version() const override;
	virtual bool _set_code_from_spirv(const ReflectShader &p_shader) override;
	virtual uint32_t _from_bytes_footer_extra_data(const uint8_t *p_bytes) override;
	virtual uint32_t _to_bytes_footer_extra_data(uint8_t *p_bytes) const override;

private:
	// To compile to nothing that an emulator of the console lacks.
	bool emulated_gpu = false;

	bool _set_stage(uint32_t p_index, RDC::ShaderStage p_stage, const PackedByteArray &p_record);
};

class RenderingShaderContainerFormatAGC : public RenderingShaderContainerFormat {
public:
	virtual Ref<RenderingShaderContainer> create_container() const override;
	virtual ShaderLanguageVersion get_shader_language_version() const override;
	virtual ShaderSpirvVersion get_shader_spirv_version(ShaderStage p_stage) const override;
	virtual String get_configuration() const override { return emulated_gpu ? "emulated_gpu" : ""; }
	RenderingShaderContainerFormatAGC(bool p_emulated_gpu = false);
	virtual ~RenderingShaderContainerFormatAGC();

private:
	bool emulated_gpu = false;
};
