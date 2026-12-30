#!/usr/bin/env python3
"""Record references from the real Wallpaper Engine, using only its documented command line.

  reference.py --out DIR --copy DIR ID [ID ...]

Instead of an ID this also takes the folder of a scene of our own, which is put into the copy for the recording.
--moves "2:0.25,0.5 4:0.5,0.5" moves the pointer while recording: seconds, then the place as a part of the picture.

--copy is an isolated copy with the layout steamapps/common/wallpaper_engine,
steamapps/workshop/content/431960 and compatdata/431960. The program runs under Proton in an
invisible KWin with a private HOME; the real home folder is mounted read-only. It connects to the
running Steam client, as a normal start would. Nothing in the program is inspected or changed:
it is started, told to open a wallpaper in a window, and that window is recorded.

Writes DIR/<id>/ref-<seconds>.png, ref.mp4 and ref.json, which has the time of every frame of the clip. Each run handles all IDs in one session;
finished ones are kept, so a crash only costs the wallpaper that was being recorded.
"""
import argparse, contextlib, json, os, shutil, signal, subprocess, sys, tempfile, threading, time
from pathlib import Path

import capture
import private

STEAM = Path.home() / ".local/share/Steam"
# Where the picture starts on the screen, inside the window's borders. -borderless would avoid those, but it makes the
# window 1288x754 for a requested 1280x720: on a screen of that size the edges are cut off, like a 3.5% zoom.
ORIGIN = (4, 30)


def window(bus):
    """The active window without its frame, or None."""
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
        options = dbus.Dictionary({"include-decoration": False, "include-shadow": False, "native-resolution": True}, signature="sv")
        meta = kwin.CaptureActiveWindow(options, dbus.types.UnixFd(w), timeout=10)
    except dbus.DBusException:
        meta = None
    finally:
        os.close(w)
        reader.join()
        os.close(r)
    if meta is None:
        return None
    order = {4: "BGRX", 5: "BGRX", 6: "BGRX", 16: "RGBX", 17: "RGBX", 18: "RGBX"}[int(meta["format"])]
    return Image.frombytes("RGB", (int(meta["width"]), int(meta["height"])), b"".join(chunks), "raw", order, int(meta["stride"]))


def ours(prefix):
    """Process ids that run in the copied prefix, and only those."""
    # Steam's own variables can be replaced on the way, WINEPREFIX is what the processes really use
    marks, found = {f"WINEPREFIX={prefix}/pfx{end}".encode() for end in ("", "/")}, []
    for entry in Path("/proc").iterdir():
        if entry.name.isdigit() and int(entry.name) != os.getpid():
            try:
                if marks & set((entry / "environ").read_bytes().split(b"\0")):
                    found.append(int(entry.name))
            except OSError:
                pass
    return found


