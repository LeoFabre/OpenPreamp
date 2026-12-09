# Host-side DSP test suite. No Bela, no device, no cross-compiler needed -- the DSP is
# header-only, so this builds and runs anywhere there is a C++17 compiler.
#
#     make -C native-preamp/tests          # build + run
#     make -C native-preamp/tests clean
#
# WHY THIS FILE EXISTS: the suite had no runner. Thirteen tests that nothing invokes are
# decorative -- they rot on the first refactor and the regression ships. This branch has
# already lost one guard exactly that way.
#
# WHY tests/ MUST NOT BE COPIED TO THE DEVICE: Bela's project build globs *.cpp recursively
# under /root/Bela/projects/<name>/ (that is how dsp/freeverb/*.cpp gets compiled without
# render.cpp including it). test_dsp.cpp defines main(), which would collide with Bela's own.
# Deploy individual sources, or exclude tests/ -- never `scp -r native-preamp/`.

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
BIN       = ./test_dsp

.PHONY: test clean
test: $(BIN)
	$(BIN)

$(BIN): test_dsp.cpp ../dsp/Eq13Biquad.hpp ../dsp/MultibandCompressor.hpp ../dsp/MasterEq.h ../dsp/ParametricEq.h ../dsp/NoiseGate.hpp ../dsp/LfoBell.hpp ../Params.h ../InputCore.h
	$(CXX) $(CXXFLAGS) -o $@ $<

clean:
	rm -f $(BIN)
