# tools/regression/win-tests/CMakeLists.txt — Story 7.4, Task 8.
#
# Builds the native C++ regression tests that must run on a DESKTOP OS (Windows/macOS), which the
# aarch64/qemu crossbuild (tools/crossbuild/build-tests.sh) cannot exercise. Today that is the
# ControlServer loopback round-trip, whose Winsock path only becomes real when built + run on
# Windows (story 7.4). Mirrors the desktop app's engine source set (header-only InputCore.h + the
# four real TUs; render.cpp and tests/ excluded).
#
#   cmake -S tools/regression/win-tests -B tools/regression/win-tests/build -DCMAKE_BUILD_TYPE=Release
#   cmake --build tools/regression/win-tests/build --config Release
#   ./tools/regression/win-tests/build/Release/native_control_server_test(.exe)

cmake_minimum_required(VERSION 3.22)
project(NexusWinTests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NP "${CMAKE_CURRENT_SOURCE_DIR}/../../../native-preamp")
set(REG "${CMAKE_CURRENT_SOURCE_DIR}/..")

function(add_native_test name)
    add_executable(${name}
        "${REG}/${name}.cpp"
        "${NP}/dsp/freeverb/revmodel.cpp"
        "${NP}/dsp/freeverb/comb.cpp"
        "${NP}/dsp/freeverb/allpass.cpp"
        "${NP}/dsp/sampletower/AudioFile.cpp")
    target_include_directories(${name} PRIVATE
        "${NP}" "${NP}/dsp/freeverb" "${NP}/dsp/sampletower")
    if(WIN32)
        target_link_libraries(${name} PRIVATE ws2_32)   # Winsock (ControlServer nxsock shim)
    endif()
endfunction()

add_native_test(native_control_server_test)
