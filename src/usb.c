/*
 * BoscoVNA by DA6BOC: USB virtual serial port (CDC ACM) on the STM32F205 OTG FS core.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 *
 * PA11 / PA12, 48 MHz from the main PLL (Q = 5). The port shows up like a NanoVNA
 * (0483:5740) so that NanoVNA-Saver and similar programs find it. Interrupt driven:
 * control requests on endpoint 0, data on endpoint 1 (bulk, both ways), endpoint 2 is the
 * CDC notification endpoint (never used). The command shell is in shell.c.
 */
#include <string.h>
#include "hw.h"
#include "usb.h"

#define OTG 0x50000000u
#define R(o) (*(volatile uint32_t *)(OTG + (o)))
#define GAHBCFG  R(0x008)
#define GUSBCFG  R(0x00C)
#define GRSTCTL  R(0x010)
#define GINTSTS  R(0x014)
#define GINTMSK  R(0x018)
#define GRXSTSP  R(0x020)
#define GRXFSIZ  R(0x024)
#define DIEPTXF0 R(0x028)
#define GCCFG    R(0x038)
#define DIEPTXF(n) R(0x104 + 4 * ((n) - 1))
#define DCFG     R(0x800)
#define DCTL     R(0x804)
#define DIEPMSK  R(0x810)
#define DOEPMSK  R(0x814)
#define DAINT    R(0x818)
#define DAINTMSK R(0x81C)
#define DIEPCTL(n)  R(0x900 + 0x20 * (n))
#define DIEPINT(n)  R(0x908 + 0x20 * (n))
#define DIEPTSIZ(n) R(0x910 + 0x20 * (n))
#define DTXFSTS(n)  R(0x918 + 0x20 * (n))
#define DOEPCTL(n)  R(0xB00 + 0x20 * (n))
#define DOEPINT(n)  R(0xB08 + 0x20 * (n))
#define DOEPTSIZ(n) R(0xB10 + 0x20 * (n))
#define PCGCCTL  R(0xE00)
#define FIFO(n)  R(0x1000 + 0x1000 * (n))

#define RCC_AHB2ENR (*(volatile uint32_t *)0x40023834u)
#define NVIC_ISER2  (*(volatile uint32_t *)0xE000E108u)
#define NVIC_IPR(n) (*(volatile uint8_t *)(0xE000E400u + (n)))
#define OTG_IRQ 67

#define EPENA (1u << 31)
#define EPDIS (1u << 30)
#define SD0PID (1u << 28)
#define SNAK (1u << 27)
#define CNAK (1u << 26)
#define STALL (1u << 21)
#define USBAEP (1u << 15)

/* ---------------- descriptors ---------------- */
static const uint8_t dev_desc[18] = {
  18, 1, 0x00, 0x02, 0x02, 0x00, 0x00, 64, 0x83, 0x04, 0x40, 0x57, 0x00, 0x02, 1, 2, 3, 1,
};
static const uint8_t cfg_desc[67] = {
  9, 2, 67, 0, 2, 1, 0, 0x80, 50,
  9, 4, 0, 0, 1, 0x02, 0x02, 0x01, 0,                 /* interface 0: CDC control */
  5, 0x24, 0x00, 0x10, 0x01,                          /* header */
  5, 0x24, 0x01, 0x00, 0x01,                          /* call management */
  4, 0x24, 0x02, 0x02,                                /* ACM: line coding, control line state */
  5, 0x24, 0x06, 0x00, 0x01,                          /* union */
  7, 5, 0x82, 0x03, 8, 0, 0xFF,                       /* EP2 IN, interrupt */
  9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 0,                 /* interface 1: data */
  7, 5, 0x01, 0x02, 64, 0, 0,                         /* EP1 OUT, bulk */
  7, 5, 0x81, 0x02, 64, 0, 0,                         /* EP1 IN, bulk */
};
static const char *const strings[] = {0, "BoscoFab", "BoscoVNA (NanoVNA-F HW3.1)", 0};
static uint8_t sbuf[64];
static int string_desc(int i) {
  if (i == 0) { sbuf[0] = 4; sbuf[1] = 3; sbuf[2] = 0x09; sbuf[3] = 0x04; return 4; }
  char ser[25];
  const char *s;
  if (i == 3) {                                       /* serial number: the chip's unique ID */
    const uint32_t *uid = (const uint32_t *)0x1FFF7A10u;
    for (int k = 0; k < 24; k++) ser[k] = "0123456789ABCDEF"[(uid[k / 8] >> (28 - 4 * (k % 8))) & 15];
    ser[24] = 0;
    s = ser;
  } else if (i < 3) s = strings[i];
  else return -1;
  int n = 0;
  while (s[n] && n < 30) { sbuf[2 + 2 * n] = (uint8_t)s[n]; sbuf[3 + 2 * n] = 0; n++; }
  sbuf[0] = (uint8_t)(2 + 2 * n); sbuf[1] = 3;
  return sbuf[0];
}

