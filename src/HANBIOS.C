/* Copyright 2026 codejipsa - Licensed under the Apache License, Version 2.0
 *
 * HANBIOS: a small Korean (Hangul, KS X 1001 / EUC-KR) screen driver for DOS.
 *
 * Programs keep writing to the text screen at B800 as usual. The VGA is
 * really in 640x480 graphics mode (mode 12h):
 *   - the CPU window at B800 (32K) maps to plane offset 0..7FFF, so text
 *     writes land there and can be read back like normal text memory;
 *   - the picture is shown from plane offset 8000 (CRTC start address),
 *     400 lines tall = 25 rows of 16 pixels.
 * A timer hook redraws changed rows: two-byte Hangul with a 16x16 font,
 * everything else with the VGA ROM 8x16 font. INT 10h text functions are
 * done here on the B800 buffer.
 *
 * Build: wcl -ms -0 -os HANBIOS.C   (Open Watcom)
 * Use:   HANBIOS        (needs HANFONT.BIN next to HANBIOS.EXE)
 */
#include <dos.h>
#include <conio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>

#define COLS 80
#define ROWS 25
#define SHOWBASE 0x8000u
#define FONT_ROWS 37          /* A1..AC (12) + B0..C8 (25) */

typedef void (__interrupt __far *ISR)();

static ISR old10, old1c, old2f, old16;
static unsigned char hanMode, compOn, comp[2];
static unsigned char engMode;
static volatile unsigned char sleeping; /* 1 = HANBIOS OFF: real text mode, everything passed on */          /* 1 = English screen: no Hangul pairs (like ENG of Hangul DOS) */
static unsigned fontSeg;
static unsigned char romfont[4096];
static unsigned char shadow[COLS * ROWS * 2];
static unsigned char cur[COLS * ROWS * 2];
static volatile unsigned char busy, passthru, active, blinkOff = 1, forceAll;
static unsigned char tick, curShown, lastCurRow = 0xFF, curTop = 14, curBot = 15;

#define BDA ((unsigned char __far *)MK_FP(0x40, 0))
#define VTXT ((unsigned __far *)MK_FP(0xB800, 0))

/* ------------------------------------------------------------ vga */
static void gc(unsigned char i, unsigned char v) { outp(0x3CE, i); outp(0x3CF, v); }
static void seq(unsigned char i, unsigned char v) { outp(0x3C4, i); outp(0x3C5, v); }
static void crtc(unsigned char i, unsigned char v) { outp(0x3D4, i); outp(0x3D5, v); }

static void text_state(void)          /* CPU sees B800 as plain memory */
{
  gc(5, 0x00); gc(1, 0x00); gc(3, 0x00); gc(8, 0xFF); gc(4, 0x00);
  seq(2, 0x0F);
  gc(6, 0x0D);                          /* graphics, map B8000-BFFFF */
}

/* Real BIOS mode set. Plain INT 10h in asm: this can run inside our
 * INT 10h handler on the caller's stack (SS != DS), where int86() is unsafe. */
static unsigned r10ax;
static void real10(union REGS *r)
{
  r10ax = r->x.ax;
  passthru = 1;
  _asm {
    push bp
    push si
    push di
    push es
    push ds
    mov ax, r10ax
    int 10h
    pop ds
    pop es
    pop di
    pop si
    pop bp
  }
  passthru = 0;
}

/* Saved VGA state of our screen. Some programs (MDIR, MSET...) poke the
 * VGA ports directly as if the card were in text mode; we put it back. */
static unsigned char sMisc, sSeq[5], sCrtc[25], sAttr[5];

static unsigned char attr_rd(unsigned char i)
{
  unsigned char v;
  inp(0x3DA); outp(0x3C0, i | 0x20); v = (unsigned char)inp(0x3C1); inp(0x3DA);
  return v;
}
static void attr_wr(unsigned char i, unsigned char v)
{
  inp(0x3DA); outp(0x3C0, i | 0x20); outp(0x3C0, v); inp(0x3DA);
}

