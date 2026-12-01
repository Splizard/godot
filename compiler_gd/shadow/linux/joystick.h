// What SDL uses of Linux's linux/joystick.h, for cmd/cc.
#ifndef _COMPILER_GD_LINUX_JOYSTICK_H
#define _COMPILER_GD_LINUX_JOYSTICK_H
#include "input.h"
#define JS_EVENT_BUTTON 0x01
#define JS_EVENT_AXIS 0x02
#define JS_EVENT_INIT 0x80
struct js_event {
	__u32 time;
	__s16 value;
	__u8 type;
	__u8 number;
};
#define JSIOCGVERSION _IOR('j', 0x01, __u32)
#define JSIOCGAXES _IOR('j', 0x11, __u8)
#define JSIOCGBUTTONS _IOR('j', 0x12, __u8)
#define JSIOCGNAME(len) _IOC(_IOC_READ, 'j', 0x13, len)
#define JSIOCGAXMAP _IOR('j', 0x32, __u8[ABS_CNT])
#define JSIOCGBTNMAP _IOR('j', 0x34, __u16[KEY_MAX - BTN_MISC + 1])
#endif
