/*
 * PS5 Vulkan Template - the title: one program (src/samples.cpp), run at once.
 *
 * The menu, the test-run harness and the screenshot path were removed: the SMM2 title
 * has a single program, so the launch starts it, and the title ends when the program does.
 *
 * Copyright (C) 2026 Mihawk
 *
 * This code is licensed under the MIT license (MIT) (http://opensource.org/licenses/MIT)
 */

#if defined(SMM2_RUNTIME_LINKED)
#include "platform.h"  // (the game's title: no sample framework linked - ps5/CMakeLists.txt)
#else
#include "vulkanexamplebase.h"
#include "ps5_samples.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

#if defined(SMM2_RUNTIME_LINKED)
#include "smm2_game_probe.h"
// The runtime's window and input loop (nvn/vulkan/device.c): the PS5 SDL video driver's display, the renderer's
// swapchain; returns only when a reboot is asked for (never in this title)
extern "C" int ui_run(void);
extern "C" void smm2_host_diagnostics_start(void);
extern "C" void smm2_prepare_startup(void);
#endif

#if !defined(PS5_HOST_REFERENCE)
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);
#endif

int main()
{
	platform_init(PS5_TITLE_NAME);
	// The program reports on std::cout and std::cerr: both reach klog
	std::cout.rdbuf(std::cerr.rdbuf());
#if !defined(SMM2_RUNTIME_LINKED)  // (the game opens the pad through SDL)
	pad_open();
#endif
#if defined(PS5_HOST_REFERENCE)
	// The PC's Vulkan loader
	if (volkInitialize() != VK_SUCCESS) {
		say("no Vulkan loader");
		return 1;
	}
#else
	// Vulkan's commands come from the RADV linked into the title, through volk
	volkInitializeCustom(vk_icdGetInstanceProcAddr);
#endif

#if defined(SMM2_RUNTIME_LINKED)
	// The game itself: the checks of the boot checkpoint, then the guest on its threads with no time budget, and
	// this thread hands the display to the game's renderer (the template's sample never takes it)
#if defined(SMM2_SHADER_CACHE_ONLY)
	if (setenv("SMM2_PS5_SHADER_CACHE_ONLY", "1", 1) != 0) {
		say("could not configure shader cache test");
		return 1;
	}
#elif defined(SMM2_PIPELINE_CACHE_TEST)
	if (setenv("SMM2_PS5_PIPELINE_CACHE_TEST", "1", 1) != 0) {
		say("could not configure pipeline cache test");
		return 1;
	}
#endif
	// /app0/recomp.env: NAME=value per line, as the runtime reads it on its other platforms (SMM2_* and LARECOMP_* only;
	// what is set above is kept) - switches such as SMM2_SCALE_PROF without a rebuild
	if (FILE *env = fopen("/app0/recomp.env", "r")) {
		char line[1024];
		while (fgets(line, sizeof line, env)) {
			line[strcspn(line, "\r\n")] = 0;
			char *eq = strchr(line, '=');
			if (!eq || eq == line || line[0] == '#') continue;
			*eq++ = 0;
			if (strncmp(line, "SMM2_", 5) && strncmp(line, "LARECOMP_", 9)) continue;
			setenv(line, eq, 0);
		}
		fclose(env);
	}
	(void)smm2_game_probe();
	(void)smm2_exefs_probe();
	smm2_prepare_startup();
	(void)smm2_romfs_probe();
	smm2_boot_unbounded = true;
	smm2_boot_checkpoint_probe();
	say("SMM2: %s", smm2_boot_checkpoint_probe_line());
	if (strcmp(smm2_boot_checkpoint_probe_line(), "Guest initialization running") != 0) {
		say("SMM2: the game did not start (log: %s)", smm2_probe_log_path());
		return 1;
	}
	smm2_host_diagnostics_start();  // (src/smm2_vk_host_stubs.c: SDL's messages and the frame rate in the log)
	return ui_run();
#else

	if (ps5SampleCount == 0) {
		say("no program linked in (src/samples.cpp)");
		return 1;
	}
	VulkanExampleBase *example = ps5Samples[0].create();
	int status = 0;
	try {
		if (!example->initVulkan()) {
			throw std::runtime_error("initVulkan failed");
		}
		example->prepare();
		example->renderLoop();
	} catch (const std::exception &e) {
		say("program failed: %s", e.what());
		status = 1;
	}
	if (example->vulkanDevice) {
		vkDeviceWaitIdle(example->vulkanDevice->logicalDevice);
	}
	delete example;
	say("ends: status %d", status);
	return status;
#endif
}
