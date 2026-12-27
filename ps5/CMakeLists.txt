# PS5 Vulkan Template - the title's build (ps5/tools/build.sh drives it).
#
# Configured with the payload SDK's toolchain (toolchain/prospero.cmake), as
# PS5_Vulkan builds the CTS for the console. It compiles the base class, the
# samples listed in src/samples.cpp (each in a namespace of its own), the
# launcher and the third-party code into objects, then tools/link-title.sh
# links them with RADV and packages the title folder.
#
# Copyright (C) 2026 Mihawk
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.20)
project(ps5_vulkan_samples C CXX)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
# The title's name, from its identity: klog's prefix and the menu's heading
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/param.json param_json)
string(JSON PS5_TITLE_NAME GET "${param_json}" localizedParameters en-US titleName)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS sce_sys/param.json)
set(PS5_VULKAN_DIR "${ROOT}/../PS5_Vulkan" CACHE PATH "the PS5_Vulkan checkout (RADV archive, link recipe, packaging)")
# Optional static SMM2 game code. The first integration step links the lifted
# functions but only probes their tables; it does not run guest code yet.
set(SMM2_GAME_ARCHIVE "" CACHE FILEPATH "SMM2 recompiled game static archive")
set(SMM2_RUNTIME_DIR "" CACHE PATH "SMM2 runtime headers used by the link probe")
set(SMM2_RUNTIME_OBJECT_DIR "" CACHE PATH "PS5 runtime objects produced by make ps5-runtime-objects")
set(SMM2_RUNTIME_EXTRA_LIBS "" CACHE STRING "Semicolon-separated PS5 runtime dependency archives")
# PS5_PAYLOAD_SDK: the SDK the toolchain file came from (tools/setup-sdk.sh's pin)
# The host reference build: the same code on the PC's Vulkan driver, with a
# headless surface, reading and writing in PS5_HOST_APP_ROOT (tools/host-reference.sh)
option(PS5_HOST_REFERENCE "build for the PC, as a reference for the console's pictures" OFF)
set(PS5_HOST_APP_ROOT "${CMAKE_BINARY_DIR}/app" CACHE PATH "the host reference build's title folder")

# The samples: one SAMPLE(id, ...) line each in src/samples.cpp
file(READ src/samples.cpp samples_cpp)
string(REGEX MATCHALL "\n[ \t]*SAMPLE\\([a-z0-9_]+," sample_entries "${samples_cpp}")
set(PS5_SAMPLES)
foreach(entry IN LISTS sample_entries)
	string(REGEX REPLACE ".*SAMPLE\\(([a-z0-9_]+),$" "\\1" id "${entry}")
	list(APPEND PS5_SAMPLES ${id})
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/samples.cpp)
message(STATUS "PS5 samples: ${PS5_SAMPLES}")

set(sample_sources)
foreach(id IN LISTS PS5_SAMPLES)
	set(ID ${id})
	set(SOURCE ${ROOT}/examples/${id}/${id}.cpp)
	if(EXISTS ${ROOT}/examples/${id}/main.cpp)
		set(SOURCE ${ROOT}/examples/${id}/main.cpp)
	endif()
	configure_file(src/wrap.cpp.in ${CMAKE_BINARY_DIR}/wrap/${id}.cpp @ONLY)
	list(APPEND sample_sources ${CMAKE_BINARY_DIR}/wrap/${id}.cpp)
endforeach()
file(WRITE ${CMAKE_BINARY_DIR}/samples.txt "${PS5_SAMPLES}")