static void vga_save(void)
{
  int i;
  sMisc = (unsigned char)inp(0x3CC);
  for (i = 0; i < 5; i++) { outp(0x3C4, i); sSeq[i] = (unsigned char)inp(0x3C5); }
  for (i = 0; i < 25; i++) { outp(0x3D4, i); sCrtc[i] = (unsigned char)inp(0x3D5); }
  for (i = 0; i < 5; i++) sAttr[i] = attr_rd((unsigned char)(0x10 + i));
}

static int vga_changed(void)
{
  static const unsigned char ck[] = { 0x01, 0x07, 0x09, 0x0C, 0x0D, 0x12, 0x13, 0x14, 0x17 };
  int i;
  outp(0x3CE, 6); if (!(inp(0x3CF) & 1)) return 1;
  if ((unsigned char)inp(0x3CC) != sMisc) return 1;
  outp(0x3C4, 1); if ((unsigned char)inp(0x3C5) != sSeq[1]) return 1;
  outp(0x3C4, 4); if ((unsigned char)inp(0x3C5) != sSeq[4]) return 1;
  for (i = 0; i < (int)sizeof ck; i++) {
    outp(0x3D4, ck[i]); if ((unsigned char)inp(0x3D5) != sCrtc[ck[i]]) return 1;
  }
  if (attr_rd(0x10) != sAttr[0]) return 1;
  return 0;
}

static void vga_restore(void)
{
  int i;
  outp(0x3C4, 0); outp(0x3C5, 1);                 /* sync reset */
  outp(0x3C2, sMisc);
  for (i = 1; i < 5; i++) { outp(0x3C4, i); outp(0x3C5, sSeq[i]); }
  outp(0x3C4, 0); outp(0x3C5, 3);
  outp(0x3D4, 0x11); outp(0x3D5, sCrtc[0x11] & 0x7F);  /* unlock */
  for (i = 0; i < 25; i++) { outp(0x3D4, i); outp(0x3D5, sCrtc[i]); }
  for (i = 0; i < 5; i++) attr_wr((unsigned char)(0x10 + i), sAttr[i]);
  text_state();
  forceAll = 1;
}

static void set_mode(int clear)
{
  static union REGS r;                  /* not on the stack: SS is the caller's */
  unsigned i;
  busy = 1;
  r.x.ax = 0x0012 | (clear ? 0 : 0x80);
  real10(&r);
  crtc(0x12, 0x8F);                     /* show 400 of 480 lines */
  crtc(0x0C, (unsigned char)(SHOWBASE >> 8));
  crtc(0x0D, 0);
  vga_save();
  /* clear shown area */
  gc(6, 0x05);
  seq(2, 0x0F);
  for (i = 0; i < 32000u; i += 2) *(unsigned __far *)MK_FP(0xA000, SHOWBASE + i) = 0;
  text_state();
  for (i = 0; i < 0x4000u; i++) VTXT[i] = 0x0720;
  BDA[0x49] = 3;
  *(unsigned __far *)(BDA + 0x4A) = COLS;
  *(unsigned __far *)(BDA + 0x4C) = 4096;
  *(unsigned __far *)(BDA + 0x4E) = 0;
  for (i = 0; i < 16; i++) BDA[0x50 + i] = 0;
  *(unsigned __far *)(BDA + 0x60) = 0x0E0F;
  BDA[0x62] = 0;
  *(unsigned __far *)(BDA + 0x63) = 0x3D4;
  BDA[0x84] = ROWS - 1;
  *(unsigned __far *)(BDA + 0x85) = 16;
  memset(shadow, 0xFF, sizeof shadow);
  active = 1; forceAll = 1;
  busy = 0;
}

/* ------------------------------------------------------------ drawing */
static unsigned char glyph8(unsigned char c, int l) { return romfont[c * 16 + l]; }

static unsigned char __far *hanglyph(unsigned char hi, unsigned char lo)
{
  int row;
  if (lo < 0xA1 || lo > 0xFE) return 0;
  if (hi >= 0xA1 && hi <= 0xAC) row = hi - 0xA1;
  else if (hi >= 0xB0 && hi <= 0xC8) row = hi - 0xB0 + 12;
  else return 0;
  return (unsigned char __far *)MK_FP(fontSeg + (unsigned)(row * 94 + (lo - 0xA1)) * 2, 0);
}

