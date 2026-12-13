"""BoscoVNA Desktop: main window."""
import os
import sys
import time
import traceback
from pathlib import Path

import numpy as np
from PySide6.QtCore import Qt, QObject, QThread, Signal, QTimer, QPoint
from PySide6.QtGui import QAction, QImage, QPixmap, QFont, QColor, QDesktopServices
from PySide6.QtCore import QUrl
from PySide6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout, QGridLayout, QLabel, QPushButton,
    QComboBox, QLineEdit, QSpinBox, QDoubleSpinBox, QCheckBox, QProgressBar, QTabWidget, QFrame,
    QListWidget, QFileDialog, QInputDialog, QMessageBox, QRadioButton, QButtonGroup, QSizePolicy,
    QTextBrowser)
import pyqtgraph as pg

from . import __version__
from . import analysis as A
from .device import VnaDevice, DemoDevice, DeviceError, find_ports, SCREEN_W, SCREEN_H

# ---------------- look ----------------
GREEN = "#008000"          # BoscoFab
GREEN_HI = "#3CC85A"
BG, PANEL, PANEL2, LINE = "#0B100D", "#141C17", "#1C2720", "#2A3A30"
TEXT, MUTED = "#E9F3EC", "#93AA9B"
TRACES = ["#3EE07F", "#FFC845", "#4FC3F7", "#FF7BAC"]
GOOD, WARN, BAD = "#45D07A", "#F2B53A", "#F2584A"

STYLE = f"""
QWidget {{ background: {BG}; color: {TEXT}; font-size: 13px; }}
QFrame#side {{ background: {PANEL}; border-right: 1px solid {LINE}; }}
QLabel, QCheckBox, QRadioButton {{ background: transparent; }}
QLabel#title {{ font-size: 20px; font-weight: 700; }}
QLabel#muted {{ color: {MUTED}; }}
QLabel#big {{ font-size: 64px; font-weight: 700; }}
QLabel#card {{ background: {PANEL}; border-radius: 8px; padding: 10px; }}
QPushButton {{ background: {PANEL2}; border: 1px solid {LINE}; border-radius: 6px; padding: 6px 12px; }}
QPushButton:hover {{ border-color: {GREEN_HI}; }}
QPushButton:checked, QPushButton#accent {{ background: {GREEN}; color: white; border-color: {GREEN}; }}
QPushButton:disabled {{ color: #5C7064; }}
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QListWidget, QTextBrowser {{
  background: {PANEL2}; border: 1px solid {LINE}; border-radius: 6px; padding: 4px; }}
QTabWidget::pane {{ border: none; }}
QTabBar::tab {{ background: {PANEL}; color: {MUTED}; padding: 8px 18px; border-radius: 6px; margin: 4px 2px; }}
QTabBar::tab:selected {{ background: {GREEN}; color: white; }}
QProgressBar {{ background: {PANEL2}; border: none; border-radius: 3px; height: 6px; }}
QProgressBar::chunk {{ background: {GREEN_HI}; border-radius: 3px; }}
QStatusBar {{ color: {MUTED}; }}
"""


def parse_freq(text):
    """14.2M, 7100k, 1.4e8, 145000000"""
    t = text.strip().replace(",", ".").replace(" ", "")
    mult = 1
    if t and t[-1] in "kKmMgG":
        mult = {"k": 1e3, "m": 1e6, "g": 1e9}[t[-1].lower()]
        t = t[:-1]
    if t.lower().endswith("hz"):
        t = t[:-2]
    return float(t) * mult


def swr_color(v):
    return GOOD if v < 1.5 else WARN if v < 2.5 else BAD


# ---------------- background work ----------------
class Worker(QObject):
    done = Signal(object, object, object)          # tag, result, error text
    progress = Signal(float)

    def run(self, job):
        tag, fn = job
        try:
            self.done.emit(tag, fn(self.progress.emit), None)
        except Exception as e:
            self.done.emit(tag, None, f"{e}" if isinstance(e, DeviceError) else traceback.format_exc(limit=2))


class Bridge(QObject):
    submit = Signal(object)


# ---------------- Smith chart ----------------
def smith_widget():
    w = pg.PlotWidget()
    w.setAspectLocked(True)
    w.hideAxis("left"); w.hideAxis("bottom")
    w.setMouseEnabled(False, False)
    w.setRange(xRange=(-1.08, 1.08), yRange=(-1.08, 1.08), padding=0)
    pen = pg.mkPen("#33463A", width=1)
    t = np.linspace(0, 2 * np.pi, 361)
    w.plot(np.cos(t), np.sin(t), pen=pg.mkPen("#4A6352", width=1.5))
    for r in (0.2, 0.5, 1, 2, 5):
        c, rad = r / (1 + r), 1 / (1 + r)
        w.plot(c + rad * np.cos(t), rad * np.sin(t), pen=pen)
    for x in (0.2, 0.5, 1, 2, 5):
        for sgn in (1, -1):
            rr = np.concatenate([np.linspace(0, 10, 300), [50, 1000]])
            z = rr + 1j * sgn * x
            g = (z - 1) / (z + 1)
            w.plot(g.real, g.imag, pen=pen)
    w.plot([-1, 1], [0, 0], pen=pen)
    w.plot(np.cos(t) / 3, np.sin(t) / 3, pen=pg.mkPen("#6B5418", width=1, style=Qt.DashLine))
    return w


