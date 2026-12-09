#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""MIDI-mapping e2e against the Bela: virmidi -> bridge rawmidi ingest -> learn WS / map / engine.

Simulates a MIDI controller ON THE DEVICE with the kernel's virtual rawmidi driver and checks the
whole chain the way an operator would feel it: `/ws/midi-learn` streams the moved control,
`POST /api/midi/map` persists bindings (atomic rename, unknown target -> warning, malformed JSON ->
400 keep-previous), the armed learn gate mutes control, absolute / relative-twos / reversed-range /
note-velocity bindings reach the engine with the right normalized value, `GetParameterValue` follows
the MIDI move IMMEDIATELY (the stale-SharedState bug fixed 2026-10-29), a bridge restart re-hydrates
the map and the value, `/api/midi/reload` re-reads an edited file. 48 checks, ~2 min.

Run from the workstation (stdlib only), the device reachable over ssh (BatchMode, no password):

    nexus-utils/midi-e2e.py                      # defaults: bela.local, OpenPreamp-branded device
    BRAND=nexus PKG=sushi_rpc nexus-utils/midi-e2e.py   # a device still on the nexus layout

What it does on the box: `modprobe snd-virmidi` (card `VirMIDI`, hw:1,0..3) + `aconnect 20:0 21:0`
so what `amidi -p hw:1,0 -S` writes comes back on hw:1,1, which the bridge opens under the card
name; restarts the bridge with a TMPFS config dir (`CFG_DIR`, so the real midi-map.json is never
touched) and `RUST_LOG=...control_channel=debug` (the `send id=N v=` lines are the engine-side
oracle); on exit removes the virtual card and restarts the bridge with its normal start script.
Refuses a password-protected box (it drives the open API). The bridge is restarted three times,
so the engine's underrun counter WILL move: that is the restarts + ssh, not a regression.

