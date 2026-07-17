#ifndef AFFINITY_H
#define AFFINITY_H
/* affinity.h — CPU core pinning for worker threads (Listing 5.4).
 *
 * Pinning a worker to a core eliminates the cache-cold migration
 * penalty (~10–50 us) when the scheduler moves a thread. For an N-worker
 * pool, pin worker i to core i (or cores 2..N+1, leaving 0/1 for OS +
 * render thread).
 */
#include <pthread.h>

/* Pin `thread` to `core_id`. Returns 0 on success, error number on
 * failure. Linux-specific (_np = "non-portable"). */
int pin_thread_to_core(pthread_t thread, int core_id);

#endif /* AFFINITY_H */
