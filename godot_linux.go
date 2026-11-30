//go:build linux && amd64

// Package godot is the Godot engine, as compiler.gd builds it (doc/gd/cc.md
// there: //go:cc). Its editor has all the modules that build.

//go:cc flags -DTOOLS_ENABLED -DDEBUG_ENABLED -DNDEBUG -DENGINE_UPDATE_CHECK_ENABLED -DNO_EDITOR_SPLASH
//go:cc flags -DSOWRAP_ENABLED -DTOUCH_ENABLED -DFONTCONFIG_ENABLED -DALSA_ENABLED -DALSAMIDI_ENABLED
//go:cc flags -DPULSEAUDIO_ENABLED -D_REENTRANT -DDBUS_ENABLED -DSPEECHD_ENABLED -DXKB_ENABLED -DUDEV_ENABLED
//go:cc flags -DSDL_ENABLED -DLINUXBSD_ENABLED -DUNIX_ENABLED -D_FILE_OFFSET_BITS=64 -DX11_ENABLED
//go:cc flags -DLIBDECOR_ENABLED -DWAYLAND_ENABLED -DVULKAN_ENABLED -DRD_ENABLED -DGLES3_ENABLED
//go:cc flags -D_LIBCPP_REMOVE_TRANSITIVE_INCLUDES -DMINIZIP_ENABLED -DBROTLI_ENABLED -DOVERRIDE_ENABLED
//go:cc flags -DOVERRIDE_PATH_ENABLED -DTHREADS_ENABLED -DCLIPPER2_ENABLED -DZSTD_STATIC_LINKING_ONLY
//go:cc flags -DGLAD_ENABLED -DEGL_ENABLED -DGLAD_GLES2 -DVK_USE_PLATFORM_XLIB_KHR
//go:cc flags -DVK_USE_PLATFORM_WAYLAND_KHR -D__unix__ -D__linux__ -D__GNUC__=13 -DGLOBALNIL_DISABLED
//go:cc flags -Icompiler_gd/shadow -I. -Ithirdparty/zstd -Ithirdparty/zstd/common -Ithirdparty/zlib
//go:cc flags -Ithirdparty/clipper2/include -Ithirdparty/brotli/include
//go:cc flags -Ithirdparty/linuxbsd_headers/libdecor-0 -Ithirdparty/linuxbsd_headers/wayland
//go:cc flags -Ithirdparty/linuxbsd_headers -Iplatform/linuxbsd -Ithirdparty/freetype/include
//go:cc flags -Ithirdparty/libpng -Ithirdparty/glad -Ithirdparty/volk -Ithirdparty/vulkan
//go:cc flags -Ithirdparty/vulkan/include -Ithirdparty/accesskit/include -Ithirdparty/mbedtls/include
//go:cc flags -Ithirdparty/amd-fsr2 -Ithirdparty/spirv-headers/include -Ithirdparty/sdl/core/linux
//go:cc flags -Ithirdparty/sdl -Ithirdparty/sdl/include -Ithirdparty/sdl/include/build_config
//go:cc flags -Ithirdparty/xatlas -Ithirdparty/wslay -Ithirdparty/libwebp -Ithirdparty/libwebp/src
//go:cc flags -Ithirdparty/vhacd/inc -Ithirdparty/miniupnpc/include/miniupnpc -Ithirdparty/miniupnpc/include
//go:cc flags -Ithirdparty/tinyexr -Ithirdparty/pcre2/src -Ithirdparty/embree -Ithirdparty/embree/include
//go:cc flags -Ithirdparty/openxr -Ithirdparty/openxr/include -Ithirdparty/openxr/src
//go:cc flags -Ithirdparty/openxr/src/common -Ithirdparty/openxr/src/external/jsoncpp/include
//go:cc flags -Ithirdparty/openxr/src/loader -Ithirdparty/libogg -Ithirdparty/noise
//go:cc flags -Ithirdparty/recastnavigation/Recast/Include -Ithirdparty/rvo2/rvo2_3d -Ithirdparty/rvo2/rvo2_2d
//go:cc flags -Ithirdparty/libjpeg-turbo/src -Ithirdparty/jolt_physics
//go:cc flags -Ithirdparty/spirv-headers/include/spirv/unified1 -Ithirdparty/glslang -Ithirdparty
//go:cc flags -Ithirdparty/harfbuzz/src -Ithirdparty/etcpak -Ithirdparty/enet -Ithirdparty/cvtt
//go:cc flags -Ithirdparty/manifold/include -Ithirdparty/basis_universal -Ithirdparty/astcenc
//go:cc flags -Ithirdparty/libvorbis -Ithirdparty/libtheora -Ithirdparty/thorvg/src/loaders/external_jpg
//go:cc flags -Ithirdparty/thorvg/src/loaders/external_webp -Ithirdparty/thorvg/src/common
//go:cc flags -Ithirdparty/thorvg/src/loaders/svg -Ithirdparty/thorvg/src/renderer
//go:cc flags -Ithirdparty/thorvg/src/renderer/sw_engine -Ithirdparty/thorvg/src/loaders/raw
//go:cc flags -Ithirdparty/thorvg/src/loaders/external_png -Ithirdparty/thorvg/inc -Ithirdparty/msdfgen
//go:cc flags -Ithirdparty/nanosvg -Ithirdparty/libktx/external -Ithirdparty/libktx/other_include
//go:cc flags -Ithirdparty/libktx/lib -Ithirdparty/libktx/utils -Ithirdparty/libktx/include -Ithirdparty/ufbx
//go:cc flags -Ithirdparty/graphite/include -Ithirdparty/icu4c/common -Ithirdparty/icu4c/i18n
//go:cc flags -Ithirdparty/graphite/src -Ithirdparty/icu4c
//go:cc flags -D__x86_64__ -- core/config/engine.cpp core/os/os.cpp platform/linuxbsd/export/export_plugin.cpp
//go:cc undef
//go:cc extern gd_on_*

