/* The loops the kernel uses now: arch/arm/lib/{memcpy,memset,copy_page}.S with all macros expanded for this CPU */
	.syntax unified
	.arch armv7-a
	.arm
	.text

/* memcpy */
	.p2align 5
	.globl k_copy
	.type k_copy, %function
k_copy:
	push	{r0, r4, r11, lr}
	mov	r11, sp
	subs	r2, r2, #4
	blt	.Lmemcpy_0
	ands	r12, r0, #3
	pld	[r1]
	bne	.Lmemcpy_1
	ands	r12, r1, #3
	bne	.Lmemcpy_2
.Lmemcpy_3:
	subs	r2, r2, #28
	push	{r5, r6, r8, r9}
	blt	.Lmemcpy_4
	pld	[r1]
.Lmemcpy_5:
	subs	r2, r2, #96
	pld	[r1, #28]
	blt	.Lmemcpy_6
	pld	[r1, #60]
	pld	[r1, #92]
.Lmemcpy_7:
	pld	[r1, #124]
.Lmemcpy_6:
	ldm	r1!, {r3, r4, r5, r6, r8, r9, r12, lr}
	subs	r2, r2, #32
	stm	r0!, {r3, r4, r5, r6, r8, r9, r12, lr}
	bge	.Lmemcpy_7
	cmn	r2, #96
	bge	.Lmemcpy_6
.Lmemcpy_4:
	ands	r12, r2, #28
	rsb	r12, r12, #32
	addne	pc, pc, r12
	b	.Lmemcpy_8
.Lmemcpy_9:
	nop
	ldr	r3, [r1], #4
	ldr	r4, [r1], #4
	ldr	r5, [r1], #4
	ldr	r6, [r1], #4
	ldr	r8, [r1], #4
	ldr	r9, [r1], #4
	ldr	lr, [r1], #4
	add	pc, pc, r12
	nop
	nop
	str	r3, [r0], #4
	str	r4, [r0], #4
	str	r5, [r0], #4
	str	r6, [r0], #4
	str	r8, [r0], #4
	str	r9, [r0], #4
	str	lr, [r0], #4
.Lmemcpy_8:
	pop	{r5, r6, r8, r9}
.Lmemcpy_0:
	lsls	r2, r2, #31
	ldrbne	r3, [r1], #1
	ldrbhs	r4, [r1], #1
	ldrbhs	r12, [r1], #1
	strbne	r3, [r0], #1
	strbhs	r4, [r0], #1
	strbhs	r12, [r0], #1
	pop	{r0, r4, r11, pc}
.Lmemcpy_1:
	rsb	r12, r12, #4
	cmp	r12, #2
	ldrbgt	r3, [r1], #1
	ldrbge	r4, [r1], #1
	ldrb	lr, [r1], #1
	strbgt	r3, [r0], #1
	strbge	r4, [r0], #1
	subs	r2, r2, r12
	strb	lr, [r0], #1
	blt	.Lmemcpy_0
	ands	r12, r1, #3
	beq	.Lmemcpy_3
.Lmemcpy_2:
	bic	r1, r1, #3
	cmp	r12, #2
	ldr	lr, [r1], #4
	beq	.Lmemcpy_10
	bgt	.Lmemcpy_11
	subs	r2, r2, #28
	blt	.Lmemcpy_12
.Lmemcpy_13:
	push	{r5, r6, r8, r9, r10}
	pld	[r1]
	subs	r2, r2, #96
	pld	[r1, #28]
	blt	.Lmemcpy_14
	pld	[r1, #60]
	pld	[r1, #92]
.Lmemcpy_15:
	pld	[r1, #124]
.Lmemcpy_14:
	ldm	r1!, {r4, r5, r6, r8}
	lsr	r3, lr, #8
	subs	r2, r2, #32
	ldm	r1!, {r9, r10, r12, lr}
	orr	r3, r3, r4, lsl #24
	lsr	r4, r4, #8
	orr	r4, r4, r5, lsl #24
	lsr	r5, r5, #8
	orr	r5, r5, r6, lsl #24
	lsr	r6, r6, #8
	orr	r6, r6, r8, lsl #24
	lsr	r8, r8, #8
	orr	r8, r8, r9, lsl #24
	lsr	r9, r9, #8
	orr	r9, r9, r10, lsl #24
	lsr	r10, r10, #8
	orr	r10, r10, r12, lsl #24
	lsr	r12, r12, #8
	orr	r12, r12, lr, lsl #24
	stm	r0!, {r3, r4, r5, r6, r8, r9, r10, r12}
	bge	.Lmemcpy_15
	cmn	r2, #96
	bge	.Lmemcpy_14
	pop	{r5, r6, r8, r9, r10}
.Lmemcpy_12:
	ands	r12, r2, #28
	beq	.Lmemcpy_16
.Lmemcpy_17:
	lsr	r3, lr, #8
	ldr	lr, [r1], #4
	subs	r12, r12, #4
	orr	r3, r3, lr, lsl #24
	str	r3, [r0], #4
	bgt	.Lmemcpy_17
.Lmemcpy_16:
	sub	r1, r1, #3
	b	.Lmemcpy_0
.Lmemcpy_10:
	subs	r2, r2, #28
	blt	.Lmemcpy_18
.Lmemcpy_19:
	push	{r5, r6, r8, r9, r10}
	pld	[r1]
	subs	r2, r2, #96
	pld	[r1, #28]
	blt	.Lmemcpy_20
	pld	[r1, #60]
	pld	[r1, #92]
.Lmemcpy_21:
	pld	[r1, #124]
.Lmemcpy_20:
	ldm	r1!, {r4, r5, r6, r8}
	lsr	r3, lr, #16
	subs	r2, r2, #32
	ldm	r1!, {r9, r10, r12, lr}
	orr	r3, r3, r4, lsl #16
	lsr	r4, r4, #16
	orr	r4, r4, r5, lsl #16
	lsr	r5, r5, #16
	orr	r5, r5, r6, lsl #16
	lsr	r6, r6, #16
	orr	r6, r6, r8, lsl #16
	lsr	r8, r8, #16
	orr	r8, r8, r9, lsl #16
	lsr	r9, r9, #16
	orr	r9, r9, r10, lsl #16
	lsr	r10, r10, #16
	orr	r10, r10, r12, lsl #16
	lsr	r12, r12, #16
	orr	r12, r12, lr, lsl #16
	stm	r0!, {r3, r4, r5, r6, r8, r9, r10, r12}
	bge	.Lmemcpy_21
	cmn	r2, #96
	bge	.Lmemcpy_20
	pop	{r5, r6, r8, r9, r10}
.Lmemcpy_18:
	ands	r12, r2, #28
	beq	.Lmemcpy_22
.Lmemcpy_23:
	lsr	r3, lr, #16
	ldr	lr, [r1], #4
	subs	r12, r12, #4
	orr	r3, r3, lr, lsl #16
	str	r3, [r0], #4
	bgt	.Lmemcpy_23
.Lmemcpy_22:
	sub	r1, r1, #2
	b	.Lmemcpy_0
.Lmemcpy_11:
	subs	r2, r2, #28
	blt	.Lmemcpy_24
.Lmemcpy_25:
	push	{r5, r6, r8, r9, r10}
	pld	[r1]
	subs	r2, r2, #96
	pld	[r1, #28]
	blt	.Lmemcpy_26
	pld	[r1, #60]
	pld	[r1, #92]
.Lmemcpy_27:
	pld	[r1, #124]
.Lmemcpy_26:
	ldm	r1!, {r4, r5, r6, r8}
	lsr	r3, lr, #24
	subs	r2, r2, #32
	ldm	r1!, {r9, r10, r12, lr}
	orr	r3, r3, r4, lsl #8
	lsr	r4, r4, #24
	orr	r4, r4, r5, lsl #8
	lsr	r5, r5, #24
	orr	r5, r5, r6, lsl #8
	lsr	r6, r6, #24
	orr	r6, r6, r8, lsl #8
	lsr	r8, r8, #24
	orr	r8, r8, r9, lsl #8
	lsr	r9, r9, #24
	orr	r9, r9, r10, lsl #8
	lsr	r10, r10, #24
	orr	r10, r10, r12, lsl #8
	lsr	r12, r12, #24
	orr	r12, r12, lr, lsl #8
	stm	r0!, {r3, r4, r5, r6, r8, r9, r10, r12}
	bge	.Lmemcpy_27
	cmn	r2, #96
	bge	.Lmemcpy_26
	pop	{r5, r6, r8, r9, r10}
.Lmemcpy_24:
	ands	r12, r2, #28
	beq	.Lmemcpy_28
.Lmemcpy_29:
	lsr	r3, lr, #24
	ldr	lr, [r1], #4
	subs	r12, r12, #4
	orr	r3, r3, lr, lsl #8
	str	r3, [r0], #4
	bgt	.Lmemcpy_29
.Lmemcpy_28:
	sub	r1, r1, #1
	b	.Lmemcpy_0
.Lmemcpy_30:
.Lmemcpy_31:
.Lmemcpy_32:

/* memset */
	.p2align 5
	.globl k_set
	.type k_set, %function
k_set:
	and	r1, r1, #255
	ands	r3, r0, #3
	mov	r12, r0
	bne	.Lmemset_0
.Lmemset_1:
	orr	r1, r1, r1, lsl #8
	orr	r1, r1, r1, lsl #16
	mov	r3, r1
.Lmemset_2:
	cmp	r2, #16
	blt	.Lmemset_3
	push	{r8, lr}
	mov	r8, r1
	mov	lr, r3
.Lmemset_4:
	subs	r2, r2, #64
	stmge	r12!, {r1, r3, r8, lr}
	stmge	r12!, {r1, r3, r8, lr}
	stmge	r12!, {r1, r3, r8, lr}
	stmge	r12!, {r1, r3, r8, lr}
	bgt	.Lmemset_4
	popeq	{r8, pc}
	tst	r2, #32
	stmne	r12!, {r1, r3, r8, lr}
	stmne	r12!, {r1, r3, r8, lr}
	tst	r2, #16
	stmne	r12!, {r1, r3, r8, lr}
	pop	{r8, lr}
.Lmemset_3:
	tst	r2, #8
	stmne	r12!, {r1, r3}
	tst	r2, #4
	strne	r1, [r12], #4
.Lmemset_5:
	tst	r2, #2
	strbne	r1, [r12], #1
	strbne	r1, [r12], #1
	tst	r2, #1
	strbne	r1, [r12], #1
	bx	lr
.Lmemset_0:
	subs	r2, r2, #4
	blt	.Lmemset_5
	cmp	r3, #2
	strblt	r1, [r12], #1
	strble	r1, [r12], #1
	strb	r1, [r12], #1
	add	r2, r2, r3
	b	.Lmemset_1
.Lmemset_6:
.Lmemset_7:
.Lmemset_8:
	mov	r3, r1
.Lmemset_9:
	mov	r12, r0
	b	.Lmemset_2
.Lmemset_10:

/* copy_page */
	.p2align 5
	.globl k_page
	.type k_page, %function
k_page:
	push	{r4, lr}
	pld	[r1]
	pld	[r1, #64]
	mov	r2, #31
	ldm	r1!, {r3, r4, r12, lr}
.Lcopy_page_0:
	pld	[r1, #128]
	pld	[r1, #192]
.Lcopy_page_1:
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	stm	r0!, {r3, r4, r12, lr}
	ldm	r1!, {r3, r4, r12, lr}
	subs	r2, r2, #1
	stm	r0!, {r3, r4, r12, lr}
	ldmgt	r1!, {r3, r4, r12, lr}
	bgt	.Lcopy_page_0
	ldmeq	r1!, {r3, r4, r12, lr}
	beq	.Lcopy_page_1
	pop	{r4, pc}
.Lcopy_page_2:
	.section .note.GNU-stack,"",%progbits
