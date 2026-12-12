# desktop/CMakeLists.txt — the OpenPreamp desktop host on iPlug2 (story 7-10; replaces the JUCE host).
#
# The SAME native-preamp engine as the Bela, on a PC's audio device, with the nexus-bridge child and
# the web UI. iPlug2 (zlib) supplies the app shell, the WebView, SWELL and the packaging pipeline; the
# engine opens its own RtAudio stream (D1). macOS + Windows only in v1 (iPlug2's APP has no Linux).
#
#   git submodule update --init desktop/iplug2
#   cmake -S desktop -B desktop/build -DCMAKE_BUILD_TYPE=Release [-DNEXUS_BRIDGE_BINARY=… -DNEXUS_SPA_DIST=…]
#   cmake --build desktop/build && ctest --test-dir desktop/build --output-on-failure
#
# This build is entirely separate from the Bela on-device `make` and the aarch64 cross-build: the
# Bela project globs native-preamp/*.cpp, so a second main() under native-preamp/ would break it.

cmake_minimum_required(VERSION 3.22)
project(OpenPreamp VERSION 0.1.1 LANGUAGES C CXX)

# ONE version, five copies (review 2026-10-28): config.h (PLUG_VERSION_STR + PLUG_VERSION_HEX, the
# Windows installer's name and the About box), this project(), the Info.plist (the .pkg's name) and
# main.rc (the exe's file properties). CI compared only config.h with the tag, so a v0.2.0 tag with a
# stale plist would have shipped OpenPreamp-0.1.0.pkg. They are checked here, at every configure.
function(openpreamp_check_version what got)
    if(NOT "${got}" STREQUAL "${PROJECT_VERSION}")
        message(FATAL_ERROR "OpenPreamp: ${what} says '${got}' but project() says '${PROJECT_VERSION}' — update every copy (config.h, CMakeLists.txt, resources/OpenPreamp-macOS-Info.plist, resources/main.rc)")
    endif()
endfunction()
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/config.h" _op_ver REGEX "^#define PLUG_VERSION_STR")
string(REGEX REPLACE ".*\"([^\"]*)\".*" "\\1" _op_ver "${_op_ver}")
openpreamp_check_version("config.h PLUG_VERSION_STR" "${_op_ver}")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/config.h" _op_hex REGEX "^#define PLUG_VERSION_HEX")
string(REGEX REPLACE ".*0x([0-9A-Fa-f]+).*" "\\1" _op_hex "${_op_hex}")
math(EXPR _op_want_hex "(${PROJECT_VERSION_MAJOR} << 16) | (${PROJECT_VERSION_MINOR} << 8) | ${PROJECT_VERSION_PATCH}" OUTPUT_FORMAT HEXADECIMAL)
math(EXPR _op_got_hex "0x${_op_hex}" OUTPUT_FORMAT HEXADECIMAL)
if(NOT _op_got_hex STREQUAL _op_want_hex)
    message(FATAL_ERROR "OpenPreamp: config.h PLUG_VERSION_HEX is ${_op_got_hex}, expected ${_op_want_hex} for ${PROJECT_VERSION}")
endif()
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/resources/OpenPreamp-macOS-Info.plist" _op_plist)
foreach(key CFBundleShortVersionString CFBundleVersion)
    string(REGEX MATCH "<key>${key}</key>[ \t\r\n]*<string>([^<]*)</string>" _op_m "${_op_plist}")
    openpreamp_check_version("Info.plist ${key}" "${CMAKE_MATCH_1}")
