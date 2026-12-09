#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# e2e-rpc-smoke.sh — prove that gRPC-Web method paths actually RESOLVE against a running bridge.
#
# WHY THIS EXISTS
# ---------------
# `tools/regression/rpc-contract-check.sh` proves the repo is internally consistent. It cannot prove
# that the bridge you are talking to agrees, because that depends on what is *deployed* — and the
# bridge and the SPA are two separate artefacts. Deploy one without the other and the SPA addresses
# `/<package>.<Service>/<Method>` paths the running server does not serve. Nothing crashes; the web
# UI just silently controls nothing.
#
# This script closes that gap by making the call itself over real HTTP, no SPA involved.
#
# It speaks gRPC-Web by hand rather than via grpcurl, which needs the proto and is not on the device:
#
#   request  = [1 byte flags][4 bytes big-endian length][message]
#   flags 0x00 = uncompressed DATA frame, 0x80 = TRAILERS frame
#
# Every RPC exercised here takes GenericVoidValue — an EMPTY message — so the whole request body is
# five zero bytes and no protobuf encoder is required. Only 3 of the 6 registered services expose
# such an RPC (Keyboard/Notification/Parameter all need arguments), so this is a path-resolution
# smoke, not a functional test of every service.
#
# Usage:
#   HOST=bela.local:8080 ./e2e-rpc-smoke.sh
#   HOST=192.168.7.2:8080 PW=<password> ./e2e-rpc-smoke.sh    # if a password is configured
#
# Bash only (arrays, and `local`).
set -uo pipefail

HOST="${HOST:-bela.local:8080}"
PW="${PW:-}"
JAR="$(mktemp)"
trap 'rm -f "$JAR"' EXIT

# Derive the package from the proto so this script never becomes another place to update. Fall back
# to an explicit PKG when run from a device that has no source tree.
PKG="${PKG:-}"
if [ -z "$PKG" ]; then
    proto="$(dirname "$0")/../frontend/proto"/*.proto
    # shellcheck disable=SC2086  # deliberate glob expansion
    set -- $proto
    if [ -f "${1:-}" ]; then
        PKG="$(sed -n 's/^package \([A-Za-z0-9_.]*\);.*/\1/p' "$1" | head -1)"
    fi
fi
if [ -z "$PKG" ]; then
    echo "  [FAIL] cannot determine the gRPC package: no proto found and PKG unset" >&2
    exit 1
fi

pass=0; fail=0
ok()  { printf "  [PASS] %s\n" "$1"; pass=$((pass+1)); }
bad() { printf "  [FAIL] %s\n" "$1"; fail=$((fail+1)); }

echo "=== bridge $HOST, package $PKG ==="

# ── Reachability, before anything is attributed to the protocol ───────────────
health="$(curl -s -o /dev/null -w '%{http_code}' --max-time 8 "http://$HOST/api/health" || echo 000)"
if [ "$health" = "200" ]; then
    ok "bridge reachable (/api/health 200)"
else
    bad "bridge unreachable — /api/health returned $health; nothing below is meaningful"
    echo "=== $pass passed, $fail failed ==="
    exit 1
fi

# ── Auth, if the appliance is claimed ────────────────────────────────────────
# With no password configured the gate authorizes everyone, so this is a no-op on a fresh box. With
# one configured, an unauthenticated gRPC-Web POST is refused by the gate BEFORE dispatch — which
# returns 401 for a correct and an incorrect method path alike, so it would make every case below
# indistinguishable. That is why a 401 is treated as a hard stop rather than a failure to report.
COOKIE=()
if [ -n "$PW" ]; then
    lc="$(curl -s -o /dev/null -w '%{http_code}' --max-time 8 -c "$JAR" -X POST \
          -H 'content-type: application/json' -d "{\"password\":\"$PW\"}" \
          "http://$HOST/api/auth/login")"
    if [ "$lc" = "200" ]; then
        ok "logged in, session cookie held"
        COOKIE=(-b "$JAR")
    else
        bad "login failed ($lc) — cannot exercise a gated bridge"
        echo "=== $pass passed, $fail failed ==="
        exit 1
    fi
fi

