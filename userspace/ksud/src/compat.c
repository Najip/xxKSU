// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Copyright (C) 2026 \xx
 *
 * This file is a downstream extension and NOT affiliated, endorsed by,
 * or maintained by the official KernelSU developers.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 */
#include <stddef.h>
#include <stdint.h>
#include <dlfcn.h>

/**
 * compat handling for: https://github.com/tiann/KernelSU/pull/3624
 * - __system_property_read_callback does not exist on Android 7.x
 *
 * ref:
 * - https://t.me/kowchannelchat/281510
 * - https://github.com/GrapheneOS/platform_bionic/blob/b95b08888b9eb6465c21d5840cce59dc463bfdef/libc/bionic/system_property_api.cpp#L78
 * - https://android.googlesource.com/platform/bionic/+/0d787c1fa18c6a1f29ef9840e28a68cf077be1de/libc/bionic/system_properties.c
 *
 */
__attribute__((used))
void compat_system_property_read_callback(const void *pi,
		void (*callback)(void *, const char *, const char *, uint32_t),
		void *cookie)
{
	typedef void (*cb_fn_t)(const void *,
			void (*)(void *, const char *, const char *, uint32_t),
			void *);
	typedef int (*read_fn_t)(const void *, char *, char *);

	static cb_fn_t cb_fn;
	static read_fn_t read_fn;
	static int resolved; /* 0 = init, 1 = cb_fn, 2 = read_fn */

#define PROP_VALUE_MAX 92
#define PROP_NAME_MAX 256
	char value[PROP_VALUE_MAX];
	char name[PROP_NAME_MAX];

	int state = __atomic_load_n(&resolved, __ATOMIC_ACQUIRE);
	if (state == 0) {
		cb_fn_t f1 = (cb_fn_t)dlsym(RTLD_DEFAULT, "__system_property_read_callback");
		if (f1) {
			__atomic_store_n(&cb_fn, f1, __ATOMIC_RELEASE);
			__atomic_store_n(&resolved, 1, __ATOMIC_RELEASE);
			state = 1;
		} else {
			read_fn_t f2 = (read_fn_t)dlsym(RTLD_DEFAULT, "__system_property_read");
			if (!f2)
				__builtin_trap();
			__atomic_store_n(&read_fn, f2, __ATOMIC_RELEASE);
			__atomic_store_n(&resolved, 2, __ATOMIC_RELEASE);
			state = 2;
		}
	}

	if (state == 1) {
		__atomic_load_n(&cb_fn, __ATOMIC_ACQUIRE)(pi, callback, cookie);
		return;
	}

	if (!callback)
		return;

	value[0] = 0;
	name[0] = 0;

	// NOTE: make sure to check for pi, it is *'d right after
	// __system_property_read returns value length, not property serial; pass 0 for serial
	if (!!pi)
		(void)__atomic_load_n(&read_fn, __ATOMIC_ACQUIRE)(pi, name, value);

	callback(cookie, name, value, 0);
}
