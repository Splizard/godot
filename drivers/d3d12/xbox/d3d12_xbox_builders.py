"""Makes the Xbox's Direct3D 12 header of the PC's, when the engine is built.

The console's interfaces are the PC's of the first version, with a few methods
more, so that what comes after those is at another place. What is here is only
where the methods are, and the few of the console's own that the driver calls:
see README.md."""

import os
import re

from misc.utility.scons_hints import *

import methods


def reserved(interface, first, count):
    return "".join(
        f"        virtual void STDMETHODCALLTYPE Reserved{first + i}( void) = 0;\n" for i in range(count)
    )


def patch(text, pattern, replacement):
    text, count = re.subn(pattern, lambda match: replacement(match), text, count=1, flags=re.DOTALL)
    if count != 1:
        raise ValueError(f"d3d12.h is not as it was: {pattern}")
    return text


def in_class(name, text, change):
    """Has `change` make the new text of what a class declares."""
    start = text.index(f"    {name} : public ")
    end = text.index("    };", start)
    return text[:start] + change(text[start:end]) + text[end:]


def command_list(text):
    # Four methods of the console's are before this one.
    return patch(
        text,
        r"        virtual void STDMETHODCALLTYPE SetDescriptorHeaps\(",
        lambda m: reserved("ID3D12GraphicsCommandList", 28, 4) + m[0],
    )


def command_queue(text):
    return (
        text.rstrip(" ")
        + reserved("ID3D12CommandQueue", 19, 11)
        + """        virtual HRESULT STDMETHODCALLTYPE PresentX(
            UINT PlaneCount,
            const XboxPresentPlane *pPlanes,
            const void *pParameters) = 0;
"""
    )


def device(text):
    return (
        text.rstrip(" ")
        + reserved("ID3D12Device", 44, 34)
        + """        virtual HRESULT STDMETHODCALLTYPE SetFrameIntervalX(
            IUnknown *pOutput,
            UINT IntervalMicroseconds,
            UINT Frames,
            UINT Flags) = 0;
        virtual HRESULT STDMETHODCALLTYPE ScheduleFrameEventX(
            UINT Type,
            UINT OffsetMicroseconds,
            const void *pAncillaryData,
            UINT Flags) = 0;
        virtual HRESULT STDMETHODCALLTYPE WaitFrameEventX(
            UINT Type,
            UINT TimeoutMilliseconds,
            const void *pAncillaryData,
            UINT Flags,
            UINT64 *pToken) = 0;
"""
    )


def descriptor_heap(text):
    # (these return what they return as a number: not in memory of the caller's,
    # as the PC's do.)
    for kind in ["CPU", "GPU"]:
        text = patch(
            text,
            rf"#if defined\(_MSC_VER\)[^#]*Get{kind}DescriptorHandleForHeapStart[^#]*#else.*?#endif",
            lambda m: f"""        virtual UINT64 STDMETHODCALLTYPE Get{kind}HeapStart( void) = 0;
#if defined(_MSC_VER) || !defined(_WIN32)
        D3D12_{kind}_DESCRIPTOR_HANDLE Get{kind}DescriptorHandleForHeapStart( void) {{
            D3D12_{kind}_DESCRIPTOR_HANDLE handle;
            handle.ptr = Get{kind}HeapStart();
            return handle;
        }}
#else
        D3D12_{kind}_DESCRIPTOR_HANDLE *Get{kind}DescriptorHandleForHeapStart( D3D12_{kind}_DESCRIPTOR_HANDLE *RetVal) {{
            RetVal->ptr = Get{kind}HeapStart();
            return RetVal;
        }}
#endif""",
        )
    return text


def make_d3d12_xbox_header(target, source, env):
    with open(str(source[0]), encoding="utf-8") as file:
        text = file.read()

    text = in_class("ID3D12DescriptorHeap", text, descriptor_heap)
    text = in_class("ID3D12GraphicsCommandList", text, command_list)
    text = in_class("ID3D12CommandQueue", text, command_queue)
    text = in_class("ID3D12Device", text, device)
    text = patch(
        text,
        r"#ifndef __ID3D12CommandQueue_INTERFACE_DEFINED__",
        lambda m: """/* One of the layers of a picture: which frame it is of, and what it is. */
typedef struct XboxPresentPlane
    {
    UINT64 Token;
    UINT64 ResourceCount;
    ID3D12Resource *const *ppResources;
    UINT64 Rest[ 16 ];
    } 	XboxPresentPlane;

"""
        + m[0],
    )
    # (the headers beside the PC's, and not those of the same names that a compiler has.)
    directory = os.path.dirname(str(source[0]))
    for name in re.findall(r'^#include "(\w+\.h)"', text, flags=re.MULTILINE):
        if os.path.exists(os.path.join(directory, name)):
            text = text.replace(f'#include "{name}"', f'#include "thirdparty/directx_headers/include/directx/{name}"')
    # Nothing is to ask for a later version of the device: it is not known which
    # of those the console's answers to, and their methods are not where the PC's
    # are. (The allocator does for the ones that are defined, but the first, of
    # which it uses nothing that the driver asks for.)
    for version in range(2, 15):
        text += f"#undef __ID3D12Device{version}_INTERFACE_DEFINED__\n"

    with methods.generated_wrapper(str(target[0])) as file:
        file.write(text)
