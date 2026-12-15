/**************************************************************************/
/*  audio_driver_switch.cpp                                               */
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

#include "audio_driver_switch.h"

#include "nx.h"

Error AudioDriverSwitch::init() {
	active.clear();
	exit_thread.clear();
	if (!nx_audio_start()) {
		return ERR_CANT_OPEN;
	}
	started = true;
	mixed.resize(NX_AUDIO_FRAMES * 2);
	thread.start(AudioDriverSwitch::thread_func, this);
	return OK;
}

void AudioDriverSwitch::thread_func(void *p_udata) {
	AudioDriverSwitch *driver = static_cast<AudioDriverSwitch *>(p_udata);
	nx_audio_thread();
	while (!driver->exit_thread.is_set()) {
		// (a buffer that has been played, or none yet: the wait is short,
		// for the thread to be told to stop.)
		int16_t *samples = nx_audio_wait();
		if (!samples) {
			continue;
		}
		if (driver->active.is_set()) {
			driver->lock();
			driver->start_counting_ticks();
			driver->audio_server_process(NX_AUDIO_FRAMES, driver->mixed.ptr());
			driver->stop_counting_ticks();
			driver->unlock();
			for (uint32_t i = 0; i < NX_AUDIO_FRAMES * 2; i++) {
				samples[i] = driver->mixed[i] >> 16;
			}
		} else {
			for (uint32_t i = 0; i < NX_AUDIO_FRAMES * 2; i++) {
				samples[i] = 0;
			}
		}
		nx_audio_play(samples);
	}
}

void AudioDriverSwitch::start() {
	active.set();
}

int AudioDriverSwitch::get_mix_rate() const {
	return NX_AUDIO_RATE;
}

AudioDriver::SpeakerMode AudioDriverSwitch::get_speaker_mode() const {
	return SPEAKER_MODE_STEREO;
}

float AudioDriverSwitch::get_latency() {
	// (the buffers that are waiting to be played, when all are.)
	return float(NX_AUDIO_FRAMES * NX_AUDIO_BUFFERS) / NX_AUDIO_RATE;
}

void AudioDriverSwitch::lock() {
	mutex.lock();
}

void AudioDriverSwitch::unlock() {
	mutex.unlock();
}

void AudioDriverSwitch::finish() {
	exit_thread.set();
	if (thread.is_started()) {
		thread.wait_to_finish();
	}
	if (started) {
		nx_audio_stop();
		started = false;
	}
}
