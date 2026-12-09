// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

namespace dump {
// Write interleaved stereo float32: L0 R0 L1 R1 ...
inline void writeF32(const char* path, const std::vector<float>& L,
                     const std::vector<float>& R) {
    std::FILE* f = std::fopen(path, "wb");
    if (!f) { std::perror("fopen"); std::exit(3); }
    const std::size_t n = std::min(L.size(), R.size());
    for (std::size_t i = 0; i < n; ++i) {
        const float s[2] = { L[i], R[i] };
        std::fwrite(s, sizeof(float), 2, f);
    }
    std::fclose(f);
}
} // namespace dump
