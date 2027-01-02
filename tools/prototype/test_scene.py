#!/usr/bin/env python3
"""Draws the example scene without Steam and checks it.  test_scene.py /path/to/linux-wallpaperengine OUT

The first monitor has it without snow and the second one with snow. The Steam folder is empty for the engine, and so is
the assets folder it's given. Only what was painted may move, and snow has to fall."""
import json, os, shutil, signal, subprocess, sys, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "compare"), str(HERE)]
sys.dont_write_bytecode = True
import capture, mural_scene, private
from test_monitors import outside
from test_transitions import Control

STEAM = private.HOME / ".local/share/Steam"


def hidden(job):
    """The engine's command, with nothing in the Steam folder"""
    return ["bwrap", "--dev-bind", "/", "/", "--tmpfs", str(STEAM), "--", job["cmd"][0], "--silent", "--noautomute",
            "--no-audio-processing", "--assets-dir", str(Path(job["out"]) / "nothing")]


def start(job, folders, fps=60, **env):
    # a name of its own, the engine before this one may still be ending
    control = Path(job["run"]) / f"control-{time.monotonic_ns()}.sock"
    command = [*hidden(job), "--fps", str(fps), "--control-socket", str(control)]
    for number, folder in enumerate(folders):
        command += ["--screen-root", f"Virtual-{number}", "--bg", str(folder)] if folder else []
    engine = subprocess.Popen(command, stdout=open(Path(job["out"]) / "engine.log", "wb"), stderr=subprocess.STDOUT,
                              start_new_session=True, env=dict(os.environ, WAYLAND_DISPLAY="wl-capture", **env))
    deadline = time.monotonic() + 20
    while not control.exists() and time.monotonic() < deadline:
        time.sleep(0.05)
    connection = Control(control)
    while not connection.ask(cmd="status")["ready"] and time.monotonic() < deadline:
        time.sleep(0.05)
    connection.path = str(control)
    return engine, connection


def stop(engine):
    os.killpg(engine.pid, signal.SIGTERM)
    try:
        engine.wait(8)
    except subprocess.TimeoutExpired:
        os.killpg(engine.pid, signal.SIGKILL)


def inside(job):
    import dbus
    bus, out = dbus.SessionBus(), Path(job["out"])
    engine, _ = start(job, (out / "plain", out / "snow"))
    try:
        time.sleep(1)
        inner = next(p for p in Path("/proc").glob("[0-9]*") if str(out / "plain").encode() in (p / "cmdline").read_bytes()
                     and os.readlink(p / "exe") == job["cmd"][0])
        (out / "steam.json").write_text(json.dumps([str(p) for p in (inner / "root" / str(STEAM)[1:]).iterdir()]))
        for number in range(6):
            capture.screen(bus).save(out / f"{number}.png")
            time.sleep(0.45)
    finally:
        stop(engine)


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    from PIL import Image, ImageChops
    engine, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    shutil.rmtree(out, ignore_errors=True)
    mural_scene.example(out / "made")
    mural_scene.convert(out / "made", out / "plain", without=("particles",))
    mural_scene.convert(out / "made", out / "snow")
    (out / "nothing").mkdir()
    outside(engine, out, __file__)
    if not (out / "5.png").exists():
        print((out / "session.log").read_text()[-1500:])
        return 1
    bad = 0

    def say(what, fine, more=""):
        nonlocal bad
        bad += not fine
        print("ok  " if fine else "BAD ", what, more)

    shots = [Image.open(out / f"{n}.png").convert("RGB") for n in range(6)]
    painted = Image.open(out / "made/trees-sway.png").resize((1280, 720)).point(lambda v: 255 if v > 90 else 0)
    never = Image.open(out / "made/trees-sway.png").resize((1280, 720)).point(lambda v: 255 if v == 0 else 0)

    def moved(left, where):
        """How much of a place ever changes, in percent"""
        change = None
        for a, b in zip(shots, shots[1:]):
            part = ImageChops.difference(*(i.crop((left, 0, left + 1280, 720)) for i in (a, b))).convert("L").point(lambda v: 255 * (v > 12))
            change = ImageChops.lighter(change, part) if change else part
        return 100 * ImageChops.multiply(change, where).histogram()[255] / where.histogram()[255]

    say("painted trees move", moved(0, painted) > 3, f"{moved(0, painted):.1f} %")
    say("the rest stands still", moved(0, never) < 0.01, f"{moved(0, never):.2f} %")
    say("snow falls", moved(1280, never) > 1, f"{moved(1280, never):.1f} %")
    wanted = Image.open(out / "made/hills.png").resize((1280, 720), Image.Resampling.BOX)
    off = ImageChops.multiply(ImageChops.difference(shots[0].crop((0, 0, 1280, 720)), wanted).convert("L"), never)
    clear = Image.open(out / "made/trees.png").resize((1280, 720)).getchannel("A").point(lambda v: 255 * (v == 0))
    off = ImageChops.multiply(off, clear).point(lambda v: 255 * (v > 24))
    say("the hills are where they belong", off.histogram()[255] < 1500, f"{off.histogram()[255]} pixels differ at edges")
    steam = json.loads((out / "steam.json").read_text())
    say("the engine sees an empty Steam folder and no assets", not steam and not list((out / "nothing").iterdir()))
    log = (out / "engine.log").read_text(errors="replace")
    errors = [line for line in log.splitlines() if "rror" in line or "annot" in line]
    say("no errors", not errors, errors[:4] or "")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
