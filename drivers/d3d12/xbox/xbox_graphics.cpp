/**************************************************************************/
/*  xbox_graphics.cpp                                                     */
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

#include "xbox_graphics.h"

#include "core/os/memory.h"
#include "core/string/print_string.h"
#include "core/variant/variant.h"

#if !defined(_MSC_VER)
#include <guiddef.h>

#include <thirdparty/directx_headers/include/dxguids/dxguids.h>
#endif

// How long a frame is when nothing is dropped: the screen's 60 Hz.
static const UINT FRAME_MICROSECONDS = 16667;

// The event that a frame begins with.
static const UINT FRAME_EVENT_ORIGIN = 0;

/****************/
/**** DEVICE ****/
/****************/

HRESULT xbox_create_device(HMODULE p_library, ID3D12Device **r_device) {
	// (the first is the version of the structures that follow, and the rest
	// are what may be asked of the device's memory: nothing is.)
	struct Parameters {
		UINT32 version = 0;
		UINT32 flags = 0;
		UINT32 sizes[4] = {};
	};
	typedef HRESULT(WINAPI * PFN_D3D12_XBOX_CREATE_DEVICE)(IUnknown *, const Parameters *, REFIID, void **);
	PFN_D3D12_XBOX_CREATE_DEVICE create = (PFN_D3D12_XBOX_CREATE_DEVICE)(void *)GetProcAddress(p_library, "D3D12XboxCreateDevice");
	ERR_FAIL_NULL_V(create, E_NOINTERFACE);

	Parameters parameters;
	HRESULT res = create(nullptr, &parameters, IID_PPV_ARGS(r_device));
	if (SUCCEEDED(res)) {
		res = (*r_device)->SetFrameIntervalX(nullptr, FRAME_MICROSECONDS, 1, 0);
	}
	return res;
}

bool xbox_is_emulated(HMODULE p_library) {
	// (it has a device of its own making besides the console's.)
	return GetProcAddress(p_library, "D3D12XboxCreateSyntheticDevice") != nullptr;
}

/*****************/
/**** ADAPTER ****/
/*****************/

class XboxAdapter : public IDXGIAdapter1 {
	ULONG references = 1;

	template <typename T>
	static void _describe(T *r_desc) {
		*r_desc = {};
		wcscpy(r_desc->Description, L"Xbox Series X");
		r_desc->VendorId = 0x1002;
		// (the GPU and the program have the same memory: this is about what a
		// title has of it.)
		r_desc->SharedSystemMemory = SIZE_T(10) << 30;
	}

public:
	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG left = InterlockedDecrement(&references);
		if (left == 0) {
			memdelete(this);
		}
		return left;
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID p_iid, void **r_object) override {
		*r_object = nullptr;
		if (p_iid != __uuidof(IUnknown) && p_iid != __uuidof(IDXGIAdapter) && p_iid != __uuidof(IDXGIAdapter1)) {
			return E_NOINTERFACE;
		}
		AddRef();
		*r_object = this;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT *, void *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetParent(REFIID, void **) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE EnumOutputs(UINT, IDXGIOutput **) override { return DXGI_ERROR_NOT_FOUND; }
	HRESULT STDMETHODCALLTYPE CheckInterfaceSupport(REFGUID, LARGE_INTEGER *) override { return E_NOTIMPL; }

	HRESULT STDMETHODCALLTYPE GetDesc(DXGI_ADAPTER_DESC *r_desc) override {
		_describe(r_desc);
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_ADAPTER_DESC1 *r_desc) override {
		_describe(r_desc);
		return S_OK;
	}

	virtual ~XboxAdapter() {}
};

IDXGIAdapter1 *xbox_create_adapter() {
	return memnew(XboxAdapter);
}

/****************/
/**** SCREEN ****/
/****************/

ULONG XboxSwapChain::AddRef() {
	return InterlockedIncrement(&references);
}

ULONG XboxSwapChain::Release() {
	ULONG left = InterlockedDecrement(&references);
	if (left == 0) {
		memdelete(this);
	}
	return left;
}