/* ---------------- state ---------------- */
static uint8_t setup[8];
static const uint8_t *ep0_data;
static int ep0_left, ep0_zlp;
static uint8_t line_coding[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};   /* 115200 8N1 */
static uint8_t ep0_out_req;                         /* SET_LINE_CODING data expected */
static volatile uint8_t configured, dtr;

#define RXN 512
#define TXN 2048
static uint8_t rxb[RXN], txb[TXN];
static volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;
static volatile uint8_t tx_busy, tx_last64;

/* ---------------- FIFO access ---------------- */
static void fifo_write(int ep, const uint8_t *d, int n) {
  for (int i = 0; i < n; i += 4) {
    uint32_t w = 0;
    for (int k = 0; k < 4 && i + k < n; k++) w |= (uint32_t)d[i + k] << (8 * k);
    FIFO(ep) = w;
  }
}
static void fifo_read(uint8_t *d, int n, int keep) {
  for (int i = 0; i < n; i += 4) {
    uint32_t w = FIFO(0);
    for (int k = 0; k < 4 && i + k < n; k++) if (keep) d[i + k] = (uint8_t)(w >> (8 * k));
  }
}

/* ---------------- endpoint 0 ---------------- */
static void ep0_arm_out(void) {
  DOEPTSIZ(0) = (3u << 29) | (1u << 19) | 64;
  DOEPCTL(0) |= EPENA | CNAK;
}
static void ep0_send_chunk(void) {
  int n = ep0_left > 64 ? 64 : ep0_left;
  DIEPTSIZ(0) = (1u << 19) | (uint32_t)n;
  DIEPCTL(0) |= EPENA | CNAK;
  if (n) fifo_write(0, ep0_data, n);
  ep0_data += n; ep0_left -= n;
  if (n < 64) ep0_zlp = 0;
}
static void ep0_send(const uint8_t *d, int n, int wlen) {
  if (n > wlen) n = wlen;
  ep0_data = d; ep0_left = n;
  ep0_zlp = (n < wlen) && (n % 64 == 0);              /* a short transfer that ends on a full packet */
  ep0_send_chunk();
  ep0_arm_out();                                      /* for the status stage */
}
static void ep0_stall(void) { DIEPCTL(0) |= STALL; DOEPCTL(0) |= STALL; ep0_arm_out(); }

static void activate_eps(void) {
  DIEPCTL(1) = USBAEP | (2u << 18) | (1u << 22) | SD0PID | 64 | SNAK;
  DOEPCTL(1) = USBAEP | (2u << 18) | SD0PID | 64;
  DOEPTSIZ(1) = (1u << 19) | 64;
  DOEPCTL(1) |= EPENA | CNAK;
  DIEPCTL(2) = USBAEP | (3u << 18) | (2u << 22) | SD0PID | 8 | SNAK;
  DAINTMSK |= (1u << 1) | (1u << 2) | (1u << 17);
  tx_busy = 0;
  configured = 1;
}

static void handle_setup(void) {
  uint8_t type = setup[0], req = setup[1];
  uint16_t val = (uint16_t)(setup[2] | (setup[3] << 8)), len = (uint16_t)(setup[6] | (setup[7] << 8));
  static uint8_t two[2];
  if ((type & 0x60) == 0x00) {                        /* standard */
    switch (req) {
      case 6: {                                       /* GET_DESCRIPTOR */
        int t = val >> 8, i = val & 255;
        if (t == 1) ep0_send(dev_desc, sizeof dev_desc, len);
        else if (t == 2) ep0_send(cfg_desc, sizeof cfg_desc, len);
        else if (t == 3) { int n = string_desc(i); if (n < 0) ep0_stall(); else ep0_send(sbuf, n, len); }
        else ep0_stall();
        return;
      }
      case 5:                                         /* SET_ADDRESS */
        DCFG = (DCFG & ~(0x7Fu << 4)) | ((uint32_t)(val & 0x7F) << 4);
        ep0_send(0, 0, 0);
        return;
      case 9:                                         /* SET_CONFIGURATION */
        if (val) activate_eps(); else configured = 0;
        ep0_send(0, 0, 0);
        return;
      case 8: two[0] = configured; ep0_send(two, 1, len); return;           /* GET_CONFIGURATION */
      case 0: two[0] = 0; two[1] = 0; ep0_send(two, 2, len); return;        /* GET_STATUS */
      case 1: case 3: case 11: ep0_send(0, 0, 0); return;                   /* CLEAR/SET_FEATURE, SET_INTERFACE */
      case 10: two[0] = 0; ep0_send(two, 1, len); return;                   /* GET_INTERFACE */
      default: ep0_stall(); return;
    }
  }
  if ((type & 0x60) == 0x20) {                        /* class: CDC */
    switch (req) {
      case 0x20: ep0_out_req = 1; ep0_arm_out(); return;                    /* SET_LINE_CODING: data follows */
      case 0x21: ep0_send(line_coding, 7, len); return;                     /* GET_LINE_CODING */
      case 0x22: dtr = val & 1; ep0_send(0, 0, 0); return;                  /* SET_CONTROL_LINE_STATE */
      case 0x23: ep0_send(0, 0, 0); return;                                 /* SEND_BREAK */
      default: ep0_stall(); return;
    }
  }
  ep0_stall();
}

