/* SPDX-License-Identifier: GPL-2.0-only */
/* Tegra124 16Bx2 block-linear, one GOB high, to linear YUV planes.
 * Layout follows NVIDIA's DRM modifier and Chromium minigbm's Tegra layout.
 * This compatibility copy is explicit; it is not a zero-copy output path.
 */
#ifndef TEGRA_VDE_TEGRA124_LAYOUT_H
#define TEGRA_VDE_TEGRA124_LAYOUT_H

#ifdef __KERNEL__
#include <linux/errno.h>
#include <linux/minmax.h>
#include <linux/string.h>
#include <linux/types.h>
#ifdef CONFIG_KERNEL_MODE_NEON
#include <asm/neon.h>
#endif
#else
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#endif

#if defined(__GNUC__) || defined(__clang__)
typedef u64 __attribute__((may_alias)) tegra_vde_u64;
typedef u32 __attribute__((may_alias)) tegra_vde_u32;
#else
typedef u64 tegra_vde_u64;
typedef u32 tegra_vde_u32;
#endif

static inline size_t tegra_vde_t124_tiled_offset(unsigned int x,
						 unsigned int y,
						 unsigned int pitch)
{
	size_t gob_row = (size_t)(y / 8) * pitch * 8;
	size_t offset = gob_row + (size_t)(x / 64) * 512;

	offset += ((x % 64) / 32) * 256;
	offset += ((y % 8) / 2) * 64;
	offset += ((x % 32) / 16) * 32 + (y % 2) * 16;
	return offset;
}

static inline void tegra_vde_t124_copy16(u8 *dst, const u8 *src)
{
	tegra_vde_u64 *d = (tegra_vde_u64 *)dst;
	const tegra_vde_u64 *s = (const tegra_vde_u64 *)src;
	u64 v0 = s[0];
	u64 v1 = s[1];

	d[0] = v0;
	d[1] = v1;
}

/*
 * On 32-bit ARM the validated plane copy uses a row-major LDM/STM fast path
 * (tegra124-layout-arm.S).  The portable fallback below keeps the original
 * layout semantics for other builds and for the userspace equivalence tests.
 */
#if defined(__arm__) && !defined(__aarch64__)
extern void tegra_vde_t124_linearize_arm(void *dst, const void *src,
					 unsigned int pitch,
					 unsigned int height);
extern void tegra_vde_t124_interleave_arm(void *dst, const void *cb,
					  const void *cr,
					  unsigned int pitch,
					  unsigned int height);
extern void tegra_vde_t124_interleave_neon(void *dst, const void *cb,
					   const void *cr,
					   unsigned int pitch,
					   unsigned int height);

static inline void tegra_vde_t124_interleave(u8 *dst, const u8 *cb,
					     const u8 *cr, unsigned int pitch,
					     unsigned int height)
{
#ifdef CONFIG_KERNEL_MODE_NEON
	if (cpu_has_neon()) {
		/* Preemption is off while using NEON: do a few GOB rows a time */
		while (height) {
			unsigned int rows = min(height, 32U);
			size_t size = (size_t)pitch * rows;

			kernel_neon_begin();
			tegra_vde_t124_interleave_neon(dst, cb, cr, pitch, rows);
			kernel_neon_end();

			dst += 2 * size;
			cb += size;
			cr += size;
			height -= rows;
		}
		return;
	}
#endif
	tegra_vde_t124_interleave_arm(dst, cb, cr, pitch, height);
}
#endif

static inline int tegra_vde_t124_linearize(void *destination, size_t dst_size,
					const void *source, size_t src_size,
					unsigned int pitch, unsigned int height)
{
	u8 *dst = destination;
	const u8 *src = source;
	size_t size;

	if (!dst || !src || !pitch || !height || pitch % 64 || height % 8)
		return -EINVAL;
	if ((size_t)height > (size_t)-1 / pitch)
		return -EOVERFLOW;
	size = (size_t)pitch * height;
	if (size > dst_size || size > src_size)
		return -EINVAL;
#if defined(__arm__) && !defined(__aarch64__)
	tegra_vde_t124_linearize_arm(dst, src, pitch, height);
	return 0;
#else
	unsigned int gx, gy, p;

	for (gy = 0; gy < height; gy += 8) {
		const u8 *gob_row = src + (size_t)(gy / 8) * pitch * 8;

		for (gx = 0; gx < pitch; gx += 64) {
			const u8 *gob = gob_row + (size_t)(gx / 64) * 512;
			u8 *row = dst + (size_t)gy * pitch + gx;

			for (p = 0; p < 4; p++) {
				const u8 *s = gob + p * 64;
				u8 *even = row + (size_t)(2 * p) * pitch;
				u8 *odd = even + pitch;

				tegra_vde_t124_copy16(even, s);
				tegra_vde_t124_copy16(odd, s + 16);
				tegra_vde_t124_copy16(even + 16, s + 32);
				tegra_vde_t124_copy16(odd + 16, s + 48);
				tegra_vde_t124_copy16(even + 32, s + 256);
				tegra_vde_t124_copy16(odd + 32, s + 272);
				tegra_vde_t124_copy16(even + 48, s + 288);
				tegra_vde_t124_copy16(odd + 48, s + 304);
			}
		}
	}
	return 0;
#endif
}

