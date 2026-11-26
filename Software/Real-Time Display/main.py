"""Real-time scrolling display (producer/consumer), Python port of the LabVIEW sine display.

Producer thread: generates samples (replace with the magnetometer read) and puts them on a queue.
Consumer (UI thread): a QTimer drains the queue, scrolls the buffer, redraws plot and stats.
Rule: only the UI thread touches widgets.
"""

import queue
import sys
import threading
import time

import numpy as np
import pyqtgraph as pg
from PySide6 import QtCore, QtWidgets

DEFAULT_SAMPLE_RATE_HZ = 1000
MIN_SAMPLE_RATE_HZ = 1000
MAX_SAMPLE_RATE_HZ = 5000
WINDOW_S = 5.0  # seconds visible on the chart, whatever the sample rate
UI_INTERVAL_MS = 16  # redraw period (~60 fps)

data_q: "queue.Queue[float]" = queue.Queue()
stop_event = threading.Event()
# Written by the UI thread, read by the producer. A plain float is safe to share under the GIL.
sample_rate_hz: float = DEFAULT_SAMPLE_RATE_HZ


def producer() -> None:
    """Stand-in for the sensor read loop. Paces itself on absolute time to avoid drift.

    When the sample rate changes, the timing restarts from now, and the signal time carries on from
    where it was, so the sine keeps its phase.
    """
    rate = sample_rate_hz
    t0 = time.perf_counter()
    t_start = 0.0  # signal time at t0
    n = 0
    while not stop_event.is_set():
        if sample_rate_hz != rate:
            t_start += n / rate
            rate = sample_rate_hz
            t0 = time.perf_counter()
            n = 0
        t = t_start + n / rate
        data_q.put(np.sin(2 * np.pi * 1.0 * t))
        n += 1
        delay = t0 + n / rate - time.perf_counter()
        if delay > 0:
            time.sleep(delay)


class Window(QtWidgets.QWidget):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("Real-Time Display")

        self.plot = pg.PlotWidget()
        self.plot.showGrid(x=True, y=True, alpha=0.3)
        self.plot.setLabel("bottom", "Time", units="s")
        self.plot.setLabel("left", "Amplitude")
        self.plot.setYRange(-1.2, 1.2)
        self.plot.setXRange(-WINDOW_S, 0, padding=0)
        self.curve = self.plot.plot(pen=pg.mkPen("y", width=1.5))
        # Up to 25,000 points at 5 kHz: let pyqtgraph thin them to what the screen can show.
        self.curve.setDownsampling(auto=True, method="peak")
        self.curve.setClipToView(True)

        self.stats = QtWidgets.QLabel()
        self.stats.setStyleSheet("font-family: Consolas; font-size: 11pt;")

        self.pause_btn = QtWidgets.QPushButton("Pause")
        self.pause_btn.setCheckable(True)
        self.pause_btn.toggled.connect(self.on_pause)

        self.rate_spin = QtWidgets.QSpinBox()
        self.rate_spin.setRange(MIN_SAMPLE_RATE_HZ, MAX_SAMPLE_RATE_HZ)
        self.rate_spin.setValue(DEFAULT_SAMPLE_RATE_HZ)
        self.rate_spin.setSuffix(" Hz")
        # Apply typed values on Enter, not per keystroke.
        self.rate_spin.setKeyboardTracking(False)
        self.rate_spin.valueChanged.connect(self.on_rate_changed)

        bottom = QtWidgets.QHBoxLayout()
        bottom.addWidget(self.stats, stretch=1)
        bottom.addWidget(QtWidgets.QLabel("Sample rate"))
        bottom.addWidget(self.rate_spin)
        bottom.addWidget(self.pause_btn)

        layout = QtWidgets.QVBoxLayout(self)
        layout.addWidget(self.plot)
        layout.addLayout(bottom)

        self.reset_history(DEFAULT_SAMPLE_RATE_HZ)
        self.paused = False

        self.timer = QtCore.QTimer(self)
        self.timer.timeout.connect(self.update_ui)
        self.timer.start(UI_INTERVAL_MS)

    def reset_history(self, rate_hz: float) -> None:
        """Size the buffer to hold WINDOW_S seconds at rate_hz, and clear it."""
        n = max(1, round(WINDOW_S * rate_hz))
        self.buf = np.zeros(n)
        self.t_axis = (np.arange(n) - n) / rate_hz

    def on_rate_changed(self, rate_hz: int) -> None:
        global sample_rate_hz
        sample_rate_hz = float(rate_hz)
        # Clear the history: samples taken at the old rate would sit on the wrong time axis.
        self.reset_history(rate_hz)
        self.curve.setData(self.t_axis, self.buf)

    def on_pause(self, checked: bool) -> None:
        self.paused = checked
        self.pause_btn.setText("Resume" if checked else "Pause")

    def update_ui(self) -> None:
        # Always drain the queue so it can't grow unbounded, even while paused.
        new = []
        try:
            while True:
                new.append(data_q.get_nowait())
        except queue.Empty:
            pass
        if not new or self.paused:
            return

        new = np.asarray(new[-len(self.buf) :])
        self.buf = np.roll(self.buf, -len(new))
        self.buf[-len(new) :] = new
        self.curve.setData(self.t_axis, self.buf)

        self.stats.setText(
            f"mean {self.buf.mean():+.3f}   rms {np.sqrt(np.mean(self.buf**2)):.3f}   "
            f"min {self.buf.min():+.3f}   max {self.buf.max():+.3f}"
        )

    def closeEvent(self, event) -> None:
        stop_event.set()
        super().closeEvent(event)


def main() -> None:
    app = QtWidgets.QApplication(sys.argv)
    threading.Thread(target=producer, daemon=True).start()
    w = Window()
    w.resize(900, 450)
    w.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
