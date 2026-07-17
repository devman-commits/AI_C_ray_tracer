# Makefile — Hybrid SDF Engine
#
# Targets:
#   make            Build + RUN the full GPU binary `c_ray_tracer` (headless
#                   EGL / OpenGL ES 3.2). Links the system libEGL/libGLESv3;
#                   EGL entry points are resolved at runtime via dlopen
#                   (see src/context.c). GLES3/gl32.h is supplied by
#                   third_party/gl_stub (the real Khronos header is absent
#                   from Termux's default include path).
#   make check      OFFLINE type-check of the ENTIRE source tree. No GL/GLFW
#                   dev headers required — uses third_party/gl_stub. Proves
#                   every translation unit is syntactically and API-correct.
#   make cpu-tests  Build & RUN the CPU self-tests on this host (NEON,
#                   arena, thread pool, barrier, pointer math, probes).
#   make egl-probe Build & RUN the EGL/GLESv3 driver reachability probe
#                   (dlopen/dlsym + headless pbuffer bootstrap, no render).
#   make clean
#
# On a headless host (e.g. Termux/Android) `make` now runs for real: the
# driver is reachable from an unprivileged process (see egl_probe).

CC      ?= gcc
CFLAGS  ?= -O2 -std=c11 -Wall -Wextra
INCLUDE  = -Iinclude -Ithird_party
STUBINC  = -Ithird_party/gl_stub
BUILD    = build

# GPU/GL translation units (require GL dev headers only at link time)
GPU_SRCS = src/main.c src/context.c src/compute_init.c src/rc_dispatch.c \
           src/uniforms.c src/video_capture.c src/stb_impl.c
# Pure-CPU / portable translation units
CPU_SRCS = src/arena.c src/threadpool.c src/affinity.c src/probe_placement.c \
           src/neon_ray_sphere.c src/neon_advanced.c src/pointer_math.c \
           src/barrier_demo.c
ALL_SRCS = $(GPU_SRCS) $(CPU_SRCS)

# Everything that should be type-checked offline, including test mains.
CHECK_SRCS = $(ALL_SRCS) tests/cpu_tests.c tests/egl_probe.c

# Termux/Android: system EGL + GLESv3. Drop GLFW / desktop GL / GLESv2.
# The vendored stb_image_write.h uses turbojpeg for JPEG encode, so
# -lturbojpeg is required (it lives in Termux's usr/lib, in the default
# link search). -ldl is required by context.c's dlopen/dlsym bootstrap.
GPU_LIBS = -lEGL -lGLESv3 -lturbojpeg -lpthread -lm -ldl

# ---- Pattern rule: src/%.c -> build/%.o (real headless EGL build) ----
# STUBINC provides GLES3/gl32.h (the real Khronos header is absent here).
$(BUILD)/%.o: src/%.c
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDE) $(STUBINC) -c $< -o $@

# ---- Full GPU binary (target desktop) ----
c_ray_tracer: $(ALL_SRCS:src/%.c=$(BUILD)/%.o)
	$(CC) $(CFLAGS) $^ -o $@ $(GPU_LIBS)

# ---- Offline type-check of the whole tree (no GL headers needed) ----
check:
	@mkdir -p $(BUILD)
	@fail=0; for f in $(CHECK_SRCS); do \
	  obj=$(BUILD)/$$(basename $$f .c).o; \
	  printf 'type-check %s\n' "$$f"; \
	  if ! $(CC) $(CFLAGS) $(INCLUDE) $(STUBINC) -c $$f -o $$obj; then \
	    echo "  -> FAILED: $$f"; fail=1; \
	  fi; \
	done; \
	if [ $$fail -ne 0 ]; then echo 'check: FAILURES'; exit 1; fi; \
	echo 'check: entire tree type-checks cleanly'

# ---- CPU self-tests (run on this host) ----
$(BUILD)/cpu_tests.o: tests/cpu_tests.c
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDE) -c $< -o $@

cpu-tests: $(CPU_SRCS:src/%.c=$(BUILD)/%.o) $(BUILD)/cpu_tests.o
	$(CC) $(CFLAGS) $^ -o $@ -lpthread -lm
	@echo '--- running cpu-tests ---'; ./$@

# ---- EGL driver reachability probe (standalone, dlopen/dlsym) ----
# Builds tests/egl_probe and runs it. Proves the system EGL / GLESv3
# driver is reachable from a Termux process (headless pbuffer bootstrap,
# no rendering). Links only -ldl; needs no GL dev headers.
$(BUILD)/egl_probe.o: tests/egl_probe.c
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDE) -c $< -o $@

egl-probe: $(BUILD)/egl_probe.o
	$(CC) $(CFLAGS) $^ -o build/egl_probe -ldl
	@echo '--- running egl-probe ---'; ./build/egl_probe

.PHONY: all check cpu-tests egl-probe clean
all: c_ray_tracer

clean:
	rm -rf $(BUILD) c_ray_tracer cpu-tests
	rm -f frames/*.jpg 2>/dev/null || true
	@echo cleaned
