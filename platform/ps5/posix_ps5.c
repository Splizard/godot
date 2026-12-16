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

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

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

// The C library numbers what sysconf is asked as Linux does, and the system
// numbers it as FreeBSD does (the count of processors is 84 to the one and 58
// to the other), so the system's answers a question that was not asked, and
// an emulator that has no sysconf answers 0: the C++ library then knows of
// no processors, and what asks it (the Go program's scheduler among them)
// runs on one. The two questions that the program has are answered here: a
// program has the console's eight cores (as OS_PS5::get_processor_count),
// and the system maps memory in pieces of 16 KiB.
long sysconf(int p_name) {
	switch (p_name) {
		case _SC_NPROCESSORS_CONF:
		case _SC_NPROCESSORS_ONLN:
			return 8;
		case _SC_PAGESIZE:
			return 16384;
		default:
			errno = EINVAL;
			return -1;
	}
}

// The C library's syscall is not there to call (it fails as a call that the
// system has not), and the C++ library asks it for the number of the thread
// it is on when a function's static variable is first made: every thread had
// the same number, so a thread that got there while another was making the
// variable was taken for the same thread making it again, and the program
// was aborted ("recursive initialization"). That one call is answered here,
// with a number that the thread is given the first time it asks.
long syscall(long p_number, ...) {
	static _Thread_local long thread_number = 0;
	static long thread_numbers = 0;
	// (the C++ library asks with the number that the C library's header has
	// for it.)
	if (p_number == SYS_gettid) {
		if (thread_number == 0) {
			thread_number = __atomic_add_fetch(&thread_numbers, 1, __ATOMIC_RELAXED);
		}
		return thread_number;
	}
	errno = ENOSYS;
	return -1;
}

// The C library's allocator (and what else of it has a lock) locks only
// once the library knows of a second thread, which it counts in its own
// pthread_create. A program's threads are made by the system's, which the
// library never hears of, so two threads were in the allocator at once: its
// lists of free memory broke, and it asked the system for more until there
// was none. The count is set here, before the program has a second thread.
// (the first fields of the library's own record of itself, hidden to other
// libraries and not to what is linked with it.)
extern struct {
	int can_do_threads;
	int threaded;
	int secure;
	volatile int threads_minus_1;
} __libc;

__attribute__((constructor)) static void allocator_locks(void) {
	__libc.threads_minus_1 = 1;
}

// A thread has as much stack as whoever makes it asks for, and the C++
// library asks for none in particular: what the system gives it then is not
// said anywhere, and the compiler of shaders, which the engine runs on its
// worker threads, has been seen to use more than 100 KiB. This is linked in the
// place of the system's, and asks for a size that is enough.
#define THREAD_STACK_SIZE ((size_t)1 << 20)

// (the system's own call, whose attributes are those that the POSIX ones are
// another name of. Its errors have the POSIX number in their low byte.)
int scePthreadCreate(pthread_t *r_thread, const pthread_attr_t *p_attributes, void *(*p_function)(void *), void *p_argument, const char *p_name);

int pthread_create(pthread_t *r_thread, const pthread_attr_t *p_attributes, void *(*p_function)(void *), void *p_argument) {
	if (p_attributes != NULL) {
		return scePthreadCreate(r_thread, p_attributes, p_function, p_argument, "") & 0xFF;
	}
	pthread_attr_t attributes;
	int result = pthread_attr_init(&attributes);
	if (result != 0) {
		return result;
	}
	pthread_attr_setstacksize(&attributes, THREAD_STACK_SIZE);
	result = scePthreadCreate(r_thread, &attributes, p_function, p_argument, "") & 0xFF;
	pthread_attr_destroy(&attributes);
	return result;
}

// The allocator asks for more memory of __expand_heap, and the C library's
// maps a piece that is twice the size at every second asking, whatever was
// asked for. Threads that find nothing free at the same moment each ask
// (one piece would have done for them all), so a program that had a few
// hundred megabytes in use had asked for pieces of 512 MB within its first
// frame, and for more than the system has for it soon after. This one is
// linked in its place: every piece is what was asked for, in whole steps.
// (the system's numbers for memory of the program's own that is no file's,
// which are FreeBSD's: the C library's header has Linux's.)
#define HEAP_STEP ((size_t)4 << 20)
#define HEAP_MAP_PRIVATE 0x0002
#define HEAP_MAP_ANONYMOUS 0x1000

void *__expand_heap(size_t *r_bytes) {
	size_t bytes = *r_bytes;
	if (bytes > SIZE_MAX / 2 - HEAP_STEP) {
		errno = ENOMEM;
		return NULL;
	}
	bytes = (bytes + HEAP_STEP - 1) / HEAP_STEP * HEAP_STEP;
	void *area = mmap(NULL, bytes, PROT_READ | PROT_WRITE, HEAP_MAP_PRIVATE | HEAP_MAP_ANONYMOUS, -1, 0);
	if (area == MAP_FAILED) {
		errno = ENOMEM;
		return NULL;
	}
	*r_bytes = bytes;
	return area;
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
