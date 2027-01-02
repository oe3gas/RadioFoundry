#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Your own texts for packet radio: what the keys 1 to 9 and 0 send to a station that connected to the radio
(docs/spec/aprs.md 9.3).

  packet_texts.py read texts.txt [--port PORT]     the radio's texts into a file (also the way to start one)
  packet_texts.py write texts.txt [--port PORT]    the file's texts into the radio

The file has a line for each key, "1 = Hello!". A key that is left out or empty sends the radio's built-in text. A line
that starts with # is a comment. A text has at most 80 characters, letters like ä, ö, ü, ß and é included.

--port is the radio's serial port: the programming cable's (COM10, /dev/ttyUSB0) or the radio's own USB one. Close other
programs that use it first. Only these ten texts change: everything else in the codeplug stays as it is, and the radio
doesn't restart. It reads the new texts the next time the list or the terminal opens.
"""
import argparse
import os
import re
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cps_client  # noqa: E402
from rfoundry import boards as rfoundryboards  # noqa: E402  (cps_client puts the package on the path)

KEY = 0x1F20                    # CODEPLUG_KEY_PACKET_TEXT: one key each, in the order of ORDER
ORDER = "1234567890"
TEXT_MAX = 80                   # PACKET_LINE_MAX
HEADER = 16
OFFSETS = (0, 0x700000)         # where boards keep the codeplug image in their data flash (cps_client.py --offset)
TYPOGRAPHIC = str.maketrans({"\u2018": "'", "\u2019": "'", "\u201a": "'", "\u201c": '"', "\u201d": '"', "\u201e": '"',
                             "\u2013": "-", "\u2014": "-", "\u2026": "...", "\u00a0": " ", "\t": " "})


class TextError(Exception):
    pass


def entries(area):
    """The settings area's entries, [(key, value)], the first of a key only (codeplug-settings.md 2)"""
    if cps_client.area_state(area) != "valid":
        return []
    hdr, n = area[5], int.from_bytes(area[6:8], "little")
    out, at = [], hdr
    while at < hdr + n:
        key, ln = int.from_bytes(area[at:at + 2], "little"), int.from_bytes(area[at + 2:at + 4], "little")
        if key not in [k for k, _ in out]:
            out.append((key, bytes(area[at + 4:at + 4 + ln])))
        at += 4 + ln
    return out


def texts_of(area):
    """{key digit: text} of the texts the radio has"""
    return {ORDER[k - KEY]: v.decode("latin-1") for k, v in entries(area) if KEY <= k < KEY + len(ORDER) and v}


def with_texts(area, texts):
    """The area with these texts in place of its own, every other key kept. None: nothing to change"""
    state = cps_client.area_state(area)
    if state == "newer":
        raise TextError("the radio's settings are of a newer version than this program knows")
    if state == "bad":
        raise TextError("the radio's settings area is damaged: nothing was written")
    if texts == texts_of(area):
        return None
    keep = [(k, v) for k, v in entries(area) if not KEY <= k < KEY + len(ORDER)]
    keep += [(KEY + i, texts[d].encode("latin-1")) for i, d in enumerate(ORDER) if texts.get(d)]
    data = b"".join(k.to_bytes(2, "little") + len(v).to_bytes(2, "little") + v for k, v in keep)
    old = bytes(area[:area[5]]) if state == "valid" else b"RFKV" + bytes([1, HEADER]) + bytes(HEADER - 6)
    if len(old) + len(data) > cps_client.SECTOR:
        raise TextError("the radio's settings area is full")
    head = old[:6] + len(data).to_bytes(2, "little") + zlib.crc32(data).to_bytes(4, "little") + old[12:]
    return (head + data).ljust(cps_client.SECTOR, b"\xff")


def parse(raw):
    """{key digit: text} from a file's bytes: UTF-8, or the code page older Windows editors write"""
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = raw.decode("cp1252", "replace")
    out = {}
    for n, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        m = re.match(r"([0-9])\s*=\s*(.*)$", line)
        if not m:
            raise TextError(f'line {n}: expected a key and its text, such as "1 = Hello!"')
        key, t = m.group(1), m.group(2).translate(TYPOGRAPHIC)
        if key in out:
            raise TextError(f"line {n}: key {key} is there twice")
        bad = sorted({c for c in t if not (" " <= c <= "~" or "\xa0" <= c <= "\xff")})
        if bad:
            raise TextError(f"line {n}: the radio can't show {' '.join(bad)}")
        if len(t) > TEXT_MAX:
            raise TextError(f"line {n}: {len(t)} characters, at most {TEXT_MAX} fit")
        out[key] = t
    return {k: t for k, t in out.items() if t}


def to_file(texts):
    head = ("# What the keys 1 to 9 and 0 send to a station that connected to the radio, at most 80 characters each.\n"
            "# An empty key sends the radio's built-in text.\n")
    return head + "".join(f"{d} = {texts.get(d, '')}".rstrip() + "\n" for d in ORDER)


def read_area(cps):
    lo, hi = cps_client.SETTINGS_AREA
    return bytes(cps.read_image([(lo, hi)])[lo:hi])


def find_area(cps, offset):
    """Sets cps.offset and returns the area. Without an offset given, it is the one where the area is found"""
    if offset is not None:
        cps.offset = offset
        return read_area(cps)
    for cps.offset in OFFSETS:
        try:
            area = read_area(cps)
        except cps_client.CpsError:
            if cps.offset == OFFSETS[-1]:
                raise
            continue
        if cps_client.area_state(area) in ("valid", "newer"):
            return area
    raise TextError("no settings found in the radio: give --offset (cps_client.py says which)")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("read", "write"))
    ap.add_argument("file")
    ap.add_argument("--port")
    ap.add_argument("--offset", type=lambda x: int(x, 0), help="where the radio keeps the codeplug, when it isn't found")
    ap.add_argument("--exec", dest="exec_cmd", help=argparse.SUPPRESS)	# tests: a command speaking the protocol
    a = ap.parse_args(argv)
    cps = None
    try:
        if a.cmd == "write":
            with open(a.file, "rb") as f:
                texts = parse(f.read())		# before the radio is touched
        cps = cps_client.open_cps(a.port, a.exec_cmd)
        area = find_area(cps, a.offset)
        if a.cmd == "read":
            if os.path.exists(a.file):
                raise TextError(f"{a.file} exists: give another name")
            with open(a.file, "w", encoding="utf-8") as f:
                f.write(to_file(texts_of(area)))
            print(f"{a.file}: {len(texts_of(area))} texts of your own")
            return 0
        new = with_texts(area, texts)
        if new is not None:
            lo, hi = cps_client.SETTINGS_AREA
            img = bytearray(b"\xff" * cps_client.IMAGE_SIZE)
            img[lo:hi] = new
            board = rfoundryboards.from_debuglink_name(cps.info()["model"])
            cps.write_image(img, [(lo, hi)], reboot=False, protect=board)
            if read_area(cps) != new:
                raise TextError("the radio has other settings now: run it again")
        print(f"{len(texts)} texts are in the radio" + ("" if new is not None else " already"))
        return 0
    except (TextError, cps_client.CpsError, OSError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    finally:
        if cps is not None:
            cps.close()


if __name__ == "__main__":
    sys.exit(main())
