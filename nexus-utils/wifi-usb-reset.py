#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""wifi-usb-reset: re-enumerate a hung USB Wi-Fi dongle, the way unplugging it does.

Why (2026-11-19): the RTL8822BU dongle (rtw_8822bu) sometimes stops reconnecting after a drop
("wlan0: authentication with ... timed out") and stays dead until it is physically replugged; the audio
keeps running, only the web UI is lost. Re-authorizing the USB device is that replug, done from sysfs.

Rules this process follows, because of the RT engine on the same box (see CLAUDE.md, SD-card logging and
the process-launch underruns):
  - ONE long-lived process that NEVER forks: no ping/iw/ip subprocess. Process launches on this device
    line up with engine underruns. The ping is a raw ICMP socket, the reset is a sysfs write.
  - Pinned to core 0 by its unit (the audio and siren cores are isolated), idle almost all the time.
  - Logs only on events (stderr -> journal), never per check.

Check every CHECK_S: wlan0 up AND the default gateway answers an ICMP echo. FAIL_LIMIT consecutive
failures -> reset the dongle, then wait HOLDOFF_S before judging again (association + DHCP take time).
"""
import os
import socket
import struct
import sys
import time

IFACE = os.environ.get("WIFI_WATCHDOG_IFACE", "wlan0")
CHECK_S = float(os.environ.get("WIFI_WATCHDOG_CHECK_S", "15"))
FAIL_LIMIT = int(os.environ.get("WIFI_WATCHDOG_FAILS", "4"))      # ~1 min down before a reset
HOLDOFF_S = float(os.environ.get("WIFI_WATCHDOG_HOLDOFF_S", "90"))
PING_TIMEOUT_S = 2.0
# The dongle, to find it even when wlan0 is gone (driver wedged): Realtek RTL88x2bu.
USB_IDS = {("0bda", "b812")}


def log(msg):
    print(f"wifi-watchdog: {msg}", file=sys.stderr, flush=True)


def read(path):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return None


def iface_up():
    return read(f"/sys/class/net/{IFACE}/operstate") == "up"


def default_gateway():
    try:
        with open("/proc/net/route") as f:
            next(f)
            for line in f:
                p = line.split()
                if p[0] == IFACE and p[1] == "00000000" and int(p[3], 16) & 2:
                    return socket.inet_ntoa(struct.pack("<L", int(p[2], 16)))
    except (OSError, StopIteration, ValueError, IndexError):
        pass
    return None


def checksum(b):
    if len(b) % 2:
        b += b"\0"
    s = sum(struct.unpack(f"!{len(b) // 2}H", b))
    s = (s >> 16) + (s & 0xFFFF)
    s += s >> 16
    return ~s & 0xFFFF


_seq = 0


def ping(host):
    global _seq
    _seq = (_seq + 1) & 0xFFFF
    ident = os.getpid() & 0xFFFF
    payload = b"openpreamp-wifi-watchdog"
    hdr = struct.pack("!BBHHH", 8, 0, 0, ident, _seq)
    pkt = struct.pack("!BBHHH", 8, 0, checksum(hdr + payload), ident, _seq) + payload
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_ICMP) as s:
            s.settimeout(PING_TIMEOUT_S)
            s.sendto(pkt, (host, 0))
            deadline = time.monotonic() + PING_TIMEOUT_S
            while True:
                left = deadline - time.monotonic()
                if left <= 0:
                    return False
                s.settimeout(left)
                data, addr = s.recvfrom(1024)
                ihl = (data[0] & 0x0F) * 4
                t, _, _, rid, rseq = struct.unpack("!BBHHH", data[ihl:ihl + 8])
                if t == 0 and rid == ident and rseq == _seq and addr[0] == host:
                    return True
    except OSError:
        return False


def dongle_paths():
    """sysfs dirs of the dongle's USB device (e.g. /sys/bus/usb/devices/1-1)."""
    out = []
    dev = os.path.realpath(f"/sys/class/net/{IFACE}/device")   # .../1-1/1-1:1.0
    if os.path.isdir(dev):
        parent = os.path.dirname(dev)
        if os.path.exists(os.path.join(parent, "authorized")):
            out.append(parent)
    base = "/sys/bus/usb/devices"
    for name in sorted(os.listdir(base)) if os.path.isdir(base) else []:
        d = os.path.join(base, name)
        ids = (read(os.path.join(d, "idVendor")), read(os.path.join(d, "idProduct")))
        if ids in USB_IDS and d not in out and os.path.realpath(d) not in [os.path.realpath(o) for o in out]:
            out.append(d)
    return out


def reset_dongle():
    paths = dongle_paths()
    if not paths:
        log("no dongle found on USB, nothing to reset")
        return
    for d in paths:
        auth = os.path.join(d, "authorized")
        try:
            with open(auth, "w") as f:
                f.write("0")
            time.sleep(2)
            with open(auth, "w") as f:
                f.write("1")
            log(f"dongle re-authorized ({os.path.basename(d)})")
        except OSError as e:
            log(f"reset of {d} failed: {e}")


def main():
    if "--reset-now" in sys.argv:
        reset_dongle()
        return
    log(f"watching {IFACE}: check {CHECK_S:.0f} s, reset after {FAIL_LIMIT} failures, holdoff {HOLDOFF_S:.0f} s")
    fails = 0
    while True:
        gw = default_gateway() if iface_up() else None
        ok = gw is not None and ping(gw)
        if ok:
            if fails >= 2:
                log("link back")
            fails = 0
        else:
            fails += 1
            if fails == 2:
                log(f"link down ({'no gateway / interface down' if gw is None else 'gateway ' + gw + ' silent'})")
            if fails >= FAIL_LIMIT:
                log("resetting the dongle")
                reset_dongle()
                fails = 0
                time.sleep(HOLDOFF_S)
                continue
        time.sleep(CHECK_S)


if __name__ == "__main__":
    main()
