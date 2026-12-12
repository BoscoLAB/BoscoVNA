/* BoscoVNA by DA6BOC: USB virtual serial port and its command shell. GPL v3 or later. */
#pragma once
void usb_init(void);
int  usb_connected(void);
int  usb_getc(void);                      /* -1 when nothing is there */
void usb_write(const char *s, int n);
void usb_puts(const char *s);
void usb_poll(void);                      /* shell.c: read and run commands, call often */
