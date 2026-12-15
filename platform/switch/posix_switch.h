/**************************************************************************/
/*  posix_switch.h                                                        */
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

// What the engine and its libraries use of POSIX that the homebrew C library
// (newlib) does not declare. It is included before every source file, and
// the headers in shim/ that newlib has none of include it. A program there
// is the only one, with nothing to load into it and one network interface:
// each of these fails or says that there is nothing (posix_switch.c).

#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

// <dlfcn.h>
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_LOCAL 0
#define RTLD_NEXT ((void *)-1)
void *dlopen(const char *p_path, int p_mode);
void *dlsym(void *p_handle, const char *p_name);
int dlclose(void *p_handle);
char *dlerror(void);

// <sys/resource.h>
#ifndef RLIMIT_STACK
#define RLIMIT_STACK 3
typedef unsigned long rlim_t;
struct rlimit {
	rlim_t rlim_cur;
	rlim_t rlim_max;
};
int getrlimit(int p_resource, struct rlimit *r_limit);
#endif

// <net/if.h> and <netinet/in.h>
#ifndef IF_NAMESIZE
#define IF_NAMESIZE 16
#endif
char *if_indextoname(unsigned int p_index, char *r_name);
unsigned int if_nametoindex(const char *p_name);
#ifndef IPV6_JOIN_GROUP
#define IPV6_JOIN_GROUP 12
#define IPV6_LEAVE_GROUP 13
#endif
#ifndef SWITCH_HAS_IPV6_MREQ
#define SWITCH_HAS_IPV6_MREQ
struct ipv6_mreq {
	struct in6_addr ipv6mr_multiaddr;
	unsigned int ipv6mr_interface;
};
#endif

// <ifaddrs.h>
struct ifaddrs {
	struct ifaddrs *ifa_next;
	char *ifa_name;
	unsigned int ifa_flags;
	struct sockaddr *ifa_addr;
	struct sockaddr *ifa_netmask;
	struct sockaddr *ifa_broadaddr;
	void *ifa_data;
};
int getifaddrs(struct ifaddrs **r_addresses);
void freeifaddrs(struct ifaddrs *p_addresses);

// <sys/un.h>
#ifndef AF_UNIX
#define AF_UNIX 1
#endif
#ifndef PF_UNIX
#define PF_UNIX AF_UNIX
#endif
struct sockaddr_un {
	sa_family_t sun_family;
	char sun_path[108];
};

// <sys/xattr.h>
ssize_t getxattr(const char *p_path, const char *p_name, void *r_value, size_t p_size);
int setxattr(const char *p_path, const char *p_name, const void *p_value, size_t p_size, int p_flags);
int removexattr(const char *p_path, const char *p_name);
ssize_t listxattr(const char *p_path, char *r_list, size_t p_size);

// <syslog.h>
#define LOG_ERR 3
#define LOG_WARNING 4
#define LOG_INFO 6
void syslog(int p_priority, const char *p_format, ...);
void vsyslog(int p_priority, const char *p_format, __builtin_va_list p_arguments);

#ifdef __cplusplus
}
#endif

// newlib's <ctype.h> has a macro named _S, which libstdc++'s <locale> needs
// and thirdparty/manifold names a variable: once <locale> has been read, C++
// is without it (as the Switch platform by Bavv does, see README.md).
#include <ctype.h>
#ifdef __cplusplus
#include <locale>
#undef _S
#endif
