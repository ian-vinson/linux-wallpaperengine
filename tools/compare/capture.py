#!/usr/bin/env python3
"""Record several frames of each wallpaper with one or more engine builds.

Every run happens inside its own invisible KWin (`kwin_wayland --virtual`) with a private
HOME, runtime folder, D-Bus and Xwayland (web wallpapers need an X display), so nothing appears on, or talks to, the real desktop.

  capture.py --out DIR --engine NAME=/path/to/linux-wallpaperengine [--engine ...] ID [ID ...]

Writes DIR/<id>/<name>-<seconds>.png (or <name>.mp4 with --clip), <name>.log and <name>.json. Existing results are kept
unless --force is given, so an interrupted run can be resumed.
"""
import argparse, contextlib, json, os, shutil, signal, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import private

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


class Pointer:
    """A still mouse pointer in the nested session, added through KWin's libei input.

    Without one the engine reads the mouse as being in a corner, which pushes parallax
    scenes off the screen. Keep the object alive for as long as the pointer is needed.
    """

    def __init__(self, bus):
        import ctypes, dbus

        self.c, self.lib = ctypes, ctypes.CDLL("libei.so.1")
        pointer, integer = ctypes.c_void_p, ctypes.c_int
        for name, result, arguments in (
            ("ei_new_sender", pointer, [pointer]), ("ei_setup_backend_fd", integer, [pointer, integer]),
            ("ei_dispatch", None, [pointer]), ("ei_get_event", pointer, [pointer]), ("ei_now", ctypes.c_uint64, [pointer]),
            ("ei_event_get_type", integer, [pointer]), ("ei_event_get_seat", pointer, [pointer]),
            ("ei_event_get_device", pointer, [pointer]), ("ei_event_unref", pointer, [pointer]),
            ("ei_device_ref", pointer, [pointer]), ("ei_device_has_capability", ctypes.c_bool, [pointer, integer]),
            ("ei_device_start_emulating", None, [pointer, ctypes.c_uint32]),
            ("ei_device_pointer_motion_absolute", None, [pointer, ctypes.c_double, ctypes.c_double]),
            ("ei_device_frame", None, [pointer, ctypes.c_uint64]),
        ):
            function = getattr(self.lib, name)
            function.restype, function.argtypes = result, arguments
        eis = dbus.Interface(bus.get_object("org.kde.KWin", "/org/kde/KWin/EIS/RemoteDesktop"), "org.kde.KWin.EIS.RemoteDesktop")
        fd, _ = eis.connectToEIS(dbus.Int32(2))  # 2: pointer
        self.ei, self.device = self.lib.ei_new_sender(None), None
        if self.lib.ei_setup_backend_fd(self.ei, fd.take()) != 0:
            raise RuntimeError("libei could not connect to KWin")
        absolute, deadline = 1 << 1, time.monotonic() + 5
        while self.device is None and time.monotonic() < deadline:
            self.lib.ei_dispatch(self.ei)
            while event := self.lib.ei_get_event(self.ei):
                kind = self.lib.ei_event_get_type(event)
                if kind == 3:  # seat added
                    self.lib.ei_seat_bind_capabilities(pointer(self.lib.ei_event_get_seat(event)), integer(absolute), None)
                elif kind == 8:  # device resumed
                    device = self.lib.ei_event_get_device(event)
                    if self.lib.ei_device_has_capability(device, absolute):
                        self.device = self.lib.ei_device_ref(device)
                        self.lib.ei_device_start_emulating(self.device, 1)
                self.lib.ei_event_unref(event)
            time.sleep(0.01)
        if self.device is None:
            raise RuntimeError("KWin offered no absolute pointer")

    def move(self, x, y):
        self.lib.ei_device_pointer_motion_absolute(self.device, x, y)
        self.lib.ei_device_frame(self.device, self.lib.ei_now(self.ei))
        self.lib.ei_dispatch(self.ei)