static void draw_row(int row, int curCol)
{
  int p, col, l;
  const unsigned char *cells = cur + row * COLS * 2;
  unsigned base = SHOWBASE + (unsigned)row * 16 * COLS;
  for (p = 0; p < 4; p++) {
    unsigned char bit = (unsigned char)(1 << p);
    seq(2, bit);
    for (col = 0; col < COLS; ) {
      unsigned char ch = cells[col * 2], at = cells[col * 2 + 1];
      unsigned char fg = at & 15, bg = (at >> 4) & (blinkOff ? 15 : 7);
      unsigned char __far *hg = 0;
      int w = 1;
      if (!engMode && ch >= 0xA1 && col + 1 < COLS) {
        hg = hanglyph(ch, cells[col * 2 + 2]);
        if (hg) w = 2;
      }
      for (l = 0; l < 16; l++) {
        unsigned char __far *d = (unsigned char __far *)MK_FP(0xA000, base + l * COLS + col);
        unsigned char g0, g1 = 0;
        if (w == 2) { g0 = hg[l * 2]; g1 = hg[l * 2 + 1]; }
        else g0 = glyph8(ch, l);
        if (col == curCol && l >= curTop && l <= curBot) g0 = 0xFF;
        d[0] = (unsigned char)(((fg & bit) ? g0 : 0) | ((bg & bit) ? (unsigned char)~g0 : 0));
        if (w == 2) {
          unsigned char fg2 = fg, bg2 = bg;
          if (col + 1 == curCol && l >= curTop && l <= curBot) g1 = 0xFF;
          d[1] = (unsigned char)(((fg2 & bit) ? g1 : 0) | ((bg2 & bit) ? (unsigned char)~g1 : 0));
        }
      }
      col += w;
    }
  }
}

static void render(void)
{
  int row, curRow, curCol, any = 0;
  unsigned shape = *(unsigned __far *)(BDA + 0x60);
  unsigned char dirty[ROWS];
  _fmemcpy(cur, MK_FP(0xB800, 0), sizeof cur);
  if (compOn && BDA[0x51] < ROWS && BDA[0x50] < COLS - 1) {
    unsigned char *c = cur + (BDA[0x51] * COLS + BDA[0x50]) * 2;
    unsigned char at = c[1];
    at = (unsigned char)(((at & 0x0F) << 4) | ((at >> 4) & 0x0F));
    if (at == 0x00 || (at >> 4) == (at & 15)) at = 0x70;
    c[0] = comp[0]; c[1] = at; c[2] = comp[1]; c[3] = at;
  }
  if (hanMode) {                        /* little [han] mark, bottom right */
    unsigned char *c = cur + ((ROWS - 1) * COLS + COLS - 2) * 2;
    c[0] = 0xC7; c[1] = 0x1E; c[2] = 0xD1; c[3] = 0x1E;
  }
  curRow = BDA[0x51]; curCol = BDA[0x50];
  curTop = (unsigned char)((shape >> 8) & 0x1F); curBot = (unsigned char)(shape & 0x1F);
  if (curBot > 15) curBot = 15;
  if ((shape & 0x2000) || curTop > curBot || !curShown || curRow >= ROWS) { curRow = -1; curCol = -1; }
  for (row = 0; row < ROWS; row++) {
    dirty[row] = forceAll || memcmp(cur + row * 160, shadow + row * 160, 160) != 0
                 || row == curRow || row == lastCurRow;
    any |= dirty[row];
  }
  if (!any) return;
  gc(6, 0x05);                          /* map A0000-AFFFF to draw */
  for (row = 0; row < ROWS; row++)
    if (dirty[row]) {
      draw_row(row, row == curRow ? curCol : -1);
      memcpy(shadow + row * 160, cur + row * 160, 160);
    }
  text_state();
  lastCurRow = (unsigned char)curRow;
  forceAll = 0;
}