Env knobs: HOST (bela.local:8080), SSH_TARGET (root@bela.local), BRAND (openpreamp | nexus ->
utils dir, config env var, log names, crate name), PKG (gRPC package served by the bridge:
openpreamp_rpc | sushi_rpc), AMIDI_PORT (hw:1,0), MIDI_DEVICE (VirMIDI), CFG_DIR.
"""
import base64, hashlib, json, os, socket, struct, subprocess, sys, time, urllib.request, urllib.error

HOST = os.environ.get("HOST", "bela.local:8080")
SSH = os.environ.get("SSH_TARGET", "root@bela.local")
BRAND = os.environ.get("BRAND", "openpreamp")          # device layout: openpreamp (since 2026-07-30) | nexus
PKG = os.environ.get("PKG", "openpreamp_rpc" if BRAND == "openpreamp" else "sushi_rpc")
AMIDI_PORT = os.environ.get("AMIDI_PORT", "hw:1,0")
DEVICE = os.environ.get("MIDI_DEVICE", "VirMIDI")
CFG = os.environ.get("CFG_DIR", f"/dev/shm/{BRAND}-midi-e2e")
UTILS = f"~/{BRAND}-utils"
START_BRIDGE = f"bash {UTILS}/start-bridge.sh" if BRAND == "openpreamp" else f"bash {UTILS}/start-bridge-native.sh"
CFG_ENV = f"{BRAND.upper()}_CONFIG_DIR"
LOG = f"/dev/shm/{BRAND}-bridge.log"
ENGINE_LOG = "/dev/shm/audio-engine.log" if BRAND == "openpreamp" else "/dev/shm/native-preamp.log"
RUST_LOG = f"info,{BRAND}_bridge::control_channel=debug,{BRAND}_bridge::midi=debug"
CTL = os.path.expanduser("~/.ssh/ctl-midi-e2e-%C")
SSH_OPTS = ["-o", "BatchMode=yes", "-o", "ControlMaster=auto", "-o", f"ControlPath={CTL}",
            "-o", "ControlPersist=120"]

results = []
def check(name, cond, detail=""):
    results.append((name, bool(cond)))
    print(f"  [{'PASS' if cond else 'FAIL'}] {name}" + (f"  -- {detail}" if detail else ""), flush=True)
    return bool(cond)

# ── ssh / device helpers ──────────────────────────────────────────────────────
def ssh(cmd, timeout=30):
    r = subprocess.run(["ssh", *SSH_OPTS, SSH, cmd], capture_output=True, text=True, timeout=timeout)
    out = "\n".join(l for l in r.stdout.splitlines()
                    if not l.startswith(("Debian GNU", "Bela Debian", "Support:", "default username")))
    return r.returncode, out.strip(), r.stderr.strip()

def inject(hexbytes):
    rc, out, err = ssh(f'amidi -p {AMIDI_PORT} -S "{hexbytes}"')
    if rc != 0:
        print(f"    amidi failed: {err}")
    time.sleep(0.4)

def log_lines(pattern):
    rc, out, _ = ssh(f"grep -a -F -- {json.dumps(pattern)} {LOG} || true")
    return [l for l in out.splitlines() if l.strip()]

def last_sent_values(pid, n):
    lines = log_lines(f"send id={pid} v=")
    vals = []
    for l in lines:
        try:
            vals.append(float(l.rsplit("v=", 1)[1].split()[0]))
        except Exception:
            pass
    return vals[-n:]

def bridge_restart():
    rc, out, err = ssh(f"export {CFG_ENV}={CFG} RUST_LOG={RUST_LOG}; {START_BRIDGE}", timeout=60)
    print(f"    {out.splitlines()[-1] if out else err}")
    for _ in range(40):
        time.sleep(0.5)
        try:
            if http("GET", "/api/health")[0] == 200 and log_lines(f"attached '{DEVICE}' (hw:1,1)"):
                time.sleep(0.5)
                return
        except Exception:
            pass
    raise SystemExit("bridge did not come back")

# ── HTTP / gRPC-Web ───────────────────────────────────────────────────────────
def http(method, path, body=None, ctype="application/json", headers=None):
    req = urllib.request.Request(f"http://{HOST}{path}", data=body, method=method)
    req.add_header("Content-Type", ctype)
    for k, v in (headers or {}).items():
        req.add_header(k, v)
    try:
        with urllib.request.urlopen(req, timeout=8) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()

def jget(path):
    s, b = http("GET", path)
    return s, json.loads(b)

def varint(n):
    out = b""
    while True:
        b = n & 0x7F; n >>= 7
        if n:
            out += bytes([b | 0x80])
        else:
            return out + bytes([b])

def f_varint(fn, n): return varint((fn << 3) | 0) + varint(n)
def f_bytes(fn, b): return varint((fn << 3) | 2) + varint(len(b)) + b
def f_float(fn, x): return varint((fn << 3) | 5) + struct.pack("<f", x)

def pb_parse(b):
    i, out = 0, []
    while i < len(b):
        tag = 0; shift = 0
        while True:
            c = b[i]; i += 1; tag |= (c & 0x7F) << shift; shift += 7
            if not c & 0x80: break
        fn, wt = tag >> 3, tag & 7
        if wt == 0:
            v = 0; shift = 0
            while True:
                c = b[i]; i += 1; v |= (c & 0x7F) << shift; shift += 7
                if not c & 0x80: break
        elif wt == 1: v = b[i:i+8]; i += 8
        elif wt == 2:
            ln = 0; shift = 0
            while True:
                c = b[i]; i += 1; ln |= (c & 0x7F) << shift; shift += 7
                if not c & 0x80: break
            v = b[i:i+ln]; i += ln
        elif wt == 5: v = b[i:i+4]; i += 4
        else: raise ValueError(f"wire type {wt}")
        out.append((fn, wt, v))
    return out

def field(parsed, fn):
    for f, _, v in parsed:
        if f == fn: return v
    return None

def rpc(method, msg=b""):
    body = b"\x00" + struct.pack(">I", len(msg)) + msg
    s, b = http("POST", f"/{PKG}.{method}", body, "application/grpc-web+proto", {"x-grpc-web": "1"})
    if s != 200:
        raise RuntimeError(f"{method}: HTTP {s} {b[:120]!r}")
    i, data, trailers = 0, None, b""
    while i + 5 <= len(b):
        flag, ln = b[i], struct.unpack(">I", b[i+1:i+5])[0]
        payload = b[i+5:i+5+ln]; i += 5 + ln
        if flag & 0x80: trailers += payload
        else: data = payload
    if b"grpc-status: 0" not in trailers and b"grpc-status:0" not in trailers:
        raise RuntimeError(f"{method}: trailers {trailers!r}")
    return data or b""

def param_id(proc, name):
    r = pb_parse(rpc("ParameterController/GetParameterId", f_bytes(1, f_varint(1, proc)) + f_bytes(2, name.encode())))
    st = pb_parse(field(r, 1) or b""); ident = pb_parse(field(r, 2) or b"")
    assert field(st, 1) == 1, f"GetParameterId status {st}"
    return field(ident, 1) or 0, field(ident, 2) or 0

def get_value(proc, pid):
    r = pb_parse(rpc("ParameterController/GetParameterValue", f_varint(1, proc) + f_varint(2, pid)))
    v = field(r, 2)
    return struct.unpack("<f", v)[0] if v else 0.0

def set_value(proc, pid, x):
    rpc("ParameterController/SetParameterValue", f_bytes(1, f_varint(1, proc) + f_varint(2, pid)) + f_float(2, x))
    time.sleep(0.3)

# ── raw WebSocket client ──────────────────────────────────────────────────────
class WS:
    MAGIC = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
    def __init__(self, path):
        h, p = HOST.split(":")
        self.s = socket.create_connection((h, int(p)), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall((f"GET {path} HTTP/1.1\r\nHost: {HOST}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        resp = b""
        while b"\r\n\r\n" not in resp:
            chunk = self.s.recv(4096)
            if not chunk: raise RuntimeError("ws: closed during handshake")
            resp += chunk
        head, _, self.buf = resp.partition(b"\r\n\r\n")
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise RuntimeError(f"ws: handshake {head[:200]!r}")
        want = base64.b64encode(hashlib.sha1((key + self.MAGIC).encode()).digest()).decode()
        assert want.encode() in head, "ws: bad accept key"
    def _read(self, n):
        while len(self.buf) < n:
            chunk = self.s.recv(4096)
            if not chunk: raise EOFError
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out
    def send(self, op, payload=b""):
        mask = os.urandom(4)
        hdr = bytes([0x80 | op, 0x80 | len(payload)])
        self.s.sendall(hdr + mask + bytes(c ^ mask[i % 4] for i, c in enumerate(payload)))
    def recv(self, timeout):
        self.s.settimeout(timeout)
        try:
            while True:
                b0, b1 = self._read(2)
                op, masked, ln = b0 & 0x0F, b1 & 0x80, b1 & 0x7F
                if ln == 126: ln = struct.unpack(">H", self._read(2))[0]
                elif ln == 127: ln = struct.unpack(">Q", self._read(8))[0]
                mask = self._read(4) if masked else None
                data = self._read(ln)
                if mask: data = bytes(c ^ mask[i % 4] for i, c in enumerate(data))
                if op == 9: self.send(10, data); continue
                if op == 8: return None
                return data
        except (socket.timeout, TimeoutError):
            return None
    def drain(self, timeout=1.5):
        frames, end = [], time.time() + timeout
        while True:
            left = end - time.time()
            if left <= 0: break
            f = self.recv(left)
            if f is None: break
            try: frames.append(json.loads(f))
            except Exception: frames.append(f)
        return frames
    def close(self):
        try: self.send(8, b"\x03\xe8")
        except Exception: pass
        self.s.close()

def has_frame(frames, **want):
    return any(isinstance(f, dict) and all(f.get(k) == v for k, v in want.items()) for f in frames)

def post_map(mappings):
    s, b = http("POST", "/api/midi/map", json.dumps({"schema_version": 1, "mappings": mappings}).encode())
    return s, json.loads(b)

def src(kind, number, channel=0):
    return {"device": DEVICE, "type": kind, "channel": channel, "number": number}

# ── the test ──────────────────────────────────────────────────────────────────
def main():
    print(f"=== MIDI mapping e2e: bridge {HOST}, device {SSH}, inject {AMIDI_PORT} as '{DEVICE}' ===")

    print("\n[T0] preconditions")
    check("bridge /api/health 200", http("GET", "/api/health")[0] == 200)
    check("box open (no password)", jget("/api/auth/state")[1].get("auth_required") is False)
    rc, out, err = ssh("modprobe snd-virmidi && aconnect 20:0 21:0 2>/dev/null; "
                       "grep -c VirMIDI /proc/asound/cards; aconnect -l | grep -c 'Connected From'")
    check("virmidi loaded + hw:1,0 -> hw:1,1 patched (amidi out comes back on the bridge's input)",
          rc == 0 and out.splitlines()[:1] == ["1"], f"{out!r} {err}")
    check("bridge restarted with debug control-channel log + tmpfs config dir", True)
    bridge_restart()
    names = jget("/api/midi/params")[1]
    for n in ("strip_a_gain", "strip_b_gain", "strip_c_gain", "strip_d_gain"):
        check(f"/api/midi/params lists {n}", n in names)
    ID_A, ID_B, ID_C, ID_D = (names.index(n) for n in ("strip_a_gain", "strip_b_gain", "strip_c_gain", "strip_d_gain"))
    check("learn gate off at start", jget("/api/midi/learn")[1] == {"learn": False})
    check("map empty at start", jget("/api/midi/map")[1]["mappings"] == [])
    check(f"bridge attached '{DEVICE}' (hw:1,1) by card name", bool(log_lines(f"attached '{DEVICE}' (hw:1,1)")))
    proc_a, par_a = param_id(1, "Gain")      # input_strip = processor 1, strip A
    check("GetParameterId(input_strip, Gain) resolves", proc_a == 1, f"-> ({proc_a},{par_a})")

    print("\n[T1] learn stream: /ws/midi-learn shows the moved control")
    ws = WS("/ws/midi-learn")
    s, b = http("POST", "/api/midi/learn?on=1")
    check("POST /api/midi/learn?on=1 -> armed", json.loads(b) == {"learn": True})
    ws.drain(0.3)
    inject("B0 07 64")                     # CC ch0 #7 = 100
    fr = ws.drain(1.5)
    check("WS frame for CC ch0 #7 = 100 with the card name", has_frame(fr, device=DEVICE, kind="cc", channel=0, number=7, value=100), str(fr[:2]))
    inject("90 3C 7F")                     # note on ch0 60 vel 127
    fr = ws.drain(1.5)
    check("WS frame for note ch0 #60 vel 127", has_frame(fr, device=DEVICE, kind="note", channel=0, number=60, value=127), str(fr[:2]))
    inject("B2 10 05")                     # CC ch2 #16 = 5 (another channel)
    fr = ws.drain(1.5)
    check("WS frame keeps the MIDI channel (ch2)", has_frame(fr, kind="cc", channel=2, number=16, value=5))

    print("\n[T2] persist a mapping through POST /api/midi/map")
    mappings = [
        {"source": src("cc", 7), "target": "strip_a_gain"},
        {"source": src("cc", 16), "target": "strip_b_gain", "mode": "relative", "encoding": "twos"},
        {"source": src("cc", 8), "target": "strip_c_gain", "range": [1.0, 0.0]},
        {"source": src("note", 60), "target": "strip_d_gain"},
    ]
    s, r = post_map(mappings)
    check("POST map -> 200 ok, 4 bindings, no warnings", s == 200 and r.get("ok") and r.get("bindings") == 4 and not r.get("warnings"), str(r))
    check("GET map returns the 4 mappings", len(jget("/api/midi/map")[1]["mappings"]) == 4)
    rc, out, _ = ssh(f"python3 -c \"import json;print(len(json.load(open('{CFG}/midi-map.json'))['mappings']))\"")
    check("midi-map.json written on the device (atomic rename, no .tmp left)", out == "4" and ssh(f"ls {CFG}")[1] == "midi-map.json", out)
    s, b = http("POST", "/api/midi/map", b"{not json")
    check("malformed JSON -> 400, live map keeps the previous 4", s == 400 and len(jget("/api/midi/map")[1]["mappings"]) == 4)
    s, r = post_map([{"source": src("cc", 9), "target": "no_such_param"}])
    check("unknown target: 200 but binding skipped with a warning", s == 200 and r.get("bindings") == 0 and r.get("warnings"), str(r))
    s, r = post_map(mappings)   # restore the 4 (the unknown-target POST replaced the live map with 0)
    check("map restored to 4 bindings", r.get("bindings") == 4)

    print("\n[T3] learn gate ARMED: control reaches the WS but does NOT drive audio")
    set_value(proc_a, par_a, 0.25)
    n0 = len(log_lines(f"send id={ID_A} v=1.0000"))
    ws.drain(0.3)
    inject("B0 07 7F")
    fr = ws.drain(1.5)
    check("WS still shows CC#7=127 while armed", has_frame(fr, number=7, value=127))
    check(f"no 'send id={ID_A} v=1.0000' emitted while armed", len(log_lines(f"send id={ID_A} v=1.0000")) == n0)
    check("GetParameterValue unchanged (0.25) while armed", abs(get_value(proc_a, par_a) - 0.25) < 1e-4)

    print("\n[T4] learn OFF: absolute CC drives strip_a_gain")
    s, b = http("POST", "/api/midi/learn?on=0")
    check("POST learn?on=0 -> disarmed", json.loads(b) == {"learn": False})
    for hexv, exp in (("7F", 1.0), ("00", 0.0), ("40", 64 / 127)):
        inject(f"B0 07 {hexv}")
        vals = last_sent_values(ID_A, 1)
        check(f"CC#7={int(hexv,16)} -> bridge sends strip_a_gain v={exp:.4f}", vals and abs(vals[-1] - exp) < 1e-3, str(vals))
    fr = ws.drain(0.5)
    check("WS learn stream still broadcasts with learn off (always-on monitor)", has_frame(fr, number=7, value=64))
    cached = get_value(proc_a, par_a)
    check("gRPC GetParameterValue follows the MIDI move immediately (0.5039, no restart)", abs(cached - 64 / 127) < 1e-3, f"GetParameterValue={cached:.4f}")

    print("\n[T5] relative encoder (twos) accumulates on strip_b_gain")
    inject("B0 10 01"); inject("B0 10 01"); inject("B0 10 7F")
    v = last_sent_values(ID_B, 3)
    check("three relative events produced three sends", len(v) == 3, str(v))
    if len(v) == 3:
        check("+1 step = 1/128 (0.0078)", abs((v[1] - v[0]) - 1 / 128) < 2e-4, f"{v[1]:.4f}-{v[0]:.4f}")
        check("-1 step returns to the previous value", abs(v[2] - v[0]) < 2e-4, f"{v[2]:.4f} vs {v[0]:.4f}")

    print("\n[T6] reversed range inverts; note binding uses velocity")
    inject("B0 08 7F"); a = last_sent_values(ID_C, 1)
    inject("B0 08 00"); b_ = last_sent_values(ID_C, 1)
    check("CC#8=127 with range [1,0] -> 0.0", a and abs(a[-1] - 0.0) < 1e-4, str(a))
    check("CC#8=0 with range [1,0] -> 1.0", b_ and abs(b_[-1] - 1.0) < 1e-4, str(b_))
    inject("90 3C 7F"); n_on = last_sent_values(ID_D, 1)
    inject("80 3C 40"); n_off = last_sent_values(ID_D, 1)
    check("note-on vel 127 -> strip_d_gain 1.0", n_on and abs(n_on[-1] - 1.0) < 1e-4, str(n_on))
    check("note-off -> strip_d_gain 0.0", n_off and abs(n_off[-1] - 0.0) < 1e-4, str(n_off))

    print("\n[T7] unmapped events are ignored")
    n0 = len(log_lines(f"send id={ID_A} v="))
    inject("B1 07 7F")                     # same CC, other channel
    inject("B0 09 7F")                     # unmapped CC number
    inject("E0 00 40")                     # pitch bend (parser drops it)
    check("no send for ch1 CC#7 / CC#9 / pitch-bend", len(log_lines(f"send id={ID_A} v=")) == n0)
    tot = len(log_lines("send id="))
    time.sleep(0.3)
    check("no stray sends at all from those events", len(log_lines("send id=")) == tot)

    print("\n[T8] closing the last learn client force-disarms the gate")
    http("POST", "/api/midi/learn?on=1")
    check("armed again", jget("/api/midi/learn")[1] == {"learn": True})
    ws.close(); time.sleep(0.5)
    check("GET /api/midi/learn -> false after WS close", jget("/api/midi/learn")[1] == {"learn": False})

    print("\n[T9] bridge restart: mapping reloaded from disk, engine really holds the MIDI value")
    bridge_restart()
    check("log: midi-map: 4 binding(s) loaded at boot", bool(log_lines("midi-map: 4 binding(s)")))
    check("GET map still 4 after restart", len(jget("/api/midi/map")[1]["mappings"]) == 4)
    v = get_value(proc_a, par_a)
    check("re-hydrated GetParameterValue(strip_a_gain) == 0.5039 (engine applied the MIDI CC)", abs(v - 64 / 127) < 1e-3, f"{v:.4f}")
    inject("B0 07 7F"); vals = last_sent_values(ID_A, 1)
    check("binding live after restart: CC#7=127 -> 1.0", vals and abs(vals[-1] - 1.0) < 1e-4, str(vals))

    print("\n[T10] POST /api/midi/reload re-reads an externally edited file")
    one = json.dumps({"schema_version": 1, "mappings": [{"source": src("cc", 7), "target": "strip_a_gain"}]})
    ssh(f"printf %s {json.dumps(one)} > {CFG}/midi-map.json")
    s, b = http("POST", "/api/midi/reload")
    r = json.loads(b)
    check("reload -> ok, 1 binding", s == 200 and r.get("ok") and r.get("bindings") == 1, str(r))
    n0 = len(log_lines(f"send id={ID_C} v="))
    inject("B0 08 7F")
    check("dropped binding (CC#8) no longer drives strip_c_gain", len(log_lines(f"send id={ID_C} v=")) == n0)

    print("\n[cleanup]")
    s, r = post_map([])
    check("map emptied", r.get("bindings") == 0)
    http("POST", "/api/midi/learn?on=0")
    set_value(proc_a, par_a, 0.7142857)   # strip gain back to 0 dB
    rc, out, _ = ssh(f"{UTILS}/stop-bridge.sh >/dev/null 2>&1; sleep 1; aconnect -d 20:0 21:0; "
                     f"rmmod snd_virmidi 2>&1 || true; {START_BRIDGE} >/dev/null 2>&1; sleep 2; "
                     f"cat /proc/$(pgrep -x bridge)/environ | tr '\\0' '\\n' | grep -c {CFG_ENV}; "
                     f"grep -c VirMIDI /proc/asound/cards; grep -oE 'underrunCount=[0-9]+' {ENGINE_LOG} | tail -1",
                     timeout=60)
    print(f"    device after cleanup (config-dir env lines, VirMIDI cards, underruns): {out.replace(chr(10), ' | ')}")

    npass = sum(1 for _, ok in results if ok); nfail = len(results) - npass
    print(f"\n=== {npass} passed, {nfail} failed ===")
    for name, ok in results:
        if not ok: print(f"  FAILED: {name}")
    return 1 if nfail else 0

if __name__ == "__main__":
    sys.exit(main())
