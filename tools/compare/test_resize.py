#!/usr/bin/env python3
"""Check what a real engine does when a game changes the resolution of a monitor, with 3D scenes of our own.

  test_resize.py /path/to/linux-wallpaperengine [--keep DIR] [CASE ...]

Runs in an invisible KWin with two monitors, which have the scenes of test_monitors.py. The one on the first monitor
gets many more materials, so it takes some seconds to load. The resolution of that monitor changes for a short or a long
time, also while the engine is paused. All the time both monitors have to be covered completely, scenes are only loaded
again when it's needed, and what is there in the end has to fit.
"""
import argparse, json, os, shutil, signal, subprocess, sys, tempfile, threading, time
from pathlib import Path

import capture, private
from test_monitors import BLUE, GREEN, ONE, RED, TWO, WALLS, arrange, judge, scene
from test_transitions import Control

SIZE, SMALL = (1280, 720), (800, 600)
MATERIALS = 150
# a reload finds most of it ready, so what happens meanwhile needs more
MANY_MATERIALS = 700
# name: what happens and for how long, and how often a scene may be loaded again completely
CASES = {
    "short": (["small", 0.25, "large", 3], 0),
    "long": (["small", "loaded", 1, "large", "loaded", 1], 2),
    "back while loading": (["small", 1.1, "large", 6], 0),
    "paused, short": (["pause", 1.5, "small", 0.25, "large", 3, "resume", 2], 0),
    "paused, long": (["pause", 1.5, "small", 5, "large", 3, "resume", 2], 0),
    # the game ends: first Mural lets the engine go on, then the resolution is back
    "paused, back after going on": (["pause", 1.5, "small", 5, "resume", 0.25, "large", 4], 0),
    "paused, stays small": (["pause", 1.5, "small", 4, "resume", "loaded", 1], 1),
    "paused while loading": (["small", 1.1, "pause", 6, "large", 2, "resume", 2], 0),
}
# the compositor shows the new size before the engine can know about it
LONGEST_UNCOVERED = 0.25


def slow(folder, materials):
    """More materials behind the wall, all of them with a shader of their own"""
    from test_scenes import model

    shader = {part: (capture.ASSETS / f"shaders/generic4.{part}").read_bytes() for part in ("vert", "frag")}
    settings = json.loads((folder / "scene.json").read_text())
    for number in range(materials):
        name = f"slow{number}"
        settings["objects"].append({"id": 10 + number, "name": name, "model": f"models/{name}.mdl", "origin": "0 0 -1"})
        files = {f"shaders/{name}.{part}": text + f"\n// {number}\n".encode() for part, text in shader.items()}
        files[f"models/{name}.mdl"] = model(f"materials/{name}.json", [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)], (0, 0, 1))
        files[f"materials/{name}.json"] = json.dumps({"passes": [{
            "shader": name, "blending": "normal", "cullmode": "nocull", "depthtest": "enabled", "depthwrite": "enabled",
            "textures": [None]}]}).encode()
        for file, data in files.items():
            (folder / file).parent.mkdir(parents=True, exist_ok=True)
            (folder / file).write_bytes(data)
    (folder / "scene.json").write_text(json.dumps(settings))


