// handoff.c: what it costs to hand a piece of work to threads on other cores, once a period, the way a render would
// (docs/studies/multicore.md). Run it on the board while nothing else is being measured there:
//   arm-linux-gnueabihf-gcc -O2 -mcpu=cortex-a9 -mfpu=neon -static -pthread -o handoff-armhf handoff.c   (on a PC: gcc -O2 -pthread)
//   ./handoff [--seconds 5] [--helpers 1,2,3] [--period 726] [--spin 50] [--work 20] [--prio 35] [--main-cpu 3]
// Each period the main thread sleeps to its deadline, publishes a job, does its own share (--work microseconds of
// arithmetic), and waits until every helper has done the same share. Three ways for a helper to wait for a job:
//   spin    it never sleeps: the cheapest handoff, at a whole core each;
//   futex   it sleeps in the kernel until the main thread wakes it;
//   hybrid  it spins for --spin microseconds after a job, then sleeps. Two jobs a period, the second right after the
//           first is joined: the first finds it asleep, the second still spinning (a render's second and later jobs).
// For each it prints, in microseconds, the median, 99th and 99.9th percentile and the worst of:
//   start   from publishing to the last helper having begun;
//   join    from the main thread finishing its own share to the last helper being done (0 if it was done first);
//   wake    the time the publishing itself took the main thread (the FUTEX_WAKE call, where there is one).
// Safe on a live system: it changes no setting, writes no file and opens no device. Its threads run at SCHED_FIFO
// --prio, below the engine's 40, if they may (else as ordinary threads, which it says), each pinned to a CPU. A real-time
// spinner would keep ordinary threads off its core, so "spin" runs as SCHED_OTHER whatever --prio says.
#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

enum Mode { SPIN, FUTEX, HYBRID };
static char const* const modeNames[] = {"spin", "futex", "hybrid"};
#define MAX_HELPERS 7
#define LINE __attribute__((aligned(64)))

static LINE atomic_uint job;
static LINE atomic_uint sleepers;
static LINE atomic_uint begun;
static LINE atomic_uint done;
static LINE atomic_int quit;
static enum Mode mode;
static double spinUs = 50, workUs = 20;
static int prio = 35;
static atomic_int realtime = 1;
static double tickUs; // microseconds a tick

// The counter, read in user space: the board's 32-bit clock_gettime() is a system call (docs/benchmarks/board-tuning.md).
static inline uint64_t ticks(void) {
#if defined(__arm__)
	uint64_t t;
	__asm__ volatile("isb\n mrrc p15, 1, %Q0, %R0, c14" : "=r"(t));
	return t;
#elif defined(__aarch64__)
	uint64_t t;
	__asm__ volatile("isb\n mrs %0, cntvct_el0" : "=r"(t));
	return t;
#else
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
#endif
}
static double findTickUs(void) {
#if defined(__arm__)
	uint32_t hz;
	__asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(hz));
	return 1e6 / hz;
#elif defined(__aarch64__)
	uint64_t hz;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
	return 1e6 / (double)hz;
#else
	return 1e-3;
#endif
}
static inline void relax(void) {
#if defined(__arm__) || defined(__aarch64__)
	__asm__ volatile("yield");
#else
	__builtin_ia32_pause();
#endif
}
static void work(double us) {
	uint64_t const end = ticks() + (uint64_t)(us / tickUs);
	volatile uint32_t x = 1;
	while (ticks() < end) {
		for (int i = 0; i < 16; i++) {
			x = x * 69069u + 1234567u;
		}
	}
}
static long futex(atomic_uint* at, int op, unsigned value) {
	return syscall(SYS_futex, at, op | FUTEX_PRIVATE_FLAG, value, NULL, NULL, 0);
}
static void become(int cpu, int fifo) {
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	if (sched_setaffinity(0, sizeof set, &set) != 0) {
		fprintf(stderr, "handoff: can't pin to CPU %d: %s\n", cpu, strerror(errno));
	}
	struct sched_param p = {.sched_priority = fifo ? prio : 0};
	if (sched_setscheduler(0, fifo ? SCHED_FIFO : SCHED_OTHER, &p) != 0) {
		realtime = 0;
	}
}

static void* helper(void* arg) {
	become((int)(intptr_t)arg, mode != SPIN);
	unsigned seen = 0;
	for (;;) {
		uint64_t const until = ticks() + (uint64_t)(spinUs / tickUs);
		unsigned now;
		while ((now = atomic_load_explicit(&job, memory_order_acquire)) == seen) {
			if (atomic_load_explicit(&quit, memory_order_relaxed)) {
				return NULL;
			}
			if (mode == FUTEX || (mode == HYBRID && ticks() > until)) {
				atomic_fetch_add(&sleepers, 1);
				futex(&job, FUTEX_WAIT, seen); // returns at once if a job came first
				atomic_fetch_sub(&sleepers, 1);
			}
			else {
				relax();
			}
		}
		seen = now;
		atomic_fetch_add_explicit(&begun, 1, memory_order_release);
		work(workUs);
		atomic_fetch_add_explicit(&done, 1, memory_order_release);
	}
}

struct Series {
	double* at;
	size_t n;
};
static void add(struct Series* s, double us) { s->at[s->n++] = us; }
static int ascending(void const* a, void const* b) {
	double const x = *(double const*)a, y = *(double const*)b;
	return (x > y) - (x < y);
}
static void show(struct Series* s) {
	qsort(s->at, s->n, sizeof(double), &ascending);
	printf(" %7.1f %7.1f %7.1f %7.1f |", s->at[s->n / 2], s->at[s->n * 99 / 100], s->at[s->n * 999 / 1000], s->at[s->n - 1]);
	s->n = 0;
}

