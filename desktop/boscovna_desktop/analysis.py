"""Measurement maths: formats, antenna analysis, cable (TDR), files."""
import math
import numpy as np

C0 = 299792458.0

# ---------------- formats ----------------
def db(s):
    return 20 * np.log10(np.maximum(np.abs(s), 1e-9))

def phase(s):
    return np.degrees(np.angle(s))

def zin(s, z0=50.0):
    s = np.where(np.abs(1 - s) < 1e-9, 1 - 1e-9, s)
    return z0 * (1 + s) / (1 - s)

def reref(s, z0):
    """Reflection against another reference (the measurement is 50 ohm)."""
    if z0 == 50:
        return s
    z = zin(s)
    return (z - z0) / (z + z0)

def swr(s, z0=50.0):
    m = np.minimum(np.abs(reref(s, z0)), 0.999)
    return (1 + m) / (1 - m)

def group_delay(f, s):
    ph = np.unwrap(np.angle(s))
    return -np.gradient(ph, 2 * np.pi * f.astype(float))


# ---------------- bands ----------------
BANDS = [
    ("160 m", 1810e3, 2000e3), ("80 m", 3500e3, 3800e3), ("60 m", 5351.5e3, 5366.5e3),
    ("40 m", 7000e3, 7200e3), ("30 m", 10100e3, 10150e3), ("20 m", 14000e3, 14350e3),
    ("17 m", 18068e3, 18168e3), ("15 m", 21000e3, 21450e3), ("12 m", 24890e3, 24990e3),
    ("10 m", 28000e3, 29700e3), ("6 m", 50e6, 52e6), ("4 m", 70.15e6, 70.2e6),
    ("2 m", 144e6, 146e6), ("70 cm", 430e6, 440e6), ("23 cm", 1240e6, 1300e6),
    ("CB", 26.565e6, 27.405e6), ("Freenet", 149.025e6, 149.1125e6), ("PMR446", 446.00625e6, 446.19375e6),
    ("LoRa 433", 433.05e6, 434.79e6), ("LoRa 868", 863e6, 870e6), ("Flugfunk", 118e6, 137e6),
    ("Seefunk", 156e6, 162.025e6),
]

def band_sweep(lo, hi):
    m = max((hi - lo) / 2, lo / 50)
    return max(10e3, lo - m), min(1.5e9, hi + m)


def antenna(f, s, z0=50.0, lo=None, hi=None):
    """Lowest SWR, resonance, 2:1 bandwidth, edges. f in Hz."""
    v = swr(s, z0)
    i = int(np.argmin(v))
    r = {"best_i": i, "best_f": float(f[i]), "best_swr": float(v[i]), "z": complex(zin(s[i]))}
    below = v <= 2
    if below[i]:
        a = i
        while a > 0 and below[a - 1]:
            a -= 1
        b = i
        while b < len(v) - 1 and below[b + 1]:
            b += 1
        r["bw"] = float(f[b] - f[a])
        r["bw_open"] = a == 0 or b == len(v) - 1
    else:
        r["bw"] = None
    x = zin(s).imag
    cross = np.where(np.diff(np.sign(x)) != 0)[0]
    if len(cross):
        k = cross[np.argmin(np.abs(cross - i))]
        t = x[k] / (x[k] - x[k + 1])
        r["res_f"] = float(f[k] + t * (f[k + 1] - f[k]))
    else:
        r["res_f"] = None
    if lo is not None:
        r["edge_lo"] = float(np.interp(lo, f, v))
        r["edge_hi"] = float(np.interp(hi, f, v))
        mid = (lo + hi) / 2
        r["hint"] = (r["best_f"] / mid - 1) * 100    # < 0: shorten, > 0: lengthen
    return r


def stars(v):
    return 5 if v <= 1.2 else 4 if v <= 1.5 else 3 if v <= 2 else 2 if v <= 2.5 else 1 if v <= 3 else 0


# ---------------- cable ----------------
CABLES = [("RG58", 0.66), ("RG213", 0.66), ("RG174", 0.66), ("Aircell 7", 0.83), ("Ecoflex 10", 0.86),
          ("Ecoflex 15", 0.86), ("H155", 0.79), ("LMR400", 0.85), ("Hühnerleiter", 0.95)]

