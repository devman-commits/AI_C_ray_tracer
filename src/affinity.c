#define _GNU_SOURCE /* Required for CPU_SET and sched_setaffinity */
#include "affinity.h"
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>

/* affinity.c — Pin a pthread to a specific CPU core (Linux only).
 *
 * On desktop glibc, pthread_setaffinity_np(3) is the canonical call.
 * On Android's bionic libc that symbol is gated to very recent API
 * levels, so we pin via sched_setaffinity(2) on the thread's kernel
 * tid instead (pthread_gettid_np). Both paths achieve the same
 * cache-locality goal described in Week 9 / Listing 5.4. */
int pin_thread_to_core(pthread_t thread, int core_id) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(core_id, &cpuset);
#ifdef __ANDROID__
    pid_t tid = pthread_gettid_np(thread);
    return sched_setaffinity(tid, sizeof(cpu_set_t), &cpuset);
#else
    return pthread_setaffinity_np(thread, sizeof(cpu_set_t), &cpuset);
#endif
}