/* ------------------------------------------------------------ text bios */
static void scroll(int up, int n, unsigned char attr, int r0, int c0, int r1, int c1)
{
  int r, c, h;
  if (r1 >= ROWS) r1 = ROWS - 1;
  if (c1 >= COLS) c1 = COLS - 1;
  if (r0 > r1 || c0 > c1) return;
  h = r1 - r0 + 1;
  if (n == 0 || n > h) n = h;
  if (up) {
    for (r = r0; r <= r1 - n; r++)
      for (c = c0; c <= c1; c++) VTXT[r * COLS + c] = VTXT[(r + n) * COLS + c];
    for (r = r1 - n + 1; r <= r1; r++)
      for (c = c0; c <= c1; c++) VTXT[r * COLS + c] = ((unsigned)attr << 8) | ' ';
  } else {
    for (r = r1; r >= r0 + n; r--)
      for (c = c0; c <= c1; c++) VTXT[r * COLS + c] = VTXT[(r - n) * COLS + c];
    for (r = r0; r < r0 + n; r++)
      for (c = c0; c <= c1; c++) VTXT[r * COLS + c] = ((unsigned)attr << 8) | ' ';
  }
}

static void putch_tty(unsigned char ch)
{
  int col = BDA[0x50], row = BDA[0x51];
  if (ch == 7) return;
  if (ch == 8) { if (col) col--; }
  else if (ch == 13) col = 0;
  else if (ch == 10) row++;
  else {
    VTXT[row * COLS + col] = (VTXT[row * COLS + col] & 0xFF00) | ch;
    if (++col >= COLS) { col = 0; row++; }
  }
  if (row >= ROWS) {
    unsigned char attr = (unsigned char)(VTXT[(ROWS - 1) * COLS + (col ? col - 1 : 0)] >> 8);
    scroll(1, 1, attr ? attr : 7, 0, 0, ROWS - 1, COLS - 1);
    row = ROWS - 1;
  }
  BDA[0x50] = (unsigned char)col; BDA[0x51] = (unsigned char)row;
}

static void __interrupt __far int10(union INTPACK r)
{
  unsigned i, n;
  int row, col;
  if (passthru || sleeping) _chain_intr(old10);
  if (!active) {
    if (r.h.ah == 0 && ((r.h.al & 0x7F) == 3 || (r.h.al & 0x7F) == 2)) { set_mode(!(r.h.al & 0x80)); return; }
    _chain_intr(old10);
  }
  switch (r.h.ah) {
  case 0x00:
    if ((r.h.al & 0x7F) == 3 || (r.h.al & 0x7F) == 2 || (r.h.al & 0x7F) == 7) { set_mode(!(r.h.al & 0x80)); return; }
    active = 0;
    _chain_intr(old10);
  case 0x01: *(unsigned __far *)(BDA + 0x60) = r.w.cx; return;
  case 0x02: if (r.h.bh == 0) { BDA[0x50] = r.h.dl; BDA[0x51] = r.h.dh; } return;
  case 0x03: r.h.dl = BDA[0x50]; r.h.dh = BDA[0x51]; r.w.cx = *(unsigned __far *)(BDA + 0x60); return;
  case 0x05: return;
  case 0x06: case 0x07:
    scroll(r.h.ah == 6, r.h.al, r.h.bh, r.h.ch, r.h.cl, r.h.dh, r.h.dl); return;
  case 0x08:
    i = VTXT[BDA[0x51] * COLS + BDA[0x50]];
    r.h.al = (unsigned char)i; r.h.ah = (unsigned char)(i >> 8); return;
  case 0x09: case 0x0A:
    row = BDA[0x51]; col = BDA[0x50];
    for (n = r.w.cx, i = row * COLS + col; n && i < COLS * ROWS; n--, i++)
      VTXT[i] = r.h.ah == 9 ? (((unsigned)r.h.bl << 8) | r.h.al) : ((VTXT[i] & 0xFF00) | r.h.al);
    return;
  case 0x0E: putch_tty(r.h.al); return;
  case 0x0F: r.h.al = 3; r.h.ah = COLS; r.h.bh = 0; return;
  case 0x10:
    if (r.h.al == 0x03) { blinkOff = r.h.bl == 0; forceAll = 1; return; }
    _chain_intr(old10);
  case 0x11:
    if (r.h.al == 0x30) _chain_intr(old10);
    if (r.h.al == 0x00 || r.h.al == 0x10) {   /* user font: take the shapes */
      unsigned char __far *src = (unsigned char __far *)MK_FP(r.w.es, r.w.bp);
      unsigned h = r.h.bh, c, l;
      if (h == 0 || h > 32) return;
      for (n = r.w.cx, c = r.w.dx; n && c < 256; n--, c++, src += h)
        for (l = 0; l < 16; l++)
          romfont[c * 16 + l] = l < h ? src[l] : 0;
      forceAll = 1;
    }
    return;
  case 0x12:
    if (r.h.bl == 0x10) _chain_intr(old10);
    return;
  case 0x13: {
    unsigned char __far *s = (unsigned char __far *)MK_FP(r.w.es, r.w.bp);
    unsigned char sc = BDA[0x50], sr = BDA[0x51];
    BDA[0x50] = r.h.dl; BDA[0x51] = r.h.dh;
    for (n = r.w.cx; n; n--) {
      unsigned char ch = *s++, at = r.h.bl;
      if (r.h.al & 2) at = *s++;
      if (ch == 7 || ch == 8 || ch == 10 || ch == 13) putch_tty(ch);
      else {
        VTXT[BDA[0x51] * COLS + BDA[0x50]] = ((unsigned)at << 8) | ch;
        if (++BDA[0x50] >= COLS) { BDA[0x50] = 0; putch_tty(10); }
      }
    }
    if (!(r.h.al & 1)) { BDA[0x50] = sc; BDA[0x51] = sr; }
    return;
  }
  case 0x1A: _chain_intr(old10);
  default:
    return;
  }
}

