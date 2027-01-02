#!/usr/bin/env python3
"""Check that 3D scenes fit their monitors in a real engine, with scenes of our own.

  test_monitors.py /path/to/linux-wallpaperengine [--keep DIR]

Runs in an invisible KWin with two monitors. The scene is a wall that is larger than any screen, with a red square in
the middle. It has to fill its monitor, and the square has to stay square, always as high as the same part of the
screen: on one monitor, on both with the same and with different ones, and across both. Meanwhile the monitors turn,
get another scale, go away and come back. --keep writes the pictures into a new folder.
"""
import argparse, json, math, os, shutil, signal, subprocess, sys, tempfile, time
from pathlib import Path

import capture, private
from test_scenes import GENERAL, model, save
from test_transitions import Control

SIZE = (1280, 720)
ONE, TWO = "Virtual-0", "Virtual-1"
RED, BLUE, GREEN = (255, 0, 0), (0, 0, 255), (0, 255, 0)
DISTANCE, HALF = 5, 0.6
# how much of the height of the screen the square takes
PART = HALF / (DISTANCE * math.tan(math.radians(GENERAL["fov"] / 2)))
# what to tell KWin, and where the monitors are then
EQUAL = ([f"output.{ONE}.scale.1", f"output.{TWO}.rotation.none", f"output.{TWO}.position.1280,0"],
         {ONE: (0, 0, 1280, 720), TWO: (1280, 0, 1280, 720)})
MIXED = ([f"output.{ONE}.scale.1.25", f"output.{TWO}.rotation.left", f"output.{TWO}.position.1024,0"],
         {ONE: (0, 0, 1024, 576), TWO: (1024, 0, 720, 1280)})
BACK = ([f"output.{TWO}.enable", *EQUAL[0]], EQUAL[1])
ALONE = ([f"output.{TWO}.disable"], {ONE: EQUAL[1][ONE]})
WALLS = {"blue": BLUE, "green": GREEN}
# the wallpaper of each monitor or group, and how the monitors change while the engine runs
CASES = {
    "one": ({ONE: "blue"}, {"equal": EQUAL}),
    "same": ({ONE: "blue", TWO: "blue"}, {"equal": EQUAL, "mixed": MIXED}),
    "different": ({ONE: "blue", TWO: "green"}, {"mixed": MIXED, "equal": EQUAL, "alone": ALONE, "back": BACK}),
    "across": ({f"{ONE},{TWO}": "green"}, {"equal": EQUAL, "mixed": MIXED}),
}


def scene(folder, color):
    def square(x):
        return [(-x, -x, 0), (x, -x, 0), (x, x, 0), (-x, x, 0)]

    def material(color):
        return {"passes": [{"shader": "generic4", "blending": "normal", "cullmode": "nocull", "depthtest": "enabled",
                            "depthwrite": "enabled", "textures": [None],
                            "constantshadervalues": {"color": " ".join(str(c / 255) for c in color)}}]}

    save(folder, {
        "version": 1, "general": {**GENERAL, "orthogonalprojection": None},
        "camera": {"eye": f"0 0 {DISTANCE}", "center": "0 0 0", "up": "0 1 0"},
        "objects": [{"id": 1, "name": "Wall", "model": "models/wall.mdl", "origin": "0 0 -0.001"},
                    {"id": 2, "name": "Square", "model": "models/square.mdl", "origin": "0 0 0"}],
    }, [("models/wall.mdl", model("materials/wall.json", square(50), (0, 0, 1))),
        ("models/square.mdl", model("materials/square.json", square(HALF), (0, 0, 1))),
        ("materials/wall.json", material(color)), ("materials/square.json", material(RED))])


def arrange(changes):
    subprocess.run(["kscreen-doctor", *changes], check=True, timeout=20, capture_output=True,
                   env=dict(os.environ, WAYLAND_DISPLAY="wl-capture", QT_QPA_PLATFORM="wayland",
                            KSCREEN_BACKEND_INPROCESS="1"))


