// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 \xx
 *
 * This file is a downstream extension and NOT affiliated, endorsed by,
 * or maintained by the official KernelSU developers.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */
#ifndef __KSU_H_TOOLKIT
#define __KSU_H_TOOLKIT

// extensions
#define CHANGE_MANAGER_UID 	10006
#define KSU_UMOUNT_GETSIZE 	107	// get list size // shit is u8 we cant fit 10k+ on it
#define KSU_UMOUNT_GETLIST 	108	// get list
#define GET_SULOG_DUMP		10009	// get sulog dump, max, last 100 escalations, deprecated
#define GET_SULOG_DUMP_V2	10010	// get sulog dump, timestamped, last 250 escalations
#define CHANGE_KSUVER		10011	// change ksu version
#define CHANGE_SPOOF_UNAME	10012	// spoof uname
#define CHANGE_KSUFLAGS		10013	// change ksuflags, do the bit calc on your own, 0 + 1 + 2 + 4 + 8 blah

static uint32_t ksuver_override = 0;
static uint32_t ksuflags_override = 0;

static inline int toolkit_write_reply(void __user *u_arg)
{
#ifdef CONFIG_COMPAT
	if (is_compat_task()) {
		compat_uptr_t c_reply = (compat_uptr_t)(uintptr_t)u_arg;
		return !!copy_to_user(u_arg, &c_reply, sizeof(c_reply));
	}
#endif
	uintptr_t reply = (uintptr_t)u_arg;
	return !!copy_to_user(u_arg, &reply, sizeof(reply));
}

static inline int toolkit_handle_sys_reboot(int magic1, int magic2, unsigned int cmd, void __user **arg)
{
	// only root is allowed for these commands
	if (!!current_uid().val)
		return 0;

	if (magic2 == CHANGE_MANAGER_UID)
		goto change_manager_uid;

	// deprecated
	if (magic2 == GET_SULOG_DUMP)
		return 0;

	if (magic2 == GET_SULOG_DUMP_V2)
		goto get_sulog_dump_v2;

	if (magic2 == CHANGE_KSUVER)
		goto change_ksuver;

	if (magic2 == CHANGE_SPOOF_UNAME)
		goto change_spoof_uname;

	if (magic2 == CHANGE_KSUFLAGS)
		goto change_ksuflags;
	
	return 0;

change_manager_uid:
	pr_info("toolkit: ksu_set_manager_appid to: %d\n", cmd);
	ksu_set_manager_appid(cmd);

	if (cmd != ksu_get_manager_appid())
		return 0;
	
	return toolkit_write_reply(*arg);

get_sulog_dump_v2:
	if (!!send_sulog_dump(*arg))
		return 0;

	return toolkit_write_reply(*arg);

change_ksuver:
	pr_info("toolkit: ksu_change_ksuver to: %d\n", cmd);
	ksuver_override = cmd;

	return toolkit_write_reply(*arg);

// WARNING!!! triple ptr zone! ***
// https://wiki.c2.com/?ThreeStarProgrammer
// https://github.com/backslashxx/ksu_toolkit/pull/1
change_spoof_uname:
{ // scope ++
	char release_buf[65] = { 0 };
	char version_buf[65] = { 0 };
	static char original_release_buf[65] = {0};
	static char original_version_buf[65] = {0};

	// basically void * void __user * void __user *arg
	void ***ppptr = (void ***)(uintptr_t)arg;

	// user pointer storage
	uintptr_t u_pptr = 0;
	uintptr_t u_ptr = 0;

	pr_info("toolkit: ppptr: 0x%lx \n", (uintptr_t)ppptr);

	// arg here is ***, dereference to pull out **
#ifdef CONFIG_COMPAT
	if (is_compat_task()) {
		compat_uptr_t c_pptr = 0;
		compat_uptr_t c_ptr = 0;
		if (copy_from_user(&c_pptr, (void __user *)*ppptr, sizeof(c_pptr)))
			return 0;
		u_pptr = (uintptr_t)c_pptr;
		pr_info("toolkit: u_pptr: 0x%lx \n", (unsigned long)u_pptr);
		if (copy_from_user(&c_ptr, (void __user *)u_pptr, sizeof(c_ptr)))
			return 0;
		u_ptr = (uintptr_t)c_ptr;
	} else
#endif
	{
		if (copy_from_user(&u_pptr, (void __user *)*ppptr, sizeof(u_pptr)))
			return 0;

		pr_info("toolkit: u_pptr: 0x%lx \n", (unsigned long)u_pptr);

		// now we got the __user **
		// we cannot dereference this as this is __user
		// we just do another copy_from_user to get it
		if (copy_from_user(&u_ptr, (void __user *)u_pptr, sizeof(u_ptr)))
			return 0;
	}

	pr_info("toolkit: u_ptr: 0x%lx \n", (unsigned long)u_ptr);

	// for release
	long rel_len = strncpy_from_user(release_buf, (char __user *)u_ptr, sizeof(release_buf));
	if (rel_len < 0 || rel_len >= (long)sizeof(release_buf))
		return 0;
	release_buf[rel_len] = '\0';

	// for version
	if (strncpy_from_user(version_buf, (char __user *)(u_ptr + (size_t)rel_len + 1), sizeof(version_buf)) < 0)
		return 0;
	version_buf[sizeof(version_buf) - 1] = '\0';

	constexpr char d[] = "default";

	down_write(&uts_sem);
	struct new_utsname *u = utsname();
	if (original_release_buf[0] == '\0') {
		// we save current version as the original before modifying
		strscpy(original_release_buf, u->release, sizeof(original_release_buf));
		strscpy(original_version_buf, u->version, sizeof(original_version_buf));
		pr_info("toolkit: original uname saved: %s %s\n", original_release_buf, original_version_buf);
	}

	if (!memcmp_inline(release_buf, d, sizeof(d)))
		memcpy(release_buf, original_release_buf, sizeof(release_buf));
	if (!memcmp_inline(version_buf, d, sizeof(d)))
		memcpy(version_buf, original_version_buf, sizeof(version_buf));

	strscpy(u->release, release_buf, sizeof(u->release));
	strscpy(u->version, version_buf, sizeof(u->version));
	up_write(&uts_sem);

	pr_info("toolkit: spoofing kernel to: %s - %s\n", release_buf, version_buf);

	// we write our confirmation on **
	return toolkit_write_reply(*arg);
	
} // scope --

change_ksuflags:
	pr_info("toolkit: ksu_change_ksuflags to: %d\n", cmd);
	ksuflags_override = cmd;

	return toolkit_write_reply(*arg);
}

#endif // __KSU_H_TOOLKIT
