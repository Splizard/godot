// gdunsafe_web.cpp is graphics.gd's gd.h, implemented by its gd.c, for the
// web: every gd_* function is a wasm export that a Go program imports by
// its own name (module "gd", see js/engine/engine.js), and every gd_on_*
// callback is a function pointer that engine.js points at the Go program's
// export of that name, through gd_on_*_set, before the engine starts.
//
// Pointers passed to gd_* are addresses in the engine's memory: a Go
// program stages what it passes there first. gd/gdunsafe/ has copies of
// graphics.gd's gd.h, gd.c and gdextension_interface.h.

#include <emscripten.h>

#define GD_API EMSCRIPTEN_KEEPALIVE
#define GD_CALLBACK(result, name, params)  \
	static result(*name) params = nullptr; \
	EMSCRIPTEN_KEEPALIVE void name##_set(void *fn) { name = (result(*) params)fn; }

#include "gdunsafe/gd.c"

// gdu_object_set_instance_id is gd_object_set_instance for an extension
// that keeps its own instance ids: the id is also recorded as the object's
// association, with no callbacks, which is how the instance of an object is
// found again (gd_object_association). graphics.gd's cgo build has the same.
static GDExtensionInstanceBindingCallbacks gdu_no_association_callbacks;
extern "C" EMSCRIPTEN_KEEPALIVE void gdu_object_set_instance_id(gd_object object, gd_string_name class_name, gd_instance_id instance) {
	gde_object_set_instance((GDExtensionObjectPtr)object.opaque, (GDExtensionConstStringNamePtr)&class_name, (GDExtensionClassInstancePtr)instance);
	gde_object_set_instance_binding((GDExtensionObjectPtr)object.opaque, gd_library, (void *)instance, &gdu_no_association_callbacks);
}

// gdu_ring_flush makes the calls in entries[tail..head) of a copy of
// graphics.gd's ring (graphics.gd/internal/ring) that the Go program has put
// in the engine's memory, in order: the calls it buffered, made in one call
// from Go. An entry is laid out as Go has it on the web, with its words
// 8 bytes each: the object, the method and the shape, then the packed
// arguments and room for a result. The index of an entry wraps at 256.
extern "C" EMSCRIPTEN_KEEPALIVE void gdu_ring_flush(uint8_t *entries, uint32_t stride, uint32_t tail, uint32_t head) {
	for (uint32_t i = tail; i != head; i++) {
		uint8_t *entry = entries + (size_t)(i & 255) * stride;
		gd_object object = { (uintptr_t) * (uint32_t *)(entry + 0) };
		gd_method method = { (uintptr_t) * (uint32_t *)(entry + 8) };
		gd_shape shape = *(uint64_t *)(entry + 16);
		gd_method_call(method, object, shape, entry + 24, entry + 24 + 256);
	}
}

// gdu_method_call_words is gd_method_call for a call whose packed arguments
// fit in 64 bytes and whose result fits in 8, which is nearly every call:
// the arguments are passed as eight words and the result is returned, so
// that the Go program, whose memory this module cannot reach, need not
// stage either in the engine's memory first. The result starts as zero, as
// the Go program's own would.
extern "C" EMSCRIPTEN_KEEPALIVE uint64_t gdu_method_call_words(gd_method method, gd_object object, gd_shape shape,
		uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
	uint64_t args[8] = { a0, a1, a2, a3, a4, a5, a6, a7 };
	uint64_t result = 0;
	gd_method_call(method, object, shape, args, &result);
	return result;
}

// gdu_method_call_words_into is gdu_method_call_words for a larger result,
// which is written to result, in the engine's memory.
extern "C" EMSCRIPTEN_KEEPALIVE void gdu_method_call_words_into(gd_method method, gd_object object, gd_shape shape, void *result,
		uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
	uint64_t args[8] = { a0, a1, a2, a3, a4, a5, a6, a7 };
	gd_method_call(method, object, shape, args, result);
}
