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

#ifndef CONFIG_ARM
#error "only meant for ARM"
#endif

// ref: https://elixir.bootlin.com/linux/v4.14.1/source/include/uapi/asm-generic/unistd.h
// ref: https://elixir.bootlin.com/linux/v4.14.1/source/arch/arm64/include/asm/unistd32.h
// ref: https://elixir.bootlin.com/linux/v4.14.1/source/arch/arm64/include/asm/unistd.h

#define __ARMEABI_reboot	88
#define __ARMEABI_execve	11
#define __ARMEABI_execveat	387
#define __ARMEABI_faccessat	334
#define __ARMEABI_fstatat64	327
#define __ARMEABI_fstat64	197
#define __ARMEABI_read		3

static void *armeabi_reboot __read_mostly = nullptr;
asmlinkage long hook_armeabi_reboot(int magic1, int magic2, unsigned int cmd, void __user *arg)
{
	ksu_handle_sys_reboot(magic1, magic2, cmd, &arg);
	return sys_reboot(magic1, magic2, cmd, arg);
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 7, 0)
static void *armeabi_execve __read_mostly = nullptr;
asmlinkage long hook_armeabi_execve(const char __user * filename, const char __user *const __user * argv, const char __user *const __user * envp)
{
	if (unlikely(ksu_handle_sys_execve(&filename, (void ***)&argv, (void ***)&envp)))
		return 0;
	return sys_execve(filename, argv, envp);
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(3, 19, 0)
__weak long sys_execveat(int fd, const char __user * filename, const char __user *const __user * argv, const char __user *const __user * envp, int flags) { return -ENOSYS; }
#endif
static void *armeabi_execveat __read_mostly = nullptr;
asmlinkage long hook_armeabi_execveat(int fd, const char __user * filename, const char __user *const __user * argv, const char __user *const __user * envp, int flags)
{
	if (unlikely(ksu_handle_sys_execveat(&fd, &filename, (void ***)&argv, (void ***)&envp, &flags)))
		return 0;
	return sys_execveat(fd, filename, argv, envp, flags);
}

#else /* sys_execve_oabi */ /* NOTE: execveat is not on this unless someone makes one !! */

/**
 *  on 3.0 / 3.4 ARM, sys_execve sc entry accepts 3 args (r0, r1, r2)
 *  however, sys_execve on that version, needs 4. the kernel does this small wrapper
 *  where it puts sp + 8 on r3. without it, hook won't work.
 *
 * // arch/arm/kernel/entry-common.S
 *
 * sys_execve_wrapper:
 *		add	r3, sp, #S_OFF
 *		b	sys_execve
 * ENDPROC(sys_execve_wrapper)
 *
 */
struct pt_regs;
static void *armeabi_execve __read_mostly = nullptr;
__attribute__((used))
asmlinkage long hook_sys_execve(const char __user *filenamei, const char __user *const __user *argv, const char __user *const __user *envp, struct pt_regs *regs)
{
	if (unlikely(ksu_handle_sys_execve(&filenamei, (void ***)&argv, (void ***)&envp)))
		return 0;
	return sys_execve(filenamei, argv, envp, regs);
}

#define S_OFF "8"
asm(
".text				\n"
".p2align 2			\n"
".global hook_armeabi_execve	\n"
"hook_armeabi_execve:		\n"
"	add r3, sp, #" S_OFF "	\n"
"	b   hook_sys_execve	\n"
);
extern void hook_armeabi_execve(void);
#undef S_OFF

#endif /* sys_execve_oabi */


static void *armeabi_faccessat __read_mostly = nullptr;
asmlinkage long hook_armeabi_faccessat(int dfd, const char __user * filename, int mode)
{
	ksu_handle_faccessat(&dfd, &filename, &mode, NULL);
	return sys_faccessat(dfd, filename, mode);
}

static void *armeabi_fstatat64 __read_mostly = nullptr;
asmlinkage long hook_armeabi_fstatat64(int dfd, const char __user * filename, struct stat64 __user * statbuf, int flag)
{
	ksu_handle_stat(&dfd, &filename, &flag);
	return sys_fstatat64(dfd, filename, statbuf, flag);
}

static void *armeabi_fstat64 __read_mostly = nullptr;
asmlinkage long hook_armeabi_fstat64_ret(unsigned long fd, struct stat64 __user * statbuf)
{
	// we handle it like rp
	long ret = sys_fstat64(fd, statbuf);
	if (!ret)
		ksu_handle_fstat64_ret(&fd, &statbuf);
	return ret;
}

static void *armeabi_read __read_mostly = nullptr;
asmlinkage long hook_armeabi_read(unsigned int fd, char __user *buf, size_t count)
{
	ksu_handle_sys_read_fd(fd);
	return sys_read(fd, buf, count);
}

static int ksu_syscall_table_restore(void *data)
{
	set_user_nice(current, 19); // low prio

loop_start:

	msleep(1000);

	if (*(volatile bool *)&ksu_vfs_read_hook)
		goto loop_start;

	restore_syscall((void *)&armeabi_fstat64, __ARMEABI_fstat64, (void *)hook_armeabi_fstat64_ret, native_sct);
	restore_syscall((void *)&armeabi_read, __ARMEABI_read, (void *)hook_armeabi_read, native_sct);
	
	return 0;
}

static DEFINE_MUTEX(sucompat_toggle_mutex);

static void syscall_table_sucompat_enable()
{
	guarded_mutex_lock(&sucompat_toggle_mutex);

	replace_syscall((void *)&armeabi_execve, __ARMEABI_execve, (void *)hook_armeabi_execve, native_sct);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 19, 0) || defined(__NR_execveat)
	replace_syscall((void *)&armeabi_execveat, __ARMEABI_execveat, (void *)hook_armeabi_execveat, native_sct);
#endif
	replace_syscall((void *)&armeabi_faccessat, __ARMEABI_faccessat, (void *)hook_armeabi_faccessat, native_sct);
	replace_syscall((void *)&armeabi_fstatat64, __ARMEABI_fstatat64, (void *)hook_armeabi_fstatat64, native_sct);
}

