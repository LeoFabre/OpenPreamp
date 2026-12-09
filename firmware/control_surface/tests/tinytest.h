// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
#include <stdio.h>
static int tt_checks, tt_failed;
#define CHECK(c) do { ++tt_checks; if (!(c)) { ++tt_failed; \
    printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { ++tt_checks; long _a = (long)(a), _b = (long)(b); if (_a != _b) { ++tt_failed; \
    printf("  FAIL %s:%d: %s == %ld, attendu %s == %ld\n", __FILE__, __LINE__, #a, _a, #b, _b); } } while (0)
#define TT_END() do { printf("%-22s %d checks, %d echecs\n", __FILE__, tt_checks, tt_failed); \
    return tt_failed ? 1 : 0; } while (0)
