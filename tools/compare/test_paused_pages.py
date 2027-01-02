#!/usr/bin/env python3
"""Check that web pages really stand still while the engine is paused, and go on afterwards, with a page of our own.

  test_paused_pages.py /path/to/linux-wallpaperengine

The page has a timer, a worker, a video, sound and a page inside of it. Each tells a server in here that it's alive.
"""
import http.server, json, os, shutil, signal, statistics, subprocess, sys, tempfile, threading, time, urllib.parse
from pathlib import Path

import capture, private
from test_transitions import Control

SIZE, COLOR = (640, 360), (230, 140, 20)
LIVE = ("timer", "worker", "video", "sound", "inner")
# seconds in which nothing may be heard, and the processor time in percent of one core that's allowed meanwhile
QUIET, MOST = 4, 2.0
PAGE = """<!DOCTYPE html><style>html,body{margin:0;height:100%%;background:rgb(%d,%d,%d)}</style><body>x
<video id=video src=video.webm loop autoplay muted width=64></video><iframe src="http://127.0.0.1:PORT/inner"></iframe>
<script>
const say = (what, value) => fetch(`http://127.0.0.1:PORT/say?${what}=${encodeURIComponent(value)}`, {mode: "no-cors"});
const burn = ms => { const end = performance.now() + ms; while (performance.now() < end); };
let count = +(localStorage.count || 0);
say("loaded", count);
window.wallpaperPropertyListener = {
    setPaused(paused) { say("paused", paused); },
    applyUserProperties(all) { if (all.color) say("option", all.color.value); },
};
setInterval(() => { burn(10); localStorage.count = ++count; say("timer", count); }, 50);
new Worker("worker.js");
setInterval(() => say("video", video.currentTime), 50);
const audio = new AudioContext(), tone = audio.createOscillator();
tone.connect(audio.destination); tone.start();
setInterval(() => say("sound", audio.currentTime), 50);
</script>""" % COLOR
WORKER = """let n = 0; setInterval(() => { const end = performance.now() + 10; while (performance.now() < end);
fetch(`http://127.0.0.1:PORT/say?worker=${++n}`, {mode: "no-cors"}); }, 50);"""
INNER = "<script>let n = 0; setInterval(() => fetch(`/say?inner=${++n}`), 50);</script>"


def public(port):
    """Pages can't reach programs on this computer. This switch of Chromium's own tests makes an exception for ours"""
    return f"--ip-address-space-overrides=127.0.0.1:{port}=public"


class Ears:
    """Hears what the page says"""

    def __init__(self):
        self.heard, ears = [], self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                now, url = time.monotonic(), urllib.parse.urlsplit(self.path)
                for what, value in urllib.parse.parse_qsl(url.query):
                    ears.heard.append((now, what, value))
                body = INNER.encode() if url.path == "/inner" else b""
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *_):
                pass

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def since(self, when, what=None):
        return [(t, w, v) for t, w, v in list(self.heard) if t >= when and what in (None, w)]

    def wait(self, what, since, seconds=15):
        """When it was heard, and its value"""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if found := self.since(since, what):
                return found[0][0], found[0][2]
            time.sleep(0.005)
        raise TimeoutError(f"nothing heard of {what}")


def family(root):
    parents = {}
    for folder in Path("/proc").iterdir():
        if folder.name.isdigit():
            try:
                fields = (folder / "stat").read_text().rsplit(")", 1)[1].split()
                parents[int(folder.name)] = int(fields[1]), int(fields[11]) + int(fields[12])
            except OSError:
                pass
    ours = {root}
    while more := {pid for pid, (parent, _) in parents.items() if parent in ours} - ours:
        ours |= more
    return sum(parents[pid][1] for pid in ours if pid in parents) / os.sysconf("SC_CLK_TCK")


