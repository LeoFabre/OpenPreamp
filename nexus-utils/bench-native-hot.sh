#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# bench-native-hot.sh — soak the engine with the OUTPUT PROTECTION ACTUALLY ENGAGED.
#
# WHY THIS EXISTS (story-1.4 second code review, 2026-07-20)
# ---------------------------------------------------------
# bench-native.sh starts `./native-preamp -p16` standalone: no audio input, no way
# to push a parameter. The engine therefore soaks at applyDefaults() over a SILENT
# bus — and in that state the four nx::MasterLimiter instances do almost nothing:
#   * MasterLimiter stage 1 skips the divide while env <= thr_
#   * softClip() returns x unchanged while |x| <= min(knee, ceil)
# So the 8 divides + 8 tanh per frame that ARE the added RT cost never execute.
# The 2026-07-20 soak reported +12 us (275 -> 287) and was read as "the rescope is
# cheap". That number is the FLOOR, not the worst case. AC12 says "measure it, do
# not assume it".
#
# METHOD — differential, same signal in both runs
# -----------------------------------------------
#   Run A (hot, protected):   siren at full, both output gains at +12 dB, protection ON
#   Run B (hot, bypassed):    identical signal and gains, all 8 protection toggles OFF
# The delta is the true cost of the protection under load. The siren's own cost
# cancels exactly between the runs — and it is free anyway: siren_.process() is
# called UNCONDITIONALLY every block (InputCore.h:1365), so raising SIREN_VOLUME
# changes amplitude, not CPU. The sampler was rejected as the source precisely
# because it renders only active voices, so triggering it would add cost and
# confound the measurement.
#
# SCOPE LIMIT — read this before quoting the result
# -------------------------------------------------
# The siren feeds the master bus (and the echo/grain/verb buses), but the FX A/B
# SEND buses are fed only by sendNorm_[input][6..7], i.e. by the physical inputs.
# With nothing patched into IN 0-5, slots 11/12 stay silent and only 2 of the 4
# limiters are driven hot. The 4-stage worst case is therefore an EXTRAPOLATION
# (baseline + 2x the measured per-stage delta), which is sound because all four
# stages are the same code over the same block size — but it is an extrapolation
# and must be reported as one. To measure all four for real, patch a source into
# an input for the duration of the soak.
#
# DETACHED BY DESIGN — the link to this device is unreliable
# ----------------------------------------------------------
# The Bela is on marginal WiFi (-83 dBm, beacon loss in the thousands) and goes
# unreachable for 13-15 minutes several times a day while iwd re-associates. A
# soak run in the FOREGROUND of an ssh session is therefore a coin flip: a
# dropout at minute 4 of a 5-minute run destroys it. So the run is launched
# detached with setsid+nohup, writes to a file on the device, and this script
# polls for completion over fresh connections — any of which may fail and be
# retried without costing the run.
#
# Usage: bench-native-hot.sh [period=16] [secs=300]
# Env:   NATIVE_BENCH_DEV (default root@192.168.1.26)
set -uo pipefail

PERIOD="${1:-16}"; SECS="${2:-300}"

# ── Validate the two numbers the whole measurement hangs on ──────────────────
# Neither is checked by the runner, and the runner has no `set -e`. So a
# non-numeric SECS made `sleep "$SECS"` fail instantly on the device, the runner
# carried on regardless, and the script printed a perfectly normal-looking
#   RESULT A: blocks=N underruns=0 maxUs=M
# from a soak that had lasted about fourteen seconds. A truncated soak that is
# indistinguishable from a completed one is the worst failure this file can have:
# AD-19 makes "0 underruns over 865k blocks" a release gate, and this would let a
# 14-second run be entered as evidence for it. Fail loudly, at the top, on the host.
case "$PERIOD" in ''|*[!0-9]*) echo "bench-native-hot: period must be a positive integer (got '$PERIOD')" >&2; exit 2;; esac
case "$SECS"   in ''|*[!0-9]*) echo "bench-native-hot: secs must be a positive integer (got '$SECS')"     >&2; exit 2;; esac
[ "$PERIOD" -gt 0 ] || { echo "bench-native-hot: period must be > 0" >&2; exit 2; }
[ "$SECS"   -ge 30 ] || { echo "bench-native-hot: secs must be >= 30; a shorter run cannot support an AD-19 claim (got $SECS)" >&2; exit 2; }