endforeach()
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/resources/main.rc" _op_rc)
foreach(key FILEVERSION PRODUCTVERSION)
    string(REGEX MATCH "${key} +([0-9]+),([0-9]+),([0-9]+),([0-9]+)" _op_m "${_op_rc}")
    openpreamp_check_version("main.rc ${key}" "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
endforeach()
foreach(key FileVersion ProductVersion)
    string(REGEX MATCH "VALUE \"${key}\", *\"([^\"]*)\"" _op_m "${_op_rc}")
    openpreamp_check_version("main.rc ${key}" "${CMAKE_MATCH_1}")
endforeach()
foreach(v _op_ver _op_hex _op_want_hex _op_got_hex _op_plist _op_rc _op_m)
    unset(${v})
endforeach()

if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# iPlug2.cmake overwrites CMAKE_CXX_STANDARD with IPLUG2_CXX_STANDARD (default 17). MeterShm needs
# std::atomic_ref on MSVC: fix it to 20 BEFORE the include, or the whole project silently drops to 17.
set(IPLUG2_CXX_STANDARD 20)

option(OPENPREAMP_ASIO        "Windows: compile the Steinberg ASIO SDK into the app (story 7-10 D8: ON only once Steinberg has countersigned the licence agreement)" OFF)
option(OPENPREAMP_BUILD_TESTS "Build the desktop test fixtures and the audio probe" ON)

# macOS target + architectures, with FORCE — not decorative: iPlug2.cmake sets these only
# `if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)`, CMake always creates the cache entries on Apple (empty), and a
# `set(... CACHE)` without FORCE does not overwrite an existing entry. Without it the compiler falls
# back to the machine's SDK: arm64-only binaries demanding the current macOS (dpx-njd, 2026-10).
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "macOS minimum (story 7-10 D5)" FORCE)
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "universal binary" FORCE)

set(IPLUG2_DIR ${CMAKE_CURRENT_SOURCE_DIR}/iplug2 CACHE PATH "iPlug2 root (git submodule @ d54f690)")
if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
    message(FATAL_ERROR "iPlug2 submodule missing. Run:  git submodule update --init desktop/iplug2")
endif()

