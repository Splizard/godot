//go:build linux && amd64 && !template_release

// The editor, and what only a build of it has.

//go:cc flags -DTOOLS_ENABLED -DDEBUG_ENABLED -DENGINE_UPDATE_CHECK_ENABLED -DNO_EDITOR_SPLASH
//go:cc flags -D__x86_64__ -- platform/linuxbsd/export/export_plugin.cpp

//go:cc flags -DJPH_DEBUG_RENDERER -- modules/jolt_physics/*.cpp modules/jolt_physics/joints/*.cpp modules/jolt_physics/misc/*.cpp modules/jolt_physics/objects/*.cpp modules/jolt_physics/shapes/*.cpp modules/jolt_physics/spaces/*.cpp thirdparty/jolt_physics/Jolt/*.cpp thirdparty/jolt_physics/Jolt/AABBTree/*.cpp
//go:cc flags -DJPH_DEBUG_RENDERER -- thirdparty/jolt_physics/Jolt/Core/*.cpp thirdparty/jolt_physics/Jolt/Geometry/*.cpp thirdparty/jolt_physics/Jolt/Math/*.cpp thirdparty/jolt_physics/Jolt/ObjectStream/*.cpp thirdparty/jolt_physics/Jolt/Physics/*.cpp thirdparty/jolt_physics/Jolt/Physics/Body/*.cpp thirdparty/jolt_physics/Jolt/Physics/Character/*.cpp thirdparty/jolt_physics/Jolt/Physics/Collision/*.cpp
//go:cc flags -DJPH_DEBUG_RENDERER -- thirdparty/jolt_physics/Jolt/Physics/Collision/BroadPhase/*.cpp thirdparty/jolt_physics/Jolt/Physics/Collision/Shape/*.cpp thirdparty/jolt_physics/Jolt/Physics/Constraints/*.cpp thirdparty/jolt_physics/Jolt/Physics/Ragdoll/*.cpp thirdparty/jolt_physics/Jolt/Physics/SoftBody/*.cpp thirdparty/jolt_physics/Jolt/Physics/Vehicle/*.cpp thirdparty/jolt_physics/Jolt/Renderer/*.cpp thirdparty/jolt_physics/Jolt/Skeleton/*.cpp thirdparty/jolt_physics/Jolt/TriangleSplitter/*.cpp

//go:cc flags -DICU_STATIC_DATA -- modules/text_server_adv/text_server_adv.cpp

//go:cc files -DBASISD_SUPPORT_KTX2_ZSTD=1 -DBASISD_SUPPORT_ATC=0 -DBASISD_SUPPORT_FXT1=0 -DBASISD_SUPPORT_PVRTC1=0 -DBASISD_SUPPORT_PVRTC2=0 -- thirdparty/basis_universal/encoder/*.cpp
//go:cc files -DBASISD_SUPPORT_KTX2_ZSTD=1 -DBASISD_SUPPORT_ATC=0 -DBASISD_SUPPORT_FXT1=0 -DBASISD_SUPPORT_PVRTC1=0 -DBASISD_SUPPORT_PVRTC2=0 -- thirdparty/basis_universal/encoder/3rdparty/android_astc_decomp.cpp