XboxSwapChain::XboxSwapChain(ID3D12Device *p_device, ID3D12CommandQueue *p_queue) {
	device = p_device;
	device->AddRef();
	queue = p_queue;
	queue->AddRef();
}

XboxSwapChain::~XboxSwapChain() {
	_release_buffers();
	queue->Release();
	device->Release();
}

HRESULT XboxSwapChain::initialize(const DXGI_SWAP_CHAIN_DESC1 &p_desc) {
	ERR_FAIL_COND_V(p_desc.BufferCount == 0 || p_desc.BufferCount > std_size(buffers), E_INVALIDARG);
	desc = p_desc;
	return _create_buffers();
}

HRESULT XboxSwapChain::_create_buffers() {
	D3D12_HEAP_PROPERTIES heap = {};
	heap.Type = D3D12_HEAP_TYPE_DEFAULT;
	CD3DX12_RESOURCE_DESC texture = CD3DX12_RESOURCE_DESC::Tex2D(desc.Format, desc.Width, desc.Height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
	for (UINT i = 0; i < desc.BufferCount; i++) {
		HRESULT res = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_ALLOW_DISPLAY, &texture, D3D12_RESOURCE_STATE_PRESENT, nullptr, IID_PPV_ARGS(&buffers[i]));
		if (FAILED(res)) {
			_release_buffers();
			return res;
		}
	}
	current = 0;
	return S_OK;
}

void XboxSwapChain::_release_buffers() {
	for (ID3D12Resource *&buffer : buffers) {
		if (buffer != nullptr) {
			buffer->Release();
			buffer = nullptr;
		}
	}
}

HRESULT XboxSwapChain::GetDesc1(DXGI_SWAP_CHAIN_DESC1 *r_desc) {
	*r_desc = desc;
	return S_OK;
}

HRESULT XboxSwapChain::GetBuffer(UINT p_index, REFIID p_iid, void **r_buffer) {
	*r_buffer = nullptr;
	ERR_FAIL_UNSIGNED_INDEX_V(p_index, desc.BufferCount, DXGI_ERROR_INVALID_CALL);
	ERR_FAIL_COND_V(p_iid != __uuidof(ID3D12Resource), E_NOINTERFACE);
	buffers[p_index]->AddRef();
	*r_buffer = buffers[p_index];
	return S_OK;
}

HRESULT XboxSwapChain::ResizeBuffers(UINT p_count, UINT p_width, UINT p_height, DXGI_FORMAT p_format, UINT p_flags) {
	ERR_FAIL_COND_V(p_count > std_size(buffers), E_INVALIDARG);
	_release_buffers();
	if (p_count != 0) {
		desc.BufferCount = p_count;
	}
	if (p_format != DXGI_FORMAT_UNKNOWN) {
		desc.Format = p_format;
	}
	desc.Width = p_width;
	desc.Height = p_height;
	desc.Flags = p_flags;
	return _create_buffers();
}

HRESULT XboxSwapChain::SetColorSpace1(DXGI_COLOR_SPACE_TYPE p_color_space) {
	// TODO(xbox): What the console shows a picture as is part of presenting it, so there is only the one of SDR.
	return S_OK;
}

UINT XboxSwapChain::GetCurrentBackBufferIndex() {
	if (!has_token) {
		HRESULT res = device->WaitFrameEventX(FRAME_EVENT_ORIGIN, INFINITE, nullptr, 0, &token);
		if (FAILED(res)) {
			ERR_PRINT_ONCE(vformat("Waiting for a frame of the console's failed with error 0x%08ux.", (uint64_t)res));
		}
		has_token = SUCCEEDED(res);
	}
	return current;
}

HRESULT XboxSwapChain::Present(UINT p_sync_interval, UINT p_flags) {
	XboxPresentPlane plane = {};
	plane.Token = token;
	plane.ResourceCount = 1;
	plane.ppResources = &buffers[current];
	HRESULT res = queue->PresentX(1, &plane, nullptr);
	has_token = false;
	current = (current + 1) % desc.BufferCount;
	return res;
}