def tdr_grid(length_m, vf, points=401):
    """Low pass grid f_k = k df for a range somewhat longer than length_m."""
    df = vf * C0 / (2 * length_m * 1.3)
    n = int(min(points, 1.5e9 // df))
    return df, max(n, 21)

def tdr(s11, df, vf, length_m, m=500):
    """Impulse (reflection) and step (impedance) over the distance, like the firmware."""
    n = len(s11)
    k = np.arange(1, n + 1)
    w = 0.5 * (1 + np.cos(np.pi * k / (n + 1)))
    s0 = float(np.clip(2 * s11[0].real - s11[1].real, -1, 1))
    d = np.linspace(0, length_m, m)
    t = 2 * d / (vf * C0)
    e = np.exp(1j * 2 * np.pi * df * np.outer(t, k))
    imp = (s0 + 2 * np.real(e @ (w * s11))) / (1 + 2 * w.sum())
    step = s0 * df * t + 2 * np.imag((e - 1) @ (w * s11 / (2 * np.pi * k)))
    step = np.clip(step, -0.999, 0.999)
    z = 50 * (1 + step) / (1 - step)
    return d, imp, z

def cable_loss(f, s11, at):
    """One way loss in dB at frequency `at` (far end open or shorted)."""
    return float(-np.interp(at, f, db(s11)) / 2)


# ---------------- files ----------------
def touchstone(f, s11, s21=None, comment="BoscoVNA Desktop"):
    out = [f"! {comment}", "# Hz S RI R 50"]
    for i in range(len(f)):
        if s21 is None:
            out.append(f"{int(f[i])} {s11[i].real:.9f} {s11[i].imag:.9f}")
        else:
            out.append(f"{int(f[i])} {s11[i].real:.9f} {s11[i].imag:.9f} {s21[i].real:.9f} {s21[i].imag:.9f} 0 0 0 0")
    return "\n".join(out) + "\n"

def read_touchstone(text):
    f, a, b = [], [], []
    mult = 1.0
    fmt = "RI"
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("!"):
            continue
        if line.startswith("#"):
            p = line[1:].upper().split()
            mult = {"HZ": 1, "KHZ": 1e3, "MHZ": 1e6, "GHZ": 1e9}.get(p[0] if p else "HZ", 1)
            fmt = next((x for x in p if x in ("RI", "MA", "DB")), "RI")
            continue
        v = [float(x) for x in line.split()]
        f.append(v[0] * mult)
        def cx(x, y):
            if fmt == "RI":
                return complex(x, y)
            m = x if fmt == "MA" else 10 ** (x / 20)
            return m * complex(math.cos(math.radians(y)), math.sin(math.radians(y)))
        a.append(cx(v[1], v[2]))
        if len(v) >= 5:
            b.append(cx(v[3], v[4]))
    return np.array(f), np.array(a), (np.array(b) if len(b) == len(a) else None)

def csv_text(f, s11, s21=None):
    head = "freq_hz;s11_re;s11_im;s11_db;swr;r_ohm;x_ohm"
    if s21 is not None:
        head += ";s21_re;s21_im;s21_db"
    rows = [head]
    z = zin(s11)
    v = swr(s11)
    for i in range(len(f)):
        r = f"{int(f[i])};{s11[i].real:.6f};{s11[i].imag:.6f};{db(s11[i]):.3f};{v[i]:.3f};{z[i].real:.2f};{z[i].imag:.2f}"
        if s21 is not None:
            r += f";{s21[i].real:.6f};{s21[i].imag:.6f};{db(s21[i]):.3f}"
        rows.append(r)
    return "\n".join(rows) + "\n"


def fmt_freq(f, digits=4):
    f = float(f)
    if f >= 1e9:
        return f"{f / 1e9:.{digits}f} GHz"
    if f >= 1e6:
        return f"{f / 1e6:.{digits}f} MHz"
    if f >= 1e3:
        return f"{f / 1e3:.{max(digits - 1, 0)}f} kHz"
    return f"{f:.0f} Hz"
