import os
from typing import TYPE_CHECKING

from platform_methods import validate_arch

if TYPE_CHECKING:
    from SCons.Script.SConscript import SConsEnvironment


def get_name():
    return "PS5"


def can_build():
    # The OpenOrbis toolchain: its headers and libraries, for the host's clang.
    return os.path.isfile(os.path.join(os.environ.get("OO_PS4_TOOLCHAIN", ""), "link.x"))


def get_opts():
    from SCons.Variables import BoolVariable

    return [
        BoolVariable("ps5_emulator", "Have what the PS5's emulators lack of the system", False),
    ]


def get_doc_classes():
    return [
        "EditorExportPlatformPS5",
    ]


def get_doc_path():
    return "doc_classes"


def get_flags():
    return {
        "arch": "x86_64",
        "target": "template_debug",
        "supported": ["library", "agc"],
        "library_type": "static_library",
        "opengl3": False,
        "vulkan": False,
        "d3d12": False,
        "metal": False,
        "agc": True,
        "use_volk": False,
        # (no program writes code for itself to run on a console.)
        "builtin_pcre2_with_jit": False,
        "disable_path_overrides": False,
        "module_raycast_enabled": False,
        "module_jolt_physics_enabled": False,
        "module_lightmapper_rd_enabled": False,
        "module_openxr_enabled": False,
        "module_webxr_enabled": False,
        "module_mobile_vr_enabled": False,
        "module_camera_enabled": False,
        "module_mono_enabled": False,
    }


def configure(env: "SConsEnvironment"):
    validate_arch(env["arch"], get_name(), ["x86_64"])

    toolchain = os.environ["OO_PS4_TOOLCHAIN"]

    env["CC"] = "clang"
    env["CXX"] = "clang++"
    env["AR"] = "llvm-ar"
    env["RANLIB"] = "llvm-ranlib"
    env["LINK"] = "clang++"

    # What the toolchain's own rules compile with: the system is of FreeBSD,
    # and a program is loaded wherever there is room.
    target = ["--target=x86_64-pc-freebsd12-elf", "-fPIC", "-funwind-tables"]
    env.Append(CCFLAGS=target + ["-isysroot", toolchain, "-isystem", os.path.join(toolchain, "include")])
    env.Append(CXXFLAGS=["-isystem", os.path.join(toolchain, "include", "c++", "v1")])
    env.Append(ASFLAGS=target)
    env.Append(CCFLAGS=["-ffunction-sections", "-fdata-sections"])
    # The compiler makes a call of wcslen out of a loop that measures a string
    # of 32-bit characters, as the engine's own does, and the C library's
    # wcslen measures one of 16-bit characters, as the system's does.
    env.Append(CCFLAGS=["-fno-builtin-wcslen"])

    env.Append(CPPPATH=["#platform/ps5", "#platform/ps5/shim"])
    env.Append(CCFLAGS=["-include", "platform/ps5/posix_ps5.h"])
    env.Append(CPPDEFINES=["PS5_ENABLED", "UNIX_ENABLED", "_GNU_SOURCE", ("_FILE_OFFSET_BITS", 64)])
    if env["ps5_emulator"]:
        env.Append(CPPDEFINES=["PS5_EMULATOR_ENABLED"])

    # The console's own graphics library, for the renderers that draw with a
    # RenderingDevice (SConstruct defines RD_ENABLED with them).
    if env["agc"]:
        env.Append(CPPDEFINES=["AGC_ENABLED"])
