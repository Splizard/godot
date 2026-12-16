/**************************************************************************/
/*  xbox_graphics.h                                                       */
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

// The parts of Direct3D 12 that are the Xbox's own: how a device is made, and
// the screen, which there is no DXGI for.

#include <drivers/d3d12/godot_d3dx12.h>

#include <dxgi1_6.h>
#include <wrl/client.h>

// The console's one device. `p_library` is the console's Direct3D 12.
HRESULT xbox_create_device(HMODULE p_library, ID3D12Device **r_device);

// Whether that library is ScarlettX's, an emulator of the console. It leaves
// out what it has not seen a title use, which the driver then goes without:
// clears of resources that a shader writes to, and resolves.
bool xbox_is_emulated(HMODULE p_library);

// What the allocator and the driver ask of the GPU that the device is of.
IDXGIAdapter1 *xbox_create_adapter();

// The pictures that go to the console's screen: what a swap chain of DXGI's is
// to the driver, by the names of the methods that it calls.
class XboxSwapChain {
	ULONG references = 1;

	ID3D12Device *device = nullptr;
	ID3D12CommandQueue *queue = nullptr;
	DXGI_SWAP_CHAIN_DESC1 desc = {};
	ID3D12Resource *buffers[DXGI_MAX_SWAP_CHAIN_BUFFERS] = {};
	UINT current = 0;

	// The frame that the console has begun, which the next picture is of.
	UINT64 token = 0;
	bool has_token = false;

	HRESULT _create_buffers();
	void _release_buffers();

public:
	ULONG AddRef();
	ULONG Release();

	HRESULT GetDesc1(DXGI_SWAP_CHAIN_DESC1 *r_desc);
	HRESULT GetBuffer(UINT p_index, REFIID p_iid, void **r_buffer);
	HRESULT ResizeBuffers(UINT p_count, UINT p_width, UINT p_height, DXGI_FORMAT p_format, UINT p_flags);
	HRESULT SetColorSpace1(DXGI_COLOR_SPACE_TYPE p_color_space);
	// (waits for the console to begin a frame, if it has not.)
	UINT GetCurrentBackBufferIndex();
	HRESULT Present(UINT p_sync_interval, UINT p_flags);

	// (let go of with Release.)
	XboxSwapChain(ID3D12Device *p_device, ID3D12CommandQueue *p_queue);
	~XboxSwapChain();
	// (what makes the pictures, once.)
	HRESULT initialize(const DXGI_SWAP_CHAIN_DESC1 &p_desc);
};