static void __interrupt __far int1c(void)
{
  if (sleeping) _chain_intr(old1c);
  if (active && !busy) {
    unsigned char g6;
    outp(0x3CE, 6); g6 = (unsigned char)inp(0x3CF);
    (void)g6;
    if (BDA[0x49] != 3) {
      /* someone switched the card behind our back: take it again */
      set_mode(1);
      _chain_intr(old1c);
    }
    busy = 1;
    if (vga_changed()) vga_restore();
    if (++tick >= 4) { tick = 0; curShown ^= 1; }
    render();
    busy = 0;
  }
  _chain_intr(old1c);
}

static void __interrupt __far int2f(union INTPACK r)
{
  if (r.h.ah == 0xC7 && r.h.al == 0) { r.h.al = 0xFF; r.w.bx = 0x4842; return; }
  if (r.h.ah == 0xC7 && r.h.al == 1) { engMode = r.h.bl ? 1 : 0; forceAll = 1; return; }
  if (r.h.ah == 0xC7 && r.h.al == 2) {          /* BL=1: OFF (sleep), BL=0: ON */
    /* only flags here; the caller then sets mode 3 through INT 10h */
    if (r.h.bl) { sleeping = 1; active = 0; hanMode = 0; compOn = 0; }
    else { sleeping = 0; active = 0; }
    return;
  }
  _chain_intr(old2f);
}


/* ------------------------------------------------------------ hangul input */
/* Dubeolsik (2-set) Korean keyboard. Shift+Space switches Hangul/English.
 * Finished syllables are handed to programs as two KS X 1001 bytes through
 * INT 16h, as two separate keys. */
#include "HANKS.H"

