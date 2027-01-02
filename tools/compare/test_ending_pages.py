#!/usr/bin/env python3
"""Check that the engine ends cleanly while a web page is shown, and keeps what the page saved, with a page of our own.

  test_ending_pages.py /path/to/linux-wallpaperengine [--endings N]

The browser closes a page a moment after the wallpaper is gone, and may still have a picture for it. That's rare, so a
small library makes the engine as slow as on a busy computer and overwrites deleted objects: whoever still uses one
fails at once. It's built with "cc". Each ending also must not leave a process or a folder.
"""
import argparse, json, os, random, shutil, signal, subprocess, sys, tempfile, threading, time
from pathlib import Path

import capture, private
from test_paused_pages import Ears, public
from test_transitions import Control

CASES = ("running", "two monitors", "just paused", "paused")
LIBRARY = """
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
void cef_do_message_loop_work (void) {
    ((void (*) (void))dlsym (RTLD_NEXT, "cef_do_message_loop_work")) ();
    usleep (60000);
}
void _ZdlPvm (void* object, size_t size) {
    if (object) {
        memset (object, 0xA5, size);
        free (object);
    }
}
"""
PAGE = """<!DOCTYPE html><style>html,body{margin:0;height:100%}
div{position:fixed;inset:20%;background:#c60;animation:turn 1s linear infinite}
@keyframes turn{to{transform:rotate(360deg)}}</style><body><h1>counting</h1><div></div><script>
const say = (what, value) => fetch(`http://127.0.0.1:PORT/say?${what}=${value}`, {mode: "no-cors"});
let count = +(localStorage.count || 0);
say("loaded", count);
setInterval(() => { localStorage.count = ++count; say("count", count); }, 40);
// the browser asks such a page before it closes it, and it goes on drawing meanwhile
addEventListener("unload", () => { const end = performance.now() + 5; while (performance.now() < end); });
</script>"""


def processes(mark):
    found = []
    for folder in Path("/proc").iterdir():
        if folder.name.isdigit():
            try:
                if mark.encode() in (folder / "environ").read_bytes():
                    found.append(int(folder.name))
            except OSError:
                pass
    return found


def ending(job, ears, number, before):
    """Starts the engine and ends it again. Returns the last number the page said, and what's wrong"""
    begun, problems = time.monotonic(), []
    control, folder, mark = job["control"] + str(number), Path(job["tmp"]), f"ENDING_PAGES={os.getpid()}.{number}."
    screens = [part for screen in ("Virtual-0", "Virtual-1")[:1 + (job["name"] == "two monitors")]
               for part in ("--screen-root", screen, "--bg", job["page"])]
    with open(Path(job["out"], job["name"] + ".log"), "ab") as log:
        engine = subprocess.Popen(
            [*job["cmd"], public(ears.port), "--control-socket", control, *screens], stdout=log, stderr=log,
            start_new_session=True, env=dict(os.environ, WAYLAND_DISPLAY="wl-capture", TMPDIR=str(folder), LD_PRELOAD=job["library"],
                     ENDING_PAGES=mark.split("=")[1]))
    connection = None
    while time.monotonic() - begun < 15 and engine.poll() is None:
        try:
            connection = connection or Control(control)
            if connection.ask(cmd="status")["ready"]:
                break
        except (OSError, ValueError):
            pass
        time.sleep(0.02)
    ears.wait("count", begun)
    time.sleep(random.uniform(0.2, 0.5))
    if "paused" in job["name"]:
        connection.ask(cmd="set-playback", paused=True)
        time.sleep(0.6 if job["name"] == "paused" else random.uniform(0, 0.06))

    asked = time.monotonic()
    engine.send_signal(signal.SIGTERM)
    try:
        code = engine.wait(8)
    except subprocess.TimeoutExpired:
        code = "nothing, it hangs"
        os.killpg(engine.pid, signal.SIGKILL)
        engine.wait()
    if code != 0:
        problems.append(f"ended with {code}")
    loaded = int(ears.since(begun, "loaded")[0][2])
    if loaded < before:
        problems.append(f"the page said {before}, and {loaded} came back")
    # the helpers need a moment to notice
    while processes(mark) and time.monotonic() - asked < 10:
        time.sleep(0.05)
    if left := processes(mark):
        problems.append(f"{len(left)} processes stay")
    # the folder that has them all may stay
    if left := [entry.name for entry in folder.glob("*") if not entry.name.startswith("linux-wallpaperengine-")] + [
            str(entry.relative_to(folder)) for entry in folder.glob("linux-wallpaperengine-*/*")]:
        problems.append(f"{len(left)} folders stay")
        for name in left:
            shutil.rmtree(folder / name, ignore_errors=True)
    # what was said at the very end may be too late to be saved
    said = [int(value) for when, _, value in ears.since(begun, "count") if when < asked - 0.1]
    return max([loaded, *said]), problems


