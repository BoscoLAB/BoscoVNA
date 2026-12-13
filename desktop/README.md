# BoscoVNA Desktop

PC application for the NanoVNA-F HW3.1 running the BoscoVNA firmware (0.4.1 or newer).
By Rudolf Schuba, DA6BOC (BoscoLab). Contact: da6boc@darc.de

* **Messen**: sweep any range (10 kHz to 1.5 GHz, up to 4001 points, split into scans of 801),
  S11 and S21 in dB, SWR, phase and Smith chart, a marker shared by all charts with impedance
  and equivalent L or C, single or continuous sweep.
* **Antenne**: band list (amateur bands of IARU region 1 and other services), lowest SWR,
  star rating, impedance, return loss, 2:1 bandwidth, SWR at the band edges, resonance and a
  shorten or lengthen hint.
* **Kabel**: time domain reflectometry, impedance or reflection over the length, largest
  reflection with open or short, cable loss per band, velocity factor from the real length.
* **Bildschirm**: the display of the NanoVNA on the PC (once or live), saved as PNG, remote
  control by clicking into the picture and with buttons for the rocker.
* **Archiv**: measurements saved as Touchstone files in `~/BoscoVNA`, any of them can be shown
  as a dashed comparison trace. Export as Touchstone (.s1p/.s2p), CSV or PNG.
* 50 or 75 ohm reference. A demo device lets you try everything without the NanoVNA.

## Install

With pipx (recommended, needed on Debian, Ubuntu and derivatives):

    sudo apt install pipx
    pipx ensurepath             # then open a new terminal
    pipx install "git+https://github.com/BoscoLAB/BoscoVNA#subdirectory=desktop"
    boscovna-desktop            # or: boscovna-desktop --demo

Windows or a virtual environment: `pip install "git+https://github.com/BoscoLAB/BoscoVNA#subdirectory=desktop"`.
From a copy of the repository: `pipx install ./desktop`.

Linux: the user must be in the group `dialout` for the serial port
(`sudo usermod -aG dialout $USER`, then log out and in again).

## Licence

GNU GPL version 3 or later.
