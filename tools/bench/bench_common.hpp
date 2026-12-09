// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <time.h>
#include <vector>
#include <algorithm>

namespace bench {
inline double now() {  // nanoseconds
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return double(ts.tv_sec)*1e9 + double(ts.tv_nsec);
}
inline double median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const std::size_t m = v.size()/2;
    return (v.size()%2) ? v[m] : 0.5*(v[m-1]+v[m]);
}
} // namespace bench
