/**************************************************************************/
/*  editor_export_platform_console.cpp                                    */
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

#include "editor_export_platform_console.h"

#include "core/object/class_db.h"
#include "core/os/os.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "scene/resources/texture.h"
#include "servers/rendering/renderer_rd/renderer_scene_render_rd.h"

bool EditorExportPlatformConsole::_can_bake_shaders(const Ref<EditorExportPreset> &p_preset, String &r_error) const {
	const String driver = _get_baked_driver();
	if (driver.is_empty()) {
		return true;
	}
	if (!_has_shader_compiler()) {
		r_error += vformat(TTR("This editor was built without the compiler of the %s's shaders (one that Visual Studio builds has none)."), get_name()) + "\n";
		return false;
	}
	const String method = p_preset->get_project_setting("rendering/renderer/rendering_method");
	const String current = OS::get_singleton()->get_current_rendering_method();
	if (method != "forward_plus" && method != "mobile") {
		r_error += vformat(TTR("The \"%s\" renderer is not one that the %s has: set \"rendering/renderer/rendering_method.%s\" to \"forward_plus\" or \"mobile\"."), method, get_name(), get_os_name().to_lower()) + "\n";
		return false;
	}
	const bool renders = RendererSceneRenderRD::get_singleton() != nullptr;
	if (!renders || current != method) {
		const String runs = renders ? vformat(TTR("this one runs with the \"%s\" renderer"), current) : TTR("this one runs without any");
		r_error += vformat(TTR("The shaders that the %s draws with are compiled by an editor that runs with the project's renderer, and %s. Export from the command line with \"--headless --rendering-driver %s --rendering-method %s\", which needs no GPU."), get_name(), runs, driver, method) + "\n";
		return false;
	}
	return true;
}

Error EditorExportPlatformConsole::_check_shaders(const Ref<EditorExportPreset> &p_preset) {
	String error;
	if (_can_bake_shaders(p_preset, error)) {
		return OK;
	}
	add_message(EXPORT_MESSAGE_ERROR, TTR("Shaders"), error.strip_edges());
	return ERR_UNCONFIGURED;
}

void EditorExportPlatformConsole::get_preset_features(const Ref<EditorExportPreset> &p_preset, List<String> *r_features) const {
	if (p_preset->get("texture_format/s3tc_bptc")) {
		r_features->push_back("s3tc");
		r_features->push_back("bptc");
	}
	if (p_preset->get("texture_format/etc2_astc")) {
		r_features->push_back("etc2");
		r_features->push_back("astc");
	}
	if (!_get_baked_driver().is_empty()) {
		r_features->push_back("shader_baker");
	}
}

void EditorExportPlatformConsole::get_export_options(List<ExportOption> *r_options) const {
	r_options->push_back(ExportOption(PropertyInfo(Variant::BOOL, "texture_format/s3tc_bptc"), true));
	r_options->push_back(ExportOption(PropertyInfo(Variant::BOOL, "texture_format/etc2_astc"), false));
}

void EditorExportPlatformConsole::get_platform_features(List<String> *r_features) const {
	// (what the console's OS::has_feature has too.)
	r_features->push_back("console");
	r_features->push_back(get_os_name().to_lower());
}

Ref<Texture2D> EditorExportPlatformConsole::get_logo() const {
	// (the consoles' own marks are not ours to show.)
	return EditorNode::get_singleton()->get_editor_theme()->get_icon(SNAME("Joypad"), EditorStringName(EditorIcons));
}

bool EditorExportPlatformConsole::has_valid_export_configuration(const Ref<EditorExportPreset> &p_preset, String &r_error, bool &r_missing_templates, bool p_debug) const {
	r_missing_templates = false;
	return _can_bake_shaders(p_preset, r_error);
}

bool EditorExportPlatformConsole::has_valid_project_configuration(const Ref<EditorExportPreset> &p_preset, String &r_error) const {
	return true;
}

List<String> EditorExportPlatformConsole::get_binary_extensions(const Ref<EditorExportPreset> &p_preset) const {
	List<String> extensions;
	extensions.push_back("pck");
	extensions.push_back("zip");
	return extensions;
}

Error EditorExportPlatformConsole::export_pack(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags) {
	Error err = _check_shaders(p_preset);
	return err == OK ? EditorExportPlatform::export_pack(p_preset, p_debug, p_path, p_flags) : err;
}

Error EditorExportPlatformConsole::export_zip(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags) {
	Error err = _check_shaders(p_preset);
	return err == OK ? EditorExportPlatform::export_zip(p_preset, p_debug, p_path, p_flags) : err;
}

Error EditorExportPlatformConsole::export_project(const Ref<EditorExportPreset> &p_preset, bool p_debug, const String &p_path, BitField<EditorExportPlatform::DebugFlags> p_flags, bool p_notify) {
	// (both of these notify.)
	if (p_path.get_extension().to_lower() == "zip") {
		return export_zip(p_preset, p_debug, p_path, p_flags);
	}
	return export_pack(p_preset, p_debug, p_path, p_flags);
}
