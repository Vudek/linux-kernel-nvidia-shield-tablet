// SPDX-License-Identifier: GPL-2.0
/*
 * How fast can this CPU copy and clear memory? Compares the kernel's own loops
 * (kernel.S) with others. Only uses its own memory, needs no root, about 20 s.
 *
 *   gcc -O2 -marm -mcpu=cortex-a15 -mfpu=neon-vfpv4 copybench.c kernel.S -o copybench
 *   taskset -c 0 ./copybench
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>

typedef void fn(void *d, const void *s, size_t n);
extern void *k_copy(void *d, const void *s, size_t n);
extern void *k_set(void *d, int c, size_t n);
extern void k_page(void *d, const void *s);
static void kernel_copy(void *d, const void *s, size_t n) { k_copy(d, s, n); }
static void kernel_page(void *d, const void *s, size_t n) { k_page(d, s); }
static void kernel_clear(void *d, const void *s, size_t n) { k_set(d, 0, n); }

/* the others: n is a multiple of 64, d a multiple of 8 */
#define FN(name, setup, body, ...)						\
static __attribute__((noinline)) void name(void *d, const void *s, size_t n)	\
{										\
	register void *r0 asm("r0") = d;					\
	register const void *r1 asm("r1") = s;					\
	register size_t r2 asm("r2") = n;					\
	asm volatile(setup "\n .p2align 5\n1:\n" body				\
		     "subs r2, r2, #64\n bgt 1b\n"				\
		     : "+r"(r0), "+r"(r1), "+r"(r2) : : __VA_ARGS__, "cc", "memory");	\
}
#define R8 "r3", "r4", "r5", "r6", "r8", "r9", "ip", "lr"
#define LDM8 "ldmia r1!, {r3-r6, r8, r9, ip, lr}\n stmia r0!, {r3-r6, r8, r9, ip, lr}\n"
#define P2(a, b, o) a " r4, r5, [" b ", #" #o "]\n"
#define LS(o) P2("ldrd", "r1", o) P2("strd", "r0", o)
#define LDRD LS(0) LS(8) LS(16) LS(24) LS(32) LS(40) LS(48) LS(56) "add r1, r1, #64\n add r0, r0, #64\n"
#define US(o, p) "ldr r4, [r1, #" #o "]\n ldr r5, [r1, #" #p "]\n strd r4, r5, [r0, #" #o "]\n"
#define LDRU US(0, 4) US(8, 12) US(16, 20) US(24, 28) US(32, 36) US(40, 44) US(48, 52) US(56, 60) \
	"add r1, r1, #64\n add r0, r0, #64\n"
#define ST(o) P2("strd", "r0", o)
#define STRD ST(0) ST(8) ST(16) ST(24) ST(32) ST(40) ST(48) ST(56) "add r0, r0, #64\n"
#define VLD "vld1.8 {d0-d3}, [r1]!\n vld1.8 {d4-d7}, [r1]!\n"
#define VST "vst1.8 {d0-d3}, [r0]!\n vst1.8 {d4-d7}, [r0]!\n"
#define VR "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"
#define ZERO "mov r4, #0\n mov r5, #0"

#define PLD(o) "pld [r1, #" #o "]\n"

FN(ldm_far,    "", PLD(256) LDM8 LDM8, R8)
FN(ldrd_none,  "", LDRD, "r4", "r5")
FN(ldrd_128,   "", PLD(128) LDRD, "r4", "r5")
FN(ldrd_256,   "", PLD(256) LDRD, "r4", "r5")
FN(ldrd_512,   "", PLD(512) LDRD, "r4", "r5")
FN(ldrd_pldw,  "", PLD(256) ".arch_extension mp\n pldw [r0, #256]\n" LDRD, "r4", "r5")
FN(ldru_256,   "", PLD(256) LDRU, "r4", "r5")
FN(ldru_512,   "", PLD(512) LDRU, "r4", "r5")
FN(neon_256,   "", PLD(256) VLD VST, VR)
FN(strd_64,    ZERO, STRD, "r4", "r5")
FN(strd_pldw,  ZERO, ".arch_extension mp\n pldw [r0, #256]\n" STRD, "r4", "r5")
FN(neon_clear, "vmov.i8 q0, #0\n vmov.i8 q1, #0\n vmov.i8 q2, #0\n vmov.i8 q3, #0", VST, VR)

