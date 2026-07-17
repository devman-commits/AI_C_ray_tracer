/* threadpool.c — Worker pool implementation (Listing 5.2).
 *
 * Compile with: gcc -O3 -pthread -c threadpool.c
 * Link with: -lpthread
 */
#include "threadpool.h"
#include "affinity.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>

/* Worker thread entry point. Loops forever, popping items from the
 * queue under the mutex. Exits when shutdown flag is set. */
static void *worker_main(void *arg) {
    ThreadPool *tp = (ThreadPool *)arg;
    for (;;) {
        pthread_mutex_lock(&tp->mtx);
        /* Wait for work or shutdown. The while-loop guards against
         * spurious wakeups (allowed by POSIX). */
        while (!atomic_load(&tp->shutdown) &&
               atomic_load(&tp->queue_size) == 0) {
            pthread_cond_wait(&tp->cv_work, &tp->mtx);
        }
        if (atomic_load(&tp->shutdown)) {
            pthread_mutex_unlock(&tp->mtx);
            return NULL;
        }
        /* Pop one item from the queue. */
        size_t idx = atomic_fetch_add(&tp->queue_head, 1) % tp->queue_capacity;
        WorkItem item = tp->queue[idx];
        atomic_fetch_sub(&tp->queue_size, 1);
        pthread_mutex_unlock(&tp->mtx);
        /* Execute the work item OUTSIDE the mutex. Holding the mutex
         * during work execution serializes all workers — the
         * cardinal sin of thread pool design. */
        item.fn(&item, item.arg);
        /* Increment done counter; signal the dispatcher if we just
         * finished the last item in the batch. */
        size_t done = atomic_fetch_add(&tp->items_done, 1) + 1;
        if (done == tp->items_target) {
            pthread_mutex_lock(&tp->mtx);
            pthread_cond_signal(&tp->cv_done);
            pthread_mutex_unlock(&tp->mtx);
        }
    }
    return NULL;
}

ThreadPool *tp_create(size_t n_threads) {
    ThreadPool *tp = calloc(1, sizeof(*tp));
    if (!tp) return NULL;
    tp->n_threads = n_threads;
    tp->queue_capacity = 256; /* Must be > max batch size */
    tp->threads = calloc(n_threads, sizeof(pthread_t));
    tp->queue = calloc(tp->queue_capacity, sizeof(WorkItem));
    if (!tp->threads || !tp->queue) goto fail;
    pthread_mutex_init(&tp->mtx, NULL);
    pthread_cond_init(&tp->cv_work, NULL);
    pthread_cond_init(&tp->cv_done, NULL);
    atomic_store(&tp->shutdown, 0);
    atomic_store(&tp->items_done, 0);
    /* Create worker threads. pthread_create signature:
     * int pthread_create(pthread_t *thread,
     * const pthread_attr_t *attr,
     * void *(*start_routine)(void *),
     * void *arg);
     * Returns 0 on success, error number on failure. */
    long nprocs = sysconf(_SC_NPROCESSORS_ONLN);
    for (size_t i = 0; i < n_threads; i++) {
        int rc = pthread_create(&tp->threads[i], NULL, worker_main, tp);
        if (rc != 0) {
            /* Failure path: signal already-started workers to exit,
             * join them, then return NULL. */
            atomic_store(&tp->shutdown, 1);
            pthread_cond_broadcast(&tp->cv_work);
            for (size_t j = 0; j < i; j++) pthread_join(tp->threads[j], NULL);
            goto fail;
        }
        /* Core affinity (Listing 5.4): pin worker i to a core. Leave
         * cores 0 and 1 for the OS + main render thread when possible;
         * fall back to identity pinning if the system is small. Pinning
         * failures are non-fatal (best-effort scheduling hint). */
        int core = (int)i + 2;
        if (nprocs > 0 && core >= nprocs) core = (int)(i % (size_t)nprocs);
        if (pin_thread_to_core(tp->threads[i], core) != 0) {
            /* Non-fatal: scheduling hint only. */
        }
    }
    return tp;
fail:
    free(tp->threads);
    free(tp->queue);
    free(tp);
    return NULL;
}

void tp_dispatch_batch(ThreadPool *tp, const WorkItem *items, size_t n) {
    if (n == 0) return;
    pthread_mutex_lock(&tp->mtx);
    /* Enqueue all items. We hold the mutex for the entire enqueue,
     * which is O(n), but n is small (typically < 64) so this is fine.
     * For larger batches, a lock-free ring buffer would be better. */
    for (size_t i = 0; i < n; i++) {
        size_t idx = atomic_fetch_add(&tp->queue_tail, 1) % tp->queue_capacity;
        tp->queue[idx] = items[i];
        atomic_fetch_add(&tp->queue_size, 1);
    }
    /* Set the target for this batch. Workers compare their done count
     * against this to know when to signal completion. */
    tp->items_target = atomic_load(&tp->items_done) + n;
    /* Wake all workers. broadcast() is correct; signal() would only
     * wake one worker, serializing the batch. */
    pthread_cond_broadcast(&tp->cv_work);
    /* Wait for completion. The while-loop guards against spurious
     * wakeups. */
    while (atomic_load(&tp->items_done) < tp->items_target) {
        pthread_cond_wait(&tp->cv_done, &tp->mtx);
    }
    pthread_mutex_unlock(&tp->mtx);
}

void tp_destroy(ThreadPool *tp) {
    if (!tp) return;
    /* Signal all workers to exit. */
    atomic_store(&tp->shutdown, 1);
    pthread_mutex_lock(&tp->mtx);
    pthread_cond_broadcast(&tp->cv_work);
    pthread_mutex_unlock(&tp->mtx);
    /* Join each worker. pthread_join blocks until the thread returns
     * from its start routine. Returns 0 on success. */
    for (size_t i = 0; i < tp->n_threads; i++) {
        pthread_join(tp->threads[i], NULL);
    }
    pthread_mutex_destroy(&tp->mtx);
    pthread_cond_destroy(&tp->cv_work);
    pthread_cond_destroy(&tp->cv_done);
    free(tp->threads);
    free(tp->queue);
    free(tp);
}
