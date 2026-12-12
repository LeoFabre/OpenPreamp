#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
"""desktop/scripts/appcast.py — the self-update feed (src/Updater.h). Needs `cryptography`.

  appcast.py keygen
      A new Ed25519 key pair: the PRIVATE key (base64 seed, goes in the CI secret OPENPREAMP_UPDATE_KEY and
      in your password manager, nowhere else) and the PUBLIC key (repo variable OPENPREAMP_UPDATE_PUBKEY).
  appcast.py write --os macos|windows --file <pkg|setup.exe> --version X.Y.Z --url <download URL> --out <xml>
      Signs the file with $OPENPREAMP_UPDATE_KEY and writes a one-item appcast (Sparkle 2 / WinSparkle
      read the same format). Refuses when $OPENPREAMP_UPDATE_PUBKEY is set and is not the key's public half.
  appcast.py self-test

Sparkle and WinSparkle both check a raw Ed25519 signature over the whole file, base64, in
enclosure/@sparkle:edSignature, against the base64 32-byte public key compiled into the app.
"""
import base64, email.utils, os, sys, tempfile
from xml.sax.saxutils import quoteattr, escape

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives import serialization

RAW = dict(encoding=serialization.Encoding.Raw, format=serialization.PublicFormat.Raw)
# Windows: the update runs the Inno installer quietly, then relaunches the app (/UPDATE=1, see OpenPreamp.iss).
WIN_ARGS = "/SILENT /SP- /NOCANCEL /UPDATE=1"


def b64(b): return base64.b64encode(b).decode()


def load_key(seed_b64):
    seed = base64.b64decode(seed_b64.strip(), validate=True)
    if len(seed) != 32: sys.exit("OPENPREAMP_UPDATE_KEY must be a base64 32-byte Ed25519 seed")
    return Ed25519PrivateKey.from_private_bytes(seed)


def public_b64(key): return b64(key.public_key().public_bytes(**RAW))


def appcast(os_name, data, version, url, signature):
    attrs = {"url": url, "length": str(len(data)), "type": "application/octet-stream",
             "sparkle:edSignature": signature}
    extra = ""
    if os_name == "macos":
        attrs["sparkle:installationType"] = "package"   # a bare, signed + notarized .pkg; asks for admin rights
        extra = "      <sparkle:minimumSystemVersion>11.0</sparkle:minimumSystemVersion>\n"
    else:
        attrs["sparkle:os"] = "windows"
        attrs["sparkle:installerArguments"] = WIN_ARGS
    enclosure = " ".join(f"{k}={quoteattr(v)}" for k, v in attrs.items())
    v = escape(version)
    return f"""<?xml version="1.0" encoding="utf-8"?>
<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle">
  <channel>
    <title>OpenPreamp</title>
    <item>
      <title>OpenPreamp {v}</title>
      <pubDate>{email.utils.formatdate(usegmt=True)}</pubDate>
      <sparkle:version>{v}</sparkle:version>
      <sparkle:shortVersionString>{v}</sparkle:shortVersionString>
{extra}      <enclosure {enclosure}/>
    </item>
  </channel>
</rss>
"""


def write(args):
    opts = dict(zip(args[::2], args[1::2]))
    need = ["--os", "--file", "--version", "--url", "--out"]
    if len(args) != 10 or any(k not in opts for k in need) or opts["--os"] not in ("macos", "windows"):
        sys.exit(__doc__)
    if not os.environ.get("OPENPREAMP_UPDATE_KEY"): sys.exit("OPENPREAMP_UPDATE_KEY is not set")
    key = load_key(os.environ["OPENPREAMP_UPDATE_KEY"])
    expected = os.environ.get("OPENPREAMP_UPDATE_PUBKEY", "").strip()
    if expected and expected != public_b64(key):
        sys.exit("OPENPREAMP_UPDATE_KEY does not match OPENPREAMP_UPDATE_PUBKEY: the apps would refuse this update")
    data = open(opts["--file"], "rb").read()
    xml = appcast(opts["--os"], data, opts["--version"], opts["--url"], b64(key.sign(data)))
    open(opts["--out"], "w", encoding="utf-8").write(xml)
    print(f"{opts['--out']}: {opts['--version']}, {len(data)} bytes, signed")


def self_test():
    import xml.etree.ElementTree as ET
    key = Ed25519PrivateKey.generate()
    seed = b64(key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                                 serialization.NoEncryption()))
    pub = public_b64(load_key(seed))
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "OpenPreamp-9.9.9-setup.exe")
        open(f, "wb").write(os.urandom(4096))
        for os_name in ("macos", "windows"):
            out = os.path.join(d, f"appcast-{os_name}.xml")
            os.environ.update(OPENPREAMP_UPDATE_KEY=seed, OPENPREAMP_UPDATE_PUBKEY=pub)
            write(["--os", os_name, "--file", f, "--version", "9.9.9", "--url", "https://x/a&b", "--out", out])
            enc = ET.parse(out).find("channel/item/enclosure")
            ns = "{http://www.andymatuschak.org/xml-namespaces/sparkle}"
            sig = base64.b64decode(enc.get(ns + "edSignature"))
            data = open(f, "rb").read()
            Ed25519PublicKey.from_public_bytes(base64.b64decode(pub)).verify(sig, data)   # raises if wrong
            assert enc.get("url") == "https://x/a&b" and enc.get("length") == str(len(data))
            assert (enc.get(ns + "os") == "windows") == (os_name == "windows")
        os.environ["OPENPREAMP_UPDATE_PUBKEY"] = public_b64(Ed25519PrivateKey.generate())
        try:
            write(["--os", "macos", "--file", f, "--version", "1", "--url", "u", "--out", out])
            raise AssertionError("a mismatched public key was accepted")
        except SystemExit as e:
            assert "does not match" in str(e)
    print("appcast.py self-test: OK")


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    if cmd == "keygen":
        k = Ed25519PrivateKey.generate()
        print("PRIVATE (secret OPENPREAMP_UPDATE_KEY):",
              b64(k.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                                  serialization.NoEncryption())))
        print("PUBLIC  (variable OPENPREAMP_UPDATE_PUBKEY):", public_b64(k))
    elif cmd == "write": write(sys.argv[2:])
    elif cmd == "self-test": self_test()
    else: sys.exit(__doc__)
