#pragma once

#include <zephyr/kernel.h>

#if defined(CONFIG_KABOT_TELEMETRY_STACKS_PSRAM)
/* Reuse Zephyr's stack sizing/alignment and static-thread registration. */
#define KABOT_TELEMETRY_STACK_DEFINE(name, size)                                                   \
	Z_KERNEL_STACK_DEFINE_IN(name, size,                                                      \
				 __attribute__((section(".ext_ram_noinit." #name))));             \
	K_THREAD_HW_SHADOW_STACK_DEFINE(name, K_THREAD_HW_SHADOW_STACK_SIZE(size))

#define KABOT_TELEMETRY_THREAD_DEFINE(name, size, entry, p1, p2, p3, priority, options, delay)       \
	KABOT_TELEMETRY_STACK_DEFINE(_k_thread_stack_##name, size);                                \
	Z_THREAD_COMMON_DEFINE(name, size, entry, p1, p2, p3, priority, options, delay)
#else
#define KABOT_TELEMETRY_STACK_DEFINE(name, size) K_THREAD_STACK_DEFINE(name, size)
#define KABOT_TELEMETRY_THREAD_DEFINE(name, size, entry, p1, p2, p3, priority, options, delay)       \
	K_THREAD_DEFINE(name, size, entry, p1, p2, p3, priority, options, delay)
#endif
