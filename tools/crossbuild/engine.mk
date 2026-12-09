# tools/crossbuild/engine.mk — cross-compile + link the aarch64 native-preamp engine using the
# pinned Bela flags. Driven from build-engine.sh inside the container (reuses bela-flags.mk, DRY).
# One-shot compile+link: clang compiles render.cpp + the freeverb/sampletower sources and links
# them with the 41 prebuilt Bela core objects (+ WSServer.o) and -lseasocks/-levl.
include tools/crossbuild/bela-flags.mk

CXX := clang++ --target=aarch64-linux-gnu --gcc-toolchain=/usr -fuse-ld=lld
NP  := native-preamp
OUT := tools/crossbuild/out/native-preamp
SRCS     := $(NP)/render.cpp $(addprefix $(NP)/,$(BELA_ENGINE_SRCS))
PROJ_INC := -I$(NP) -I$(NP)/dsp/freeverb -I$(NP)/dsp/sampletower

# The DSP in this project is HEADER-ONLY by design (see CLAUDE.md), so the .cpp list
# above is NOT a sufficient prerequisite set: editing InputCore.h / Params.h / any
# dsp/*.hpp changes the binary but would not retrigger the link, and `build-engine.sh`
# would happily report a green gate for a stale binary. Found by the story-1.3 code
# review (2026-07-19). Wildcard rather than -MMD depfiles: this is a single one-shot
# compile+link with no intermediate .o files to attach depfiles to.
HDRS := $(wildcard $(NP)/*.h $(NP)/*.hpp $(NP)/dsp/*.hpp $(NP)/dsp/*/*.hpp $(NP)/dsp/*/*.h) \
        $(wildcard third_party/dubplex-siren-core/dsp/*.hpp)

.PHONY: engine
engine: $(OUT)

$(OUT): $(SRCS) $(HDRS) $(BELA_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(BELA_CXX_OPT) $(BELA_ARCH) $(BELA_STD) $(BELA_DEFINES) \
	  $(BELA_INCLUDES) $(PROJ_INC) \
	  $(SRCS) $(BELA_CORE_OBJS) \
	  $(BELA_LDFLAGS) $(BELA_LDLIBS) -o $@
	@# Assert aarch64 (ELF e_machine byte at offset 18 == 0xb7). Dash-safe: no printf %x on hex.
	@od -An -tx1 -j18 -N1 $@ | grep -q ' b7' \
	  || { echo "ERROR: $@ is not an aarch64 ELF (e_machine != 0xb7)"; exit 1; }
	@echo "built $@ (aarch64, $$(stat -c%s $@) bytes)"