# iPlug2 RETOUCHES. The submodule points at the official repo, where nothing can be pushed: a commit
# inside it would exist on one machine only. The patches live in patches/iplug2/ and are applied at
# every configure. Idempotent: a patch already applied (--reverse --check passes) is left alone. A
# patch that no longer applies STOPS the configure — an iPlug2 update touched the area; redo it by
# hand rather than ship without. (Recipe from dpx-njd.)
file(GLOB OPENPREAMP_IPLUG2_PATCHES ${CMAKE_CURRENT_SOURCE_DIR}/patches/iplug2/*.patch)
list(SORT OPENPREAMP_IPLUG2_PATCHES)
foreach(patch IN LISTS OPENPREAMP_IPLUG2_PATCHES)
    execute_process(COMMAND git -C ${IPLUG2_DIR} apply --reverse --check ${patch}
                    RESULT_VARIABLE already OUTPUT_QUIET ERROR_QUIET)
    if(already EQUAL 0)
        continue()
    endif()
    execute_process(COMMAND git -C ${IPLUG2_DIR} apply ${patch}
                    RESULT_VARIABLE failed ERROR_VARIABLE why)
    if(failed)
        message(FATAL_ERROR "OpenPreamp: ${patch} no longer applies to iPlug2:\n${why}")
    endif()
    message(STATUS "OpenPreamp: iPlug2 patch applied: ${patch}")
endforeach()

# D8: the ASIO SDK stays out of the Windows build until the Steinberg agreement is countersigned.
# Consumed by the patched Scripts/cmake/APP.cmake (patch 0007).
if(WIN32 AND NOT OPENPREAMP_ASIO)
    set(IPLUG2_APP_DISABLE_ASIO ON)
endif()

include(${IPLUG2_DIR}/iPlug2.cmake)
find_package(iPlug2 REQUIRED)
message(STATUS "OpenPreamp: CMAKE_CXX_STANDARD after iPlug2 = ${CMAKE_CXX_STANDARD}")

# MSVC decodes sources as the system ANSI code page unless told otherwise; the UI strings here are
# UTF-8 literals. Also /MT is forced by iPlug2 — the bridge is a separate exe, nothing to match.
add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

# Debug symbols ship with every release (dSYM / pdb zipped by CI): a crash report is useless without
# the symbols of the EXACT binary, and they cannot be regenerated later. -g and /Z7 do not change the
# generated code; /DEBUG silently drops /OPT:REF /OPT:ICF, so they are put back. Pdb files go to
# build/symbols/, never beside the shipped binaries. (dpx-njd.)
if(APPLE)
    add_compile_options($<$<CONFIG:Release>:-g>)
elseif(MSVC)
    add_compile_options($<$<CONFIG:Release>:/Z7>)
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
    set(CMAKE_PDB_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/symbols)
endif()

# The standalone needs a main nib: NSApplicationMain loads NSMainNibFile, which instantiates the
# SWELLAppController → applicationDidFinishLaunching → SWELLAPP_LOADED → CreateDialog(IDD_DIALOG_MAIN).
# Without it the app starts WITHOUT A WINDOW, in silence (dpx-njd, half a day lost). Compiling the .xib
# needs ibtool = FULL Xcode; APP.cmake only tests `if(EXISTS <xib>)` at a fixed path. The canonical
# source lives outside that path and is copied in only when ibtool answers — and without ibtool the
# configure FAILS rather than warn (story 7-10 Dev Notes: the silence is banned).
if(APPLE)
    set(OPENPREAMP_XIB_SRC ${CMAKE_CURRENT_SOURCE_DIR}/resources/mainmenu/OpenPreamp-macOS-MainMenu.xib)
    set(OPENPREAMP_XIB_DST ${CMAKE_CURRENT_SOURCE_DIR}/resources/OpenPreamp-macOS-MainMenu.xib)
    execute_process(COMMAND xcrun --find ibtool OUTPUT_QUIET ERROR_QUIET RESULT_VARIABLE OPENPREAMP_NO_IBTOOL)
    if(OPENPREAMP_NO_IBTOOL)
        file(REMOVE ${OPENPREAMP_XIB_DST})
        message(FATAL_ERROR
            "ibtool not found (full Xcode required; the Command Line Tools are not enough). Without it "
            "the main nib is not built and OpenPreamp.app would start WITHOUT A WINDOW. Install Xcode, "
            "then: sudo xcode-select -s /Applications/Xcode.app, and reconfigure.")
    endif()
    configure_file(${OPENPREAMP_XIB_SRC} ${OPENPREAMP_XIB_DST} COPYONLY)
endif()

# ── The engine, compiled from the SAME non-Bela source set as the host tests ─────────────────────
# (tools/crossbuild/build-tests.sh): header-only InputCore.h + the four real TUs. render.cpp (the
# Bela host) and tests/ are deliberately EXCLUDED — src/EngineHost.cpp is this build's host.
set(NP "${CMAKE_CURRENT_SOURCE_DIR}/../native-preamp")
add_library(openpreamp_engine STATIC
    "${NP}/dsp/freeverb/revmodel.cpp"
    "${NP}/dsp/freeverb/comb.cpp"
    "${NP}/dsp/freeverb/allpass.cpp"
    "${NP}/dsp/sampletower/AudioFile.cpp")
target_include_directories(openpreamp_engine PUBLIC
    "${NP}" "${NP}/dsp/freeverb" "${NP}/dsp/sampletower")
set_target_properties(openpreamp_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(WIN32)
    target_link_libraries(openpreamp_engine PUBLIC ws2_32)   # ControlServer.h (Winsock)
endif()

# ── The host side that knows nothing about IGraphics ──────────────────────────────────────────────
# Kept in its own library and its own translation units: on Windows, ControlServer.h / MeterShm.hpp
# define NOGDI/NOMINMAX before <windows.h>, while IGraphics needs GDI. EngineHost.h is a pimpl so
# OpenPreampApp.cpp never includes the engine.
add_library(openpreamp_host STATIC
    src/Settings.cpp
    src/Log.cpp
    src/Net.cpp
    src/BridgeSupervisor.cpp        # story 7.4: spawn + supervise the nexus-bridge child (+ D3 pidfile)
    src/AudioEngineHost.cpp         # story 7-10 D1: the RtAudio stream OpenPreamp owns
    src/EngineHost.cpp              # engine + ControlServer + patchbay + routing + capture
    "${IPLUG2_DIR}/WDL/resample.cpp")   # WDL_Resampler for the macOS capture (harmless elsewhere)
target_include_directories(openpreamp_host PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${IPLUG2_DIR}/WDL"
    "${IPLUG2_DIR}/Dependencies/IPlug/RTAudio")   # RtAudio.h only; RtAudio.cpp is compiled by the APP target
target_link_libraries(openpreamp_host PUBLIC openpreamp_engine)
set_target_properties(openpreamp_host PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Story 7.8 — system-audio loopback capture backend (platform-specific; neither OS exposes it through
# a device abstraction).
if(WIN32)
    target_sources(openpreamp_host PRIVATE src/SystemAudioCapture_win.cpp)
    # ole32/uuid: COM + GUIDs; avrt: Pro-Audio scheduling; mmdevapi: ActivateAudioInterfaceAsync;
    # iphlpapi: GetAdaptersAddresses (Net.cpp); shell32: ShellExecuteW (Platform_win.cpp).
    target_link_libraries(openpreamp_host PUBLIC ole32 uuid avrt mmdevapi iphlpapi shell32)
elseif(APPLE)
    target_sources(openpreamp_host PRIVATE src/SystemAudioCapture_mac.mm)
    set_source_files_properties(src/SystemAudioCapture_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(openpreamp_host PUBLIC
        "-framework CoreAudio" "-framework AudioToolbox" "-framework Foundation")
else()
    target_sources(openpreamp_host PRIVATE src/SystemAudioCapture_stub.cpp)
endif()

# ── The app: iPlug2 APP target ────────────────────────────────────────────────────────────────────
# Include paths for our sources go through an INTERFACE lib and the LINK parameter. There is NO
# target named "OpenPreamp": iplug_add_plugin creates one PER FORMAT — OpenPreamp-app.
add_library(openpreamp_includes INTERFACE)
target_include_directories(openpreamp_includes INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# SAMPLE_TYPE_FLOAT is a TARGET define, never in config.h (ODR: IPlugProcessor.cpp is compiled
# separately and never includes config.h — a define seen on one side only gives two incompatible
# definitions of the same class and a silent plug-in). OPENPREAMP_EXTERNAL_AUDIO arms patch 0007
# (SetNoIO in the APP host). __WINDOWS_WASAPI__ adds the WASAPI backend to the RtAudio compiled by
# the APP target (stock APP.cmake compiles DS + MM only; WASAPI is what gives multichannel on 10/11).
set(OPENPREAMP_DEFINES SAMPLE_TYPE_FLOAT OPENPREAMP_EXTERNAL_AUDIO)
if(WIN32)
    list(APPEND OPENPREAMP_DEFINES __WINDOWS_WASAPI__)
    if(OPENPREAMP_ASIO)
        list(APPEND OPENPREAMP_DEFINES OPENPREAMP_ASIO_ENABLED=1)   # the About box carries Steinberg's notice (D8 §3)
    endif()
endif()

# Story 7-11 (docs/superpowers/specs/2026-12-01-desktop-single-window-webview-design.md): the window IS
# the web app (WKWebView / WebView2). The IGraphics launcher was removed with step 6. OPENPREAMP_WEBVIEW
# stays defined: iPlug2 patch 0009 (the page owns its keys and viewport) is keyed on it.
list(APPEND OPENPREAMP_DEFINES OPENPREAMP_WEBVIEW)

iplug_add_plugin(OpenPreamp
    FORMATS APP
    UI WEBVIEW
    DEFINES ${OPENPREAMP_DEFINES}
    LINK openpreamp_includes openpreamp_host
    SOURCES
        src/OpenPreampApp.cpp
        src/OpenPreampApp.h
        src/AppHooks.h
        src/AppHooks.cpp                # patch 0008's hooks: what closing / quitting do
        $<$<PLATFORM_ID:Darwin>:src/Platform_mac.mm>
        $<$<PLATFORM_ID:Windows>:src/Platform_win.cpp>)
if(APPLE)
    set_source_files_properties(src/Platform_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
# The pdb takes the TARGET's name (OpenPreamp-app.pdb), not the exe's: that is what
# desktop-windows.yml zips from build/symbols/ (dpx-njd; missed in the port, run 40625028208).
if(MSVC)
    set_target_properties(OpenPreamp-app PROPERTIES PDB_NAME OpenPreamp-app)
endif()

# ── Story 7.7: stage the bridge binary + SPA into the resolver's bundled layout ───────────────────
# The app resolves the bridge + SPA `dist/` beside the exe on Windows and inside the bundle at
# Contents/Resources on macOS (OpenPreampApp::bundledResourceDir, story 7-10 D10). This build does NOT
# build the Rust bridge or the SPA — CI provides them as cache variables; unset = the plain dev build.
#   -DNEXUS_BRIDGE_BINARY=/abs/path/nexus-bridge[.exe]   (cargo build --release in webapp/backend)
#   -DNEXUS_SPA_DIST=/abs/path/webapp/frontend/dist       (npm run build in webapp/frontend)
set(NEXUS_BRIDGE_BINARY "" CACHE FILEPATH "Prebuilt host nexus-bridge binary to bundle")
set(NEXUS_SPA_DIST       "" CACHE PATH     "Prebuilt SPA dist/ directory to bundle")
if(APPLE)
    set(OP_BUNDLED_DIR "$<TARGET_BUNDLE_CONTENT_DIR:OpenPreamp-app>/Resources")
else()
    set(OP_BUNDLED_DIR "$<TARGET_FILE_DIR:OpenPreamp-app>")
endif()
if(NEXUS_BRIDGE_BINARY)
    add_custom_command(TARGET OpenPreamp-app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${OP_BUNDLED_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${NEXUS_BRIDGE_BINARY}" "${OP_BUNDLED_DIR}/"
        COMMENT "staging nexus-bridge into the bundled layout" VERBATIM)
endif()
if(NEXUS_SPA_DIST)
    add_custom_command(TARGET OpenPreamp-app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${OP_BUNDLED_DIR}/dist"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${NEXUS_SPA_DIST}" "${OP_BUNDLED_DIR}/dist"
        COMMENT "staging SPA dist/ into the bundled layout" VERBATIM)
endif()

# ── Self-update: Sparkle 2 (macOS) / WinSparkle (Windows), src/Updater.h ──────────────────────────
# OFF by default: dev builds stay offline and the stub answers "no updater". CI release builds turn it on
# with the repo variable OPENPREAMP_UPDATE_PUBKEY (the public half of the key desktop/scripts/appcast.py
# signs with). The libraries are fetched as their official binary releases, pinned by SHA-256.
option(OPENPREAMP_UPDATER "Compile the self-update in (downloads Sparkle / WinSparkle at configure)" OFF)
set(OPENPREAMP_UPDATE_PUBKEY "" CACHE STRING "Ed25519 public key (base64) the updates are signed with")
set(OPENPREAMP_UPDATE_FEED_BASE "https://github.com/LeoFabre/OpenPreamp/releases/latest/download"
    CACHE STRING "Where appcast-macos.xml / appcast-windows.xml are served")
if(OPENPREAMP_UPDATER AND (APPLE OR WIN32))
    if(NOT OPENPREAMP_UPDATE_PUBKEY MATCHES "^[A-Za-z0-9+/]+=*$")
        message(FATAL_ERROR "OPENPREAMP_UPDATER=ON needs -DOPENPREAMP_UPDATE_PUBKEY=<base64 Ed25519 public key>")
    endif()
    include(FetchContent)
    if(APPLE)
        FetchContent_Declare(sparkle
            URL https://github.com/sparkle-project/Sparkle/releases/download/2.10.1/Sparkle-2.10.1.tar.xz
            URL_HASH SHA256=1a856d2a9edb8e628de88121d7be04cf0e2167f8641650b78fca00b14244cf27)
        FetchContent_MakeAvailable(sparkle)
        target_sources(OpenPreamp-app PRIVATE src/Updater_mac.mm)
        set_source_files_properties(src/Updater_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-F${sparkle_SOURCE_DIR}")
        target_link_options(OpenPreamp-app PRIVATE "-F${sparkle_SOURCE_DIR}" "-Wl,-rpath,@executable_path/../Frameworks")
        target_link_libraries(OpenPreamp-app PRIVATE "-framework Sparkle")
        set(op_contents "$<TARGET_BUNDLE_CONTENT_DIR:OpenPreamp-app>")
        # ditto, not copy_directory: a framework is made of symlinks, and a copy that follows them breaks it.
        add_custom_command(TARGET OpenPreamp-app POST_BUILD
            COMMAND rm -rf "${op_contents}/Frameworks/Sparkle.framework"
            COMMAND ditto "${sparkle_SOURCE_DIR}/Sparkle.framework" "${op_contents}/Frameworks/Sparkle.framework"
            COMMAND plutil -replace SUFeedURL -string "${OPENPREAMP_UPDATE_FEED_BASE}/appcast-macos.xml" "${op_contents}/Info.plist"
            COMMAND plutil -replace SUPublicEDKey -string "${OPENPREAMP_UPDATE_PUBKEY}" "${op_contents}/Info.plist"
            COMMENT "embedding Sparkle.framework + feed and key" VERBATIM)
    else()
        FetchContent_Declare(winsparkle
            URL https://github.com/vslavik/winsparkle/releases/download/v0.9.4/WinSparkle-0.9.4.zip
            URL_HASH SHA256=6037df37fc263bd1650a1c4949681a9d40ffe991d01f35892a406cb5d103c976)
        FetchContent_MakeAvailable(winsparkle)
        set(ws "${winsparkle_SOURCE_DIR}/WinSparkle-0.9.4")   # the zip also holds __MACOSX/, so its top folder is not stripped
        target_sources(OpenPreamp-app PRIVATE src/Updater_win.cpp)
        target_include_directories(OpenPreamp-app PRIVATE "${ws}/include")
        target_link_libraries(OpenPreamp-app PRIVATE "${ws}/x64/Release/WinSparkle.lib")
        target_compile_definitions(OpenPreamp-app PRIVATE
            "OPENPREAMP_UPDATE_FEED=\"${OPENPREAMP_UPDATE_FEED_BASE}/appcast-windows.xml\""
            "OPENPREAMP_UPDATE_PUBKEY=\"${OPENPREAMP_UPDATE_PUBKEY}\""
            "OPENPREAMP_VERSION=\"${PROJECT_VERSION}\"")
        add_custom_command(TARGET OpenPreamp-app POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ws}/x64/Release/WinSparkle.dll"
                    "$<TARGET_FILE_DIR:OpenPreamp-app>/"
            COMMENT "staging WinSparkle.dll beside the exe" VERBATIM)
    endif()
    message(STATUS "OpenPreamp: self-update ON, feed ${OPENPREAMP_UPDATE_FEED_BASE}")
else()
    target_sources(OpenPreamp-app PRIVATE src/Updater_stub.cpp)
endif()

# ── macOS dev signature ────────────────────────────────────────────────────────────────────────────
# The linker's ad-hoc signature is the hash of the binary, new at every build: macOS takes each build
# for a new app, forgets its system-audio permission and asks again (and keeps asking while a tap waits
# on it, e.g. at every wake). A stable identity keeps the permission across builds. Default: the first
# "Apple Development" certificate in the keychain; none = ad-hoc as before. Runs after the staging above
# (POST_BUILD commands run in order). The release .pkg re-signs everything (scripts/macos-pkg).
if(APPLE)
    set(OPENPREAMP_SIGN_IDENTITY "" CACHE STRING "macOS: codesign identity for dev builds (empty = first Apple Development certificate)")
    set(op_sign_id "${OPENPREAMP_SIGN_IDENTITY}")
    if(NOT op_sign_id)
        execute_process(COMMAND security find-identity -v -p codesigning
                        OUTPUT_VARIABLE op_ids ERROR_QUIET)
        string(REGEX MATCH "([0-9A-F]+) \"Apple Development: " op_match "${op_ids}")
        set(op_sign_id "${CMAKE_MATCH_1}")
    endif()
    if(op_sign_id)
        message(STATUS "OpenPreamp: dev builds signed with identity ${op_sign_id}")
        set(op_app "$<TARGET_BUNDLE_DIR:OpenPreamp-app>")
        if(NEXUS_BRIDGE_BINARY)
            add_custom_command(TARGET OpenPreamp-app POST_BUILD
                COMMAND codesign --force --timestamp=none -s "${op_sign_id}" "${OP_BUNDLED_DIR}/nexus-bridge"
                VERBATIM)
        endif()
        add_custom_command(TARGET OpenPreamp-app POST_BUILD
            COMMAND codesign --force --timestamp=none -s "${op_sign_id}"
                    --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/resources/OpenPreamp.entitlements" "${op_app}"
            COMMENT "signing OpenPreamp.app (dev identity)" VERBATIM)
    else()
        message(STATUS "OpenPreamp: no Apple Development certificate, ad-hoc signature (macOS re-asks audio permissions after each build)")
    endif()
endif()

# ── Tests (story 7.4 review D1 lifecycle regressions; dpx-njd style: no framework, main() != 0) ──
if(OPENPREAMP_BUILD_TESTS)
    enable_testing()

    add_executable(nexus_fake_bridge tests/FakeBridge.cpp)
    set_target_properties(nexus_fake_bridge PROPERTIES OUTPUT_NAME "nexus-fake-bridge")
    if(WIN32)
        target_link_libraries(nexus_fake_bridge PRIVATE ws2_32)
    endif()

    add_executable(nexus_bridge_orphan_host tests/BridgeOrphanHost.cpp)
    set_target_properties(nexus_bridge_orphan_host PROPERTIES OUTPUT_NAME "nexus-bridge-orphan-host")
    target_link_libraries(nexus_bridge_orphan_host PRIVATE openpreamp_host)

    add_executable(bridge_supervisor_test tests/BridgeSupervisorTest.cpp)
    target_link_libraries(bridge_supervisor_test PRIVATE openpreamp_host)
    target_compile_definitions(bridge_supervisor_test PRIVATE
        NEXUS_FAKE_BRIDGE_PATH="$<TARGET_FILE:nexus_fake_bridge>"
        NEXUS_ORPHAN_HOST_PATH="$<TARGET_FILE:nexus_bridge_orphan_host>")
    add_dependencies(bridge_supervisor_test nexus_fake_bridge nexus_bridge_orphan_host)
    add_test(NAME bridge_supervisor_test COMMAND bridge_supervisor_test)

    # Story 7-11 D5: the web app <-> host message contract (header-only, no iPlug2).
    add_executable(host_bridge_test tests/HostBridgeTest.cpp)
    target_link_libraries(host_bridge_test PRIVATE openpreamp_host)
    add_test(NAME host_bridge_test COMMAND host_bridge_test)

    # The report tool (story 7.7's Windows pass), NOT registered with add_test: every answer depends
    # on the machine's sound cards. It compiles its own RtAudio (the APP target has its own copy).
    add_executable(nexus_desktop_audio_probe tests/DesktopAudioProbe.cpp
        "${IPLUG2_DIR}/Dependencies/IPlug/RTAudio/RtAudio.cpp")
    set_target_properties(nexus_desktop_audio_probe PROPERTIES OUTPUT_NAME "nexus-desktop-audio-probe")
    target_include_directories(nexus_desktop_audio_probe PRIVATE "${IPLUG2_DIR}/Dependencies/IPlug/RTAudio/include")
    target_link_libraries(nexus_desktop_audio_probe PRIVATE openpreamp_host)
    if(APPLE)
        target_compile_definitions(nexus_desktop_audio_probe PRIVATE __MACOSX_CORE__)
        target_link_libraries(nexus_desktop_audio_probe PRIVATE "-framework CoreAudio" "-framework CoreFoundation")
    elseif(WIN32)
        target_compile_definitions(nexus_desktop_audio_probe PRIVATE __WINDOWS_WASAPI__ __WINDOWS_DS__)
        target_link_libraries(nexus_desktop_audio_probe PRIVATE dsound winmm)
    endif()
endif()
