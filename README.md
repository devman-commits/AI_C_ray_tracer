# Hybrid SDF Engine

A Cornell-box SDF ray marcher with **Cook-Torrance PBR** shading and
**Radiance Cascades** global illumination, implemented as a layered C engine
that drives OpenGL ES 3.2 compute shaders on the GPU and a portable
POSIX/pthread + ARM NEON stack on the CPU.

The design follows a 10-week hybrid SDF engine syllabus (PDF not bundled in this
repo).
Each layer is a self-contained translation unit with a clean header, so the
CPU half can be built and tested on a headless host (Termux/Android) while the
GPU half links against a real desktop GL stack.

## Architecture

```
L0  orchestrator   src/main.c            frame loop, arg parsing, cleanup
L1  scene SoA      src/arena.c src/scene.h   bump allocator + spheres SoA
L2  worker pool    src/threadpool.c src/affinity.c src/barrier_demo.c
L3  NEON math      src/neon_ray_sphere.c src/neon_advanced.c src/pointer_math.c
L4  GL context     src/context.c
L5  compute init   src/compute_init.c src/uniforms.c
L6  compute shaders shaders/*.comp        probe raymarch + 3 cascade merges + compose
L7  PBO + video    src/video_capture.c src/stb_impl.c  third_party/stb_image_write.h
Ch.09 Radiance Cascades  src/probe_placement.c  include/radiance_cascades.h
```

### CPU layers (portable, run anywhere)
- **L1** — `arena_create`/`arena_alloc`/`arena_reset` 64-byte-aligned bump
  allocator; scene stored as Structure-of-Arrays (`SceneSpheres`).
- **L2** — `tp_create`/`tp_dispatch_batch` pthread fork-join pool with core
  affinity (`pin_thread_to_core`); `parallel_preprocess` demonstrates a
  `pthread_barrier_t` fork-join transform.
- **L3** — ARM NEON ray/sphere intersection (`ray_sphere_intersect4`), lane
  select (`select_f32x4` via `vbslq_f32`), horizontal sum (`hsum_f32x4`),
  multi-vector loads, and branchless `abs_f32x4`. Scalar fallback for
  non-NEON targets. `sum_soa_streams` is the pointer-math helper.
- **Ch.09** — `rc_probe_meta_create`/`rc_place_probes` builds the 4-cascade
  probe grid and re-projects probes that land inside geometry back into empty
  space using the SDF (the §11.5 defense), so every probe ends up valid.

### GPU layers (target desktop with GL ES 3.2)
- **L4/L5** — EGL/GLFW context, SSBO + image setup, uniform upload
  (`rc_set_camera`, `rc_set_light`).
- **L6** — five GLSL compute passes: `rc_probe_raymarch` (fills the finest
  cascade C3), `rc_merge_c3_to_c2`, `rc_merge_c2_to_c1`, `rc_merge_c1_to_c0`
  (propagate radiance up the cascade), and `main_with_cascades` (compose the
  final image sampling the GI probes + Cook-Torrance PBR).
- **L7** — double-buffered PBO async readback, JPEG encode via a vendored
  `stb_image_write.h` backed by **libturbojpeg**, and a `popen` pipe to FFmpeg
  for H.264/GIF output.

### Binding map (SSBO / image units)
| Binding | Contents            |
|---------|---------------------|
| 0       | output `image2D`    |
| 1       | Scene spheres       |
| 2       | Cascade C0 (coarsest) |
| 3       | Cascade C1          |
| 4       | Cascade C2          |
| 5       | Cascade C3 (finest) |
| 6       | Probe meta          |

## Directory layout
```
src/            all translation units (L0–L7 + Ch.09)
include/        public headers (+ portable_alloc.h shim)
shaders/        GLSL compute shaders (.comp)
tests/          cpu_tests.c — end-to-end CPU self-tests
third_party/
  gl_stub/      OFFLINE type-check stubs for GLES3/gl32.h and GLFW/glfw3.h
  stb_image_write.h  vendored single-header JPEG writer (libturbojpeg-backed)
```

## Build targets

```bash
make                # full GPU binary `c_ray_tracer` (needs desktop GL dev libs)
make check          # OFFLINE type-check of the ENTIRE tree (no GL headers)
make cpu-tests      # build & RUN the CPU self-tests on this host
make clean
```

- **`make`** links the real binary. It requires OpenGL ES 3.2 + GLFW dev
  headers/libs (the syllabus's dual-boot desktop workspace) and
  `-lGLESv2 -lGL -lGLFW -lEGL -lturbojpeg -lpthread -lm`.
- **`make check`** compiles every `.c` to an object file only (`-c`), using
  `third_party/gl_stub` so GL/GLFW symbol declarations exist without the real
  dev headers. It proves the whole tree is syntactically and API-correct on a
  headless host with no network access.
- **`make cpu-tests`** builds and runs the CPU layers (arena, threadpool,
  affinity, NEON, pointer math, probe placement) and prints `=== ALL PASS ===`.

## Headless / Termux note

On this host (Termux / Android / aarch64) only `check` and `cpu-tests` can
run. The full GPU link (`make`) needs a GL-capable desktop; it is not expected
to link here because GLFW and `GLES3/gl32.h` are absent. The `gl_stub` headers
exist precisely so the entire codebase can still be type-checked offline.

## Running on the target desktop

```bash
make
./c_ray_tracer -w 1280 -h 720 -f 120 -o render.mp4 -r 4
#   -w/-h  resolution        -f  frame count
#   -r     supersample rate  -o  output (mp4/gif)   -d  enable debug overlay
```

The orchestrator (`src/main.c`) parses these flags, builds the scene, places
the GI probes, sets up the SSBOs and output FBO, then runs the per-frame
fork-join CPU pre-pass followed by the 5 compute dispatches and PBO video
handoff.
```

## Final render

The final GPU-composited frame (Cook-Torrance PBR lit by the Radiance Cascades
GI probes):

![Final render](frames/frame_000002.jpg)

The full rendered sequence is also available as `frames/render.mp4`.