DEV="${NATIVE_BENCH_DEV:-root@192.168.1.26}"
SSH=(ssh -o StrictHostKeyChecking=accept-new -o ConnectTimeout=20 -o BatchMode=yes)

RUNID="soak-$(date +%Y%m%d-%H%M%S)"
RESDIR="/root/nexus-soak"
RES="$RESDIR/$RUNID.txt"

echo "=== $RUNID : launching detached on $DEV ==="
echo "    (link is unreliable; the run survives a dropout, this script just polls)"

# ── 1. Ship the runner and launch it detached ────────────────────────────────
"${SSH[@]}" "$DEV" "mkdir -p $RESDIR && cat > $RESDIR/runner.sh && chmod +x $RESDIR/runner.sh" <<'REMOTE'
#!/usr/bin/env bash
# ⚠️ THE SHEBANG IS LOAD-BEARING. Without it this file is executed by /bin/sh,
# which is dash on Debian, and dash has no `pipefail` — the runner then dies on
# its first line ("set: Illegal option -o pipefail") having done nothing, and the
# poller waits out its full deadline for a run that never started. Cost one
# 20-minute cycle on 2026-07-20. Syntax-check this body with `sh -n` too, not
# only `bash -n`: bash -n happily accepts what dash will reject.
set -uo pipefail

# Defaults so a caller that forgets to export these cannot kill a run in flight.
# `set -u` turns a bare unset var into a FATAL error, so the log-preservation step
# below — pure observability, worth nothing next to the measurement itself — once
# took the whole runner down with it right after run A had succeeded (2026-07-20).
# Nothing added for diagnostics may ever be able to abort the thing it observes.
: "${RESDIR:=/root/nexus-soak}"
: "${RUNID:=soak-$(date +%Y%m%d-%H%M%S)}"

command -v python3 >/dev/null || { echo "INVALID: python3 absent on device (needed to push params)"; exit 1; }