file(GLOB base_sources ${ROOT}/base/*.cpp)
list(FILTER base_sources EXCLUDE REGEX "VulkanAndroid|VulkanOHOS")
set(third_party_sources
	${ROOT}/external/imgui/imgui.cpp
	${ROOT}/external/imgui/imgui_demo.cpp
	${ROOT}/external/imgui/imgui_draw.cpp
	${ROOT}/external/imgui/imgui_widgets.cpp
	# libktx reads the samples' .ktx files; its Vulkan calls (vkloader.c) go
	# through volk like the rest
	${ROOT}/external/ktx/lib/texture.c
	${ROOT}/external/ktx/lib/hashlist.c
	${ROOT}/external/ktx/lib/checkheader.c
	${ROOT}/external/ktx/lib/swap.c
	${ROOT}/external/ktx/lib/memstream.c
	${ROOT}/external/ktx/lib/filestream.c
	${ROOT}/external/ktx/lib/vkloader.c
	third_party/volk/volk.c)
set_source_files_properties(${third_party_sources} PROPERTIES COMPILE_OPTIONS "-w")

if(PS5_HOST_REFERENCE)
	set(platform_source src/platform_host.c)
	set(app_root ${PS5_HOST_APP_ROOT})
	set(surface_platform VK_USE_PLATFORM_HEADLESS_EXT PS5_HOST_REFERENCE "PS5_APP_ROOT=\"${PS5_HOST_APP_ROOT}\"")
else()
	set(platform_source src/platform.c)
	set(app_root /app0)
	set(surface_platform _DIRECT2DISPLAY)
endif()
add_library(samples OBJECT
	${base_sources}
	${third_party_sources}
	${sample_sources}
	src/main.cpp
	src/samples.cpp
	src/example_ps5.cpp
	${platform_source})
target_compile_definitions(samples PRIVATE
	VK_EXAMPLE_PS5
	"PS5_TITLE_NAME=\"${PS5_TITLE_NAME}\""
	${surface_platform}
	VK_NO_PROTOTYPES
	NDEBUG
	VK_EXAMPLE_ASSETS_DIR="${app_root}/assets/"
	VK_EXAMPLE_SHADERS_DIR="${app_root}/shaders/")
target_include_directories(samples PRIVATE
	${ROOT}/external
	${ROOT}/external/glm
	${ROOT}/external/imgui
	${ROOT}/external/tinygltf
	${ROOT}/external/ktx/include
	${ROOT}/external/ktx/other_include
	${ROOT}/base
	third_party/volk
	src)
set_target_properties(samples PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON C_STANDARD 11)
# Every unit sees volk's declarations first: the Vulkan commands are volk's
# pointers, filled from the RADV linked into the title.
# -fno-omit-frame-pointer: the console's crash backtraces are frame-pointer walks.
target_compile_options(samples PRIVATE
	-O2 -g1 -ffunction-sections -fdata-sections -fno-omit-frame-pointer
	"SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/third_party/volk/volk.h")

# The UI module, when the title has it: PS5_VKHomebrewUI's kit, GPL-3.0-or-later
# (ui/README.md). Without ps5/ui/ nothing of it is built.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/ui/ui.cmake)
	include(ui/ui.cmake)
else()
	file(REMOVE ${CMAKE_BINARY_DIR}/ui.txt)
endif()

if(SMM2_GAME_ARCHIVE)
	if(NOT EXISTS "${SMM2_GAME_ARCHIVE}")
		message(FATAL_ERROR "SMM2_GAME_ARCHIVE does not exist: ${SMM2_GAME_ARCHIVE}")
	endif()
	if(NOT IS_DIRECTORY "${SMM2_RUNTIME_DIR}")
		message(FATAL_ERROR "Set SMM2_RUNTIME_DIR to recomp/runtime when linking the SMM2 archive")
	endif()
	target_sources(samples PRIVATE src/smm2_game_probe.c)
	target_include_directories(samples PRIVATE "${SMM2_RUNTIME_DIR}")
	target_compile_definitions(samples PRIVATE SMM2_GAME_LINKED=1)
	if(SMM2_RUNTIME_OBJECT_DIR)
		option(SMM2_SHADER_CACHE_ONLY "Test the packed shader cache with the baseline PS5 boot" OFF)
		option(SMM2_PIPELINE_CACHE_TEST "Test pipeline warming with the baseline PS5 RomFS" OFF)
		if(SMM2_SHADER_CACHE_ONLY AND SMM2_PIPELINE_CACHE_TEST)
			message(FATAL_ERROR "Select one PS5 cache test profile")
		endif()
		if(SMM2_SHADER_CACHE_ONLY)
			set_property(SOURCE src/main.cpp APPEND PROPERTY COMPILE_DEFINITIONS SMM2_SHADER_CACHE_ONLY=1)
		elseif(SMM2_PIPELINE_CACHE_TEST)
			set_property(SOURCE src/main.cpp APPEND PROPERTY COMPILE_DEFINITIONS SMM2_PIPELINE_CACHE_TEST=1)
		endif()
		if(NOT IS_DIRECTORY "${SMM2_RUNTIME_OBJECT_DIR}/rt")
			message(FATAL_ERROR "SMM2_RUNTIME_OBJECT_DIR must contain rt/*.o from make ps5-runtime-objects")
		endif()
		set(SMM2_RUNTIME_OBJECTS
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/kernel.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/dispatch.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/ipc.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/fnprof.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/gamelib.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/loader.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/archive.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/romfs_build.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/fs.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/time.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/hid_set.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/am.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/acc.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/misc.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/audio.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/mii.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/friend.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/nifm.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/bsd.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/bsd_host.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/ssl.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/names.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/ldn.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/amiibo_core.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/services/nfp.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/http.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/json.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/netcfg.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/nextendo.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/online.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/roots.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/secure_store.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/token.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/vlan.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/net/embed_server.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/swkbd.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/shader_rank.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/worker_guard.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/zstd_lib.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/platform/ps5.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/heaps.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/nvn_boot.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/vi.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/pl.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/objects.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/cmdbuf.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/formats.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/texpatch.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/shader_ahead.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/buildsync.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/tegra.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/game_hooks.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/input.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/bindings.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/touch.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/hle/padscript.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/device.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/exec.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/shaders.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/textures.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/ahead.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/vma.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/pipeline_catalog.o"
			# the startup splash (its files: recomp ps5/link_title.sh, assets/splash)
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/splash.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/splash_screen.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/astc.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/bcsoft.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/maxwell/program.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/maxwell/translate.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/output_scale.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/framegen.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/framegen_src.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/framegen_by.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/scale_filter.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/crt_params.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/hdr.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/fg_ext.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/fg_mihawkgen.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/fg_zerofg.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/fg_ffx_of.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/fg_mako.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/mihawkgen_fg_common.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/mihawkgen_fg_vulkan.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/mihawkgen_fg_neural.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/mihawkgen_fg_splat.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/zerofg_zerofg.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/zerofg_df_context.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/zerofg_rc7_context.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/fg/zerofg_hud_layer.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/color_filter.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/smaa_data.o"
			# the overlay: the settings preview and its presenter (runtime/ui/ps5_presenter.mm, in place of
			# src/smm2_vk_host_stubs.c's empty menu), the runtime's ImGui (1.91.9) and its Vulkan backend
			# the settings (runtime/settings.c: smm2.ini in the data root, read at the renderer's start, written by the
			# menu's bound cards), in place of the stubs' fixed defaults
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/settings.o"
			# the built-in guide (services/am.c's offline web applet)
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/guide.o"
			# the PS5 menu Mods tab: the offline game mods and the player's installed mods (recomp plan 2026-12-15-ps5-menu-mods)
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1_extras.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smw_goal.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/muncher_hitbox.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/ps5_mods.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/smm1_audio.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/lyt_formats.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/lanky.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/costume.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/player_model.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/romfs_overlay.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/smm1_data.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/costume_gen.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/costume_index.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/bfres.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/lyt_player.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/lyt_raster.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/title_letters/anim.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/title_letters/effects.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/title_letters/hit.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/title_letters/letters.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/title_letters/spawn.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/title_letters/title_letters.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/lay.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/triggers.o"
			# the rest of the mod layer (Online: Course World, the Endless Challenge, 100 Mario, OpenCourse World)
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/audio_guard.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/backend.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/boot.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/bridge.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/coop.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/course.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/course_pack.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/course_preload.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/edit.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/edit_ctl.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/endless.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/hooks.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/hybrid.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/ocw.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/online.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/online_rules.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/online_setup.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/pc_editor.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/quick_retry.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/relabel.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/relax.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/server.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/settings.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/setup_card.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/skip_intro.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/ending.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/flow.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/rescue.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/smm1/screens.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/superworld.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/supply.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/supply_rules.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/games/smm2/mods/world.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/usermods.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/mods.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/ui/ps5_presenter.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/ui/ps5_menu.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/ps5_menu_assets.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/rt/nvn/vulkan/imgui_glue.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/imgui/imgui.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/imgui/imgui_draw.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/imgui/imgui_tables.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/imgui/imgui_widgets.o"
			"${SMM2_RUNTIME_OBJECT_DIR}/imgui/imgui_impl_vulkan.o")
		# all of Mbed TLS (the game's ssl service, HTTPS: runtime/net/mbedtls_user_config.h)
		file(GLOB SMM2_MBEDTLS_OBJECTS "${SMM2_RUNTIME_OBJECT_DIR}/mbedtls/*.o")
		list(APPEND SMM2_RUNTIME_OBJECTS ${SMM2_MBEDTLS_OBJECTS})
		foreach(required kernel.o dispatch.o ipc.o fnprof.o gamelib.o loader.o)
			if(NOT EXISTS "${SMM2_RUNTIME_OBJECT_DIR}/rt/${required}")
				message(FATAL_ERROR "Missing runtime object: ${SMM2_RUNTIME_OBJECT_DIR}/rt/${required}")
			endif()
		endforeach()
		foreach(object IN LISTS SMM2_RUNTIME_OBJECTS)
			if(NOT EXISTS "${object}")
				message(FATAL_ERROR "Missing runtime object: ${object}")
			endif()
		endforeach()
		target_compile_definitions(samples PRIVATE SMM2_RUNTIME_LINKED=1 GUEST_ORIGIN=0x1000000000ull)
		# The renderer: the runtime's Vulkan backend on the PS5 SDL video driver (src/smm2_nvn_headless.c: the
		# headless stand-in that validated the boot, kept for reference)
		target_sources(samples PRIVATE src/smm2_game_hook_stubs.c src/smm2_vk_host_stubs.c src/smm2_shared_mutex.cpp)
		# The game's title runs the game (src/main.cpp: ui_run) and never a sample: the sample framework - base/, the
		# samples, the launcher, ImGui 1.65 and libktx - stays out of it. (The runtime's ImGui 1.91.9 draws the
		# overlay; the two versions define the same symbols.)
		get_target_property(smm2_title_sources samples SOURCES)
		list(REMOVE_ITEM smm2_title_sources ${base_sources} ${sample_sources} src/samples.cpp src/example_ps5.cpp)
		list(FILTER smm2_title_sources EXCLUDE REGEX "/external/(imgui|ktx)/")
		set_property(TARGET samples PROPERTY SOURCES ${smm2_title_sources})
	else()
		target_sources(samples PRIVATE src/smm2_link_probe_stubs.c)
	endif()
endif()

if(PS5_HOST_REFERENCE)
	add_executable(ps5-samples-host $<TARGET_OBJECTS:samples>)
	target_link_libraries(ps5-samples-host PRIVATE dl pthread)
	return()
endif()

# Link, sign and package: the title folder in dist/<TITLE_ID>/
set(SMM2_LINK_INPUTS)
if(SMM2_GAME_ARCHIVE)
	list(APPEND SMM2_LINK_INPUTS "${SMM2_GAME_ARCHIVE}")
	if(SMM2_RUNTIME_OBJECT_DIR)
		list(APPEND SMM2_LINK_INPUTS ${SMM2_RUNTIME_OBJECTS} ${SMM2_RUNTIME_EXTRA_LIBS})
	endif()
endif()
add_custom_command(
	OUTPUT ${CMAKE_BINARY_DIR}/eboot.elf
	COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tools/link-title.sh ${CMAKE_BINARY_DIR} ${PS5_VULKAN_DIR} ${PS5_PAYLOAD_SDK} "$<TARGET_OBJECTS:samples>" ${SMM2_LINK_INPUTS}
	DEPENDS samples "$<TARGET_OBJECTS:samples>" ${CMAKE_CURRENT_SOURCE_DIR}/tools/link-title.sh ${SMM2_LINK_INPUTS}
		${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/param.json
	COMMAND_EXPAND_LISTS
	VERBATIM)
add_custom_target(title ALL DEPENDS ${CMAKE_BINARY_DIR}/eboot.elf)
