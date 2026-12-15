/**************************************************************************/
/*  sce.c                                                                 */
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

#include "sce.h"

// The system's functions and what they take, as its programs are given them.

int sceRandomGetRandomNumber(void *r_buffer, size_t p_bytes);

int32_t sceUserServiceInitialize(void *p_parameters);
int32_t sceUserServiceGetInitialUser(int32_t *r_user);

int32_t scePadInit(void);
int32_t scePadOpen(int32_t p_user, int32_t p_type, int32_t p_index, void *p_parameters);

struct pad_touch {
	uint16_t x, y;
	uint8_t finger;
	uint8_t pad[3];
};

struct pad_data {
	uint32_t buttons;
	uint8_t left_x, left_y, right_x, right_y;
	uint8_t left_trigger, right_trigger;
	uint16_t padding;
	float orientation[4];
	float angular_velocity[3];
	float acceleration[3];
	uint8_t fingers;
	uint8_t touch_padding[7];
	struct pad_touch touches[2];
	uint8_t connected;
	uint64_t timestamp;
	uint8_t extension[16];
	uint8_t count;
	uint8_t unknown[15];
};

int32_t scePadReadState(int32_t p_pad, struct pad_data *r_data);

int32_t sceAudioOutInit(void);
int32_t sceAudioOutOpen(int32_t p_user, int32_t p_port, int32_t p_index, uint32_t p_frames, uint32_t p_rate, uint32_t p_format);
int32_t sceAudioOutOutput(int32_t p_port, const void *p_samples);
int32_t sceAudioOutClose(int32_t p_port);

// (the system's library of random numbers gives up to 64 bytes at a time.)
bool sce_random(void *r_buffer, size_t p_bytes) {
	unsigned char *buffer = r_buffer;
	while (p_bytes > 0) {
		size_t bytes = p_bytes > 64 ? 64 : p_bytes;
		if (sceRandomGetRandomNumber(buffer, bytes) != 0) {
			return false;
		}
		buffer += bytes;
		p_bytes -= bytes;
	}
	return true;
}

static int32_t pad = -1;

bool sce_pad_start(void) {
	int32_t user = 0;
	sceUserServiceInitialize(NULL);
	if (sceUserServiceGetInitialUser(&user) != 0) {
		return false;
	}
	if (scePadInit() != 0) {
		return false;
	}
	pad = scePadOpen(user, 0, 0, NULL);
	return pad >= 0;
}

// The engine's buttons in their order, as the controller's.
static const uint32_t pad_buttons[] = {
	0x4000, // A: cross.
	0x2000, // B: circle.
	0x8000, // X: square.
	0x1000, // Y: triangle.
	0, // back: the system keeps the button beside the touch pad.
	0, // guide: and its own.
	0x0008, // start: options.
	0x0002, // the left stick, pressed.
	0x0004, // the right stick, pressed.
	0x0400, // L1.
	0x0800, // R1.
	0x0010, // up.
	0x0040, // down.
	0x0080, // left.
	0x0020, // right.
	0, // misc.
	0, 0, 0, 0, // paddles.
	0x100000, // the touch pad, pressed.
};

static float pad_axis(uint8_t p_value) {
	// (a stick at rest is 128 of 0 to 255.)
	float value = ((int)p_value - 128) / 127.0f;
	return value < -1 ? -1 : value;
}

bool sce_pad_read(sce_pad *r_pad) {
	struct pad_data data = { 0 };
	if (pad < 0 || scePadReadState(pad, &data) != 0 || !data.connected) {
		return false;
	}
	r_pad->buttons = 0;
	for (size_t i = 0; i < sizeof(pad_buttons) / sizeof(pad_buttons[0]); i++) {
		if (data.buttons & pad_buttons[i]) {
			r_pad->buttons |= 1u << i;
		}
	}
	r_pad->left_x = pad_axis(data.left_x);
	r_pad->left_y = pad_axis(data.left_y);
	r_pad->right_x = pad_axis(data.right_x);
	r_pad->right_y = pad_axis(data.right_y);
	r_pad->left_trigger = data.left_trigger / 255.0f;
	r_pad->right_trigger = data.right_trigger / 255.0f;
	return true;
}

static int32_t audio = -1;

bool sce_audio_start(void) {
	if (sceAudioOutInit() != 0) {
		return false;
	}
	// (the main port, as the system's own user: 16 bits for two speakers.)
	audio = sceAudioOutOpen(0xFF, 0, 0, SCE_AUDIO_FRAMES, SCE_AUDIO_RATE, 1);
	return audio >= 0;
}

void sce_audio_stop(void) {
	if (audio >= 0) {
		// (waits for what is playing.)
		sceAudioOutOutput(audio, NULL);
		sceAudioOutClose(audio);
		audio = -1;
	}
}

bool sce_audio_play(const int16_t *p_samples) {
	return audio >= 0 && sceAudioOutOutput(audio, p_samples) >= 0;
}
