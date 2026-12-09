// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Noms de debug, dans l'ordre de pot_scan_map.csv (tests/check_contract.py compare les nets).
// Libelles : facade (main_module_faceplate.py). L'attribution RV -> fonction des Input vient de
// input_strip_rgb/README.md ligne 92 ; la ligne 89 du meme README est une ancienne version.
static const char* const pot_names[65] = {
#define NXS_INPUT(L) "Input " L " gain", "Input " L " high", "Input " L " mid", "Input " L " low", \
                     "Input " L " send a", "Input " L " send b"
    NXS_INPUT("A"), NXS_INPUT("B"), NXS_INPUT("C"), NXS_INPUT("D"),
    "FX A return", "FX A low cut", "FX A high cut", "FX B return", "FX B low cut", "FX B high cut",
    "EQ 31Hz", "EQ 40Hz", "EQ 50Hz", "EQ 63Hz", "EQ 80Hz", "EQ 125Hz", "EQ 250Hz",
    "EQ 500Hz", "EQ 1kHz", "EQ 2kHz", "EQ 4kHz", "EQ 8kHz", "EQ 16kHz",
#define NXS_MOSES(n, band) "Moses " n " release", "Moses " n " attack", "Moses " n " ratio", \
                           "Moses " n " threshold", "Moses " n " " band
    NXS_MOSES("1", "sub bass"), NXS_MOSES("2", "bass"), NXS_MOSES("3", "mids"), NXS_MOSES("4", "highs"),
    "Master", "Booth",
};
#undef NXS_INPUT
#undef NXS_MOSES
