#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Story 7.5 runtime e2e — the gate, over real HTTP, against the real bridge on the device.
#
# This is the test the review flagged as MISSING: nothing bound a socket and drove every surface with
# and without a cookie, which is exactly why "a password makes the web UI unreachable" survived to
# review. Run from the Mac while the Bela is plugged in over USB-C, so the SAME client reaches the box
# on two different localities:
#   USB   -> 192.168.7.2  arrives on usb1  -> Locality::Gadget   (physically present)
#   LAN   -> 192.168.1.26 arrives on wlan0 -> Locality::Network  (not present)
#
# Second review (2026-10-29): the script REFUSES a box that already has a password (it used to
# overwrite the operator's real credential over USB and leave the box open), restores the box to
# open on any exit, waits out the login throttle it provoked, and covers what the review found
# untested: HEAD on the open endpoints, a non-string password, /api/auth/state and the other two
# WebSockets behind the gate, a cross-site POST, and (SPOOF=1, needs sudo) the routed-destination
# spoof the appliance firewall must drop.
set -uo pipefail

USB="${USB:-192.168.7.2:8080}"
LAN="${LAN:-192.168.1.26:8080}"
PW="e2e-test-password"
PW2="e2e-second-password"
JAR="$(mktemp)"
pass=0; fail=0

ok()   { printf "  [PASS] %s\n" "$1"; pass=$((pass+1)); }
bad()  { printf "  [FAIL] %s\n" "$1"; fail=$((fail+1)); }
chk()  { if [ "$2" = "$3" ]; then ok "$1 ($2)"; else bad "$1 — expected $3, got $2"; fi; }

# status-only GET/POST helpers
code() { curl -s -o /dev/null -w '%{http_code}' --max-time 8 "$@"; }
body() { curl -s --max-time 8 "$@"; }
post_json() { code -X POST -H 'content-type: application/json' -d "$1" "$2"; }

# --- preconditions: both localities answer, and the box is UNCLAIMED -------------------------------
for t in "$USB" "$LAN"; do
    if [ "$(code "http://$t/api/health")" != 200 ]; then
        echo "ABORT: http://$t/api/health does not answer 200 (cable? wifi? bridge not running?)" >&2
        exit 2
    fi
done
if ! body "http://$USB/api/capabilities" | grep -q '"auth_required":false'; then
    echo "ABORT: this box already has a password; the script would overwrite it. Clear it first (web app, or over USB-C)." >&2
    exit 2
fi
# Whatever happens below, leave the box as found: open. USB-C needs no session for this.
cleanup() {
    post_json '{"password":null}' "http://$USB/api/auth/password" >/dev/null 2>&1 || true
    rm -f "$JAR"
}
trap cleanup EXIT

echo "=== 0. baseline: no password configured (AC8) ==="
chk "GET / over LAN serves the app"            "$(code "http://$LAN/")" 200
chk "GET /api/health open"                     "$(code "http://$LAN/api/health")" 200
chk "HEAD /api/health open"                    "$(code -I "http://$LAN/api/health")" 200
echo "  capabilities over LAN : $(body "http://$LAN/api/capabilities")"
echo "  capabilities over USB : $(body "http://$USB/api/capabilities")"

echo "=== 1. FIRST set from the NETWORK must be refused (the appliance takeover) ==="
chk "POST /api/auth/password over LAN" "$(post_json "{\"password\":\"$PW\"}" "http://$LAN/api/auth/password")" 403

echo "=== 1b. a browser page from another site cannot do it either, whatever the locality ==="
chk "cross-site POST over USB (Origin: evil)" \
    "$(code -X POST -H 'content-type: application/json' -H 'Origin: https://evil.example' \
        -d "{\"password\":\"$PW\"}" "http://$USB/api/auth/password")" 403
chk "same-site other-port POST over USB (Origin: bela:80)" \
    "$(code -X POST -H 'content-type: text/plain' -H "Origin: http://${USB%%:*}" \
        -d "{\"password\":\"$PW\"}" "http://$USB/api/auth/password")" 403
chk "...and the box is still unclaimed" "$(body "http://$USB/api/capabilities" | grep -c '"auth_required":false')" 1

