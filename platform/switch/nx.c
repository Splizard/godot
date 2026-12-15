/**************************************************************************/
/*  nx.c                                                                  */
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

#include "nx.h"

#include <switch.h>

#include <EGL/egl.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void nx_start(void) {
#ifdef NX_LOG
	// (what the program prints goes nowhere, unless it is built to keep it.)
	freopen(NX_LOG, "w", stdout);
	freopen(NX_LOG, "a", stderr);
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);
#endif
	if (R_SUCCEEDED(romfsInit())) {
		chdir("romfs:/");
	}
	socketInitializeDefault();
}

void nx_stop(void) {
	socketExit();
	romfsExit();
}

uint32_t nx_version(void) {
	return hosversionGet();
}

void nx_random(void *p_buffer, size_t p_bytes) {
	randomGet(p_buffer, p_bytes);
}

bool nx_running(void) {
	return appletMainLoop();
}

bool nx_docked(void) {
	return appletGetOperationMode() == AppletOperationMode_Console;
}

static PadState pads[NX_PADS];

void nx_input_start(void) {
	padConfigureInput(NX_PADS, HidNpadStyleSet_NpadStandard);
	// (the console's own controls are the first player's, with whatever
	// else is that player's controller.)
	padInitializeWithMask(&pads[0], (1ull << HidNpadIdType_No1) | (1ull << HidNpadIdType_Handheld));
	for (int i = 1; i < NX_PADS; i++) {
		padInitializeWithMask(&pads[i], 1ull << (HidNpadIdType_No1 + i));
	}
	hidInitializeTouchScreen();
}

// The engine's buttons in their order, as the console's.
static const u64 pad_buttons[] = {
	HidNpadButton_B, // A, the lowest of the four.
	HidNpadButton_A, // B, the rightmost.
	HidNpadButton_Y, // X, the leftmost.
	HidNpadButton_X, // Y, the highest.
	HidNpadButton_Minus, // back.
	0, // guide: the system keeps its home button.
	HidNpadButton_Plus, // start.
	HidNpadButton_StickL,
	HidNpadButton_StickR,
	HidNpadButton_L,
	HidNpadButton_R,
	HidNpadButton_Up,
	HidNpadButton_Down,
	HidNpadButton_Left,
	HidNpadButton_Right,
};

static float pad_axis(s32 p_value) {
	float value = p_value / 32767.0f;
	return value < -1 ? -1 : value > 1 ? 1 : value;
}

bool nx_pad_read(int p_index, nx_pad *r_pad) {
	PadState *pad = &pads[p_index];
	padUpdate(pad);
	if (!padIsConnected(pad)) {
		return false;
	}
	u64 held = padGetButtons(pad);
	r_pad->buttons = 0;
	for (size_t i = 0; i < sizeof(pad_buttons) / sizeof(pad_buttons[0]); i++) {
		if (held & pad_buttons[i]) {
			r_pad->buttons |= 1u << i;
		}
	}
	r_pad->left_trigger = held & HidNpadButton_ZL;
	r_pad->right_trigger = held & HidNpadButton_ZR;
	HidAnalogStickState left = padGetStickPos(pad, 0);
	HidAnalogStickState right = padGetStickPos(pad, 1);
	r_pad->left_x = pad_axis(left.x);
	r_pad->left_y = -pad_axis(left.y);
	r_pad->right_x = pad_axis(right.x);
	r_pad->right_y = -pad_axis(right.y);
	return true;
}

int nx_touches(nx_touch *r_touches, int p_max) {
	HidTouchScreenState state = { 0 };
	if (!hidGetTouchScreenStates(&state, 1)) {
		return 0;
	}
	int count = 0;
	for (s32 i = 0; i < state.count && count < p_max; i++) {
		r_touches[count].finger = state.touches[i].finger_id;
		r_touches[count].x = state.touches[i].x;
		r_touches[count].y = state.touches[i].y;
		count++;
	}
	return count;
}

// (the system takes a buffer by its pages: each begins a page and is whole ones.)
#define AUDIO_BYTES (NX_AUDIO_FRAMES * 2 * sizeof(int16_t))
#define AUDIO_PAGES ((AUDIO_BYTES + 0xFFF) & ~(size_t)0xFFF)

static AudioOutBuffer audio_buffers[NX_AUDIO_BUFFERS];
static void *audio_memory = NULL;
static int audio_unused = 0; // buffers that have not been played yet.

