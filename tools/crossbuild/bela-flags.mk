# tools/crossbuild/bela-flags.mk
# Bela's exact engine compile/link flags, captured ONCE from the device on 2026-07-18 via
# `make PROJECT=native-preamp -n` (compile) + a forced `AT=` relink (link). Pinned to the Bela
# version in sysroot.lock. Re-capture only when that Bela version changes.
#
# Device facts (Bela Gem Multi / AM62 PocketBeagle2, aarch64):
#   compiler   = clang++ 15.0.6 (Debian)   -> image uses clang-15 --target=aarch64-linux-gnu
#   opt        = -O3 -g
#   std        = c++14 by default on the device; the engine builds with c++17 since 2026-11-04
#                (dubplex-siren-core needs std::clamp): make PROJECT=... CPPFLAGS=-std=c++17
#   NO libbela.so: the engine statically links 41 prebuilt Bela core objects + WSServer.o
#   runtime deps (ldd): libseasocks + libevl only (+ standard libc/libstdc++/pthread/rt)
#
# Sysroot layout: extract-sysroot.sh mirrors the device's absolute paths under $(BELA_SYSROOT)
#   $(BELA_SYSROOT)/root/Bela/{include,include/legacy,build/pru,build/core/*.o,libraries/WSServer/build/WSServer.o}
#   $(BELA_SYSROOT)/usr/evl/{include,lib/aarch64-linux-gnu/libevl.so.6}
#   $(BELA_SYSROOT)/usr/local/{include/seasocks,lib/libseasocks.so*}

BELA_SYSROOT ?= /opt/bela-sysroot
BELA_ROOT    := $(BELA_SYSROOT)/root/Bela

# ── Compile ────────────────────────────────────────────────────────────────
BELA_CXX_OPT  := -O3 -g
BELA_ARCH     := -mcpu=cortex-a53 -mtune=cortex-a53 -ftree-vectorize -ffast-math
BELA_STD      := -std=c++17

# Firmware-path defines are absolute *device* paths baked as string constants into the binary
# (the engine loads the PRU firmware from these at runtime on the device). Keep them literal.
BELA_DEFINES  := -DNDEBUG -DBELA_USE_POLL -DENABLE_PRU_UIO=0 -DENABLE_PRU_RPROC=1 \
  -DfirmwareBelaRProcMcaspIrq='"/root/Bela/build/pru/pru_rtaudio_irq.out"' \
  -DfirmwareBelaRProcNoMcaspIrq='"/root/Bela/build/pru/pru_rtaudio.out"' \
  -DIS_AM62_PB2 -DIS_AM62 -DBELA_HAS_GPIO -DBELA_HAS_PRU_AND_MCASP \
  "-DBELA_RT_WRAP(call)=call" -DBELA_EVL

# Bela include search order (mirrors the captured -I list, sysroot-relative).
BELA_INCLUDES := -I$(BELA_ROOT)/include/legacy -I$(BELA_ROOT)/include \
  -I$(BELA_ROOT)/build/pru -I$(BELA_ROOT) \
  -I$(BELA_SYSROOT)/usr/evl/include -I$(BELA_SYSROOT)/usr/local/include

# ── Link ───────────────────────────────────────────────────────────────────
# Prebuilt Bela core objects (incl. default_main.o -> main()) + WSServer.o. Globbed so the set
# tracks the extracted sysroot rather than a hardcoded list that would rot. EXCLUDE
# default_libpd_render.o: it's Bela's render STUB (setup/render/cleanup) for the no-project case and
# collides with our render.cpp — the device link excludes it too because the project provides render.
BELA_CORE_OBJS := $(filter-out %/default_libpd_render.o, \
    $(sort $(wildcard $(BELA_ROOT)/build/core/*.o))) \
  $(BELA_ROOT)/libraries/WSServer/build/WSServer.o
BELA_LDFLAGS  := -Wl,--as-needed -no-pie -pthread
BELA_LDLIBS   := -L$(BELA_SYSROOT)/usr/local/lib -lseasocks \
  -L$(BELA_SYSROOT)/usr/evl/lib/aarch64-linux-gnu -levl -lpthread -lrt

# Project sources compiled alongside render.cpp (header-only DSP pulls in the rest).
BELA_ENGINE_SRCS := dsp/freeverb/revmodel.cpp dsp/freeverb/comb.cpp dsp/freeverb/allpass.cpp \
  dsp/sampletower/AudioFile.cpp