/* ---------------- data endpoint ---------------- */
static void tx_kick(void) {                         /* with the interrupt masked or from it */
  if (!configured || tx_busy) return;
  int n = (tx_head - tx_tail) & (TXN - 1);
  if (!n) {
    if (tx_last64) {                                /* end a transfer of full packets */
      tx_last64 = 0; tx_busy = 1;
      DIEPTSIZ(1) = (1u << 19); DIEPCTL(1) |= EPENA | CNAK;
    }
    return;
  }
  if (n > 64) n = 64;
  uint8_t pk[64];
  for (int i = 0; i < n; i++) pk[i] = txb[(tx_tail + i) & (TXN - 1)];
  tx_tail = (uint16_t)((tx_tail + n) & (TXN - 1));
  tx_busy = 1; tx_last64 = n == 64;
  DIEPTSIZ(1) = (1u << 19) | (uint32_t)n;
  DIEPCTL(1) |= EPENA | CNAK;
  fifo_write(1, pk, n);
}

/* ---------------- interrupt ---------------- */
static void bus_reset(void) {
  configured = 0; dtr = 0; tx_busy = 0;
  for (int i = 0; i < 4; i++) { DOEPCTL(i) = SNAK; DIEPINT(i) = 0xFF; DOEPINT(i) = 0xFF; }
  DAINTMSK = 1u | (1u << 16);
  DOEPMSK = (1u << 3) | 1u;                          /* SETUP done, transfer complete */
  DIEPMSK = 1u;                                      /* transfer complete */
  DCFG &= ~(0x7Fu << 4);
  GRSTCTL = (0x10u << 6) | (1u << 5);                /* flush all TX FIFOs */
  while (GRSTCTL & (1u << 5)) {}
  GRSTCTL = 1u << 4;                                 /* flush RX FIFO */
  while (GRSTCTL & (1u << 4)) {}
  ep0_arm_out();
}

void OTG_FS_IRQHandler(void) {
  uint32_t st = GINTSTS & GINTMSK;
  if (st & (1u << 12)) { GINTSTS = 1u << 12; bus_reset(); }            /* USB reset */
  if (st & (1u << 13)) {                                                /* enumeration done */
    GINTSTS = 1u << 13;
    DIEPCTL(0) &= ~3u;                                                  /* 64 byte packets */
    DCTL |= 1u << 8;                                                    /* clear global IN NAK */
  }
  if (st & (1u << 4)) {                                                 /* RX FIFO not empty */
    GINTMSK &= ~(1u << 4);
    uint32_t s = GRXSTSP;
    int ep = s & 15, n = (s >> 4) & 0x7FF, kind = (s >> 17) & 15;
    if (kind == 6) fifo_read(setup, 8, 1);                              /* SETUP data */
    else if (kind == 2) {                                               /* OUT data */
      if (ep == 1) {
        uint8_t pk[64];
        fifo_read(pk, n, 1);
        for (int i = 0; i < n; i++) {
          uint16_t nx = (uint16_t)((rx_head + 1) & (RXN - 1));
          if (nx != rx_tail) { rxb[rx_head] = pk[i]; rx_head = nx; }
        }
      } else if (ep == 0) {
        uint8_t pk[64];
        fifo_read(pk, n, 1);
        if (ep0_out_req && n >= 7) memcpy(line_coding, pk, 7);
      } else fifo_read(0, n, 0);
    }
    GINTMSK |= 1u << 4;
  }
  if (st & (1u << 19)) {                                                /* OUT endpoints */
    uint32_t d = DAINT >> 16;
    if (d & 1) {
      uint32_t f = DOEPINT(0); DOEPINT(0) = f;
      if (f & (1u << 3)) { ep0_out_req = 0; handle_setup(); }
      else if (f & 1u) {
        if (ep0_out_req) { ep0_out_req = 0; ep0_send(0, 0, 0); }      /* status of SET_LINE_CODING */
        else ep0_arm_out();
      }
    }
    if (d & 2) {
      uint32_t f = DOEPINT(1); DOEPINT(1) = f;
      if (f & 1u) { DOEPTSIZ(1) = (1u << 19) | 64; DOEPCTL(1) |= EPENA | CNAK; }
    }
  }
  if (st & (1u << 18)) {                                                /* IN endpoints */
    uint32_t d = DAINT & 0xFFFF;
    if (d & 1) {
      uint32_t f = DIEPINT(0); DIEPINT(0) = f;
      if (f & 1u) { if (ep0_left > 0 || ep0_zlp) { if (!ep0_left) ep0_zlp = 0; ep0_send_chunk(); } }
    }
    if (d & 2) {
      uint32_t f = DIEPINT(1); DIEPINT(1) = f;
      if (f & 1u) { tx_busy = 0; tx_kick(); }
    }
    if (d & 4) { uint32_t f = DIEPINT(2); DIEPINT(2) = f; }
  }
}

