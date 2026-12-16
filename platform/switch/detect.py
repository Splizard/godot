import os
from typing import TYPE_CHECKING

from platform_methods import validate_arch

if TYPE_CHECKING:
    from SCons.Script.SConscript import SConsEnvironment


def get_name():
    return "Switch"


def can_build():
    # The homebrew toolchain (devkitA64 and libnx), where devkitPro puts it.
    return os.path.isdir(os.path.join(os.environ.get("DEVKITPRO", ""), "libnx"))


def get_opts():
    from SCons.Variables import BoolVariable

    return [
        # The emulators draw less than the console does of what nouveau asks
        # for: with this, the engine draws in the ways that they do draw.
        BoolVariable("switch_emulator", "Draw in the ways that the Switch's emulators can", False),
    ]


def get_doc_classes():
    return [
        "EditorExportPlatformSwitch",
    ]


def get_doc_path():
    return "doc_classes"


def get_flags():
    return {
        "arch": "arm64",
        "target": "template_debug",
        "supported": ["library"],
        "opengl3": True,
        "vulkan": False,
        "d3d12": False,
        "metal": False,
        "use_volk": False,
        "builtin_pcre2_with_jit": False,
        "disable_path_overrides": False,
        # What needs a system that this is not, or has not been tried on it.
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
    validate_arch(env["arch"], get_name(), ["arm64"])

    devkitpro = os.environ["DEVKITPRO"]
    libnx = os.path.join(devkitpro, "libnx")
    portlibs = os.path.join(devkitpro, "portlibs", "switch")
    tools = os.path.join(devkitpro, "devkitA64", "bin")

    env["ENV"]["DEVKITPRO"] = devkitpro  # switch.specs names it.
    env.PrependENVPath("PATH", tools)
    env.PrependENVPath("PATH", os.path.join(devkitpro, "tools", "bin"))
    prefix = "aarch64-none-elf-"
    env["CC"] = prefix + "gcc"
    env["CXX"] = prefix + "g++"
    env["AR"] = prefix + "gcc-ar"
    env["RANLIB"] = prefix + "gcc-ranlib"
    env["AS"] = prefix + "as"
    env["LINK"] = prefix + "g++"
    env["PROGSUFFIX"] = ".elf"

    arch = ["-march=armv8-a+crc+crypto", "-mtune=cortex-a57", "-mtp=soft", "-fPIE"]
    env.Append(CCFLAGS=arch + ["-ffunction-sections", "-fdata-sections"])
    env.Append(ASFLAGS=arch)
    env.Append(LINKFLAGS=arch + ["-specs=" + os.path.join(libnx, "switch.specs"), "-Wl,--gc-sections"])

    # (shim has the headers that the C library has none of, and posix_switch.h
    # what they declare, which every file is compiled with.)
    env.Append(CPPPATH=["#platform/switch", "#platform/switch/shim", os.path.join(portlibs, "include"), os.path.join(libnx, "include")])
    env.Append(CCFLAGS=["-include", "platform/switch/posix_switch.h"])
    env.Append(LIBPATH=[os.path.join(portlibs, "lib"), os.path.join(libnx, "lib")])

    env.Append(
        CPPDEFINES=[
            "__SWITCH__",
            "SWITCH_ENABLED",
            "UNIX_ENABLED",
            "PTHREAD_NO_RENAME",
            ("_FILE_OFFSET_BITS", 64),
            ("TF_PSA_CRYPTO_USER_CONFIG_FILE", '\\"platform/switch/psa_config_switch.h\\"'),
            ("MBEDTLS_USER_CONFIG_FILE", '\\"platform/switch/mbedtls_config_switch.h\\"'),
        ]
    )

    if env["switch_emulator"]:
        env.Append(CPPDEFINES=["SWITCH_EMULATOR_ENABLED"])

    if env["opengl3"]:
        env.Append(CPPDEFINES=["GLES3_ENABLED"])
        env.Append(LIBS=["EGL", "GLESv2", "glapi", "drm_nouveau"])

    env.Append(LIBS=["nx", "m"])
