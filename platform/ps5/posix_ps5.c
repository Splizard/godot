/**************************************************************************/
/*  posix_ps5.c                                                           */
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

#include "posix_ps5.h"

#include <pthread.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

// The toolchain's C library numbers the clocks as Linux does (the monotonic
// one is 1) and the system numbers them as FreeBSD does (4), so the clock
// is asked of the system here.
int sceKernelClockGettime(int p_clock, struct timespec *r_time);

int clock_gettime(clockid_t p_clock, struct timespec *r_time) {
	int clock = p_clock;
	if (p_clock == CLOCK_MONOTONIC) {
		clock = 4;
	}
	return sceKernelClockGettime(clock, r_time) == 0 ? 0 : -1;
}

// The C library's lstat is not there to call (it fails as a call that the
// system has not): a program's files are not links, and stat tells of them.
int lstat(const char *p_path, struct stat *r_info) {
	return stat(p_path, r_info);
}

// The C++ library leaves what a thread's own variables are destroyed with
// at its end to the C library (__cxa_thread_atexit_impl, which is glibc's),
// and this C library has none: they are kept here, by a key of the thread's,
// and destroyed last first.
struct thread_exit {
	void (*destroy)(void *);
	void *object;
	struct thread_exit *next;
};

static pthread_key_t thread_exits;
static pthread_once_t thread_exits_once = PTHREAD_ONCE_INIT;

static void thread_exits_run(void *p_list) {
	struct thread_exit *list = p_list;
	while (list) {
		struct thread_exit *exit = list;
		// (what is destroyed may make another, which is then the first.)
		pthread_setspecific(thread_exits, exit->next);
		exit->destroy(exit->object);
		list = pthread_getspecific(thread_exits);
		free(exit);
	}
}

static void thread_exits_main(void) {
	thread_exits_run(pthread_getspecific(thread_exits));
}

static void thread_exits_start(void) {
	pthread_key_create(&thread_exits, thread_exits_run);
	// (the first thread's are the program's to destroy as it exits.)
	atexit(thread_exits_main);
}

int __cxa_thread_atexit_impl(void (*p_destroy)(void *), void *p_object, void *p_dso) {
	pthread_once(&thread_exits_once, thread_exits_start);
	struct thread_exit *exit = malloc(sizeof(struct thread_exit));
	if (!exit) {
		return -1;
	}
	exit->destroy = p_destroy;
	exit->object = p_object;
	exit->next = pthread_getspecific(thread_exits);
	pthread_setspecific(thread_exits, exit);
	return 0;
}
