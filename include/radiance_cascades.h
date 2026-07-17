#ifndef RADIANCE_CASCADES_H
#define RADIANCE_CASCADES_H
/* radiance_cascades.h — Cascade SSBO layout and constants (Listing 9.1).
 *
 * Each cascade is a separate SSBO. The C-side mirror struct is for
 * host-side allocation only; the shader reads/writes via the binding
 * indices below. All buffers are std430 to avoid vec3 padding.
 */
#include <stdint.h>

#define RC_CASCADE_COUNT 4
#define RC_PROBE_GRID_X 16
#define RC_PROBE_GRID_Y 8
#define RC_PROBE_GRID_Z 16
#define RC_PROBE_COUNT (RC_PROBE_GRID_X * RC_PROBE_GRID_Y * RC_PROBE_GRID_Z) /* 2048 */
#define RC_PROBE_SPACING 0.5f /* world units between probes */

/* Per-cascade ray count: 32, 16, 8, 4 (finest to coarsest). */
#define RC_RAYS_C3 32
#define RC_RAYS_C2 16
#define RC_RAYS_C1 8
#define RC_RAYS_C0 4

/* Per-cascade ray interval [t_min, t_max]. Note: each coarser
 * cascade's t_min equals the finer cascade's t_max. This continuity
 * is MANDATORY; any gap produces a visible dark ring. Enforced by the
 * constants below — never computed at runtime (11.5). */
#define RC_INTERVAL_C3_MIN 0.0f
#define RC_INTERVAL_C3_MAX 2.0f
#define RC_INTERVAL_C2_MIN 2.0f
#define RC_INTERVAL_C2_MAX 4.0f
#define RC_INTERVAL_C1_MIN 4.0f
#define RC_INTERVAL_C1_MAX 8.0f
#define RC_INTERVAL_C0_MIN 8.0f
#define RC_INTERVAL_C0_MAX 16.0f

/* SSBO binding points. Must match the layout(binding=N) declarations
 * in the shader. */
#define RC_BINDING_CASCADE_C0 2
#define RC_BINDING_CASCADE_C1 3
#define RC_BINDING_CASCADE_C2 4
#define RC_BINDING_CASCADE_C3 5
#define RC_BINDING_PROBE_META 6 /* per-probe position + normal */

/* Per-probe metadata: position (vec3) + normal (vec3) + validity (float).
 * Stored as a separate SSBO so the merge pass can read probe positions
 * without pulling in the radiance streams. */
typedef struct {
    float pos_x[RC_PROBE_COUNT];
    float pos_y[RC_PROBE_COUNT];
    float pos_z[RC_PROBE_COUNT];
    float nrm_x[RC_PROBE_COUNT];
    float nrm_y[RC_PROBE_COUNT];
    float nrm_z[RC_PROBE_COUNT];
    float valid[RC_PROBE_COUNT]; /* 1.0 if probe is in empty space */
} ProbeMeta;

/* Per-cascade radiance stream. One struct per cascade; allocated as
 * a single SSBO of (probe_count * rays_per_probe * 4) floats.
 * The 4 floats per ray are: R, G, B, distance-to-hit. */
typedef struct {
    float r[RC_PROBE_COUNT * RC_RAYS_C3];
    float g[RC_PROBE_COUNT * RC_RAYS_C3];
    float b[RC_PROBE_COUNT * RC_RAYS_C3];
    float hit_t[RC_PROBE_COUNT * RC_RAYS_C3];
} CascadeC3;
typedef struct {
    float r[RC_PROBE_COUNT * RC_RAYS_C2];
    float g[RC_PROBE_COUNT * RC_RAYS_C2];
    float b[RC_PROBE_COUNT * RC_RAYS_C2];
    float hit_t[RC_PROBE_COUNT * RC_RAYS_C2];
} CascadeC2;
typedef struct {
    float r[RC_PROBE_COUNT * RC_RAYS_C1];
    float g[RC_PROBE_COUNT * RC_RAYS_C1];
    float b[RC_PROBE_COUNT * RC_RAYS_C1];
    float hit_t[RC_PROBE_COUNT * RC_RAYS_C1];
} CascadeC1;
typedef struct {
    float r[RC_PROBE_COUNT * RC_RAYS_C0];
    float g[RC_PROBE_COUNT * RC_RAYS_C0];
    float b[RC_PROBE_COUNT * RC_RAYS_C0];
    float hit_t[RC_PROBE_COUNT * RC_RAYS_C0];
} CascadeC0;

/* Total per-cascade buffer sizes (bytes). Used by glBufferData. */
#define RC_C3_BYTES (RC_PROBE_COUNT * RC_RAYS_C3 * 4 * sizeof(float))
#define RC_C2_BYTES (RC_PROBE_COUNT * RC_RAYS_C2 * 4 * sizeof(float))
#define RC_C1_BYTES (RC_PROBE_COUNT * RC_RAYS_C1 * 4 * sizeof(float))
#define RC_C0_BYTES (RC_PROBE_COUNT * RC_RAYS_C0 * 4 * sizeof(float))

/* Dispatch dimensions for the probe/merge passes. Each workgroup is 256
 * invocations (local 256x1x1), and the shaders index probes with
 * gl_GlobalInvocationID.x. To span all RC_PROBE_COUNT probes we must let
 * the X index reach RC_PROBE_COUNT, so dispatch (Nx, 1, 1) with
 * Nx = ceil(RC_PROBE_COUNT / 256) = 8.  (Dispatching (1,1,128) is WRONG:
 * with local_size_x=256 that only yields x in [0,256), so 7/8 of the
 * probes would never be touched.) */
#define RC_PROBE_WG_SIZE 256
#define RC_PROBE_WG_X ((RC_PROBE_COUNT + RC_PROBE_WG_SIZE - 1) / RC_PROBE_WG_SIZE)
#define RC_PROBE_WG_Y 1
#define RC_PROBE_WG_Z 1

/* Allocate a zeroed ProbeMeta in 64-byte aligned memory. */
ProbeMeta *rc_probe_meta_create(void);

/* Populate `meta` with probe positions on the RC_PROBE_GRID grid at
 * RC_PROBE_SPACING, with normals sampled from the scene SDF gradient,
 * applying the SDF re-projection defense (11.5): probes whose candidate
 * position evaluates map_scene(p) <= 0 are marched outward along the
 * gradient until the SDF is positive, then flagged valid. Returns the
 * number of valid probes. */
uint32_t rc_place_probes(ProbeMeta *meta);

/* Free a ProbeMeta previously returned by rc_probe_meta_create(). */
void rc_probe_meta_destroy(ProbeMeta *meta);

#endif /* RADIANCE_CASCADES_H */
