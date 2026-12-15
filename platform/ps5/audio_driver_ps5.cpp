/**************************************************************************/
/*  audio_driver_ps5.cpp                                                  */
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

#include "audio_driver_ps5.h"

#include "sce.h"

Error AudioDriverPS5::init() {
	active.clear();
	exit_thread.clear();
	if (!sce_audio_start()) {
		return ERR_CANT_OPEN;
	}
	started = true;
	mixed.resize(SCE_AUDIO_FRAMES * 2);
	samples.resize(SCE_AUDIO_FRAMES * 2);
	thread.start(AudioDriverPS5::thread_func, this);
	return OK;
}

void AudioDriverPS5::thread_func(void *p_udata) {
	AudioDriverPS5 *driver = static_cast<AudioDriverPS5 *>(p_udata);
	while (!driver->exit_thread.is_set()) {
		if (driver->active.is_set()) {
			driver->lock();
			driver->start_counting_ticks();
			driver->audio_server_process(SCE_AUDIO_FRAMES, driver->mixed.ptr());
			driver->stop_counting_ticks();
			driver->unlock();
			for (uint32_t i = 0; i < SCE_AUDIO_FRAMES * 2; i++) {
				driver->samples[i] = driver->mixed[i] >> 16;
			}
		} else {
			for (uint32_t i = 0; i < SCE_AUDIO_FRAMES * 2; i++) {
				driver->samples[i] = 0;
			}
		}
		// (the system takes the samples when it has played the last: this
		// is what paces the thread.)
		if (!sce_audio_play(driver->samples.ptr())) {
			break;
		}
	}
}

void AudioDriverPS5::start() {
	active.set();
}

int AudioDriverPS5::get_mix_rate() const {
	return SCE_AUDIO_RATE;
}

AudioDriver::SpeakerMode AudioDriverPS5::get_speaker_mode() const {
	return SPEAKER_MODE_STEREO;
}

float AudioDriverPS5::get_latency() {
	return float(SCE_AUDIO_FRAMES * 2) / SCE_AUDIO_RATE;
}

void AudioDriverPS5::lock() {
	mutex.lock();
}

void AudioDriverPS5::unlock() {
	mutex.unlock();
}

void AudioDriverPS5::finish() {
	exit_thread.set();
	if (thread.is_started()) {
		thread.wait_to_finish();
	}
	if (started) {
		sce_audio_stop();
		started = false;
	}
}
