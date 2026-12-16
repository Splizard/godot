# Direct3D 12 on the Xbox Series X and S

What the Direct3D 12 driver has for the console, when the engine for Windows is
built with `xbox=yes` (see `platform/xbox`). Nothing of Microsoft's console SDK
(the GDK's Xbox extensions) is used, or was looked at: the console's Direct3D 12
is the first version of the PC's with methods of its own, and what is here is
where those are, of what is known publicly of titles' programs.

- `d3d12_xbox_builders.py` makes the console's `d3d12.h` of the PC's as the
  engine is built (`d3d12_xbox.gen.h`): the same interfaces, with a few methods
  of the console's between and after those of the PC. The later versions of the
  interfaces are not used, as where their methods are is not known. The driver
  goes without what needs them: enhanced barriers, variable rate shading,
  multiview and depth bounds.
- `xbox_graphics.cpp` makes the device, stands in for the adapter of DXGI (there
  is none), and has the screen: pictures that are presented with the frame that
  the console has begun.

With the GDK, its own header is what should be used in the place of the first.

## Shaders

They are compiled to DXIL when a project is exported, by any editor and with no
GPU (`--headless --rendering-driver d3d12`), and by the engine itself for those
that a project makes as it runs. Both use the part of Mesa in `thirdparty/mesa`
(built by `drivers/mesa`), with `D3D12_BUILTIN_COMPILER` defined, and not the
libraries that the driver for Windows links. `root_signature_d3d12.cpp` writes
root signatures, in place of `D3D12.dll`.

Whether a console takes DXIL made without the GDK's own shader compiler has not
been tried. Nothing here calls that compiler.

## Emulator

This has run in ScarlettX, on Windows, and not on a console. That leaves out
what it has not seen titles use, and where the driver finds itself in it
(`xbox_is_emulated`) it goes without: buffers are cleared by copies, textures as
render targets, and there is no MSAA. Indirect draws and dispatches do nothing
there (SDFGI uses some), and GPU times are zero.
