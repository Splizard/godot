/**************************************************************************/
/*  posix_switch.c                                                        */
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

#include "posix_switch.h"

#include <errno.h>
#include <malloc.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

void *dlopen(const char *p_path, int p_mode) {
	return NULL;
}

void *dlsym(void *p_handle, const char *p_name) {
	return NULL;
}

int dlclose(void *p_handle) {
	return -1;
}

char *dlerror(void) {
	return "a program on this system has no libraries to load";
}

int getrlimit(int p_resource, struct rlimit *r_limit) {
	errno = ENOSYS;
	return -1;
}

// There are no other processes, nor pipes to them, nor signals.

pid_t waitpid(pid_t p_pid, int *r_status, int p_options) {
	errno = ECHILD;
	return -1;
}

int pipe(int r_descriptors[2]) {
	errno = ENOSYS;
	return -1;
}

int execvp(const char *p_file, char *const p_arguments[]) {
	errno = ENOSYS;
	return -1;
}

pid_t setsid(void) {
	errno = ENOSYS;
	return -1;
}

int sigaction(int p_signal, const struct sigaction *p_action, struct sigaction *r_old) {
	errno = ENOSYS;
	return -1;
}

FILE *popen(const char *p_command, const char *p_mode) {
	errno = ENOSYS;
	return NULL;
}

int pclose(FILE *p_stream) {
	errno = ENOSYS;
	return -1;
}

int mkfifo(const char *p_path, mode_t p_mode) {
	errno = ENOSYS;
	return -1;
}

int getifaddrs(struct ifaddrs **r_addresses) {
	*r_addresses = NULL;
	return 0;
}

void freeifaddrs(struct ifaddrs *p_addresses) {
}

char *if_indextoname(unsigned int p_index, char *r_name) {
	snprintf(r_name, IF_NAMESIZE, "nx%u", p_index);
	return r_name;
}

unsigned int if_nametoindex(const char *p_name) {
	return 0;
}

ssize_t getxattr(const char *p_path, const char *p_name, void *r_value, size_t p_size) {
	errno = ENOTSUP;
	return -1;
}

int setxattr(const char *p_path, const char *p_name, const void *p_value, size_t p_size, int p_flags) {
	errno = ENOTSUP;
	return -1;
}

int removexattr(const char *p_path, const char *p_name) {
	errno = ENOTSUP;
	return -1;
}

ssize_t listxattr(const char *p_path, char *r_list, size_t p_size) {
	errno = ENOTSUP;
	return -1;
}

void syslog(int p_priority, const char *p_format, ...) {
}

void vsyslog(int p_priority, const char *p_format, va_list p_arguments) {
}

// The clock that mbedtls is built to take from the platform
// (mbedtls_config_switch.h).

int64_t mbedtls_ms_time(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int posix_memalign(void **r_memory, size_t p_alignment, size_t p_size) {
	void *memory = memalign(p_alignment, p_size);
	if (!memory) {
		return ENOMEM;
	}
	*r_memory = memory;
	return 0;
}
