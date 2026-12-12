#pragma once
// desktop/config.h — iPlug2 project configuration for the OpenPreamp desktop host (story 7-10).
//
// SAMPLE_TYPE_FLOAT is deliberately NOT here: it must be a TARGET define (desktop/CMakeLists.txt) so
// every iPlug2 translation unit compiled into the app sees the same `sample` type. A define placed
// in this header would be seen by our sources only — two incompatible definitions of the same class
// (ODR), a plug-in that shows a window and stays silent.

#define PLUG_NAME           "OpenPreamp"
#define PLUG_MFR            "OpenPreamp"
#define PLUG_VERSION_HEX    0x00000101
#define PLUG_VERSION_STR    "0.1.1"
#define PLUG_UNIQUE_ID      'OpPa'
#define PLUG_MFR_ID         'OpPr'
#define PLUG_URL_STR        "https://github.com/LeoFabre/OpenPreamp"
#define PLUG_EMAIL_STR      ""
#define PLUG_COPYRIGHT_STR  "Copyright 2026 Leo Fabre"
#define PLUG_CLASS_NAME     OpenPreampApp

// BUNDLE_NAME is an identifier token, not a display name: no spaces. iPlug2 composes the macOS
// CFBundleIdentifier from these three unconditionally (IPlug_include_in_plug_hdr.h:94):
//   BUNDLE_DOMAIN "." BUNDLE_MFR "." "app" "." BUNDLE_NAME  =>  dev.openpreamp.app.OpenPreamp
// and resources/OpenPreamp-macOS-Info.plist must carry the SAME string. BUNDLE_NAME is also the
// Windows single-instance mutex name and the title FindWindow() looks for (IPlugAPP_main.cpp:138-145),
// so the main dialog caption in resources/main.rc must equal it too.
#define BUNDLE_NAME         "OpenPreamp"
#define BUNDLE_MFR          "openpreamp"
#define BUNDLE_DOMAIN       "dev"

#define SHARED_RESOURCES_SUBPATH "OpenPreamp"

// Unused in practice: the APP host runs with SetNoIO(true) (patch 0007) and the engine opens its own
// RtAudio stream (src/AudioEngineHost). Kept because MakeConfig() parses it.
#define PLUG_CHANNEL_IO     "2-2"
#define PLUG_TYPE           0
#define PLUG_DOES_MIDI_IN   0
#define PLUG_DOES_MIDI_OUT  0
#define PLUG_DOES_MPE       0
#define PLUG_DOES_STATE_CHUNKS 0
#define PLUG_LATENCY        0

#define PLUG_HAS_UI         1
#define PLUG_WIDTH          1280
#define PLUG_HEIGHT         820
#define PLUG_MIN_WIDTH      360
#define PLUG_MIN_HEIGHT     480
#define PLUG_HOST_RESIZE    1
#define PLUG_FPS            30
#define PLUG_SHARED_RESOURCES 0

// The five APP_* macros are consumed unguarded by IPlugAPP_host.cpp / IPlugAPP_main.cpp; dead with
// no-I/O mode but mandatory for the APP target to compile.
#define APP_NUM_CHANNELS        2
#define APP_N_VECTOR_WAIT       0
#define APP_MULT                1
#define APP_SIGNAL_VECTOR_SIZE  64
#define APP_COPY_AUV3           0
