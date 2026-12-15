# Switch platform port

This folder contains the engine's port to the Nintendo Switch as a homebrew
program, built with [devkitPro](https://devkitpro.org)'s devkitA64 and libnx.
It is not a port for Nintendo's own SDK, and nothing of that SDK is used.

## Building

With devkitPro's `switch-dev`, `switch-mesa`, `switch-glad` and
`switch-libdrm_nouveau` packages installed and `DEVKITPRO` set:

```
scons platform=switch target=template_release
```

builds `bin/godot.switch.template_release.arm64.elf`, which `elf2nro` makes an
`.nro` of, with the project as its packed files (`--romfsdir`): the program
starts in them. `library_type=static_library` builds the engine as a library
(`core/extension/libgodot.h`), for a program that has its own entry point.

`switch_emulator=yes` draws in the ways that the console's emulators can, at
the cost of drawing a canvas's instances one at a time. A build for the console
itself does not need it.

## What is here

- OpenGL ES 3 through Mesa (the Compatibility renderer), at 1920x1080 in the
  dock and 1280x720 in the hand.
- The console's controllers, as joypads with the engine's own layout, and its
  touch screen.
- Sound, through the system's `audout`.
- Files, with `user://` on the SD card (`sdmc:/switch/godot/data`), threads
  and sockets.

`nx.h` is everything that the platform uses of libnx, whose header cannot be
included beside the engine's (both name a `Thread` and a `Mutex`).

## Credit

[godot-platform-switch](https://github.com/bavvtm/godot-platform-switch) (MIT)
is a port of the engine to the same toolchain that runs on the console itself.
This port was written against the engine's 4.8 with it as the reference for
what works there: how the controllers are configured and their buttons mapped,
how the system's sound is given its buffers, and the options that Mesa's EGL
needs.
