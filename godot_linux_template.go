//go:build linux && amd64 && template_release

// What only a build of a template has: the editor has ICU's data in it.

//go:cc files -DU_STATIC_IMPLEMENTATION -DU_HAVE_LIB_SUFFIX=1 -DU_LIB_SUFFIX_C_NAME=_godot -- modules/text_server_adv/icu_data/icudata_stub.cpp

package godot