def nudge(pointer, at):
    """One pixel aside and back. A window that opens under a still pointer, or loses its title bar, isn't told where it is."""
    pointer.move(at[0] + 1, at[1])
    pointer.move(*at)


def inside(job):
    """Runs inside the nested session: start the engine, take the pictures, stop the engine."""
    import dbus

    bus = dbus.SessionBus()
    out = Path(job["out"])
    env = dict(os.environ, WAYLAND_DISPLAY="wl-capture")
    result = {"times": [], "first_frame": None, "exit": None, "pointer": job["pointer"]}
    pointer = Pointer(bus)
    pointer.move(*job["pointer"])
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
            if job["clip"]:
                record(bus, job, out, result, origin, pointer)
            for at in job["times"] if not job["clip"] else ():
                # KWin takes the title bar away shortly after the first frame, so once isn't enough
                while (left := origin + at - time.monotonic()) > 0:
                    if time.monotonic() - origin < 1:
                        nudge(pointer, job["pointer"])
                    time.sleep(min(0.1, left))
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


def record(bus, job, out, result, origin, pointer):
    """A clip instead of stills, with the time every frame was taken"""
    first, result["clock"] = screen(bus), []
    clip = subprocess.Popen(
        ["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "{}x{}".format(*first.size),
         "-r", str(job["fps"]), "-i", "-", "-c:v", "libx264", "-crf", "18", "-pix_fmt", "yuv420p", str(out / f"{job['name']}.mp4")],
        stdin=subprocess.PIPE)
    result["size"] = first.size
    for frame in range(int(job["clip"] * job["fps"])):
        # the title bar can go away late here as well, and the mouse stays off by its height
        if frame < job["fps"]:
            nudge(pointer, job["pointer"])
        time.sleep(max(0, origin + frame / job["fps"] - time.monotonic()))
        image = screen(bus)
        result["clock"].append(round(time.monotonic() - origin, 4))
        clip.stdin.write(image.tobytes())
    clip.stdin.close()
    clip.wait()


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
            "name": name, "sound": args.sound and str(args.sound.resolve()), "out": str(out), "times": args.times, "clip": args.clip, "fps": args.fps, "load_timeout": args.load_timeout,
            "pointer": args.pointer or [width / 2, height / 2],
            "cmd": [binary, "--silent", "--noautomute", *(() if args.sound else ("--no-audio-processing",)), "--fps", str(args.fps),
                    "--assets-dir", str(ASSETS), "--window", f"0x0x{width}x{height}", *args.extra, str(WORKSHOP / wallpaper)],
        }
        (tmp / "job.json").write_text(json.dumps(job))
        # KWin takes a single program without arguments as its session
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'}\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", vblank_mode="0", QT_LOGGING_RULES="*=false",
                                  KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        limit = args.load_timeout + max(args.times[-1], args.clip) + 20
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual", "--xwayland",
             "--width", str(width), "--height", str(height), "--no-lockscreen", "--no-global-shortcuts",
             "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, writable=[out], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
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
        private.check()
        job = json.loads(Path(sys.argv[2]).read_text())
        with private.playing(job["sound"]) if job["sound"] else contextlib.nullcontext():
            return inside(job)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--engine", action="append", required=True, metavar="NAME=PATH")
    parser.add_argument("--times", type=lambda s: sorted(float(x) for x in s.split(",")), default=[1.0, 4.0, 8.0])
    parser.add_argument("--size", type=lambda s: tuple(int(x) for x in s.split("x")), default=(1280, 720))
    parser.add_argument("--pointer", type=lambda s: [float(x) for x in s.split(",")], help="X,Y of the still mouse (default: centre)")
    parser.add_argument("--fps", type=int, default=30)
    parser.add_argument("--clip", type=float, default=0, help="record this many seconds as NAME.mp4 instead of stills")
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--load-timeout", type=float, default=15)
    parser.add_argument("--extra", action="append", default=[], help="extra engine argument, e.g. --extra=--set-property=x=1")
    parser.add_argument("--sound", type=Path, help="wav file that plays all the time, in a sound server of the session that nobody hears")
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
