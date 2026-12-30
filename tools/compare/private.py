"""Keeps test sessions away from the real desktop.

check() ends the program when the environment leads to the real folders. session() does that too, and then starts
the command in a sandbox where the real home folder is read-only and the real runtime folder (sockets, D-Bus, the
running wallpaper's files) is empty. That also covers programs that work out a wrong path by themselves.

The real folders come from the user database, because $HOME is one of the things that can be wrong.
"""
import contextlib
import os
import pwd
import subprocess
import sys
import time
from pathlib import Path

EXIT_CODE = 97
HOME = Path(pwd.getpwuid(os.getuid()).pw_dir)
RUNTIME = Path(f"/run/user/{os.getuid()}")
FOLDERS = {"XDG_CONFIG_HOME": ".config", "XDG_CACHE_HOME": ".cache", "XDG_DATA_HOME": ".local/share", "XDG_STATE_HOME": ".local/state"}


def problems(env):
    """What in env leads to the real folders; empty if it's private."""
    found = []
    home = env.get("HOME", "")
    for name, default in {"HOME": "", **FOLDERS}.items():
        value = Path(env.get(name) or (Path(home) / default if home else HOME)).resolve()
        if value == HOME.resolve() or any((HOME / folder).resolve() in (value, *value.parents) for folder in FOLDERS.values()):
            found.append(f"{name} is {env.get(name) or 'not set'}")
    # programs fall back to the real one if these aren't set
    runtime = env.get("XDG_RUNTIME_DIR", "")
    if not runtime or RUNTIME in (Path(runtime).resolve(), *Path(runtime).resolve().parents):
        found.append(f"XDG_RUNTIME_DIR is {runtime or 'not set'}")
    if str(RUNTIME) in env.get("DBUS_SESSION_BUS_ADDRESS", ""):
        found.append("DBUS_SESSION_BUS_ADDRESS is the real one")
    return found


def check(env=None):
    """End the program unless env (default: its own environment) is private."""
    if found := problems(os.environ if env is None else env):
        sys.stdout.flush()
        os.write(2, ("\nSTOPPED, this would use your real folders:\n  " + "\n  ".join(found) + "\n").encode())
        os._exit(EXIT_CODE)


def environment(folder, **extra):
    """An environment for a session that lives in folder, with home and run in it."""
    drop = ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "PULSE_SERVER", "PIPEWIRE_REMOTE", "PIPEWIRE_RUNTIME_DIR", *FOLDERS)
    env = {k: v for k, v in os.environ.items() if k not in drop}
    env.update(HOME=str(folder / "home"), XDG_RUNTIME_DIR=str(folder / "run"), XDG_SESSION_TYPE="wayland",
               **{name: str(folder / "home" / default) for name, default in FOLDERS.items()}, **extra)
    return env


def session(command, env, writable=(), sound=False, **popen):
    """Popen command in the sandbox. writable: folders in the real home that results go to."""
    check(env)
    sandbox = ["bwrap", "--dev-bind", "/", "/", "--ro-bind", str(HOME), str(HOME), "--tmpfs", str(RUNTIME)]
    if sound:  # only the socket of the sound server
        sandbox += ["--ro-bind-try", str(RUNTIME / "pulse"), str(RUNTIME / "pulse")]
    sandbox += ["--remount-ro", str(RUNTIME)]
    for folder in writable:
        sandbox += ["--bind", str(folder), str(folder)]
    # KWin only starts Xwayland if this folder belongs to root or the user, and in a sandbox root is nobody
    sandbox += ["--perms", "1777", "--tmpfs", "/tmp/.X11-unix"]
    # No separate process list: X servers would take the real one's lock in /tmp for a leftover and remove it
    sandbox += ["--die-with-parent", "--"]
    return subprocess.Popen([*sandbox, *command], env=env, start_new_session=True, **popen)


@contextlib.contextmanager
def playing(file):
    """A sound server of its own for the session, which plays file (wav) over and over into a device nobody hears"""
    check()
    os.environ["PULSE_SERVER"] = f"unix:{os.environ['XDG_RUNTIME_DIR']}/pulse/native"
    started = []

    def run(*command):
        started.append(subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))

    def ask(*command):
        with contextlib.suppress(subprocess.TimeoutExpired):
            return subprocess.run(["pactl", *command], capture_output=True, timeout=5).returncode == 0
        return False

    try:
        run("pipewire")
        time.sleep(0.5)
        run("wireplumber", "-p", "policy")  # this profile leaves the real devices alone
        run("pipewire-pulse")
        # each one can fail while the servers are still finding each other
        for command in (("info",), ("load-module", "module-null-sink", "sink_name=test", "rate=48000"),
                        ("set-default-sink", "test")):
            deadline = time.monotonic() + 10
            while not ask(*command):
                if time.monotonic() > deadline:
                    raise RuntimeError(f"the private sound server did not take {' '.join(command)}")
                time.sleep(0.2)
        run("sh", "-c", 'while paplay --device=test "$0"; do :; done', str(file))
        yield
    finally:
        for process in reversed(started):
            process.terminate()
        for process in started:
            with contextlib.suppress(subprocess.TimeoutExpired):
                process.wait(3)