#define MB (1024 * 1024)
#define RUNS 9
static char *src, *dst;

static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e9 + t.tv_nsec;
}

static int cmp(const void *a, const void *b)
{
	return *(double *)a < *(double *)b ? -1 : 1;
}

/* MB/s for blocks of n bytes that walk through an area of the given size */
static double speed(fn *f, size_t n, size_t area, int soff)
{
	size_t blocks = area / n, total = area < 4 * MB ? 8 * MB : area;
	double r[RUNS], t;
	size_t i, k;

	for (k = 0; k < RUNS; k++) {
		t = now();
		for (i = 0; i < total / n; i++)
			f(dst + i % blocks * n, src + i % blocks * n + soff, n);
		r[k] = total / n * n / (now() - t) * 1e9 / MB;
	}
	qsort(r, RUNS, sizeof(*r), cmp);
	return r[RUNS / 2];
}

static void check(const char *name, fn *f, size_t n, int soff, int clear)
{
	size_t i;

	for (i = 0; i < n + 128; i++) {
		src[i] = i * 7 + (i >> 8) + 1;
		dst[i] = 0x55;
	}
	f(dst + 64, src + soff, n);
	for (i = 0; i < n + 128; i++)
		if (dst[i] != (char)(i < 64 || i >= n + 64 ? 0x55 : clear ? 0 : src[i - 64 + soff])) {
			printf("%s copies wrong data at %zu\n", name, i);
			exit(1);
		}
}

struct test { const char *name; fn *f; };
#define T(f) { #f, f }
static const struct test aligned[] = { T(kernel_copy), T(ldm_far), T(ldrd_none), T(ldrd_128), T(ldrd_256),
	T(ldrd_512), T(ldrd_pldw), T(ldru_256), T(neon_256), {} };
static const struct test odd[] = { T(kernel_copy), T(ldru_256), T(ldru_512), T(neon_256), {} };
static const struct test page[] = { T(kernel_page), T(ldm_far), T(ldrd_none), T(ldrd_256), T(ldrd_512),
	T(ldrd_pldw), T(neon_256), {} };
static const struct test clear[] = { T(kernel_clear), T(strd_64), T(strd_pldw), T(neon_clear), {} };

static void table(const char *title, const struct test *t, int soff, int is_clear, int small)
{
	printf("\n%s, MB/s\n%-14s %9s %9s %9s", title, "", "4K in L1", "4K in L2", "4K in RAM");
	printf(small ? " %9s %9s\n" : "\n", "256 in L1", "64 in L1");
	for (; t->f; t++) {
		check(t->name, t->f, 4096, soff, is_clear);
		printf("%-14s %9.0f %9.0f %9.0f", t->name, speed(t->f, 4096, 4096, soff),
		       speed(t->f, 4096, MB / 2, soff), speed(t->f, 4096, 32 * MB, soff));
		if (small)
			printf(" %9.0f %9.0f", speed(t->f, 256, 4096, soff), speed(t->f, 64, 4096, soff));
		printf("\n");
		fflush(stdout);
	}
}

int main(void)
{
	/* the two areas don't compete for the same cache sets */
	src = mmap(0, 33 * MB, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	dst = mmap(0, 34 * MB, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (src == MAP_FAILED || dst == MAP_FAILED)
		return 1;
	memset(src, 1, 33 * MB);
	memset(dst, 2, 34 * MB);
	dst += 8192;

	table("Copy, both aligned (read, write, pipe)", aligned, 0, 0, 1);
	table("Copy, source off by 1 byte", odd, 1, 0, 1);
	table("Copy, source off by 2 bytes", odd, 2, 0, 1);
	table("Copy a whole page (copy-on-write after fork)", page, 0, 0, 0);
	table("Clear a page (new memory)", clear, 0, 1, 0);
	return 0;
}
