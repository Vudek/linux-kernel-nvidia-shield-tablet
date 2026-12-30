// SPDX-License-Identifier: GPL-2.0
/*
 * Where does the kernel spend its time in typical operations? Uses the
 * performance counters of the Cortex-A15. Needs root, changes nothing.
 *
 *   gcc -O2 -marm kprof.c -o kprof -lpthread
 *   sudo ./kprof
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <linux/perf_event.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RUN_NS		400000000LL	/* for each measurement */
#define RING_PAGES	256
#define PERIOD		50021		/* cycles between two samples */

/* ---- symbols ---- */
static struct sym { uint32_t addr; char name[40]; } *syms;
static int nsyms;

static int by_addr(const void *a, const void *b)
{
	uint32_t x = ((struct sym *)a)->addr, y = ((struct sym *)b)->addr;

	return x < y ? -1 : x > y;
}

static void load_symbols(const char *file)
{
	FILE *f = fopen(file, "r");
	char line[512], type, name[256];
	unsigned int addr;

	while (f && fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%x %c %255s", &addr, &type, name) != 3 || !addr ||
		    name[0] == '$' || !strchr("tTwW", type))
			continue;
		if (!(nsyms % 4096))
			syms = realloc(syms, (nsyms + 4096) * sizeof(*syms));
		syms[nsyms].addr = addr;
		snprintf(syms[nsyms++].name, sizeof(syms->name), "%.39s", name);
	}
	if (f)
		fclose(f);
	qsort(syms, nsyms, sizeof(*syms), by_addr);
	printf("%d kernel symbols from %s\n", nsyms, file);
}

