/**************************************************************************/
/*  os_switch.cpp                                                         */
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

#include "os_switch.h"

#include "display_server_switch.h"
#include "nx.h"

#include "core/os/main_loop.h"
#include "main/main.h"
#include "servers/display/display_server.h"

void OS_Switch::initialize() {
	OS_Unix::initialize_core();
}

void OS_Switch::initialize_joypads() {
}

void OS_Switch::finalize() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

void OS_Switch::set_main_loop(MainLoop *p_main_loop) {
	main_loop = p_main_loop;
}

void OS_Switch::delete_main_loop() {
	if (main_loop) {
		memdelete(main_loop);
	}
	main_loop = nullptr;
}

MainLoop *OS_Switch::get_main_loop() const {
	return main_loop;
}

String OS_Switch::get_identifier() const {
	return "switch";
}

String OS_Switch::get_name() const {
	return "Switch";
}

String OS_Switch::get_distribution_name() const {
	return "Horizon";
}

String OS_Switch::get_version() const {
	uint32_t version = nx_version();
	return vformat("%d.%d.%d", (version >> 16) & 0xFF, (version >> 8) & 0xFF, version & 0xFF);
}

String OS_Switch::get_model_name() const {
	return "Switch";
}

Vector<String> OS_Switch::get_video_adapter_driver_info() const {
	return Vector<String>();
}

// A homebrew program keeps what it writes on the SD card, beside itself.
String OS_Switch::get_config_path() const {
	return "sdmc:/switch/godot/config";
}

String OS_Switch::get_data_path() const {
	return "sdmc:/switch/godot/data";
}

String OS_Switch::get_cache_path() const {
	return "sdmc:/switch/godot/cache";
}

String OS_Switch::get_user_data_dir(const String &p_user_dir) const {
	return get_data_path().path_join(p_user_dir);
}

String OS_Switch::get_executable_path() const {
	// (the path that the loader gave the program, when it gave one.)
	return OS::get_executable_path();
}

int OS_Switch::get_processor_count() const {
	return 3; // of its four cores, one is the system's.
}

Error OS_Switch::get_entropy(uint8_t *r_buffer, int p_bytes) {
	nx_random(r_buffer, p_bytes);
	return OK;
}

bool OS_Switch::_check_internal_feature_support(const String &p_feature) {
	return p_feature == "console" || p_feature == "switch" || p_feature == "mobile";
}

void OS_Switch::run() {
	if (!main_loop) {
		return;
	}
	main_loop->initialize();
	// (appletMainLoop is false once the system asks the program to exit.)
	while (nx_running()) {
		DisplayServer::get_singleton()->process_events();
		if (Main::iteration()) {
			break;
		}
	}
	main_loop->finalize();
}

OS_Switch::OS_Switch() {
	DisplayServerSwitch::register_switch_driver();
	AudioDriverManager::add_driver(&driver_audio);
}