if [ "${SPOOF:-0}" = 1 ]; then
    echo "=== 1c. the routed-destination spoof: a LAN peer reaching the USB address through wlan0 ==="
    # The firewall rule (bela-rt-tuning.sh gadget-firewall) drops a packet addressed to the gadget
    # subnet that did not come in through usb*. Without it the request below is classified Gadget
    # and the first set SUCCEEDS from the show network. Needs sudo for the host route.
    usb_ip="${USB%%:*}"; lan_ip="${LAN%%:*}"
    if sudo route -n add -host "$usb_ip" "$lan_ip" >/dev/null 2>&1 \
       || sudo ip route add "$usb_ip/32" via "$lan_ip" >/dev/null 2>&1; then
        st="$(code --max-time 4 -X POST -H 'content-type: application/json' -d "{\"password\":\"$PW\"}" "http://$usb_ip:${USB##*:}/api/auth/password")"
        case "$st" in 000|403) ok "spoofed USB destination via the LAN is dropped/refused ($st)";; *) bad "spoofed USB destination via the LAN was answered $st — the appliance firewall is missing";; esac
        sudo route -n delete -host "$usb_ip" >/dev/null 2>&1 || sudo ip route del "$usb_ip/32" >/dev/null 2>&1 || true
        # The spoof must not have claimed the box.
        chk "...and the box is still unclaimed" "$(body "http://$USB/api/capabilities" | grep -c '"auth_required":false')" 1
    else
        echo "  [SKIP] could not add a host route (sudo?)"
    fi
fi

echo "=== 2. FIRST set over USB-C must succeed, with no session ==="
chk "POST /api/auth/password over USB" "$(post_json "{\"password\":\"$PW\"}" "http://$USB/api/auth/password")" 200
chk "a non-string password is refused, not treated as 'clear'" "$(post_json '{"password":0}' "http://$USB/api/auth/password")" 400
chk "...and the password is still set" "$(body "http://$USB/api/capabilities" | grep -c '"auth_required":true')" 1

echo "=== 3. THE BLOCKER: a browser asking for a document gets a LOGIN PAGE, not JSON ==="
html="$(body -H 'Accept: text/html,application/xhtml+xml' "http://$LAN/")"
st="$(code -H 'Accept: text/html,application/xhtml+xml' "http://$LAN/")"
chk "GET / status is 401" "$st" 401
if printf '%s' "$html" | grep -q '<!doctype html>'; then ok "…and the body is HTML"; else bad "body is not HTML: $(printf '%s' "$html" | head -c 80)"; fi
if printf '%s' "$html" | grep -q '/api/auth/login'; then ok "…with a form posting to /api/auth/login"; else bad "no login form in the page"; fi
if printf '%s' "$html" | grep -qi 'not encrypted'; then ok "…and the no-TLS honesty copy"; else bad "missing the no-TLS statement"; fi
if printf '%s' "$html" | grep -q 'USB-C'; then ok "…and the recovery path (D2)"; else bad "missing the recovery sentence"; fi
hdrs="$(curl -s -D - -o /dev/null --max-time 8 -H 'Accept: text/html' "http://$LAN/" | tr -d '\r')"
if printf '%s' "$hdrs" | grep -qi '^x-frame-options: DENY'; then ok "…not frameable"; else bad "no X-Frame-Options on the login page"; fi

echo "=== 4. machine callers still get JSON (so the SPA's 401 handling works) ==="
chk "GET /api/midi/params, no cookie"  "$(code "http://$LAN/api/midi/params")" 401
ct="$(curl -s -o /dev/null -w '%{content_type}' --max-time 8 "http://$LAN/api/midi/params")"
case "$ct" in application/json*) ok "…as application/json ($ct)";; *) bad "content-type was $ct";; esac
chk "GET /ws/meters upgrade, no cookie" "$(code "http://$LAN/ws/meters")" 401
chk "GET /ws/samples upgrade, no cookie" "$(code "http://$LAN/ws/samples")" 401
chk "GET /ws/midi-learn upgrade, no cookie" "$(code "http://$LAN/ws/midi-learn")" 401
chk "GET /api/auth/state, no cookie (reports a peer address)" "$(code "http://$LAN/api/auth/state")" 401
chk "gRPC-Web POST, no cookie" \
    "$(code -X POST -H 'content-type: application/grpc-web+proto' \
        "http://$LAN/sushi_rpc.ParameterController/SetParameterValue")" 401
chk "POST /api/samples/upload, no cookie" "$(code -X POST "http://$LAN/api/samples/upload")" 401

echo "=== 5. /api/health MUST stay open (the 7.4 supervisor invariant) ==="
chk "GET /api/health with a password set" "$(code "http://$LAN/api/health")" 200
chk "HEAD /api/health with a password set" "$(code -I "http://$LAN/api/health")" 200
chk "GET /api/capabilities with a password set" "$(code "http://$LAN/api/capabilities")" 200
chk "GET /api/health/ (trailing slash) is gated, by decision" "$(code "http://$LAN/api/health/")" 401