/* key -> jamo: 1..19 = choseong index + 1, 101..121 = jungseong index + 101 */
static const unsigned char keyLow[26] = {
  /* a */ 7, /* b */ 118, /* c */ 15, /* d */ 12, /* e */ 4, /* f */ 6, /* g */ 19,
  /* h */ 109, /* i */ 103, /* j */ 105, /* k */ 101, /* l */ 121, /* m */ 119,
  /* n */ 114, /* o */ 102, /* p */ 106, /* q */ 8, /* r */ 1, /* s */ 3, /* t */ 10,
  /* u */ 107, /* v */ 18, /* w */ 13, /* x */ 17, /* y */ 113, /* z */ 16
};
/* choseong index -> jongseong index (0 = cannot be a final) */
static const unsigned char cho2jong[19] = { 1, 2, 4, 7, 0, 8, 16, 17, 0, 19, 20, 21, 22, 0, 23, 24, 25, 26, 27 };
/* jongseong index -> choseong index of its last part, and what stays */
static const signed char jongLast[28] = { -1, 0, 1, 9, 2, 12, 18, 3, 5, 0, 6, 7, 9, 16, 17, 18, 6, 7, 9, 9, 10, 11, 12, 14, 15, 16, 17, 18 };
static const unsigned char jongKeep[28] = { 0, 0, 0, 1, 0, 4, 4, 0, 0, 8, 8, 8, 8, 8, 8, 8, 0, 0, 17, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static const unsigned short choCompat[19] = {
  0x3131, 0x3132, 0x3134, 0x3137, 0x3138, 0x3139, 0x3141, 0x3142, 0x3143, 0x3145,
  0x3146, 0x3147, 0x3148, 0x3149, 0x314A, 0x314B, 0x314C, 0x314D, 0x314E };

static signed char hCho = -1, hJung = -1;
static unsigned char hJong;
static struct { signed char c, v; unsigned char j; } hist[8];
static unsigned char nHist;
static unsigned keyQ[32];
static unsigned char qHead, qTail;

static void qput(unsigned k) { unsigned char n = (unsigned char)((qTail + 1) & 31); if (n != qHead) { keyQ[qTail] = k; qTail = n; } }

static int jungJoin(int a, int b)
{
  if (a == 8) { if (b == 0) return 9; if (b == 1) return 10; if (b == 20) return 11; }
  if (a == 13) { if (b == 4) return 14; if (b == 5) return 15; if (b == 20) return 16; }
  if (a == 18 && b == 20) return 19;
  return -1;
}

static int jongJoin(int j, int c)
{
  if (j == 1 && c == 9) return 3;
  if (j == 4) { if (c == 12) return 5; if (c == 18) return 6; }
  if (j == 8) {
    if (c == 0) return 9; if (c == 6) return 10; if (c == 7) return 11; if (c == 9) return 12;
    if (c == 16) return 13; if (c == 17) return 14; if (c == 18) return 15;
  }
  if (j == 17 && c == 9) return 18;
  return -1;
}

/* the KS X 1001 bytes of what is being typed now; 0 if none */
static int han_bytes(unsigned char *o)
{
  unsigned u;
  if (hCho < 0 && hJung < 0) return 0;
  if (hCho >= 0 && hJung >= 0) {
    unsigned lo = 0, hi = 2350;
    u = 0xAC00 + ((unsigned)hCho * 21 + (unsigned)hJung) * 28 + hJong;
    while (lo < hi) {
      unsigned m = (lo + hi) >> 1;
      if (ksHan[m] < u) lo = m + 1; else hi = m;
    }
    if (lo < 2350 && ksHan[lo] == u) {
      o[0] = (unsigned char)(0xB0 + lo / 94); o[1] = (unsigned char)(0xA1 + lo % 94);
      return 1;
    }
    o[0] = 0xA1; o[1] = 0xDA;           /* not in the 2,350: show a mark */
    return 1;
  }
  u = hCho >= 0 ? choCompat[hCho] : 0x314F + hJung;
  o[0] = 0xA4; o[1] = (unsigned char)(0xA1 + (u - 0x3131));
  return 1;
}

static void han_show(void) { compOn = (unsigned char)han_bytes(comp); }

static void han_commit(void)
{
  static unsigned char b[2];            /* not on the stack: SS is the caller's */
  if (han_bytes(b)) { qput(b[0]); qput(b[1]); }
  hCho = -1; hJung = -1; hJong = 0; nHist = 0;
  han_show();
}

static void han_push(void)
{
  if (nHist < 8) { hist[nHist].c = hCho; hist[nHist].v = hJung; hist[nHist].j = hJong; nHist++; }
}

static void han_key(int jamo)
{
  if (jamo < 100) {                     /* consonant */
    int c = jamo - 1, t;
    if (hJung >= 0 && hCho >= 0) {
      if (hJong == 0 && cho2jong[c]) { han_push(); hJong = cho2jong[c]; han_show(); return; }
      if (hJong && (t = jongJoin(hJong, c)) >= 0) { han_push(); hJong = (unsigned char)t; han_show(); return; }
    }
    han_commit(); han_push(); hCho = (signed char)c;
  } else {                              /* vowel */
    int v = jamo - 101, t;
    if (hJong) {                        /* last consonant moves to the next syllable */
      int nc = jongLast[hJong];
      hJong = jongKeep[hJong];
      han_commit(); hCho = (signed char)nc; han_push(); hJung = (signed char)v;
    } else if (hJung >= 0) {
      if ((t = jungJoin(hJung, v)) >= 0) { han_push(); hJung = (signed char)t; }
      else { han_commit(); han_push(); hJung = (signed char)v; }
    } else { han_push(); hJung = (signed char)v; }
  }
  han_show();
}

static void han_handle(unsigned k)
{
  unsigned char a = (unsigned char)k;
  if (a == ' ' && (BDA[0x17] & 3)) { han_commit(); hanMode ^= 1; return; }
  if (hanMode && ((a >= 'a' && a <= 'z') || (a >= 'A' && a <= 'Z'))) {
    int j = keyLow[(a | 0x20) - 'a'];
    if (a >= 'A' && a <= 'Z') {          /* shifted keys */
      if (a == 'Q') j = 9; else if (a == 'W') j = 14; else if (a == 'E') j = 5;
      else if (a == 'R') j = 2; else if (a == 'T') j = 11;
      else if (a == 'O') j = 104; else if (a == 'P') j = 108;
    }
    han_key(j);
    return;
  }
  if (a == 8 && (hCho >= 0 || hJung >= 0)) {   /* backspace takes back one jamo */
    if (nHist) { nHist--; hCho = hist[nHist].c; hJung = hist[nHist].v; hJong = hist[nHist].j; }
    else { hCho = -1; hJung = -1; hJong = 0; }
    han_show();
    return;
  }
  han_commit();
  qput(k);
}

static unsigned kIn, kOut, kFl;
static void old16_call(void)
{
  _asm {
    mov ax, kIn
    pushf
    call dword ptr old16
    mov kOut, ax
    pushf
    pop ax
    mov kFl, ax
  }
}

static void __interrupt __far int16(union INTPACK r)
{
  unsigned char f = r.h.ah;
  if (sleeping) _chain_intr(old16);
  if (f == 0x00 || f == 0x10) {
    while (qHead == qTail) { kIn = (unsigned)f << 8; old16_call(); han_handle(kOut); }
    r.w.ax = keyQ[qHead]; qHead = (unsigned char)((qHead + 1) & 31);
    return;
  }
  if (f == 0x01 || f == 0x11) {
    for (;;) {
      if (qHead != qTail) { r.w.ax = keyQ[qHead]; r.w.flags &= ~0x40; return; }
      kIn = (unsigned)f << 8; old16_call();
      if (kFl & 0x40) { r.w.flags |= 0x40; return; }
      kIn = (unsigned)(f - 1) << 8; old16_call(); han_handle(kOut);
    }
  }
  _chain_intr(old16);
}

/* ------------------------------------------------------------ install */
unsigned long rom_font_ptr(void);
#pragma aux rom_font_ptr = \
  "push bp" "mov ax,1130h" "mov bh,6" "int 10h" "mov dx,es" "mov ax,bp" "pop bp" \
  value [dx ax] modify [bx cx es];

static void say(const char *m)
{
  union REGS r;
  for (; *m; m++) { r.h.ah = 2; r.h.dl = *m; int86(0x21, &r, &r); }
}

static int load_font(const char *exe)
{
  char path[128];
  char *p;
  int fd;
  unsigned seg, got, i;
  unsigned long need = (unsigned long)FONT_ROWS * 94 * 32;
  strcpy(path, exe);
  p = strrchr(path, '\\');
  if (p) p[1] = 0; else path[0] = 0;
  strcat(path, "HANFONT.BIN");
  if (_dos_open(path, O_RDONLY, &fd)) {
    if (_dos_open("HANFONT.BIN", O_RDONLY, &fd)) return 0;
  }
  if (_dos_allocmem((unsigned)((need + 15) >> 4), &seg)) { _dos_close(fd); return 0; }
  fontSeg = seg;
  for (i = 0; i < (unsigned)((need + 1023) >> 10); i++) {
    _dos_read(fd, MK_FP(seg + i * 64, 0), 1024, &got);
    if (got < 1024) break;
  }
  _dos_close(fd);
  return 1;
}

int main(int argc, char **argv)
{
  union REGS r;
  unsigned char __far *f;
  unsigned i, keep, maxp;
  int stackmark;
  char exe[128];

  strncpy(exe, argv[0], sizeof exe - 1); exe[sizeof exe - 1] = 0;
  keep = (unsigned)(FP_SEG((void __far *)romfont) - _psp) + (((unsigned)&stackmark + 512u) >> 4) + 1;

  r.x.ax = 0xC700;
  int86(0x2F, &r, &r);
  if (r.h.al == 0xFF && r.x.bx == 0x4842) {
    if (argc > 1) {
      char c = argv[1][0] == '/' || argv[1][0] == '-' ? argv[1][1] : argv[1][0];
      if ((c == 'o' || c == 'O') && argv[1][1 + (argv[1][0] == '/' || argv[1][0] == '-')] != 0) {
        char d = argv[1][2 + (argv[1][0] == '/' || argv[1][0] == '-')];
        r.x.ax = 0xC702; r.h.bl = (unsigned char)(d == 'f' || d == 'F');
        if (r.h.bl) say("HANBIOS OFF (HANBIOS ON = Hangul again)\r\n");
        int86(0x2F, &r, &r);
        { union REGS m; m.x.ax = 0x0003; int86(0x10, &m, &m); }
        if (!r.h.bl) say("\xC7\xD1\xB1\xDB \xB9\xD9\xC0\xCC\xBF\xC0\xBD\xBA ON (C) \xC4\xDA\xB5\xE5\xC1\xFD\xBB\xE7\r\n");
        return 0;
      }
      if (c == 'e' || c == 'E' || c == 'h' || c == 'H') {
        r.x.ax = 0xC701; r.h.bl = (unsigned char)(c == 'e' || c == 'E');
        int86(0x2F, &r, &r);
        say(r.h.bl ? "HANBIOS: English screen (HAN = back to Hangul)\r\n"
                   : "HANBIOS: Hangul screen\r\n");
        return 0;
      }
    }
    say("HANBIOS is already loaded.\r\n");
    return 1;
  }
  _dos_setblock(keep, _psp, &maxp);
  if (!load_font(exe)) {
    say("HANBIOS: HANFONT.BIN not found or no memory.\r\n");
    return 1;
  }
  f = (unsigned char __far *)rom_font_ptr();
  for (i = 0; i < 4096; i++) romfont[i] = f[i];
  /* Korean DOS line characters live in the low control codes */
  {
    static const unsigned char lc[][2] = {   /* code, U D L R bits */
      {0x01, 0x6}, {0x02, 0xA}, {0x03, 0x5}, {0x04, 0x9}, {0x05, 0x3},
      {0x06, 0xC}, {0x10, 0xF}, {0x15, 0xB}, {0x16, 0xE}, {0x17, 0xD},
      {0x19, 0x7}
    };
    unsigned k, l;
    for (k = 0; k < sizeof lc / 2; k++) {
      unsigned char *g = romfont + lc[k][0] * 16, m = lc[k][1];
      for (l = 0; l < 16; l++) {
        unsigned char v = 0;
        if ((m & 1) && l <= 7) v |= 0x10;
        if ((m & 2) && l >= 7) v |= 0x10;
        if (l == 7) { if (m & 8) v |= 0xF0; if (m & 4) v |= 0x1F; }
        g[l] = v;
      }
    }
  }

  say("HANBIOS 1.0 - Hangul screen for DOS (c) 2026 codejipsa\r\n");

  old10 = _dos_getvect(0x10);
  old1c = _dos_getvect(0x1C);
  old2f = _dos_getvect(0x2F);
  old16 = _dos_getvect(0x16);
  set_mode(1);
  _dos_setvect(0x10, (ISR)int10);
  _dos_setvect(0x2F, (ISR)int2f);
  _dos_setvect(0x1C, int1c);
  _dos_setvect(0x16, (ISR)int16);

  {
    static const char msg[] = "\xC7\xD1\xB1\xDB \xB9\xD9\xC0\xCC\xBF\xC0\xBD\xBA \xC4\xD1\xC1\xFC! (HANBIOS) (C) \xC4\xDA\xB5\xE5\xC1\xFD\xBB\xE7\r\n";
    for (i = 0; msg[i]; i++) { r.h.ah = 0x0E; r.h.al = msg[i]; r.h.bh = 0; int86(0x10, &r, &r); }
  }

  _dos_keep(0, keep);
  return 0;
}
