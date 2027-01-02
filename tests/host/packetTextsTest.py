#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""tools/packet_texts.py against cpsSim: texts written and read back, the radio's other keys untouched, and the files it
refuses. Run by `make -C tests/host`."""
import contextlib
import io
import os
import shlex
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import cps_client  # noqa: E402
import packet_texts  # noqa: E402

failures = 0


def check(cond, what):
    global failures
    if not cond:
        print(f"FAIL {what}")
        failures += 1


def area_of(entries, hdr=16):
    data = b"".join(k.to_bytes(2, "little") + len(v).to_bytes(2, "little") + v for k, v in entries)
    head = b"RFKV" + bytes([1, hdr]) + len(data).to_bytes(2, "little") + zlib.crc32(data).to_bytes(4, "little")
    return (head.ljust(hdr, b"\x5a") + data).ljust(4096, b"\xff")


def refuses(what, fn, *args):
    try:
        fn(*args)
        check(False, what)
    except packet_texts.TextError:
        pass


def run(*args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        code = packet_texts.main(list(args))
    return code, out.getvalue()


OTHERS = [(0x0001, b"\x01\x02\x03\x00"), (0x1F10, bytes(range(32))), (0x1F2A, b"next family")]

# The file
p = packet_texts.parse
check(p("# a comment\n\n1 = Grüß Gott\r\n0=73\n2 =\n".encode()) == {"1": "Grüß Gott", "0": "73"}, "a file")
check(p("\ufeff3 = „Ja“ – gut…\n".encode()) == {"3": '"Ja" - gut...'}, "typographic characters")
check(p("4 = später\n".encode("cp1252")) == {"4": "später"}, "a file in the old Windows code page")
check(p(packet_texts.to_file({"1": "a", "0": "b"}).encode()) == {"1": "a", "0": "b"}, "what read writes")
refuses("no key", p, b"Hello\n")
refuses("a key twice", p, b"1 = a\n1 = b\n")
refuses("81 characters", p, b"1 = " + b"x" * 81)
refuses("a character the radio can't show", p, "1 = \u4f60".encode())
check(len(p(b"1 = " + b"x" * 80)["1"]) == 80, "80 characters")

# The area
new = packet_texts.with_texts(area_of(OTHERS, 20), {"1": "ä", "0": "b"})
check(cps_client.area_state(new) == "valid" and new[5] == 20 and new[12:20] == b"\x5a" * 8, "the header kept")
check(packet_texts.entries(new) == OTHERS + [(0x1F20, b"\xe4"), (0x1F29, b"b")], "the other keys kept")
check(packet_texts.with_texts(new, {"1": "ä", "0": "b"}) is None, "nothing to change")
check(packet_texts.entries(packet_texts.with_texts(new, {})) == OTHERS, "texts taken out")
newer = bytearray(new)
newer[4] = 2
refuses("a newer area", packet_texts.with_texts, bytes(newer), {"1": "x"})
newer[4] = 0
refuses("a damaged area", packet_texts.with_texts, bytes(newer), {"1": "x"})
refuses("a full area", packet_texts.with_texts, area_of([(0x0100, bytes(4060))]), {"1": "x" * 30})

# A radio
with tempfile.TemporaryDirectory(prefix="rfoundry texts ") as d:
    dump, src, back = (os.path.join(d, n) for n in ("flash.bin", "texts.txt", "back.txt"))
    sim = os.path.join(HERE, "cpsSim")
    subprocess.run([sim, "--populate", "--dump", dump], stdin=subprocess.DEVNULL, check=True)
    link = f"{shlex.quote(sim)} --image {shlex.quote(dump)} --dump {shlex.quote(dump)}"
    with open(src, "w", encoding="utf-8") as f:
        f.write("1 = Grüße aus Wien\n0 = 73!\n")
    code, out = run("write", src, "--exec", link)
    check(code == 1 and "--offset" in out, "a radio without the area: said so")
    lo, hi = cps_client.SETTINGS_AREA
    img = bytearray(open(dump, "rb").read())
    img[lo:hi] = area_of(OTHERS)
    open(dump, "wb").write(img)
    code, out = run("write", src, "--exec", link)
    check(code == 0 and "2 texts" in out, f"written: {out}")
    after = open(dump, "rb").read()
    check(packet_texts.entries(after[lo:hi]) == OTHERS + [(0x1F20, "Grüße aus Wien".encode("latin-1")), (0x1F29, b"73!")],
          "in the radio, its other keys too")
    check(after[0x80:0x6060] == img[0x80:0x6060] and after[0x9B000:0xAEE60] == img[0x9B000:0xAEE60], "the codeplug untouched")
    code, out = run("write", src, "--exec", link)
    check(code == 0 and "already" in out, "again: nothing to do")
    check(run("read", back, "--exec", link)[0] == 0 and p(open(back, "rb").read()) == {"1": "Grüße aus Wien", "0": "73!"}, "read back")
    check(run("read", back, "--exec", link)[0] == 1, "a file is not written over")

print("# packetTextsTest " + ("FAILED" if failures else "PASSED"))
sys.exit(1 if failures else 0)
