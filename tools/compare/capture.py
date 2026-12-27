#!/usr/bin/env python3
"""Record several frames of each wallpaper with one or more engine builds.

Every run happens inside its own invisible KWin (`kwin_wayland --virtual`) with a private
HOME, runtime folder, D-Bus and Xwayland (web wallpapers need an X display), so nothing appears on, or talks to, the real desktop.

  capture.py --out DIR --engine NAME=/path/to/linux-wallpaperengine [--engine ...] ID [ID ...]

Writes DIR/<id>/<name>-<seconds>.png, <name>.log and <name>.json. Existing results are kept
unless --force is given, so an interrupted run can be resumed.
"""
import argparse, json, os, shutil, signal, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

STEAM = Path.home() / ".local/share/Steam/steamapps"
WORKSHOP = STEAM / "workshop/content/431960"
ASSETS = STEAM / "common/wallpaper_engine/assets"
BUS = """<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:tmpdir={run}</listen><auth>EXTERNAL</auth>
<policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/>
<allow own="*"/></policy></busconfig>"""


def screen(bus):
    """Return the nested screen as a PIL image."""
    import dbus
    from PIL import Image

    r, w = os.pipe()
    chunks = []

    def drain():
        while data := os.read(r, 1 << 20):
            chunks.append(data)

    reader = threading.Thread(target=drain)
    reader.start()
    try:
        kwin = dbus.Interface(bus.get_object("org.kde.KWin", "/org/kde/KWin/ScreenShot2"), "org.kde.KWin.ScreenShot2")
        meta = kwin.CaptureWorkspace(dbus.Dictionary({}, signature="sv"), dbus.types.UnixFd(w), timeout=10)
    finally:
        os.close(w)
        reader.join()
        os.close(r)
    size = (int(meta["width"]), int(meta["height"]))
    # QImage::Format: 4-6 are 32-bit BGRA in memory, 16-18 are RGBA
    order = {4: "BGRX", 5: "BGRX", 6: "BGRX", 16: "RGBX", 17: "RGBX", 18: "RGBX"}[int(meta["format"])]
    return Image.frombytes("RGB", size, b"".join(chunks), "raw", order, int(meta["stride"]))


def inside(job):
    """Runs inside the nested session: start the engine, take the pictures, stop the engine."""
    import dbus

    bus = dbus.SessionBus()
    out = Path(job["out"])
    env = dict(os.environ, WAYLAND_DISPLAY="wl-capture")
    result = {"times": [], "first_frame": None, "exit": None}
    with open(out / f"{job['name']}.log", "wb") as log:
        engine = subprocess.Popen(job["cmd"], stdout=log, stderr=log, env=env, start_new_session=True)
        started = time.monotonic()
        try:
            while time.monotonic() - started < job["load_timeout"] and engine.poll() is None:
                if screen(bus).getbbox() is not None:  # anything that is not pure black
                    result["first_frame"] = round(time.monotonic() - started, 2)
                    break
                time.sleep(0.1)
            origin = time.monotonic()
            for at in job["times"]:
                time.sleep(max(0, origin + at - time.monotonic()))
                if engine.poll() is not None:
                    break
                screen(bus).save(out / f"{job['name']}-{at:g}.png")
                result["times"].append(at)
        except Exception as error:  # keep whatever was recorded and say what went wrong
            result["error"] = repr(error)
        result["exit"] = engine.poll()
        if result["exit"] is None:
            os.killpg(engine.pid, signal.SIGTERM)
            try:
                engine.wait(4)
            except subprocess.TimeoutExpired:
                result["stuck_on_exit"] = True
                os.killpg(engine.pid, signal.SIGKILL)
    (out / f"{job['name']}.json").write_text(json.dumps(result))


def outside(args, name, binary, wallpaper):
    out = args.out / wallpaper
    out.mkdir(parents=True, exist_ok=True)
    if (out / f"{name}.json").exists() and not args.force:
        return f"{wallpaper} {name}: kept"
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run"):
            (tmp / sub).mkdir(mode=0o700)
        (tmp / "bus.conf").write_text(BUS.format(run=tmp / "run"))
        width, height = args.size
        job = {
            "name": name, "out": str(out), "times": args.times, "load_timeout": args.load_timeout,
            "cmd": [binary, "--silent", "--noautomute", "--no-audio-processing", "--fps", str(args.fps),
                    "--assets-dir", str(ASSETS), "--window", f"0x0x{width}x{height}", *args.extra, str(WORKSHOP / wallpaper)],
        }
        (tmp / "job.json").write_text(json.dumps(job))
        # KWin takes a single program without arguments as its session
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'}\n")
        session.chmod(0o700)
        env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}
        env.update(HOME=str(tmp / "home"), XDG_RUNTIME_DIR=str(tmp / "run"), XDG_CONFIG_HOME=str(tmp / "home/.config"),
                   XDG_CACHE_HOME=str(tmp / "home/.cache"), XDG_SESSION_TYPE="wayland", NO_AT_BRIDGE="1",
                   vblank_mode="0", QT_LOGGING_RULES="*=false", KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        limit = args.load_timeout + args.times[-1] + 20
        process = subprocess.Popen(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual", "--xwayland",
             "--width", str(width), "--height", str(height), "--no-lockscreen", "--no-global-shortcuts",
             "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        try:
            process.wait(limit)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
        if not (out / f"{name}.json").exists():
            (out / f"{name}.json").write_text(json.dumps({"times": [], "error": "capture session failed"}))
        return f"{wallpaper} {name}: {(out / f'{name}.json').read_text()}"
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    if sys.argv[1:2] == ["--inside"]:
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--engine", action="append", required=True, metavar="NAME=PATH")
    parser.add_argument("--times", type=lambda s: sorted(float(x) for x in s.split(",")), default=[1.0, 4.0, 8.0])
    parser.add_argument("--size", type=lambda s: tuple(int(x) for x in s.split("x")), default=(1280, 720))
    parser.add_argument("--fps", type=int, default=30)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--load-timeout", type=float, default=15)
    parser.add_argument("--extra", action="append", default=[], help="extra engine argument, e.g. --extra=--set-property=x=1")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("ids", nargs="+")
    args = parser.parse_args()
    args.out = args.out.resolve()
    engines = [e.split("=", 1) for e in args.engine]
    with ThreadPoolExecutor(args.jobs) as pool:
        for line in pool.map(lambda j: outside(args, *j), [(n, p, i) for i in args.ids for n, p in engines]):
            print(line, flush=True)


if __name__ == "__main__":
    main()