static inline u64 tegra_vde_t124_spread4(u32 x)
{
	u64 y = x;

	y = (y | (y << 16)) & 0x0000FFFF0000FFFFULL;
	y = (y | (y << 8)) & 0x00FF00FF00FF00FFULL;
	return y;
}

/* Interleave 16 bytes of Cb and 16 bytes of Cr into 32 bytes of linear NV12 UV. */
static inline void tegra_vde_t124_interleave16(u8 *dst,
						const u8 *cb, const u8 *cr)
{
	const tegra_vde_u32 *b = (const tegra_vde_u32 *)cb;
	const tegra_vde_u32 *r = (const tegra_vde_u32 *)cr;
	tegra_vde_u64 *d = (tegra_vde_u64 *)dst;
	u64 v;

	v = tegra_vde_t124_spread4(b[0]) |
	    (tegra_vde_t124_spread4(r[0]) << 8);
	d[0] = v;
	v = tegra_vde_t124_spread4(b[1]) |
	    (tegra_vde_t124_spread4(r[1]) << 8);
	d[1] = v;
	v = tegra_vde_t124_spread4(b[2]) |
	    (tegra_vde_t124_spread4(r[2]) << 8);
	d[2] = v;
	v = tegra_vde_t124_spread4(b[3]) |
	    (tegra_vde_t124_spread4(r[3]) << 8);
	d[3] = v;
}

/*
 * Linearize the 3-plane block-linear DPB directly into a single-plane linear
 * NV12 buffer: Y plane followed by interleaved U/V rows with the same pitch.
 */
static inline int tegra_vde_t124_linearize_nv12(void *destination,
						size_t dst_size,
						const void *src_y,
						size_t src_y_size,
						const void *src_cb,
						size_t src_cb_size,
						const void *src_cr,
						size_t src_cr_size,
						unsigned int pitch,
						unsigned int height)
{
	u8 *dst = destination;
	const u8 *sy = src_y, *scb = src_cb, *scr = src_cr;
	size_t y_size, chroma_size, total_size;
	unsigned int chroma_pitch, chroma_height;
	int ret;

	if (!dst || !sy || !scb || !scr || !pitch || !height ||
	    pitch % 128 || height % 16)
		return -EINVAL;
	if ((size_t)height > (size_t)-1 / pitch)
		return -EOVERFLOW;
	y_size = (size_t)pitch * height;
	chroma_pitch = pitch / 2;
	chroma_height = height / 2;
	chroma_size = (size_t)chroma_pitch * chroma_height;
	if (chroma_size > ((size_t)-1 - y_size) / 2)
		return -EOVERFLOW;
	total_size = y_size + 2 * chroma_size;
	if (total_size > dst_size || y_size > src_y_size ||
	    chroma_size > src_cb_size || chroma_size > src_cr_size)
		return -EINVAL;

	ret = tegra_vde_t124_linearize(dst, y_size, sy, src_y_size,
				       pitch, height);
	if (ret)
		return ret;

#if defined(__arm__) && !defined(__aarch64__)
	tegra_vde_t124_interleave(dst + y_size, scb, scr,
				  chroma_pitch, chroma_height);
	return 0;
#else
	unsigned int gx, gy;

	for (gy = 0; gy < chroma_height; gy++) {
		const u8 *cb_row = scb + (size_t)(gy / 8) * chroma_pitch * 8 +
				   ((gy % 8) / 2) * 64 + (gy % 2) * 16;
		const u8 *cr_row = scr + (size_t)(gy / 8) * chroma_pitch * 8 +
				   ((gy % 8) / 2) * 64 + (gy % 2) * 16;
		u8 *uv_row = dst + y_size + (size_t)gy * pitch;

		for (gx = 0; gx < chroma_pitch; gx += 64) {
			const u8 *cb = cb_row + (size_t)(gx / 64) * 512;
			const u8 *cr = cr_row + (size_t)(gx / 64) * 512;
			u8 *uv = uv_row + 2 * gx;

			tegra_vde_t124_interleave16(uv, cb, cr);
			tegra_vde_t124_interleave16(uv + 32, cb + 32, cr + 32);
			tegra_vde_t124_interleave16(uv + 64, cb + 256, cr + 256);
			tegra_vde_t124_interleave16(uv + 96, cb + 288, cr + 288);
		}
	}
	return 0;
#endif
}
#endif
