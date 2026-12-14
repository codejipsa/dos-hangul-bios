# Copyright 2026 codejipsa. Licensed under the Apache License, Version 2.0.
# Unifont(16x16 점 글꼴)에서 완성형(KS X 1001) 글꼴 파일을 만든다
# HANFONT.BIN: 기호 줄 A1~AC(12줄) + 한글 줄 B0~C8(25줄), 줄마다 94자, 글자마다 32바이트(16x16)
# ENGFONT.BIN: 0~255 영문 8x16, 글자마다 16바이트 (0x20~0x7E 만 채움)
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
        if box:  # 선 그리기 문자는 가로로 두 배로 늘림
            v = 0
            for i in range(8):
                if r & (0x80 >> i):
                    v |= 0xC000 >> (i * 2)
        else:  # 나머지는 가운데에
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
