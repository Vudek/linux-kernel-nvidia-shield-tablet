/* SPDX-License-Identifier: GPL-2.0-only */
/* NEON fast path for Tegra124 VDE 16Bx2 chroma planes -> linear NV12 UV. */
	.syntax unified
	.arch	armv7-a
	.fpu	neon
	.text
	.align 2

	/* 16 bytes of Cb and of Cr to 32 bytes of UV, then on to the next atom */
	.macro	ILV_ATOM_NEON step
	vld1.8	{d0-d1}, [r5 :128], \step
	vld1.8	{d2-d3}, [r6 :128], \step
	vst2.8	{d0-d3}, [r0 :128]!
	.endm

/*
 * void tegra_vde_t124_interleave_neon(void *dst_uv, const void *cb,
 *                                     const void *cr, unsigned int pitch,
 *                                     unsigned int height)
 * Same arguments and preconditions as tegra_vde_t124_interleave_arm(), and
 * the planes must be 16 bytes aligned. Call it with kernel mode NEON enabled.
 */
	.globl tegra_vde_t124_interleave_neon
	.type tegra_vde_t124_interleave_neon, %function
tegra_vde_t124_interleave_neon:
	ldr	r12, [sp, #0]		/* height: 5th argument */
	push	{r4-r11, lr}
	mov	r10, #32		/* atom at x to the one at x + 16 */
	mov	r11, #224		/* x + 16 to x + 32, and to the next GOB */
	mov	r4, #0			/* y */
.Lrow:
	/* Offset in the GOB row: ((y % 8) / 2) * 64 + (y % 2) * 16 */
	and	r7, r4, #6
	and	r8, r4, #1
	lsl	r7, r7, #5
	add	r7, r7, r8, lsl #4
	add	r5, r1, r7
	add	r6, r2, r7
	lsr	lr, r3, #6		/* GOBs = pitch / 64 */
.Lcol:
	ILV_ATOM_NEON r10
	ILV_ATOM_NEON r11
	ILV_ATOM_NEON r10
	ILV_ATOM_NEON r11
	subs	lr, lr, #1
	bne	.Lcol
	add	r4, r4, #1
	tst	r4, #7
	addeq	r1, r1, r3, lsl #3	/* next row of GOBs */
	addeq	r2, r2, r3, lsl #3
	cmp	r4, r12
	blo	.Lrow
	pop	{r4-r11, pc}
	.size tegra_vde_t124_interleave_neon, .-tegra_vde_t124_interleave_neon
