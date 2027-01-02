#!/usr/bin/env python3
"""Measures how long a brush stroke takes to appear.  test_painting.py ENGINE OUT PYTHON_WITH_PYSIDE6

The engine shows the example on the second monitor and hands its picture to canvas.py on the first one. A pointer made by
KWin presses at places nobody painted yet, and the screen is read at that place until it turns red. The screen can only be
read every few milliseconds, so each result lies between the last look without the mark and the first one with it."""
import ctypes, json, os, random, shutil, signal, subprocess, sys, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "compare"), str(HERE)]
sys.dont_write_bytecode = True
import capture, mural_scene, private
from test_monitors import outside
from test_scene import start, stop

MASK = "1920x1080"
TEXTURE = "mask-2-1"


def red(bus, x, y):
    """Whether this place is marked, and when it was looked at"""
    import dbus
    began = time.monotonic()
    r, w = os.pipe()
    kwin = dbus.Interface(bus.get_object("org.kde.KWin", "/org/kde/KWin/ScreenShot2", introspect=False), "org.kde.KWin.ScreenShot2")
    meta = kwin.CaptureArea(dbus.Int32(x - 2), dbus.Int32(y - 2), dbus.UInt32(4), dbus.UInt32(4),
                            dbus.Dictionary({}, signature="sv"), dbus.types.UnixFd(w), timeout=10)
    os.close(w)
    data = b""
    while part := os.read(r, 4096):
        data += part
    os.close(r)
    middle = data[int(meta["stride"]) * 2 + 8:][:3]
    b, g, r = middle if int(meta["format"]) in (4, 5, 6) else middle[::-1]
    return r > 90 and r > 2 * g and r > 1.5 * b, began, time.monotonic()


def button(pointer, down):
    lib = pointer.lib
    lib.ei_device_button_button.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_bool]
    lib.ei_device_button_button.restype = None
    lib.ei_device_button_button(pointer.device, 0x110, down)
    lib.ei_device_frame(pointer.device, lib.ei_now(pointer.ei))
    lib.ei_dispatch(pointer.ei)


def spread(values):
    values = sorted(values)
    return f"{values[len(values) // 2]:.0f} ms, 9 of 10 under {values[int(len(values) * 0.9)]:.0f} ms, longest {values[-1]:.0f} ms"


def measure(bus, pointer, places, wait=1.0):
    """For each place the earliest and latest it can have appeared"""
    early, late, missed = [], [], []
    for x, y in places:
        pointer.move(x, y)
        # at any moment between two pictures
        time.sleep(0.05 + random.random() / 15)
        before = red(bus, x, y)
        if before[0]:
            continue
        pressed = time.monotonic()
        button(pointer, True)
        last, found = pressed, None
        while time.monotonic() - pressed < wait:
            found, began, ended = red(bus, x, y)
            if found:
                early.append(1000 * max(0, last - pressed))
                late.append(1000 * (ended - pressed))
                break
            last = began
        if not found:
            missed.append((x, y))
        button(pointer, False)
    return early, late, missed


def grid(offset):
    return [(x, y) for y in range(60 + offset[1], 700, 130) for x in range(60 + offset[0], 1240, 140)]


def inside(job):
    import dbus
    bus, out, python = dbus.SessionBus(), Path(job["out"]), (Path(job["out"]) / "python").read_text()
    bus.get_object("org.kde.KWin", "/org/kde/KWin/ScreenShot2")
    pointer = capture.Pointer(bus)
    pointer.move(640, 360)
    shared = Path(job["run"])
    for name, fps, width, own in (("60 pictures a second", 60, 1280, ""), ("30 pictures a second", 30, 1280, ""),
                                  ("60, larger picture", 60, 1920, ""), ("60, the canvas draws the mark itself", 60, 1280, "own")):
        mask, preview = shared / "mask", shared / "preview"
        mask.write_bytes(bytes(1920 * 1080))
        preview.unlink(missing_ok=True)
        engine, control = start(job, (None, out / "scene"), fps=fps, LWE_PREVIEW=f"Virtual-1:{preview}:{width}x{width * 9 // 16}")
        log = out / f"canvas {name}.log"
        canvas = subprocess.Popen([python, str(HERE / "canvas.py"), control.path, str(preview), str(mask), MASK,
                                   TEXTURE, "Virtual-1", str(log), own], start_new_session=True, stderr=open(out / "canvas.err", "ab"),
                                  env=dict(os.environ, WAYLAND_DISPLAY="wl-capture", QT_QPA_PLATFORM="wayland"))
        try:
            time.sleep(1.5)
            # start with nothing painted
            control.ask(cmd="paint", screen="Virtual-1", texture=TEXTURE, file=str(mask), size=[1920, 1080], area=[0, 0, 1920, 1080])
            time.sleep(0.3)
            early, late, missed = measure(bus, pointer, grid((0, 0)))
            print(f"{name}: {len(late)} dabs, missed at {missed}")
            print(f"  press to screen, at most: {spread(late)}; at least: {spread(early)}")
            if name.startswith("60 p"):
                capture.screen(bus).save(out / "painted.png")
            # a fast stroke
            pointer.move(60, 125)
            button(pointer, True)
            lines = len(log.read_text().splitlines())
            for step in range(240):
                pointer.move(60 + step * 4.8, 125 + 60 * (step // 40 % 2))
                time.sleep(1 / 240)
            button(pointer, False)
            time.sleep(0.3)
            parts = {}
            for line in log.read_text().splitlines()[lines:]:
                what, value = line.split(" ", 1)
                parts.setdefault(what, []).append(float(value) if what != "FAILED" else 0)
            print("  while stroking for 1.2 s: " + "; ".join(f"{what} {len(v)}×, {sorted(v)[len(v) // 2]:.1f} ms, longest {max(v):.1f}" for what, v in parts.items()))
            if name.startswith("60 p"):
                # the other way: the whole scene again
                times = []
                for number in range(5):
                    # from a new folder, or the engine still has the pictures
                    shutil.copytree(out / "scene", shared / f"again{number}")
                    began = time.monotonic()
                    answer = control.ask(cmd="set-wallpaper", screen="Virtual-1", path=str(shared / f"again{number}"))
                    times.append(1000 * (time.monotonic() - began))
                print(f"  loading the whole scene again instead: {spread(times)}, {'ok' if answer['ok'] else answer}")
        finally:
            os.killpg(canvas.pid, signal.SIGTERM)
            canvas.wait(5)
            stop(engine)


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    engine, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    shutil.rmtree(out, ignore_errors=True)
    mural_scene.example(out / "made")
    mural_scene.convert(out / "made", out / "scene", show=True)
    (out / "nothing").mkdir()
    (out / "python").write_text(sys.argv[3])
    outside(engine, out, __file__)
    print((out / "session.log").read_text())


if __name__ == "__main__":
    main()
