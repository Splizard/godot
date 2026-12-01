//go:build linux && amd64 && template_release

// What only a build of a template has: the editor has ICU's data in it.

//go:cc files -DU_STATIC_IMPLEMENTATION -DU_HAVE_LIB_SUFFIX=1 -DU_LIB_SUFFIX_C_NAME=_godot -- modules/text_server_adv/icu_data/icudata_stub.cpp
//go:cc files -DASTCENC_DECOMPRESS_ONLY -- thirdparty/astcenc/astcenc_averages_and_directions.cpp thirdparty/astcenc/astcenc_block_sizes.cpp thirdparty/astcenc/astcenc_color_quantize.cpp thirdparty/astcenc/astcenc_color_unquantize.cpp thirdparty/astcenc/astcenc_compress_symbolic.cpp thirdparty/astcenc/astcenc_compute_variance.cpp
//go:cc files -DASTCENC_DECOMPRESS_ONLY -- thirdparty/astcenc/astcenc_decompress_symbolic.cpp thirdparty/astcenc/astcenc_diagnostic_trace.cpp thirdparty/astcenc/astcenc_entry.cpp thirdparty/astcenc/astcenc_find_best_partitioning.cpp thirdparty/astcenc/astcenc_ideal_endpoints_and_weights.cpp thirdparty/astcenc/astcenc_image.cpp
//go:cc files -DASTCENC_DECOMPRESS_ONLY -- thirdparty/astcenc/astcenc_integer_sequence.cpp thirdparty/astcenc/astcenc_mathlib.cpp thirdparty/astcenc/astcenc_mathlib_softfloat.cpp thirdparty/astcenc/astcenc_partition_tables.cpp thirdparty/astcenc/astcenc_percentile_tables.cpp thirdparty/astcenc/astcenc_pick_best_endpoint_format.cpp
//go:cc files -DASTCENC_DECOMPRESS_ONLY -- thirdparty/astcenc/astcenc_quantization.cpp thirdparty/astcenc/astcenc_symbolic_physical.cpp thirdparty/astcenc/astcenc_weight_align.cpp thirdparty/astcenc/astcenc_weight_quant_xfer_tables.cpp

package godot
