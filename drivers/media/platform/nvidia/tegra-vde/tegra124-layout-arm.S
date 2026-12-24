/* SPDX-License-Identifier: GPL-2.0-only */
/* ARMv7 scalar row-major fast path for Tegra124 VDE 16Bx2 -> linear. */
	.syntax unified
	.text
	.align 2
	.globl tegra_vde_t124_linearize_arm
	.type tegra_vde_t124_linearize_arm, %function
tegra_vde_t124_linearize_arm:
	push	{r4-r11, lr}
	sub	sp, sp, #24
	str	r0, [sp, #0]		/* dst plane base */
	str	r1, [sp, #4]		/* src plane base */
	str	r2, [sp, #8]		/* pitch */
	mov	r12, #0
	str	r12, [sp, #12]		/* y = 0 */
	str	r3, [sp, #16]		/* height */
.Lrow:
	ldr	r12, [sp, #12]
	ldr	r3, [sp, #16]
	cmp	r12, r3
	bge	.Ldone
	ldr	r2, [sp, #8]		/* pitch */
	/* src row base = src + (y/8)*pitch*8 + ((y%8)/2)*64 + (y%2)*16 */
	ldr	r0, [sp, #4]
	lsr	r3, r12, #3
	mul	r3, r3, r2
	add	r0, r0, r3, lsl #3
	and	r3, r12, #6
	add	r0, r0, r3, lsl #5
	and	r3, r12, #1
	add	r0, r0, r3, lsl #4
	/* dst row = dst + y*pitch */
	ldr	r1, [sp, #0]
	mul	r3, r12, r2
	add	r1, r1, r3
	lsr	lr, r2, #6		/* columns = pitch / 64 */
.Lcol:
	add	r12, r0, #0
	ldmia	r12, {r4-r7}
	stmia	r1!, {r4-r7}
	add	r12, r0, #32
	ldmia	r12, {r4-r7}
	stmia	r1!, {r4-r7}
	add	r12, r0, #256
	ldmia	r12, {r4-r7}
	stmia	r1!, {r4-r7}
	add	r12, r0, #288
	ldmia	r12, {r4-r7}
	stmia	r1!, {r4-r7}
	add	r0, r0, #512
	subs	lr, lr, #1
	bne	.Lcol
	ldr	r12, [sp, #12]
	add	r12, r12, #1
	str	r12, [sp, #12]
	b	.Lrow
.Ldone:
	add	sp, sp, #24
	pop	{r4-r11, pc}
	.size tegra_vde_t124_linearize_arm, .-tegra_vde_t124_linearize_arm

/*
 * void tegra_vde_t124_interleave_arm(void *dst_uv, const void *cb,
 *                                    const void *cr, unsigned int pitch,
 *                                    unsigned int height)
 * pitch is chroma pitch (NV12 pitch / 2); destination NV12 stride is 2*pitch.
 * Preconditions validated by caller: pitch % 64 == 0, height % 8 == 0.
 */
	.text
	.align 2
	.globl tegra_vde_t124_interleave_arm
	.type tegra_vde_t124_interleave_arm, %function
tegra_vde_t124_interleave_arm:
	ldr	r12, [sp, #0]		/* height: 5th argument */
	push	{r4-r11, lr}
	sub	sp, sp, #24
	str	r1, [sp, #0]		/* cb plane base */
	str	r2, [sp, #4]		/* cr plane base */
	str	r0, [sp, #8]		/* dst UV plane base */
	str	r3, [sp, #12]		/* chroma pitch */
	mov	r0, #0
	str	r0, [sp, #16]		/* y = 0 */
	str	r12, [sp, #20]		/* height */
.Lcrow:
	ldr	r12, [sp, #16]
	ldr	r3, [sp, #20]
	cmp	r12, r3
	bge	.Lcdone
	ldr	r2, [sp, #12]
	/* cb row base */
	ldr	r0, [sp, #0]
	lsr	r1, r12, #3
	mul	r1, r1, r2
	add	r0, r0, r1, lsl #3
	and	r1, r12, #6
	add	r0, r0, r1, lsl #5
	and	r1, r12, #1
	add	r0, r0, r1, lsl #4
	/* cr row base */
	ldr	r1, [sp, #4]
	lsr	r12, r12, #3
	mul	r12, r12, r2
	add	r1, r1, r12, lsl #3
	ldr	r12, [sp, #16]
	and	r12, r12, #6
	add	r1, r1, r12, lsl #5
	ldr	r12, [sp, #16]
	and	r12, r12, #1
	add	r1, r1, r12, lsl #4
	/* dst row = dst_uv + y * (2 * pitch) */
	ldr	r3, [sp, #16]
	mul	r3, r3, r2
	ldr	r12, [sp, #8]
	add	r3, r12, r3, lsl #1
	lsr	lr, r2, #6		/* columns = chroma_pitch / 64 */

	.macro	ILV_WORD src_off, out_off
	ldr	r4, [r0, #\src_off]
	ldr	r5, [r1, #\src_off]
	uxtb16	r6, r4
	uxtb16	r7, r5
	orr	r8, r6, r7, lsl #8
	uxtb16	r6, r4, ror #8
	uxtb16	r7, r5, ror #8
	orr	r9, r6, r7, lsl #8
	pkhbt	r10, r8, r9, lsl #16
	pkhtb	r11, r9, r8, asr #16
	str	r10, [r3, #\out_off]
	str	r11, [r3, #(\out_off + 4)]
	.endm
	.macro	ILV_ATOM src_off, out_off
	ILV_WORD (\src_off + 0),  (\out_off + 0)
	ILV_WORD (\src_off + 4),  (\out_off + 8)
	ILV_WORD (\src_off + 8),  (\out_off + 16)
	ILV_WORD (\src_off + 12), (\out_off + 24)
	.endm
.Lccol:
	ILV_ATOM 0, 0
	ILV_ATOM 32, 32
	ILV_ATOM 256, 64
	ILV_ATOM 288, 96
	add	r0, r0, #512
	add	r1, r1, #512
	add	r3, r3, #128
	subs	lr, lr, #1
	bne	.Lccol
	ldr	r12, [sp, #16]
	add	r12, r12, #1
	str	r12, [sp, #16]
	b	.Lcrow
.Lcdone:
	add	sp, sp, #24
	pop	{r4-r11, pc}
	.size tegra_vde_t124_interleave_arm, .-tegra_vde_t124_interleave_arm
