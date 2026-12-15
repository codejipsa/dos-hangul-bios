# Copyright 2026 codejipsa. Licensed under the Apache License, Version 2.0.
# 2026-12-15: builds the KS X 1001 (Wansung) font files from GNU Unifont 16x16 glyphs
# HANFONT.BIN: symbol rows A1-AC (12 rows) + Hangul rows B0-C8 (25 rows), 94 chars per row, 32 bytes (16x16) per char
# ENGFONT.BIN: codes 0-255 as 8x16, 16 bytes per char (only 0x20-0x7E filled)
import gzip, sys
from pathlib import Path

hexgz, outdir = Path(sys.argv[1]), Path(sys.argv[2])
glyph = {}
with gzip.open(hexgz, "rt", encoding="ascii") as f:
    for ln in f:
        cp, bits = ln.strip().split(":")
        glyph[int(cp, 16)] = bits


def wide(cp):
    b = glyph.get(cp)
    if b is None:
        return None
    if len(b) == 64:  # 16x16
        return bytes.fromhex(b)
    rows = bytes.fromhex(b)  # 8x16 -> 16x16
    out = bytearray()
    box = 0x2500 <= cp <= 0x257F or 0x2580 <= cp <= 0x259F
    for r in rows:
        if box:  # 2026-12-15: box drawing characters are stretched to double width
            v = 0
            for i in range(8):
                if r & (0x80 >> i):
                    v |= 0xC000 >> (i * 2)
        else:  # 2026-12-15: other glyphs are centered
            v = r << 4
        out += v.to_bytes(2, "big")
    return bytes(out)


ROWS = list(range(0xA1, 0xAD)) + list(range(0xB0, 0xC9))
han, miss = bytearray(), 0
for hi in ROWS:
    for lo in range(0xA1, 0xFF):
        try:
            ch = bytes([hi, lo]).decode("euc-kr")
            g = wide(ord(ch))
        except UnicodeDecodeError:
            g = None
        if g is None:
            g = bytes(32)
            if hi >= 0xB0:
                miss += 1
        han += g
eng = bytearray()
for c in range(256):
    b = glyph.get(c) if 0x20 <= c < 0x7F else None
    eng += bytes.fromhex(b) if b and len(b) == 32 else bytes(16)
(outdir / "HANFONT.BIN").write_bytes(han)
(outdir / "ENGFONT.BIN").write_bytes(eng)
print("한글 글꼴", len(han), "바이트, 빠진 한글", miss, "/ 영문", len(eng))
