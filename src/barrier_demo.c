#define _GNU_SOURCE
/* barrier_demo.c — Fork-join parallel pre-processing with
 * pthread_barrier_t (Listing 5.3).
 *
 * Reference pattern for pure fork-join math where every worker does the
 * same amount of work on a disjoint slice of the same array. Used by the
 * orchestrator's per-frame light/transform pre-processing (Week 9).
 */
#include "barrier_demo.h"
#include "threadpool.h" /* for pthread visibility only */
#include <pthread.h>
#include <stdatomic.h>
#include <math.h>

typedef struct {
    float *transforms_x; /* SoA: per-primitive X translation */
    float *transforms_y;
    float *transforms_z;
    size_t n_prims;
    float orbit_phase; /* shared input: current orbit angle */
    size_t worker_id;
    size_t n_workers;
    pthread_barrier_t *barrier;
} WorkerCtx;

static void *worker_phase1(void *arg) {
    WorkerCtx *ctx = (WorkerCtx *)arg;
    /* Phase 1: each worker updates its slice of the transform stream. */
    size_t start = (ctx->n_prims * ctx->worker_id) / ctx->n_workers;
    size_t end = (ctx->n_prims * (ctx->worker_id + 1)) / ctx->n_workers;
    for (size_t i = start; i < end; i++) {
        /* Compute the orbiting position for primitive i. */
        float angle = ctx->orbit_phase + (float)i * 0.1f;
        ctx->transforms_x[i] = cosf(angle) * 2.0f;
        ctx->transforms_z[i] = sinf(angle) * 2.0f;
        ctx->transforms_y[i] = 0.0f;
    }
    /* Fork-join: all workers must finish Phase 1 before Phase 2
     * can begin (Phase 2 reads the values written by ALL workers).
     * pthread_barrier_wait blocks until N threads have called it,
     * then releases all of them. */
    int rc = pthread_barrier_wait(ctx->barrier);
    /* On exactly one thread, pthread_barrier_wait returns
     * PTHREAD_BARRIER_SERIAL_THREAD. On all others, returns 0.
     * This can be used to elect a "leader" thread for one-shot work. */
    if (rc == PTHREAD_BARRIER_SERIAL_THREAD) {
        /* Leader-only work: e.g. update the orbit_phase for the next
         * frame, or copy the buffer to the GPU staging area. */
    }
    /* Phase 2: each worker reads ALL primitives (now safe because
     * the barrier guaranteed Phase 1 writes are visible). */
    /* ... read transforms_x[i] for all i ... */
    return NULL;
}

/* Launch N workers on a fork-join task. */
void parallel_preprocess(float *tx, float *ty, float *tz,
                         size_t n_prims, float orbit_phase,
                         size_t n_workers) {
    pthread_t threads[64];
    WorkerCtx ctxs[64];
    pthread_barrier_t barrier;
    /* Initialize barrier for n_workers + 1 (the main thread also waits). */
    pthread_barrier_init(&barrier, NULL, n_workers + 1);
    for (size_t i = 0; i < n_workers; i++) {
        ctxs[i] = (WorkerCtx){
            .transforms_x = tx,
            .transforms_y = ty,
            .transforms_z = tz,
            .n_prims = n_prims,
            .orbit_phase = orbit_phase,
            .worker_id = i,
            .n_workers = n_workers,
            .barrier = &barrier,
        };
        pthread_create(&threads[i], NULL, worker_phase1, &ctxs[i]);
    }
    /* Main thread also hits the barrier — this guarantees we don't
     * proceed to GPU upload until all workers have finished Phase 1. */
    pthread_barrier_wait(&barrier);
    /* Join all workers (they will have exited after Phase 2). */
    for (size_t i = 0; i < n_workers; i++) {
        pthread_join(threads[i], NULL);
    }
    pthread_barrier_destroy(&barrier);
}
