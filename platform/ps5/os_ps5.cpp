/**************************************************************************/
/*  os_ps5.cpp                                                            */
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

#include "os_ps5.h"

#include "display_server_ps5.h"
#include "sce.h"

#include "core/os/main_loop.h"
#include "main/main.h"

#include <sys/stat.h>

void OS_PS5::initialize() {
	OS_Unix::initialize_core();
}

void OS_PS5::initialize_joypads() {
}

void OS_PS5::finalize() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

void OS_PS5::set_main_loop(MainLoop *p_main_loop) {
	main_loop = p_main_loop;
}

void OS_PS5::delete_main_loop() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

MainLoop *OS_PS5::get_main_loop() const {
	return main_loop;
}

String OS_PS5::get_identifier() const {
	return "ps5";
}

String OS_PS5::get_name() const {
	return "PS5";
}

String OS_PS5::get_distribution_name() const {
	return "Prospero";
}

String OS_PS5::get_version() const {
	return "";
}

String OS_PS5::get_model_name() const {
	return "PS5";
}

Vector<String> OS_PS5::get_video_adapter_driver_info() const {
	return Vector<String>();
}

// A program's own files are read-only (/app0). What it writes is kept in
// /data, where a homebrew program may write, or in what the system gives a
// program for the data that it downloads.
String OS_PS5::get_config_path() const {
	return data_root.path_join("config");
}

String OS_PS5::get_data_path() const {
	return data_root.path_join("data");
}

String OS_PS5::get_cache_path() const {
	return data_root.path_join("cache");
}

String OS_PS5::get_user_data_dir(const String &p_user_dir) const {
	return get_data_path().path_join(p_user_dir);
}

String OS_PS5::get_resource_dir() const {
	return "/app0";
}

String OS_PS5::get_executable_path() const {
	return "/app0/eboot.bin";
}

int OS_PS5::get_processor_count() const {
	return 8;
}

Error OS_PS5::get_entropy(uint8_t *r_buffer, int p_bytes) {
	return sce_random(r_buffer, p_bytes) ? OK : FAILED;
}

bool OS_PS5::_check_internal_feature_support(const String &p_feature) {
	return p_feature == "console" || p_feature == "ps5";
}

OS_PS5::OS_PS5() {
	struct stat info;
	DisplayServerPS5::register_ps5_driver();
	AudioDriverManager::add_driver(&driver_audio);
	data_root = stat("/data", &info) == 0 && S_ISDIR(info.st_mode) ? "/data/godot" : "/download0/godot";
}
