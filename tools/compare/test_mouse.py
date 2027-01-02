#!/usr/bin/env python3
"""Check the display setting `mouse` in a real engine, with a scene and a page of our own.

  test_mouse.py /path/to/linux-wallpaperengine [--keep DIR]

Runs in an invisible KWin. The first monitor shows a scene: a square that turns green while the mouse is over it and blue
after a click, one that shows where effects think the mouse is, and particles that appear at the mouse. The second one
shows a page that writes down every event. The setting is switched off and on again while the mouse moves and clicks.
"""
import argparse, json, os, signal, subprocess, sys, tempfile, time
from pathlib import Path

import capture, private
from test_monitors import ONE, TWO, outside
from test_scenes import GENERAL, VERTEX, save
from test_transitions import Control

RED, GREEN, BLUE, BLACK, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 0, 0), (255, 255, 255)
SQUARE = """
export function cursorEnter() { shared.state = '0 1 0'; }
export function cursorLeave() { shared.state = '1 0 0'; }
export function cursorClick() { shared.state = '0 0 1'; }
export function update() { const c = (shared.state || '1 0 0').split(' '); return new Vec3(Number(c[0]), Number(c[1]), Number(c[2])); }
"""
SHOW = b"""
uniform vec2 g_PointerPosition;
uniform vec2 g_PointerPositionLast;
void main() { gl_FragColor = vec4(g_PointerPosition, 20.0 * length(g_PointerPosition - g_PointerPositionLast), 1.0); }
"""
DOT = {"material": "materials/dot.json", "maxcount": 60, "controlpoint": [{"id": 0, "flags": 1, "offset": "0 0 0"}],
       "emitter": [{"id": 1, "name": "sphererandom", "rate": 60, "distancemin": 0, "distancemax": 0, "controlpoint": 0}],
       "initializer": [{"id": 2, "name": "lifetimerandom", "min": 0.15, "max": 0.15}, {"id": 3, "name": "sizerandom", "min": 40, "max": 40},
                       {"id": 4, "name": "colorrandom", "min": "255 255 255", "max": "255 255 255"},
                       {"id": 5, "name": "velocityrandom", "min": "0 0 0", "max": "0 0 0"}],
       "operator": [{"id": 6, "name": "movement", "gravity": "0 0 0", "drag": 0}], "renderer": [{"id": 7, "name": "sprite"}]}
# three squares: inside or not, how many clicks, whether the mouse ever moved since the last look
PAGE = """<!doctype html><body style="margin:0;background:#000"><script>
const box = i => { const b = document.createElement('div'); b.style = `position:absolute;left:${100+i*200}px;top:100px;width:100px;height:100px;background:#f00`;
  document.body.append(b); return b; }, [inside, clicks, still] = [0, 1, 2].map(box); let timer;
document.documentElement.addEventListener('mouseenter', () => inside.style.background = '#0f0');
document.documentElement.addEventListener('mouseleave', () => inside.style.background = '#f00');
addEventListener('click', () => clicks.style.background = '#00f'); addEventListener('mousedown', () => clicks.style.background = '#0f0');
addEventListener('mousemove', () => { still.style.background = '#0f0'; clearTimeout(timer); timer = setTimeout(() => still.style.background = '#f00', 400); });
</script>"""
# name, scene or page on, mouse (0 to 1), pressed before, then: square, pointer shown, particles there, page's three squares
OVER, AWAY = (0.25, 0.5), (0.75, 0.25)
STEPS = (
    ("over the square", True, OVER, False, GREEN, (64, 128), True, (GREEN, RED, GREEN)),
    ("clicked", True, OVER, True, BLUE, (64, 128), True, (GREEN, BLUE, RED)),
    ("switched off", False, OVER, False, RED, (128, 128), False, (RED, BLUE, RED)),
    ("off, moved away", False, AWAY, False, RED, (128, 128), False, (RED, BLUE, RED)),
    ("off, clicked on the square", False, OVER, True, RED, (128, 128), False, (RED, BLUE, RED)),
    ("on again", True, AWAY, False, RED, (191, 64), True, (GREEN, BLUE, GREEN)),
)


