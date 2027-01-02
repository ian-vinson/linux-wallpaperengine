#!/usr/bin/env python3
"""A window like the editor's canvas. Throwaway, see README.md.

  canvas.py SOCKET PREVIEW MASKFILE WIDTHxHEIGHT TEXTURE SCREEN LOG [CHAIN]

Paints on a mask with the mouse, tells the engine what changed, and shows the engine's picture. With CHAIN "own" it also
draws the mark of the brush itself, without waiting for the engine. Writes how long each part took."""
import json, mmap, os, socket, struct, sys, time

from PySide6.QtCore import QPointF, QRect, Qt, QTimer
from PySide6.QtGui import QColor, QImage, QPainter, QRadialGradient
from PySide6.QtWidgets import QApplication, QWidget

RADIUS = 30  # of the brush, on the canvas


class Canvas(QWidget):
    def __init__(self, control, preview, mask, size, texture, screen, log, own):
        super().__init__()
        self.own, self.texture, self.screen_name, self.log = own, texture, screen, open(log, "w", buffering=1)
        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.connect(control)
        self.file = mask
        # Qt paints straight into the file that the engine reads
        with open(mask, "r+b") as opened:
            self.memory = mmap.mmap(opened.fileno(), 0)
        self.mask = QImage(self.memory, *size, size[0], QImage.Format.Format_Grayscale8)
        # a picture of its own over the engine's, as large as the canvas
        self.marks = QImage(1280, 720, QImage.Format.Format_ARGB32_Premultiplied)
        self.marks.fill(0)
        with open(preview, "r+b") as opened:
            self.picture = mmap.mmap(opened.fileno(), 0, prot=mmap.PROT_READ)
        self.width_, self.height_ = struct.unpack_from("<2I", self.picture, 8)
        self.seen, self.waiting, self.answer = 0, [], b""
        self.dirty, self.busy = QRect(), False
        self.timer = QTimer(self, interval=1, timerType=Qt.TimerType.PreciseTimer)
        self.timer.timeout.connect(self.look)
        self.timer.start()
        self.socket.setblocking(False)

    def mousePressEvent(self, event):
        self.dab(event.position(), time.monotonic())

    def mouseMoveEvent(self, event):
        if event.buttons() & Qt.MouseButton.LeftButton:
            self.dab(event.position(), time.monotonic())

    @staticmethod
    def brush(painter, middle, radius, color):
        soft = QRadialGradient(middle, radius)
        soft.setColorAt(0, color)
        soft.setColorAt(0.5, color)
        soft.setColorAt(1, QColor(color.red(), color.green(), color.blue(), 0))
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(soft)
        painter.drawEllipse(middle, radius, radius)

    def dab(self, place, began):
        scale = self.mask.width() / self.width()
        middle, radius = QPointF(place.x() * scale, place.y() * scale), RADIUS * scale
        painter = QPainter(self.mask)
        self.brush(painter, middle, radius, QColor(255, 255, 255))
        painter.end()
        if self.own:
            painter = QPainter(self.marks)
            self.brush(painter, place, RADIUS, QColor(255, 26, 51, 150))
            painter.end()
            self.update()
        area = QRect(int(middle.x() - radius), int(middle.y() - radius), int(2 * radius) + 2, int(2 * radius) + 2)
        self.dirty = self.dirty.united(area & self.mask.rect())
        self.log.write(f"brush {1000 * (time.monotonic() - began):.2f}\n")
        self.send()

    def send(self):
        """Only one at a time. What's painted meanwhile goes with the next one."""
        if self.busy or self.dirty.isEmpty():
            return
        d, self.dirty, self.busy, self.sent = self.dirty, QRect(), True, time.monotonic()
        self.socket.sendall((json.dumps({
            "cmd": "paint", "screen": self.screen_name, "texture": self.texture, "file": self.file,
            "size": [self.mask.width(), self.mask.height()], "area": [d.x(), d.y(), d.width(), d.height()]}) + "\n").encode())

    def look(self):
        try:
            self.answer += self.socket.recv(4096)
        except BlockingIOError:
            pass
        while b"\n" in self.answer:
            line, self.answer = self.answer.split(b"\n", 1)
            answer = json.loads(line)
            if "ok" in answer:
                self.busy = False
                self.log.write(f"told {1000 * (time.monotonic() - self.sent):.2f}\n" if answer["ok"] else f"FAILED {line}\n")
                self.send()
        number = struct.unpack_from("<Q", self.picture)[0]
        if number != self.seen:
            self.seen = number
            self.update()

    def paintEvent(self, _event):
        if not self.seen:
            return
        began, length = time.monotonic(), self.width_ * self.height_ * 4
        start = 4096 + self.seen % 2 * length
        frame = QImage(memoryview(self.picture)[start:start + length], self.width_, self.height_, QImage.Format.Format_RGB32)
        painter = QPainter(self)
        painter.drawImage(self.rect(), frame)
        if self.own:
            painter.drawImage(0, 0, self.marks)
        painter.end()
        self.log.write(f"draw {1000 * (time.monotonic() - began):.2f}\n")


if __name__ == "__main__":
    app = QApplication(sys.argv)
    control, preview, mask, size, texture, screen, log, *more = sys.argv[1:]
    canvas = Canvas(control, preview, mask, tuple(map(int, size.split("x"))), texture, screen, log, "own" in more)
    canvas.setScreen(next(s for s in app.screens() if s.geometry().x() == 0))
    canvas.showFullScreen()
    app.exec()
