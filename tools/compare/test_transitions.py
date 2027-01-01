#!/usr/bin/env python3
"""Check every transition between wallpapers in a real engine, with scenes of our own.

  test_transitions.py /path/to/linux-wallpaperengine [--keep DIR] [--duration MS] [NAME ...]

A wallpaper with another color in every corner is replaced by a blue one. At first the corners have to be where they
were, then the picture has to change, and in the end only the new wallpaper may be left. --keep writes the pictures
into a new folder, with all of them side by side in DIR/sheet.png.
"""
import argparse, json, os, shutil, signal, socket, subprocess, sys, tempfile, threading, time
from pathlib import Path

import capture, private
from test_scenes import GENERAL, save

SIZE, SESSIONS = (640, 360), 4
CORNERS = {(0.1, 0.1): (255, 0, 0), (0.9, 0.1): (0, 255, 0), (0.1, 0.9): (255, 255, 255), (0.9, 0.9): (255, 255, 0)}
# parts of the duration
MOMENTS = (0.02, 0.15, 0.3, 0.45, 0.6, 0.75, 0.9)
# what the engine says if it fades or shows nothing instead. Our own folder can have "transition" in its name, too
PROBLEMS = ("Fading instead of the transition", "Cannot show a transition")


def scene(folder, colors):
    """One rectangle for each color, by the place of its middle as a part of the picture"""
    width, height = SIZE
    parts = 1 if len(colors) == 1 else 2
    objects = [{"id": number, "name": str(number), "image": "models/util/solidlayer.json",
                "color": " ".join(str(c / 255) for c in color), "size": f"{width / parts} {height / parts}",
                "origin": f"{width * ((x > 0.5) * 0.5 + 0.25 if parts == 2 else 0.5)} "
                          f"{height * ((y < 0.5) * 0.5 + 0.25 if parts == 2 else 0.5)} 0"}
               for number, ((x, y), color) in enumerate(colors.items(), 1)]
    save(folder, {"version": 1, "general": {**GENERAL, "orthogonalprojection": {"width": width, "height": height}},
                  "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"}, "objects": objects})


class Control:
    def __init__(self, path):
        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.settimeout(20)
        self.socket.connect(str(path))
        self.file = self.socket.makefile("rw")

    def ask(self, **request):
        self.file.write(json.dumps(request) + "\n")
        self.file.flush()
        return json.loads(self.file.readline())


def inside(job):
    import dbus

    bus, out, control = dbus.SessionBus(), Path(job["out"]), Path(job["control"])
    seconds = job["duration"] / 1000
    with open(out / f"engine-{job['number']}.log", "wb") as log:
        engine = subprocess.Popen(job["cmd"], stdout=log, stderr=log, env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"),
                                  start_new_session=True)
        try:
            deadline = time.monotonic() + 20
            while not (control.exists() and capture.screen(bus).getbbox()) and time.monotonic() < deadline:
                time.sleep(0.1)
            connection = Control(control)
            screen = next(iter(connection.ask(cmd="status")["screens"]))
            time.sleep(1.5)  # KWin still takes the title bar away
            for name in job["names"]:
                connection.ask(cmd="set-wallpaper", screen=screen, path=job["old"])
                time.sleep(0.3)
                before = time.monotonic()
                answer = connection.ask(cmd="set-wallpaper", screen=screen, path=job["new"],
                                        transition={"effect": name, "duration": job["duration"]})
                begun, taken = time.monotonic(), {}
                for moment in MOMENTS:
                    time.sleep(max(0, begun + moment * seconds - time.monotonic()))
                    capture.screen(bus).save(out / f"{name}-{moment:g}.png")
                    taken[f"{moment:g}"] = round((time.monotonic() - begun) / seconds, 3)
                time.sleep(max(0, begun + seconds + 0.3 - time.monotonic()))
                capture.screen(bus).save(out / f"{name}-end.png")
                (out / f"{name}.json").write_text(json.dumps(
                    {"answer": answer, "loading": round(begun - before, 3), "taken": taken}))
        finally:
            if engine.poll() is None:
                os.killpg(engine.pid, signal.SIGTERM)
                try:
                    engine.wait(5)
                except subprocess.TimeoutExpired:
                    os.killpg(engine.pid, signal.SIGKILL)


