#!/usr/bin/env python3
"""What layers, painted movement and particles cost, for choosing the limits.  test_cost.py ENGINE OUT [WORD]

With WORD only the cases that have it in their name.
One monitor of 1280×720 at 60 pictures a second, every layer 3840×2160. Graphics memory and time come from the kernel
(/proc/PID/fdinfo), processor time from /proc/PID/stat."""
import json, os, shutil, sys, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "compare"), str(HERE)]
sys.dont_write_bytecode = True
import mural_scene, private
from test_monitors import outside
from test_scene import start, stop

CASES = {"1 layer": (1, 0, 0), "4 layers": (4, 0, 0), "16 layers": (16, 0, 0), "1 layer, 1 sway": (1, 1, 0), "4 layers, 4 sways each": (4, 4, 0),
         "1000 flakes": (1, 0, 250), "5000 flakes": (1, 0, 1250), "20000 flakes": (1, 0, 5000)}


def used(pid):
    clients, cpu = {}, sum(map(int, Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[11:13])) / os.sysconf("SC_CLK_TCK")
    for file in Path(f"/proc/{pid}/fdinfo").iterdir():
        lines = dict(line.split(":", 1) for line in file.read_text().splitlines() if ":" in line)
        if "drm-client-id" in lines:
            clients[lines["drm-client-id"]] = lines
    number = lambda key: sum(int(c.get(key, "0").split()[0]) for c in clients.values())
    return number("drm-memory-vram") / 1024, number("drm-engine-gfx") / 1e9, cpu


def inside(job):
    out = Path(job["out"])
    for name in sorted(p.name for p in out.iterdir() if (p / "scene.json").exists()):
        started = time.monotonic()
        engine, _ = start(job, (out / name,))
        try:
            pid = next(int(p.name) for p in Path("/proc").glob("[0-9]*")
                       if str(out / name).encode() in (p / "cmdline").read_bytes() and os.readlink(p / "exe") == job["cmd"][0])
            loading = time.monotonic() - started
            time.sleep(1)
            before, began = used(pid), time.monotonic()
            time.sleep(3)
            after, passed = used(pid), time.monotonic() - began
            print(f"{name:24} {after[0]:5.0f} MB, graphics card {100 * (after[1] - before[1]) / passed:4.1f} %, one processor core {100 * (after[2] - before[2]) / passed:4.1f} %, there after {loading:.1f} s", flush=True)
        finally:
            stop(engine)


def main():
    if sys.argv[1:2] == ["--inside"]:
        private.check()
        return inside(json.loads(Path(sys.argv[2]).read_text()))
    engine, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    shutil.rmtree(out, ignore_errors=True)
    mural_scene.example(out / "made")
    (out / "nothing").mkdir()
    made = json.loads((out / "made/mural.json").read_text())
    hills, trees, snow = made["layers"]
    for name, (layers, sways, amount) in CASES.items():
        if not all(word in name for word in sys.argv[3:]):
            continue
        folder = out / f"{name} made"
        folder.mkdir()
        for number in range(layers):  # files of their own, or they share one texture
            os.link(out / "made/trees.png", folder / f"{number}.png")
        os.link(out / "made/trees-sway.png", folder / "trees-sway.png")
        (folder / "mural.json").write_text(json.dumps({**made, "layers": [
            *({**trees, "file": f"{n}.png", "effects": trees["effects"] * sways} for n in range(layers)),
            *([{**snow, "amount": amount}] if amount else [])]}))
        mural_scene.convert(folder, out / name)
    outside(engine, out, __file__)
    print((out / "session.log").read_text())


if __name__ == "__main__":
    main()
