# BoscoVNA by DA6BOC

A firmware of its own for the **NanoVNA-F HW3.1** (BH5HNU / deepelec, 4.3" 800 x 480 display,
STM32F205VE). Written from scratch by Rudolf Schuba, DA6BOC (BoscoLab). BoscoFab is a company of
BoscoLab, Rudolf Schuba, DA6BOC. Contact: da6boc@darc.de
Not a port: own user interface, own sweep and calibration code, own graphics.

**New: [BoscoVNA Desktop](desktop/)**, the PC application for Linux and Windows. Sweeps with
charts and Smith chart, antenna and cable analysis, the NanoVNA screen live on the PC with
remote control, archive and export (Touchstone, CSV, PNG). See [below](#boscovna-desktop).

![Start screen](doc/start.png)

| VNA | Antenna | Tune |
|---|---|---|
| ![VNA](doc/vna.png) | ![Antenna](doc/antenna.png) | ![Tune](doc/tune.png) |
| **Multi-band** | **Cable (TDR)** | **Cable loss** |
| ![Multi-band](doc/multiband.png) | ![Cable](doc/cable-tdr.png) | ![Loss](doc/cable-loss.png) |

Screenshots from the emulator used during development.

## BoscoVNA Desktop

![BoscoVNA Desktop](doc/desktop.png)

A PC program in Python for the NanoVNA-F with BoscoVNA (firmware 0.4.1 or newer), connected by USB:

* **Messen**: any range up to 4001 points, S11 and S21 in dB, SWR, phase, Smith chart, one
  marker for all charts with impedance and equivalent L or C, single or continuous sweep
* **Antenne**: band list, lowest SWR with stars, impedance, 2:1 bandwidth, band edges,
  resonance and a shorten or lengthen hint
* **Kabel**: TDR (impedance or reflection over the length), open or short at the far end,
  cable loss per band, velocity factor from the real length
* **Bildschirm**: the display of the NanoVNA on the PC, saved as PNG, remote control by clicking
* **Archiv**: measurements as Touchstone files, shown as comparison traces; export to .s1p,
  .s2p, CSV and PNG
* 50 or 75 ohm reference, demo mode without the device

Install (Linux with pipx, see [desktop/README.md](desktop/README.md) for Windows):

    sudo apt install pipx && pipx ensurepath
    pipx install "git+https://github.com/BoscoLAB/BoscoVNA#subdirectory=desktop"
    boscovna-desktop            # or: boscovna-desktop --demo

## Features (version 0.4)

* **VNA**: S11 and S21, up to four traces in LogMag, Phase, SWR, Smith, R+jX and |Z|,
  51 to 801 points, live trace during the sweep, four markers with delta readout,
  search min/max, zoom, start/stop/center/span on a keypad, three speeds.
* **Antenna analyzer** with three views:
  * *Analyse*: band picker 160 m to 23 cm (IARU region 1) plus CB, Freenet, PMR446, LoRa 433/868,
    airband and marine; SWR at the lowest point or at a target (CW, DIGI, SSB, FM, band centre),
    star rating, impedance, return loss, 2:1 bandwidth, SWR at the band edges, resonance with a
    shorten or lengthen hint, warnings for "nothing connected" and "flat"; results can be saved
    (10 in flash) and drawn under the live sweep for a before and after.
  * *Tune*: one frequency, live: SWR with a meter and the best value seen, impedance, |Z|,
    phase, return loss, series L or C, Q.
  * *Multi-band*: the best SWR in every band of a group (HF, VHF/UHF, other services).
* **Cable analysis (TDR)**: low pass time domain from S11, impedance (step response) or
  reflection (impulse) over the distance, largest reflection (fault or cable end), cable
  types with velocity factor (RG58, RG213, RG174, Aircell 7, Ecoflex 10/15, H155, LMR400,
  ladder line or custom), ranges 10 to 200 m, open or short at the far end, cable loss on the
  bands (total and per 100 m), coax test (Z0 from the far end open and shorted, VF from the real
  length).
* **Spectrum analyzer (experimental)**: PORT 2 as input, test signal off, RBW 3 kHz to 100 Hz
  (auto), max hold, peak. Relative levels (dB full scale plus offset), image and Si5351
  harmonic responses. Keep the input below about 0 dBm.
* **Calibration**: SOLT style (OPEN, SHORT, LOAD, THRU, ISOLATION), three slots in flash,
  interpolation in magnitude and phase when the sweep differs, a check for wrong parts
  (OPEN and SHORT alike, LOAD not near 50 ohm), longer measurements above 280 MHz.
* **USB**: virtual serial port (0483:5740 like a NanoVNA) with NanoVNA style commands:
  `info`, `version`, `sweep`, `frequencies`, `data 0|1`, `scan start stop points mask`,
  `pause`, `resume`, `touchstone 1|2`, `capture` (screenshot, RGB565), `touch x y`, `key up|down|push|long`, `cal`.
* **BoscoVNA Desktop**: a PC application in Python (folder `desktop/`, see its README). Works with NanoVNA-Saver as a generic NanoVNA.
* **Setup**: German or English, 50 or 75 ohm reference, starts on the last used screen (after SAVE),
  touch calibration, screen turned over, device information.
* Ideas for the antenna and cable tools come from DipStick by HamRadioDude; the code is written anew.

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
    make            # build/BoscoVNA-0.4.1.bin and build/update2.bin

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