def outside(engine, root, number, names, duration):
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run"):
            (tmp / sub).mkdir(mode=0o700)
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        width, height = SIZE
        (tmp / "job.json").write_text(json.dumps({
            "number": number, "names": names, "duration": duration, "out": str(root), "old": str(root / "old"),
            "new": str(root / "new"), "control": str(tmp / "run/control"),
            "cmd": [str(engine), "--silent", "--noautomute", "--no-audio-processing", "--fps", "60", "--assets-dir",
                    str(capture.ASSETS), "--control-socket", str(tmp / "run/control"), "--window",
                    f"0x0x{width}x{height}", str(root / "old")]}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'} "
                           f"> {root / f'session-{number}.log'} 2>&1\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", vblank_mode="0", QT_LOGGING_RULES="*=false",
                                  KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual", "--xwayland",
             "--width", str(width), "--height", str(height), "--no-lockscreen", "--no-global-shortcuts",
             "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, writable=[root], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process.wait(40 + len(names) * (duration / 1000 + 3))
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def near(image, place, color, tolerance=12):
    found = image.getpixel((int(place[0] * image.width), int(place[1] * image.height)))
    return all(abs(a - b) <= tolerance for a, b in zip(found, color))


def judge(root, name):
    """What is wrong with a transition"""
    from PIL import Image, ImageChops

    if not (root / f"{name}.json").exists():
        return ["not drawn"]
    result = json.loads((root / f"{name}.json").read_text())
    if not result["answer"].get("ok"):
        return [f"refused: {result['answer']}"]
    pictures = {moment: Image.open(root / f"{name}-{moment:g}.png").convert("RGB") for moment in MOMENTS}
    end = Image.open(root / f"{name}-end.png").convert("RGB")
    first, problems = pictures[MOMENTS[0]], []
    # there's always some time until the picture is taken, and every effect has begun by then
    if sum(near(first, place, color, 90) for place, color in CORNERS.items()) < 3:
        problems.append("doesn't begin with the old wallpaper")
    if end.getextrema() != ((0, 0), (0, 0), (255, 255)):
        problems.append("doesn't end with the new wallpaper")
    if not any(ImageChops.difference(picture, first).getbbox() and ImageChops.difference(picture, end).getbbox()
               for picture in pictures.values()):
        problems.append("nothing in between")
    return problems


def sheet(root, names):
    from PIL import Image, ImageDraw

    width, height = 160, 90
    result = Image.new("RGB", (width * 8 + 130, (height + 4) * len(names)))
    for row, name in enumerate(names):
        ImageDraw.Draw(result).text((4, row * (height + 4) + 36), name, fill="white")
        for column, moment in enumerate((*(f"{m:g}" for m in MOMENTS), "end")):
            if (file := root / f"{name}-{moment}.png").exists():
                result.paste(Image.open(file).resize((width, height)), (130 + column * width, row * (height + 4)))
    result.save(root / "sheet.png")


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=Path)
    parser.add_argument("names", nargs="*")
    parser.add_argument("--keep", type=Path)
    parser.add_argument("--duration", type=int, default=1500)
    args = parser.parse_args()
    known = json.loads(subprocess.run([args.engine, "--capabilities"], capture_output=True, text=True, check=True).stdout)
    names = args.names or known["transitions"]

    with tempfile.TemporaryDirectory(prefix="lwe-transitions-") as temporary:
        root = (args.keep or Path(temporary) / "pictures").resolve()
        root.mkdir(parents=True)
        scene(root / "old", CORNERS)
        scene(root / "new", {(0.5, 0.5): (0, 0, 255)})
        threads = [threading.Thread(target=outside, args=(args.engine.resolve(), root, number, part, args.duration))
                   for number in range(SESSIONS) if (part := names[number::SESSIONS])]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        problems = {name: judge(root, name) for name in names}
        for name, found in problems.items():
            print(f"{name}: {', '.join(found) or 'ok'}")
        logs = "".join(file.read_text(errors="replace") for file in root.glob("engine-*.log"))
        fallbacks = [line for line in logs.splitlines() if any(problem in line for problem in PROBLEMS)]
        print("\n".join(fallbacks))
        sheet(root, names)
    sys.exit(1 if any(problems.values()) or fallbacks else 0)


if __name__ == "__main__":
    main()
