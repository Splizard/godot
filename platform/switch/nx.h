/**************************************************************************/
/*  nx.h                                                                  */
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

// What the platform uses of libnx. Its header names a Mutex and a Thread of
// its own, which the engine's cannot be compiled beside, so nothing that
// includes the engine includes <switch.h>: nx.c does.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// nx_start readies what a program has to ask the system for before it
// uses it: the files packed into the program (romfs:/), which become its
// working directory when there are any, and sockets. nx_stop gives them back.
void nx_start(void);
void nx_stop(void);

// nx_version is the system's version, as major << 16 | minor << 8 | micro.
uint32_t nx_version(void);

// nx_random fills the buffer with the system's random bytes.
void nx_random(void *p_buffer, size_t p_bytes);

// nx_running is false once the system has asked the program to exit.
bool nx_running(void);

// nx_docked is true when the console is in its dock, drawing to a television.
bool nx_docked(void);

// nx_gl_start makes the screen what OpenGL ES 3 draws to, at the given size,
// with a context that is current on the calling thread; nx_gl_stop undoes
// it. nx_gl_swap shows what has been drawn, nx_gl_interval is how many
// refreshes of the screen that waits for (0 for none), and nx_gl_current
// makes the context current on the calling thread, or on none.
bool nx_gl_start(int p_width, int p_height);
void nx_gl_stop(void);
void nx_gl_swap(void);
void nx_gl_interval(int p_interval);
void nx_gl_current(bool p_current);

// nx_gl_function is the OpenGL function of the name, for the context.
void (*nx_gl_function(const char *p_name))(void);

// nx_input_start readies the controllers and the touch screen for reading.
void nx_input_start(void);

// The controllers that there can be: the first is the console's own (the
// two halves on its sides, or off them as one) and the rest are players'.
#define NX_PADS 8

// nx_pad is what a controller has held and where its sticks are. Bit n of
// buttons is the n'th of the engine's buttons (JoyButton) by where it is on
// the controller, so the button that the console names B is the engine's A.
// The sticks are -1 to 1 with up as negative, and the triggers are buttons.
typedef struct {
	uint32_t buttons;
	bool left_trigger, right_trigger;
	float left_x, left_y, right_x, right_y;
} nx_pad;

// nx_pad_read is false when there is no such controller connected.
bool nx_pad_read(int p_index, nx_pad *r_pad);

// The fingers that the touch screen tells apart.
#define NX_TOUCHES 16

// nx_touch is a finger on the screen, at a place of its 1280x720.
typedef struct {
	uint32_t finger;
	float x, y;
} nx_touch;

// nx_touches fills r_touches with the fingers that are on the screen, and
// returns how many.
int nx_touches(nx_touch *r_touches, int p_max);

// The sound that the console plays: NX_AUDIO_RATE samples a second of 16
// bits for each of two speakers, given to it NX_AUDIO_FRAMES at a time, of
// which it holds up to NX_AUDIO_BUFFERS.
#define NX_AUDIO_RATE 48000
#define NX_AUDIO_FRAMES 1024
#define NX_AUDIO_BUFFERS 3

// nx_audio_start readies the console to play sound, and nx_audio_stop ends
// it. nx_audio_thread makes the calling thread one that is run before the
// program's others, which what fills the buffers has to be.
bool nx_audio_start(void);
void nx_audio_stop(void);
void nx_audio_thread(void);

// nx_audio_wait is a buffer to fill, of NX_AUDIO_FRAMES pairs of samples,
// once the console has one that it is not playing: it waits a tenth of a
// second for one and is NULL when there was none. nx_audio_play gives it
// back to be played.
int16_t *nx_audio_wait(void);
void nx_audio_play(int16_t *p_samples);

#ifdef __cplusplus
}
#endif
