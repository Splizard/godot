# agcsc: the shader compiler of the AGC driver

A PlayStation 5 compiles no shaders: its GPU runs machine code (that of an AMD
RDNA2), and a project's shaders have to be that code before they are on the
console. `agcsc` makes it on the machine that exports the project. It is given
the SPIR-V of a shader's stages and what the shader binds, and leaves each
stage's machine code with what the code expects of whoever runs it: which
registers it wants what in, and where in the tables of descriptors each
uniform is.

It does not compile anything itself. It makes a Vulkan pipeline of the stages
on Mesa's RADV driver, which is told to be a GPU of the console's kind that is
not there (a "Navi 21" with no hardware behind it), and RADV's compiler, ACO,
does the work. RADV is patched (`mesa.patch`) to write out the code and the
facts as it makes them.

The editor runs it when it bakes the shaders of an export for the `agc`
driver (`RenderingShaderContainerAGC`, in the directory above), and keeps what
it leaves in the form that `agc_shader.h` describes.

## Building

The patched driver, from Mesa 25.3.1:

    git clone --depth 1 --branch mesa-25.3.1 https://gitlab.freedesktop.org/mesa/mesa.git
    git -C mesa apply /path/to/drivers/agc/compiler/mesa.patch
    meson setup mesa/build mesa -Dbuildtype=release -Dvulkan-drivers=amd -Dgallium-drivers= \
        -Dplatforms= -Dllvm=disabled -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false \
        -Dgles1=disabled -Dgles2=disabled -Dvideo-codecs= -Dtools= -Dbuild-tests=false \
        -Dxmlconfig=disabled -Dzstd=enabled
    ninja -C mesa/build

This leaves `mesa/build/src/amd/vulkan/libvulkan_radeon.so` and, beside it,
`radeon_devenv_icd.x86_64.json`, the file that tells a Vulkan loader of it.

The tool, which needs the Vulkan headers and loader:

    cc -O1 -o agcsc agcsc.c -lvulkan

## Running

    AGCSC_ICD=/path/to/radeon_devenv_icd.x86_64.json agcsc <request file> <output directory>

The top of `agcsc.c` says what a request is and what the output is.

- `AGCSC_ICD` names the patched driver's `.json` file. The tool gives it to
  the Vulkan loader as the only driver there is (`VK_DRIVER_FILES`), so the
  machine's own drivers are left to the programs that need them. Without it
  the loader's own choice of drivers is used, and the tool fails if the
  patched one is not among them.
- The tool sets the rest of what the patched driver reads from its
  environment (a variable that is already set is left as it is, but the
  first):
  - `RADV_DUMP_CODE_DIR`, the output directory: where the driver writes;
  - `RADV_FORCE_FAMILY=navi21`: be that GPU, with no hardware;
  - `RADV_NULL_ADDRLIB=1`: have what lays pictures out, though there is no
    hardware to ask about;
  - `RADV_ADDRESS32_HI=2`: the high 32 bits of every address that a shader is
    given the low 32 bits of (`AGC_SHADER_ADDRESS_HIGH` in `agc_shader.h`:
    the driver keeps what shaders point to in that range);
  - `RADV_DEBUG=nocache,nonggc` and `MESA_SHADER_CACHE_DISABLE=1`: compile
    every time, and do not compile in the culling of primitives;
  - `RADV_SPEC_CONSTANT_SET`, for a request with a `constants` line: the set
    that the code reads the shader's specialization constants from.

One more variable is for whoever runs the tool to set, and only for an
emulator of the console that lacks instructions: with `RADV_EMULATED_GPU=1`
the code has no multiply that makes zero of zero times anything (the GPU's
`v_mul_legacy_f32`, which a power and a sign are otherwise compiled to), no
`s_or_saveexec`, no `v_mad_u32_u16`, no `v_swap_b32` and no add or subtract
of integers that clamps what it makes (which a division by a constant is
otherwise compiled to), no instruction that writes a part of a register (a
shift whose result is masked to a byte), and a pixel shader takes 11 bits of
what it is given as the layer it draws to (13 otherwise), and a texture that is
one of an array, chosen where the shader runs, is read by a branch for each
of the array's. Zero to the power of zero is then not
a number, where it is one without the variable, so it is not for code that a
console runs.

The editor finds the tool by the environment variable
`GODOT_AGC_SHADER_COMPILER`, the path of the executable, and runs it with its
own environment, so `AGCSC_ICD` is to be set for the editor too. With
`GODOT_AGC_SHADER_KEEP_FAILED` set to a directory, the request and the output
of every shader that the tool fails to compile are kept there (with
`GODOT_AGC_SHADER_KEEP`, those of every shader).

## What the code is compiled for

Nothing of a pipeline's state is known when a shader is baked, so:

- a vertex stage does not fetch its vertex: the driver puts code of its own
  before it, for the vertex format that is drawn;
- every colour is written as four floats of 32 bits, whatever the format of
  what is drawn to;
- one sample for each pixel, and no alpha to coverage;
- specialization constants are not constants: the code reads them as it
  runs, from a uniform buffer in a set after the shader's own, which the
  driver makes for each pipeline with the values that the pipeline asks for
  (`AGC_SHADER_LAYOUT_FLAG_CONSTANTS` in `agc_shader.h`). RADV is patched to
  compile them so (`vtn_runtime_spec_ssa`): a constant of 32 bits or a
  boolean, and what one instruction works out of such. Where a value has to
  be known when the code is compiled (the size of an array, an offset given
  to a texture fetch), it is the one in the shader's source.

Only vertex, fragment and compute stages are compiled.