def make(root):
    solid = {"image": "models/util/solidlayer.json"}
    save(root / "scene", {
        "version": 1, "camera": {"eye": "0 0 0", "center": "0 0 -1", "up": "0 1 0"},
        "general": {**GENERAL, "clearcolor": "0 0 0", "orthogonalprojection": {"width": 1280, "height": 720}},
        "objects": [{**solid, "id": 1, "name": "Square", "size": "200 200", "origin": "320 360 0",
                     "color": {"value": "1 0 0", "script": SQUARE}},
                    {**solid, "id": 2, "name": "Shown", "size": "60 60", "origin": "1200 40 0", "color": "1 1 1",
                     "effects": [{"id": 3, "name": "Show", "file": "effects/show/effect.json", "passes": [{"id": 4}]}]},
                    {"id": 5, "name": "Dots", "particle": "particles/dot.json", "origin": "640 360 0"}],
    }, [("effects/show/effect.json", {"name": "Show", "version": 1, "passes": [{"material": "materials/effects/show.json"}]}),
        ("materials/effects/show.json", {"passes": [{"shader": "effects/show", "blending": "normal", "cullmode": "nocull",
                                                     "depthtest": "disabled", "depthwrite": "disabled"}]}),
        ("shaders/effects/show.vert", VERTEX), ("shaders/effects/show.frag", SHOW), ("particles/dot.json", DOT),
        ("materials/dot.json", {"passes": [{"shader": "genericparticle", "blending": "translucent", "cullmode": "nocull",
                                            "depthtest": "disabled", "depthwrite": "disabled", "textures": ["util/white"]}]})])
    (root / "page").mkdir()
    (root / "page/index.html").write_text(PAGE)
    (root / "page/project.json").write_text(json.dumps({"file": "index.html", "type": "web", "title": "page"}))


def inside(job):
    import dbus
    bus, out, path = dbus.SessionBus(), Path(job["out"]), Path(job["run"]) / "control.sock"
    command = [*job["cmd"], "--control-socket", str(path), "--screen-root", ONE, "--bg", str(out / "scene"),
               "--screen-root", TWO, "--bg", str(out / "page")]
    with open(out / "engine.log", "wb") as log:
        engine = subprocess.Popen(command, stdout=log, stderr=log, start_new_session=True,
                                  env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"))
    try:
        deadline = time.monotonic() + 20
        while not path.exists() and time.monotonic() < deadline:
            time.sleep(0.1)
        control = Control(path)
        while not control.ask(cmd="status")["ready"] and time.monotonic() < deadline:
            time.sleep(0.1)
        time.sleep(1)

        def point(place, left=False):
            for screen in (ONE, TWO):
                control.file.write(json.dumps({"cmd": "pointer", "screen": screen, "x": place[0], "y": place[1], "left": left}) + "\n")
            control.file.flush()

        for number, (name, on, place, press, *_) in enumerate(STEPS):
            for screen in (ONE, TWO):
                control.ask(cmd="set-display", screen=screen, display={} if on else {"mouse": False})
            time.sleep(0.5 if press or not on else 0.1)
            if press:
                point(place, True)
                time.sleep(0.2)
            point(place)
            # the page's last square is green for a moment after a movement
            time.sleep(0.6 if press else 0.25)
            capture.screen(bus).save(out / f"{number}.png")
            time.sleep(0.5)
    finally:
        if engine.poll() is None:
            os.killpg(engine.pid, signal.SIGTERM)
            try:
                engine.wait(8)
            except subprocess.TimeoutExpired:
                os.killpg(engine.pid, signal.SIGKILL)


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    from PIL import Image
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--keep", type=Path)
    args = parser.parse_args()
    failed = 0
    with tempfile.TemporaryDirectory(prefix="lwe-mouse-") as temporary:
        root = (args.keep or Path(temporary) / "pictures").resolve()
        root.mkdir(parents=True)
        make(root)
        outside(args.engine.resolve(), root, __file__)
        for number, (name, _, place, _, square, pointer, dots, page) in enumerate(STEPS):
            file, wrong = root / f"{number}.png", []
            if file.exists():
                image = Image.open(file).convert("RGB")
                near = lambda a, b: all(abs(x - y) <= 4 for x, y in zip(a, b))
                spot = image.getpixel((round(place[0] * 1280), round(place[1] * 720)))
                middle = image.getpixel((640, 360))
                for what, found, wanted in (("square", image.getpixel((240, 280)), square),
                                            ("effect", image.getpixel((1200, 680)), (*pointer, 0)),
                                            *(("page " + n, image.getpixel((1280 + 150 + 200 * i, 150)), page[i])
                                              for i, n in enumerate(("inside", "clicks", "moved")))):
                    if not near(found, wanted):
                        wrong.append(f"{what}: {found} and not {wanted}")
                if near(spot, WHITE) != dots or near(middle, WHITE):
                    wrong.append(f"particles: {spot} at the mouse, {middle} in the middle")
            failed += bool(wrong) or not file.exists()
            print(f"{name}: {'; '.join(wrong) or ('ok' if file.exists() else 'no picture')}")
        if failed and (root / "session.log").exists():
            print((root / "session.log").read_text()[-1500:])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
