# PS5 platform port

This folder contains the engine's port to the PlayStation 5 as a homebrew
program. It is built with the [OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)
toolchain (its headers and libraries, for the host's clang), which is the
PlayStation 4's: nothing of Sony's own SDK is used, and the port has only been
run in an emulator.

## Building

With `OO_PS4_TOOLCHAIN` set to the toolchain and clang, lld and the LLVM tools
installed:

```
scons platform=ps5 target=template_release
```

builds the engine as a library (`bin/libgodot.ps5.template_release.x86_64.a`,
see `core/extension/libgodot.h`), which the toolchain's own tools link a
program with (`ld.lld` with its `link.x`, then `create-fself`). The project is
read from the program's own files (`/app0`).

`ps5_emulator=yes` has what the console's emulators lack of the system (how the
C library reads and writes a file, and a current directory), in its place.

## What is here

The engine runs headless: there is no screen, sound or controller yet. Files
work, with `user://` in `/data/godot` or, where there is no `/data`, in the
program's download data (`/download0/godot`).

`posix_ps5.c` has what the toolchain's C library lacks or has otherwise than
the system: the monotonic clock's number, `lstat`, and what a thread's own
variables are destroyed with. The engine is compiled with
`-fno-builtin-wcslen`, as the C library's wide characters are of 16 bits and
the compiler's are of 32.