//go:cc files compiler_gd/shadow/platform/register_platform_apis.gen.cpp core/*.cpp core/config/*.cpp
//go:cc files core/crypto/*.cpp !core/crypto/crypto_core.cpp core/debugger/*.cpp core/error/*.cpp
//go:cc files core/extension/*.cpp core/input/*.cpp core/io/*.cpp core/math/*.cpp core/object/*.cpp core/os/*.cpp
//go:cc files core/profiling/profiling.cpp core/string/*.cpp core/templates/*.cpp core/variant/*.cpp
//go:cc files drivers/register_driver_types.cpp drivers/accesskit/accessibility_server_accesskit.cpp
//go:cc files drivers/alsa/asound-so_wrap.c drivers/alsa/audio_driver_alsa.cpp
//go:cc files drivers/alsamidi/midi_driver_alsamidi.cpp drivers/egl/egl_manager.cpp drivers/gles3/*.cpp
//go:cc files drivers/gles3/effects/*.cpp drivers/gles3/environment/*.cpp drivers/gles3/storage/*.cpp
//go:cc files drivers/png/*.cpp drivers/pulseaudio/pulse-so_wrap.c drivers/pulseaudio/audio_driver_pulseaudio.cpp
//go:cc files drivers/unix/*.cpp
//go:cc files drivers/vulkan/rendering_shader_container_vulkan.cpp drivers/vulkan/vulkan_hooks.cpp
//go:cc files drivers/wasapi/audio_driver_wasapi.cpp drivers/windows/*.cpp drivers/winmidi/midi_driver_winmidi.cpp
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
//go:cc files editor/translations/*.cpp !editor/translations/doc_translations.gen.cpp editor/version_control/*.cpp
//go:cc files main/*.cpp modules/astcenc/*.cpp modules/basis_universal/register_types.cpp
//go:cc files modules/bcdec/register_types.cpp modules/betsy/*.cpp modules/bmp/*.cpp
//go:cc files modules/camera/camera_win.cpp modules/camera/register_types.cpp
//go:cc files modules/csg/*.cpp !modules/csg/csg_shape.cpp modules/csg/editor/csg_gizmos.cpp modules/cvtt/*.cpp
//go:cc files modules/dds/*.cpp modules/etcpak/*.cpp modules/fbx/*.cpp modules/fbx/editor/*.cpp
//go:cc files modules/gdscript/*.cpp !modules/gdscript/gdscript_tokenizer_buffer.cpp modules/gdscript/editor/*.cpp
//go:cc files modules/gdscript/language_server/*.cpp modules/gdscript/tests/test_gdscript.cpp modules/gltf/*.cpp
//go:cc files modules/gltf/editor/*.cpp modules/gltf/extensions/*.cpp modules/gltf/extensions/physics/*.cpp
//go:cc files modules/gltf/structures/*.cpp modules/godot_physics_2d/*.cpp modules/godot_physics_3d/*.cpp
//go:cc files modules/godot_physics_3d/joints/*.cpp modules/gridmap/*.cpp
//go:cc files modules/gridmap/editor/grid_map_editor_plugin.cpp modules/hdr/*.cpp modules/interactive_music/*.cpp
//go:cc files modules/interactive_music/editor/audio_stream_interactive_editor_plugin.cpp
//go:cc files modules/jolt_physics/jolt_project_settings.cpp modules/jolt_physics/register_types.cpp
//go:cc files modules/jolt_physics/misc/jolt_math_funcs.cpp modules/jpg/*.cpp modules/jsonrpc/*.cpp
//go:cc files modules/ktx/register_types.cpp modules/lightmapper_rd/*.cpp modules/meshoptimizer/register_types.cpp
//go:cc files modules/mobile_vr/*.cpp modules/mono/*.cpp !modules/mono/csharp_script.cpp modules/mono/editor/*.cpp
//go:cc files modules/mono/glue/runtime_interop.cpp modules/mono/mono_gd/*.cpp modules/mono/utils/*.cpp
//go:cc files modules/mp3/*.cpp !modules/mp3/audio_stream_mp3.cpp modules/multiplayer/*.cpp
//go:cc files modules/multiplayer/editor/*.cpp modules/navigation_2d/*.cpp modules/navigation_2d/2d/*.cpp
//go:cc files modules/navigation_2d/editor/*.cpp modules/navigation_3d/*.cpp modules/navigation_3d/3d/*.cpp
//go:cc files modules/navigation_3d/editor/*.cpp modules/noise/*.cpp !modules/noise/fastnoise_lite.cpp
//go:cc files modules/noise/editor/noise_editor_plugin.cpp modules/objectdb_profiler/*.cpp
//go:cc files modules/objectdb_profiler/editor/*.cpp modules/objectdb_profiler/editor/data_viewers/*.cpp
//go:cc files modules/ogg/*.cpp modules/openxr/*.cpp !modules/openxr/openxr_api.cpp modules/openxr/action_map/*.cpp
//go:cc files modules/openxr/editor/*.cpp modules/openxr/extensions/*.cpp
//go:cc files modules/openxr/extensions/platform/openxr_d3d12_extension.cpp modules/openxr/extensions/platform/openxr_vulkan_extension.cpp
//go:cc files modules/openxr/extensions/spatial_entities/*.cpp modules/openxr/scene/*.cpp modules/raycast/*.cpp
//go:cc files modules/tga/*.cpp modules/theora/*.cpp modules/theora/editor/movie_writer_ogv.cpp
//go:cc files modules/tinyexr/*.cpp modules/upnp/*.cpp modules/vhacd/register_types.cpp modules/visual_shader/*.cpp
//go:cc files modules/visual_shader/editor/*.cpp modules/visual_shader/vs_nodes/*.cpp modules/vorbis/*.cpp
//go:cc files modules/webp/*.cpp modules/webrtc/*.cpp modules/webxr/*.cpp modules/xatlas_unwrap/register_types.cpp
//go:cc files modules/zip/*.cpp platform/android/api/*.cpp platform/android/export/*.cpp platform/ios/api/api.cpp
//go:cc files platform/ios/export/*.cpp platform/macos/export/*.cpp platform/visionos/api/api.cpp
//go:cc files platform/visionos/export/*.cpp platform/web/api/api.cpp platform/web/export/*.cpp
//go:cc files platform/windows/export/*.cpp scene/*.cpp scene/2d/*.cpp scene/2d/navigation/*.cpp
//go:cc files scene/2d/physics/*.cpp scene/2d/physics/joints/*.cpp scene/3d/*.cpp scene/3d/navigation/*.cpp
//go:cc files scene/3d/physics/*.cpp scene/3d/physics/joints/*.cpp scene/3d/xr/*.cpp scene/animation/*.cpp
//go:cc files scene/audio/*.cpp scene/debugger/*.cpp scene/gui/*.cpp scene/main/*.cpp scene/resources/*.cpp
//go:cc files scene/resources/2d/*.cpp scene/resources/2d/skeleton/*.cpp scene/resources/3d/*.cpp scene/theme/*.cpp
//go:cc files servers/register_server_types.cpp servers/audio/*.cpp servers/audio/effects/*.cpp
//go:cc files servers/camera/*.cpp servers/debugger/servers_debugger.cpp servers/display/*.cpp
//go:cc files servers/movie_writer/*.cpp servers/navigation_2d/*.cpp servers/navigation_3d/*.cpp
//go:cc files servers/physics_2d/*.cpp servers/physics_3d/*.cpp servers/rendering/*.cpp
//go:cc files servers/rendering/dummy/*.cpp servers/rendering/dummy/storage/*.cpp
//go:cc files servers/rendering/renderer_rd/*.cpp !servers/rendering/renderer_rd/renderer_canvas_render_rd.cpp
//go:cc files servers/rendering/renderer_rd/effects/*.cpp servers/rendering/renderer_rd/environment/*.cpp
//go:cc files servers/rendering/renderer_rd/forward_clustered/*.cpp
//go:cc files servers/rendering/renderer_rd/forward_mobile/*.cpp servers/rendering/renderer_rd/storage_rd/*.cpp
//go:cc files servers/rendering/storage/*.cpp servers/text/*.cpp servers/xr/*.cpp thirdparty/clipper2/src/*.cpp
//go:cc files thirdparty/glad/*.c !thirdparty/glad/glx.c
//go:cc files thirdparty/libjpeg-turbo/src/jaricom.c thirdparty/libjpeg-turbo/src/jcapimin.c thirdparty/libjpeg-turbo/src/jcarith.c thirdparty/libjpeg-turbo/src/jchuff.c thirdparty/libjpeg-turbo/src/jcicc.c thirdparty/libjpeg-turbo/src/jcinit.c thirdparty/libjpeg-turbo/src/jcmarker.c thirdparty/libjpeg-turbo/src/jcmaster.c thirdparty/libjpeg-turbo/src/jcomapi.c thirdparty/libjpeg-turbo/src/jcparam.c thirdparty/libjpeg-turbo/src/jcphuff.c thirdparty/libjpeg-turbo/src/jctrans.c thirdparty/libjpeg-turbo/src/jdapimin.c thirdparty/libjpeg-turbo/src/jdarith.c thirdparty/libjpeg-turbo/src/jdatadst-tj.c thirdparty/libjpeg-turbo/src/jdatadst.c thirdparty/libjpeg-turbo/src/jdatasrc-tj.c thirdparty/libjpeg-turbo/src/jdatasrc.c thirdparty/libjpeg-turbo/src/jdhuff.c thirdparty/libjpeg-turbo/src/jdicc.c thirdparty/libjpeg-turbo/src/jdinput.c thirdparty/libjpeg-turbo/src/jdmarker.c thirdparty/libjpeg-turbo/src/jdmaster.c thirdparty/libjpeg-turbo/src/jdphuff.c thirdparty/libjpeg-turbo/src/jdtrans.c thirdparty/libjpeg-turbo/src/jerror.c thirdparty/libjpeg-turbo/src/jfdctflt.c thirdparty/libjpeg-turbo/src/jmemmgr.c thirdparty/libjpeg-turbo/src/jmemnobs.c thirdparty/libjpeg-turbo/src/jpeg_nbits.c thirdparty/libjpeg-turbo/src/transupp.c thirdparty/libjpeg-turbo/src/turbojpeg.c
//go:cc files thirdparty/libogg/*.c thirdparty/libpng/*.c thirdparty/libpng/arm/*.c thirdparty/libpng/intel/*.c
//go:cc files thirdparty/libpng/loongarch/*.c thirdparty/libpng/powerpc/*.c
//go:cc files thirdparty/libtheora/*.c !thirdparty/libtheora/apiwrapper.c !thirdparty/libtheora/collect.c !thirdparty/libtheora/decapiwrapper.c !thirdparty/libtheora/encapiwrapper.c !thirdparty/libtheora/encoder_disabled.c
//go:cc files thirdparty/libvorbis/*.c !thirdparty/libvorbis/barkmel.c !thirdparty/libvorbis/psytune.c !thirdparty/libvorbis/tone.c
//go:cc files thirdparty/libwebp/sharpyuv/*.c thirdparty/libwebp/src/dec/*.c thirdparty/libwebp/src/demux/*.c
//go:cc files thirdparty/libwebp/src/dsp/*.c thirdparty/libwebp/src/enc/*.c thirdparty/libwebp/src/mux/*.c
//go:cc files thirdparty/libwebp/src/utils/*.c thirdparty/meshoptimizer/*.cpp thirdparty/minizip/*.c
//go:cc files thirdparty/misc/*.c thirdparty/misc/*.cpp !thirdparty/misc/smolv.cpp
//go:cc files thirdparty/recastnavigation/Recast/Source/*.cpp thirdparty/rvo2/rvo2_2d/*.cpp
//go:cc files thirdparty/rvo2/rvo2_3d/*.cpp thirdparty/zlib/*.c thirdparty/zstd/common/*.c
//go:cc files thirdparty/zstd/compress/*.c thirdparty/zstd/decompress/*.c
//go:cc files '-DMBEDTLS_CONFIG_FILE="thirdparty/mbedtls/include/godot_module_mbedtls_config.h"' -- compiler_gd/shadow/modules/register_module_types.gen.cpp core/crypto/crypto_core.cpp
//go:cc files '-DMBEDTLS_CONFIG_FILE="thirdparty/mbedtls/include/godot_module_mbedtls_config.h"' -- modules/mbedtls/*.cpp
//go:cc files '-DMBEDTLS_CONFIG_FILE="thirdparty/mbedtls/include/godot_module_mbedtls_config.h"' -- thirdparty/mbedtls/library/*.c !thirdparty/mbedtls/library/godot_core_mbedtls_platform.c
//go:cc files -USDL_ENABLED -- platform/linuxbsd/*.c platform/linuxbsd/*.cpp platform/linuxbsd/export/*.cpp
//go:cc files -USDL_ENABLED -- platform/linuxbsd/wayland/*.cpp !platform/linuxbsd/wayland/detect_prime_egl.cpp
//go:cc files -USDL_ENABLED -- platform/linuxbsd/wayland/dynwrappers/*.c platform/linuxbsd/wayland/protocol/*.c
//go:cc files -USDL_ENABLED -- platform/linuxbsd/x11/*.cpp !platform/linuxbsd/x11/detect_prime_x11.cpp
//go:cc files -USDL_ENABLED -- platform/linuxbsd/x11/dynwrappers/*.c
//go:cc files -DBITS_IN_JSAMPLE=12 -- thirdparty/libjpeg-turbo/src/jcapistd.c thirdparty/libjpeg-turbo/src/jccoefct.c thirdparty/libjpeg-turbo/src/jccolor.c thirdparty/libjpeg-turbo/src/jcdctmgr.c thirdparty/libjpeg-turbo/src/jcmainct.c thirdparty/libjpeg-turbo/src/jcprepct.c thirdparty/libjpeg-turbo/src/jcsample.c thirdparty/libjpeg-turbo/src/jdapistd.c thirdparty/libjpeg-turbo/src/jdcoefct.c thirdparty/libjpeg-turbo/src/jdcolor.c thirdparty/libjpeg-turbo/src/jddctmgr.c thirdparty/libjpeg-turbo/src/jdmainct.c thirdparty/libjpeg-turbo/src/jdmerge.c thirdparty/libjpeg-turbo/src/jdpostct.c thirdparty/libjpeg-turbo/src/jdsample.c thirdparty/libjpeg-turbo/src/jfdctfst.c thirdparty/libjpeg-turbo/src/jfdctint.c thirdparty/libjpeg-turbo/src/jidctflt.c thirdparty/libjpeg-turbo/src/jidctfst.c thirdparty/libjpeg-turbo/src/jidctint.c thirdparty/libjpeg-turbo/src/jidctred.c thirdparty/libjpeg-turbo/src/jquant1.c thirdparty/libjpeg-turbo/src/jquant2.c thirdparty/libjpeg-turbo/src/jutils.c
//go:cc files -DBITS_IN_JSAMPLE=8 -- thirdparty/libjpeg-turbo/src/jcapistd.c thirdparty/libjpeg-turbo/src/jccoefct.c thirdparty/libjpeg-turbo/src/jccolor.c thirdparty/libjpeg-turbo/src/jcdctmgr.c thirdparty/libjpeg-turbo/src/jcmainct.c thirdparty/libjpeg-turbo/src/jcprepct.c thirdparty/libjpeg-turbo/src/jcsample.c thirdparty/libjpeg-turbo/src/jdapistd.c thirdparty/libjpeg-turbo/src/jdcoefct.c thirdparty/libjpeg-turbo/src/jdcolor.c thirdparty/libjpeg-turbo/src/jddctmgr.c thirdparty/libjpeg-turbo/src/jdmainct.c thirdparty/libjpeg-turbo/src/jdmerge.c thirdparty/libjpeg-turbo/src/jdpostct.c thirdparty/libjpeg-turbo/src/jdsample.c thirdparty/libjpeg-turbo/src/jfdctfst.c thirdparty/libjpeg-turbo/src/jfdctint.c thirdparty/libjpeg-turbo/src/jidctflt.c thirdparty/libjpeg-turbo/src/jidctfst.c thirdparty/libjpeg-turbo/src/jidctint.c thirdparty/libjpeg-turbo/src/jidctred.c thirdparty/libjpeg-turbo/src/jquant1.c thirdparty/libjpeg-turbo/src/jquant2.c thirdparty/libjpeg-turbo/src/jutils.c
//go:cc files -DGODOT_ENET -- modules/enet/*.cpp thirdparty/enet/*.c thirdparty/enet/enet_godot.cpp
//go:cc files -DBROTLI_BUILD_PORTABLE -- thirdparty/brotli/common/*.c thirdparty/brotli/dec/*.c
//go:cc files -DPCRE2_CODE_UNIT_WIDTH=0 -- modules/regex/register_types.cpp
//go:cc files -DGLAD_GLX_NO_X11= -- thirdparty/glad/glx.c
//go:cc files -DHAVE_NETINET_IN_H -DHAVE_CONFIG_H -- modules/websocket/*.cpp modules/websocket/editor/editor_debugger_server_websocket.cpp
//go:cc files -DHAVE_NETINET_IN_H -DHAVE_CONFIG_H -- thirdparty/wslay/*.c
//go:cc files -USDL_ENABLED -include compiler_gd/nofork.h -- platform/linuxbsd/wayland/detect_prime_egl.cpp platform/linuxbsd/x11/detect_prime_x11.cpp
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/autofit/autofit.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/base/ftbase.c thirdparty/freetype/src/base/ftbbox.c thirdparty/freetype/src/base/ftbdf.c thirdparty/freetype/src/base/ftbitmap.c thirdparty/freetype/src/base/ftcid.c thirdparty/freetype/src/base/ftdebug.c thirdparty/freetype/src/base/ftfstype.c thirdparty/freetype/src/base/ftgasp.c thirdparty/freetype/src/base/ftglyph.c thirdparty/freetype/src/base/ftgxval.c thirdparty/freetype/src/base/ftinit.c thirdparty/freetype/src/base/ftmm.c thirdparty/freetype/src/base/ftotval.c thirdparty/freetype/src/base/ftpatent.c thirdparty/freetype/src/base/ftpfr.c thirdparty/freetype/src/base/ftstroke.c thirdparty/freetype/src/base/ftsynth.c thirdparty/freetype/src/base/ftsystem.c thirdparty/freetype/src/base/fttype1.c thirdparty/freetype/src/base/ftwinfnt.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/bdf/bdf.c thirdparty/freetype/src/bzip2/ftbzip2.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/cache/ftcache.c thirdparty/freetype/src/cff/cff.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/cid/type1cid.c thirdparty/freetype/src/gxvalid/gxvalid.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/gzip/ftgzip.c thirdparty/freetype/src/lzw/ftlzw.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/otvalid/otvalid.c thirdparty/freetype/src/pcf/pcf.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/pfr/pfr.c thirdparty/freetype/src/psaux/psaux.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/pshinter/pshinter.c thirdparty/freetype/src/psnames/psnames.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/raster/raster.c thirdparty/freetype/src/sdf/sdf.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/sfnt/sfnt.c thirdparty/freetype/src/smooth/smooth.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/svg/svg.c thirdparty/freetype/src/truetype/truetype.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/type1/type1.c thirdparty/freetype/src/type42/type42.c
//go:cc files -DFT2_BUILD_LIBRARY= -DFT_CONFIG_OPTION_USE_PNG= -DFT_CONFIG_OPTION_SYSTEM_ZLIB= -DFT_CONFIG_OPTION_USE_BROTLI= -- thirdparty/freetype/src/winfonts/winfnt.c
//go:cc files -DPCRE2_STATIC -DHAVE_CONFIG_H -DSUPPORT_UNICODE -DPCRE2_CODE_UNIT_WIDTH=16 -- thirdparty/pcre2/src/*.c
//go:cc files -DPCRE2_STATIC -DHAVE_CONFIG_H -DSUPPORT_UNICODE -DPCRE2_CODE_UNIT_WIDTH=32 -- thirdparty/pcre2/src/*.c
//go:cc files -DPCRE2_STATIC -DHAVE_CONFIG_H -DSUPPORT_UNICODE -DPCRE2_CODE_UNIT_WIDTH=0 -- modules/regex/regex.cpp
//go:cc files -USDL_ENABLED -DMODULE_TEXT_SERVER_FB_ENABLED= -DTVG_STATIC= -DMSDFGEN_PUBLIC= -DFT_CONFIG_OPTION_USE_BROTLI= -- modules/text_server_fb/*.cpp
//go:cc files -DTVG_STATIC -DTHORVG_FILE_IO_SUPPORT -DTHORVG_WEBP_LOADER_SUPPORT -DTHORVG_JPG_LOADER_SUPPORT -include thirdparty/thorvg/inc/config.h -- modules/svg/*.cpp thirdparty/thorvg/src/common/*.cpp
//go:cc files -DTVG_STATIC -DTHORVG_FILE_IO_SUPPORT -DTHORVG_WEBP_LOADER_SUPPORT -DTHORVG_JPG_LOADER_SUPPORT -include thirdparty/thorvg/inc/config.h -- thirdparty/thorvg/src/loaders/external_jpg/tvgJpgLoader.cpp
//go:cc files -DTVG_STATIC -DTHORVG_FILE_IO_SUPPORT -DTHORVG_WEBP_LOADER_SUPPORT -DTHORVG_JPG_LOADER_SUPPORT -include thirdparty/thorvg/inc/config.h -- thirdparty/thorvg/src/loaders/external_png/tvgPngLoader.cpp
//go:cc files -DTVG_STATIC -DTHORVG_FILE_IO_SUPPORT -DTHORVG_WEBP_LOADER_SUPPORT -DTHORVG_JPG_LOADER_SUPPORT -include thirdparty/thorvg/inc/config.h -- thirdparty/thorvg/src/loaders/external_webp/tvgWebpLoader.cpp
//go:cc files -DTVG_STATIC -DTHORVG_FILE_IO_SUPPORT -DTHORVG_WEBP_LOADER_SUPPORT -DTHORVG_JPG_LOADER_SUPPORT -include thirdparty/thorvg/inc/config.h -- thirdparty/thorvg/src/loaders/raw/tvgRawLoader.cpp thirdparty/thorvg/src/loaders/svg/*.cpp
//go:cc files -DTVG_STATIC -DTHORVG_FILE_IO_SUPPORT -DTHORVG_WEBP_LOADER_SUPPORT -DTHORVG_JPG_LOADER_SUPPORT -include thirdparty/thorvg/inc/config.h -- thirdparty/thorvg/src/renderer/*.cpp thirdparty/thorvg/src/renderer/sw_engine/*.cpp
//go:cc files -DUFBX_NO_SUBDIVISION -DUFBX_NO_TESSELLATION -DUFBX_NO_GEOMETRY_CACHE -DUFBX_NO_SCENE_EVALUATION -DUFBX_NO_INDEX_GENERATION -DUFBX_NO_SKINNING_EVALUATION -DUFBX_NO_FORMAT_OBJ -- thirdparty/ufbx/ufbx.c

package godot