# call <full-method-path>  — sets $LAST_CODE, and leaves the response in $LAST_BODY / $LAST_HDR.
#
# The response is deliberately kept in FILES rather than returned on stdout, for two reasons that
# both cost real debugging time here:
#   - a gRPC-Web body is binary, and command substitution silently drops its null bytes;
#   - calling this from inside `$(...)` runs it in a subshell, so an assignment to $LAST_CODE would
#     never reach the caller and every case read as "HTTP  (path not served)" — a false failure that
#     also made the negative controls pass for the wrong reason.
LAST_CODE=""
LAST_BODY=""
LAST_HDR=""
call() {
    local path="$1"
    [ -n "$LAST_BODY" ] && rm -f "$LAST_BODY" "$LAST_HDR"
    LAST_BODY="$(mktemp)"; LAST_HDR="$(mktemp)"
    LAST_CODE="$(printf '\x00\x00\x00\x00\x00' \
        | curl -s --max-time 10 -o "$LAST_BODY" -D "$LAST_HDR" -w '%{http_code}' \
               -X POST --data-binary @- \
               -H 'content-type: application/grpc-web+proto' \
               -H 'x-grpc-web: 1' \
               "${COOKIE[@]+"${COOKIE[@]}"}" \
               "http://$HOST/$path")" || LAST_CODE="000"
    [ -n "$LAST_CODE" ] || LAST_CODE="000"
}

# A successful unary call carries `grpc-status: 0`. Check the HEADERS as well as the body: tonic
# answers a dispatched call with trailers inside the body frame, but reports some pre-dispatch
# failures as a trailers-only response where grpc-status is an ordinary header.
resolved() { grep -qaE 'grpc-status: *0([^0-9]|$)' "$LAST_BODY" "$LAST_HDR"; }
grpc_status() { grep -oahE 'grpc-status: *[0-9]+' "$LAST_BODY" "$LAST_HDR" | head -1; }

# A resolved unary call answers HTTP 200 and carries `grpc-status:0` in its trailers frame. An
# unknown path answers 200 with grpc-status 12 (UNIMPLEMENTED) or a plain 404 — either way, no
# grpc-status 0. Checking the trailer rather than just the HTTP code is the whole point: tonic
# reports a missing method INSIDE a 200.
probe() {
    local svc="$1" method="$2" want="${3:-}" label
    label="$svc/$method"
    call "$PKG.$svc/$method"
    if [ "$LAST_CODE" = "401" ]; then
        bad "$label — 401: the bridge has a password set; re-run with PW=<password>"
        return
    fi
    if [ "$LAST_CODE" != "200" ]; then
        bad "$label — HTTP $LAST_CODE (path not served)"
        return
    fi
    if ! resolved; then
        bad "$label — HTTP 200 but $(grpc_status || echo 'no grpc-status at all') (method not served)"
        return
    fi
    if [ -n "$want" ] && ! grep -qa "$want" "$LAST_BODY"; then
        bad "$label — grpc-status 0 but payload lacks '$want'"
        return
    fi
    ok "$label${want:+ (payload carries '$want')}"
}

echo "=== unary calls with an empty request, one per service that has one ==="
probe SystemController     GetEngineVersion  'nexus-bridge'
probe SystemController     GetApiVersion
probe SystemController     GetBuildInfo      'nexus-bridge'
probe TransportController  GetSamplerate
probe AudioGraphController GetAllTracks
probe AudioGraphController GetFullState

# ── Negative control ─────────────────────────────────────────────────────────
# Without this, a server that answered 200 + grpc-status:0 to everything would pass every case
# above and the suite would be measuring nothing.
echo "=== negative controls ==="
call "$PKG.SystemController/NoSuchMethodShouldNotResolve"
if resolved; then
    bad "a nonexistent method returned grpc-status 0 — the checks above prove nothing"
else
    ok "nonexistent method refused (HTTP $LAST_CODE, $(grpc_status || echo 'no grpc-status')) — positive cases discriminate"
fi

# The package prefix itself must be what routes. A correct method under the WRONG package is the
# exact shape of a half-deployed stack, so it has to fail — if it did not, this whole suite would
# stay green against a bridge serving any package at all.
call "wrong_package_rpc.SystemController/GetEngineVersion"
if resolved; then
    bad "a WRONG package prefix still resolved — routing does not depend on the package name"
else
    ok "wrong package prefix refused (HTTP $LAST_CODE) — the package name is load-bearing in routing"
fi

rm -f "$LAST_BODY" "$LAST_HDR"

echo "=== $pass passed, $fail failed ==="
[ "$fail" -eq 0 ]
