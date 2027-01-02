/* TEMPORARY (timed-tests): what the machine does to the suites. host-probe <seconds|0: until killed> <folder>: an ordinary
 * and a real-time thread that wake every millisecond, a thread that flushes 4 KiB to the disk five times a second, and
 * /proc/stat, in a line each ten seconds. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
struct W { int rt; volatile double worst; volatile int over5, over50; } w[2] = {{0}, {1}};
static volatile double fworst, fsum; static volatile int fn; static char path[300];
static void *wake(void *a) {
	struct W *x = a; struct sched_param p = {.sched_priority = 75};
	if (x->rt && pthread_setschedparam(pthread_self(), SCHED_FIFO, &p)) { x->worst = -1; return 0; }
	double last = now();
	for (;;) { usleep(1000); double n = now(), late = n - last - 0.001; last = n;
		if (late > x->worst) x->worst = late; if (late > 0.005) x->over5++; if (late > 0.05) x->over50++; }
}
static void *flush(void *a) { (void)a; int fd = open(path, O_RDWR | O_CREAT, 0600); char b[4096]; memset(b, 1, sizeof b);
	for (int i = 0;; i++) { b[0] = i; pwrite(fd, b, sizeof b, (i % 64) * 4096); double f = now(); fdatasync(fd); f = now() - f;
		fsum += f; fn++; if (f > fworst) fworst = f; usleep(200000); } }
static void stat_(unsigned long long *v) { FILE *f = fopen("/proc/stat", "r"); memset(v, 0, 80);
	fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v+1, v+2, v+3, v+4, v+5, v+6, v+7); fclose(f); }
int main(int c, char **v) { double s = atof(v[1]); (void)c; snprintf(path, sizeof path, "%s/probe.bin", v[2]); pthread_t t;
	pthread_create(&t, 0, wake, &w[0]); pthread_create(&t, 0, wake, &w[1]); pthread_create(&t, 0, flush, 0);
	unsigned long long a[10], b[10]; stat_(a); double from = now();
	printf("PROBE %ld CPUs\n", sysconf(_SC_NPROCESSORS_ONLN)); fflush(stdout);
	while (!s || now() - from < s) { sleep(10); stat_(b); double tot = 0; for (int i = 0; i < 8; i++) tot += b[i] - a[i];
		FILE *l = fopen("/proc/loadavg", "r"); char la[16] = ""; fscanf(l, "%15s", la); fclose(l);
		char d[20]; time_t q = time(0); strftime(d, sizeof d, "%H:%M:%S", gmtime(&q));
		printf("PROBE %s cpu %.0f%% iowait %.0f%% steal %.1f%% load %s | ordinary worst %.1f ms, %d over 5, %d over 50 | fifo worst %.1f ms, %d over 5, %d over 50 | flush mean %.1f worst %.1f ms of %d\n",
			d, 100 * (1 - (b[3] - a[3] + b[4] - a[4]) / tot), 100 * (b[4] - a[4]) / tot, 100 * (b[7] - a[7]) / tot, la,
			w[0].worst * 1e3, w[0].over5, w[0].over50, w[1].worst * 1e3, w[1].over5, w[1].over50, fn ? fsum / fn * 1e3 : 0, fworst * 1e3, fn);
		fflush(stdout); memcpy(a, b, sizeof a); fworst = fsum = 0; fn = 0;
		for (int i = 0; i < 2; i++) { w[i].worst = 0; w[i].over5 = w[i].over50 = 0; } }
	return 0; }
