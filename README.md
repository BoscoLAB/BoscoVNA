# BoscoVNA by DA6BOC

A firmware of its own for the **NanoVNA-F HW3.1** (BH5HNU / deepelec, 4.3" 800 x 480 display,
STM32F205VE). Written from scratch by Rudolf Schuba, DA6BOC (BoscoLab). BoscoFab is a company of
BoscoLab, Rudolf Schuba, DA6BOC.
Not a port: own user interface, own sweep and calibration code, own graphics.

## Features (version 0.2)

* **VNA**: S11 and S21, up to four traces in LogMag, Phase, SWR, Smith, R+jX and |Z|,
  marker with readout (drag on the chart or use the rocker), search min/max, zoom,
  start/stop/center/span on a keypad, 51 to 401 points, three speeds.
* **Antenna analyzer**: band picker 160 m to 23 cm (IARU region 1), large SWR readout,
  impedance, return loss, 2:1 bandwidth, resonance (X = 0), SWR curve with the band marked,
  guided OPEN/SHORT/LOAD calibration for the band.
* **Calibration**: SOLT style (OPEN, SHORT, LOAD, THRU, ISOLATION), three slots in flash,
  interpolation when the sweep differs from the calibration.
* **Setup**: touch calibration (4 points), screen turned over, speed, device information, credits.
* Landscape layout with the ports on the left, dark theme in BoscoFab green, anti-aliased
  graphics and the Inter typeface.

Range 10 kHz to 1.5 GHz (above 300 MHz on Si5351 harmonics, with less dynamic range).

## Installing

1. Keep a copy of BH5HNU's `update.bin` / `update2.bin` to be able to go back.
2. Switch the NanoVNA-F off, hold the middle of the rocker and switch on: a USB drive appears.
3. Copy `update2.bin` onto it, wait until it is written, switch off and on.

The bootloader (first 64 KB of flash) and the SPI flash with its drive are never written by
BoscoVNA. Settings and calibrations live in flash sector 7, sector 6 is used as a scratch copy
during a save so that a power cut cannot lose them.

## Building

    sudo apt install gcc-arm-none-eabi python3-pil
    make            # build/BoscoVNA-0.2.bin and build/update2.bin

`make fonts` regenerates `src/fonts.c` from the Inter OTF files (fonts-inter package),
`make images` regenerates `src/images.c` (logo and wordmark) with rsvg-convert and Overpass.

## Hardware notes

STM32F205VE at 120 MHz (12 MHz crystal), application at 0x08010000 behind the U-disk bootloader.
Si5351A (26 MHz) at I2C 0x60: CLK1 = RF, CLK0 = RF + 6 kHz. TLV320AIC3204 at 0x18,
I2S2 at 46875 Hz, DMA1 stream 3. LCD on FSMC (three panel types detected as in the stock firmware),
XPT2046 touch, rocker on PC7/PC8/PC9, battery on PC0.

## Licence and credits

GNU GPL version 3 or later (see LICENSE). The Si5351 frequency plan follows the band plan used by
the NanoVNA-F; thanks to edy555 and the NanoVNA community, BH5HNU for the hardware, DiSlord
(NanoVNA-D) and HamRadioDude (DipStick). Inter typeface by The Inter Project Authors under the
SIL Open Font License 1.1 (fonts/OFL-Inter.txt), wordmark in Overpass by The Overpass Project
Authors, also SIL OFL 1.1 (fonts/OFL-Overpass.txt).

The BoscoFab name and logo (assets/boscofab-logo.svg and its bitmaps in src/images.c) belong to
BoscoFab, Rudolf Schuba, and are not covered by the GPL. Forks should replace them.