//go:cc files editor/*.cpp editor/animation/*.cpp editor/asset_library/*.cpp editor/audio/*.cpp
//go:cc files editor/debugger/*.cpp editor/debugger/debug_adapter/*.cpp editor/doc/*.cpp editor/docks/*.cpp
//go:cc files editor/export/*.cpp editor/file_system/*.cpp editor/gui/*.cpp editor/import/*.cpp
//go:cc files editor/import/3d/*.cpp editor/inspector/*.cpp editor/plugins/*.cpp editor/project_manager/*.cpp
//go:cc files editor/project_upgrade/*.cpp editor/run/*.cpp editor/scene/*.cpp editor/scene/2d/*.cpp
//go:cc files editor/scene/2d/physics/*.cpp editor/scene/2d/tiles/*.cpp editor/scene/3d/*.cpp
//go:cc files editor/scene/3d/gizmos/*.cpp editor/scene/3d/gizmos/physics/*.cpp
//go:cc files editor/scene/3d/physics/physical_bone_3d_editor_plugin.cpp editor/scene/gui/*.cpp
//go:cc files editor/scene/texture/*.cpp editor/script/*.cpp editor/settings/*.cpp
//go:cc files editor/settings/gdextension/project_settings_gdextension.cpp editor/shader/*.cpp
//go:cc files editor/shader/shader_baker/shader_baker_export_plugin_platform_vulkan.cpp editor/themes/*.cpp
//go:cc files editor/translations/*.cpp editor/version_control/*.cpp
//go:cc files modules/csg/editor/csg_gizmos.cpp
//go:cc files modules/fbx/editor/*.cpp
//go:cc files modules/gdscript/editor/*.cpp
//go:cc files modules/gdscript/language_server/*.cpp modules/gdscript/tests/test_gdscript.cpp
//go:cc files modules/gltf/editor/*.cpp
//go:cc files modules/gridmap/editor/grid_map_editor_plugin.cpp
//go:cc files modules/interactive_music/editor/audio_stream_interactive_editor_plugin.cpp
//go:cc files modules/mono/*.cpp !modules/mono/csharp_script.cpp modules/mono/editor/*.cpp
//go:cc files modules/mono/glue/runtime_interop.cpp modules/mono/mono_gd/*.cpp modules/mono/utils/*.cpp
//go:cc files modules/multiplayer/editor/*.cpp
//go:cc files modules/navigation_2d/editor/*.cpp
//go:cc files modules/navigation_3d/editor/*.cpp
//go:cc files modules/noise/editor/noise_editor_plugin.cpp modules/objectdb_profiler/*.cpp
//go:cc files modules/objectdb_profiler/editor/*.cpp modules/objectdb_profiler/editor/data_viewers/*.cpp
//go:cc files -DXR_OS_LINUX -DXR_USE_PLATFORM_XLIB -DXR_USE_PLATFORM_EGL -DXRDEPENDENCIES_USE_GLAD -DHAVE_SECURE_GETENV -- modules/openxr/editor/*.cpp
//go:cc files modules/theora/editor/movie_writer_ogv.cpp
//go:cc files modules/visual_shader/editor/*.cpp
//go:cc files platform/android/export/*.cpp
//go:cc files platform/ios/export/*.cpp platform/macos/export/*.cpp
//go:cc files platform/visionos/export/*.cpp platform/web/export/*.cpp
//go:cc files platform/windows/export/*.cpp
//go:cc files platform/linuxbsd/export/*.cpp
//go:cc files -DHAVE_NETINET_IN_H -DHAVE_CONFIG_H -- modules/websocket/editor/editor_debugger_server_websocket.cpp
//go:cc files thirdparty/astcenc/astcenc_averages_and_directions.cpp thirdparty/astcenc/astcenc_block_sizes.cpp thirdparty/astcenc/astcenc_color_quantize.cpp thirdparty/astcenc/astcenc_color_unquantize.cpp thirdparty/astcenc/astcenc_compress_symbolic.cpp thirdparty/astcenc/astcenc_compute_variance.cpp
//go:cc files thirdparty/astcenc/astcenc_decompress_symbolic.cpp thirdparty/astcenc/astcenc_diagnostic_trace.cpp thirdparty/astcenc/astcenc_entry.cpp thirdparty/astcenc/astcenc_find_best_partitioning.cpp thirdparty/astcenc/astcenc_ideal_endpoints_and_weights.cpp thirdparty/astcenc/astcenc_image.cpp
//go:cc files thirdparty/astcenc/astcenc_integer_sequence.cpp thirdparty/astcenc/astcenc_mathlib.cpp thirdparty/astcenc/astcenc_mathlib_softfloat.cpp thirdparty/astcenc/astcenc_partition_tables.cpp thirdparty/astcenc/astcenc_percentile_tables.cpp thirdparty/astcenc/astcenc_pick_best_endpoint_format.cpp
//go:cc files thirdparty/astcenc/astcenc_quantization.cpp thirdparty/astcenc/astcenc_symbolic_physical.cpp thirdparty/astcenc/astcenc_weight_align.cpp thirdparty/astcenc/astcenc_weight_quant_xfer_tables.cpp
//go:cc files modules/betsy/*.cpp modules/cvtt/*.cpp modules/lightmapper_rd/*.cpp modules/xatlas_unwrap/register_types.cpp thirdparty/xatlas/xatlas.cpp
//go:cc files thirdparty/cvtt/ConvectionKernels_API.cpp thirdparty/cvtt/ConvectionKernels_BC67.cpp thirdparty/cvtt/ConvectionKernels_BC6H_IO.cpp thirdparty/cvtt/ConvectionKernels_BC7_PrioData.cpp thirdparty/cvtt/ConvectionKernels_BCCommon.cpp thirdparty/cvtt/ConvectionKernels_ETC.cpp thirdparty/cvtt/ConvectionKernels_IndexSelector.cpp thirdparty/cvtt/ConvectionKernels_S3TC.cpp
//go:cc files thirdparty/cvtt/ConvectionKernels_SingleFile.cpp thirdparty/cvtt/ConvectionKernels_Util.cpp

package godot
