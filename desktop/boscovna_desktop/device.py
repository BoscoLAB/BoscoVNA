"""Talking to BoscoVNA over the USB serial port (NanoVNA style shell, prompt "ch> ").

VnaDevice   the real device on a serial port
DemoDevice  a simulated device (dipole on S11, band pass on S21) for trying the program out
Both offer the same methods: info(), scan(), capture(), touch(), key(), pause(), resume().
"""
import math
import time
import threading

import numpy as np

try:
    import serial
    import serial.tools.list_ports
except ImportError:            # the demo still works without pyserial
    serial = None

VID, PID = 0x0483, 0x5740
PROMPT = b"ch> "
MAX_POINTS = 801               # one scan command; longer sweeps are split
SCREEN_W, SCREEN_H = 800, 480


def find_ports():
    """Serial ports that look like a NanoVNA; BoscoVNA ones first."""
    if serial is None:
        return []
    out = []
    for p in serial.tools.list_ports.comports():
        if p.vid == VID and p.pid == PID:
            name = f"{p.device}  ({p.product or 'NanoVNA'})"
            rank = 0 if (p.manufacturer or "").startswith("BoscoFab") or "BoscoVNA" in (p.product or "") else 1
            out.append((rank, p.device, name))
    out.sort()
    return [(dev, name) for _, dev, name in out]


class DeviceError(Exception):
    pass


class VnaDevice:
    def __init__(self, port):
        if serial is None:
            raise DeviceError("pyserial fehlt: pip install pyserial")
        self.port = port
        self.lock = threading.Lock()
        try:
            self.ser = serial.Serial(port, 115200, timeout=0.5)
        except serial.SerialException as e:
            raise DeviceError(str(e))
        self._sync()

    def close(self):
        try:
            self.ser.close()
        except Exception:
            pass

    # ---- the shell ----
    def _read_until_prompt(self, timeout):
        buf = bytearray()
        end = time.time() + timeout
        while time.time() < end:
            chunk = self.ser.read(self.ser.in_waiting or 1)
            if chunk:
                buf += chunk
                if buf.endswith(PROMPT):
                    return bytes(buf[:-len(PROMPT)])
                end = max(end, time.time() + 2)      # data is coming: give it time
        raise DeviceError("Keine Antwort vom Gerät")

    def _sync(self):
        self.ser.reset_input_buffer()
        self.ser.write(b"\r")
        self._read_until_prompt(3)

    def command(self, cmd, timeout=10):
        """Send one command; returns the output lines (without the echo)."""
        with self.lock:
            self.ser.reset_input_buffer()
            self.ser.write(cmd.encode() + b"\r")
            raw = self._read_until_prompt(timeout)
        lines = raw.decode(errors="replace").replace("\r", "").split("\n")
        if lines and lines[0].strip() == cmd.strip():
            lines = lines[1:]
        return [l for l in lines if l.strip()]

    # ---- functions ----
    def info(self):
        return "\n".join(self.command("info"))

    def version(self):
        v = self.command("version")
        return v[0] if v else "?"

    def pause(self):
        self.command("pause")

    def resume(self):
        self.command("resume")

    def touch(self, x, y):
        self.command(f"touch {int(x)} {int(y)}")

    def key(self, name):
        self.command(f"key {name}")

    def scan(self, start, stop, points, s21=False, progress=None):
        """Frequencies (Hz) and S11, S21 (complex arrays; S21 None when not asked)."""
        freqs = np.linspace(start, stop, points).round().astype(np.int64)
        s11 = np.zeros(points, complex)
        s21v = np.zeros(points, complex) if s21 else None
        mask = 0b111 if s21 else 0b011
        done = 0
        while done < points:
            n = min(MAX_POINTS, points - done)
            f0, f1 = int(freqs[done]), int(freqs[done + n - 1])
            lines = self.command(f"scan {f0} {f1} {n} {mask}", timeout=30 + n * 0.2)
            vals = []
            for l in lines:
                p = l.split()
                if len(p) >= 3:
                    try:
                        vals.append([float(x) for x in p])
                    except ValueError:
                        pass
            if len(vals) != n:
                raise DeviceError(f"scan: {len(vals)} statt {n} Punkte erhalten")
            a = np.array(vals)
            s11[done:done + n] = a[:, 1] + 1j * a[:, 2]
            if s21:
                s21v[done:done + n] = a[:, 3] + 1j * a[:, 4]
            done += n
            if progress:
                progress(done / points)
        return freqs, s11, s21v

    def capture(self):
        """The screen as bytes of RGB888, 800 x 480."""
        with self.lock:
            self.ser.reset_input_buffer()
            self.ser.write(b"capture\r")
            self.ser.timeout = 5
            echo = self.ser.readline()
            if b"capture" not in echo:
                echo = self.ser.readline()
            need = SCREEN_W * SCREEN_H * 2
            data = bytearray()
            end = time.time() + 15
            while len(data) < need and time.time() < end:
                data += self.ser.read(need - len(data))
            self.ser.timeout = 0.5
            try:
                self._read_until_prompt(2)
            except DeviceError:
                pass
        if len(data) < need:
            raise DeviceError(f"capture: nur {len(data)} von {need} Bytes")
        px = np.frombuffer(bytes(data), ">u2").astype(np.uint32)   # RGB565, high byte first
        r = ((px >> 11) & 31) * 255 // 31
        g = ((px >> 5) & 63) * 255 // 63
        b = (px & 31) * 255 // 31
        return np.stack([r, g, b], -1).astype(np.uint8).reshape(SCREEN_H, SCREEN_W, 3)


class DemoDevice:
    """Simulated BoscoVNA: a 20 m dipole on PORT 1, a band pass on PORT 2."""

    def __init__(self):
        self.port = "Demo"
        self.paused = False

    def close(self):
        pass

    def info(self):
        return "Board: NanoVNA-F (Demo)\nBoscoVNA Desktop Demo\nKein Gerät angeschlossen"

    def version(self):
        return "demo"

    def pause(self):
        self.paused = True

    def resume(self):
        self.paused = False

    def touch(self, x, y):
        pass

    def key(self, name):
        pass

    @staticmethod
    def _dipole(f):
        q = f / 14.2e6
        z = 62 * q * q + 1j * 520 * (q - 1 / q)
        return (z - 50) / (z + 50)

    @staticmethod
    def _cable(f, length=15.0, vf=0.66):
        tau = length / (vf * 299792458.0)
        loss = np.exp(-2 * 0.02 * np.sqrt(f / 1e6) * length / 10)
        return 0.98 * loss * np.exp(-2j * np.pi * f * 2 * tau)

    def scan(self, start, stop, points, s21=False, progress=None):
        freqs = np.linspace(start, stop, points).round().astype(np.int64)
        f = freqs.astype(float)
        # long, low starting sweeps look like a cable test: answer with a 15 m cable
        g = self._cable(f) if (start < 3e6 and stop > 100e6) else self._dipole(f)
        noise = (np.random.randn(points) + 1j * np.random.randn(points)) * 0.002
        s11 = g + noise
        q = f / 14.1e6
        s21v = 0.9 / (1 + 1j * 8 * (q - 1 / q)) + noise if s21 else None
        for k in range(5):
            time.sleep(0.04)
            if progress:
                progress((k + 1) / 5)
        return freqs, s11, s21v

    def capture(self):
        img = np.zeros((SCREEN_H, SCREEN_W, 3), np.uint8)
        img[:] = (11, 16, 13)
        img[:40] = (20, 28, 23)
        return img