# ---------------- main window ----------------
class Main(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle(f"BoscoVNA Desktop {__version__}  by DA6BOC")
        self.resize(1280, 820)
        self.dev = None
        self.meas = None            # (f, s11, s21, where)
        self.compare = None         # (name, f, s11)
        self.busy = False
        self.cont = False
        self.folder = Path.home() / "BoscoVNA"

        self.thread = QThread()
        self.worker = Worker()
        self.worker.moveToThread(self.thread)
        self.bridge = Bridge()
        self.bridge.submit.connect(self.worker.run)
        self.worker.done.connect(self.on_done)
        self.worker.progress.connect(lambda p: self.prog.setValue(int(p * 100)))
        self.thread.start()

        root = QWidget(); self.setCentralWidget(root)
        lay = QHBoxLayout(root); lay.setContentsMargins(0, 0, 0, 0); lay.setSpacing(0)
        lay.addWidget(self.build_side())
        self.tabs = QTabWidget()
        lay.addWidget(self.tabs, 1)
        self.tabs.addTab(self.build_measure(), "Messen")
        self.tabs.addTab(self.build_antenna(), "Antenne")
        self.tabs.addTab(self.build_cable(), "Kabel")
        self.tabs.addTab(self.build_screen(), "Bildschirm")
        self.tabs.addTab(self.build_archive(), "Archiv")
        self.build_menu()
        self.statusBar().showMessage("Nicht verbunden. Gerät anstecken und VERBINDEN, oder DEMO zum Ausprobieren.")
        self.refresh_ports()
        self.live = QTimer(self); self.live.timeout.connect(self.screen_refresh)

    # ---------- side panel ----------
    def build_side(self):
        f = QFrame(); f.setObjectName("side"); f.setFixedWidth(270)
        v = QVBoxLayout(f); v.setContentsMargins(16, 16, 16, 16); v.setSpacing(8)
        t = QLabel('Bosco<span style="color:%s">VNA</span> Desktop' % GREEN_HI); t.setObjectName("title")
        v.addWidget(t)
        s = QLabel("by DA6BOC, BoscoLab"); s.setObjectName("muted"); v.addWidget(s)
        v.addSpacing(10)
        v.addWidget(self._muted("Gerät"))
        row = QHBoxLayout()
        self.port = QComboBox(); row.addWidget(self.port, 1)
        b = QPushButton("↻"); b.setFixedWidth(34); b.setToolTip("Ports neu suchen"); b.clicked.connect(self.refresh_ports); row.addWidget(b)
        v.addLayout(row)
        row = QHBoxLayout()
        self.btn_conn = QPushButton("Verbinden"); self.btn_conn.setObjectName("accent"); self.btn_conn.clicked.connect(self.connect_dev)
        self.btn_demo = QPushButton("Demo"); self.btn_demo.clicked.connect(lambda: self.connect_dev(demo=True))
        row.addWidget(self.btn_conn, 1); row.addWidget(self.btn_demo)
        v.addLayout(row)
        self.info = QLabel("-"); self.info.setObjectName("muted"); self.info.setWordWrap(True); v.addWidget(self.info)
        v.addSpacing(10)
        v.addWidget(self._muted("Sweep (Tab Messen)"))
        g = QGridLayout(); g.setHorizontalSpacing(6)
        self.e_start = QLineEdit("1M"); self.e_stop = QLineEdit("30M")
        self.e_points = QSpinBox(); self.e_points.setRange(11, 4001); self.e_points.setValue(201)
        g.addWidget(QLabel("Start"), 0, 0); g.addWidget(self.e_start, 0, 1)
        g.addWidget(QLabel("Stopp"), 1, 0); g.addWidget(self.e_stop, 1, 1)
        g.addWidget(QLabel("Punkte"), 2, 0); g.addWidget(self.e_points, 2, 1)
        v.addLayout(g)
        self.c_s21 = QCheckBox("S21 mitmessen (PORT 2)"); v.addWidget(self.c_s21)
        row = QHBoxLayout()
        self.btn_single = QPushButton("Messen"); self.btn_single.setObjectName("accent"); self.btn_single.clicked.connect(self.sweep)
        self.btn_cont = QPushButton("Dauerlauf"); self.btn_cont.setCheckable(True); self.btn_cont.toggled.connect(self.toggle_cont)
        row.addWidget(self.btn_single, 1); row.addWidget(self.btn_cont, 1)
        v.addLayout(row)
        self.prog = QProgressBar(); self.prog.setTextVisible(False); self.prog.setFixedHeight(6); v.addWidget(self.prog)
        v.addSpacing(10)
        v.addWidget(self._muted("Bezug"))
        self.z0 = QComboBox(); self.z0.addItems(["50 Ω", "75 Ω"]); self.z0.currentIndexChanged.connect(self.replot_all)
        v.addWidget(self.z0)
        v.addStretch(1)
        foot = QLabel("BoscoFab, Weißenfels\nda6boc@darc.de"); foot.setObjectName("muted"); v.addWidget(foot)
        self.set_connected(False)
        return f

    def _muted(self, text):
        l = QLabel(text.upper()); l.setObjectName("muted"); return l

    def build_menu(self):
        m = self.menuBar().addMenu("Datei")
        for text, fn in (("Touchstone exportieren…", self.export_touchstone), ("CSV exportieren…", self.export_csv),
                         ("Ansicht als Bild speichern…", self.export_png), (None, None), ("Beenden", self.close)):
            if text is None:
                m.addSeparator(); continue
            a = QAction(text, self); a.triggered.connect(fn); m.addAction(a)
        h = self.menuBar().addMenu("Hilfe")
        a = QAction("Über BoscoVNA Desktop", self); a.triggered.connect(self.about); h.addAction(a)

    # ---------- connection ----------
    def refresh_ports(self):
        self.port.clear()
        for dev, name in find_ports():
            self.port.addItem(name, dev)
        if not self.port.count():
            self.port.addItem("kein Gerät gefunden", None)

    def set_connected(self, on):
        for w in (self.btn_single, self.btn_cont):
            w.setEnabled(on)
        self.btn_conn.setText("Trennen" if on else "Verbinden")

    def connect_dev(self, demo=False):
        if self.dev and not demo:
            self.btn_cont.setChecked(False)
            self.live_box.setChecked(False)
            self.dev.close(); self.dev = None
            self.set_connected(False); self.info.setText("-")
            self.statusBar().showMessage("Getrennt")
            return
        try:
            if demo:
                if self.dev:
                    self.dev.close()
                self.dev = DemoDevice()
            else:
                port = self.port.currentData()
                if not port:
                    QMessageBox.information(self, "BoscoVNA", "Kein Gerät gefunden. Ist der NanoVNA eingeschaltet und per USB verbunden?")
                    return
                self.dev = VnaDevice(port)
            self.info.setText(self.dev.info())
            self.set_connected(True)
            self.statusBar().showMessage(f"Verbunden: {self.dev.port}")
        except DeviceError as e:
            self.dev = None
            QMessageBox.warning(self, "BoscoVNA", f"Verbindung fehlgeschlagen:\n{e}\n\nUnter Linux: Benutzer in der Gruppe dialout?")

    # ---------- jobs ----------
    def run(self, tag, fn):
        if not self.dev:
            self.statusBar().showMessage("Erst verbinden (oder Demo)"); return False
        if self.busy:
            return False
        self.busy = True
        self.prog.setValue(0)
        self.bridge.submit.emit((tag, fn))
        return True

    def on_done(self, tag, res, err):
        self.busy = False
        if err:
            self.statusBar().showMessage(f"Fehler: {err.splitlines()[-1] if err else ''}")
            self.btn_cont.setChecked(False)
            return
        if tag == "sweep":
            f, s11, s21 = res
            self.meas = (f, s11, s21, "Messen")
            self.plot_measure()
            self.statusBar().showMessage(f"Sweep {A.fmt_freq(f[0], 3)} bis {A.fmt_freq(f[-1], 3)}, {len(f)} Punkte  ({time.strftime('%H:%M:%S')})")
            if self.cont:
                QTimer.singleShot(50, self.sweep)
        elif tag == "antenna":
            f, s11, _ = res
            self.meas = (f, s11, None, "Antenne")
            self.ant_data = (f, s11)
            self.plot_antenna()
        elif tag == "cable":
            f, s11, _ = res
            self.meas = (f, s11, None, "Kabel")
            self.cab_data = (f, s11)
            self.plot_cable()
        elif tag == "screen":
            self.show_screen(res)
        elif tag == "touch":
            QTimer.singleShot(350, self.screen_refresh)

    # ---------- measure tab ----------
    def build_measure(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(12, 8, 12, 12)
        grid = QGridLayout(); grid.setSpacing(10)
        self.p_db = self._plot("Betrag (dB)")
        self.p_swr = self._plot("SWR")
        self.p_ph = self._plot("Phase (°)")
        self.p_smith = smith_widget()
        self.p_swr.setXLink(self.p_db); self.p_ph.setXLink(self.p_db)
        grid.addWidget(self.p_db, 0, 0); grid.addWidget(self.p_smith, 0, 1)
        grid.addWidget(self.p_swr, 1, 0); grid.addWidget(self.p_ph, 1, 1)
        grid.setColumnStretch(0, 3); grid.setColumnStretch(1, 2)
        v.addLayout(grid, 1)
        self.c11 = self.p_db.plot(pen=pg.mkPen(TRACES[0], width=2), name="S11")
        self.c21 = self.p_db.plot(pen=pg.mkPen(TRACES[3], width=2), name="S21")
        self.cmp_db = self.p_db.plot(pen=pg.mkPen(MUTED, width=1, style=Qt.DashLine))
        self.cswr = self.p_swr.plot(pen=pg.mkPen(TRACES[1], width=2))
        self.cmp_swr = self.p_swr.plot(pen=pg.mkPen(MUTED, width=1, style=Qt.DashLine))
        self.cph = self.p_ph.plot(pen=pg.mkPen(TRACES[2], width=2))
        self.csm = self.p_smith.plot(pen=pg.mkPen(TRACES[2], width=2))
        self.cmp_sm = self.p_smith.plot(pen=pg.mkPen(MUTED, width=1, style=Qt.DashLine))
        self.mk_dot = self.p_smith.plot([], [], pen=None, symbol="o", symbolSize=10, symbolBrush=TEXT)
        self.p_swr.setYRange(1, 6)
        self.mk = []
        for p in (self.p_db, self.p_swr, self.p_ph):
            line = pg.InfiniteLine(angle=90, movable=True, pen=pg.mkPen(TEXT, width=1, style=Qt.DashLine))
            line.sigPositionChanged.connect(self.marker_moved)
            p.addItem(line); self.mk.append(line)
        self.readout = QLabel("Marker: im Diagramm ziehen"); self.readout.setObjectName("card")
        self.readout.setTextFormat(Qt.RichText)
        v.addWidget(self.readout)
        return w

    def _plot(self, title):
        p = pg.PlotWidget()
        p.showGrid(x=True, y=True, alpha=0.18)
        p.setLabel("left", title)
        p.getAxis("bottom").setLabel("MHz")
        return p

    def toggle_cont(self, on):
        self.cont = on
        if on:
            self.sweep()

    def sweep(self):
        try:
            a, b = parse_freq(self.e_start.text()), parse_freq(self.e_stop.text())
        except ValueError:
            self.statusBar().showMessage("Start oder Stopp nicht lesbar, Beispiel: 7M, 14.35M, 145000k"); return
        if not (10e3 <= a < b <= 1.5e9):
            self.statusBar().showMessage("Bereich 10 kHz bis 1,5 GHz, Start kleiner als Stopp"); return
        n, s21, dev = self.e_points.value(), self.c_s21.isChecked(), self.dev
        self.run("sweep", lambda prog: dev.scan(a, b, n, s21, prog))

    def z0v(self):
        return 75.0 if self.z0.currentIndex() == 1 else 50.0

    def plot_measure(self):
        if not self.meas or self.meas[3] != "Messen":
            return
        f, s11, s21, _ = self.meas
        x = f / 1e6
        self.c11.setData(x, A.db(s11))
        self.c21.setData(x, A.db(s21)) if s21 is not None else self.c21.setData([], [])
        self.cswr.setData(x, np.minimum(A.swr(s11, self.z0v()), 30))
        self.cph.setData(x, A.phase(s11))
        g = A.reref(s11, self.z0v())
        self.csm.setData(g.real, g.imag)
        if self.compare:
            name, cf, cs = self.compare
            self.cmp_db.setData(cf / 1e6, A.db(cs)); self.cmp_swr.setData(cf / 1e6, np.minimum(A.swr(cs, self.z0v()), 30))
            cg = A.reref(cs, self.z0v()); self.cmp_sm.setData(cg.real, cg.imag)
        else:
            for c in (self.cmp_db, self.cmp_swr, self.cmp_sm):
                c.setData([], [])
        pos = self.mk[0].value()
        if not (x[0] <= pos <= x[-1]):
            i = int(np.argmin(A.swr(s11)))
            for l in self.mk:
                l.blockSignals(True); l.setValue(x[i]); l.blockSignals(False)
        self.marker_moved()

    def marker_moved(self, line=None):
        if line is not None:
            for l in self.mk:
                if l is not line:
                    l.blockSignals(True); l.setValue(line.value()); l.blockSignals(False)
        if not self.meas or self.meas[3] != "Messen":
            return
        f, s11, s21, _ = self.meas
        i = int(np.argmin(np.abs(f / 1e6 - self.mk[0].value())))
        g = s11[i]; z = A.zin(g); w = 2 * np.pi * f[i]
        gr = A.reref(g, self.z0v())
        self.mk_dot.setData([gr.real], [gr.imag])
        if abs(z.imag) < 0.05:
            lc = "-"
        elif z.imag > 0:
            l = z.imag / w * 1e9; lc = f"{l:.1f} nH" if l < 1000 else f"{l / 1000:.2f} µH"
        else:
            c = -1e12 / (w * z.imag); lc = f"{c:.1f} pF" if c < 1000 else f"{c / 1000:.2f} nF"
        s = (f"<b>{A.fmt_freq(f[i])}</b> &nbsp;&nbsp; S11 <b>{A.db(g):.2f} dB</b> &nbsp; SWR <b style='color:{swr_color(float(A.swr(g, self.z0v())))}'>{float(A.swr(g, self.z0v())):.2f}</b>"
             f" &nbsp; Z <b>{z.real:.1f} {'+' if z.imag >= 0 else '-'} j{abs(z.imag):.1f} Ω</b> &nbsp; Phase {A.phase(g):.1f}° &nbsp; {lc}")
        if s21 is not None:
            s += f" &nbsp;&nbsp; S21 <b>{A.db(s21[i]):.2f} dB</b> {A.phase(s21[i]):.1f}°"
        self.readout.setText(s)

    def replot_all(self):
        self.plot_measure()
        if getattr(self, "ant_data", None):
            self.plot_antenna()

    # ---------- antenna tab ----------
    def build_antenna(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(12, 8, 12, 12)
        row = QHBoxLayout()
        self.band = QComboBox()
        for name, lo, hi in A.BANDS:
            self.band.addItem(f"{name}   ({A.fmt_freq(lo, 3)} bis {A.fmt_freq(hi, 3)})")
        self.band.setCurrentIndex(5)
        b = QPushButton("Band messen"); b.setObjectName("accent"); b.clicked.connect(self.antenna_measure)
        row.addWidget(QLabel("Band")); row.addWidget(self.band, 1); row.addWidget(b)
        v.addLayout(row)
        top = QHBoxLayout()
        card = QFrame(); card.setStyleSheet(f"background:{PANEL}; border-radius:10px;")
        cv = QVBoxLayout(card)
        self.a_title = QLabel("NIEDRIGSTES SWR"); self.a_title.setObjectName("muted")
        self.a_big = QLabel("-"); self.a_big.setObjectName("big"); self.a_big.setAlignment(Qt.AlignCenter)
        self.a_freq = QLabel(""); self.a_freq.setAlignment(Qt.AlignCenter); self.a_freq.setStyleSheet("font-size:20px;")
        self.a_stars = QLabel(""); self.a_stars.setAlignment(Qt.AlignCenter); self.a_stars.setStyleSheet(f"font-size:22px; color:{WARN};")
        for x in (self.a_title, self.a_big, self.a_freq, self.a_stars):
            cv.addWidget(x)
        card.setFixedWidth(330)
        top.addWidget(card)
        self.a_detail = QLabel(""); self.a_detail.setObjectName("card"); self.a_detail.setTextFormat(Qt.RichText)
        self.a_detail.setAlignment(Qt.AlignTop | Qt.AlignLeft)
        top.addWidget(self.a_detail, 1)
        v.addLayout(top)
        self.p_ant = self._plot("SWR")
        self.p_ant.setYRange(1, 5)
        self.a_region = pg.LinearRegionItem(movable=False, brush=pg.mkBrush(0, 128, 0, 40), pen=pg.mkPen(GREEN))
        self.p_ant.addItem(self.a_region)
        self.p_ant.addItem(pg.InfiniteLine(pos=2, angle=0, pen=pg.mkPen(WARN, style=Qt.DashLine)))
        self.c_ant = self.p_ant.plot(pen=pg.mkPen(TRACES[0], width=2.5))
        self.c_ant_cmp = self.p_ant.plot(pen=pg.mkPen(MUTED, width=1, style=Qt.DashLine))
        v.addWidget(self.p_ant, 1)
        return w

    def antenna_measure(self):
        name, lo, hi = A.BANDS[self.band.currentIndex()]
        a, b = A.band_sweep(lo, hi)
        dev = self.dev
        self.run("antenna", lambda prog: dev.scan(a, b, 201, False, prog))

    def plot_antenna(self):
        f, s = self.ant_data
        name, lo, hi = A.BANDS[self.band.currentIndex()]
        z0 = self.z0v()
        r = A.antenna(f, s, z0, lo, hi)
        v = r["best_swr"]
        self.a_title.setText(f"NIEDRIGSTES SWR   {name}")
        self.a_big.setText(f"{v:.2f}" if v < 10 else f"{v:.0f}")
        self.a_big.setStyleSheet(f"color:{swr_color(v)}; font-size:64px; font-weight:700;")
        self.a_freq.setText(A.fmt_freq(r["best_f"]))
        n = A.stars(v); self.a_stars.setText("★" * n + "☆" * (5 - n))
        z = r["z"]
        bw = "SWR nie unter 2" if r["bw"] is None else (("> " if r["bw_open"] else "") + A.fmt_freq(r["bw"], 1))
        h = r["hint"]
        hint = "passt" if abs(h) < 0.3 else (f"kürzen um etwa {-h:.1f} %" if h < 0 else f"verlängern um etwa {h:.1f} %")
        if r["best_i"] in (0, len(f) - 1):
            hint = "Minimum am Rand des Sweeps"
        rl = -A.db(A.reref(s[r["best_i"]], z0))
        rows = [("Impedanz", f"{z.real:.1f} {'+' if z.imag >= 0 else '-'} j{abs(z.imag):.1f} Ω"),
                ("Rückflussdämpfung", f"{rl:.1f} dB"), ("Bandbreite SWR 2", bw),
                ("SWR an den Bandkanten", f"{r['edge_lo']:.2f}  /  {r['edge_hi']:.2f}"),
                ("Resonanz (X = 0)", A.fmt_freq(r["res_f"]) if r["res_f"] else "außerhalb"),
                ("Bezogen auf die Bandmitte", hint)]
        self.a_detail.setText("<table cellspacing=6>" + "".join(
            f"<tr><td style='color:{MUTED}'>{k}</td><td><b>{val}</b></td></tr>" for k, val in rows) + "</table>")
        x = f / 1e6
        self.c_ant.setData(x, np.minimum(A.swr(s, z0), 10))
        self.a_region.setRegion((lo / 1e6, hi / 1e6))
        self.p_ant.setXRange(x[0], x[-1])
        if self.compare:
            _, cf, cs = self.compare
            self.c_ant_cmp.setData(cf / 1e6, np.minimum(A.swr(cs, z0), 10))
        else:
            self.c_ant_cmp.setData([], [])

    # ---------- cable tab ----------
    def build_cable(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(12, 8, 12, 12)
        row = QHBoxLayout()
        self.cable = QComboBox()
        for name, vf in A.CABLES:
            self.cable.addItem(f"{name}  (VF {vf:.2f})", vf)
        self.cable.addItem("Eigener Wert", 0)
        self.vf = QDoubleSpinBox(); self.vf.setRange(0.4, 1.0); self.vf.setSingleStep(0.01); self.vf.setValue(0.66)
        self.cable.currentIndexChanged.connect(lambda i: self.cable.currentData() and self.vf.setValue(self.cable.currentData()))
        self.clen = QComboBox(); self.clen.addItems(["10 m", "25 m", "50 m", "100 m", "200 m"]); self.clen.setCurrentIndex(2)
        b = QPushButton("Kabel messen"); b.setObjectName("accent"); b.clicked.connect(self.cable_measure)
        for x in (QLabel("Kabel"), self.cable, QLabel("VF"), self.vf, QLabel("Bereich"), self.clen):
            row.addWidget(x)
        row.addStretch(1); row.addWidget(b)
        v.addLayout(row)
        row = QHBoxLayout()
        self.r_imp = QRadioButton("Impedanz über die Länge"); self.r_ref = QRadioButton("Reflexion"); self.r_imp.setChecked(True)
        grp = QButtonGroup(w); grp.addButton(self.r_imp); grp.addButton(self.r_ref)
        self.r_imp.toggled.connect(lambda: getattr(self, "cab_data", None) and self.plot_cable())
        row.addWidget(self.r_imp); row.addWidget(self.r_ref); row.addStretch(1)
        b2 = QPushButton("VF aus echter Länge…"); b2.clicked.connect(self.vf_from_length); row.addWidget(b2)
        v.addLayout(row)
        mid = QHBoxLayout()
        self.p_cab = self._plot("Ω")
        self.p_cab.getAxis("bottom").setLabel("m")
        self.c_cab = self.p_cab.plot(pen=pg.mkPen(TRACES[0], width=2))
        self.cab_line = pg.InfiniteLine(angle=90, pen=pg.mkPen(TEXT, style=Qt.DashLine)); self.p_cab.addItem(self.cab_line)
        mid.addWidget(self.p_cab, 1)
        self.cab_info = QLabel("Ende des Kabels offen lassen oder kurzschließen, dann KABEL MESSEN.\n"
                               "Vorher am Gerät für diesen Bereich kalibrieren (KAL oder Tab KABEL).")
        self.cab_info.setObjectName("card"); self.cab_info.setFixedWidth(330); self.cab_info.setWordWrap(True)
        self.cab_info.setTextFormat(Qt.RichText); self.cab_info.setAlignment(Qt.AlignTop)
        mid.addWidget(self.cab_info)
        v.addLayout(mid, 1)
        return w

    def cable_length(self):
        return float(self.clen.currentText().split()[0])

    def cable_measure(self):
        df, n = A.tdr_grid(self.cable_length(), self.vf.value())
        df = max(df, 10e3)
        dev = self.dev
        self.cab_df = df
        self.run("cable", lambda prog: dev.scan(df, df * n, n, False, prog))

    def plot_cable(self):
        f, s = self.cab_data
        vf, length = self.vf.value(), self.cable_length()
        d, imp, z = A.tdr(s, self.cab_df, vf, length)
        k = 2 + int(np.argmax(np.abs(imp[2:])))
        if self.r_imp.isChecked():
            self.c_cab.setData(d, np.minimum(z, 300)); self.p_cab.setLabel("left", "Ω"); self.p_cab.setYRange(0, 200)
        else:
            self.c_cab.setData(d, imp); self.p_cab.setLabel("left", "Reflexion"); self.p_cab.setYRange(-1, 1)
        self.cab_line.setValue(d[k])
        end = "offen" if imp[k] > 0.15 else "Kurzschluss" if imp[k] < -0.15 else "unklar"
        rows = [("Größte Reflexion", f"{d[k]:.2f} m"), ("Ende", end), ("Reflexion dort", f"{imp[k]:.2f}")]
        loss = []
        for name, fc in (("160 m", 1.85e6), ("80 m", 3.65e6), ("40 m", 7.1e6), ("20 m", 14.175e6), ("10 m", 28.85e6),
                         ("6 m", 51e6), ("2 m", 145e6), ("70 cm", 435e6), ("23 cm", 1270e6)):
            if f[0] <= fc <= f[-1]:
                l = A.cable_loss(f, s, fc)
                loss.append((name, f"{l:.2f} dB" + (f"  ({l * 100 / d[k]:.1f} dB/100 m)" if d[k] > 1 else "")))
        html = "<table cellspacing=5>" + "".join(f"<tr><td style='color:{MUTED}'>{a}</td><td><b>{b}</b></td></tr>" for a, b in rows)
        if loss:
            html += f"<tr><td colspan=2><br><span style='color:{MUTED}'>Kabeldämpfung (Ende offen oder kurz)</span></td></tr>"
            html += "".join(f"<tr><td>{a}</td><td><b>{b}</b></td></tr>" for a, b in loss)
        self.cab_info.setText(html + "</table>")
        self.cab_peak = d[k]

    def vf_from_length(self):
        if not getattr(self, "cab_peak", None):
            QMessageBox.information(self, "BoscoVNA", "Erst ein Kabel messen (Ende offen oder kurz)."); return
        val, ok = QInputDialog.getDouble(self, "Echte Länge", "Echte Kabellänge in Metern:", self.cab_peak, 0.1, 1000, 2)
        if ok:
            vf = self.vf.value() * val / self.cab_peak
            if 0.4 <= vf <= 1.0:
                self.cable.setCurrentIndex(self.cable.count() - 1); self.vf.setValue(vf)
                self.statusBar().showMessage(f"VF aus der echten Länge: {vf:.3f}")
                self.plot_cable()
            else:
                QMessageBox.warning(self, "BoscoVNA", "Die Länge passt nicht zur Messung.")

    # ---------- screen tab ----------
    def build_screen(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(12, 8, 12, 12)
        row = QHBoxLayout()
        b = QPushButton("Bild holen"); b.setObjectName("accent"); b.clicked.connect(self.screen_refresh); row.addWidget(b)
        self.live_box = QCheckBox("Live"); self.live_box.toggled.connect(lambda on: self.live.start(1500) if on else self.live.stop())
        row.addWidget(self.live_box)
        b = QPushButton("Als PNG speichern…"); b.clicked.connect(self.screen_save); row.addWidget(b)
        row.addStretch(1)
        row.addWidget(QLabel("Wippe:"))
        for text, k in (("↑", "up"), ("↓", "down"), ("Drücken", "push"), ("Lang", "long")):
            bb = QPushButton(text); bb.clicked.connect(lambda _=False, k=k: self.send_key(k)); row.addWidget(bb)
        v.addLayout(row)
        self.screen = QLabel("Noch kein Bild. Das Gerät liefert es über den Befehl capture.")
        self.screen.setAlignment(Qt.AlignCenter); self.screen.setFixedSize(SCREEN_W, SCREEN_H)
        self.screen.setStyleSheet(f"background:{PANEL}; border-radius:6px;")
        self.screen.mousePressEvent = self.screen_click
        v.addWidget(self.screen, 0, Qt.AlignHCenter)
        hint = QLabel("Ins Bild klicken tippt auf das Display des NanoVNA."); hint.setObjectName("muted")
        v.addWidget(hint, 0, Qt.AlignHCenter)
        v.addStretch(1)
        self.screen_img = None
        return w

    def screen_refresh(self):
        dev = self.dev
        if self.dev:
            self.run("screen", lambda prog: dev.capture())

    def show_screen(self, rgb):
        self.screen_img = np.ascontiguousarray(rgb)
        img = QImage(self.screen_img.data, SCREEN_W, SCREEN_H, SCREEN_W * 3, QImage.Format_RGB888)
        self.screen.setPixmap(QPixmap.fromImage(img.copy()))

    def screen_click(self, ev):
        x, y = int(ev.position().x()), int(ev.position().y())
        dev = self.dev
        self.run("touch", lambda prog: dev.touch(x, y))

    def send_key(self, k):
        dev = self.dev
        self.run("touch", lambda prog: dev.key(k))

    def screen_save(self):
        if self.screen_img is None:
            return
        fn, _ = QFileDialog.getSaveFileName(self, "Bildschirm speichern", str(self.folder / f"boscovna_{time.strftime('%Y%m%d_%H%M%S')}.png"), "PNG (*.png)")
        if fn:
            self.screen.pixmap().save(fn)

    # ---------- archive tab ----------
    def build_archive(self):
        w = QWidget(); v = QVBoxLayout(w); v.setContentsMargins(12, 8, 12, 12)
        self.arch_label = QLabel(); self.arch_label.setObjectName("muted"); v.addWidget(self.arch_label)
        row = QHBoxLayout()
        self.arch = QListWidget(); row.addWidget(self.arch, 1)
        col = QVBoxLayout()
        for text, fn, acc in (("Aktuelle Messung speichern…", self.arch_save, True), ("Als Vergleich anzeigen", self.arch_compare, False),
                              ("Vergleich aus", self.arch_nocompare, False), ("Löschen", self.arch_delete, False),
                              ("Ordner öffnen", lambda: QDesktopServices.openUrl(QUrl.fromLocalFile(str(self.folder))), False)):
            b = QPushButton(text); b.clicked.connect(fn)
            if acc:
                b.setObjectName("accent")
            col.addWidget(b)
        col.addStretch(1)
        row.addLayout(col)
        v.addLayout(row, 1)
        self.arch_refresh()
        return w

    def arch_refresh(self):
        self.folder.mkdir(parents=True, exist_ok=True)
        self.arch_label.setText(f"Messungen in {self.folder}  (Touchstone, auch für andere Programme lesbar)")
        self.arch.clear()
        for p in sorted(self.folder.glob("*.s[12]p"), key=lambda p: p.stat().st_mtime, reverse=True):
            self.arch.addItem(p.name)

    def arch_save(self):
        if not self.meas:
            QMessageBox.information(self, "BoscoVNA", "Noch keine Messung."); return
        f, s11, s21, where = self.meas
        name, ok = QInputDialog.getText(self, "Speichern", "Name der Messung:", text=f"{where}_{time.strftime('%Y%m%d_%H%M')}")
        if not ok or not name.strip():
            return
        safe = "".join(c for c in name.strip() if c.isalnum() or c in " ._-").strip()
        p = self.folder / (safe + (".s2p" if s21 is not None else ".s1p"))
        p.write_text(A.touchstone(f, s11, s21, f"BoscoVNA Desktop, {where}, {time.strftime('%Y-%m-%d %H:%M')}"))
        self.arch_refresh()
        self.statusBar().showMessage(f"Gespeichert: {p}")

    def arch_compare(self):
        it = self.arch.currentItem()
        if not it:
            return
        f, s11, s21 = A.read_touchstone((self.folder / it.text()).read_text())
        self.compare = (it.text(), f, s11)
        self.replot_all()
        self.statusBar().showMessage(f"Vergleich: {it.text()} (gestrichelt)")

    def arch_nocompare(self):
        self.compare = None
        self.replot_all()

    def arch_delete(self):
        it = self.arch.currentItem()
        if it and QMessageBox.question(self, "Löschen", f"{it.text()} löschen?") == QMessageBox.Yes:
            (self.folder / it.text()).unlink(missing_ok=True)
            self.arch_refresh()

    # ---------- export ----------
    def export_touchstone(self):
        if not self.meas:
            return
        f, s11, s21, where = self.meas
        ext = ".s2p" if s21 is not None else ".s1p"
        fn, _ = QFileDialog.getSaveFileName(self, "Touchstone", str(self.folder / f"{where}{ext}"), f"Touchstone (*{ext})")
        if fn:
            Path(fn).write_text(A.touchstone(f, s11, s21))

    def export_csv(self):
        if not self.meas:
            return
        f, s11, s21, where = self.meas
        fn, _ = QFileDialog.getSaveFileName(self, "CSV", str(self.folder / f"{where}.csv"), "CSV (*.csv)")
        if fn:
            Path(fn).write_text(A.csv_text(f, s11, s21))

    def export_png(self):
        fn, _ = QFileDialog.getSaveFileName(self, "Bild", str(self.folder / f"ansicht_{time.strftime('%Y%m%d_%H%M%S')}.png"), "PNG (*.png)")
        if fn:
            self.tabs.currentWidget().grab().save(fn)

    def about(self):
        QMessageBox.about(self, "BoscoVNA Desktop",
                          f"<b>BoscoVNA Desktop {__version__}</b><br>für den NanoVNA-F HW3.1 mit BoscoVNA-Firmware<br><br>"
                          "Rudolf Schuba, DA6BOC (BoscoLab)<br>BoscoFab ist eine Firma von BoscoLab<br>da6boc@darc.de<br><br>"
                          "Freie Software unter der GNU GPL Version 3 oder neuer.<br>github.com/BoscoLAB/BoscoVNA")

    def closeEvent(self, ev):
        self.live.stop()
        if self.dev:
            self.dev.close()
        self.thread.quit(); self.thread.wait(2000)
        super().closeEvent(ev)


def main():
    pg.setConfigOptions(antialias=True, background=BG, foreground=MUTED)
    app = QApplication(sys.argv)
    app.setApplicationName("BoscoVNA Desktop")
    app.setStyleSheet(STYLE)
    w = Main()
    w.show()
    if "--demo" in sys.argv:
        w.connect_dev(demo=True)
    sys.exit(app.exec())
