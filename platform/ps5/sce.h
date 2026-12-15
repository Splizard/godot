/**************************************************************************/
/*  sce.h                                                                 */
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

// What the platform uses of the system's own libraries (its controller,
// its sound and who is using it), which sce.c declares for itself.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// sce_random fills the buffer with the system's random bytes, and is false
// when it could not.
bool sce_random(void *r_buffer, size_t p_bytes);

// sce_pad is what the controller has held and where its sticks are. Bit n
// of buttons is the n'th of the engine's buttons (JoyButton), the sticks
// are -1 to 1 with up as negative, and the triggers are 0 to 1.
typedef struct {
	uint32_t buttons;
	float left_x, left_y, right_x, right_y;
	float left_trigger, right_trigger;
} sce_pad;

// sce_pad_start readies the controller of whoever started the program, and
// sce_pad_read is false when it is not connected.
bool sce_pad_start(void);
bool sce_pad_read(sce_pad *r_pad);

// The sound that the console plays: SCE_AUDIO_RATE samples a second of 16
// bits for each of two speakers, given to it SCE_AUDIO_FRAMES at a time.
#define SCE_AUDIO_RATE 48000
#define SCE_AUDIO_FRAMES 1024

// sce_audio_start readies the console to play sound, and sce_audio_stop
// ends it. sce_audio_play gives it SCE_AUDIO_FRAMES pairs of samples, and
// returns when it has taken them, which is when it has played the last.
bool sce_audio_start(void);
void sce_audio_stop(void);
bool sce_audio_play(const int16_t *p_samples);

#ifdef __cplusplus
}
#endif