// One job: published, the main thread's own share done, joined.
static void handOff(unsigned helpers, struct Series* start, struct Series* join, struct Series* wake) {
	atomic_store(&begun, 0);
	atomic_store(&done, 0);
	uint64_t const t0 = ticks();
	atomic_fetch_add(&job, 1);
	if (atomic_load(&sleepers) != 0) {
		futex(&job, FUTEX_WAKE, MAX_HELPERS);
	}
	uint64_t const t1 = ticks();
	uint64_t const end = t1 + (uint64_t)(workUs / tickUs);
	uint64_t started = 0;
	for (uint64_t now = t1;; now = ticks()) { // its own share, watching the helpers start
		if (started == 0 && atomic_load_explicit(&begun, memory_order_acquire) == helpers) {
			started = now;
		}
		if (now >= end && started != 0) {
			break;
		}
	}
	uint64_t const mine = ticks();
	while (atomic_load_explicit(&done, memory_order_acquire) != helpers) {
		relax();
	}
	uint64_t const t2 = ticks();
	add(start, (double)(started - t0) * tickUs);
	add(join, (double)(t2 - (mine < end ? mine : end)) * tickUs);
	add(wake, (double)(t1 - t0) * tickUs);
}

int main(int argc, char** argv) {
	double seconds = 5, periodUs = 726;
	int helperCounts[MAX_HELPERS] = {1, 2, 3}, counts = 3;
	int const cpus = (int)sysconf(_SC_NPROCESSORS_ONLN);
	int mainCpu = cpus - 1;
	for (int i = 1; i < argc; i += 2) {
		char const* v = i + 1 < argc ? argv[i + 1] : NULL;
		if (v == NULL) { fprintf(stderr, "handoff: %s needs a value\n", argv[i]); return 2; }
		if (!strcmp(argv[i], "--seconds")) { seconds = atof(v); }
		else if (!strcmp(argv[i], "--period")) { periodUs = atof(v); }
		else if (!strcmp(argv[i], "--spin")) { spinUs = atof(v); }
		else if (!strcmp(argv[i], "--work")) { workUs = atof(v); }
		else if (!strcmp(argv[i], "--prio")) { prio = atoi(v); }
		else if (!strcmp(argv[i], "--main-cpu")) { mainCpu = atoi(v); }
		else if (!strcmp(argv[i], "--helpers")) {
			counts = 0;
			for (char const* c = v; *c && counts < MAX_HELPERS; c += strcspn(c, ","), c += *c == ',') {
				helperCounts[counts++] = atoi(c);
			}
		}
		else { fprintf(stderr, "handoff: unknown option %s (see the top of handoff.c)\n", argv[i]); return 2; }
	}
	if (prio < 1 || prio >= 40 || seconds <= 0 || seconds > 60 || periodUs < 4 * workUs + 2 * spinUs) {
		fprintf(stderr, "handoff: --prio 1 to 39, --seconds up to 60, and a period of at least 4 works and 2 spins\n");
		return 2;
	}
	tickUs = findTickUs();
	if (!(tickUs < 1)) { // 0 Hz: an emulator, or a kernel that doesn't let programs read it
		fprintf(stderr, "handoff: the ARM counter can't be read here\n");
		return 1;
	}
	size_t const periods = (size_t)(seconds * 1e6 / periodUs);
	struct Series s[6];
	for (int i = 0; i < 6; i++) {
		s[i] = (struct Series){malloc((periods + 1) * sizeof(double)), 0};
	}
	printf("%d CPUs, main on %d, a counter tick %.3f us, period %.0f us, work %.0f us, spin %.0f us, %zu periods each\n", cpus,
	       mainCpu, tickUs, periodUs, workUs, spinUs, periods);
	printf("%-7s %s job   |  start: median, p99, p99.9, worst  |  join: the same                  |  wake: the same\n", "mode", "helpers");
	for (int m = SPIN; m <= HYBRID; m++) {
		for (int c = 0; c < counts; c++) {
			int const helpers = helperCounts[c];
			if (helpers < 1 || helpers >= cpus) { continue; }
			mode = (enum Mode)m;
			quit = 0;
			job = 0;
			sleepers = 0;
			pthread_t t[MAX_HELPERS];
			for (int h = 0; h < helpers; h++) {
				pthread_create(&t[h], NULL, &helper, (void*)(intptr_t)((mainCpu + 1 + h) % cpus));
			}
			become(mainCpu, m != SPIN);
			usleep(20000);
			struct timespec next;
			clock_gettime(CLOCK_MONOTONIC, &next);
			for (size_t p = 0; p < periods; p++) {
				next.tv_nsec += (long)(periodUs * 1000);
				if (next.tv_nsec >= 1000000000) { next.tv_nsec -= 1000000000; next.tv_sec++; }
				clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
				handOff((unsigned)helpers, &s[0], &s[1], &s[2]);
				handOff((unsigned)helpers, &s[3], &s[4], &s[5]);
			}
			quit = 1;
			atomic_fetch_add(&job, 1);
			futex(&job, FUTEX_WAKE, MAX_HELPERS);
			for (int h = 0; h < helpers; h++) { pthread_join(t[h], NULL); }
			for (int j = 0; j < 2; j++) {
				printf("%-7s %4d  %-6s |", modeNames[m], helpers, j == 0 ? "first" : "second");
				for (int i = 0; i < 3; i++) { show(&s[j * 3 + i]); }
				printf("\n");
			}
			fflush(stdout);
		}
	}
	if (!realtime) {
		printf("NOT real-time: SCHED_FIFO was refused, so the worst figures are an ordinary thread's\n");
	}
	return 0;
}