/* ---------------- interface ---------------- */
static uint8_t usb_up;
void usb_init(void) {
  RCC_AHB2ENR |= 1u << 7;                                               /* OTG FS clock */
  pin_mode(GPIOA, 11, PM_AF(10)); pin_mode(GPIOA, 12, PM_AF(10));
  GUSBCFG |= 1u << 6;                                                   /* internal PHY */
  for (uint32_t n = 0; n < 2000000u && !(GRSTCTL & (1u << 31)); n++) {} /* AHB idle */
  GRSTCTL |= 1u;                                                        /* core soft reset */
  for (uint32_t n = 0; n < 2000000u && (GRSTCTL & 1u); n++) {}
  udelay(10);
  GUSBCFG = (GUSBCFG & ~(0xFu << 10)) | (6u << 10) | (1u << 30) | (1u << 6);  /* turnaround, device mode */
  delay_ms(30);
  GCCFG = (1u << 16) | (1u << 21);                                      /* PHY on, no VBUS sensing */
  PCGCCTL = 0;
  DCFG = (DCFG & ~3u) | 3u;                                             /* full speed */
  DCTL |= 1u << 1;                                                      /* stay off the bus until set up */
  GRXFSIZ = 128;
  DIEPTXF0 = (16u << 16) | 128;
  DIEPTXF(1) = (64u << 16) | 144;
  DIEPTXF(2) = (16u << 16) | 208;
  GRSTCTL = (0x10u << 6) | (1u << 5);
  for (uint32_t n = 0; n < 200000u && (GRSTCTL & (1u << 5)); n++) {}
  GRSTCTL = 1u << 4;
  for (uint32_t n = 0; n < 200000u && (GRSTCTL & (1u << 4)); n++) {}
  GINTSTS = 0xFFFFFFFFu;
  GINTMSK = (1u << 4) | (1u << 12) | (1u << 13) | (1u << 18) | (1u << 19);
  GAHBCFG = 1u;                                                         /* global interrupt on */
  NVIC_IPR(OTG_IRQ) = 0x80;
  NVIC_ISER2 = 1u << (OTG_IRQ - 64);
  __asm volatile ("cpsie i");
  DCTL &= ~(1u << 1);                                                   /* connect */
  usb_up = 1;
}

int usb_connected(void) { return usb_up && configured; }
int usb_getc(void) {
  if (rx_head == rx_tail) return -1;
  int c = rxb[rx_tail];
  rx_tail = (uint16_t)((rx_tail + 1) & (RXN - 1));
  return c;
}
void usb_write(const char *s, int n) {
  if (!usb_connected()) return;
  uint32_t t0 = now_ms();
  while (n > 0) {
    uint16_t nx = (uint16_t)((tx_head + 1) & (TXN - 1));
    if (nx == tx_tail) {                                                /* full: let the host take some */
      __asm volatile ("cpsid i"); tx_kick(); __asm volatile ("cpsie i");
      if (now_ms() - t0 > 300 || !configured) return;                   /* nobody reads: drop the rest */
      continue;
    }
    txb[tx_head] = (uint8_t)*s++; tx_head = nx; n--;
    t0 = now_ms();
  }
  __asm volatile ("cpsid i"); tx_kick(); __asm volatile ("cpsie i");
}
void usb_puts(const char *s) { usb_write(s, (int)strlen(s)); }