static void syscall_table_sucompat_disable()
{
	guarded_mutex_lock(&sucompat_toggle_mutex);

#ifdef CONFIG_KSU_FEATURE_ADBROOT
	if (!ksu_adb_root) {
		restore_syscall((void *)&armeabi_execve, __ARMEABI_execve, (void *)hook_armeabi_execve, native_sct);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 19, 0) || defined(__NR_execveat)
		restore_syscall((void *)&armeabi_execveat, __ARMEABI_execveat, (void *)hook_armeabi_execveat, native_sct);
#endif
	}
#else
	restore_syscall((void *)&armeabi_execve, __ARMEABI_execve, (void *)hook_armeabi_execve, native_sct);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 19, 0) || defined(__NR_execveat)
	restore_syscall((void *)&armeabi_execveat, __ARMEABI_execveat, (void *)hook_armeabi_execveat, native_sct);
#endif
#endif
	restore_syscall((void *)&armeabi_faccessat, __ARMEABI_faccessat, (void *)hook_armeabi_faccessat, native_sct);
	restore_syscall((void *)&armeabi_fstatat64, __ARMEABI_fstatat64, (void *)hook_armeabi_fstatat64, native_sct);
}

#if defined(CONFIG_KSU_TAMPER_SYSCALL_TABLE) && defined(CONFIG_KSU_FEATURE_ADBROOT)
static void syscall_table_execve_sync(void)
{
	guarded_mutex_lock(&sucompat_toggle_mutex);

	if (ksu_su_compat_enabled || ksu_adb_root) {
		replace_syscall((void *)&armeabi_execve, __ARMEABI_execve, (void *)hook_armeabi_execve, native_sct);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 19, 0) || defined(__NR_execveat)
		replace_syscall((void *)&armeabi_execveat, __ARMEABI_execveat, (void *)hook_armeabi_execveat, native_sct);
#endif
	} else {
		restore_syscall((void *)&armeabi_execve, __ARMEABI_execve, (void *)hook_armeabi_execve, native_sct);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(3, 19, 0) || defined(__NR_execveat)
		restore_syscall((void *)&armeabi_execveat, __ARMEABI_execveat, (void *)hook_armeabi_execveat, native_sct);
#endif
	}
}
#endif

static void syscall_table_ksud_hook_init()
{
	replace_syscall((void *)&armeabi_reboot, __ARMEABI_reboot, (void *)hook_armeabi_reboot, native_sct);
	replace_syscall((void *)&armeabi_fstat64, __ARMEABI_fstat64, (void *)hook_armeabi_fstat64_ret, native_sct);
	replace_syscall((void *)&armeabi_read, __ARMEABI_read, (void *)hook_armeabi_read, native_sct);

	// start unreg kthread
	kthread_run(ksu_syscall_table_restore, NULL, "kthread");
}

static __init int ksu_syscall_table_hook_init()
{
	// enable on init!
	syscall_table_sucompat_enable();
	syscall_table_ksud_hook_init();

	return 0;
}

// EOF
