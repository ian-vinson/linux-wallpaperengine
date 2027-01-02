#!/usr/bin/env python3
"""Check that the browser asks the internet for nothing by itself, with a page of our own that doesn't either.

  test_own_requests.py /path/to/linux-wallpaperengine [seconds]

Uses Chromium's own list of requests. They're in it even without a connection. Lists what was asked for.
"""
import collections, json, os, shutil, signal, subprocess, sys, tempfile, time
from pathlib import Path

import capture, private

# the dictionary, the time and the data for translations were all asked for within 10 seconds
SECONDS = 35
PAGE = """<!DOCTYPE html><html lang="en"><body style="background:#204060">
<input value="a few wrds"><p>Ein Text in einer anderen Sprache, den der Browser übersetzen könnte.</p>"""


def inside(job):
    private.check()
    with open(job["log"], "wb") as log:
        engine = subprocess.Popen(
            [job["engine"], f"--log-net-log={job['list']}", "--silent", "--fps", "30", "--assets-dir",
             job["assets"], "--screen-root", "Virtual-0", "--bg", job["page"]],
            env=dict(os.environ, WAYLAND_DISPLAY="wl-capture"), stdout=log, stderr=log, start_new_session=True)
        time.sleep(job["seconds"])
        running = engine.poll() is None
        engine.send_signal(signal.SIGTERM)
        try:
            engine.wait(8)
        except subprocess.TimeoutExpired:
            os.killpg(engine.pid, signal.SIGKILL)
            engine.wait()
    Path(job["result"]).write_text(json.dumps({"running": running, "code": engine.returncode}))


def asked(file):
    """How often each address was asked for, and the names that were looked up"""
    found = json.loads(Path(file).read_text(errors="replace"))
    names = {number: name for name, number in found["constants"]["logEventTypes"].items()}
    requests, hosts = collections.Counter(), set()
    for event in found["events"]:
        name, details = names.get(event["type"]), event.get("params") or {}
        if name == "URL_REQUEST_START_JOB":
            if details.get("url", "").startswith(("http:", "https:", "ws:", "wss:")):
                requests[details["url"].split("?")[0]] += 1
        elif name == "HOST_RESOLVER_MANAGER_REQUEST" and details.get("host"):
            hosts.add(details["host"])
    return requests, hosts, len(found["events"])


def main():
    if sys.argv[1:2] == ["--inside"]:
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    tmp = Path(tempfile.mkdtemp(prefix="lwe-capture-"))
    try:
        for sub in ("home", "run", "page"):
            (tmp / sub).mkdir(mode=0o700)
        (tmp / "page/index.html").write_text(PAGE)
        (tmp / "page/project.json").write_text(json.dumps(
            {"title": "page", "type": "web", "file": "index.html", "workshopid": "9320"}))
        (tmp / "bus.conf").write_text(capture.BUS.format(run=tmp / "run"))
        job = {"engine": str(Path(sys.argv[1]).resolve()), "page": str(tmp / "page"),
               "assets": str(capture.ASSETS), "list": str(tmp / "list.json"),
               "log": str(tmp / "engine.log"), "result": str(tmp / "result.json"),
               "seconds": float(sys.argv[2]) if len(sys.argv) == 3 else SECONDS}
        (tmp / "job.json").write_text(json.dumps(job))
        session = tmp / "session"
        session.write_text(f"#!/bin/sh\nexec {sys.executable} {Path(__file__).resolve()} --inside {tmp / 'job.json'}\n")
        session.chmod(0o700)
        process = private.session(
            ["dbus-run-session", "--config-file", str(tmp / "bus.conf"), "--", "kwin_wayland", "--virtual", "--xwayland",
             "--width", "640", "--height", "360", "--no-lockscreen", "--no-global-shortcuts", "--socket", "wl-capture",
             "--exit-with-session", str(session)],
            env=private.environment(tmp, NO_AT_BRIDGE="1", QT_LOGGING_RULES="*=false"),
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process.wait(job["seconds"] + 25)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
        result = json.loads((tmp / "result.json").read_text()) if (tmp / "result.json").exists() else {}
        if not result.get("running") or result.get("code") != 0:
            sys.exit(f"the engine didn't run: {result} {(tmp / 'engine.log').read_text(errors='replace')[-400:]}")
        requests, hosts, events = asked(job["list"])
        for address, times in requests.most_common():
            print(f"{times} x {address}")
        print(f"{'wrong' if requests or hosts else 'ok'}: {sum(requests.values())} requests, "
              f"looked up {', '.join(sorted(hosts)) or 'nothing'} ({events} events in {job['seconds']:.0f} s)")
        sys.exit(bool(requests or hosts))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
