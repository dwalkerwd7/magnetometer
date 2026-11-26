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

SAMPLE_RATE_HZ = 1000    # producer rate
HISTORY_SAMPLES = 2000   # points visible on the chart (2 s at 1 kHz)
UI_INTERVAL_MS = 33      # redraw period (~30 fps)

data_q: "queue.Queue[float]" = queue.Queue()
stop_event = threading.Event()


def producer() -> None:
    """Stand-in for the sensor read loop. Paces itself on absolute time to avoid drift."""
    period = 1.0 / SAMPLE_RATE_HZ
    t0 = time.perf_counter()
    n = 0
    while not stop_event.is_set():
        t = n * period
        data_q.put(np.sin(2 * np.pi * 1.0 * t))
        n += 1
        delay = t0 + n * period - time.perf_counter()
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
        self.curve = self.plot.plot(pen=pg.mkPen("y", width=1.5))

        self.stats = QtWidgets.QLabel()
        self.stats.setStyleSheet("font-family: Consolas; font-size: 11pt;")

        self.pause_btn = QtWidgets.QPushButton("Pause")
        self.pause_btn.setCheckable(True)
        self.pause_btn.toggled.connect(self.on_pause)

        bottom = QtWidgets.QHBoxLayout()
        bottom.addWidget(self.stats, stretch=1)
        bottom.addWidget(self.pause_btn)

        layout = QtWidgets.QVBoxLayout(self)
        layout.addWidget(self.plot)
        layout.addLayout(bottom)

        self.buf = np.zeros(HISTORY_SAMPLES)
        self.t_axis = (np.arange(HISTORY_SAMPLES) - HISTORY_SAMPLES) / SAMPLE_RATE_HZ
        self.paused = False

        self.timer = QtCore.QTimer(self)
        self.timer.timeout.connect(self.update_ui)
        self.timer.start(UI_INTERVAL_MS)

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

        new = np.asarray(new[-HISTORY_SAMPLES:])
        self.buf = np.roll(self.buf, -len(new))
        self.buf[-len(new):] = new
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