static int find_symbol(uint32_t addr)
{
	int lo = 0, hi = nsyms;

	while (lo < hi) {
		int mid = (lo + hi) / 2;

		if (syms[mid].addr <= addr)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo - 1;
}

/* ---- counters ---- */
static const struct { const char *name; int raw; } events[2][7] = {
	{ { "cycles", 0xff }, { "instr", 0x08 }, { "L1I miss", 0x01 }, { "L1D miss", 0x03 },
	  { "L2 miss", 0x17 }, { "DTLB miss", 0x05 }, { "ITLB miss", 0x02 } },
	{ { "cycles", 0xff }, { "br miss", 0x10 }, { "isb", 0x7c }, { "dsb", 0x7d },
	  { "dmb", 0x7e }, { "excl. load", 0x6c }, { "exceptions", 0x09 } },
};

static int perf_open(int raw, uint64_t period, int group)
{
	struct perf_event_attr a = { .size = sizeof(a), .type = PERF_TYPE_RAW, .config = raw };

	a.exclude_user = 1;
	a.disabled = group < 0;
	if (raw == 0xff) {
		a.type = PERF_TYPE_HARDWARE;
		a.config = PERF_COUNT_HW_CPU_CYCLES;
	}
	if (period) {
		a.sample_period = period;
		a.sample_type = PERF_SAMPLE_IP;
	}
	return syscall(SYS_perf_event_open, &a, -1, 0, group, 0);
}

/* ---- workloads ---- */
static int pfd[2], qfd[2], sfd[2], tmpfd, efd, evfd;
static char buf[65536];
static volatile uint32_t fut[2], stop;
static char *self;

static long futex(volatile uint32_t *u, int op, int v)
{
	return syscall(SYS_futex, u, op | FUTEX_PRIVATE_FLAG, v, 0, 0, 0);
}

static void on_signal(int s) { }
static void *empty_thread(void *p) { return p; }

static void *futex_thread(void *p)
{
	for (;;) {
		while (!fut[0])
			futex(&fut[0], FUTEX_WAIT, 0);
		if (stop)
			return 0;
		fut[0] = 0;
		fut[1] = 1;
		futex(&fut[1], FUTEX_WAKE, 1);
	}
}

static void w_getppid(void) { syscall(SYS_getppid); }
static void w_pipe_self(void) { write(pfd[1], buf, 1); read(pfd[0], buf, 1); }
static void w_pipe_task(void) { write(qfd[0], buf, 1); read(qfd[0], buf, 1); }
static void w_futex(void)
{
	fut[0] = 1;
	futex(&fut[0], FUTEX_WAKE, 1);
	while (!fut[1])
		futex(&fut[1], FUTEX_WAIT, 0);
	fut[1] = 0;
}
static void w_x11(void)
{
	struct iovec v[3] = { { buf, 32 }, { buf + 99, 40 }, { buf + 200, 4 } }, r = { buf, 4096 };
	struct pollfd p = { sfd[0], POLLIN, 0 };
	struct msghdr m = { .msg_iov = &r, .msg_iovlen = 1 };

	writev(sfd[1], v, 3);
	poll(&p, 1, -1);
	recvmsg(sfd[0], &m, 0);
	recvmsg(sfd[0], &m, MSG_DONTWAIT);
}
static void w_epoll(void)
{
	struct epoll_event e;
	uint64_t x = 1;

	write(evfd, &x, 8);
	epoll_wait(efd, &e, 1, -1);
	read(evfd, &x, 8);
}
static void w_signal(void) { kill(getpid(), SIGUSR1); }
static void w_touch(void)
{
	char *m = mmap(0, 256 * 4096, 3, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	int i;

	for (i = 0; i < 256; i++)
		m[i * 4096] = 1;
	munmap(m, 256 * 4096);
}
static void w_mapfile(void)
{
	char *m = mmap(0, 256 * 4096, 1, MAP_SHARED, tmpfd, 0);
	int i;

	for (i = 0; i < 256; i++)
		(void)*(volatile char *)(m + i * 4096);
	munmap(m, 256 * 4096);
}
static void w_file(void) { static int i; i = (i + 1) & 15; pread(tmpfd, buf, 65536, i * 65536); }
static void w_open(void) { close(open("/usr/lib/os-release", O_RDONLY)); }
static void w_stat(void) { struct stat s; stat("/usr/lib/os-release", &s); }
static void w_fork(void) { pid_t p = fork(); if (!p) _exit(0); waitpid(p, 0, 0); }
static void w_exec(void)
{
	pid_t p = vfork();

	if (!p) {
		execl(self, self, "exit", (char *)0);
		_exit(1);
	}
	waitpid(p, 0, 0);
}
static void w_thread(void)
{
	pthread_t t;

	if (!pthread_create(&t, 0, empty_thread, 0))
		pthread_join(t, 0);
}

static const struct { const char *name; void (*fn)(void); } work[] = {
	{ "getppid", w_getppid }, { "pipe, same process", w_pipe_self },
	{ "message to another process and back", w_pipe_task }, { "futex to another thread and back", w_futex },
	{ "X11 style: writev, poll, 2x recvmsg", w_x11 }, { "eventfd, epoll_wait, read", w_epoll },
	{ "signal", w_signal }, { "stat", w_stat }, { "open, close", w_open },
	{ "read 64 KB of a cached file", w_file }, { "touch 256 new pages, unmap", w_touch },
	{ "map and read 256 file pages, unmap", w_mapfile }, { "fork, exit, wait", w_fork },
	{ "vfork, exec, exit, wait", w_exec }, { "create and join a thread", w_thread },
};

static long long now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

/* runs for about RUN_NS, returns how often */
static long run(void (*fn)(void), long long *ns)
{
	long long start = now(), end;
	long n = 0;
	int i;

	do {
		for (i = 0; i < 16; i++)
			fn();
		n += 16;
		end = now();
	} while (end - start < RUN_NS);
	*ns = end - start;
	return n;
}

static void count(void (*fn)(void), int set)
{
	int fd[7], i;
	long long ns;
	uint64_t v;
	long n;

	for (i = 0; i < 7; i++)
		fd[i] = perf_open(events[set][i].raw, 0, i ? fd[0] : -1);
	if (fd[0] < 0) {
		printf("no counters: %s\n", strerror(errno));
		return;
	}
	ioctl(fd[0], PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
	n = run(fn, &ns);
	ioctl(fd[0], PERF_EVENT_IOC_DISABLE, PERF_IOC_FLAG_GROUP);
	if (!set)
		printf("  %.2f us each\n", ns / 1e3 / n);
	printf(" ");
	for (i = 0; i < 7; i++) {
		if (fd[i] < 0 || read(fd[i], &v, 8) != 8)
			printf(" %s -", events[set][i].name);
		else
			printf(" %s %.1f", events[set][i].name, (double)v / n);
		if (i < 6)
			printf(",");
	}
	printf("\n");
	for (i = 6; i >= 0; i--)
		if (fd[i] >= 0)
			close(fd[i]);
}

struct hit { uint32_t key; int n; };
static int by_key(const void *a, const void *b)
{
	uint32_t x = *(uint32_t *)a, y = *(uint32_t *)b;

	return x < y ? -1 : x > y;
}
static int by_hits(const void *a, const void *b) { return ((struct hit *)b)->n - ((struct hit *)a)->n; }

/* sorts keys and returns the most frequent ones first */
static int top(uint32_t *key, int n, struct hit *h)
{
	int i, k = 0;

	qsort(key, n, sizeof(*key), by_key);
	for (i = 0; i < n; i++) {
		if (!k || h[k - 1].key != key[i])
			h[k++] = (struct hit){ key[i], 0 };
		h[k - 1].n++;
	}
	qsort(h, k, sizeof(*h), by_hits);
	return k;
}

static void sample(void (*fn)(void))
{
	size_t size = (RING_PAGES + 1) * 4096;
	struct perf_event_mmap_page *page;
	uint64_t pos, end, mask = RING_PAGES * 4096 - 1;
	static uint32_t func[70000], addr[70000];
	static struct hit h[70000];
	int fd = perf_open(0xff, PERIOD, -1), n = 0, lost = 0, i, k, s;
	long long ns;
	char *data;

	if (fd < 0)
		return;
	page = mmap(0, size, 3, MAP_SHARED, fd, 0);
	if (page == MAP_FAILED) {
		printf("  no samples: %s\n", strerror(errno));
		close(fd);
		return;
	}
	data = (char *)page + 4096;
	ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
	run(fn, &ns);
	ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
	end = page->data_head;
	__sync_synchronize();
	for (pos = 0; pos < end && n < 70000;) {
		struct perf_event_header *e = (void *)(data + (pos & mask));

		if (!e->size)
			break;
		if (e->type == PERF_RECORD_SAMPLE) {
			addr[n] = *(uint64_t *)(data + ((pos + 8) & mask));
			func[n] = find_symbol(addr[n]);
			n++;
		} else {
			lost++;
		}
		pos += e->size;
	}
	munmap(page, size);
	close(fd);
	if (!n) {
		printf("  no samples\n");
		return;
	}
	k = top(func, n, h);
	printf("  %d samples%s\n ", n, lost ? " (some lost)" : "");
	for (i = 0; i < k && i < 22; i++)
		printf(" %s %.1f%%%s", (int)h[i].key < 0 ? "(on the way to user space)" : syms[h[i].key].name, 100. * h[i].n / n,
		       i < k - 1 && i < 21 ? "," : "\n");
	/* addresses in user space say nothing here */
	for (i = k = 0; i < n; i++)
		if (find_symbol(addr[i]) >= 0)
			addr[k++] = addr[i];
	k = top(addr, k, h);
	printf("  hottest:");
	for (i = 0; i < k && i < 14; i++) {
		s = find_symbol(h[i].key);
		printf(" %s+0x%x %.1f%%%s", s < 0 ? "?" : syms[s].name, h[i].key - (s < 0 ? 0 : syms[s].addr),
		       100. * h[i].n / n, i < k - 1 && i < 13 ? "," : "\n");
	}
}

int main(int argc, char **argv)
{
	struct epoll_event ev = { EPOLLIN, { 0 } };
	cpu_set_t cpu;
	pthread_t t;
	pid_t child;
	unsigned int i;

	if (argc > 1 && !strcmp(argv[1], "exit"))
		return 0;
	setvbuf(stdout, 0, _IOLBF, 0);
	CPU_ZERO(&cpu);
	CPU_SET(0, &cpu);
	sched_setaffinity(0, sizeof(cpu), &cpu);
	self = realpath("/proc/self/exe", 0);
	load_symbols(argc > 1 ? argv[1] : "/proc/kallsyms");
	if (!nsyms)
		printf("Please run as root, or give it the System.map of this kernel\n");

	if (pipe(pfd) || socketpair(AF_UNIX, SOCK_STREAM, 0, qfd) || socketpair(AF_UNIX, SOCK_STREAM, 0, sfd))
		return 1;
	child = fork();
	if (!child) {
		close(qfd[0]);
		while (read(qfd[1], buf, 1) == 1)
			write(qfd[1], buf, 1);
		_exit(0);
	}
	close(qfd[1]);
	pthread_create(&t, 0, futex_thread, 0);
	signal(SIGUSR1, on_signal);
	tmpfd = syscall(SYS_memfd_create, "kprof", 0);
	for (i = 0; i < 16; i++)
		if (write(tmpfd, buf, sizeof(buf)) != sizeof(buf))
			return 1;
	efd = epoll_create1(0);
	evfd = eventfd(0, EFD_NONBLOCK);
	epoll_ctl(efd, EPOLL_CTL_ADD, evfd, &ev);

	for (i = 0; i < sizeof(work) / sizeof(*work); i++) {
		printf("\n%s\n", work[i].name);
		count(work[i].fn, 0);
		count(work[i].fn, 1);
		sample(work[i].fn);
	}
	stop = 1;
	fut[0] = 1;
	futex(&fut[0], FUTEX_WAKE, 1);
	pthread_join(t, 0);
	close(qfd[0]);
	waitpid(child, 0, 0);
	return 0;
}
