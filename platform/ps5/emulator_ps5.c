/**************************************************************************/
/*  emulator_ps5.c                                                        */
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

// What the console's emulators have not of the system, that the C library
// or the engine cannot do without: a build for one has these in the
// system's place (ps5_emulator=yes), and a build for the console has not.

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

// The C library reads a file through readv, for its own buffer and the
// caller's at once.
ssize_t _readv(int p_file, const struct iovec *p_parts, int p_count) {
	ssize_t total = 0;
	for (int i = 0; i < p_count; i++) {
		if (p_parts[i].iov_len == 0) {
			continue;
		}
		ssize_t n = read(p_file, p_parts[i].iov_base, p_parts[i].iov_len);
		if (n < 0) {
			return total > 0 ? total : n;
		}
		total += n;
		if ((size_t)n < p_parts[i].iov_len) {
			break;
		}
	}
	return total;
}

// and writes one through writev, likewise.
ssize_t _writev(int p_file, const struct iovec *p_parts, int p_count) {
	ssize_t total = 0;
	for (int i = 0; i < p_count; i++) {
		if (p_parts[i].iov_len == 0) {
			continue;
		}
		ssize_t n = write(p_file, p_parts[i].iov_base, p_parts[i].iov_len);
		if (n < 0) {
			return total > 0 ? total : n;
		}
		total += n;
		if ((size_t)n < p_parts[i].iov_len) {
			break;
		}
	}
	return total;
}

// Whether a file is there is asked of what tells its size and kind.
int access(const char *p_path, int p_mode) {
	struct stat info;
	return stat(p_path, &info);
}

// A program has no directory that it is in: it is kept here, and begins as
// the program's own files.
static char directory[1024] = "/app0";

char *getcwd(char *r_buffer, size_t p_size) {
	if (!r_buffer || strlen(directory) + 1 > p_size) {
		errno = ERANGE;
		return NULL;
	}
	strcpy(r_buffer, directory);
	return r_buffer;
}

int chdir(const char *p_path) {
	if (!p_path || p_path[0] != '/' || strlen(p_path) + 1 > sizeof(directory)) {
		errno = ENOENT;
		return -1;
	}
	if (access(p_path, F_OK) != 0) {
		return -1;
	}
	strcpy(directory, p_path);
	return 0;
}

// A condition that was never waited on is nothing yet to the system (it
// makes one at its first use), and an emulator has no ending of nothing.
int scePthreadCondDestroy(void **p_condition);
int scePthreadMutexDestroy(void **p_mutex);

int pthread_cond_destroy(void *p_condition) {
	if (p_condition == NULL || *(void **)p_condition == NULL) {
		return 0;
	}
	return scePthreadCondDestroy((void **)p_condition) ? EINVAL : 0;
}

// (nor of a mutex that was never locked.)
int pthread_mutex_destroy(void *p_mutex) {
	if (p_mutex == NULL || *(void **)p_mutex == NULL) {
		return 0;
	}
	return scePthreadMutexDestroy((void **)p_mutex) ? EINVAL : 0;
}
