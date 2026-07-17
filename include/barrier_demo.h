#ifndef BARRIER_DEMO_H
#define BARRIER_DEMO_H
/* barrier_demo.h — Fork-join parallel pre-processing with
 * pthread_barrier_t (Listing 5.3). See src/barrier_demo.c. */
#include <stddef.h>

/* Launch N workers on a fork-join task that writes orbiting transforms
 * into the per-primitive SoA streams tx/ty/tz (n_prims entries each).
 * Blocks until all workers finish. */
void parallel_preprocess(float *tx, float *ty, float *tz,
                         size_t n_prims, float orbit_phase,
                         size_t n_workers);

#endif /* BARRIER_DEMO_H */
