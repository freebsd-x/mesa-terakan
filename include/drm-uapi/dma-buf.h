/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The FreeBSD-X Project
 *
 * FreeBSD-X's own, in the place of Linux's dma-buf.h, which Mesa carries under
 * the GPL (with Linux's note for programs that call the kernel) and which this
 * copy of Mesa leaves out. It names, for Mesa's window-system code
 * (src/vulkan/wsi/wsi_common_drm.c), the calls a shared buffer takes: the
 * kernel's interface, which is what it is; written anew, with nothing of that
 * file's text. A kernel that hasn't the calls answers that it hasn't, and
 * Mesa goes on without them.
 */
#ifndef _DMA_BUF_UAPI_H_
#define _DMA_BUF_UAPI_H_

#include <stdint.h>
#if defined(__linux__)
#include <linux/ioctl.h>
#else
#include <sys/types.h>
#include <sys/ioccom.h>
#endif

/* The CPU is about to read or write what it has mapped, or is done. */
struct dma_buf_sync {
	uint64_t flags;
};
#define DMA_BUF_SYNC_READ	(1 << 0)
#define DMA_BUF_SYNC_WRITE	(2 << 0)
#define DMA_BUF_SYNC_RW		(DMA_BUF_SYNC_READ | DMA_BUF_SYNC_WRITE)
#define DMA_BUF_SYNC_START	(0 << 2)
#define DMA_BUF_SYNC_END	(1 << 2)

/* A file that is ready when the buffer's users (flags: of which kind) are
 * done; and one whose work the buffer's next users are to wait for. */
struct dma_buf_export_sync_file {
	uint32_t flags;
	int32_t fd;
};
struct dma_buf_import_sync_file {
	uint32_t flags;
	int32_t fd;
};

#define DMA_BUF_BASE			'b'
#define DMA_BUF_IOCTL_SYNC		_IOW(DMA_BUF_BASE, 0, struct dma_buf_sync)
#define DMA_BUF_IOCTL_EXPORT_SYNC_FILE	_IOWR(DMA_BUF_BASE, 2, struct dma_buf_export_sync_file)
#define DMA_BUF_IOCTL_IMPORT_SYNC_FILE	_IOW(DMA_BUF_BASE, 3, struct dma_buf_import_sync_file)

#endif