echo "=== 6. login issues a cookie that authorizes ==="
chk "POST /api/auth/login wrong password" "$(post_json '{"password":"nope-but-long"}' "http://$LAN/api/auth/login")" 401
chk "POST /api/auth/login correct" \
    "$(code -c "$JAR" -X POST -H 'content-type: application/json' -d "{\"password\":\"$PW\"}" \
        "http://$LAN/api/auth/login")" 200
if grep -q nexus_session "$JAR"; then ok "Set-Cookie carried nexus_session"; else bad "no session cookie stored"; fi
if grep -q '^#HttpOnly_' "$JAR"; then ok "…marked HttpOnly"; else bad "the cookie is not HttpOnly"; fi
chk "GET /api/midi/params WITH cookie" "$(code -b "$JAR" "http://$LAN/api/midi/params")" 200
chk "GET /api/auth/state WITH cookie"  "$(code -b "$JAR" "http://$LAN/api/auth/state")" 200
chk "GET / WITH cookie serves the app"  "$(code -b "$JAR" -H 'Accept: text/html' "http://$LAN/")" 200
chk "a cross-site POST WITH the cookie is still refused" \
    "$(code -b "$JAR" -X POST -H 'content-type: application/json' -H 'Origin: https://evil.example' \
        -d '{"on":1}' "http://$LAN/api/midi/learn")" 403

echo "=== 7. remote change needs the session; USB-C needs nothing (recovery) ==="
chk "change over LAN with cookie" \
    "$(code -b "$JAR" -X POST -H 'content-type: application/json' -d "{\"password\":\"$PW2\"}" \
        "http://$LAN/api/auth/password")" 200
# that change invalidated every session, including ours
chk "…and it invalidated our session" "$(code -b "$JAR" "http://$LAN/api/midi/params")" 401
chk "change over LAN with NO session" "$(post_json "{\"password\":\"$PW\"}" "http://$LAN/api/auth/password")" 401
chk "change over USB-C with NO session (forgotten-password recovery)" "$(post_json "{\"password\":\"$PW\"}" "http://$USB/api/auth/password")" 200

echo "=== 7b. logout clears the cookie and ends that session only ==="
chk "login again" "$(code -c "$JAR" -X POST -H 'content-type: application/json' -d "{\"password\":\"$PW\"}" "http://$LAN/api/auth/login")" 200
chk "logout WITH cookie" "$(code -b "$JAR" -c "$JAR" -X POST "http://$LAN/api/auth/logout")" 200
chk "…the session is gone" "$(code -b "$JAR" "http://$LAN/api/midi/params")" 401
chk "logout with NO cookie is harmless" "$(code -X POST "http://$LAN/api/auth/logout")" 200

echo "=== 8. minimum length is enforced before hashing ==="
chk "POST a 5-char password over USB" "$(post_json '{"password":"short"}' "http://$USB/api/auth/password")" 400

echo "=== 9. login rate limiting (D5) ==="
last=""
for i in 1 2 3 4 5 6; do
  last="$(post_json '{"password":"wrong-but-long-enough"}' "http://$LAN/api/auth/login")"
done
chk "repeated failures eventually return 429" "$last" 429
ra="$(curl -s -D - -o /dev/null --max-time 8 -X POST -H 'content-type: application/json' \
      -d '{"password":"wrong-but-long-enough"}' "http://$LAN/api/auth/login" | tr -d '\r' | grep -i '^retry-after:' || true)"
if [ -n "$ra" ]; then ok "…with $ra"; else bad "429 carried no Retry-After"; fi
# A correct login forgives the history, so the next run starts clean instead of hitting a 429 in
# step 6 (the throttle decays over 15 min otherwise). Wait out the current backoff first.
secs="$(printf '%s' "$ra" | tr -dc '0-9')"; sleep "$(( ${secs:-2} + 1 ))"
chk "a correct login after the wait forgives the throttle" \
    "$(code -X POST -H 'content-type: application/json' -d "{\"password\":\"$PW\"}" "http://$LAN/api/auth/login")" 200

echo "=== 10. clearing the password returns the box to open (AC8) ==="
chk "clear over USB-C" "$(post_json '{"password":null}' "http://$USB/api/auth/password")" 200
chk "GET / over LAN is open again" "$(code -H 'Accept: text/html' "http://$LAN/")" 200
chk "GET /api/midi/params open again" "$(code "http://$LAN/api/midi/params")" 200

echo "=== $pass passed, $fail failed ==="
[ "$fail" -eq 0 ]
