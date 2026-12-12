/*
 * BoscoVNA by DA6BOC: commands on the USB serial port, compatible with the NanoVNA shell
 * so that NanoVNA-Saver and similar programs work:
 *   info, version, help, sweep [start stop [points]], frequencies, data [0|1],
 *   scan start stop [points [mask]], pause, resume, touchstone [1|2], cal
 * Each line is echoed, the output follows, then the prompt "ch> ".
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include "ui.h"
#include "hw.h"
#include "usb.h"

static char line[96];
static int len;

static void out(const char *s) { usb_puts(s); }
static void outf(float v) {                 /* like %f with 9 decimals, enough for S parameters */
  char b[24], *p = b;
  if (v < 0) { *p++ = '-'; v = -v; }
  uint32_t ip = (uint32_t)v;
  float fr = v - (float)ip;
  p = fmt_int(p, (int32_t)ip);
  *p++ = '.';
  for (int k = 0; k < 9; k++) { fr *= 10; int d = (int)fr; if (d > 9) d = 9; *p++ = (char)('0' + d); fr -= d; }
  *p = 0;
  out(b);
}
static void outu(uint32_t v) { char b[12], *p = b + 11; *p = 0; do { *--p = (char)('0' + v % 10); v /= 10; } while (v); out(p); }

/* small number parser (no C library): 145000000, 14.2M, 7100k, 1.4e8, 0b110, 0x6 */
static double parse_num(const char *s, const char **end) {
  double v = 0, sc = 1; int neg = 0;
  if (*s == '-') { neg = 1; s++; }
  if (s[0] == '0' && (s[1] == 'b' || s[1] == 'x')) {
    int base = s[1] == 'b' ? 2 : 16; s += 2;
    for (;; s++) {
      int d = (*s >= '0' && *s <= '9') ? *s - '0' : (*s >= 'a' && *s <= 'f') ? *s - 'a' + 10 : (*s >= 'A' && *s <= 'F') ? *s - 'A' + 10 : 99;
      if (d >= base) break;
      v = v * base + d;
    }
  } else {
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { sc /= 10; v += (*s++ - '0') * sc; } }
    if (*s == 'e' || *s == 'E') {
      s++; int en = 0, ex = 0;
      if (*s == '-') { en = 1; s++; } else if (*s == '+') s++;
      while (*s >= '0' && *s <= '9') ex = ex * 10 + (*s++ - '0');
      while (ex--) v = en ? v / 10 : v * 10;
    }
  }
  if (end) *end = s;
  return neg ? -v : v;
}
static int atoi(const char *s) { return (int)parse_num(s, 0); }
static uint32_t parse_freq(const char *s) {            /* 14e6, 14.2M, 7100k, 145000000 */
  const char *e;
  double v = parse_num(s, &e);
  if (*e == 'k' || *e == 'K') v *= 1e3;
  else if (*e == 'M') v *= 1e6;
  else if (*e == 'G' || *e == 'g') v *= 1e9;
  if (v < 0) v = 0;
  if (v > 4.2e9) v = 4.2e9;
  return (uint32_t)(v + 0.5);
}

static int args(char *s, char **av, int max) {
  int n = 0;
  while (*s && n < max) {
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) break;
    av[n++] = s;
    while (*s && *s != ' ' && *s != '\t') s++;
    if (*s) *s++ = 0;
  }
  return n;
}

static void cmd_scan(int ac, char **av) {
  if (ac < 3) { out("usage: scan {start(Hz)} {stop(Hz)} [points] [outmask]\r\n"); return; }
  uint32_t start = parse_freq(av[1]), stop = parse_freq(av[2]);
  int pts = ac > 3 ? atoi(av[3]) : 101, mask = ac > 4 ? atoi(av[4]) : 0;
  if (pts < 1) pts = 1;
  if (pts > MAX_POINTS) pts = MAX_POINTS;
  if (start < RF_FMIN) start = RF_FMIN;
  if (stop > RF_FMAX) stop = RF_FMAX;
  if (stop < start) stop = start;
  if (tab == TAB_SA) ui_set_tab(TAB_VNA);
  static const uint16_t samples[3] = {125, 250, 1000};
  uint32_t n = samples[cfg.speed % 3];
  /* use the arrays of the VNA screen: the screen shows this scan afterwards */
  int want21 = (mask & 4) != 0;
  vna_measure_range(start, stop, pts, 0, s11, n);
  if (want21) vna_measure_range(start, stop, pts, 1, s21, n);
  for (int i = 0; i < pts; i++) {
    uint32_t f = pts > 1 ? start + (uint32_t)(((uint64_t)(stop - start) * (uint32_t)i) / (uint32_t)(pts - 1)) : start;
    int first = 1;
    if (mask & 1) { outu(f); first = 0; }
    if (mask & 2) { if (!first) out(" "); outf(s11[i].re); out(" "); outf(s11[i].im); first = 0; }
    if (mask & 4) { if (!first) out(" "); outf(s21[i].re); out(" "); outf(s21[i].im); }
    if (mask) out("\r\n");
  }
  sweep_seq = 0;                             /* the screen data no longer matches its sweep */
  vna_restart();
  need_plot = 1;
}

