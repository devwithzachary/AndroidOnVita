/*
 * fw_extractor.c - On-device Venezia / VIP firmware extractor for AndroidOnVita
 *
 * Uses VitaOS SceSblFwLoaderForDriver to decrypt the console's own
 * os0:kd/vipimg.skprx into <mount>android/firmware/venezia/vipimg.bin so that
 * no proprietary Sony firmware is ever bundled with AndroidOnVita.
 *
 * Licensed under the GNU General Public License v3.0 (GPL-3.0)
 */

#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/io/fcntl.h>
#include <psp2kern/io/stat.h>
#include <psp2kern/kernel/sysclib.h>
#include <stdint.h>
#include <string.h>

extern int ksceSblFwLoaderLock(const char *path, int flags);
extern int ksceSblFwLoaderLoad(int seg, void *buf, SceSize max_size, SceSize *out_size);
extern int ksceSblFwLoaderUnlock(void);

/* Keep all large buffers static to stay within the 4 KB kernel stack. */
static uint8_t g_chunk[4096];
static char g_mount[16];
static char g_dir[96];
static char g_dst[128];

static void parse_mount_arg(SceSize argc, const void *args) {
	int valid = 0;

	if (argc >= 4 && argc <= 16 && args != NULL) {
		SceSize copy_len = argc;
		if (copy_len > sizeof(g_mount) - 1)
			copy_len = sizeof(g_mount) - 1;
		memcpy(g_mount, args, copy_len);
		g_mount[copy_len] = '\0';

		size_t len = strlen(g_mount);
		if (len >= 4 && g_mount[len - 1] == ':') {
			valid = 1;
			for (size_t i = 0; i < len - 1; i++) {
				char c = g_mount[i];
				int is_alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
				if (!is_alnum) {
					valid = 0;
					break;
				}
			}
		}
	}

	if (!valid) {
		memcpy(g_mount, "ux0:", 5);
	}
}

void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args) {
	parse_mount_arg(argc, args);

	snprintf(g_dir, sizeof(g_dir), "%sandroid", g_mount);
	ksceIoMkdir(g_dir, 0777);
	snprintf(g_dir, sizeof(g_dir), "%sandroid/firmware", g_mount);
	ksceIoMkdir(g_dir, 0777);
	snprintf(g_dir, sizeof(g_dir), "%sandroid/firmware/venezia", g_mount);
	ksceIoMkdir(g_dir, 0777);

	snprintf(g_dst, sizeof(g_dst), "%sandroid/firmware/venezia/vipimg.bin", g_mount);

	const SceSize buf_size = 0x100000;
	SceUID uid = ksceKernelAllocMemBlock("aov_vipfw",
	                                     SCE_KERNEL_MEMBLOCK_TYPE_KERNEL_RW,
	                                     buf_size, NULL);
	if (uid < 0)
		return SCE_KERNEL_START_NO_RESIDENT;

	void *base = NULL;
	int brc = ksceKernelGetMemBlockBase(uid, &base);
	if (brc < 0 || !base) {
		ksceKernelFreeMemBlock(uid);
		return SCE_KERNEL_START_NO_RESIDENT;
	}

	int lrc = ksceSblFwLoaderLock("os0:kd/vipimg.skprx", 0);
	if (lrc < 0) {
		ksceKernelFreeMemBlock(uid);
		return SCE_KERNEL_START_NO_RESIDENT;
	}

	SceSize out_size = 0;
	int frc = ksceSblFwLoaderLoad(1, base, 0xBF000, &out_size);
	ksceSblFwLoaderUnlock();

	if (frc < 0 || out_size < 0x40000 || out_size > 0xBF000) {
		ksceKernelFreeMemBlock(uid);
		return SCE_KERNEL_START_NO_RESIDENT;
	}

	SceUID fd = ksceIoOpen(g_dst, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
	if (fd < 0) {
		ksceKernelFreeMemBlock(uid);
		return SCE_KERNEL_START_NO_RESIDENT;
	}

	uint32_t written = 0;
	const uint8_t *p = (const uint8_t *)base;
	while (written < out_size) {
		uint32_t n = out_size - written;
		if (n > sizeof(g_chunk))
			n = sizeof(g_chunk);
		memcpy(g_chunk, p + written, n);
		int w = ksceIoWrite(fd, g_chunk, n);
		if (w <= 0)
			break;
		written += (uint32_t)w;
	}
	ksceIoClose(fd);

	if (written != out_size) {
		ksceIoRemove(g_dst);
	}

	ksceKernelFreeMemBlock(uid);
	return SCE_KERNEL_START_NO_RESIDENT;
}

int module_stop(SceSize argc, const void *args) {
	(void)argc;
	(void)args;
	return SCE_KERNEL_STOP_SUCCESS;
}
