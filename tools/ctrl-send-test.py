#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""
ctrl-send-test.py — Phase 3 Task 2 functional / soak traffic sender.

Connects to the ControlServer on 127.0.0.1:51099 (device-local socket,
so run this ON the Bela device via ssh) and trickles a stream of 6-byte
frames to exercise the param queue while a soak is running.

Wire format (must match ControlServer.h exactly):
  6 bytes LE per frame:
    [0..1]  uint16_t  param_id   (ParamId enum value)
    [2..5]  float32   norm_val   (normalized 0..1, IEEE-754 LE)

Usage (run on the device, not the host):
  python3 ctrl-send-test.py            # trickle mode: 5 frames/s for 90 s
  python3 ctrl-send-test.py --fast     # burst mode: 200 frames/s for 10 s
  python3 ctrl-send-test.py --once     # send 3 frames then exit (smoke test)

Param ids used:
  STRIP_A_GAIN      = 10  (ParamId value, -60..+24 dB; norm 0.5 = -18 dB)
  STRIP_A_HP_ON     = 0   (bool; 1.0 = on)
  STRIP_A_HP_FREQ   = 1   (HP freq; norm 0.3 ≈ 604 Hz)
  SENDS_A_G1        = 60  (echo send gain; norm 0.0 = mute, 0.833 = 0 dB)

Exit code 0 on clean finish, 1 on connection error.
"""

import socket
import struct
import time
import sys

HOST = "127.0.0.1"
PORT = 51099

# ParamId values (must stay in sync with Params.h)
STRIP_A_GAIN    = 10
STRIP_A_HP_ON   = 0
STRIP_A_HP_FREQ = 1
SENDS_A_G1      = 60  # SENDS_A_G1 is at offset 60 in the enum

def frame(param_id: int, norm: float) -> bytes:
    """Pack a single 6-byte LE frame."""
    return struct.pack("<Hf", param_id, norm)

def make_trickle_frames():
    """Cycle through a small set of values to exercise the queue."""
    return [
        frame(STRIP_A_GAIN,    0.75),   # +6 dB  (norm 0.75 on -60..+24 range)
        frame(STRIP_A_HP_ON,   1.0),    # HP on
        frame(STRIP_A_HP_FREQ, 0.05),   # ~100 Hz
        frame(STRIP_A_GAIN,    0.5),    # -18 dB
        frame(SENDS_A_G1,      0.8333), # echo send 0 dB
        frame(SENDS_A_G1,      0.0),    # echo send mute
        frame(STRIP_A_HP_ON,   0.0),    # HP off
        frame(STRIP_A_GAIN,    0.8333), # 0 dB (unity)
    ]

def connect():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.connect((HOST, PORT))
    return s

def run_trickle(duration_s=90, rate_hz=5):
    frames = make_trickle_frames()
    interval = 1.0 / rate_hz
    t_end = time.monotonic() + duration_s
    sent = 0
    print(f"[ctrl-send-test] trickle {rate_hz} Hz for {duration_s} s → {HOST}:{PORT}")
    s = connect()
    idx = 0
    try:
        while time.monotonic() < t_end:
            f = frames[idx % len(frames)]
            s.sendall(f)
            sent += 1
            idx += 1
            time.sleep(interval)
    finally:
        s.close()
    print(f"[ctrl-send-test] done, sent {sent} frames")

def run_burst(duration_s=10, rate_hz=200):
    frames = make_trickle_frames()
    interval = 1.0 / rate_hz
    t_end = time.monotonic() + duration_s
    sent = 0
    print(f"[ctrl-send-test] burst {rate_hz} Hz for {duration_s} s → {HOST}:{PORT}")
    s = connect()
    idx = 0
    try:
        while time.monotonic() < t_end:
            f = frames[idx % len(frames)]
            s.sendall(f)
            sent += 1
            idx += 1
            time.sleep(interval)
    finally:
        s.close()
    print(f"[ctrl-send-test] done, sent {sent} frames")

def run_once():
    """Send 3 frames and exit — smoke test."""
    print(f"[ctrl-send-test] once → {HOST}:{PORT}")
    s = connect()
    # STRIP_A_GAIN to 1.0 (max, +24 dB — audible)
    s.sendall(frame(STRIP_A_GAIN, 1.0))
    time.sleep(0.1)
    # STRIP_A_GAIN back to 0.8333 (0 dB)
    s.sendall(frame(STRIP_A_GAIN, 0.8333))
    time.sleep(0.1)
    # HP off
    s.sendall(frame(STRIP_A_HP_ON, 0.0))
    s.close()
    print("[ctrl-send-test] 3 frames sent, done")

if __name__ == "__main__":
    args = sys.argv[1:]
    try:
        if "--once" in args:
            run_once()
        elif "--fast" in args:
            run_burst()
        else:
            run_trickle()
    except ConnectionRefusedError:
        print(f"[ctrl-send-test] ERROR: connection refused on {HOST}:{PORT} — is native-preamp running?")
        sys.exit(1)
    except BrokenPipeError:
        print("[ctrl-send-test] WARNING: server closed connection early")
        sys.exit(1)