static void cmd_touchstone(int two) {
  out(two ? "! BoscoVNA S2P\r\n# Hz S RI R 50\r\n" : "! BoscoVNA S1P\r\n# Hz S RI R 50\r\n");
  for (int i = 0; i < cfg.points; i++) {
    outu(vna_freq(i)); out(" "); outf(s11[i].re); out(" "); outf(s11[i].im);
    if (two) { out(" "); outf(s21[i].re); out(" "); outf(s21[i].im); out(" 0 0 0 0"); }
    out("\r\n");
  }
}

static void run(char *s) {
  char *av[6];
  int ac = args(s, av, 6);
  if (!ac) return;
  const char *c = av[0];
  if (!strcmp(c, "info")) {
    out("Board: NanoVNA-F\r\nBoscoVNA " BOSCOVNA_VERSION " by DA6BOC (BoscoLab), BoscoFab\r\n");
    out("Hardware: NanoVNA-F HW3.1, STM32F205, 800x480\r\nFirmware: own, GPL v3 or later\r\nContact: da6boc@darc.de\r\n");
  } else if (!strcmp(c, "version")) out(BOSCOVNA_VERSION "\r\n");
  else if (!strcmp(c, "help")) out("Commands: info version help sweep frequencies data scan pause resume touchstone cal\r\n");
  else if (!strcmp(c, "pause")) { sweep_hold = 1; need_top = 1; }
  else if (!strcmp(c, "resume")) { sweep_hold = 0; need_top = 1; }
  else if (!strcmp(c, "sweep")) {
    if (ac == 1) { outu(cfg.start); out(" "); outu(cfg.stop); out(" "); outu(cfg.points); out("\r\n"); return; }
    if (tab != TAB_VNA) ui_set_tab(TAB_VNA);
    uint32_t a = parse_freq(av[1]), b = ac > 2 ? parse_freq(av[2]) : cfg.stop;
    if (ac > 3) vna_set_points(atoi(av[3]));
    vna_set_range(a, b);
    need_full = 1;
  } else if (!strcmp(c, "frequencies")) {
    for (int i = 0; i < cfg.points; i++) { outu(vna_freq(i)); out("\r\n"); }
  } else if (!strcmp(c, "data")) {
    int ch = ac > 1 ? atoi(av[1]) : 0;
    const cf_t *d = ch == 1 ? s21 : s11;
    for (int i = 0; i < cfg.points; i++) { outf(d[i].re); out(" "); outf(d[i].im); out("\r\n"); }
  } else if (!strcmp(c, "scan")) cmd_scan(ac, av);
  else if (!strcmp(c, "touchstone")) cmd_touchstone(ac > 1 && av[1][0] == '2');
  else if (!strcmp(c, "cal")) {
    int st = vna_cal_state();
    out(st == 0 ? "off\r\n" : st == 1 ? "on\r\n" : st == 2 ? "on, interpolated\r\n" : "on, outside the sweep\r\n");
  } else { out(c); out("?\r\n"); }
}

void usb_poll(void) {
  static uint8_t prompted;
  if (!usb_connected()) { prompted = 0; return; }
  int ch;
  while ((ch = usb_getc()) >= 0) {
    if (ch == '\r' || ch == '\n') {
      if (ch == '\n' && len == 0) continue;
      line[len] = 0;
      out("\r\n");
      run(line);
      len = 0;
      out("ch> ");
      prompted = 1;
    } else if (ch == 8 || ch == 127) { if (len) { len--; out("\b \b"); } }
    else if (len < (int)sizeof line - 1 && ch >= 32) { line[len++] = (char)ch; char e = (char)ch; usb_write(&e, 1); }
  }
  (void)prompted;
}