def inside(job):
    ears, wrong, last = Ears(), [], 0
    page = Path(job["page"], "index.html")
    page.write_text(page.read_text().replace("PORT", str(ears.port)))
    for number in range(job["endings"] + 1):  # the last one only shows what the one before has saved
        try:
            last, problems = ending(job, ears, number, last)
        except (OSError, LookupError, ValueError) as error:
            problems = [f"{type(error).__name__}: {error}"]
        if problems:
            wrong.append(f"{number + 1}: {', '.join(problems)}")
    Path(job["out"], job["name"] + ".json").write_text(json.dumps({"wrong": wrong, "last": last}))


def outside(engine, root, name, endings):
    tmp = Path(tempfile.mkdtemp(prefix="lwe-end-"))
    try:
        for sub in ("home", "run", "tmp"):
            (tmp / sub).mkdir(mode=0o700)
        shutil.copytree(root / "page", tmp / "page")
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        (tmp / "job.json").write_text(json.dumps({
            "name": name, "out": str(root), "page": str(tmp / "page"), "tmp": str(tmp / "tmp"), "endings": endings,
            "control": str(tmp / "run/control"), "library": str(root / "busy.so"),
            "cmd": [str(engine), "--silent", "--fps", "30", "--assets-dir", str(capture.ASSETS)]}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'} "
                           f"> '{root / f'session-{name}.log'}' 2>&1\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", QT_LOGGING_RULES="*=false")
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual",
             "--xwayland", "--output-count", "2", "--width", "640", "--height", "360", "--no-lockscreen",
             "--no-global-shortcuts", "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, writable=[root], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process.wait(30 + 12 * endings)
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
    parser.add_argument("--endings", type=int, default=6, help="of each kind")
    arguments = parser.parse_args()
    failed = False
    with tempfile.TemporaryDirectory(prefix="lwe-ending-") as temporary:
        root = Path(temporary)
        (root / "page").mkdir()
        (root / "page/index.html").write_text(PAGE)
        (root / "page/project.json").write_text(json.dumps(
            {"title": "page", "type": "web", "file": "index.html", "workshopid": "9311"}))
        (root / "busy.c").write_text(LIBRARY)
        subprocess.run(["cc", "-shared", "-fPIC", "-O0", "-o", root / "busy.so", root / "busy.c"], check=True)
        threads = [threading.Thread(target=outside, args=(arguments.engine.resolve(), root, name, arguments.endings))
                   for name in CASES]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        for name in CASES:
            result = root / f"{name}.json"
            if result.exists():
                found = json.loads(result.read_text())
                wrong = found["wrong"]
            else:
                log = root / f"session-{name}.log"
                wrong = ["not finished " + (log.read_text()[-400:] if log.exists() else "")]
            failed |= bool(wrong)
            print(f"{name}: {f'{len(wrong)} wrong, ' + '; '.join(wrong) if wrong else 'ok'}"
                  f"{'' if wrong else f' ({arguments.endings + 1} endings)'}")
    sys.exit(failed)


if __name__ == "__main__":
    main()