def uncovered(image, size):
    """How much of each monitor shows neither the wall nor the square, in percent"""
    result = {}
    for name, (x, width, height), color in ((ONE, (0, *size), BLUE), (TWO, (SIZE[0], *SIZE), GREEN)):
        part = image.crop((x, 0, x + width, height)).resize((width // 4, height // 4), 0)
        good = sum(count for count, pixel in part.getcolors(1 << 20)
                   if any(max(abs(a - b) for a, b in zip(pixel, wanted)) < 40 for wanted in (color, RED)))
        result[name] = 100 * (1 - good / (part.width * part.height))
    return result


def inside(job):
    import dbus

    bus, out = dbus.SessionBus(), Path(job["out"])
    arrange([f"output.{ONE}.addCustomMode.{SMALL[0]}.{SMALL[1]}.60000.full"])
    size = list(SIZE)

    def change(new):
        mode = {SIZE: "1280x720@60", SMALL: "800x600@60"}[new]
        arrange([f"output.{ONE}.mode.{mode}", f"output.{TWO}.position.{SIZE[0]},0"])
        size[:] = new

    for number, name in enumerate(job["cases"]):
        change(SIZE)
        time.sleep(0.5)
        control, log = Path(job["run"]) / f"{number}.sock", out / f"{number}.log"
        command = [*job["cmd"], "--control-socket", str(control), "--screen-root", ONE, "--bg", str(out / ("many" if "while loading" in name else "blue")),
                   "--screen-root", TWO, "--bg", str(out / "green")]
        with open(log, "wb") as file:
            engine = subprocess.Popen(command, stdout=file, stderr=file, start_new_session=True,
                                      env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"))
        samples, watching, over = [], threading.Event(), threading.Event()

        def watch():
            while not over.is_set():
                if watching.is_set():
                    now, was = time.monotonic(), tuple(size)
                    image = capture.screen(bus)
                    if was == tuple(size):
                        samples.append((now, was, uncovered(image, was)))
                else:
                    time.sleep(0.02)

        def loaded():
            return log.read_text(errors="replace").count(" again for ")

        watcher = threading.Thread(target=watch)
        watcher.start()
        try:
            deadline = time.monotonic() + 60
            while not control.exists() and time.monotonic() < deadline:
                time.sleep(0.1)
            connection = Control(control)
            while not connection.ask(cmd="status")["ready"] and time.monotonic() < deadline:
                time.sleep(0.1)
            time.sleep(1)
            watching.set()
            known, waits = 0, []
            for step in CASES[name][0]:
                if step in ("small", "large"):
                    change(SMALL if step == "small" else SIZE)
                elif step in ("pause", "resume"):
                    # no answer comes while it loads
                    connection.file.write(json.dumps({"cmd": "set-playback", "paused": step == "pause"}) + "\n")
                    connection.file.flush()
                elif step == "loaded":
                    begun = time.monotonic()
                    while loaded() == known and time.monotonic() < begun + 40:
                        time.sleep(0.05)
                    known, _ = loaded(), waits.append(round(time.monotonic() - begun, 1))
                else:
                    time.sleep(step)
            watching.clear()
            time.sleep(0.3)
            capture.screen(bus).save(out / f"{number}.png")
            worst = {}
            for monitor in (ONE, TWO):
                since, longest = None, 0
                for now, _, parts in samples:
                    if parts[monitor] > 1:
                        since = since or now
                        longest = max(longest, now - since)
                    else:
                        since = None
                worst[monitor] = round(longest, 2)
            (out / f"{number}.json").write_text(json.dumps(
                {"loaded": loaded(), "size": size, "uncovered": worst, "pictures": len(samples), "waits": waits}))
        finally:
            over.set()
            watcher.join()
            if engine.poll() is None:
                os.killpg(engine.pid, signal.SIGTERM)
                try:
                    engine.wait(20)
                except subprocess.TimeoutExpired:
                    os.killpg(engine.pid, signal.SIGKILL)


def outside(engine, root, cases):
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run"):
            (tmp / sub).mkdir(mode=0o700)
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        (tmp / "job.json").write_text(json.dumps({
            "out": str(root), "run": str(tmp / "run"), "cases": cases,
            "cmd": [str(engine), "--silent", "--noautomute", "--no-audio-processing", "--assets-dir", str(capture.ASSETS)]}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'} "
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
            process.wait(60 + 90 * len(cases))
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=Path)
    parser.add_argument("cases", nargs="*", metavar="CASE", help=", ".join(CASES))
    parser.add_argument("--keep", type=Path)
    args = parser.parse_args()
    cases = args.cases or list(CASES)

    failed = 0
    with tempfile.TemporaryDirectory(prefix="lwe-resize-") as temporary:
        root = (args.keep or Path(temporary) / "pictures").resolve()
        root.mkdir(parents=True)
        for name, color in WALLS.items():
            scene(root / name, color)
        scene(root / "many", WALLS["blue"])
        slow(root / "blue", MATERIALS)
        slow(root / "many", MANY_MATERIALS)
        outside(args.engine.resolve(), root, cases)
        for number, name in enumerate(cases):
            if not (root / f"{number}.json").exists():
                print(f"{name}: wrong (no result)")
                failed += 1
                continue
            result = json.loads((root / f"{number}.json").read_text())
            places = {ONE: (0, 0, *result["size"]), TWO: (SIZE[0], 0, *SIZE)}
            off = judge(root / f"{number}.png", {ONE: "blue", TWO: "green"}, places)
            problems = []
            if result["loaded"] != CASES[name][1]:
                problems.append(f"loaded again {result['loaded']} times instead of {CASES[name][1]}")
            problems += [f"{monitor} wasn't covered for {seconds} s" for monitor, seconds in result["uncovered"].items()
                         if seconds > LONGEST_UNCOVERED]
            problems += [f"{monitor} ends with {part:.1f} % wrong" for monitor, part in off.items() if part >= 0.5]
            failed += bool(problems)
            print(f"{name}: {'wrong (' + ', '.join(problems) + ')' if problems else 'ok'}"
                  f" [{result['pictures']} pictures, loading took {result['waits']} s]")
        if failed and (root / "session.log").exists():
            print((root / "session.log").read_text()[-1500:])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
