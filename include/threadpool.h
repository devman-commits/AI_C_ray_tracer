#ifndef THREADPOOL_H
#define THREADPOOL_H
/* threadpool.h — Fixed-size pthread worker pool (Listing 5.1).
 *
 * Pattern: producer pushes WorkItem onto queue; N consumer threads
 * pop items under mutex; main thread waits via pthread_cond_wait
 * until all items for the current frame are processed.
 *
 * Memory contract (L2 – Thread Pool, Chapter 02):
 *   - Reads L1 SoA streams; writes L3 staging buffer.
 *   - Synchronization boundary: pthread_barrier_t fork-join.
 *   - Pool is created ONCE at engine startup and destroyed at
 *     shutdown; workers are never created/destroyed per frame
 *     (pthread_create is ~25 us — 1.5 ms/frame if done per frame).
 */
#include <pthread.h>
#include <stddef.h>
#include <stdatomic.h>

typedef struct WorkItem WorkItem;
typedef void (*work_fn)(WorkItem *item, void *ctx);

struct WorkItem {
    work_fn fn;
    void *arg;    /* user data passed to fn */
    uint32_t idx; /* item index, for partitioning */
};

typedef struct {
    pthread_t *threads;
    size_t n_threads;
    /* Work queue */
    WorkItem *queue;
    size_t queue_capacity;
    _Atomic size_t queue_head; /* next item to dequeue */
    _Atomic size_t queue_tail; /* next slot to enqueue */
    _Atomic size_t queue_size; /* current items in queue */
    /* Synchronization */
    pthread_mutex_t mtx;
    pthread_cond_t cv_work; /* signal: new work available */
    pthread_cond_t cv_done; /* signal: queue drained */
    _Atomic int shutdown;   /* 1 = workers should exit */
    _Atomic size_t items_done; /* counter for join() */
    size_t items_target;    /* target for current batch */
} ThreadPool;

/* Create a pool with `n_threads` workers. Returns NULL on failure. */
ThreadPool *tp_create(size_t n_threads);

/* Submit a batch of `n` work items. Blocks until all are processed.
 * This is the per-frame entry point: called once per frame with the
 * full batch of work for that frame. */
void tp_dispatch_batch(ThreadPool *tp, const WorkItem *items, size_t n);

/* Destroy the pool. Signals all workers to exit, joins them. */
void tp_destroy(ThreadPool *tp);

#endif /* THREADPOOL_H */