kill_engine() {
    # EVL renames the RT thread, so `pkill -x native-preamp` matches NOTHING.
    # Kill by anchored cmdline AND by /proc/<pid>/exe. Never bare `pkill -f`.
    pkill -f '^\./native-preamp( |$)' 2>/dev/null || true
    for pp in $(ls -l /proc/*/exe 2>/dev/null | grep -F 'projects/native-preamp/native-preamp' \
                | grep -oE '/proc/[0-9]+/' | grep -oE '[0-9]+'); do
        kill -9 "$pp" 2>/dev/null || true
    done
    sleep 2
    rm -f /dev/shm/sem.twine_*
}

cd /root/Bela/projects/native-preamp || { echo "INVALID: project dir missing"; exit 1; }

# ── ParamId ordinals (position in the enum IS the wire id) ───────────────────
# Regenerate if the enum changes; AD-4 freezes shipped ids, so these are stable.
SIREN_VOLUME=153; SIREN_SIREN_BTN=155; SIREN_HOLD=157
MASTER_GAIN=280;  BOOTH_GAIN=281
MOUT_LIM=282; MOUT_CLIP=286; BOUT_LIM=289; BOUT_CLIP=293
FXA_LIM=296;  FXA_CLIP=300;  FXB_LIM=303;  FXB_CLIP=307

push_params() {   # $1 = "id:val id:val ..."
    python3 - "$@" <<'PY'
import socket, struct, sys, time
pairs = []
for tok in sys.argv[1].split():
    i, v = tok.split(':'); pairs.append((int(i), float(v)))
s = socket.create_connection(("127.0.0.1", 51099), timeout=5)
for i, v in pairs:
    s.sendall(struct.pack('<Hf', i, v))
    time.sleep(0.01)
time.sleep(0.5)
s.close()
print("  pushed %d params" % len(pairs))
PY
}

# Read meter slot 9 (master out) + slot 7 (bus) straight from shm, so we CONFIRM
# the bus is hot and the limiter is actually reducing gain instead of assuming it.
probe_meters() {
    python3 - <<'PY'
import mmap, struct, os
p = "/dev/shm/nexus-meters"
if not os.path.exists(p): print("  PROBE: shm absent"); raise SystemExit
f = open(p, "rb"); m = mmap.mmap(f.fileno(), 4096, prot=mmap.PROT_READ)
def slot(i):
    off = 64 + i*64
    cnt, flags = struct.unpack_from("<II", m, off)
    vals = struct.unpack_from("<8f", m, off+8)
    return cnt, flags, vals
for name, i in (("bus  (7)", 7), ("mOut (9)", 9), ("bOut (10)", 10)):
    c, fl, v = slot(i)
    print("  PROBE %s claimed=%d ctr=%d v0=%.4f v1=%.4f v2=%.4f" % (name, fl & 1, c, v[0], v[1], v[2]))
PY
}

run_soak() {      # $1 = label, $2 = extra params;  returns non-zero if the run is invalid
    local label="$1" extra="$2"
    echo "── RUN: $label ──"
    kill_engine
    ./native-preamp -p "$PERIOD" --high-performance-mode > /dev/shm/native-bench-hot.log 2>&1 &
    sleep 6
    if grep -qiE 'unable to|failed to|cannot|already running' /dev/shm/native-bench-hot.log; then
        echo "INVALID -p${PERIOD}: init error"; tail -5 /dev/shm/native-bench-hot.log; kill_engine; return 1
    fi
    # Siren on and sustained + both output gains to +12 dB, then the run-specific bits.
    push_params "$SIREN_VOLUME:1.0 $SIREN_SIREN_BTN:1.0 $SIREN_HOLD:1.0 $MASTER_GAIN:1.0 $BOOTH_GAIN:1.0 $extra"
    sleep 8
    probe_meters
    sleep "$SECS"
    local u m
    u=$(grep -oE 'underrunCount=[0-9]+' /dev/shm/native-bench-hot.log | tail -1 | grep -oE '[0-9]+')
    m=$(grep -oE 'maxUs=[0-9]+'         /dev/shm/native-bench-hot.log | tail -1 | grep -oE '[0-9]+')
    local b
    b=$(grep -oE 'blocks=[0-9]+'        /dev/shm/native-bench-hot.log | tail -1 | grep -oE '[0-9]+')
    echo "  RESULT $label: blocks=${b:-?} underruns=${u:-MISSING} maxUs=${m:-MISSING}"

    # ── PRESERVE THE EVIDENCE (added 2026-07-20, story 2.1) ──────────────────
    # AD-19 attributes underruns BY TIMESTAMP, never by counter delta — and the
    # engine logs exactly that, one line per event:
    #   UNDERRUN blk=865868 t=314.147s dt=177us max=288us dUR=1
    # `dt` is what separates "the DSP blew the budget" from "something else
    # stalled the thread". Until now run B simply overwrote
    # /dev/shm/native-bench-hot.log, so run A's evidence was destroyed before it
    # could be read and the only surviving number was the counter — the one thing
    # the rule forbids reasoning from. Copy the log out (SD is fine here: the
    # engine is already killed, non-RT, one write per run) and echo the events.
    cp /dev/shm/native-bench-hot.log "$RESDIR/$RUNID-${label%% *}.log" 2>/dev/null || true
    # NB: `grep -c` PRINTS 0 and EXITS 1 when there is no match, so a
    # `|| echo 0` fallback appends a second line and the count becomes "0\n0",
    # which then fails `[ -gt ]` with "integer expression expected". Swallow the
    # exit status instead of substituting a value.
    local nUR
    nUR=$(grep -c '^UNDERRUN ' /dev/shm/native-bench-hot.log 2>/dev/null; true)
    if [ "${nUR:-0}" -gt 0 ]; then
        echo "  UNDERRUN EVENTS for $label (dt >= 363us = DSP overran; below = it did not):"
        grep '^UNDERRUN ' /dev/shm/native-bench-hot.log | head -50 | sed 's/^/    /'
        echo "    worst dt this run: $(grep -oE 'dt=[0-9]+' /dev/shm/native-bench-hot.log \
             | grep -oE '[0-9]+' | sort -n | tail -1)us"
    fi
    kill_engine
    # Explicit: without it the function's status is kill_engine's, so a valid run
    # would report whatever the teardown happened to return. The callers now branch
    # on this, so it has to mean "the run was valid", not "the last command worked".
    return 0
}

echo "=== AC12 re-soak, protection ENGAGED (story-1.4 second review) ==="
run_soak "A — hot, protection ON (worst case)"  ""
okA=$?
run_soak "B — hot, protection BYPASSED"         "$MOUT_LIM:0 $MOUT_CLIP:0 $BOUT_LIM:0 $BOUT_CLIP:0 $FXA_LIM:0 $FXA_CLIP:0 $FXB_LIM:0 $FXB_CLIP:0"
okB=$?
echo
# run_soak signals an invalid run (engine failed to init) with a non-zero return,
# which nothing used to check: run B went ahead anyway and the delta line was
# printed as fact with run A reading MISSING. A delta between a real run and a run
# that never happened is not a cost figure.
if [ "$okA" -ne 0 ] || [ "$okB" -ne 0 ]; then
    echo "!! INVALID SOAK: run A exit=$okA, run B exit=$okB (non-zero = engine init failed)."
    echo "!! Any delta below is NOT a cost measurement. Fix the run before quoting anything."
else
    echo "Delta (A - B) on maxUs = the true cost of the protection under load."
fi
echo "NOTE: only master_out + booth_out are driven hot (the FX sends need a patched"
echo "      physical input). The 4-stage worst case is 2x the per-stage delta."

# ── Leave the box in a working state ─────────────────────────────────────────
# run_soak ends with kill_engine, so without this the device sits with a live
# bridge and NO audio engine once the measurement finishes — silently, because
# the bridge still answers on :8080 and the UI still loads. Caught on 2026-07-20
# only because a post-deploy check looked for the process. Restart and report.
echo "── restarting the engine (the soak leaves it killed) ──"
if [ -x /root/nexus-utils/start-native.sh ]; then
    /root/nexus-utils/start-native.sh 2>&1 | tail -2
else
    cd /root/Bela/projects/native-preamp && setsid nohup ./native-preamp -p "$PERIOD" --high-performance-mode \
        > /dev/shm/native-preamp.log 2>&1 < /dev/null &
    echo "  (start-native.sh absent — started directly)"
fi
sleep 4
if pgrep -f '^\./native-preamp' >/dev/null; then
    echo "  ENGINE: back up"
else
    echo "  ⚠️  ENGINE: FAILED TO RESTART — the box has no audio engine, fix by hand"
fi
echo "=== SOAK-COMPLETE ==="
REMOTE

# Launch detached. setsid + nohup so it outlives this ssh session and every
# dropout after it; stdout/stderr into the result file.
"${SSH[@]}" "$DEV" \
    "cd $RESDIR && PERIOD='$PERIOD' SECS='$SECS' RESDIR='$RESDIR' RUNID='$RUNID' setsid nohup ./runner.sh > '$RES' 2>&1 < /dev/null & echo launched" \
    || { echo "FAILED to launch (link down?) — retry, nothing was started"; exit 1; }

# ── 2. Poll for completion over fresh connections ────────────────────────────
# Expected wall time: 2 runs x (init 6s + settle 8s + SECS) + kills ~= 2*SECS + 40s.
DEADLINE=$(( $(date +%s) + 2*SECS + 600 ))
echo "    polling (expected ~$(( (2*SECS + 40) / 60 )) min; dropouts are tolerated)"
while :; do
    sleep 30
    if out=$("${SSH[@]}" "$DEV" "cat '$RES' 2>/dev/null" 2>/dev/null); then
        if printf '%s' "$out" | grep -q 'SOAK-COMPLETE'; then
            echo; echo "=== RESULT ($RUNID) ==="; printf '%s\n' "$out"
            printf '%s\n' "$out" > "$RUNID.txt"
            echo; echo "=== saved locally to $RUNID.txt ==="
            exit 0
        fi
        printf '.'
    else
        printf 'x'          # link down — the run is unaffected, keep polling
    fi
    if [ "$(date +%s)" -gt "$DEADLINE" ]; then
        echo; echo "TIMED OUT waiting. The run may still be going; collect with:"
        echo "  ssh $DEV cat $RES"
        exit 1
    fi
done