def inside(job):
    import dbus

    copy, prefix = job["copy"], job["copy"] + "/compatdata/431960"
    program, proton = copy + "/steamapps/common/wallpaper_engine", str(Path(job["proton"]))
    width, height = job["size"]
    bus = dbus.SessionBus()
    pointer = capture.Pointer(bus)
    pointer.move(ORIGIN[0] + width / 2, ORIGIN[1] + height / 2)
    env = dict(os.environ, STEAM_COMPAT_DATA_PATH=prefix, STEAM_COMPAT_CLIENT_INSTALL_PATH=str(job["steam"]),
               STEAM_COMPAT_INSTALL_PATH=program, STEAM_COMPAT_LIBRARY_PATHS=copy + "/steamapps",
               STEAM_COMPAT_APP_ID="431960", SteamAppId="431960", SteamGameId="431960", WINEDEBUG="-all")
    env.pop("WAYLAND_DISPLAY", None)
    # one sandbox for the whole session: commands arrive on its standard input
    shell = subprocess.Popen(
        ["bwrap", "--ro-bind", "/", "/", "--dev-bind", "/dev", "/dev", "--proc", "/proc", "--die-with-parent",
         "--tmpfs", "/tmp", "--ro-bind", "/tmp/.X11-unix", "/tmp/.X11-unix", "--bind", job["tmp"], job["tmp"],
         "--overlay-src", proton, "--tmp-overlay", proton, "--bind", copy + "/compatdata", copy + "/compatdata",
         "--bind", program, program, "--chdir", program, "sh"],
        env=env, stdin=subprocess.PIPE, stdout=open(job["tmp"] + "/we.log", "wb"), stderr=subprocess.STDOUT, text=True)

    def send(verb, *arguments):
        words = [proton + "/proton", verb, "S:\\common\\wallpaper_engine\\wallpaper64.exe", *arguments]
        shell.stdin.write(" ".join("'" + w + "'" for w in words) + " &\n")
        shell.stdin.flush()

    def wait_for(test, limit):
        end = time.monotonic() + limit
        while time.monotonic() < end:
            if test():
                return True
            time.sleep(0.1)
        return False

    try:
        send("run")
        # with nothing to restore it starts with just its tray icon, which KWin shows as a small window
        if not wait_for(lambda: capture.screen(bus).getbbox() is not None, 40):
            raise RuntimeError("Wallpaper Engine did not start")
        time.sleep(5)
        for number, wallpaper in enumerate(job["ids"]):
            out = Path(job["out"]) / wallpaper
            out.mkdir(parents=True, exist_ok=True)
            result = {"versions": job["versions"], "size": [width, height], "times": []}
            own = wallpaper in job["own"]
            folder = "common/wallpaper_engine/projects/myprojects" if own else "workshop/content/431960"
            project = json.loads((Path(copy) / "steamapps" / folder / wallpaper / "project.json").read_text(errors="replace"))
            name, sent = f"ref{number}", time.monotonic()
            send("runinprefix", "-control", "openWallpaper", "-file",
                 "S:\\" + folder.replace("/", "\\") + f"\\{wallpaper}\\project.json", "-playInWindow", name,
                 "-width", str(width), "-height", str(height), "-x", "0", "-y", "0", "-activate")
            shown = lambda: (w := window(bus)) is not None and w.size == (width, height) and w.getbbox()
            if wait_for(shown, job["load_timeout"]):
                pointer.move(ORIGIN[0] + width / 2 + 1, ORIGIN[1] + height / 2)
                pointer.move(ORIGIN[0] + width / 2, ORIGIN[1] + height / 2)
                origin = time.monotonic()
                result["first_frame"] = round(origin - sent, 2)
                clip = subprocess.Popen(
                    ["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{width}x{height}",
                     "-r", str(job["rate"]), "-i", "-", "-c:v", "libx264", "-crf", "18", "-pix_fmt", "yuv420p", str(out / "ref.mp4")],
                    stdin=subprocess.PIPE)
                stills, missed, moves, clock = list(job["times"]), 0, list(job["moves"]), []
                for frame in range(int(job["clip"] * job["rate"])):
                    time.sleep(max(0, origin + frame / job["rate"] - time.monotonic()))
                    if moves and time.monotonic() - origin >= moves[0][0]:
                        _, x, y = moves.pop(0)
                        pointer.move(ORIGIN[0] + width * x, ORIGIN[1] + height * y)
                    image = window(bus)
                    if image is None or image.size != (width, height):
                        missed += 1
                        continue
                    clip.stdin.write(image.tobytes())
                    clock.append(round(time.monotonic() - origin, 4))
                    if stills and time.monotonic() - origin >= stills[0]:
                        image.save(out / f"ref-{stills[0]:g}.png")
                        result["times"].append(stills.pop(0))
                clip.stdin.close()
                clip.wait()
                result["frames_missed"], result["clock"] = missed, clock
            else:
                result["error"] = "no picture"
                capture.screen(bus).save(out / "ref-failed.png")
            (out / "ref.json").write_text(json.dumps(result))
            print(wallpaper, project.get("type"), json.dumps({k: v for k, v in result.items() if k != "clock"}), flush=True)
            pointer.move(ORIGIN[0] + width / 2, ORIGIN[1] + height / 2)
            send("runinprefix", "-control", "closeWallpaper", "-location", name)
            wait_for(lambda: (w := window(bus)) is None or w.size != (width, height), 5)
            if not ours(prefix):
                raise RuntimeError(f"Wallpaper Engine stopped after {wallpaper}")
    except Exception as error:
        print("stopped:", error, flush=True)
        capture.screen(bus).save(Path(job["out"]) / "session-failed.png")
    finally:
        for sig in (signal.SIGTERM, signal.SIGKILL, signal.SIGKILL):
            for pid in ours(prefix):
                try:
                    os.kill(pid, sig)
                except OSError:
                    pass
            time.sleep(1)
        shutil.copy(job["tmp"] + "/we.log", Path(job["out"]) / "session.log")


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        job = json.loads(Path(sys.argv[2]).read_text())
        with private.playing(job["sound"]) if job["sound"] else contextlib.nullcontext():
            return inside(job)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--copy", type=Path, required=True)
    parser.add_argument("--sound", type=Path, help="wav file that plays all the time, in a sound server of the session that nobody hears")
    parser.add_argument("--proton", type=Path, default=STEAM / "steamapps/common/Proton - Experimental")
    parser.add_argument("--times", type=lambda s: sorted(float(x) for x in s.split(",")), default=[1.0, 4.0, 8.0])
    parser.add_argument("--size", type=lambda s: [int(x) for x in s.split("x")], default=[1280, 720])
    parser.add_argument("--clip", type=float, default=10)
    parser.add_argument("--rate", type=int, default=10, help="clip frames per second")
    parser.add_argument("--moves", default=[], type=lambda s: [
        [float(m.split(":")[0]), *(float(x) for x in m.split(":")[1].split(","))] for m in s.split()])
    parser.add_argument("--load-timeout", type=float, default=25)
    parser.add_argument("--force", action="store_true")
    parser.add_argument("ids", nargs="+")
    args = parser.parse_args()
    args.out, args.copy = args.out.resolve(), args.copy.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    projects = args.copy / "steamapps/common/wallpaper_engine/projects/myprojects"
    own = {Path(i).name: Path(i) for i in args.ids if "/" in i}
    ids = [Path(i).name if "/" in i else i for i in args.ids]
    ids = [i for i in ids if args.force or not (args.out / i / "ref.json").exists()]
    if not ids:
        return print("all kept")
    for name, folder in own.items():
        shutil.rmtree(projects / name, ignore_errors=True)
        shutil.copytree(folder, projects / name)
    versions = {"wallpaper_engine": json.loads((args.copy / "steamapps/common/wallpaper_engine/version.json").read_text()),
                "proton": (args.proton / "version").read_text().strip()}
    tmp = Path(tempfile.mkdtemp(prefix="lwe-reference-"))
    try:
        for sub in ("home/.steam", "run"):
            (tmp / sub).mkdir(parents=True, mode=0o700)
        for link in Path.home().joinpath(".steam").iterdir():
            (tmp / "home/.steam" / link.name).symlink_to(link)
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        (tmp / "job.json").write_text(json.dumps({
            "tmp": str(tmp), "sound": args.sound and str(args.sound.resolve()), "out": str(args.out), "copy": str(args.copy), "proton": str(args.proton), "steam": str(STEAM),
            "size": args.size, "times": args.times, "clip": args.clip, "rate": args.rate, "load_timeout": args.load_timeout,
            "ids": ids, "own": list(own), "moves": args.moves, "versions": versions}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'} > {tmp / 'out.txt'} 2>&1\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", QT_LOGGING_RULES="*=false", KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        private.check(env)
        process = subprocess.Popen(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual", "--xwayland",
             "--width", str(args.size[0] + 200), "--height", str(args.size[1] + 200), "--no-lockscreen", "--no-global-shortcuts",
             "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        try:
            process.wait(60 + len(ids) * (args.load_timeout + args.clip + 8))
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
        print((tmp / "out.txt").read_text())
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