class Test:
    def __init__(self, job):
        self.job, self.ears, self.problems, self.notes, self.engine = job, Ears(), [], [], None
        for name in ("index.html", "worker.js"):
            file = Path(job["page"], name)
            file.write_text(file.read_text().replace("PORT", str(self.ears.port)))

    def start(self, early=False):
        self.begun = time.monotonic()
        Path(self.job["control"]).unlink(missing_ok=True)
        with open(Path(self.job["out"], self.job["name"] + ".log"), "ab") as log:
            self.engine = subprocess.Popen(
                [*self.job["cmd"], public(self.ears.port), "--control-socket", self.job["control"],
                 "--screen-root", "Virtual-0", "--bg", self.job["page"],
                 "--screen-root", "Virtual-1", "--bg", self.job["picture"]],
                env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"), stdout=log, stderr=log, start_new_session=True)
        self.control = None
        while time.monotonic() - self.begun < 15:
            try:
                self.control = self.control or Control(self.job["control"])
                if early:
                    self.ask(cmd="set-playback", paused=True)
                    early = False
                if self.ask(cmd="status")["ready"]:
                    return
            except (OSError, FileNotFoundError):
                pass
            time.sleep(0.02)
        raise TimeoutError("never ready")

    def ask(self, **request):
        answer = self.control.ask(**request)
        if not answer.get("ok", True):
            self.problems.append(f"{request['cmd']}: {answer}")
        return answer

    def pause(self, paused):
        now = time.monotonic()
        self.ask(cmd="set-playback", paused=paused)
        return now

    def alive(self, since):
        for what in LIVE:
            self.ears.wait(what, since)

    def quiet(self, when):
        """Nothing may happen now"""
        begun, used = time.monotonic(), family(self.engine.pid)
        time.sleep(QUIET)
        used = 100 * (family(self.engine.pid) - used) / (time.monotonic() - begun)
        # what was on its way before doesn't count
        names = sorted({what for _, what, _ in self.ears.since(begun + 0.1)})
        if names:
            self.problems.append(f"{when}: {', '.join(names)} went on")
        if used >= MOST:
            self.problems.append(f"{when}: {used:.1f} % of a core")
        self.notes.append(f"{used:.1f} % {when}")

    def going_on(self):
        """Pausing for a moment: from the same place, and quickly"""
        self.start()
        self.alive(self.begun)
        late = []
        for turn in range(4):
            time.sleep(1)
            asked = self.pause(True)
            time.sleep(0.7)
            if [v for _, _, v in self.ears.since(asked, "paused")] != ["true"]:
                self.problems.append(f"told {[v for _, _, v in self.ears.since(asked, 'paused')]} at pausing")
            before = {what: float(self.ears.since(0, what)[-1][2]) for what in LIVE}
            if turn == 0:
                self.quiet("paused")
            asked = self.pause(False)
            late.append(self.ears.wait("timer", asked)[0] - asked)
            for what in LIVE:
                value = float(self.ears.wait(what, asked)[1])
                # the video is 4 seconds long and begins again
                step = (value - before[what]) % 4 if what == "video" else value - before[what]
                if not 0 <= step <= (2 if what not in ("video", "sound") else 0.5):
                    self.problems.append(f"{what} went on at {value:.2f} instead of {before[what]:.2f}")
            time.sleep(0.5)
            if [v for _, _, v in self.ears.since(asked, "paused")] != ["false"]:
                self.problems.append(f"told {[v for _, _, v in self.ears.since(asked, 'paused')]} at going on")
        for turn in range(30):
            self.pause(turn % 2 == 0)
            time.sleep(0.03 * (turn % 4))
        self.alive(time.monotonic() + 0.3)
        if len(self.ears.since(0, "loaded")) != 1:
            self.problems.append("the page was loaded again")
        self.notes.append(f"goes on after {1000 * statistics.median(late):.0f} ms, at most {1000 * max(late):.0f} ms")

    def changes(self):
        """Options and the other monitor while paused"""
        self.start()
        self.alive(self.begun)
        self.pause(True)
        time.sleep(1)
        asked = time.monotonic()
        self.ask(cmd="set-properties", screen="Virtual-0", properties={"color": "0 1 0"})
        if (value := self.ears.wait("option", asked, 3)[1]) != "0 1 0":
            self.problems.append(f"the option is {value}")
        time.sleep(1.5)
        self.quiet("after an option")
        for path in (self.job["other"], self.job["picture"]):
            self.ask(cmd="set-wallpaper", screen="Virtual-1", path=path)
            time.sleep(1.5)
            if path == self.job["other"]:
                import dbus
                seen = capture.screen(dbus.SessionBus()).getpixel((SIZE[0] + 320, 180))[:3]
                if max(abs(a - b) for a, b in zip(seen, (20, 60, 200))) > 24:
                    self.problems.append(f"the new wallpaper isn't there: {seen}")
        self.quiet("after a new wallpaper")
        self.alive(self.pause(False))
        if len(self.ears.since(0, "loaded")) != 1:
            self.problems.append("the page was loaded again")

    def stopping(self):
        """Ending while paused keeps what the page saved"""
        self.start()
        self.alive(self.begun)
        time.sleep(1)
        self.pause(True)
        time.sleep(1.5)
        last = int(self.ears.since(0, "timer")[-1][2])
        asked = time.monotonic()
        self.stop()
        took = time.monotonic() - asked
        if took > 1.5 or self.engine.returncode != 0:
            self.problems.append(f"ended after {took:.1f} s with {self.engine.returncode}")
        self.start()
        saved = int(self.ears.wait("loaded", self.begun)[1])
        if not last <= saved <= last + 2:
            self.problems.append(f"saved {last}, and {saved} came back")
        self.notes.append(f"ended after {1000 * took:.0f} ms")

    def from_the_start(self):
        """An engine that starts while a game is running"""
        self.start(early=True)
        time.sleep(2.5)
        import dbus
        seen = capture.screen(dbus.SessionBus()).getpixel((500, 300))[:3]
        if max(abs(a - b) for a, b in zip(seen, COLOR)) > 24:
            self.problems.append(f"no picture: {seen}")
        self.quiet("paused from the start")
        self.alive(self.pause(False))
        if [v for _, _, v in self.ears.since(0, "paused")][-1:] != ["false"]:
            self.problems.append("not told that it goes on")

    def stop(self):
        if self.engine and self.engine.poll() is None:
            self.engine.send_signal(signal.SIGTERM)
            try:
                self.engine.wait(6)
            except subprocess.TimeoutExpired:
                os.killpg(self.engine.pid, signal.SIGKILL)
                self.engine.wait()


TESTS = {"going on": Test.going_on, "changes": Test.changes, "stopping": Test.stopping,
         "from the start": Test.from_the_start}


def inside(job):
    with private.playing(job["sound"]):
        test = Test(job)
        try:
            TESTS[job["name"]](test)
        except (OSError, LookupError, ValueError) as error:
            test.problems.append(f"{type(error).__name__}: {error}")
        finally:
            test.stop()
    Path(job["out"], job["name"] + ".json").write_text(json.dumps({"problems": test.problems, "notes": test.notes}))


def outside(engine, root, name):
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run"):
            (tmp / sub).mkdir(mode=0o700)
        shutil.copytree(root / "page", tmp / "page")
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        (tmp / "job.json").write_text(json.dumps({
            "name": name, "out": str(root), "page": str(tmp / "page"), "picture": str(root / "picture"),
            "other": str(root / "other"), "control": str(tmp / "run/control"), "sound": str(root / "sound.wav"),
            "cmd": [str(engine), "--fps", "30", "--assets-dir", str(capture.ASSETS)]}))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'} "
                           f"> '{root / f'session-{name}.log'}' 2>&1\n")
        session.chmod(0o700)
        env = private.environment(tmp, NO_AT_BRIDGE="1", QT_LOGGING_RULES="*=false",
                                  KWIN_SCREENSHOT_NO_PERMISSION_CHECKS="1")
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual",
             "--xwayland", "--output-count", "2", "--width", str(SIZE[0]), "--height", str(SIZE[1]), "--no-lockscreen",
             "--no-global-shortcuts", "--socket", "wl-capture", "--exit-with-session", str(session)],
            env=env, writable=[root], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process.wait(80)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def make(root):
    def ffmpeg(*arguments):
        subprocess.run(["ffmpeg", "-loglevel", "error", *arguments], check=True)

    def plain(name, color):
        folder = root / name
        folder.mkdir()
        (folder / "project.json").write_text(json.dumps({"title": name, "type": "video", "file": "video.webm"}))
        ffmpeg("-f", "lavfi", "-i", f"color=0x{color}:s=320x180:r=10:d=2", "-c:v", "libvpx-vp9", "-deadline",
               "realtime", str(folder / "video.webm"))

    page = root / "page"
    page.mkdir()
    (page / "index.html").write_text(PAGE)
    (page / "worker.js").write_text(WORKER)
    (page / "project.json").write_text(json.dumps({
        "title": "page", "type": "web", "file": "index.html", "workshopid": "9310",
        "general": {"properties": {"color": {"type": "color", "text": "Color", "value": "1 0 0", "order": 1}}}}))
    ffmpeg("-f", "lavfi", "-i", "testsrc=s=64x36:r=30:d=4", "-c:v", "libvpx-vp9", "-deadline", "realtime",
           str(page / "video.webm"))
    plain("picture", "149628")
    plain("other", "143CC8")
    ffmpeg("-f", "lavfi", "-i", "sine=440:d=2:r=48000", str(root / "sound.wav"))


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    failed = False
    with tempfile.TemporaryDirectory(prefix="lwe-paused-") as temporary:
        root = Path(temporary)
        make(root)
        threads = [threading.Thread(target=outside, args=(Path(sys.argv[1]).resolve(), root, name)) for name in TESTS]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        for name in TESTS:
            result = root / f"{name}.json"
            if result.exists():
                found = json.loads(result.read_text())
            else:
                log = root / f"session-{name}.log"
                found = {"problems": ["not finished " + (log.read_text()[-400:] if log.exists() else "")], "notes": []}
            failed |= bool(found["problems"])
            print(f"{name}: {'wrong, ' + '; '.join(found['problems']) if found['problems'] else 'ok'}"
                  f"{' (' + ', '.join(found['notes']) + ')' if found['notes'] else ''}")
    sys.exit(failed)


if __name__ == "__main__":
    main()
