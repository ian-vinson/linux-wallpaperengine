#!/usr/bin/env python3
"""Check that a new wallpaper only covers the screen once it has something to show, with pages of our own.

  test_first_picture.py /path/to/linux-wallpaperengine

A green picture is on the screen, like the wallpaper of an engine that's about to be replaced. From the start of the
engine until its page is there, the screen may only show the one or the other, and "ready" must not come before.
"""
import json, os, shutil, signal, subprocess, sys, tempfile, threading, time
from pathlib import Path

import capture, private
from test_transitions import Control

SIZE, OLD, NEW = (640, 360), (20, 150, 40), (230, 140, 20)
DRAW = "document.body.style.background='rgb(%d,%d,%d)';document.body.textContent='x'" % NEW
# name: style of the page, its script, and the seconds "ready" has to take at least and at most
PAGES = {
    "at once": ("", DRAW, 0, 4),
    "late": ("", f"setTimeout(()=>{{{DRAW}}},1500)", 1.5, 5),
    "late on black": ("background:#000", f"setTimeout(()=>{{{DRAW}}},1500)", 1.5, 5),
    "never": ("background:#000", "", 5, 8),
}


def inside(job):
    import dbus
    from PIL import ImageStat

    bus, out = dbus.SessionBus(), Path(job["out"])
    env = dict(os.environ, WAYLAND_DISPLAY="wl-capture")
    old = subprocess.Popen([*job["cmd"], "--control-socket", job["control"] + "-old", *job["screens"], job["old"]],
                           env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)

    def color():
        picture = capture.screen(bus)
        return tuple(round(c) for c in ImageStat.Stat(picture.crop((200, 100, 400, 300))).mean)

    def near(a, b):
        return max(abs(x - y) for x, y in zip(a, b)) < 24

    # a compositor may fade the new window in
    def between(c):
        return any(near(c, [o + (n - o) * step / 10 for o, n in zip(OLD, NEW)]) for step in range(11))

    engine = None
    try:
        deadline = time.monotonic() + 15
        while not near(color(), OLD) and time.monotonic() < deadline:
            time.sleep(0.1)
        time.sleep(0.5)
        begun, ready, wrong = time.monotonic(), None, []
        with open(out / f"{job['number']}.log", "wb") as log:
            engine = subprocess.Popen([*job["cmd"], "--control-socket", job["control"], *job["screens"], job["page"]],
                                      env=env, stdout=log, stderr=log, start_new_session=True)
        connection = None
        while time.monotonic() - begun < 9 and (ready is None or time.monotonic() - begun < ready + 1):
            seen, now = color(), time.monotonic() - begun
            if not between(seen) and (ready is None or not job["empty"]):
                wrong.append((round(now, 2), seen))
            if connection is None and Path(job["control"]).exists():
                try:
                    connection = Control(job["control"])
                except OSError:
                    pass
            if connection and ready is None and connection.ask(cmd="status")["ready"]:
                ready = now
        (out / f"{job['number']}.json").write_text(json.dumps({"ready": ready, "wrong": wrong, "end": color()}))
    finally:
        for process in filter(None, (engine, old)):
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
                try:
                    process.wait(5)
                except subprocess.TimeoutExpired:
                    os.killpg(process.pid, signal.SIGKILL)


def outside(engine, root, number, name):
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run"):
            (tmp / sub).mkdir(mode=0o700)
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        (tmp / "job.json").write_text(json.dumps({
            "number": number, "out": str(root), "old": str(root / "old"), "page": str(root / f"page{number}"),
            "empty": name == "never", "control": str(tmp / "run/control"),
            "cmd": [str(engine), "--silent", "--fps", "30", "--assets-dir", str(capture.ASSETS)],
            # the page begins with the size of both monitors
            "screens": ["--screen-root", "Virtual-0", "--bg"]}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'} "
                           f"> {root / f'session-{number}.log'} 2>&1\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", QT_LOGGING_RULES="*=false",
                                  KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual",
             "--xwayland", "--output-count", "2", "--width", str(SIZE[0]), "--height", str(SIZE[1]), "--no-lockscreen",
             "--no-global-shortcuts", "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, writable=[root], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process.wait(45)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def page(folder, style, script):
    folder.mkdir()
    (folder / "project.json").write_text(json.dumps({"title": folder.name, "type": "web", "file": "index.html"}))
    (folder / "index.html").write_text(
        f"<!DOCTYPE html><style>html,body{{margin:0;height:100%;{style}}}</style><body><script>{script}</script>")


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    failed = False
    with tempfile.TemporaryDirectory(prefix="lwe-first-") as temporary:
        root = Path(temporary) / "pictures"
        root.mkdir()
        page(root / "old", "background:rgb(%d,%d,%d)" % OLD, "document.body.textContent='x'")
        threads = []
        for number, (name, (style, script, _, _)) in enumerate(PAGES.items()):
            page(root / f"page{number}", style, script)
            threads.append(threading.Thread(target=outside, args=(Path(sys.argv[1]).resolve(), root, number, name)))
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        for number, (name, (_, _, least, most)) in enumerate(PAGES.items()):
            result, problems = root / f"{number}.json", []
            if not result.exists():
                problems = ["not drawn"]
            else:
                found = json.loads(result.read_text())
                if found["ready"] is None or not least <= found["ready"] <= most:
                    problems.append(f"ready after {found['ready']} s")
                if found["wrong"]:
                    problems.append(f"something else on the screen {len(found['wrong'])} times: {found['wrong'][0]}")
            failed |= bool(problems)
            print(f"{name}: {', '.join(problems) or 'ok'}")
    sys.exit(failed)


if __name__ == "__main__":
    main()
