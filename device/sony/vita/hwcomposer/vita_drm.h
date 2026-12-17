/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * PlayStation Vita DRM/KMS + SGX543MP4+ PTLA 2D Acceleration UAPI
 */

#ifndef _UAPI_VITA_DRM_H_
#define _UAPI_VITA_DRM_H_

#include <linux/types.h>
#include <drm/drm.h>

#if defined(__cplusplus)
extern "C" {
#endif

/* DRM_VITA_GET_PARAM query keys */
#define VITA_PARAM_GPU_ONLINE		1 /* 1 if SGX543 PTLA + BIF MMU active */
#define VITA_PARAM_CORE_ID		2 /* EUR_CR_CORE_ID (0x01174403) */
#define VITA_PARAM_CORE_REV		3 /* EUR_CR_CORE_REVISION (0x00020106) */
#define VITA_PARAM_PTLA_IRQS		4 /* Total TWOD_COMPLETE interrupts */
#define VITA_PARAM_PANEL_TYPE		5 /* 0=OLED, 1=LCD, 2=HDMI */
#define VITA_PARAM_VRAM_SIZE		6 /* CDRAM scanout/pixmap pool bytes */
#define VITA_PARAM_UPLOAD_SIZE		7 /* Coherent DRAM PTLA staging bytes */
#define VITA_PARAM_3D_IRQS		8 /* Total PIXELBE_END_RENDER 3D IRQs */
#define VITA_PARAM_TA_IRQS		9 /* Total TA_FINISHED geometry IRQs */
#define VITA_PARAM_GPU_CLOCK_MHZ	10 /* Active SGX543 core/MP clock (MHz) */
#define VITA_PARAM_XBAR_CLOCK_MHZ	11 /* Active SGX543 XBAR clock (MHz) */
#define VITA_PARAM_3D_HEAP_TOTAL	12 /* 56 MB 3D CDRAM GEM heap total bytes */
#define VITA_PARAM_3D_HEAP_FREE		13 /* 56 MB 3D CDRAM GEM heap free bytes */
#define VITA_PARAM_3D_SUBMITS		14 /* Completed VITA_SUBMIT_3D scene batches */
#define VITA_PARAM_DRAM_HEAP_TOTAL	15 /* 256 MB virtualized BIF MMU DRAM heap total bytes */
#define VITA_PARAM_DRAM_HEAP_FREE	16 /* 256 MB virtualized BIF MMU DRAM heap free bytes */

/* SGX543 PTLA surface pixel format codes (matches EURASIA_PTLA_FORMAT_*) */
#define VITA_PTLA_FMT_U8		0x00U
#define VITA_PTLA_FMT_ARGB4444		0x01U
#define VITA_PTLA_FMT_ARGB1555		0x02U
#define VITA_PTLA_FMT_RGB565		0x03U
#define VITA_PTLA_FMT_U88		0x04U
#define VITA_PTLA_FMT_RGB888		0x05U
#define VITA_PTLA_FMT_ARGB8888		0x06U
#define VITA_PTLA_FMT_YUYV		0x07U
#define VITA_PTLA_FMT_UYVY		0x08U
#define VITA_PTLA_FMT_NV12		0x0BU
#define VITA_PTLA_FMT_YUV420_3P		0x0CU
#define VITA_PTLA_FMT_RAW16		0x0FU
#define VITA_PTLA_FMT_RAW32		0x11U
/* Additional SGX543 TCU 3D texture format (OpenGL GL_RGBA byte order R,G,B,A) */
#define VITA_TEX_FMT_ABGR8888		0x16U

/* Blit flags for drm_vita_ptla_blit.flags */
#define VITA_PTLA_BLIT_ROT_NONE		(0U << 0)
#define VITA_PTLA_BLIT_ROT_90		(1U << 0)
#define VITA_PTLA_BLIT_ROT_180		(2U << 0)
#define VITA_PTLA_BLIT_ROT_270		(3U << 0)
#define VITA_PTLA_BLIT_ROT_MASK		(3U << 0)
#define VITA_PTLA_BLIT_SRCCK_REJECT	(1U << 2)
#define VITA_PTLA_BLIT_SRCCK_PASS	(1U << 3)

struct drm_vita_get_param {
	__u32 param;
	__u32 pad;
	__u64 value;
};

struct drm_vita_ptla_fill {
	__u32 dst_handle;	/* Destination CDRAM GEM handle */
	__u32 dst_offset;	/* Byte offset inside destination BO */
	__u32 dst_stride;	/* Destination pitch in bytes */
	__u32 fmt;		/* VITA_PTLA_FMT_* (single-plane RGB/U8) */
	__u32 dx;
	__u32 dy;
	__u32 width;
	__u32 height;
	__u32 color;		/* Fill colour (ARGB8888 / format native) */
	__u32 pad;
};

struct drm_vita_ptla_blit {
	__u32 src_handle;	/* Source CDRAM GEM handle */
	__u32 src_offset;
	__u32 src_stride;
	__u32 src_fmt;
	__u32 dst_handle;	/* Destination CDRAM GEM handle */
	__u32 dst_offset;
	__u32 dst_stride;
	__u32 dst_fmt;
	__u32 sx;
	__u32 sy;
	__u32 sw;
	__u32 sh;
	__u32 dx;
	__u32 dy;
	__u32 dw;
	__u32 dh;
	__u32 flags;
	__u32 colorkey;
};

struct drm_vita_ptla_upload {
	__u64 src_ptr;		/* Userspace Plane 0 / RGB source pointer */
	__u64 src_u_ptr;	/* Userspace Plane 1 (UV for NV12, U for YUV420) */
	__u64 src_v_ptr;	/* Userspace Plane 2 (V for YUV420) */
	__u32 dst_handle;	/* Destination CDRAM GEM handle */
	__u32 dst_offset;	/* Plane 0 byte offset inside destination BO */
	__u32 dst_u_offset;	/* Plane 1 byte offset inside destination BO */
	__u32 dst_v_offset;	/* Plane 2 byte offset inside destination BO */
	__u32 src_stride;	/* Userspace Plane 0 byte stride */
	__u32 src_uv_stride;	/* Userspace Plane 1/2 byte stride */
	__u32 dst_stride;	/* CDRAM Plane 0 byte stride */
	__u32 dst_uv_stride;	/* CDRAM Plane 1/2 byte stride */
	__u32 fmt;		/* VITA_PTLA_FMT_ARGB8888, RGB565, NV12, YUV420_3P, U8 */
	__u32 dx;
	__u32 dy;
	__u32 width;
	__u32 height;
};

/* Built-in SGX543MP4+ USSE fragment shaders for DRM_IOCTL_VITA_3D_RENDER */
#define VITA_3D_SHADER_SOLID		0U
#define VITA_3D_SHADER_GRADIENT		1U
#define VITA_3D_SHADER_TUNNEL		2U

/* Optional diagnostic flags for drm_vita_3d_render.flags */
#define VITA_3D_FLAG_SINGLE_CORE	(1U << 0)
#define VITA_3D_FLAG_SW_RGNHDR		(1U << 1)
#define VITA_3D_FLAG_PROCESS_EMPTY	(1U << 2)
#define VITA_3D_FLAG_FASTSCALE		(1U << 3)
#define VITA_3D_FLAG_POS3D		(1U << 4)

struct drm_vita_3d_render {
	__u32 dst_handle;	/* Target CDRAM GEM handle */
	__u32 dst_offset;	/* Byte offset inside target BO (64B-aligned) */
	__u32 dst_stride;	/* Target pitch in bytes (64B-aligned) */
	__u32 dst_fmt;		/* VITA_PTLA_FMT_ARGB8888 or VITA_PTLA_FMT_RGB565 */
	__u32 width;		/* Render width in pixels */
	__u32 height;		/* Render height in pixels */
	__u32 shader_id;	/* VITA_3D_SHADER_* */
	__u32 flags;		/* VITA_3D_FLAG_* (0 = 4-core MP + HW TE_RGNHDR) */
	__u32 uniforms[4];	/* IEEE-754 float bit-patterns for sa0..sa3 */
};

/* Flags for struct drm_vita_3d_draw.flags (Phase 2 TA + DPM + ZLS + TCU) */
#define VITA_3D_DRAW_DEPTH_TEST		(1U << 0) /* Enable ISP LEQUAL depth HSR */
#define VITA_3D_DRAW_DEPTH_STORE	(1U << 1) /* Store F32 depth via ZLS */
#define VITA_3D_DRAW_TEXTURE_EN		(1U << 2) /* Sample ARGB8888 texture via TCU */
#define VITA_3D_DRAW_TEX_LINEAR		(1U << 3) /* Bilinear mag filter */
#define VITA_3D_DRAW_TEX_CLAMP		(1U << 4) /* Clamp UV instead of repeat */
#define VITA_3D_DRAW_CULL_CCW		(1U << 5) /* Cull CCW backfaces */
#define VITA_3D_DRAW_CULL_CW		(1U << 6) /* Cull CW backfaces */

struct drm_vita_3d_vertex {
	__u32 x, y, z;		/* IEEE-754 float32 object-space position */
	__u32 r, g, b, a;	/* IEEE-754 float32 vertex RGBA in [0..1] */
	__u32 u, v;		/* IEEE-754 float32 texture UV */
};

struct drm_vita_3d_draw {
	__u64 vertices_ptr;	/* Userspace pointer to struct drm_vita_3d_vertex[] */
	__u64 indices_ptr;	/* Userspace pointer to __u16[] triangle indices */
	__u32 num_vertices;	/* Vertex count (1..10922) */
	__u32 num_indices;	/* Index count, multiple of 3 (3..65532) */
	__u32 dst_handle;	/* Target CDRAM GEM handle */
	__u32 dst_offset;	/* 64B-aligned byte offset inside target BO */
	__u32 dst_stride;	/* 64B-aligned pitch in bytes */
	__u32 dst_fmt;		/* VITA_PTLA_FMT_ARGB8888 or VITA_PTLA_FMT_RGB565 */
	__u32 width;		/* Render width in pixels (32..1920) */
	__u32 height;		/* Render height in pixels (32..1088) */
	__u32 tex_handle;	/* Optional CDRAM ARGB8888 texture GEM handle */
	__u32 tex_offset;	/* 16B-aligned byte offset inside texture BO */
	__u32 tex_stride;	/* Texture pitch in bytes (multiple of 4) */
	__u32 tex_width;	/* Texture width in pixels (1..2048) */
	__u32 tex_height;	/* Texture height in pixels (1..2048) */
	__u32 zls_handle;	/* Optional CDRAM F32 depth GEM handle for ZSTORE */
	__u32 zls_offset;	/* 64B-aligned byte offset inside ZLS BO */
	__u32 flags;		/* VITA_3D_DRAW_* */
	__u32 clear_rgba[4];	/* IEEE-754 float32 clear color (R, G, B, A) */
	__u32 clear_depth;	/* IEEE-754 float32 clear depth (0x3F800000 = 1.0f) */
	__u32 pad;
	__u32 mvp[16];		/* IEEE-754 float32 row-major 4x4 MVP matrix */
};

/* Phase 3: Dynamic 56 MB CDRAM 3D GEM Heap, GPU DVFS, Sync Fences & Multi-Draw UAPI */
#define VITA_GEM_BO_SCANOUT		1U /* Allocated from 64 MB KMS/pixmap pool */
#define VITA_GEM_BO_3D_HEAP		2U /* Allocated from 56 MB 3D CDRAM heap */
#define VITA_GEM_BO_DRAM		3U /* Allocated from 256 MB virtualized BIF MMU DRAM heap */

#define VITA_GEM_CREATE_DRAM		(1U << 0) /* Allocate from BIF MMU DRAM pool instead of CDRAM */

struct drm_vita_gem_create {
	__u64 size;		/* In: requested bytes; Out: page-aligned bytes */
	__u64 mmap_offset;	/* Out: fake offset for mmap() on DRM fd */
	__u32 align;		/* In: byte alignment (0 or power-of-two >= 4096) */
	__u32 flags;		/* In: reserved (0) */
	__u32 handle;		/* Out: GEM handle (auto-freed on FD close) */
	__u32 sgx_va;		/* Out: SGX543 BIF / physical CDRAM address */
};

struct drm_vita_gem_info {
	__u64 size;		/* Out: BO size in bytes */
	__u64 mmap_offset;	/* Out: fake offset for mmap() on DRM fd */
	__u32 handle;		/* In: GEM handle (dumb scanout or 3D heap BO) */
	__u32 sgx_va;		/* Out: SGX543 BIF / physical CDRAM address */
	__u32 bo_type;		/* Out: VITA_GEM_BO_SCANOUT or VITA_GEM_BO_3D_HEAP */
	__u32 pad;
};

#define VITA_GPU_CLK_AUTO_RESTORE	(1U << 0) /* Auto-drop to idle on FD close */

struct drm_vita_set_gpu_clk {
	__u32 target_mhz;	/* In: 0=query, or 41 / 83 / 111 / 166 / 222 MHz */
	__u32 flags;		/* In: 0 or VITA_GPU_CLK_AUTO_RESTORE */
	__u32 actual_mhz;	/* Out: active SGX543 core/MP clock in MHz */
	__u32 xbar_mhz;		/* Out: active SGX543 XBAR clock in MHz */
};

/* Per-draw flags for struct drm_vita_3d_cmd.flags */
#define VITA_3D_CMD_DEPTH_TEST		(1U << 0) /* Enable ISP depth test */
#define VITA_3D_CMD_DEPTH_WRITE		(1U << 1) /* Enable ISP depth write */
#define VITA_3D_CMD_TEXTURE_EN		(1U << 2) /* Sample texture via TCU DOUTT */
#define VITA_3D_CMD_TEX_LINEAR		(1U << 3) /* Bilinear mag/min filter */
#define VITA_3D_CMD_TEX_CLAMP		(1U << 4) /* Clamp UV to [0..1] */
#define VITA_3D_CMD_CULL_CCW		(1U << 5) /* Cull CCW backfaces */
#define VITA_3D_CMD_CULL_CW		(1U << 6) /* Cull CW backfaces */
#define VITA_3D_CMD_ALPHA_BLEND		(1U << 7) /* Enable hardware SOP2 blend */
#define VITA_3D_CMD_CUSTOM_FRAG		(1U << 8) /* Execute validated scene USSE frag */
#define VITA_3D_CMD_BLEND_MODE_SHIFT	9U        /* SOP2 blend equation (0..5) */
#define VITA_3D_CMD_BLEND_MODE_MASK	(7U << 9)
#define VITA_3D_CMD_DCMP_SHIFT		12U       /* Optional ISP DCMPMODE (0..7) */
#define VITA_3D_CMD_DCMP_MASK		(7U << 12)
#define VITA_3D_CMD_USE_DCMP		(1U << 15)
#define VITA_3D_CMD_FRAG_OFF_SHIFT	16U       /* Custom USSE shader offset in 8B instructions */
#define VITA_3D_CMD_FRAG_OFF_MASK	(0x7FFU << 16)

#define VITA_3D_BLEND_ALPHA		0U /* Src * SrcA + Dst * (1 - SrcA) */
#define VITA_3D_BLEND_ADD		1U /* Src + Dst (GL_ONE, GL_ONE) */
#define VITA_3D_BLEND_SRC_ALPHA_ADD	2U /* Src * SrcA + Dst (GL_SRC_ALPHA, GL_ONE) */
#define VITA_3D_BLEND_MODULATE		3U /* Dst * Src (GL_ZERO, GL_SRC_COLOR) */
#define VITA_3D_BLEND_MODULATE_2X	4U /* 2 * Dst * Src (GL_DST_COLOR, GL_SRC_COLOR) */
#define VITA_3D_BLEND_INV_MODULATE	5U /* Dst * (1 - Src) (GL_ZERO, 1 - GL_SRC_COLOR) */

struct drm_vita_3d_cmd {
	__u32 vbo_handle;	/* CDRAM GEM handle containing vertex attributes */
	__u32 vbo_offset;	/* 4B-aligned byte offset in VBO */
	__u32 vtx_stride;	/* Vertex stride in bytes (0 -> 36; 36..256) */
	__u32 num_vertices;	/* Vertex count in VBO region (1..65535) */
	__u32 ibo_handle;	/* CDRAM GEM handle containing u16 indices */
	__u32 ibo_offset;	/* 2B-aligned byte offset in IBO */
	__u32 num_indices;	/* Triangle index count (multiple of 3, 3..65532) */
	__u32 flags;		/* VITA_3D_CMD_* */
	__u32 tex_handle;	/* Optional CDRAM GEM handle for texture */
	__u32 tex_offset;	/* 16B-aligned byte offset in texture BO */
	__u32 tex_stride;	/* Texture row pitch in bytes */
	__u32 tex_width;	/* Texture width in pixels (1..2048) */
	__u32 tex_height;	/* Texture height in pixels (1..2048) */
	__u32 tex_fmt;		/* ARGB8888 (0x06), ABGR8888 (0x16), RGB565 (0x03) */
	__u16 vp_x;		/* Viewport X origin */
	__u16 vp_y;		/* Viewport Y origin */
	__u16 vp_w;		/* Viewport width (0 -> full target width) */
	__u16 vp_h;		/* Viewport height (0 -> full target height) */
	__u32 frag_rgba[4];	/* IEEE-754 float32 fragment tint/alpha (sa0..sa3) */
	__u32 mvp[16];		/* IEEE-754 float32 row-major 4x4 MVP (sa0..sa15) */
};

/* Extended per-draw flags for struct drm_vita_3d_cmd_ext.ext_flags */
#define VITA_3D_EXT_TEX1_EN		(1U << 0) /* Sample 2nd texture unit (TEX1 -> pa8..pa11) */
#define VITA_3D_EXT_TEX1_LINEAR		(1U << 1) /* Bilinear mag/min filter on TEX1 */
#define VITA_3D_EXT_TEX1_CLAMP		(1U << 2) /* Clamp UV on TEX1 */
#define VITA_3D_EXT_MTEX_UV1		(1U << 3) /* Vertex has 11 floats (44B): ..., u1, v1 */
#define VITA_3D_EXT_STENCIL_EN		(1U << 4) /* Enable ISP Control Word B (8-bit stencil) */
#define VITA_3D_EXT_COLOR_MASK_DIS	(1U << 5) /* ISPA TAGWRITEDIS (0x00200000): depth/stencil only */
#define VITA_3D_EXT_PUNCHTHROUGH	(1U << 6) /* ISPA PASSTYPE_DISCARD (0x04000000) */
#define VITA_3D_EXT_TEX1_MOD2X		(1U << 7) /* TEX1 SOP2 MODULATE_2X (2 * Dst * Src) */

struct drm_vita_3d_vertex_mtex {
	__u32 x, y, z;
	__u32 r, g, b, a;
	__u32 u0, v0;
	__u32 u1, v1;
};

struct drm_vita_3d_cmd_ext {
	struct drm_vita_3d_cmd base;
	__u32 tex1_handle;
	__u32 tex1_offset;
	__u32 tex1_stride;
	__u32 tex1_width;
	__u32 tex1_height;
	__u32 tex1_fmt;
	__u32 ext_flags;
	__u8  stencil_ref;
	__u8  stencil_cmp_mask;
	__u8  stencil_write_mask;
	__u8  stencil_func;
	__u8  stencil_sfail;
	__u8  stencil_dpfail;
	__u8  stencil_dppass;
	__u8  pad0;
	__u32 alpha_ref;
	__u32 pad1;
};

/* Scene flags for struct drm_vita_submit_3d.flags */
#define VITA_SUBMIT_3D_DEPTH_STORE	(1U << 1) /* Store linear F32 depth via ZLS */
#define VITA_SUBMIT_3D_IN_FENCE		(1U << 2) /* Wait on in_fence_fd before kick */
#define VITA_SUBMIT_3D_OUT_FENCE	(1U << 3) /* Return sync_file FD in out_fence_fd */
#define VITA_SUBMIT_3D_DEPTH_LOAD	(1U << 4) /* Load linear F32 depth via ZLS */
#define VITA_SUBMIT_3D_CMD_EXT		(1U << 5) /* cmds_ptr is struct drm_vita_3d_cmd_ext[] */
#define VITA_SUBMIT_3D_STENCIL_CLEAR	(1U << 6) /* Apply clear_stencil from flags[31:24] */
#define VITA_SUBMIT_3D_STENCIL_LOAD	(1U << 7) /* Load linear S8 stencil via ZLS (after F32 Z) */
#define VITA_SUBMIT_3D_STENCIL_STORE	(1U << 8) /* Store linear S8 stencil via ZLS (after F32 Z) */
#define VITA_SUBMIT_3D_CLEAR_STENCIL_SHIFT 24U
#define VITA_SUBMIT_3D_CLEAR_STENCIL_MASK  (0xFFU << 24)

struct drm_vita_submit_3d {
	__u64 cmds_ptr;		/* Userspace struct drm_vita_3d_cmd[num_cmds] */
	__u64 usse_frag_ptr;	/* Optional userspace u32[] custom USSE frag shader */
	__u32 num_cmds;		/* Number of draw commands in scene (1..1536) */
	__u32 usse_frag_dwords;	/* Custom USSE frag length in dwords (0 or 4..3072) */
	__u32 dst_handle;	/* Target color CDRAM GEM handle */
	__u32 dst_offset;	/* 64B-aligned byte offset in target BO */
	__u32 dst_stride;	/* 64B-aligned pitch in bytes */
	__u32 dst_fmt;		/* VITA_PTLA_FMT_ARGB8888 or VITA_PTLA_FMT_RGB565 */
	__u32 width;		/* Render target width (32..1920) */
	__u32 height;		/* Render target height (32..1088) */
	__u32 zls_handle;	/* Optional CDRAM GEM handle for ZLS depth store */
	__u32 zls_offset;	/* 64B-aligned byte offset in ZLS BO */
	__u32 flags;		/* VITA_SUBMIT_3D_* */
	__u32 clear_depth;	/* IEEE-754 float32 clear depth (0x3F800000 = 1.0f) */
	__u32 clear_rgba[4];	/* IEEE-754 float32 clear color (R, G, B, A) */
	__s32 in_fence_fd;	/* Input sync_file FD when VITA_SUBMIT_3D_IN_FENCE */
	__s32 out_fence_fd;	/* Output sync_file FD when VITA_SUBMIT_3D_OUT_FENCE */
};

struct drm_vita_ptla_readback {
	__u64 dst_ptr;		/* Userspace destination buffer (e.g. X11 MIT-SHM) */
	__u32 src_handle;	/* Source CDRAM GEM handle */
	__u32 src_offset;	/* Byte offset inside source BO */
	__u32 src_stride;	/* CDRAM source pitch in bytes */
	__u32 dst_stride;	/* Userspace destination pitch in bytes */
	__u32 fmt;		/* VITA_PTLA_FMT_ARGB8888, RGB565, U8 */
	__u32 sx;
	__u32 sy;
	__u32 width;
	__u32 height;
	__u32 pad;
};

#define DRM_VITA_GET_PARAM	0x00
#define DRM_VITA_PTLA_FILL	0x01
#define DRM_VITA_PTLA_BLIT	0x02
#define DRM_VITA_PTLA_UPLOAD	0x03
#define DRM_VITA_3D_RENDER	0x04
#define DRM_VITA_3D_DRAW	0x05
#define DRM_VITA_GEM_CREATE	0x06
#define DRM_VITA_GEM_INFO	0x07
#define DRM_VITA_SET_GPU_CLK	0x08
#define DRM_VITA_SUBMIT_3D	0x09
#define DRM_VITA_PTLA_READBACK	0x0A

#define DRM_IOCTL_VITA_GET_PARAM \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_GET_PARAM, struct drm_vita_get_param)
#define DRM_IOCTL_VITA_PTLA_FILL \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_PTLA_FILL, struct drm_vita_ptla_fill)
#define DRM_IOCTL_VITA_PTLA_BLIT \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_PTLA_BLIT, struct drm_vita_ptla_blit)
#define DRM_IOCTL_VITA_PTLA_UPLOAD \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_PTLA_UPLOAD, struct drm_vita_ptla_upload)
#define DRM_IOCTL_VITA_3D_RENDER \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_3D_RENDER, struct drm_vita_3d_render)
#define DRM_IOCTL_VITA_3D_DRAW \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_3D_DRAW, struct drm_vita_3d_draw)
#define DRM_IOCTL_VITA_GEM_CREATE \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_GEM_CREATE, struct drm_vita_gem_create)
#define DRM_IOCTL_VITA_GEM_INFO \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_GEM_INFO, struct drm_vita_gem_info)
#define DRM_IOCTL_VITA_SET_GPU_CLK \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_SET_GPU_CLK, struct drm_vita_set_gpu_clk)
#define DRM_IOCTL_VITA_SUBMIT_3D \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_SUBMIT_3D, struct drm_vita_submit_3d)
#define DRM_IOCTL_VITA_PTLA_READBACK \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_VITA_PTLA_READBACK, struct drm_vita_ptla_readback)

#if defined(__cplusplus)
}
#endif

#endif /* _UAPI_VITA_DRM_H_ */
