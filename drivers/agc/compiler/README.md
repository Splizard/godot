# The shader compiler of the AGC driver

A PlayStation 5's GPU runs machine code, that of an AMD RDNA2, and its system
has no compiler of shaders for a program to call. This is one: it is given the
SPIR-V of a shader's stages and what the shader binds, and makes each stage's
machine code with what the code expects of whoever runs it: which registers it
wants what in, and where in the tables of descriptors each uniform is.

It is the part of Mesa that does that for AMD's GPUs on Linux: the SPIR-V
reader, NIR, the passes of the RADV driver, and ACO. They are in
`thirdparty/mesa`, as Mesa has them but for a patch. `agc_compiler.c` is what
calls them, in the order and with the options that RADV does, and `radv/` has
what is left of RADV's own headers. There is no Vulkan driver in it: it reads
nothing of the environment, writes no files, and any number of threads may
compile at once. `agc_compiler.h` says what a request is and what comes back.

It is compiled into two programs:

- the editor, on any host (the build option `agc_shader_container`; not with
  Visual Studio's compiler), which bakes the shaders of an export for the
  `agc` driver;
- the engine for the console, for the shaders that a project makes as it
  runs. The SPIR-V comes from the engine's own glslang, on the console too.

`RenderingShaderContainerAGC`, in the directory above, calls it in both, and
keeps what it makes in the form that `agc_shader.h` describes.

A thread that compiles needs a stack of some hundreds of KiB.

## What the code is compiled for

Nothing of a pipeline's state is known when a shader is compiled, so:

- a vertex stage does not fetch its vertex: the driver puts code of its own
  before it, for the vertex format that is drawn;
- every colour is written as four floats of 32 bits, whatever the format of
  what is drawn to;
- one sample for each pixel, and no alpha to coverage;
- specialization constants are not constants: the code reads them as it
  runs, from a uniform buffer in a set after the shader's own, which the
  driver makes for each pipeline with the values that the pipeline asks for
  (`AGC_SHADER_LAYOUT_FLAG_CONSTANTS` in `agc_shader.h`). Mesa is patched to
  compile them so (`vtn_runtime_spec_ssa`): a constant of 32 bits or a
  boolean, and what one instruction works out of such. Where a value has to
  be known when the code is compiled (the size of an array, an offset given
  to a texture fetch), it is the one in the shader's source.

Only vertex, fragment and compute stages are compiled.

## Emulators

An engine that is built with `ps5_emulator=yes`, and an export whose preset has
`shader_baker/emulator`, compile for an emulator of the console that lacks
instructions (`AGCCompilerRequest::emulated_gpu`): the code has no multiply
that makes zero of zero times anything (the GPU's `v_mul_legacy_f32`, which a
power and a sign are otherwise compiled to), no `s_or_saveexec`, no
`v_mad_u32_u16`, no `v_swap_b32` and no add or subtract of integers that clamps
what it makes (which a division by a constant is otherwise compiled to), no
instruction that writes a part of a register (a shift whose result is masked
to a byte), and a pixel shader takes 11 bits of what it is given as the layer
it draws to (13 otherwise), and a texture that is one of an array, chosen where
the shader runs, is read by a branch for each of the array's. Zero to the power
of zero is then not a number, where it is one otherwise, so it is not for code
that a console runs.
