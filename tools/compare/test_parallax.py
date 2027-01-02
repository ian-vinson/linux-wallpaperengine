#!/usr/bin/env python3
"""Check the display setting `parallax` in a real engine, with a scene of our own.

  test_parallax.py /path/to/linux-wallpaperengine [--keep DIR]

Runs in an invisible KWin. Two monitors show the same scene: squares at three depths, and one with a shader that shows
where the scene thinks the mouse is. The mouse moves on both, and the setting is switched on one of them only. Without
parallax every square has to be exactly where the scene puts it, wherever the mouse is, and the other monitor mustn't
notice. The wallpapers must not be loaded again. --keep writes the pictures into a new folder.
"""
import argparse, json, os, signal, subprocess, sys, tempfile, time
from pathlib import Path

import capture, private
from test_monitors import ONE, TWO, outside
from test_scenes import GENERAL, VERTEX, save
from test_transitions import Control

RED, GREEN, BLUE, BLACK = (255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 0, 0)
# name, color, place of its middle from the top left corner, depth
SQUARES = (("Still", RED, (200, 200), 0.0), ("Far", GREEN, (400, 500), 0.1), ("Near", BLUE, (900, 300), 0.4))
SHOWN = (640, 620)
FRAGMENT = b"""
uniform vec2 g_ParallaxPosition;
void main() {
    gl_FragColor = vec4(g_ParallaxPosition, 0.0, 1.0);
}
"""
# where the mouse is, and whether each monitor follows it
STEPS = {
    "both, left": ((0.25, 0.25), (True, True)),
    "both, right": ((0.75, 0.75), (True, True)),
    "one off, right": ((0.75, 0.75), (False, True)),
    "one off, left": ((0.25, 0.25), (False, True)),
    "other off, left": ((0.25, 0.25), (True, False)),
    "both again, right": ((0.75, 0.75), (True, True)),
}


def scene(folder):
    solid = {"image": "models/util/solidlayer.json", "size": "40 40"}
    squares = [{**solid, "id": i, "name": name, "color": " ".join(str(c / 255) for c in color),
                "origin": f"{x} {720 - y} 0", "parallaxDepth": f"{depth} {depth}"}
               for i, (name, color, (x, y), depth) in enumerate(SQUARES, 1)]
    shown = {**solid, "id": 9, "name": "Shown", "color": "1 1 1", "origin": f"{SHOWN[0]} {720 - SHOWN[1]} 0",
             "parallaxDepth": "0 0", "effects": [{"id": 10, "name": "Show", "file": "effects/show/effect.json",
                                                   "passes": [{"id": 11}]}]}
    shader = {"passes": [{"shader": "effects/show", "blending": "normal", "cullmode": "nocull", "depthtest": "disabled",
                          "depthwrite": "disabled"}]}
    save(folder, {
        "version": 1,
        "general": {**GENERAL, "clearcolor": "0 0 0", "orthogonalprojection": {"width": 1280, "height": 720},
                    "cameraparallax": True, "cameraparallaxamount": 1.0, "cameraparallaxdelay": 0.0,
                    "cameraparallaxmouseinfluence": 1.0},
        "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"}, "objects": [*squares, shown],
    }, [("effects/show/effect.json", {"name": "Show", "version": 1, "passes": [{"material": "materials/effects/show.json"}]}),
        ("materials/effects/show.json", shader), ("shaders/effects/show.vert", VERTEX),
        ("shaders/effects/show.frag", FRAGMENT)])


def inside(job):
    import dbus

    bus, out, control = dbus.SessionBus(), Path(job["out"]), Path(job["run"]) / "control.sock"
    command = [*job["cmd"], "--control-socket", str(control)]
    for screen in (ONE, TWO):
        command += ["--screen-root", screen, "--bg", str(out / "scene")]
    with open(out / "engine.log", "wb") as log:
        engine = subprocess.Popen(command, stdout=log, stderr=log, start_new_session=True,
                                  env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"))
    try:
        deadline = time.monotonic() + 20
        while not control.exists() and time.monotonic() < deadline:
            time.sleep(0.1)
        connection = Control(control)
        while not connection.ask(cmd="status")["ready"] and time.monotonic() < deadline:
            time.sleep(0.1)
        for step, ((x, y), follows) in STEPS.items():
            for screen, on in zip((ONE, TWO), follows):
                connection.ask(cmd="set-display", screen=screen, display={} if on else {"parallax": False})
                connection.file.write(json.dumps({"cmd": "pointer", "screen": screen, "x": x, "y": y}) + "\n")
                connection.file.flush()
            time.sleep(0.5)
            capture.screen(bus).save(out / f"{step}.png")
    finally:
        if engine.poll() is None:
            os.killpg(engine.pid, signal.SIGTERM)
            try:
                engine.wait(5)
            except subprocess.TimeoutExpired:
                os.killpg(engine.pid, signal.SIGKILL)


def judge(picture, left, mouse, follows):
    """What's wrong on the monitor that starts at *left*"""
    from PIL import Image

    image, wrong = Image.open(picture).convert("RGB"), []
    for name, color, (x, y), depth in SQUARES:
        if follows:
            x += depth * (x - 640 - 1280 * (mouse[0] - 0.5))
            y += depth * (y - 360 - 720 * (mouse[1] - 0.5))
        # its edges, from both sides
        for dx, dy, expected in ((0, 0, color), (-18, 0, color), (18, 0, color), (0, -18, color), (0, 18, color),
                                 (-23, 0, BLACK), (23, 0, BLACK), (0, -23, BLACK), (0, 23, BLACK)):
            found = image.getpixel((left + round(x) + dx, round(y) + dy))
            if any(abs(a - b) > 12 for a, b in zip(found, expected)):
                wrong.append(f"{name} at {dx}, {dy}: {found}")
    expected = (255 * mouse[0], 255 * (1 - mouse[1]), 0) if follows else (128, 128, 0)
    found = image.getpixel((left + SHOWN[0], SHOWN[1]))
    if any(abs(a - b) > 3 for a, b in zip(found, expected)):
        wrong.append(f"shader: {found} and not {expected}")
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
    with tempfile.TemporaryDirectory(prefix="lwe-parallax-") as temporary:
        root = (args.keep or Path(temporary) / "pictures").resolve()
        root.mkdir(parents=True)
        scene(root / "scene")
        outside(args.engine.resolve(), root, __file__)
        for step, (mouse, follows) in STEPS.items():
            picture = root / f"{step}.png"
            wrong = ["no picture"]
            if picture.exists():
                wrong = [f"monitor {i + 1}, {what}" for i, on in enumerate(follows)
                         for what in judge(picture, 1280 * i, mouse, on)]
            failed += bool(wrong)
            print(f"{step}: {'; '.join(wrong) or 'ok'}")
        if failed and (root / "session.log").exists():
            print((root / "session.log").read_text()[-1500:])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