def inside(job):
    import dbus

    bus, out = dbus.SessionBus(), Path(job["out"])
    for name, (wallpapers, steps) in CASES.items():
        arrange(BACK[0])
        arrange(next(iter(steps.values()))[0])
        time.sleep(1)
        control = Path(job["run"]) / f"{name}.sock"
        command = [*job["cmd"], "--control-socket", str(control)]
        for where, wallpaper in wallpapers.items():
            command += ["--screen-span" if "," in where else "--screen-root", where, "--bg", str(out / wallpaper)]
        with open(out / f"{name}.log", "wb") as log:
            engine = subprocess.Popen(command, stdout=log, stderr=log, start_new_session=True,
                                      env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"))
        try:
            deadline = time.monotonic() + 20
            while not control.exists() and time.monotonic() < deadline:
                time.sleep(0.1)
            connection = Control(control)
            while not connection.ask(cmd="status")["ready"] and time.monotonic() < deadline:
                time.sleep(0.1)
            time.sleep(1)
            for number, (step, (changes, _)) in enumerate(steps.items()):
                if number:
                    arrange(changes)
                    time.sleep(3)
                capture.screen(bus).save(out / f"{name}-{step}.png")
        finally:
            if engine.poll() is None:
                os.killpg(engine.pid, signal.SIGTERM)
                try:
                    engine.wait(5)
                except subprocess.TimeoutExpired:
                    os.killpg(engine.pid, signal.SIGKILL)


def outside(engine, root, script=__file__):
    """Run *script* --inside a session with two monitors"""
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run"):
            (tmp / sub).mkdir(mode=0o700)
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        (tmp / "job.json").write_text(json.dumps({
            "out": str(root), "run": str(tmp / "run"),
            "cmd": [str(engine), "--silent", "--noautomute", "--no-audio-processing", "--assets-dir", str(capture.ASSETS)]}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(script).resolve()} --inside {tmp / 'job.json'} "
                           f"> {root / 'session.log'} 2>&1\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", QT_LOGGING_RULES="*=false", XDG_CURRENT_DESKTOP="KDE",
                                  KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual", "--xwayland",
             "--output-count", "2", "--width", str(SIZE[0]), "--height", str(SIZE[1]), "--no-lockscreen",
             "--no-global-shortcuts", "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, writable=[root], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process.wait(120)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def judge(picture, wallpapers, places):
    """How much of each monitor isn't what it should be, in percent"""
    from PIL import Image, ImageChops, ImageDraw

    image, wrong = Image.open(picture).convert("RGB"), {}
    for where, wallpaper in wallpapers.items():
        monitors = [places[name] for name in where.split(",") if name in places]
        if not monitors:
            continue
        left, top = min(m[0] for m in monitors), min(m[1] for m in monitors)
        width, height = max(m[0] + m[2] for m in monitors) - left, max(m[1] + m[3] for m in monitors) - top
        middle, half = (left + width / 2, top + height / 2), PART * height / 2
        expected = Image.new("RGB", image.size, WALLS[wallpaper])
        ImageDraw.Draw(expected).rectangle([middle[0] - half, middle[1] - half, middle[0] + half, middle[1] + half], RED)
        for name, (x, y, w, h) in places.items():
            if name in where.split(","):
                box = (x, y, x + w, y + h)
                difference = ImageChops.difference(image.crop(box), expected.crop(box)).convert("L")
                wrong[name] = 100 * sum(difference.histogram()[20:]) / (w * h)
    return wrong


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--keep", type=Path)
    args = parser.parse_args()

    failed = 0
    with tempfile.TemporaryDirectory(prefix="lwe-monitors-") as temporary:
        root = (args.keep or Path(temporary) / "pictures").resolve()
        root.mkdir(parents=True)
        for name, color in WALLS.items():
            scene(root / name, color)
        outside(args.engine.resolve(), root)
        for name, (wallpapers, steps) in CASES.items():
            for step, (_, places) in steps.items():
                picture = root / f"{name}-{step}.png"
                wrong = judge(picture, wallpapers, places) if picture.exists() else {"picture": 100}
                good = max(wrong.values()) < 0.5
                failed += not good
                print(f"{name} {step}: {'ok' if good else 'wrong'} "
                      f"({', '.join(f'{monitor} {part:.1f} %' for monitor, part in wrong.items())})")
        if failed and (root / "session.log").exists():
            print((root / "session.log").read_text()[-1500:])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