bool nx_audio_start(void) {
	if (R_FAILED(audoutInitialize())) {
		return false;
	}
	if (R_FAILED(audoutStartAudioOut())) {
		audoutExit();
		return false;
	}
	audio_memory = memalign(0x1000, AUDIO_PAGES * NX_AUDIO_BUFFERS);
	if (!audio_memory) {
		audoutStopAudioOut();
		audoutExit();
		return false;
	}
	memset(audio_memory, 0, AUDIO_PAGES * NX_AUDIO_BUFFERS);
	for (int i = 0; i < NX_AUDIO_BUFFERS; i++) {
		memset(&audio_buffers[i], 0, sizeof(AudioOutBuffer));
		audio_buffers[i].buffer = (char *)audio_memory + i * AUDIO_PAGES;
		audio_buffers[i].buffer_size = AUDIO_PAGES;
		audio_buffers[i].data_size = AUDIO_BYTES;
	}
	audio_unused = NX_AUDIO_BUFFERS;
	return true;
}

void nx_audio_stop(void) {
	audoutStopAudioOut();
	audoutExit();
	free(audio_memory);
	audio_memory = NULL;
}

void nx_audio_thread(void) {
	svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2B);
}

int16_t *nx_audio_wait(void) {
	if (audio_unused > 0) {
		return audio_buffers[--audio_unused].buffer;
	}
	AudioOutBuffer *played = NULL;
	u32 count = 0;
	if (R_FAILED(audoutWaitPlayFinish(&played, &count, 100000000ull)) || !played) {
		return NULL;
	}
	return played->buffer;
}

void nx_audio_play(int16_t *p_samples) {
	for (int i = 0; i < NX_AUDIO_BUFFERS; i++) {
		if (audio_buffers[i].buffer == p_samples) {
			armDCacheFlush(p_samples, AUDIO_BYTES);
			audoutAppendAudioOutBuffer(&audio_buffers[i]);
			return;
		}
	}
}

static EGLDisplay gl_display = EGL_NO_DISPLAY;
static EGLContext gl_context = EGL_NO_CONTEXT;
static EGLSurface gl_surface = EGL_NO_SURFACE;

bool nx_gl_start(int p_width, int p_height) {
	NWindow *window = nwindowGetDefault();
	nwindowSetDimensions(window, p_width, p_height);

	gl_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (gl_display == EGL_NO_DISPLAY || !eglInitialize(gl_display, NULL, NULL)) {
		return false;
	}
	static const EGLint config_attributes[] = {
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
		EGL_RED_SIZE, 8,
		EGL_GREEN_SIZE, 8,
		EGL_BLUE_SIZE, 8,
		EGL_ALPHA_SIZE, 8,
		EGL_DEPTH_SIZE, 24,
		EGL_STENCIL_SIZE, 8,
		EGL_NONE
	};
	EGLConfig config;
	EGLint count = 0;
	if (!eglChooseConfig(gl_display, config_attributes, &config, 1, &count) || count == 0) {
		nx_gl_stop();
		return false;
	}
	static const EGLint context_attributes[] = {
		EGL_CONTEXT_MAJOR_VERSION, 3,
		EGL_CONTEXT_MINOR_VERSION, 2,
		EGL_NONE
	};
	eglBindAPI(EGL_OPENGL_ES_API);
	gl_context = eglCreateContext(gl_display, config, EGL_NO_CONTEXT, context_attributes);
	gl_surface = eglCreateWindowSurface(gl_display, config, window, NULL);
	if (gl_context == EGL_NO_CONTEXT || gl_surface == EGL_NO_SURFACE || !eglMakeCurrent(gl_display, gl_surface, gl_surface, gl_context)) {
		nx_gl_stop();
		return false;
	}
	return true;
}

void nx_gl_stop(void) {
	if (gl_display == EGL_NO_DISPLAY) {
		return;
	}
	eglMakeCurrent(gl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	if (gl_surface != EGL_NO_SURFACE) {
		eglDestroySurface(gl_display, gl_surface);
	}
	if (gl_context != EGL_NO_CONTEXT) {
		eglDestroyContext(gl_display, gl_context);
	}
	eglTerminate(gl_display);
	gl_display = EGL_NO_DISPLAY;
	gl_context = EGL_NO_CONTEXT;
	gl_surface = EGL_NO_SURFACE;
}

void nx_gl_swap(void) {
	eglSwapBuffers(gl_display, gl_surface);
}

void nx_gl_interval(int p_interval) {
	eglSwapInterval(gl_display, p_interval);
}

void nx_gl_current(bool p_current) {
	if (p_current) {
		eglMakeCurrent(gl_display, gl_surface, gl_surface, gl_context);
	} else {
		eglMakeCurrent(gl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	}
}

void (*nx_gl_function(const char *p_name))(void) {
	return eglGetProcAddress(p_name);
}
